#include "esphome/components/hatch_plus_power/battery_display.h"
#include "esphome/components/hatch_plus_power/battery_controller.h"
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <random>
using namespace esphome::hatch_plus_power;

static bool near(float a, float b, float tol = 0.6f) { return std::fabs(a - b) <= tol; }

// A value the original firmware can show: a whole percent up to 10 and from 95, a multiple of 5 between.
static bool on_stock_grid(float v) {
  if (v != std::round(v) || v < 0.0f || v > 100.0f) return false;
  return v <= 10.0f || v >= 95.0f || int(v) % 5 == 0;
}

struct IO { bool reset() { return true; } };

// The power core's battery path and the display together, one report about every 900 ms as on the unit. On power
// the reading is the comparator's (64 mV steps up to 4,232); on battery the ADC's. The pass that finds the Hatch on
// battery seeds the history, as the source step does (tests/host/power_controller_test.cpp: test_seed_on_battery).
struct Rig {
  IO io;
  BatteryState core;
  BatteryDisplay d;
  uint32_t t = 0;
  bool was_on_power = false, any = false;
  float last_curve = -1.0f;
  void step(float mv, bool on_power, bool charging) {
    uint16_t raw;
    if (on_power) {
      int i = int((mv - 2952.0f) / 64.0f);
      raw = uint16_t(i >= 20 ? 4232 : 2952 + 64 * (i < 0 ? 0 : i));
    } else {
      raw = uint16_t(mv);
      if (any && was_on_power) core.initialized = false;
    }
    was_on_power = on_power; any = true;
    const uint8_t flags = on_power ? 1 : 2;
    if (battery_sample(core, raw, flags, 1, 0, t, io, HistoryPolicy::ROLLING_SUM)) {
      last_curve = battery_curve_percent(uint16_t((core.total >> 6) & 65535));
      d.update(t, last_curve, core.decision, on_power, charging);
    }
    t += 900;
  }
};

// One report of a steady average (the history full of it), on battery or not.
static BatteryDecision report(BatteryState &s, uint16_t mv, bool on_battery) {
  IO io;
  s.samples.fill(mv); s.total = uint32_t(mv) << 6; s.initialized = true;
  assert(battery_sample(s, mv, on_battery ? 2 : 1, 1, 0, 0, io, HistoryPolicy::ROLLING_SUM));
  return s.decision;
}

