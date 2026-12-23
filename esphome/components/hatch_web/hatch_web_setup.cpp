// The Hatch's own web page on the device: the Hatch's own Wi-Fi and the first set-up. The networks around, the names
// asked there (every one is the Hatch), the unit's own set-up password and how the clock shows it, and joining the
// network a person gave.
#include "hatch_web.h"
#ifdef USE_ESP32

#include "scan.h"
#include "stock_read.h"
#include "stock_wifi.h"
#include "wifi_scan.h"
#include "esphome/components/network/util.h"
#include "esphome/components/wifi/wifi_component.h"
#include "esphome/core/log.h"
#include <esp_random.h>
#include <algorithm>
#include <cstring>
#ifdef USE_HATCH_WEB_SETUP
#include <lwip/sockets.h>
#include <fcntl.h>
#include <esp_wifi.h>
#endif

namespace esphome::hatch_web {
static const char *const TAG = "hatch_web";
#ifdef USE_HATCH_WEB_SETUP
// The look around for the set-up screen's list (there is one page on a Hatch). The radio refuses a look while
// ESPHome's Wi-Fi is joining a network: it is asked again, five times in all.
static scan::Scan setup_scan(5);
static bool start_setup_scan();
// A connected Hatch tries replacement credentials in RAM. Its normal boot record stays untouched until
// the new network has actually assigned an address. A power cut or a failed attempt brings the old one back.
bool HatchWeb::wifi_change_ready() {
  return this->wifi_pressed_ != 0 && static_cast<uint32_t>(millis() - this->wifi_pressed_) < 60000u;
}
bool HatchWeb::change_wifi(const std::string &ssid, const std::string &password) {
  auto *wifi = wifi::global_wifi_component;
  if (!this->wifi_change_ready() || wifi == nullptr || !wifi->is_connected() || this->radio_taken_ ||
      this->wifi_apply_at_ || this->wifi_try_at_ || this->wifi_timeout_ || this->join_pending_ ||
      this->start_over_at_ || this->restart_at_ || this->update_on_trial_ || this->update_now().state == 3) return false;
  this->wifi_pressed_ = 0;
  this->pending_ssid_ = ssid;
  this->pending_password_ = password;
  this->wifi_try_at_ = (millis() + 1000u) | 1u;  // let the page receive the reply
  return true;
}
void HatchWeb::change_wifi_loop_() {
  auto *wifi = wifi::global_wifi_component;
  const uint32_t now = millis();
  if (this->wifi_pressed_ && (!wifi || !wifi->is_connected() || !this->wifi_change_ready())) this->wifi_pressed_ = 0;
  if (this->wifi_try_at_ && static_cast<int32_t>(now - this->wifi_try_at_) >= 0) {
    this->wifi_try_at_ = 0;
    this->wifi_timeout_ = (now + 40000u) | 1u;
    wifi::WiFiAP candidate;
    candidate.set_ssid(this->pending_ssid_);
    candidate.set_password(this->pending_password_);
    wifi->disable();
    wifi->set_sta(candidate);
    wifi->enable();
    return;
  }
  if (!this->wifi_timeout_) return;
  const auto net = wifi->is_connected() ? this->net() : NetNow{};
  if (net.ssid == this->pending_ssid_ && !net.ip.empty() && net.ip != "0.0.0.0") {
    // enable() with a station already configured selects a different ESPHome preference key. Save under
    // the shared release's normal key, just as stock_carry does. Restart to resume normal network handling.
    wifi::SavedWifiSettings saved{};
    this->pending_ssid_.copy(saved.ssid, sizeof(saved.ssid) - 1);
    this->pending_password_.copy(saved.password, sizeof(saved.password) - 1);
    auto store = global_preferences->make_preference<wifi::SavedWifiSettings>(ESPHOME_WIFI_KEY, true);
    if (!store.save(&saved) || !global_preferences->sync()) ESP_LOGW(TAG, "Could not keep the new Wi-Fi");
  } else if (static_cast<int32_t>(now - this->wifi_timeout_) < 0) {
    return;
  }
  this->wifi_timeout_ = 0;
  this->pending_ssid_.clear();
  std::fill(this->pending_password_.begin(), this->pending_password_.end(), 0);
  this->pending_password_.clear();
  this->restart();
}
void HatchWeb::setup_loop_() {
  if (this->wifi_pressed_ || this->wifi_try_at_ || this->wifi_timeout_) this->change_wifi_loop_();
  if (this->wifi_apply_at_ != 0 && static_cast<int32_t>(millis() - this->wifi_apply_at_) >= 0) {
    this->wifi_apply_at_ = 0;
    wifi::global_wifi_component->save_wifi_sta(this->pending_ssid_, this->pending_password_);
#ifdef USE_HATCH_WEB_TRAVEL
    // A network given on the page is to be joined: that ends travel mode (the restart below brings the Wi-Fi up).
    if (this->travel_.on()) {
      this->travel_.forget();
      TravelKept none{};
      this->travel_preference_.save(&none);
    }
#endif
    JoinTry tried{};
    tried.version = 1;
    tried.pending = 1;
    std::strncpy(tried.ssid, this->pending_ssid_.c_str(), sizeof(tried.ssid) - 1);
    this->join_preference_.save(&tried);
    this->stock_wifi_done_();   // its people gave it a network: the original firmware's are never tried after that
    global_preferences->sync();
    // A restart joins the new network every time. Without one, a Hatch that had no network before stays on its own
    // Wi-Fi and never tries (rc1, 2026-12-05: the page said "joining" and nothing happened).
    this->say_("saved");
    this->restart_at_ = (millis() + (this->voice_ ? 4000u : 1500u)) | 1u;
    this->pending_ssid_.clear();
    this->pending_password_.clear();
  }
  // A look around for the set-up screen's list. The radio is asked and answers later (scan.h): the main loop does
  // not wait for it.
  const auto on_own_wifi = []() {
    return wifi::global_wifi_component != nullptr && wifi::global_wifi_component->is_ap_active() && !wifi::global_wifi_component->is_connected();
  };
  if (this->scan_at_ != 0 && static_cast<int32_t>(millis() - this->scan_at_) >= 0) {
    this->scan_at_ = 0;
    // Only while the Hatch is on its own Wi-Fi: a look around takes the radio away from it for moments at a time.
    if (on_own_wifi()) setup_scan.want(millis());
  }
  scan::Step step = setup_scan.tick(millis(), radio_scan::done());
  if (step == scan::Step::START) {
    // The Hatch has joined a network meanwhile, or closed its own: there is no list to show any more.
    if (!on_own_wifi()) setup_scan.cancel();
    else step = setup_scan.started(start_setup_scan(), millis());
  }
  if (step == scan::Step::RESULT) this->scan_networks_();
  if (step == scan::Step::GAVE_UP) radio_scan::cancel();
  if (step == scan::Step::RESULT || step == scan::Step::GAVE_UP) {
    // The first look around of a start is followed by the spoken way in.
    // Only a Hatch with no home Wi-Fi kept: one that has merely lost its Wi-Fi for a while (a router restarting at
    // night) offers its set-up Wi-Fi too, and must not start talking in a child's room.
    if (this->ready_at_ == 0 && !this->has_wifi()) this->ready_at_ = (millis() + 1500u) | 1u;
  }
  this->answer_names_();
  if (this->ready_at_ > 1 && static_cast<int32_t>(millis() - this->ready_at_) >= 0) {
    this->ready_at_ = 1;   // said for this start
    this->say_(this->join_failed_.empty() ? "ready" : "failed");
  }
#ifdef USE_HATCH_WEB_TRAVEL
  // Travel mode is not a failed join: a network on trial keeps its trial for the next start with the Wi-Fi on.
  if (this->travel_.on()) this->join_pending_ = false;
#endif
  if (this->join_pending_ && wifi::global_wifi_component != nullptr) {
    JoinTry tried{};
    tried.version = 1;
    if (wifi::global_wifi_component->is_connected()) {
      this->join_pending_ = false;
      this->join_preference_.save(&tried);   // joined: the trial is over
      if (this->join_original_) {
        ESP_LOGI(TAG, "Joined the Wi-Fi the original firmware kept");
        this->stock_wifi_done_();
        this->carry_stock_zone_();
      }
      // No Home Assistant has found this Hatch: its address scrolls across the clock in a few seconds.
      this->say_(this->address_at_start_ && !this->ha_seen_ ? "joined_address" : "joined");
    } else if (millis() > 75000u) {
      // Could not be joined: forget it and start again on the set-up Wi-Fi, where the page says which one it was.
      this->join_pending_ = false;
      if (this->join_original_) {
        // One the original firmware kept: forgotten without a word. The next start tries the next of them, or
        // opens the set-up Wi-Fi as a new Hatch does (stock_carry.cpp).
        this->join_preference_.save(&tried);
      } else {
        this->join_preference_.load(&tried);
        tried.version = 1;
        tried.pending = 2;
        this->join_preference_.save(&tried);
      }
      // ESPHome keeps the network under this key when the firmware has none of its own; something of another size
      // there reads as "nothing kept".
      uint8_t none = 0;
      global_preferences->make_preference<uint8_t>(ESPHOME_WIFI_KEY, true).save(&none);
      global_preferences->sync();
      ESP_LOGW(TAG, this->join_original_ ? "The Wi-Fi the original firmware kept could not be joined: forgotten"
                                         : "The network from the set-up screen could not be joined: back to the set-up Wi-Fi");
      this->restart_at_ = (millis() + 500u) | 1u;
    }
  }
}
void HatchWeb::answer_names_() {
  auto *wifi = wifi::global_wifi_component;
  const bool wanted = wifi != nullptr && wifi->is_ap_active() && !wifi->is_connected();
  if (!wanted) {
    if (this->dns_fd_ >= 0) { ::close(this->dns_fd_); this->dns_fd_ = -1; }
    return;
  }
  if (this->dns_fd_ < 0) {
    const int fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return;
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(53);
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(fd, reinterpret_cast<sockaddr *>(&local), sizeof(local)) != 0 || ::fcntl(fd, F_SETFL, O_NONBLOCK) != 0) { ::close(fd); return; }
    this->dns_fd_ = fd;
  }
  const auto ap = wifi->wifi_soft_ap_ip();
  if (!ap.is_set() || !ap.is_ip4()) return;
  const uint32_t address = static_cast<ip4_addr_t>(ap).addr;   // network byte order
  for (int i = 0; i < 4; i++) {
    uint8_t packet[320];
    sockaddr_in from{};
    socklen_t from_size = sizeof(from);
    const int got = ::recvfrom(this->dns_fd_, packet, 300, 0, reinterpret_cast<sockaddr *>(&from), &from_size);
    if (got < 17) return;
    // One question, a plain query: find where its name ends.
    if ((packet[2] & 0xF8) != 0 || packet[4] != 0 || packet[5] != 1) continue;
    int at = 12;
    while (at < got && packet[at] != 0 && (packet[at] & 0xC0) == 0) at += packet[at] + 1;
    if (at + 5 > got || packet[at] != 0) continue;
    const bool wants_address = packet[at + 1] == 0 && packet[at + 2] == 1;
    int size = at + 5;
    packet[2] = 0x81; packet[3] = 0x80;       // an answer, no error
    packet[6] = 0; packet[7] = wants_address ? 1 : 0;
    packet[8] = packet[9] = packet[10] = packet[11] = 0;
    if (wants_address) {
      static const uint8_t answer[] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 20, 0, 4};
      std::memcpy(packet + size, answer, sizeof(answer));
      std::memcpy(packet + size + sizeof(answer), &address, 4);
      size += sizeof(answer) + 4;
    }
    ::sendto(this->dns_fd_, packet, size, 0, reinterpret_cast<sockaddr *>(&from), from_size);
  }
}
// Asks the radio for a look around every channel. While ESPHome's Wi-Fi is joining a network the radio refuses,
// and the look is asked for again a little later (scan.h).
static bool start_setup_scan() {
  wifi_mode_t mode = WIFI_MODE_NULL;
  if (esp_wifi_get_mode(&mode) != ESP_OK) return false;
  if (mode == WIFI_MODE_AP && esp_wifi_set_mode(WIFI_MODE_APSTA) != ESP_OK) return false;
  return radio_scan::start(nullptr, 60, 110);
}
// The networks the look around saw, strongest first, one line a name.
void HatchWeb::scan_networks_() {
  uint16_t count = 0;
  const auto *records = radio_scan::take(count);
  std::vector<WifiSeen> seen;
  for (uint16_t i = 0; i < count; i++) {
    const std::string ssid(reinterpret_cast<const char *>(records[i].ssid));
    if (ssid.empty()) continue;
    auto same = std::find_if(seen.begin(), seen.end(), [&](const WifiSeen &x) { return x.ssid == ssid; });
    if (same != seen.end()) { same->rssi = std::max<int>(same->rssi, records[i].rssi); continue; }
    seen.push_back(WifiSeen{ssid, records[i].rssi, records[i].authmode != WIFI_AUTH_OPEN});
  }
  std::sort(seen.begin(), seen.end(), [](const WifiSeen &a, const WifiSeen &b) { return a.rssi > b.rssi; });
  if (seen.size() > 16) seen.resize(16);
  this->seen_ = std::move(seen);
  ESP_LOGI(TAG, "Networks around: %u", static_cast<unsigned>(this->seen_.size()));
}
// The unit's own set-up Wi-Fi password: made once, at random, kept on the unit, given to the fallback access point
// before it opens (it opens a quarter of a minute after the start when no home Wi-Fi is found).
void HatchWeb::make_ap_password_() {
  auto pref = global_preferences->make_preference<ApPassword>(AP_PASSWORD_KEY);
  ApPassword saved{};
  bool good = pref.load(&saved) && saved.version == 1 && saved.value[8] == 0;
  for (int i = 0; good && i < 8; i++) good = saved.value[i] >= '0' && saved.value[i] <= '9';
  if (!good) {
    saved = ApPassword{};
    for (int i = 0; i < 8; i++) saved.value[i] = static_cast<char>('0' + esp_random() % 10);
    if (!(pref.save(&saved) && global_preferences->sync())) {
      ESP_LOGW(TAG, "The set-up Wi-Fi password could not be kept: the one in the firmware stays");
      return;
    }
  }
  std::memcpy(this->ap_password_, saved.value, sizeof(this->ap_password_));
  auto *wifi = wifi::global_wifi_component;
  if (wifi == nullptr) return;
  auto ap = wifi->get_ap();
  ap.set_password(this->ap_password_);
  wifi->set_ap(ap);
  ESP_LOGI(TAG, "The set-up Wi-Fi uses this unit's own password (shown on the clock when the set-up is opened)");
}
#endif
#ifdef USE_HATCH_WEB_SETUP
// Shows the next card of the set-up sequence and sets when the one after it is due; after the last card the address
// scrolls once and the sequence ends.
void HatchWeb::show_setup_cards_() {
  if (this->setup_card_ < this->setup_cards_.size()) {
    const auto &card = this->setup_cards_[this->setup_card_++];
    this->display_->show_text_overlay(card.first, card.second);
    this->setup_card_at_ = (millis() + card.second) | 1u;
    return;
  }
  this->setup_card_at_ = 0;
  this->setup_cards_.clear();
  if (!this->setup_address_.empty()) this->display_->show_scrolling_text_once(this->setup_address_);
}
#endif
void HatchWeb::open_setup() {
  if (this->radio_taken_) return;
#ifdef USE_HATCH_WEB_TRAVEL
  // In travel mode the bottom button's presses belong to travel mode (one opens the page's network).
  if (this->travel_.on()) return;
#endif
#ifdef USE_HATCH_WEB_SETUP
  if (this->off_ || this->is_failed()) return;
  auto *wifi = wifi::global_wifi_component;
  if (wifi != nullptr && wifi->is_connected()) this->wifi_pressed_ = millis();
  if (wifi != nullptr && !wifi->is_connected()) {
    const auto ip = wifi->wifi_soft_ap_ip();
    if (ip.is_set()) {
      // Two presses of the bottom button on a Hatch that has a home Wi-Fi: its own network now takes changes.
      if (!this->has_wifi()) this->say_("ready");
      else this->say_("changes_on", true);
      this->window_.open(millis());
      char text[network::IP_ADDRESS_BUFFER_SIZE];
      ip.str_to(text);
      // With its own password, the clock says that first, one card at a time (a scroll of eight digits is too fast
      // to read): PASS, the first four digits, the last four, twice; then the address scrolls.
      this->setup_address_ = text;
      this->setup_cards_.clear();
      if (this->ap_password_[0] != 0) {
        for (int round = 0; round < 2; round++) {
          this->setup_cards_.emplace_back("PASS", 1500);
          this->setup_cards_.emplace_back(std::string(this->ap_password_, 4), 3000);
          this->setup_cards_.emplace_back(std::string(this->ap_password_ + 4, 4), 3000);
        }
      }
      this->setup_card_ = 0;
      this->setup_card_at_ = millis() | 1u;
      this->show_setup_cards_();
      return;
    }
  }
#endif
  this->show_address();
}
#ifdef USE_HATCH_WEB_SETUP
void HatchWeb::stock_wifi_done_() {
  StockWifiTry tried{};
  tried.next = stock::DONE;
  global_preferences->make_preference<StockWifiTry>(STOCK_WIFI_KEY).save(&tried);
}
// The time zone the original firmware kept, where nobody has said another (zone_book.h, Book::original).
void HatchWeb::carry_stock_zone_() {
  StockRead store{};
  if (!store.open()) return;
  std::string rule, name;
  const bool has_rule = store.text("TZP", rule);
  store.text("TZO", name);
  store.close();
  Zone zone{};
  if (has_rule && zones::from_posix(rule, name, zone)) this->zone_.original(zone);
}
#endif
bool HatchWeb::set_wifi(const std::string &ssid, const std::string &password) {
#ifdef USE_HATCH_WEB_SETUP
  if (this->wifi_apply_at_ || this->wifi_try_at_ || this->wifi_timeout_ || this->restart_at_ || wifi::global_wifi_component == nullptr) return false;
  this->pending_ssid_ = ssid;
  this->pending_password_ = password;
  // Let the phone receive its successful reply before the Wi-Fi interface changes.
  this->wifi_apply_at_ = (millis() + 750u) | 1u;
  return true;
#else
  return false;
#endif
}
}  // namespace esphome::hatch_web
#endif  // USE_ESP32
