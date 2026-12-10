#pragma once
// Travel mode (Rest+ only): away from home the Hatch stops looking for Wi-Fi and keeps its own network closed. It
// goes on working from its buttons, its touch ring and the schedules kept on it.
//
//   On:   the bottom (two arrows) button held three seconds and let go; the page's Settings; Home Assistant's switch.
//         (Not the hold in the first three minutes after a start: see QUIET_MS.)
//   Page: while it is on, one short press of the bottom button opens the Hatch's own network for five minutes
//         (five minutes from the last request of a phone on it).
//   Off:  the same hold again; the page; or by itself: on external power the Hatch looks for its home network every
//         two minutes and leaves travel mode when it sees it.
//
// This file decides; it touches nothing. hatch_web.cpp feeds it the buttons, the clock and what the radio saw, and
// does what it answers (see Act). Tested on a host: tests/host/hatch_web/travel_test.cpp.
//
// Two things the first design did not have:
//   - A change of the radio waits SETTLE_MS, so that the page's or Home Assistant's own request is answered first.
//   - Leaving by itself is armed only after the Hatch has looked for its home network and not seen it ARM_MISSES
//     times in a row: a Hatch switched to travel mode at home, on its base, would otherwise be back on the Wi-Fi
//     two minutes later. One that is never on external power while away is not armed and is switched back by hand.
#include <cstdint>
#include <vector>

namespace esphome::hatch_web::travel {

// The bottom button: let go before PRESS_MAX_MS it is a press; let go between HOLD_MIN_MS and HOLD_MAX_MS it is the
// travel-mode hold. Held longer it is nothing (so a button that stays down never switches twice), and it is nothing
// whenever the power button was held with it: that is the way to start over.
constexpr uint32_t PRESS_MAX_MS = 1000, HOLD_MIN_MS = 3000, HOLD_MAX_MS = 6000;
constexpr uint32_t PAGE_MS = 5 * 60 * 1000;   // the Hatch's own network stays open this long after the last request
constexpr uint32_t LOOK_EVERY_MS = 2 * 60 * 1000, LOOK_FIRST_MS = 10 * 1000;   // looking for the home network
constexpr uint32_t SETTLE_MS = 1500;
// The hold is the original firmware's gesture for its Bluetooth pairing mode, which is how this firmware gets
// installed: someone who has just done that may do it again while the Hatch starts. So for the first QUIET_MS of
// every start the hold is nothing (no change, no save, no restart). Every start, not only one on trial after an
// update: a start that went back to an older firmware, or one whose trial was never written down, looks the same to
// the person at the button, and the page and Home Assistant still switch travel mode at any time.
constexpr uint32_t QUIET_MS = 3 * 60 * 1000;
constexpr uint8_t ARM_MISSES = 3;

enum class Press : uint8_t { NOTHING, SHORT, HOLD };
constexpr Press classify(uint32_t held_ms, bool power_button_held) {
  if (power_button_held) return Press::NOTHING;
  if (held_ms < PRESS_MAX_MS) return Press::SHORT;
  if (held_ms >= HOLD_MIN_MS && held_ms <= HOLD_MAX_MS) return Press::HOLD;
  return Press::NOTHING;
}

// What the Hatch is to do, in this order.
enum class Act : uint8_t {
  SAVE,        // keep on() and armed() through a restart and a power cut
  SHOW_ON,     // the clock: trvL
  SHOW_OFF,    // the clock: hoME
  SHOW_PAGE,   // the clock: PAGE, then the address
  SAY_ON,      // "Travel mode on"
  SAY_OFF,     // "Travel mode off"
  RADIO_OFF,   // no station, no network of its own
  RADIO_ON,    // Wi-Fi as it is at home: join the kept network (or offer the set-up network if there is none)
  PAGE_OPEN,   // its own network, and nothing else
  PAGE_CLOSE,  // radio off again
  LOOK,        // look once for the home network, then call looked()
};
using Acts = std::vector<Act>;

enum class Radio : uint8_t { HOME, OFF, PAGE };
enum class By : uint8_t { BUTTON, REQUEST, ITSELF };

class Travel {
 public:
  // At the start: what was kept, and whether this board has travel mode at all (a Hatch Rest has none). The radio
  // was left off before anything else started when travel mode was kept on.
  Acts begin(bool kept_on, bool kept_armed, bool capable, uint32_t now) {
    capable_ = capable;
    on_ = kept_on && capable;
    armed_ = on_ && kept_armed;
    radio_ = kept_on ? Radio::OFF : Radio::HOME;
    looked_at_ = now;
    begun_at_ = now;
    quiet_ = true;
    if (on_) return {Act::SHOW_ON};
    if (kept_on) { radio_ = Radio::HOME; return {Act::SAVE, Act::RADIO_ON}; }   // kept by a board that has none
    return {};
  }
  bool capable() const { return capable_; }
  bool on() const { return on_; }
  bool armed() const { return armed_; }
  Radio radio() const { return radio_; }
  // How long its own network stays open if nothing more is asked of it; 0 when it is not open.
  uint32_t page_left_ms(uint32_t now) const {
    if (radio_ != Radio::PAGE) return 0;
    const uint32_t gone = now - page_since_;
    return gone >= PAGE_MS ? 0 : PAGE_MS - gone;
  }

