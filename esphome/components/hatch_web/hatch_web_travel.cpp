// The Hatch's own web page on the device: travel mode, as travel.h decides it, done to the radio, the clock and the
// speaker.
#include "hatch_web.h"
#ifdef USE_ESP32

#include "scan.h"
#include "wifi_scan.h"
#include "esphome/components/wifi/wifi_component.h"
#include "esphome/core/log.h"
#include <cstring>
#ifdef USE_HATCH_WEB_TRAVEL
#include <esp_wifi.h>
#endif

namespace esphome::hatch_web {
#ifdef USE_HATCH_WEB_TRAVEL
static const char *const TAG = "hatch_web";
// The look for the home network that is running, if one is (scan.h). One try: the next look is two minutes on.
static scan::Scan home_look(1);
static constexpr uint32_t LOOK_SETTLE_MS = 300;
// ---------- travel mode: what travel.h decides, done ----------
// The radio is switched through ESPHome's Wi-Fi component wherever it has a way: disable() stops the radio
// (esp_wifi_stop), enable() starts it and joins the kept network, set_enable_on_boot(false) keeps it from starting.
// Two things it has no way for, done with ESP-IDF's own calls in travel_page_open_() and travel_look_(): an access
// point with no station beside it while a home network is kept, and one look for one network's name. While either
// has the radio, ESPHome's Wi-Fi has no network to its name (clear_sta) and so does nothing of its own with it.
void HatchWeb::travel_early(wifi::WiFiComponent *wifi) {
  TravelKept kept{};
  if (wifi != nullptr && global_preferences->make_preference<TravelKept>(TRAVEL_KEY).load(&kept) && kept.version == 1 && kept.on == 1)
    wifi->set_enable_on_boot(false);
}
// The network given on the set-up screen, where ESPHome keeps it (ESPHOME_WIFI_KEY). Only its name is read here.
void HatchWeb::read_home_() {
  wifi::SavedWifiSettings saved{};
  this->home_ssid_.clear();
  if (global_preferences->make_preference<wifi::SavedWifiSettings>(ESPHOME_WIFI_KEY, true).load(&saved)) {
    saved.ssid[sizeof(saved.ssid) - 1] = 0;
    this->home_ssid_ = saved.ssid;
  }
  std::memset(&saved, 0, sizeof(saved));
}
void HatchWeb::travel_begin_() {
  this->travel_preference_ = global_preferences->make_preference<TravelKept>(TRAVEL_KEY);
  TravelKept kept{};
  const bool had = this->travel_preference_.load(&kept) && kept.version == 1;
  this->read_home_();
  // A Hatch Rest has no travel mode (and no power button to tell its start-over hold apart with).
  const bool capable = this->travel_power_ != nullptr && this->travel_button_ != nullptr && !this->travel_power_->rest_board();
  const auto acts = this->travel_.begin(had && kept.on == 1, had && kept.armed == 1, capable, millis());
  if (this->travel_.on()) {
    // The clock says so for two seconds, once what the start itself shows there (plug, base, batt) has gone.
    this->travel_show_at_ = (millis() + 4000u) | 1u;
    ESP_LOGI(TAG, "Travel mode is on: the Wi-Fi stays off");
    return;
  }
  this->travel_do_(acts);
}
void HatchWeb::travel_loop_() {
  if (this->start_over_at_ != 0) return;
  const uint32_t now = millis();
  if (this->travel_show_at_ != 0 && static_cast<int32_t>(now - this->travel_show_at_) >= 0) {
    this->travel_show_at_ = 0;
    if (this->travel_.on()) this->display_->show_text_overlay("trvL", 2000);
  }
  if (this->volume_back_at_ != 0 && static_cast<int32_t>(now - this->volume_back_at_) >= 0 &&
      this->player_->state != media_player::MEDIA_PLAYER_STATE_PLAYING) {
    this->volume_back_at_ = 0;
    this->player_->make_call().set_volume(this->volume_back_).perform();
  }
  if (!this->travel_.capable() || this->radio_taken_) return;
  const uint32_t power_held = this->travel_power_->power_hold_at();
  if (power_held != 0 && now - power_held < 1500u) this->travel_.power_button();
  const bool down = this->travel_button_->state;
  if (down != this->travel_button_was_) {
    this->travel_button_was_ = down;
    this->travel_do_(this->travel_.button(down, now));
  }
  const bool external = (this->external_power_ != nullptr && this->external_power_->state) ||
                        (this->wireless_power_ != nullptr && this->wireless_power_->state);
  this->travel_do_(this->travel_.tick(now, external, !this->home_ssid_.empty()));
  // A look for home that was started: what it saw, once the radio says it is over. The main loop does not wait.
  auto step = home_look.tick(now, radio_scan::done());
  if (step == scan::Step::START) step = home_look.started(radio_scan::start(this->home_ssid_.c_str(), 50, 100), now);
  if (step == scan::Step::RESULT || step == scan::Step::GAVE_UP) {
    bool seen = false;
    if (step == scan::Step::RESULT) {
      static wifi_ap_record_t records[radio_scan::MAX_SEEN];
      const uint16_t count = radio_scan::take(records, radio_scan::MAX_SEEN);
      // By its name, not by "something was seen": only the home network counts.
      for (uint16_t i = 0; i < count && !seen; i++) seen = this->home_ssid_ == reinterpret_cast<const char *>(records[i].ssid);
    } else {
      radio_scan::cancel();
    }
    // The radio goes off again, unless something else has taken it meanwhile (the page's own network).
    auto *wifi = wifi::global_wifi_component;
    if (wifi != nullptr && this->travel_.on() && this->travel_.radio() == travel::Radio::OFF) wifi->disable();
    ESP_LOGD(TAG, "Travel mode: looked for the home network, %s", seen ? "seen" : "not seen");
    this->travel_do_(this->travel_.looked(seen, millis()));
  }
}
// The radio is wanted for something else: a look for home that is running is given up.
static void drop_home_look() {
  if (home_look.idle()) return;
  home_look.cancel();
  radio_scan::cancel();
}
void HatchWeb::travel_do_(const travel::Acts &acts) {
  for (const auto act : acts) {
    switch (act) {
      case travel::Act::SAVE: {
        TravelKept kept{};
        kept.on = this->travel_.on() ? 1 : 0;
        kept.armed = this->travel_.armed() ? 1 : 0;
        this->travel_preference_.save(&kept);
        global_preferences->sync();
        ESP_LOGI(TAG, "Travel mode %s", this->travel_.on() ? (this->travel_.armed() ? "on (leaves by itself when it sees home)" : "on") : "off");
        break;
      }
      case travel::Act::SHOW_ON: this->display_->show_text_overlay("trvL", 2000); break;
      case travel::Act::SHOW_OFF: this->display_->show_text_overlay("hoME", 2000); break;
      case travel::Act::SHOW_PAGE: {
        std::string address = "192.168.4.1";
        if (const auto ip = wifi::global_wifi_component->wifi_soft_ap_ip(); ip.is_set() && ip.is_ip4()) {
          char text[network::IP_ADDRESS_BUFFER_SIZE];
          ip.str_to(text);
          address = text;
        }
        // The press that opens the Hatch's own network (or shows it again) is the press that lets its page be used.
        this->window_.open(millis());
        this->setup_address_ = address;
        this->setup_cards_.clear();
        this->setup_cards_.emplace_back("PAGE", 2000);
        this->setup_card_ = 0;
        this->setup_card_at_ = millis() | 1u;
        this->show_setup_cards_();
        break;
      }
      case travel::Act::SAY_ON: this->say_("travel_on", true); break;
      case travel::Act::SAY_OFF: this->say_("travel_off", true); break;
      case travel::Act::RADIO_OFF:
      case travel::Act::PAGE_CLOSE: this->travel_radio_off_(); break;
      case travel::Act::RADIO_ON: this->travel_radio_on_(); break;
      case travel::Act::PAGE_OPEN: this->travel_page_open_(); break;
      // The radio comes up now; it is asked to look a moment later, once what ESPHome's Wi-Fi had begun with it has
      // been called off and said so (travel_loop_, which also takes what the look saw).
      case travel::Act::LOOK:
        if (this->travel_look_()) home_look.want(millis() + LOOK_SETTLE_MS);
        else this->travel_do_(this->travel_.looked(false, millis()));
        break;
    }
  }
}
void HatchWeb::travel_radio_off_() {
  auto *wifi = wifi::global_wifi_component;
  if (wifi == nullptr) return;
  drop_home_look();
  // Station and access point both; the radio itself is stopped. Home Assistant sees the Hatch go.
  if (!wifi->is_disabled()) wifi->disable();
}
// Travel mode leaves with a restart, every time. It took the radio from ESPHome's Wi-Fi without ESPHome knowing
// (the page's network, the looks for home); handing it back the same way would leave ESPHome's own account of the
// start out of step with the radio (it opens its set-up network once a start), and a Hatch that then could not join
// its home network might offer no way in. A restart brings the Wi-Fi up as at any start, and the light and sound
// that were on with it.
void HatchWeb::travel_radio_on_() {
  ESP_LOGI(TAG, "Leaving travel mode with a restart");
  this->restart_at_ = (millis() + (this->voice_ ? 3000u : 1500u)) | 1u;
}
// The Hatch's own network and nothing else: the page for a phone, away from home.
void HatchWeb::travel_page_open_() {
  auto *wifi = wifi::global_wifi_component;
  if (wifi == nullptr) return;
  drop_home_look();
  if (!wifi->is_disabled()) wifi->disable();
  wifi->clear_sta();
  wifi->enable();   // the radio comes up through ESPHome (which also makes its interfaces the first time)
  // No home network kept: ESPHome has opened its set-up network by itself, which is the same one.
  if (!wifi->has_sta()) return;
  // It has started to look for the home network. Taken from it again at once: with no network to its name
  // ESPHome's Wi-Fi does nothing more, and its look is called off.
  wifi->clear_sta();
  esp_wifi_scan_stop();
  esp_wifi_disconnect();
  // ESPHome only opens its access point by itself, beside a station that keeps looking (every look drops the
  // phones on it), so the same access point is opened here: its name, its password if it has one, channel 1. The
  // address (192.168.4.1) and the addresses it hands out are the interface's own defaults.
  const auto ap = wifi->get_ap();
  const std::string ssid = ap.get_ssid().empty() ? std::string(App.get_name().c_str()) : std::string(ap.get_ssid().c_str());
  const std::string password = ap.get_password().c_str();
  wifi_config_t conf{};
  std::memcpy(conf.ap.ssid, ssid.data(), std::min(ssid.size(), sizeof(conf.ap.ssid)));
  conf.ap.ssid_len = static_cast<uint8_t>(std::min(ssid.size(), sizeof(conf.ap.ssid)));
  conf.ap.channel = 1;
  conf.ap.max_connection = 5;
  conf.ap.beacon_interval = 100;
  conf.ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
  if (password.size() >= 8 && password.size() < sizeof(conf.ap.password)) {
    conf.ap.authmode = WIFI_AUTH_WPA2_PSK;
    std::memcpy(conf.ap.password, password.data(), password.size());
  } else {
    conf.ap.authmode = WIFI_AUTH_OPEN;
  }
  esp_err_t err = esp_wifi_set_mode(WIFI_MODE_AP);
  if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_AP, &conf);
  if (err != ESP_OK) ESP_LOGW(TAG, "The Hatch's own network could not be opened: %s", esp_err_to_name(err));
  else ESP_LOGI(TAG, "Travel mode: the Hatch's own network is open for the page");
}
// Brings the radio up for one look for the home network, with nothing joined. The look itself is asked for and
// collected in travel_loop_(), which switches the radio off again about a second later: the main loop does not
// wait for any of it. False when there is nothing to look for (the radio is off again then). Only called on
// external power.
bool HatchWeb::travel_look_() {
  auto *wifi = wifi::global_wifi_component;
  if (wifi == nullptr || this->home_ssid_.empty()) return false;
  if (!wifi->is_disabled()) wifi->disable();
  wifi->clear_sta();
  wifi->enable();
  const bool kept = wifi->has_sta();
  wifi->clear_sta();
  if (!kept) {
    wifi->disable();
    return false;
  }
  // ESPHome has begun to look for the home network itself: that is called off, and with no network to its name it
  // leaves the radio alone from here on.
  radio_scan::cancel();
  esp_wifi_scan_stop();
  esp_wifi_disconnect();
  return true;
}
TravelNow HatchWeb::travel_now() {
  TravelNow now;
  now.supported = this->travel_.capable();
  now.on = this->travel_.on();
  now.page_s = (this->travel_.page_left_ms(millis()) + 999u) / 1000u;
  return now;
}
bool HatchWeb::set_travel(bool on) {
  if (!this->travel_.capable() || this->start_over_at_ != 0) return false;
  this->travel_do_(this->travel_.set(on, travel::By::REQUEST, millis()));
  return true;
}
#endif
}  // namespace esphome::hatch_web
#endif  // USE_ESP32
