#include "wifi_scan.h"
#ifdef USE_ESP32
#include <algorithm>
#include <atomic>
#include <cstring>
#include <esp_event.h>
#include "esphome/core/log.h"

namespace esphome::hatch_web::radio_scan {

static const char *const TAG = "hatch_web";
// `records` and `count` are written by ESP-IDF's event task between `asked` going false and `over` going true, and
// read by the main loop only while `over` is true: never by both at once.
static std::atomic<bool> asked{false}, over{false};
static wifi_ap_record_t records[MAX_SEEN];
static uint16_t count = 0;
static bool listening = false;

static void on_scan_done(void *, esp_event_base_t, int32_t, void *data) {
  // A look someone else asked for (ESPHome's own, looking for the home network) is theirs to read.
  if (!asked.exchange(false)) return;
  const auto *event = static_cast<const wifi_event_sta_scan_done_t *>(data);
  uint16_t n = MAX_SEEN;
  if (event == nullptr || event->status != 0 || esp_wifi_scan_get_ap_records(&n, records) != ESP_OK) {
    n = 0;
    esp_wifi_clear_ap_list();
  }
  count = n;
  over.store(true);
}

bool start(const char *ssid, uint16_t min_ms, uint16_t max_ms) {
  if (!listening) {
    if (esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_SCAN_DONE, &on_scan_done, nullptr, nullptr) != ESP_OK) return false;
    listening = true;
  }
  if (asked.load()) return false;
  over.store(false);
  wifi_scan_config_t config{};
  config.ssid = reinterpret_cast<uint8_t *>(const_cast<char *>(ssid));
  config.show_hidden = ssid != nullptr;
  config.scan_type = WIFI_SCAN_TYPE_ACTIVE;
  config.scan_time.active.min = min_ms;
  config.scan_time.active.max = max_ms;
  asked.store(true);
  // (ESP-IDF copies the name before this returns.)
  const esp_err_t err = esp_wifi_scan_start(&config, false);
  if (err != ESP_OK) {
    asked.store(false);
    ESP_LOGD(TAG, "The radio would not look around now: %s", esp_err_to_name(err));
    return false;
  }
  return true;
}

bool done() { return over.load(); }

uint16_t take(wifi_ap_record_t *out, uint16_t max) {
  if (!over.load()) return 0;
  const uint16_t n = std::min(count, max);
  if (out != nullptr && n != 0) std::memcpy(out, records, n * sizeof(wifi_ap_record_t));
  over.store(false);
  return n;
}

void cancel() {
  asked.store(false);
  over.store(false);
}

}  // namespace esphome::hatch_web::radio_scan
#endif