  // The bottom button went down or came up.
  Acts button(bool down, uint32_t now) {
    if (down) {
      if (!down_) { down_ = true; down_at_ = now; power_seen_ = false; down_quiet_ = still_quiet(now); }
      return {};
    }
    if (!down_) return {};
    down_ = false;
    if (!capable_) return {};
    // A hold that began in the quiet time is nothing, even when it is let go after it.
    const bool quiet = down_quiet_ || still_quiet(now);
    switch (classify(now - down_at_, power_seen_)) {
      case Press::HOLD: return quiet ? Acts{} : set(!on_, By::BUTTON, now);
      case Press::SHORT: return on_ ? open_page(now) : Acts{};
      default: return {};
    }
  }
  // The power button is being held (told again and again while it is).
  void power_button() { if (down_) power_seen_ = true; }

  Acts set(bool on, By by, uint32_t now) {
    if (!capable_ || on == on_) return {};
    on_ = on;
    armed_ = false;
    misses_ = 0;
    change_ = true;
    change_at_ = now;
    if (on) return {Act::SAVE, Act::SHOW_ON, Act::SAY_ON};
    if (by == By::ITSELF) return {Act::SAVE, Act::SHOW_OFF};   // nobody asked: nothing is said aloud
    return {Act::SAVE, Act::SHOW_OFF, Act::SAY_OFF};
  }
  // Start over: everything kept is being erased.
  void forget() { on_ = armed_ = change_ = false; misses_ = 0; }

  // A short press while travel mode is on: its own network, for the page.
  Acts open_page(uint32_t now) {
    if (!on_ || radio_ == Radio::HOME) return {};   // (HOME: travel mode was switched on a moment ago, the radio follows)
    page_since_ = now;
    if (radio_ == Radio::PAGE) return {Act::SHOW_PAGE};
    radio_ = Radio::PAGE;
    return {Act::PAGE_OPEN, Act::SHOW_PAGE};
  }
  // A phone on the Hatch's own network asked the page something.
  void request(uint32_t now) { if (radio_ == Radio::PAGE) page_since_ = now; }

  // Whether the start's quiet time (QUIET_MS) is still on at `now`. Once over it stays over (tick() says so on every
  // pass), so the millisecond count wrapping after 49 days never opens it again.
  bool still_quiet(uint32_t now) {
    if (quiet_ && now - begun_at_ >= QUIET_MS) quiet_ = false;
    return quiet_;
  }

  // Every pass of the main loop. home_known: a home network is kept on the Hatch.
  Acts tick(uint32_t now, bool external_power, bool home_known) {
    still_quiet(now);
    if (external_power && !powered_) { powered_since_ = now; first_look_ = true; }
    powered_ = external_power;
    Acts acts;
    if (change_ && now - change_at_ >= SETTLE_MS) {
      change_ = false;
      if (on_ && radio_ == Radio::HOME) {
        radio_ = Radio::OFF;
        looked_at_ = now;
        powered_since_ = now;
        first_look_ = true;
        acts.push_back(Act::RADIO_OFF);
      } else if (!on_ && radio_ != Radio::HOME) {
        radio_ = Radio::HOME;
        acts.push_back(Act::RADIO_ON);
      }
      return acts;
    }
    if (!on_ || change_) return acts;
    if (radio_ == Radio::PAGE) {
      if (now - page_since_ >= PAGE_MS) {
        radio_ = Radio::OFF;
        looked_at_ = now;
        acts.push_back(Act::PAGE_CLOSE);
      }
      return acts;
    }
    // Looking costs battery: only on external power (the base or a cable).
    if (radio_ == Radio::OFF && external_power && home_known) {
      const bool due = first_look_ ? now - powered_since_ >= LOOK_FIRST_MS : now - looked_at_ >= LOOK_EVERY_MS;
      if (due) {
        first_look_ = false;
        looked_at_ = now;
        acts.push_back(Act::LOOK);
      }
    }
    return acts;
  }
  // What a look gave.
  Acts looked(bool home_seen, uint32_t now) {
    if (!on_ || radio_ != Radio::OFF) return {};
    if (!home_seen) {
      if (armed_) return {};
      if (++misses_ < ARM_MISSES) return {};
      armed_ = true;
      return {Act::SAVE};
    }
    misses_ = 0;
    if (!armed_) return {};   // still where it was switched on
    Acts acts = set(false, By::ITSELF, now);
    change_ = false;          // nobody is waiting for an answer: at once
    radio_ = Radio::HOME;
    acts.push_back(Act::RADIO_ON);
    return acts;
  }

 protected:
  bool capable_{false}, on_{false}, armed_{false};
  Radio radio_{Radio::HOME};
  bool down_{false}, power_seen_{false}, down_quiet_{false};
  uint32_t down_at_{0};
  bool change_{false};
  uint32_t change_at_{0};
  uint32_t page_since_{0};
  bool powered_{false}, first_look_{false};
  uint32_t powered_since_{0}, looked_at_{0};
  uint8_t misses_{0};
  bool quiet_{false};
  uint32_t begun_at_{0};
};

}  // namespace esphome::hatch_web::travel