int main() {
  const uint32_t S = 1000;
  {  // The step table (inclusive mV) and the whole percents at both ends, at every millivolt.
    struct Row { unsigned from, to, pct; };
    const Row rows[] = {{3460, 3473, 10}, {3474, 3509, 15}, {3510, 3545, 20}, {3546, 3581, 25}, {3582, 3617, 30},
                        {3618, 3653, 35}, {3654, 3689, 40}, {3690, 3725, 45}, {3726, 3761, 50}, {3762, 3797, 55},
                        {3798, 3833, 60}, {3834, 3869, 65}, {3870, 3905, 70}, {3906, 3941, 75}, {3942, 3977, 80},
                        {3978, 4013, 85}, {4014, 4049, 90}, {4050, 4063, 95}};
    for (const Row &r : rows)
      for (unsigned mv = r.from; mv <= r.to; mv++) {
        const BatteryCurvePoint p = battery_curve_point(uint16_t(mv));
        assert(p.rounded && p.candidate == r.pct && battery_curve_percent(uint16_t(mv)) == r.pct);
      }
    for (unsigned mv = 3380; mv <= 3459; mv++) {
      const BatteryCurvePoint p = battery_curve_point(uint16_t(mv));
      assert(!p.rounded && p.candidate == 100 * (mv - 3380) / 720 && p.candidate <= 10);
    }
    for (unsigned mv = 4064; mv <= 4099; mv++) {
      const BatteryCurvePoint p = battery_curve_point(uint16_t(mv));
      assert(!p.rounded && p.candidate == 100 * (mv - 3380) / 720 && p.candidate >= 95 && p.candidate <= 99);
    }
    assert(battery_curve_percent(4100) == 100 && battery_curve_percent(4232) == 100);
    assert(battery_curve_percent(3379) == 0 && battery_curve_percent(2952) == 0);
    for (unsigned mv = 3300; mv < 4300; mv++) assert(on_stock_grid(battery_curve_percent(uint16_t(mv))));
  }
  {  // The candidate filter: from a count C, C mismatches (of any values) and one call more take a new candidate.
    for (uint32_t c : {1u, 2u, 5u, 9u, 40u}) {
      BatteryState s;
      assert(battery_candidate(s, 50) == 50 && s.count == 1);
      for (uint32_t i = 1; i < c; i++) assert(battery_candidate(s, 50) == 50);
      assert(s.count == c);
      for (uint32_t i = 0; i < c; i++) assert(battery_candidate(s, i % 2 ? 45 : 40) == 50);
      assert(s.count == 0);
      assert(battery_candidate(s, 35) == 35 && s.count == 1 && s.accepted == 35);
    }
    // A match in between counts up again.
    BatteryState s;
    battery_candidate(s, 60); battery_candidate(s, 60);        // count 2
    assert(battery_candidate(s, 55) == 60 && battery_candidate(s, 60) == 60 && s.count == 2);
    // An incoming candidate outside 11..94 first cuts the count to 5; inside it does not.
    for (uint32_t outside : {0u, 5u, 10u, 95u, 97u, 99u}) {
      BatteryState o;
      for (int i = 0; i < 100; i++) battery_candidate(o, 50);
      assert(o.count == 100);
      assert(battery_candidate(o, outside) == 50 && o.count == 4);
      for (int i = 0; i < 4; i++) assert(battery_candidate(o, outside) == 50);
      assert(battery_candidate(o, outside) == outside);
    }
    for (uint32_t inside : {11u, 45u, 94u}) {
      BatteryState o;
      for (int i = 0; i < 100; i++) battery_candidate(o, 50);
      assert(battery_candidate(o, inside) == 50 && o.count == 99);
    }
    BatteryState low;                                            // a count under 5 is not raised
    battery_candidate(low, 50); battery_candidate(low, 50);
    assert(battery_candidate(low, 97) == 50 && low.count == 1);
  }
  {  // Not stock: unplugging starts a fresh vote, and a held figure gives way within BATTERY_COUNT_CAP + 1 readings.
    BatteryState s;
    for (int i = 0; i < 2000; i++) report(s, 3800, false);                 // hours on power at 60
    assert(s.reported == 60 && s.count == BATTERY_COUNT_CAP);
    s.initialized = false;                                                  // unplugged: history and vote start over
    IO io;
    assert(battery_sample(s, 3700, 2, 1, 0, 0, io, HistoryPolicy::ROLLING_SUM));
    assert(s.reported == 45 && s.count == 1);
    BatteryState held;
    for (int i = 0; i < 2000; i++) report(held, 3800, true);
    int readings = 0;
    while (held.reported == 60 && readings < 200) { report(held, 3700, true); readings++; }
    assert(held.reported == 45 && readings == int(BATTERY_COUNT_CAP) + 1);
  }
  {  // The writing rules. Rounded: 4 points or more from the figure, either way, on battery or not.
    BatteryState s;
    assert(report(s, 3800, true).kind == BatteryDecision::ROUNDED && s.reported == 60);   // 0 -> 60
    for (bool on_battery : {true, false}) {
      for (unsigned figure : {57u, 63u, 60u}) { s.reported = figure; s.count = 0; report(s, 3800, on_battery); assert(s.reported == figure); }
      for (unsigned figure : {56u, 64u, 55u, 20u, 100u}) { s.reported = figure; s.count = 0; report(s, 3800, on_battery); assert(s.reported == 60); }
    }
    // Unrounded: down only on battery, up only on external power.
    BatteryState u;
    u.reported = 99; assert(report(u, 4080, true).kind == BatteryDecision::UNROUNDED && u.decision.value == 97 && u.reported == 97);
    u.reported = 90; u.count = 0; report(u, 4080, true); assert(u.reported == 90);
    u.reported = 90; u.count = 0; report(u, 4080, false); assert(u.reported == 97);
    u.reported = 99; u.count = 0; report(u, 4080, false); assert(u.reported == 99);
    u.reported = 9; u.count = 0; report(u, 3420, true); assert(u.decision.value == 5 && u.reported == 5);
    u.reported = 2; u.count = 0; report(u, 3420, true); assert(u.reported == 2);
    u.reported = 2; u.count = 0; report(u, 3420, false); assert(u.reported == 5);
    // The limits bypass the filter: written directly, either way, the filter left as it was.
    for (bool on_battery : {true, false}) {
      BatteryState l;
      for (int i = 0; i < 30; i++) report(l, 3800, on_battery);
      const uint32_t count = l.count, accepted = l.accepted;
      assert(report(l, 4100, on_battery).kind == BatteryDecision::LIMIT && l.reported == 100);
      assert(l.count == count && l.accepted == accepted);
      assert(report(l, 3379, on_battery).kind == BatteryDecision::LIMIT && l.reported == 0);
      assert(l.count == count && l.accepted == accepted);
      assert(report(l, 4099, on_battery).kind == BatteryDecision::UNROUNDED);
      BatteryState m; assert(report(m, 3380, on_battery).kind == BatteryDecision::UNROUNDED);
    }
  }
  // A discharge from 4,180 to 3,350 mV with noise, through the core, starting on battery: the shown level never
  // rises, stays on stock's grid, and is the core's figure or (where the core's wavers up at a step's edge, or the
  // load comes off) at most a step or two under it; with the light and sound coming on and off or not.
  for (const bool load_toggles : {false, true}) {
    std::mt19937 rng(7);
    std::normal_distribution<float> noise(0.0f, 15.0f);
    Rig r;
    for (int i = 0;; i++) {
      float mv = 4180.0f - i * 0.025f;                            // about 0.9 V over nine hours
      if (mv < 3350.0f) break;
      if (load_toggles && (i / 2000) % 2 == 1) mv -= 40.0f;
      const float was = r.d.shown;
      r.step(mv + noise(rng), false, false);
      assert(on_stock_grid(r.d.shown) && (was < 0.0f || r.d.shown <= was));
      assert(r.d.shown <= float(r.core.reported) && float(r.core.reported) - r.d.shown <= (load_toggles ? 10.0f : 5.0f));
    }
    assert(r.d.shown == 0.0f);
  }
  {  // The millisecond clock wrapping (49 days) is an ordinary step.
    BatteryDisplay d; uint32_t t = 0xFFFFFF00u;
    d.update(t, 80, {BatteryDecision::ROUNDED, 80}, false, false);
    for (int i = 0; i < 70; i++) d.update(t += S, 70, {BatteryDecision::ROUNDED, 70}, false, false);
    assert(d.shown == 70.0f);
  }
  {  // Plugged in at 40 %: the estimate rises from 40 at the bulk rate, not to what the lifted voltage says. The
     // charger lifts the voltage from 3,950 to 4,200 mV over the hour (the comparator follows it through the steps).
    Rig r;
    for (int i = 0; i < 2000; i++) r.step(3670.0f, false, false);     // 40 % on battery
    assert(r.d.shown == 40.0f && r.core.reported == 40);
    for (int i = 0; i < 4000; i++) r.step(3950.0f + 250.0f * i / 4000.0f, true, true);
    assert(r.d.charging && near(r.d.shown, 40.0f + 60 * BatteryDisplay::RATE_BULK, 1.5f));
    // Taken off again after that hour, the battery at about 60 % (3,810 mV) once it has rested: the previous level
    // stays until stock's rules move it, never up, and then it is stock's figure.
    const float at_unplug = r.d.shown;
    bool met = false;
    for (int i = 0; i < 4000; i++) {
      r.step(3810.0f + 200.0f * std::exp(-i / 400.0f), false, false);
      assert(r.d.shown <= std::round(at_unplug));
      if (r.d.shown == float(r.core.reported)) met = true;
      if (met) assert(r.d.shown == float(r.core.reported));
    }
    assert(met && r.d.shown == 60.0f);
  }
  {  // Unplugged at "99 %", the voltage relaxing from the charger's 4,232 to 4,050 mV over twenty minutes: never above
     // 99, never up, then stock's figure.
    Rig r;
    for (int i = 0; i < 20200; i++) r.step(4232.0f, true, true);     // five hours: the estimate is at its cap
    assert(r.d.shown == 99.0f);
    float previous = r.d.shown;
    for (int i = 0; i < 6000; i++) {
      r.step(4050.0f + 130.0f * std::exp(-i / 1300.0f), false, false);
      assert(r.d.shown <= previous && r.d.shown <= 99.0f);
      previous = r.d.shown;
    }
    assert(r.d.shown == float(r.core.reported) && r.d.shown == 95.0f);
  }
  {  // Full (the charger done), then unplugged: 100 until stock's rules move it, then stock's figure.
    Rig r;
    for (int i = 0; i < 2000; i++) r.step(4232.0f, true, true);
    for (int i = 0; i < 1000; i++) r.step(4232.0f, true, false);
    assert(r.d.shown == 100.0f);
    for (int i = 0; i < 12000; i++) {
      r.step(4150.0f - i * 0.02f, false, false);
      assert(r.d.shown <= 100.0f);
      if (i > 30) assert(r.d.shown == float(r.core.reported));
    }
    assert(on_stock_grid(r.d.shown) && r.d.shown < 90.0f);
  }
  {  // The previous figure stays at first (the source counts after SETTLE_MS), then stock's rules on it: a decision
     // 2 points away is not written, one 4 points away is; a higher one waits until a decision has come down to it.
    BatteryDisplay d; uint32_t t = 0;
    d.update(t, 87, {BatteryDecision::LIMIT, 100}, true, true);
    for (int i = 0; i < 6; i++) d.update(t += 5 * S, 100, {BatteryDecision::LIMIT, 100}, true, true);
    d.shown = 87.3f;
    for (int i = 0; i < 19; i++) d.update(t += S, 0, {BatteryDecision::LIMIT, 0}, false, false);
    assert(near(d.shown, 87.3f, 0.1f));                              // not yet on battery
    for (int i = 0; i < 600; i++) d.update(t += S, 100, {BatteryDecision::LIMIT, 100}, false, false);
    assert(near(d.shown, 87.3f, 0.1f) && d.handover);                // no rise while handing over
    d.update(t += S, 90, {BatteryDecision::ROUNDED, 90}, false, false);
    assert(near(d.shown, 87.3f, 0.1f) && d.handover);
    d.update(t += S, 85, {BatteryDecision::ROUNDED, 85}, false, false);
    assert(near(d.shown, 87.3f, 0.1f) && !d.handover);               // came down to it: 2 points away, not written
    d.update(t += S, 95, {BatteryDecision::ROUNDED, 95}, false, false);
    assert(near(d.shown, 87.3f, 0.1f));                              // on battery the figure never goes up
    d.update(t += S, 97, {BatteryDecision::UNROUNDED, 97}, false, false);
    assert(near(d.shown, 87.3f, 0.1f));
    d.update(t += S, 80, {BatteryDecision::ROUNDED, 80}, false, false);
    assert(d.shown == 80.0f);                                        // down: stock's rules
    d.update(t += S, 85, {BatteryDecision::ROUNDED, 85}, false, false);
    assert(d.shown == 80.0f);                                        // a step back up at the edge is not shown
    d.update(t += S, 9, {BatteryDecision::UNROUNDED, 9}, false, false);
    assert(d.shown == 9.0f);
  }
  {  // A dropout of the base for a few seconds changes nothing shown (neither the estimate nor stock's rules).
    Rig r;
    for (int i = 0; i < 2000; i++) r.step(3670.0f, false, false);
    for (int i = 0; i < 3000; i++) r.step(3950.0f + 200.0f * i / 3000.0f, true, true);
    const float before = r.d.shown;
    for (int i = 0; i < 4; i++) r.step(3700.0f, false, false);
    for (int i = 0; i < 100; i++) r.step(4150.0f, true, true);
    assert(before < BatteryDisplay::TAPER_FROM && r.d.charging && !r.d.handover);
    assert(near(r.d.shown, before + BatteryDisplay::RATE_BULK * 104 * 0.9f / 60.0f, 0.05f));   // the estimate went on
  }
  {  // A restart: the figure kept is the previous one. On battery stock's rules move it (never up until reached).
    BatteryMemory kept{};
    BatteryDisplay a; a.attach(&kept, false);
    a.update(0, 70, {BatteryDecision::ROUNDED, 70}, false, false);
    assert(kept.valid() && kept.shown == 70.0f);
    BatteryDisplay b; b.attach(&kept, true);
    assert(b.update(0, 80, {BatteryDecision::ROUNDED, 80}, false, false) == 70.0f && b.handover);
    assert(b.update(900, 65, {BatteryDecision::ROUNDED, 65}, false, false) == 65.0f && !b.handover);
    BatteryDisplay c; c.attach(&kept, true);                          // on power while charging: never full
    kept.shown = 100.0f; kept.check = BatteryMemory::check_of(100.0f);
    assert(c.update(0, 100, {BatteryDecision::LIMIT, 100}, true, true) == 99.0f);
    BatteryDisplay e; e.attach(&kept, false);                          // a power-on: nothing taken up
    assert(!kept.valid() && e.update(0, 55, {BatteryDecision::ROUNDED, 55}, false, false) == 55.0f);
  }
  {  // After a charge the core never saw (the average above 4,099 mV from the first reading on power), stock's
     // core went back to the level from before it until its candidate filter drained. Ours starts a fresh vote on
     // unplugging and caps the count, so it never shows that old level. The shown level goes from 100 to 97.
    Rig r;
    for (int i = 0; i < 2000; i++) r.step(3670.0f, false, false);
    for (int i = 0; i < 12000; i++) r.step(4232.0f, true, true);
    for (int i = 0; i < 12000; i++) r.step(4232.0f, true, false);
    assert(r.d.shown == 100.0f);
    bool core_went_back = false;
    for (int i = 0; i < 1500; i++) {
      r.step(4080.0f, false, false);
      if (r.core.reported == 40) core_went_back = true;
      assert(r.d.shown >= 97.0f);
    }
    assert(!core_went_back && r.d.shown == 97.0f);
    // Down into the 5-point steps both write the filter's answer: from there they are the same.
    for (int i = 0; i < 4000; i++) r.step(3900.0f, false, false);
    assert(r.d.shown == float(r.core.reported));
  }
  return 0;
}
