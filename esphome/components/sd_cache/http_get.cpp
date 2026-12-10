#include "esphome/core/defines.h"
#include "http_get.h"
// Called by the task that wants the connection; nothing is shared: http_get.h.

#ifdef USE_ESP32

#include <esp_crt_bundle.h>

#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace esphome::sd_cache {

HttpAnswer http_open_get(const HttpGet &get) {
  HttpAnswer answer;
  esp_http_client_config_t cfg = {};
  cfg.url = get.url;
  cfg.timeout_ms = int(get.timeout_ms);
  cfg.disable_auto_redirect = get.max_redirects == 0;
  if (get.max_redirects > 0)
    cfg.max_redirection_count = get.max_redirects;
  if (get.buffer_size > 0)
    cfg.buffer_size = get.buffer_size;
  if (get.buffer_size_tx > 0)
    cfg.buffer_size_tx = get.buffer_size_tx;
  cfg.keep_alive_enable = get.keep_alive;
  cfg.event_handler = get.on_event;
  cfg.user_data = get.user_data;
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
  if (strncmp(get.url, "https:", 6) == 0)
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
#endif
  esp_http_client_handle_t http = esp_http_client_init(&cfg);
  if (http == nullptr) {
    answer.fail = HttpFail::MEMORY;
    return answer;
  }
  if (get.with_range) {
    char range[40];
    snprintf(range, sizeof(range), "bytes=%" PRIu64 "-", get.range_from);
    esp_http_client_set_header(http, "Range", range);
  }
  for (int redirects = 0;; redirects++) {
    if (get.content_type != nullptr)
      get.content_type->clear();
    if (esp_http_client_open(http, 0) != ESP_OK) {
      esp_http_client_close(http);
      esp_http_client_cleanup(http);
      answer.fail = HttpFail::CONNECT;
      return answer;
    }
    answer.length = esp_http_client_fetch_headers(http);
    answer.status = esp_http_client_get_status_code(http);
    if (answer.status >= 300 && answer.status < 400 && redirects < get.max_redirects &&
        esp_http_client_set_redirection(http) == ESP_OK) {
      esp_http_client_close(http);
      continue;
    }
    break;
  }
  answer.http = http;
  return answer;
}
void http_close(esp_http_client_handle_t &http) {
  if (http == nullptr)
    return;
  esp_http_client_close(http);
  esp_http_client_cleanup(http);
  http = nullptr;
}

HttpGet http_policy_stream(const char *url, http_event_handle_cb on_event, void *user_data) {
  HttpGet get;
  get.url = url;
  get.timeout_ms = HTTP_TIMEOUT_MS;
  get.max_redirects = MAX_REDIRECTS;
  get.buffer_size = 2048;  // internal RAM; same as the audio component's reader
  get.keep_alive = true;
  get.on_event = on_event;
  get.user_data = user_data;
  return get;
}

HttpGet http_policy_download(const char *url) {
  HttpGet get;
  get.url = url;
  get.timeout_ms = 20000;
  get.buffer_size = 4096;
  get.buffer_size_tx = 1024;  // the request's first line holds the whole address (up to 700 characters)
  get.max_redirects = 0;      // the address given is the address fetched
  return get;
}

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
