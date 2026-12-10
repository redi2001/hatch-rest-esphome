#include "play_session.h"

#ifdef USE_ESP32

// A session from its buffers to its end: the passes, the decoder, the wind-down. Opening the sound is in
// play_source.cpp. Everything here runs on the play task; see play_session.h for who shares what.

#include "card_paths.h"
#include "file_types.h"
#include "http_get.h"
#include "output_sink.h"

#include "esphome/components/audio/audio_decoder.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <unistd.h>

#include <algorithm>
#include <cinttypes>
#include <cstring>

namespace esphome::sd_cache {

static const char *const TAG = "sd_cache";

PassEnd PlaySession::run(bool again) {
  // Where this pass starts: the beginning, or the place a seek asked for.
  this->start_ms_ = this->carry_.start_ms;
  this->start_hint_ms_ = this->carry_.start_hint_ms;
  this->carry_.start_ms = 0;
  this->carry_.start_hint_ms = 0;
  this->control_.base_ms = this->start_ms_;
  this->control_.out_frames = 0;
  if (!again)
    ESP_LOGD(TAG, "Internal RAM free %u KB (largest %u KB), DMA-capable free %u KB",
             heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024,
             heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024,
             heap_caps_get_free_size(MALLOC_CAP_DMA) / 1024);
  if (!this->open_source_(again)) {
    this->control_.failed = true;
    return PassEnd::FAILED;
  }
  this->control_.hit = this->feed.file != nullptr;
  this->place_(again);
  if (this->feed.file == nullptr && !this->open_web_(again)) {
    this->control_.failed = true;
    return PassEnd::FAILED;
  }
  if (!this->make_input_()) {
    this->control_.failed = true;
    return PassEnd::FAILED;
  }
  if (this->feed.file == nullptr)
    this->open_cache_writer_();
  this->start_helpers_();
  return run_passes(*this);
}

PlaySession::PlaySession(media_source::MediaSource *out, CardMount &card, CacheStore &cache, PlayControl &control,
                         PlayCarry &carry, PlayTasks &tasks, const std::string &url, bool caching)
    : out_(out), card_(card), cache_(cache), control_(control), carry_(carry), tasks_(tasks), url(url),
      caching_(caching) {}

PlaySession::~PlaySession() = default;

// What is open is played to its end. True: it failed.
bool PlaySession::pass() {
  this->prebuffer_();
  bool failed = this->abort.load();
  if (!failed)
    failed = this->decode_();
  return failed;
}

// The file is played again as everything stands (pass_loop.h): the fetch task has read it to its end and waits.
// The file goes back to its start; what the last pass left unread in the buffer (whatever follows the audio in
// the file) goes; the decoder starts on the file afresh, for every type alike, since nothing of its state is
// carried over. False, with nothing given away: the session ends as it always did and another is started.
bool PlaySession::rewind() {
  if (this->decoder_ == nullptr || !this->fetch_running.load() || !this->fetch_done.load() || !this->feed.rewind())
    return false;
  std::weak_ptr<ring_buffer::RingBuffer> weak_input = this->input;
  if (this->decoder_->add_source(weak_input) != ESP_OK)  // lets go of what it held of the buffer
    return false;
  this->input->reset();
  if (this->decoder_->start(this->type) != ESP_OK)
    return false;
  this->control_.base_ms = 0;
  this->control_.out_frames = 0;
  this->fetch_complete = false;
  this->fetch_done = false;
  this->rewound = true;
  return true;
}

bool PlaySession::make_input_() {
  // A miss may need to buffer much of the file before playing (see below), so size the buffer to the file.
  this->input_size = DECODER_INPUT_BUFFER;
  if (this->feed.file == nullptr && this->content_length > 0)
    this->input_size = std::clamp<size_t>(size_t(std::min<int64_t>(this->content_length, MAX_INPUT_BUFFER)),
                                        DECODER_INPUT_BUFFER, MAX_INPUT_BUFFER);
  this->input = ring_buffer::RingBuffer::create(this->input_size);
  if (this->input == nullptr && this->input_size > DECODER_INPUT_BUFFER) {
    this->input_size = DECODER_INPUT_BUFFER;
    this->input = ring_buffer::RingBuffer::create(this->input_size);
  }
  if (this->input == nullptr) {
    ESP_LOGE(TAG, "Out of memory");
    if (this->feed.file != nullptr)
      fclose(this->feed.file);
    if (this->http != nullptr)
      esp_http_client_cleanup(this->http);
    return false;
  }
  return true;
}

// A download from its start is copied to the card while it plays, when the cache may keep it.
void PlaySession::open_cache_writer_() {
  const char *ext = ext_for(this->type);
  const bool cache_dir_ready = this->store_ && this->cache_.ready_dir();
  if (this->store_ && !cache_dir_ready)
    ESP_LOGW(TAG, "Cannot create cache directory; playing without caching");
  if (cache_dir_ready && ext != nullptr) {
    this->final_path = this->cache_.dir_path() + "/" + this->key_ + "." + ext;
    this->part_path = this->cache_.dir_path() + "/" + this->key_ + PART_SUFFIX;
    if (!this->cache_.make_room(0, "")) {
      ESP_LOGW(TAG, "No room on the card; playing without caching");
    } else if ((this->cache_ring = ring_buffer::RingBuffer::create(CACHE_WRITE_BUFFER)) == nullptr) {
      ESP_LOGW(TAG, "No memory for the card write buffer; playing without caching");
    } else if ((this->cache_file = fopen(this->part_path.c_str(), "wb")) == nullptr) {
      ESP_LOGW(TAG, "Cannot create %s; playing without caching", this->part_path.c_str());
      this->cache_ring.reset();
    }
    ESP_LOGI(TAG, "Miss: %s%s", this->url.c_str(), this->cache_file ? " (caching)" : "");
  } else {
    ESP_LOGI(TAG, "Streaming%s: %s", this->caching_ ? " without caching" : "", this->url.c_str());
  }
}

void PlaySession::start_helpers_() {
  if (this->cache_file != nullptr) {
    this->write_running = true;
    if (!this->tasks_.write.create(PlaySession::write_task_, "sd_write", WRITE_TASK_STACK, this,
                                      HELPER_TASK_PRIORITY, true)) {
      this->write_running = false;
      fclose(this->cache_file);
      this->cache_file = nullptr;
      unlink(this->part_path.c_str());
      this->cache_ring.reset();
      ESP_LOGW(TAG, "Could not start the card writer; playing without caching");
    }
  }
  this->fetch_running = true;
  if (!this->tasks_.fetch.create(PlaySession::fetch_task_, "sd_fetch", FETCH_TASK_STACK, this,
                                    HELPER_TASK_PRIORITY, true)) {
    ESP_LOGE(TAG, "Could not start the fetch task");
    this->fetch_running = false;
    this->fetch_done = true;
    this->abort = true;
  }
}

uint64_t PlaySession::download_rate_() const {
  uint32_t first = this->first_byte_ms.load();
  return first == 0 ? 0 : this->fetched.load() * 1000 / std::max<uint32_t>(1, millis() - first);
}

size_t PlaySession::needed_buffer_(uint64_t remaining, uint64_t d) const {
  uint64_t c = this->byte_rate.load();
  d = d * 85 / 100;
  size_t need = PREBUFFER;
  if (c > d)
    need = std::max<size_t>(need, size_t(remaining * (c - d) / c * 115 / 100));
  return std::min(need, this->input_size - 16 * 1024);
}


// Pre-buffer before decoding. A hit (or a fast link) only needs a little, against jitter. A miss over a link
// slower than the audio's data rate needs enough that the rest of the file arrives before it is played: with R
// bytes still to play, playback rate C and download rate D, that is R * (C - D) / C buffered (plus a margin).
// D is measured, and planned at 85%: downloads here start with a fast burst and then slow down.
void PlaySession::prebuffer_() {
  this->adaptive_ = this->feed.file == nullptr && this->content_length > 0;
  uint32_t wait_start = millis();
  bool announced = false;
  while (!this->abort.load() && !this->fetch_done.load() && !this->control_.stop_requested.load() &&
         !this->control_.seek_requested.load()) {
    size_t buffered = this->input->available();
    if (!this->adaptive_) {
      if (buffered >= PREBUFFER || millis() - wait_start >= PREBUFFER_MAX_MS)
        break;
    } else if (uint32_t first = this->first_byte_ms.load(); first != 0 && millis() - first < RATE_SAMPLE_MS) {
      // A fast link need not be watched for the whole three seconds (see early_start_bytes()): on the house's
      // network a story used to start 3 s after it was asked for, with over a megabyte already buffered.
      const size_t early = early_start_bytes(this->byte_rate.load(), RATE_SAMPLE_MS, PREBUFFER, this->input_size);
      if (early != 0 && buffered >= early) {
        ESP_LOGD(TAG, "Fast link: %" PRIu32 " KB in %" PRIu32 " ms; playing", uint32_t(buffered / 1024), millis() - first);
        break;
      }
    } else if (first != 0) {
      uint64_t d = this->download_rate_();
      size_t need = this->needed_buffer_(uint64_t(this->content_length), d);
      if (!announced && need > PREBUFFER) {
        announced = true;
        ESP_LOGI(TAG, "Download %" PRIu32 " KB/s is slower than playback (%" PRIu32 " KB/s); buffering %" PRIu32
                      " KB first so it doesn't stutter",
                 uint32_t(d / 1024), this->byte_rate.load() / 1024, uint32_t(need / 1024));
      }
      if (buffered >= need)
        break;
    }
    this->control_.beat_ms = millis();
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  if (announced)
    ESP_LOGI(TAG, "Buffered %" PRIu32 " KB in %" PRIu32 " ms; playing", uint32_t(this->input->available() / 1024),
             millis() - wait_start);
}

// Decode until the file is over, a stop or a seek. True: it failed.
bool PlaySession::decode_() {
  bool failed = false;
  if (this->decoder_ == nullptr) {  // the first pass; later ones find it restarted by rewind()
    this->decoder_ = std::make_unique<audio::AudioDecoder>(CHUNK, 8192);
    this->sink_ = std::make_unique<OutputSink>(this->out_, this->decoder_.get(), &this->control_.paused,
                                               &this->control_.stop_requested, &this->control_.out_frames,
                                               &this->control_.out_rate);
    std::weak_ptr<ring_buffer::RingBuffer> weak_input = this->input;
    if (this->decoder_->add_source(weak_input) != ESP_OK || this->decoder_->add_sink(this->sink_.get()) != ESP_OK ||
        this->decoder_->start(this->type) != ESP_OK) {
      ESP_LOGE(TAG, "Decoder setup failed");
      failed = true;
    }
  }
  audio::AudioDecoder &decoder = *this->decoder_;
  uint32_t max_gap = 0, max_call = 0, last = millis(), rested = last, rebuffers = 0;
  bool layout_taken = this->feed.file != nullptr || this->range_from > 0;
  while (!failed && !this->control_.stop_requested.load()) {
    // A seek: end this pass here; play_() starts the next one at the place asked for.
    if (this->control_.seek_requested.exchange(false)) {
      this->carry_.start_ms = this->control_.seek_ms.load();
      this->carry_.start_hint_ms = this->control_.seek_hint_ms.load();
      this->carry_.seek_restart = true;
      break;
    }
    if (!layout_taken && this->layout_ready.load()) {
      layout_taken = true;
      this->carry_.web_layout = this->layout;
      this->control_.duration_ms = this->layout.duration_ms;
      this->control_.seekable = this->layout.valid;
    }
    // The download fell behind anyway: pause once, long enough for the rest of the file, instead of stuttering.
    if (this->adaptive_ && !this->fetch_done.load() && this->input->available() < REBUFFER_LOW_WATER) {
      uint64_t played = this->fetched.load() - this->input->available();
      uint64_t remaining = uint64_t(this->content_length) > played ? uint64_t(this->content_length) - played : 0;
      uint64_t d = this->download_rate_();
      size_t need = this->needed_buffer_(remaining, d);
      ESP_LOGW(TAG, "Download fell behind (%" PRIu32 " KB/s); pausing to buffer %" PRIu32 " KB", uint32_t(d / 1024),
               uint32_t(need / 1024));
      uint32_t t0 = millis();
      while (!this->fetch_done.load() && !this->control_.stop_requested.load() && this->input->available() < need) {
        this->control_.beat_ms = millis();
        vTaskDelay(pdMS_TO_TICKS(20));
      }
      ESP_LOGI(TAG, "Resumed after %" PRIu32 " ms", millis() - t0);
      rebuffers++;
      last = rested = millis();
    }
    const uint32_t before = millis();
    max_gap = std::max(max_gap, before - last);
    audio::AudioDecoderState ds = decoder.decode(this->fetch_done.load());
    last = millis();
    this->control_.beat_ms = last;
    max_call = std::max(max_call, last - before);

    if (ds == audio::AudioDecoderState::FINISHED)
      break;
    if (ds == audio::AudioDecoderState::FAILED) {
      ESP_LOGE(TAG, "Decode failed: %s", this->url.c_str());
      failed = true;
    }
    if (this->control_.paused.load()) {
      vTaskDelay(pdMS_TO_TICKS(PAUSE_POLL_MS));
      rested = millis();
    } else if (decode_rest_due(last, rested)) {
      vTaskDelay(1);
      rested = millis();
    }
  }
  ESP_LOGD(TAG, "Longest gap between decodes %" PRIu32 " ms, longest decode %" PRIu32 " ms, longest network read %" PRIu32
                " ms, rebuffers %" PRIu32,
           max_gap, max_call, this->max_read_ms, rebuffers);
  return failed;
}

PassEnd PlaySession::finish(bool failed) {
  this->sink_.reset();
  this->decoder_.reset();
  // Wind down: a stop or failure aborts the helpers; a normal end lets the writer finish the file. The reader of a
  // file, which waits at its end to be sent round again, is told that it will not be.
  if (failed || this->control_.stop_requested.load() || this->carry_.seek_restart || this->feed.file != nullptr)
    this->abort = true;
  while (this->fetch_running.load() || this->write_running.load())
    vTaskDelay(pdMS_TO_TICKS(10));
  while (!this->tasks_.fetch.destroy() || !this->tasks_.write.destroy())
    vTaskDelay(pdMS_TO_TICKS(1));
  if (this->card_read_error.load()) this->card_.note_error("read");
  else if (this->card_read_ok.load()) this->card_.note_ok();
  if (this->card_write_error.load()) this->card_.note_error("write");
  const bool from_file = this->feed.file != nullptr;
  this->feed.close();
  http_close(this->http);
  if (this->cache_file != nullptr) {  // writer never started
    fclose(this->cache_file);
    unlink(this->part_path.c_str());
  }
  // The decoder ran dry: the file is over only if what fed it brought all of it.
  const bool seeking = this->carry_.seek_restart;
  this->carry_.seek_restart = false;
  const PassEnd end = pass_end(failed, this->control_.stop_requested.load(), seeking,
                               this->fetch_complete.load() || this->closed_at_end.load());
  if (end == PassEnd::FAILED && !failed)
    ESP_LOGW(TAG, "%s broke off before its end: %s", this->url.c_str(),
             from_file ? "the card stopped giving the file" : "the download was given up");
  this->control_.failed = end == PassEnd::FAILED;
  return end;
}

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
