#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

// The battery level that is SHOWN (the "Battery" sensor, the Hatch's page, Home Assistant). The level comes from the
// battery's voltage alone: there is no current measurement in a Rest+.
//   - on battery: the original firmware's own figure, with one change in the core's candidate filter: it starts a
//     fresh vote on unplugging and its count is capped (BATTERY_COUNT_CAP), so a figure held while on power no
//     longer lingers for up to 19 minutes after unplugging. Each report the power core accepts carries stock's decision
//     (battery_controller.h: BatteryDecision: a limit, or the candidate filter's answer for a step or a whole
//     percent), and stock's writing rules (battery_apply) are applied to the shown figure. Once the shown figure and
//     the core's agree they stay the same (the same rules on the same decisions); they come to agree at the first
//     write. With nothing shown before, the first figure is stock's curve for the average.
//   - on power while the charger reports charging: the voltage is lifted by the charger and says nothing (stock's
//     figure there is not a battery reading either), so the level rises from the last level shown at a measured
//     rate, never past 99 %;
//   - on power once the charger has stopped reporting charging for a while and the voltage reads near full: 100 %;
//   - when power is removed: as stock, the previous figure stays until stock's rules move it, here the estimate's
//     last value;
//   - on battery the shown figure only ever moves down (not stock: its figure steps back up when the voltage
//     relaxes or wavers at a step's edge, which a draining battery showed five times in one night). A battery off
//     its charger does not gain charge, so a higher figure is never shown until power is back.
// Nothing here switches anything: it only changes a number that is displayed. The indicator lights keep the core's
// own figure.
//
// A restart (every update is one) loses none of this: the shown level is kept in memory that survives a restart
// (BatteryMemory) and taken up again as the previous figure at the first reading after the start. After a real
// power-on that memory holds nothing of use: its owner says so when it attaches it, and it is wiped instead of read.
#include "battery_controller.h"

namespace esphome::hatch_plus_power {

// The shown level as it is kept across a restart. Memory that was never written, or not by this, does not pass
// valid(): the mark, the level's range and a check word all have to agree.
struct BatteryMemory {
  static constexpr uint32_t MARK = 0x42415431;  // "BAT1"
  uint32_t mark;
  float shown;
  uint32_t check;
  static uint32_t check_of(float shown) {
    uint32_t bits = 0;
    std::memcpy(&bits, &shown, sizeof(bits));
    return ~bits ^ MARK;
  }
  bool valid() const {
    return this->mark == MARK && this->check == check_of(this->shown) && std::isfinite(this->shown) &&
           this->shown >= 0.0f && this->shown <= 100.0f;
  }
  void forget() { this->mark = 0; }
};

struct BatteryDisplay {
  // Percent a minute while charging, below and above the point where the charger's current tapers off.
  // The top rate is measured (one Rest+ on its base overnight: from about 85 % the charger reported charging for
  // 5 h 19 min, about 0.047 % a minute). The rate below the taper is a first figure, to be measured on a full charge.
  static constexpr float RATE_BULK = 0.50f, RATE_TOP = 0.05f, TAPER_FROM = 80.0f;
  // Minutes of charging from a shown level until it reads 99 (100 follows when the charger stops): the same rates.
  static constexpr float minutes_to_full(float level) {
    if (level >= 99.0f) return 0.0f;
    if (level >= TAPER_FROM) return (99.0f - level) / RATE_TOP;
    return (TAPER_FROM - (level < 0.0f ? 0.0f : level)) / RATE_BULK + (99.0f - TAPER_FROM) / RATE_TOP;
  }
  static constexpr uint32_t SETTLE_MS = 20000;         // a change of source or of "charging" counts after this long
  static constexpr uint32_t DONE_MS = 300000;          // "not charging" on power for this long, near full: full
  static constexpr float NEAR_FULL = 95.0f;

  float shown = -1.0f;                 // -1: nothing shown yet
  bool powered = false, charging = false;
  uint32_t last_ms = 0, powered_seen_ms = 0, charging_seen_ms = 0, idle_since_ms = 0;
  bool raw_powered = false, raw_charging = false, idle_timing = false;
  // On battery after power was removed (or after a restart): no decision has yet come to the shown figure or
  // below it, so none may raise it.
  bool handover = false;

