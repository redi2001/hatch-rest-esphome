#include "play_session.h"

#ifdef USE_ESP32

// The two helper tasks of a pass: the one that feeds the decoder's buffer from the file or the web, and the one
// that writes a download to the card.
// Each is started by the play task (PlaySession::start_helpers_) and ends by parking itself, after clearing its
// `*_running` flag; the play task waits for that flag and then deletes the task. They talk to the play task through
// the session's atomics and ring buffers only. The fetch task alone reads `src` and `http` while it runs; the write
// task alone writes `cache_file`. No lock.

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cstring>

namespace esphome::sd_cache {

static const char *const TAG = "sd_cache";

// Bytes per second a file needs, from its first bytes. WAV states it; FLAC is estimated at ~65% of PCM; MP3 is
// taken as 320 kbit/s (the most it can be) here, and the fetch task puts the file's own rate in its place when the
// first frame can be read (see mp3_byte_rate()). 0 if unknown.
static uint32_t estimate_byte_rate(audio::AudioFileType type, const uint8_t *b, size_t n) {
  auto le32 = [](const uint8_t *p) { return uint32_t(p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24); };
  switch (type) {
#ifdef USE_AUDIO_WAV_SUPPORT
    case audio::AudioFileType::WAV: {
      // If the fmt chunk can't be found, assume CD audio (44.1 kHz stereo 16-bit): buffering too much beats
      // stuttering.
      static constexpr uint32_t CD_RATE = 44100 * 2 * 2;
      if (n < 12 || memcmp(b, "RIFF", 4) != 0 || memcmp(b + 8, "WAVE", 4) != 0)
        return CD_RATE;
      for (size_t pos = 12; pos + 8 <= n;) {
        uint32_t size = le32(b + pos + 4);
        if (memcmp(b + pos, "fmt ", 4) == 0)
          return pos + 20 <= n ? le32(b + pos + 16) : CD_RATE;  // nAvgBytesPerSec
        pos += 8 + size + (size & 1);
      }
      return CD_RATE;
    }
#endif
#ifdef USE_AUDIO_FLAC_SUPPORT
    case audio::AudioFileType::FLAC: {
      if (n < 26 || memcmp(b, "fLaC", 4) != 0 || (b[4] & 0x7F) != 0)  // first block must be STREAMINFO
        return 0;
      const uint8_t *si = b + 8;
      uint32_t rate = uint32_t(si[10]) << 12 | si[11] << 4 | si[12] >> 4;
      uint32_t channels = ((si[12] >> 1) & 7) + 1;
      uint32_t bits = (((si[12] & 1) << 4) | (si[13] >> 4)) + 1;
      return uint32_t(uint64_t(rate) * channels * bits / 8 * 65 / 100);
    }
#endif
#ifdef USE_AUDIO_MP3_SUPPORT
    case audio::AudioFileType::MP3:
      return 320000 / 8;
#endif
    default:
      return 0;
  }
}

// Park a finished StaticTask; its owner deletes it with destroy().
static void park() {
  while (true)
    vTaskSuspend(nullptr);
}

void PlaySession::fetch_task_(void *arg) {
  auto *ps = static_cast<PlaySession *>(arg);
  auto *buf = static_cast<uint8_t *>(heap_caps_malloc(FETCH_CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  bool complete = false;
  uint32_t start = millis(), last_data = 0, pace_from_ms = 0;
  uint64_t pace_from_bytes = 0;
  // The first bytes of a download, for estimate_byte_rate(): a WAV's fmt chunk can sit behind JUNK/bext chunks
  // (~730 bytes into the Hatch sleep sounds), past what the first read returns.
  auto *head = ps->feed.file == nullptr ? static_cast<uint8_t *>(heap_caps_malloc(HEADER_BYTES, MALLOC_CAP_SPIRAM))
                                   : nullptr;
  size_t head_len = 0;
  bool rated = head == nullptr;
  // Once through the source; a file on repeat, once more for every time the play task has put it back to its start
  // (PlaySession::rewind()).
  for (;;) {
    complete = false;
    while (buf != nullptr && !ps->abort.load()) {
      size_t n = 0;
      if (ps->feed.file != nullptr) {
        const CardFeed::Read read = ps->feed.read(buf, FETCH_CHUNK, n);
        if (read == CardFeed::Read::END || read == CardFeed::Read::FAILED) {
          complete = read == CardFeed::Read::END;
          if (!complete) ps->card_read_error = true;
          break;
        }
        ps->card_read_ok = true;
        if (read == CardFeed::Read::LOST)
          break;
      } else {
        uint32_t t0 = millis();
        int r = esp_http_client_read(ps->http, reinterpret_cast<char *>(buf), FETCH_CHUNK);
        ps->max_read_ms = std::max(ps->max_read_ms, millis() - t0);
        const bool can_resume = resume_point(ps->content_length, ps->range_from, ps->fetched.load()).possible;
        if (r == -ESP_ERR_HTTP_EAGAIN) {
          // A read timeout: the link stalls for seconds at a time here. Keep waiting: 30 s when waiting is all there
          // is, 10 s when the download can be picked up on a new connection (a connection that silent is often dead).
          if (last_data == 0)
            last_data = t0;
          if (millis() - last_data < stall_limit_ms(can_resume))
            continue;
        }
        bool broke = r < 0;
        if (r == 0) {
          complete = esp_http_client_is_complete_data_received(ps->http) ||
                     (ps->content_length > 0 && int64_t(ps->fetched.load()) >= ps->content_length);
          if (complete)
            break;
          broke = true;  // the server or the network closed it part-way
        }
        if (broke) {
          ESP_LOGW(TAG, "Download broke off at %" PRIu32 " KB (%d): %s", uint32_t(ps->fetched.load() / 1024), r, ps->url.c_str());
          // Wi-Fi drops, a server restarts: ask for the rest instead of ending the story (see resume_download_()).
          if (!ps->resume_download_(last_data != 0 ? last_data : t0)) {
            // Not "the whole file arrived" (it is not kept on the card), but for playing it this may be its end.
            ps->closed_at_end = close_is_end(ps->content_length, esp_http_client_is_chunked_response(ps->http),
                                             r == -ESP_ERR_HTTP_EAGAIN);
            break;
          }
          last_data = millis();
          pace_from_ms = 0;  // paced from here on, not let loose to catch up with the time lost
          continue;
        }
        last_data = millis();
        n = r;
        if (ps->fetched.load() == 0)
          ps->first_byte_ms = std::max<uint32_t>(1, millis());
        if (!rated) {
          size_t take = std::min(n, HEADER_BYTES - head_len);
          memcpy(head + head_len, buf, take);
          head_len += take;
          if (head_len == HEADER_BYTES) {
            ps->byte_rate = estimate_byte_rate(ps->type, head, head_len);
            rated = true;
  #ifdef USE_AUDIO_MP3_SUPPORT
            if (ps->content_length > 0 && ps->type == audio::AudioFileType::MP3) {
              // From the start, the audio begins after the tag; part-way (a seek), these bytes are audio already.
              const uint64_t tag = ps->range_from == 0 ? id3v2_size(head, head_len) : 0;
              const uint8_t *audio = tag < head_len ? head + tag : head;
              const size_t audio_len = tag < head_len ? head_len - size_t(tag) : 0;
              const MediaLayout l = mp3_layout(audio, audio_len, uint64_t(ps->content_length), tag);
              // What it really needs (16 KB/s for a 128 kbit/s story), so a link that is fast enough is not taken
              // for a slow one and made to buffer for minutes first. A file whose first bytes do not say (a long
              // tag, a variable rate without a frame count) stays at the most an MP3 can need.
              if (uint32_t own = mp3_byte_rate(l, audio, audio_len); own != 0)
                ps->byte_rate = own;
              // An MP3 whose size is known can be searched later by asking the server for a range.
              if (ps->range_from == 0) {
                ps->layout = l;
                ps->layout_ready = true;
              }
            }
  #endif
            ESP_LOGD(TAG, "Playback needs about %" PRIu32 " KB/s", ps->byte_rate.load() / 1024);
          }
        }
      }
      ps->fetched += n;
      // Copy for the card first, all or nothing; a full buffer means the card can't keep up.
      if (ps->cache_ring != nullptr && !ps->cache_abandoned.load() &&
          ps->cache_ring->write_without_replacement(buf, n, 0, false) != n) {
        ps->abandon_reason = "card writes fell behind";
        ps->cache_abandoned = true;
      }
      size_t off = 0;
      while (off < n && !ps->abort.load())
        off += ps->input->write_without_replacement(buf + off, n - off, pdMS_TO_TICKS(50));
      // A download that is ahead of the audio is paced once playback has what it starts on (player_tuning.h).
      if (ps->feed.file == nullptr) {
        const uint32_t rate = ps->byte_rate.load();
        const size_t early = early_start_bytes(rate, RATE_SAMPLE_MS, PREBUFFER, ps->input_size);
        if (early != 0 && ps->fetched.load() >= early) {
          if (pace_from_ms == 0) {
            pace_from_ms = std::max<uint32_t>(1, millis());
            pace_from_bytes = ps->fetched.load();
          }
          while (!ps->abort.load() && pace_wait(ps->fetched.load() - pace_from_bytes, millis() - pace_from_ms, rate))
            vTaskDelay(pdMS_TO_TICKS(5));
        }
      }
    }
    if (ps->feed.file == nullptr && ps->fetched.load() > 0) {
      uint32_t ms = std::max<uint32_t>(1, millis() - start);
      ESP_LOGD(TAG, "Downloaded %" PRIu32 " KB in %" PRIu32 " ms (%" PRIu32 " KB/s; longest read %" PRIu32 " ms; picked up %" PRIu32
                    " times)",
               uint32_t(ps->fetched.load() / 1024), ms, uint32_t(ps->fetched.load() / ms), ps->max_read_ms, ps->resumes);
    }
    const bool whole = complete && !ps->abort.load();
    ps->fetch_complete = whole;
    ps->fetch_done = true;
    // The file was read to its end: wait to be sent round again, or to be told that the session is over. (From
    // here on the play task may rewind the file and clear the two flags above at any moment: they are not read
    // again here.)
    if (ps->feed.file == nullptr || !whole)
      break;
    while (!ps->abort.load() && !ps->rewound.load())
      vTaskDelay(pdMS_TO_TICKS(5));
    if (ps->abort.load())
      break;
    ps->rewound = false;
  }
  heap_caps_free(buf);
  heap_caps_free(head);
  ps->fetch_running = false;
  park();
}

void PlaySession::write_task_(void *arg) {
  auto *ps = static_cast<PlaySession *>(arg);
  auto *buf = static_cast<uint8_t *>(heap_caps_malloc(WRITE_CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  if (buf == nullptr) {
    ps->abandon_reason = "out of memory";
    ps->cache_abandoned = true;
  }
  while (buf != nullptr && !ps->abort.load()) {  // on a stop the file is deleted anyway; don't drain
    size_t n = ps->cache_ring->read(buf, WRITE_CHUNK, pdMS_TO_TICKS(50));
    if (n > 0 && !ps->cache_abandoned.load()) {
      uint32_t t0 = millis();
      size_t w = fwrite(buf, 1, n, ps->cache_file);
      ps->max_write_ms = std::max(ps->max_write_ms, millis() - t0);
      ps->written += w;
      ps->card_.spend(w);
      if (w != n) {
        if (errno != ENOSPC) ps->card_write_error = true;  // a full card is not a failing one
        ps->abandon_reason = "card write failed";
        ps->cache_abandoned = true;
      } else if (ps->written > ps->cache_.max_file()) {
        ps->abandon_reason = "bigger than max_file_mb";
        ps->cache_abandoned = true;
      } else if (ps->card_.free_bytes() < ps->cache_.min_free()) {
        ps->abandon_reason = "card nearly full";
        ps->cache_abandoned = true;
      }
    }
    if (n == 0 && ps->fetch_done.load())
      break;
  }
  heap_caps_free(buf);

  fclose(ps->cache_file);
  ps->cache_file = nullptr;
  bool keep = ps->fetch_complete.load() && !ps->cache_abandoned.load() && !ps->abort.load();
  if (keep && rename(ps->part_path.c_str(), ps->final_path.c_str()) == 0) {
    ps->cache_.kept(ps->written);
    ESP_LOGI(TAG, "Cached %s (%" PRIu32 " KB; longest card write %" PRIu32 " ms)",
             ps->final_path.c_str() + ps->cache_.dir_path().size() + 1, uint32_t(ps->written / 1024), ps->max_write_ms);
    ps->cache_.make_room(0, ps->final_path);
  } else {
    unlink(ps->part_path.c_str());
    ps->card_.give_back(ps->written);
    const char *why = ps->cache_abandoned.load() ? ps->abandon_reason
                      : ps->abort.load()        ? "playback stopped before the download finished"
                      : !ps->fetch_complete.load() ? "download incomplete"
                                                   : "rename failed";
    ESP_LOGW(TAG, "Not caching %s: %s", ps->url.c_str(), why);
  }
  ps->write_running = false;
  park();
}

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
