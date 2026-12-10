#pragma once

// One way to open a web address for reading. Everything that fetches a file asks here: a download onto the card, a
// sound that is streamed, and the rest of a stream that broke off. They differ only in the request written out
// below (their policies are the functions at the end); what the answer means is the caller's.
//
// Called by the task that wants the connection (the play task for a stream, the download task for a file onto the
// card); the client it returns belongs to that caller. Nothing here is shared, so no lock.

#include <esp_http_client.h>

#include <cstdint>
#include <string>

namespace esphome::sd_cache {

inline constexpr uint32_t HTTP_TIMEOUT_MS = 5000;
inline constexpr int MAX_REDIRECTS = 5;

struct HttpGet {
  const char *url{nullptr};
  uint32_t timeout_ms{HTTP_TIMEOUT_MS};
  int buffer_size{0}, buffer_size_tx{0};  // 0: the client's own
  int max_redirects{0};                   // 0: the address given is the address fetched
  bool keep_alive{false};
  bool with_range{false};  // ask for the bytes from `range_from` on
  uint64_t range_from{0};
  http_event_handle_cb on_event{nullptr};
  void *user_data{nullptr};
  std::string *content_type{nullptr};  // emptied before each request, so that a redirect's own type does not stay
};
enum class HttpFail : uint8_t { NONE, MEMORY, CONNECT };
struct HttpAnswer {
  esp_http_client_handle_t http{nullptr};  // open and past its headers, or nullptr (then `fail` says why)
  HttpFail fail{HttpFail::NONE};
  int status{0};
  int64_t length{-1};  // as the headers say; <= 0 when they do not
};
HttpAnswer http_open_get(const HttpGet &get);
void http_close(esp_http_client_handle_t &http);

// --- the policies ---
// A sound that is streamed, and the rest of one that broke off: up to MAX_REDIRECTS redirects, a read given up
// after HTTP_TIMEOUT_MS (how long a silent connection is waited on in all is in resilience.h).
HttpGet http_policy_stream(const char *url, http_event_handle_cb on_event, void *user_data);
// A file fetched onto the card: the address given is the address fetched (no redirects), and a slow server is
// waited on for longer, since nothing is playing from it.
HttpGet http_policy_download(const char *url);

}  // namespace esphome::sd_cache
