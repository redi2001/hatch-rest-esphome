#pragma once
#include <array>
#include <cstdint>
#include "history_policy.h"

// Stock 7.1.645 battery core, also used by the opt-in ESPHome runtime.
// Evidence: work/riotplus645/power-cfg.txt, 401d5f3a..658b.
namespace esphome::hatch_plus_power {
// What one accepted report decided, before it was compared with the figure already reported: the shown level
// (battery_display.h) applies the same rules to its own figure. LIMIT: the average was at or beyond one of the two
// limits (0 % at or below 3,379 mV, 100 % at or above 4,100 mV): written directly, the candidate filter not fed.
// ROUNDED: the filter's answer for a 5-point step (10..95), written when 4 or more points from the figure.
// UNROUNDED: the filter's answer for a whole percent (0..10, 95..99), written only downwards on battery and only
// upwards on external power.
struct BatteryDecision {
  enum Kind : uint8_t { NONE, LIMIT, ROUNDED, UNROUNDED };
  Kind kind = NONE;
  uint16_t value = 0;
};
// Stock's two writing rules for a figure (`on_battery`: source flag 2). The core and the shown level both use it.
inline uint16_t battery_apply(const BatteryDecision &d, uint16_t figure, bool on_battery) {
  switch (d.kind) {
    case BatteryDecision::LIMIT: return d.value;
    case BatteryDecision::ROUNDED: {
      const int delta = int(figure) - int(d.value);
      return delta >= 4 || delta <= -4 ? d.value : figure;
    }
    case BatteryDecision::UNROUNDED:
      return (d.value < figure && on_battery) || (d.value > figure && !on_battery) ? d.value : figure;
    default: return figure;
  }
}
// The history is seeded (all 64 entries set to the reading) when `initialized` is false: at the first reading and,
// through the source step (source_controller.h clears flag_907c, power_controller.h copies it here), on the pass
// that finds the Hatch on battery, which is also the first reading of the battery ADC (stock 0x401d7507..7514).
struct BatteryState {
  std::array<uint16_t, 64> samples{};
  uint16_t index = 0;
  uint32_t total = 0;
  bool initialized = false;
  uint16_t reported = 0;
  bool critical = false;
  uint8_t external_critical_latch = 0;
  uint8_t comparator_index = 255;
  uint32_t accepted = 0, count = 0;
  uint8_t updated = 0;
  uint32_t deadline = 0;
  BatteryDecision decision{};   // the last accepted report's (not kept anywhere)
};
// Stock's candidate filter (0x401d6b34): at a count of 0 the incoming candidate is taken and counted once; otherwise
// a match counts up, a mismatch down, and the candidate held is returned. From a count C it takes C mismatches (of
// any values) and one call more for a new candidate to be taken. An incoming candidate outside 11..94 first cuts
// the count to 5.
constexpr uint32_t BATTERY_COUNT_CAP = 33;
inline uint32_t battery_candidate(BatteryState &s, uint32_t candidate) {
  if (candidate - 11 > 83 && s.count >= 6) s.count = 5;
  if (s.count) {
    uint32_t result = s.accepted;
    s.count += result == candidate ? 1 : uint32_t(-1);
    return result;
  }
  s.accepted = candidate; s.count = 1; return candidate;
}
// Stock's percentage for an average in mV: 100 above 4,099, 0 at or below 3,379, between them about
// 100 * (mV - 3380) / 720 in the stock integer arithmetic, put on 5-point steps where that gives 11 to 94.
struct BatteryCurvePoint {
  uint32_t intermediate = 0, candidate = 0;
  bool rounded = false;
};
// Only for 3,380..4,099 mV (the range between the two limits).
inline BatteryCurvePoint battery_curve_point(uint16_t average) {
  BatteryCurvePoint p;
  p.intermediate = 100U * average - 338000U;
  p.candidate = (uint64_t(p.intermediate >> 4) * 0x05b05b06U) >> 32;
  p.rounded = p.intermediate <= 0x10b2f && p.candidate >= 11 && p.candidate <= 94;
  if (p.rounded) p.candidate = ((((uint64_t(p.candidate + 2) * 0xcccccccdU) >> 32) >> 2) & 65535) * 5;
  return p;
}
// The curve alone, without the core's persistence and direction filters.
inline uint8_t battery_curve_percent(uint16_t average) {
  if (average > 4099) return 100;
  if (average <= 3379) return 0;
  return uint8_t(battery_curve_point(average).candidate);
}
// io.read() returns 0/1 or -1 on error; io.reference(setting) returns success.
// Failed transport preserves the last successful reference, not a rollback.
template<class IO> bool battery_measure(BatteryState &s, IO &io, bool force_low, uint16_t &raw) {
  auto write = [&](uint8_t index) {
    if (!io.reference(42 + index)) return false;
    s.comparator_index = index; return true;
  };
  if (s.comparator_index == 255 && !write(10)) return false;
  int high = io.read();
  if (high < 0) return false;
  uint16_t value = 0;
  if (high) {
    if (s.comparator_index == 20) value = 4232;
    else for (unsigned i = s.comparator_index + 1; i <= 20; ++i) {
      if (!write(i)) return false;
      high = io.read(); if (high < 0) return false;
      if (!high) {
        if (!write(i - 1)) return false;
        value = 2952 + 64 * s.comparator_index; break;
      }
      if (i == 20) value = 2952 + 64 * i;
    }
  } else {
    if (s.comparator_index == 0) value = 2952;
    else for (int i = s.comparator_index - 1; i >= 0; --i) {
      if (!write(i)) return false;
      high = io.read(); if (high < 0) return false;
      if (high || i == 0) { value = 2952 + 64 * i; break; }
    }
  }
  raw = force_low ? 2952 : value; return true;
}
// This covers reporting and the false-reading reset decision, not later shutdown.
// io.reset() returns success. All constants are literal stock arithmetic.
// The stock application mutex gates reporting, not history. Exactly 1 means
// acquired; every acquired path releases it. A private, single-owner adapter may
// explicitly map this to a successful no-op ownership boundary.
// True means this visit accepted a report (including an unchanged percentage).
template<class IO, class Provider> bool battery_sample_dynamic(BatteryState &s, uint16_t raw, uint8_t flags,
                                                               Provider &provider, IO &io,
                                                               HistoryPolicy history_policy = HistoryPolicy::STOCK_NEXT_SLOT) {
  if (!s.initialized) {
    // Not stock: the candidate filter starts a fresh vote here too. Stock keeps the count built up while on power
    // (it grows by one a reading while the figure holds), so after unplugging it took up to 19 minutes of readings
    // to let the battery's own figure through.
    s.samples.fill(raw); s.total = uint32_t(raw) << 6; s.initialized = true; s.count = 0;
  }
  const uint16_t overwritten = s.samples[s.index];
  s.samples[s.index] = raw; s.index = (s.index + 1) & 63;
  const uint16_t removed = history_policy == HistoryPolicy::ROLLING_SUM ? overwritten : s.samples[s.index];
  s.total = s.total - removed + raw;
  if (provider.battery_report_lock() != 1) return false;
  uint16_t average = (s.total >> 6) & 65535;
  if (raw == 2952 || (raw == 4232 && average <= 4099)) {
    if ((flags & 5) && !provider.reset_guard() && io.reset()) s.comparator_index = 255;
    provider.battery_report_unlock();
    return false;
  }
  // 0x401d6cc4: the limits bypass the filter; between them the filter's answer is written by stock's two rules.
  if (average > 4099) s.decision = {BatteryDecision::LIMIT, 100};
  else if (average <= 3379) s.decision = {BatteryDecision::LIMIT, 0};
  else {
    const BatteryCurvePoint point = battery_curve_point(average);
    if (!point.rounded && point.intermediate > 0x10b2f) s.external_critical_latch = 0;
    const uint32_t result = battery_candidate(s, point.candidate);
    // Not stock: the count is held to BATTERY_COUNT_CAP, so a lasting change goes through within about 30 s of
    // readings (0.9 s apart) however long the figure held before, while a few odd readings still do not move it.
    if (s.count > BATTERY_COUNT_CAP) s.count = BATTERY_COUNT_CAP;
    s.decision = {point.rounded ? BatteryDecision::ROUNDED : BatteryDecision::UNROUNDED, uint16_t(result)};
  }
  s.reported = battery_apply(s.decision, s.reported, (flags & 2) != 0);
  s.critical = average <= 3330;
  s.updated = 1; s.deadline = provider.tick() + 3600000U;
  provider.battery_report_unlock();
  return true;
}
template<class IO> bool battery_sample(BatteryState &s, uint16_t raw, uint8_t flags,
                                      int report_lock_result, uint32_t reset_guard, uint32_t now, IO &io,
                                       HistoryPolicy history_policy = HistoryPolicy::STOCK_NEXT_SLOT) {
  struct Provider {
    int report_lock_result;
    uint32_t guard_value, now_value;
    int battery_report_lock() { return report_lock_result; }
    void battery_report_unlock() {}
    uint32_t reset_guard() { return guard_value; }
    uint32_t tick() { return now_value; }
  } provider{report_lock_result, reset_guard, now};
  return battery_sample_dynamic(s, raw, flags, provider, io, history_policy);
}
}  // namespace esphome::hatch_plus_power