  // What a sensor is given: the whole percent. A step without a new reading (a report that was not accepted) shows
  // what the last one gave, so that one missed report is not "unknown" and back; "unknown" is for before the first
  // reading and for when there has been none for STALE_MS.
  static constexpr uint32_t STALE_MS = 600000;
  float published(uint32_t now_ms) const {
    return shown < 0.0f || now_ms - last_ms >= STALE_MS ? NAN : std::round(shown);
  }
  // Where the level is kept across a restart, when the owner has such a place (see BatteryMemory). `restarted`:
  // this start is a restart, so what is there may be taken up; after a power-on it is wiped.
  BatteryMemory *memory = nullptr;
  bool take_up = false;
  void attach(BatteryMemory *kept, bool restarted) {
    memory = kept;
    take_up = restarted;
    if (kept != nullptr && !restarted) kept->forget();
  }
  // Nothing is kept before there is something to show.
  float keep_() {
    if (memory != nullptr && shown >= 0.0f) {
      memory->shown = shown;
      memory->check = BatteryMemory::check_of(shown);
      memory->mark = BatteryMemory::MARK;
    }
    return shown;
  }

  // On battery, one accepted report: stock's rules applied to the shown figure.
  void on_battery_(const BatteryDecision &decision) {
    if (decision.kind == BatteryDecision::NONE) return;
    const uint16_t figure = uint16_t(std::lround(shown));
    if (handover && decision.value <= figure) handover = false;
    const uint16_t next = battery_apply(decision, figure, true);
    // On battery the figure only falls: a higher one is the voltage relaxing or wavering at a step's edge, not charge.
    if (next < figure) shown = next;
  }

  // curve: stock's percentage of the core's average (battery_curve_percent, 0..100), used before anything is shown
  // and for "near full". decision: what the core's accepted report decided (BatteryState::decision). Returns the
  // percent to show.
  float update(uint32_t now_ms, float curve, const BatteryDecision &decision, bool on_power, bool charger_charging) {
    if (curve < 0.0f) curve = 0.0f;
    if (curve > 100.0f) curve = 100.0f;
    if (shown < 0.0f) {
      // The first reading: the curve (stock's own figure for the average). On power while charging the voltage
      // reads high: all that is known is "not full".
      powered = raw_powered = on_power; charging = raw_charging = on_power && charger_charging;
      powered_seen_ms = charging_seen_ms = last_ms = now_ms; idle_timing = false;
      handover = false;
      shown = charging && curve > 99.0f ? 99.0f : curve;
      // ... unless the level from before a restart is there: it is the previous figure. Never "full" while the
      // charger still charges; on battery stock's rules move it from there, never up until they reach it.
      if (take_up && memory != nullptr && memory->valid()) {
        shown = charging && memory->shown > 99.0f ? 99.0f : memory->shown;
        handover = !on_power;
        if (!on_power) on_battery_(decision);
      }
      return keep_();
    }
    const float minutes = float(now_ms - last_ms) / 60000.0f;
    last_ms = now_ms;
    // A source or a charger flag that flickers (a nudge on the base, the charger's top-up check) is not a change.
    if (on_power != raw_powered) { raw_powered = on_power; powered_seen_ms = now_ms; }
    if (raw_powered != powered && now_ms - powered_seen_ms >= SETTLE_MS) {
      powered = raw_powered; idle_timing = false;
      handover = !powered;
    }
    const bool chg = on_power && charger_charging;
    if (chg != raw_charging) { raw_charging = chg; charging_seen_ms = now_ms; }
    if (raw_charging != charging && now_ms - charging_seen_ms >= SETTLE_MS) { charging = raw_charging; idle_timing = false; }

    if (!powered) {
      on_battery_(decision);
    } else if (charging) {
      shown += (shown < TAPER_FROM ? RATE_BULK : RATE_TOP) * minutes;
      if (shown > 99.0f) shown = 99.0f;
    } else {
      // On power, the charger not charging: full when the voltage agrees and it has lasted; otherwise it holds
      // (a charge held back, for example by temperature, is not a full battery).
      if (!idle_timing) { idle_timing = true; idle_since_ms = now_ms; }
      if (curve >= NEAR_FULL && now_ms - idle_since_ms >= DONE_MS) shown = 100.0f;
    }
    if (shown < 0.0f) shown = 0.0f;
    if (shown > 100.0f) shown = 100.0f;
    return keep_();
  }
};

}  // namespace esphome::hatch_plus_power
