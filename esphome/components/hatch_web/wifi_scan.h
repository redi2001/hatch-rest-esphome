#pragma once
// The radio's side of a look around (scan.h keeps count of it): the look is started and returns at once; ESP-IDF
// says on its own task when it is over, and what was seen is kept there until the main loop collects it.
//
// ESPHome's Wi-Fi hears the same "look over" and tries to read the list too; it finds it taken and counts a look of
// its own as having seen nothing, which it then repeats. That is all the two have to do with each other.
#include "esphome/core/defines.h"
#ifdef USE_ESP32
#include <cstdint>
#include <esp_wifi.h>

namespace esphome::hatch_web::radio_scan {

constexpr uint16_t MAX_SEEN = 24;

// Asks the radio to look: for every network (ssid nullptr) or for one name. False when it would not (it does not
// while a network is being joined, or while another look runs).
bool start(const char *ssid, uint16_t min_ms, uint16_t max_ms);
// The look asked for is over and what it saw has not been collected yet.
bool done();
// What it saw (at most MAX_SEEN, as many as fit `max`): collected once.
uint16_t take(wifi_ap_record_t *out, uint16_t max);
// Whatever comes of the look that is running is not wanted.
void cancel();

}  // namespace esphome::hatch_web::radio_scan
#endif
