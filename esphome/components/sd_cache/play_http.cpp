#include "play_session.h"

#ifdef USE_ESP32

// The connection of a sound that is streamed: opening it, and picking it up again when it breaks off.
// open_http_() runs on the play task (which has the stack for the TLS handshake) before the fetch task starts;
// reopen_http_at_() and resume_download_() run on the fetch task, which then owns `http`. No lock.

#include "file_types.h"
#include "http_get.h"

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <cinttypes>
#include <cstring>

namespace esphome::sd_cache {

static const char *const TAG = "sd_cache";

esp_err_t PlaySession::http_event_(esp_http_client_event_t *evt) {
  if (evt->event_id == HTTP_EVENT_ON_HEADER && strcasecmp(evt->header_key, "Content-Type") == 0)
    static_cast<PlaySession *>(evt->user_data)->content_type = evt->header_value;
  return ESP_OK;
}


// A new connection that asks for the file from byte `from` on, for a download that broke off. The client or nullptr.
// `final` is set when asking again would not help: the server answers, but not with that part of the file.
esp_http_client_handle_t PlaySession::reopen_http_at_(uint64_t from, const char *&error, bool &final) {
  final = false;
  HttpGet get = http_policy_stream(this->url.c_str(), PlaySession::http_event_, this);
  get.with_range = true;
  get.range_from = from;
  HttpAnswer answer = http_open_get(get);
  if (answer.http == nullptr) {
    error = answer.fail == HttpFail::MEMORY ? "out of memory" : "connection failed";
    return nullptr;
  }
  // 206: the part asked for. 200 is the whole file again, which is only right when the start was asked for.
  if (answer.status == 206 || (answer.status == 200 && from == 0))
    return answer.http;
  final = answer.status == 200 || (answer.status >= 400 && answer.status < 500);
  error = answer.status == 200 ? "the server sends only the whole file" : "HTTP error";
  http_close(answer.http);
  return nullptr;
}

// The download broke off. Ask for the rest on a new connection and carry on into the same buffer: playback goes on
// from what the buffer holds meanwhile, and waits if that runs out. False: it cannot be picked up (no length known,
// the server does not send parts), two minutes passed without success, or the playback was stopped.
// On while a download that broke off is being asked for again (see reconnecting()). One player
// per unit, so one flag; it is a plain atomic because the play task sets it and the main loop reads it.
static std::atomic<bool> s_reconnecting{false};
struct ReconnectingFlag {
  ReconnectingFlag() { s_reconnecting = true; }
  ~ReconnectingFlag() { s_reconnecting = false; }
};
bool PlaySession::reconnecting() { return s_reconnecting.load(); }

bool PlaySession::resume_download_(uint32_t stopped_ms) {
  const ResumePoint point = resume_point(this->content_length, this->range_from, this->fetched.load());
  if (!point.possible)
    return false;
  const ReconnectingFlag flag;
  // A file pieced together from two requests is not kept on the card.
  if (this->cache_ring != nullptr && !this->cache_abandoned.load()) {
    this->abandon_reason = "download was interrupted";
    this->cache_abandoned = true;
  }
  for (uint32_t attempt = 1; !this->abort.load(); attempt++) {
    const uint32_t wait = resume_wait_ms(attempt);
    for (uint32_t waited = 0; waited < wait && !this->abort.load(); waited += 50)
      vTaskDelay(pdMS_TO_TICKS(50));
    if (this->abort.load())
      return false;
    if (resume_gave_up(millis(), stopped_ms)) {
      ESP_LOGW(TAG, "Download not picked up in %" PRIu32 " s; giving it up", RESUME_GIVE_UP_MS / 1000);
      return false;
    }
    const char *error = "";
    bool final = false;
    esp_http_client_handle_t http = this->reopen_http_at_(point.from, error, final);
    if (http == nullptr) {
      ESP_LOGD(TAG, "Pick-up attempt %" PRIu32 ": %s", attempt, error);
      if (final) {
        ESP_LOGW(TAG, "Download cannot be picked up: %s", error);
        return false;
      }
      continue;
    }
    http_close(this->http);
    this->http = http;
    this->resumes++;
    ESP_LOGI(TAG, "Download picked up at %" PRIu32 " KB, %" PRIu32 " ms after it stopped (attempt %" PRIu32 ")",
             uint32_t(point.from / 1024), millis() - stopped_ms, attempt);
    return true;
  }
  return false;
}

// Connect, follow redirects, and work out the file type. The client is left open for the fetch task.
const char *PlaySession::open_http_() {
  HttpGet get = http_policy_stream(this->url.c_str(), PlaySession::http_event_, this);
  get.with_range = this->range_from > 0;
  get.range_from = this->range_from;
  get.content_type = &this->content_type;
  const HttpAnswer answer = http_open_get(get);
  this->http = answer.http;
  if (answer.http == nullptr)
    return answer.fail == HttpFail::MEMORY ? "out of memory" : "connection failed";
  this->content_length = answer.length;
  if (answer.status < 200 || answer.status >= 300)
    return "HTTP error";
  if (answer.status != 206)
    this->range_from = 0;  // the server sent the whole file: playback is at its start
  if (this->content_length <= 0)
    this->content_length = -1;
  // Servers vary in how they name WAV; detect_audio_file_type() only knows audio/wav.
  const char *ct = this->content_type.c_str();
  char url[512];
  if (esp_http_client_get_url(this->http, url, sizeof(url)) != ESP_OK)
    url[0] = 0;
#ifdef USE_AUDIO_WAV_SUPPORT
  if (strcasecmp(ct, "audio/x-wav") == 0 || strcasecmp(ct, "audio/wave") == 0 || strcasecmp(ct, "audio/vnd.wave") == 0)
    this->type = audio::AudioFileType::WAV;
  else
#endif
    this->type = audio::detect_audio_file_type(ct, url);
  if (this->type == audio::AudioFileType::NONE)
    this->type = audio::detect_audio_file_type(nullptr, url);
  return this->type == audio::AudioFileType::NONE ? "unknown or unsupported file type" : nullptr;
}

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
