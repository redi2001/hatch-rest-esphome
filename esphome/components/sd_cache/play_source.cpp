#include "play_session.h"

#ifdef USE_ESP32

// Opening the sound of a pass: from memory, from the card's library, from the cache, or from the web; and
// placing it where the pass is to start. Everything here runs on the play task, before the helper tasks start.

#include "card_paths.h"
#include "file_types.h"
#include "http_get.h"
#include "local_library.h"
#include "memory_sounds.h"

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <esp_heap_caps.h>
#include <sys/stat.h>
#include <utime.h>

#include <cerrno>
#include <cinttypes>
#include <cstring>

namespace esphome::sd_cache {

static const char *const TAG = "sd_cache";

// What a file on the card holds, from its first bytes. Leaves the file at its start.
static MediaLayout probe_file(FILE *f, audio::AudioFileType type) {
  MediaLayout layout;
  // Its size by seeking, not fstat(): the alarm tone is a file in memory, which has no descriptor.
  if (fseek(f, 0, SEEK_END) != 0)
    return layout;
  struct {
    long st_size;
  } st{ftell(f)};
  fseek(f, 0, SEEK_SET);
  if (st.st_size <= 0)
    return layout;
  auto *head = static_cast<uint8_t *>(heap_caps_malloc(HEADER_BYTES, MALLOC_CAP_SPIRAM));
  if (head == nullptr)
    return layout;
  size_t n = fread(head, 1, HEADER_BYTES, f);
  switch (type) {
#ifdef USE_AUDIO_WAV_SUPPORT
    case audio::AudioFileType::WAV:
      layout = wav_layout(head, n, uint64_t(st.st_size));
      break;
#endif
#ifdef USE_AUDIO_MP3_SUPPORT
    case audio::AudioFileType::MP3: {
      const uint64_t tag = id3v2_size(head, n);
      if (tag > 0)  // the first frame is after the tag, which can be longer than what was read (cover art)
        n = fseek(f, long(tag), SEEK_SET) == 0 ? fread(head, 1, HEADER_BYTES, f) : 0;
      layout = mp3_layout(head, n, uint64_t(st.st_size), tag);
      break;
    }
#endif
    default:
      break;
  }
  heap_caps_free(head);
  fseek(f, 0, SEEK_SET);
  return layout;
}

// The card, memory or the cache. False: the sound was asked for from there and cannot be played. True with `src`
// still empty: it is to be streamed.
bool PlaySession::open_source_(bool again) {
  const std::string library_path = library::uri_path(this->url);
  const bool tone = is_memory_sound(this->url);
  this->local_ = tone || this->url.starts_with(LOCAL_SCHEME) || !library_path.empty();
  this->key_ = this->local_ ? "" : this->cache_.key(this->url);
  this->cacheable_ = !this->local_ && this->caching_ && !this->cache_.excluded(this->url);
  this->store_ = this->cacheable_ && this->start_ms_ == 0;  // a pass from the middle is not a whole file to keep

  // Cache lookup: <key>.<ext> for any supported type, or the named file for sdcache://.
  std::string cached_path;
  if (tone) {
    size_t size = 0;
    const uint8_t *wav = nullptr;
    if (!memory_sound(this->url, wav, size, this->type) || wav == nullptr ||
        !this->feed.open_memory(wav, size)) {
      ESP_LOGE(TAG, "Cannot play '%s' from memory", this->url.c_str());
      return false;
    }
    if (!again)
      ESP_LOGW(TAG, "Playing '%s' from memory", this->url.c_str());
  } else if (!library_path.empty()) {
    this->type = type_for(library_path.c_str());
    struct stat st;
    const std::string path = std::string(BASE_PATH) + library_path;
    errno = 0;
    if (this->type == audio::AudioFileType::NONE || stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_size <= 44 || !this->feed.open(path.c_str())) {
      if (card_fault_errno(errno)) this->card_.note_error("open");
      ESP_LOGE(TAG, "Cannot open library file %s", library_path.c_str());
      return false;
    }
    if (!again)
      ESP_LOGI(TAG, "Playing stock library file %s", library_path.c_str());
  } else if (this->local_) {
    const std::string name = this->url.substr(strlen(LOCAL_SCHEME));
    this->type = type_for(name.c_str());
    errno = 0;
    if (name.find('/') != std::string::npos || this->type == audio::AudioFileType::NONE ||
        !this->feed.open((this->cache_.dir_path() + "/" + name).c_str())) {
      if (card_fault_errno(errno)) this->card_.note_error("open");
      ESP_LOGE(TAG, "Cannot open cached file %s", name.c_str());
      return false;
    }
    if (!again)
      ESP_LOGI(TAG, "Playing cached file %s", name.c_str());
  } else if (this->cacheable_) {
    cached_path = this->cache_.find(this->key_, this->type);
  }
  if (!cached_path.empty()) {
    errno = 0;
    if (!this->feed.open(cached_path.c_str())) {
      if (card_fault_errno(errno)) this->card_.note_error("open");
      ESP_LOGW(TAG, "Cached file %s won't open; streaming instead", cached_path.c_str());
    } else if (again) {
      ESP_LOGV(TAG, "Repeat: %s", this->url.c_str());
    } else {
      utime(cached_path.c_str(), nullptr);  // most recently played: evicted last
      this->control_.hits++;
      ESP_LOGI(TAG, "Hit: %s", this->url.c_str());
    }
  }
  return true;
}

void PlaySession::place_(bool again) {
  // Position and seek. A file on the card is looked at here; a download by the fetch task as it arrives.
  bool placed = this->start_ms_ == 0;
  if (this->feed.file != nullptr) {
    const MediaLayout layout = probe_file(this->feed.file, this->type);
    this->control_.duration_ms = layout.duration_ms;
    this->control_.seekable = layout.valid;
    uint64_t offset = 0;
    uint32_t actual_ms = 0;
    if (this->start_ms_ > 0 && seek_offset(layout, this->start_ms_, this->start_hint_ms_, offset, actual_ms)) {
      if (layout.byte_rate != 0) {  // WAV: the decoder needs the header, then the audio from the new place
        this->feed.head_left = layout.audio_start;
        this->feed.resume_at = layout.audio_start + offset;
        placed = true;
      } else {
        placed = fseek(this->feed.file, long(layout.audio_start + offset), SEEK_SET) == 0;
      }
      if (placed)
        this->control_.base_ms = actual_ms;
    }
  } else if (this->start_ms_ > 0) {
    uint64_t offset = 0;
    uint32_t actual_ms = 0;
    if (seek_offset(this->carry_.web_layout, this->start_ms_, this->start_hint_ms_, offset, actual_ms)) {
      this->range_from = this->carry_.web_layout.audio_start + offset;
      this->control_.base_ms = actual_ms;
      placed = this->range_from > 0;
    }
  } else if (!again) {
    this->carry_.web_layout = MediaLayout{};
  }
  if (!placed) {
    ESP_LOGW(TAG, "Cannot continue from %" PRIu32 " s; playing from the start", this->start_ms_ / 1000);
    if (this->feed.file != nullptr)
      fseek(this->feed.file, 0, SEEK_SET);
    this->control_.base_ms = 0;
  } else if (this->start_ms_ > 0) {
    ESP_LOGD(TAG, "Continuing from %" PRIu32 " s", this->control_.base_ms.load() / 1000);
  }
}

// Connect here (this task has the stack for the TLS handshake); the fetch task then only reads.
bool PlaySession::open_web_(bool again) {
  if (const char *why = this->open_http_()) {
    ESP_LOGE(TAG, "Cannot stream %s: %s", this->url.c_str(), why);
    http_close(this->http);
    return false;
  }
  if (this->start_ms_ > 0 && this->range_from == 0)  // asked for the middle, got the whole file
    this->control_.base_ms = 0;
  if (this->cacheable_ && !again)
    this->control_.misses++;
  ESP_LOGD(TAG, "Web: %s, Content-Type '%s', %" PRId64 " bytes", ext_for(this->type) ? ext_for(this->type) : "?",
           this->content_type.c_str(), this->content_length);
  return true;
}

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
