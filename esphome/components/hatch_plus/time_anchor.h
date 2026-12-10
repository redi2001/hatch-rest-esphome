#pragma once
// The time through a restart. The chip keeps its clock through a restart by its slow oscillator, and what it keeps
// can be seconds or minutes out (measured 2026-12-08: 32 s behind after one restart, two minutes ahead after
// another, on a unit whose clock chip had been powered for days). So the Hatch keeps its own anchor where a restart
// leaves it and a power cut does not: the wall clock and, read at the same moment, the count of that oscillator. At
// the next start the time is the anchor's plus what the count has gone on by: only the seconds of the restart are
// measured by the oscillator (to about a hundredth of them), not the days since the power came on.
//
// The time made from an anchor is "kept", not "set": no time source has said it since this start. An anchor is
// taken only when it is whole, not too old, and has not been passed from restart to restart too often without a
// time source in between.
#include <cstdint>

namespace esphome::hatch_plus {
constexpr uint32_t TIME_ANCHOR_MAGIC = 0x48544131;  // HTA1
// The count went on by more than this since the anchor: the Hatch was not merely restarting, and the oscillator is
// not trusted over that long (1 % of five minutes is three seconds).
constexpr uint32_t TIME_ANCHOR_MAX_GAP_MS = 5u * 60000u;
// Restarts in a row that each took the time from the anchor, with no time source in between.
constexpr uint8_t TIME_ANCHOR_HOPS_MAX = 20;
// The oscillator's count is 48 bits wide.
constexpr uint64_t TIME_ANCHOR_TICK_MASK = (1ULL << 48) - 1;
// One count of the oscillator in microseconds, as the chip's calibration gives it: a fixed-point number with 19
// binary places. Between a microsecond and a tenth of a millisecond is an oscillator the chip can have (150 kHz,
// 32 kHz); anything else is no calibration.
constexpr unsigned TIME_ANCHOR_PERIOD_PLACES = 19;
constexpr uint32_t TIME_ANCHOR_PERIOD_MIN = 1u << TIME_ANCHOR_PERIOD_PLACES;
constexpr uint32_t TIME_ANCHOR_PERIOD_MAX = 100u << TIME_ANCHOR_PERIOD_PLACES;
// From this on a wall clock (milliseconds since 1970) has been set at some time (routine.h has the same number as
// WALL_CLOCK_VALID_MS; this header stands alone).
constexpr uint64_t TIME_ANCHOR_WALL_MIN_MS = 1700000000000ULL;

struct TimeAnchor {
  uint32_t magic;
  uint32_t wall_lo, wall_hi;    // the wall clock, milliseconds since 1970
  uint32_t ticks_lo, ticks_hi;  // the oscillator's count at that moment
  uint32_t hops;                // restarts since a time source last set the clock
  uint32_t check;
};
inline uint32_t time_anchor_check(const TimeAnchor &a) {
  uint32_t hash = TIME_ANCHOR_MAGIC;
  const uint32_t fields[] = {a.wall_lo, a.wall_hi, a.ticks_lo, a.ticks_hi, a.hops};
  for (uint32_t value : fields) hash = (hash ^ value) * 16777619u;
  return ~hash;
}
inline uint64_t time_anchor_wall(const TimeAnchor &a) { return (static_cast<uint64_t>(a.wall_hi) << 32) | a.wall_lo; }
inline uint64_t time_anchor_ticks(const TimeAnchor &a) { return (static_cast<uint64_t>(a.ticks_hi) << 32) | a.ticks_lo; }
inline bool valid_time_anchor(const TimeAnchor &a) {
  return a.magic == TIME_ANCHOR_MAGIC && a.check == time_anchor_check(a) && time_anchor_wall(a) >= TIME_ANCHOR_WALL_MIN_MS &&
         time_anchor_ticks(a) <= TIME_ANCHOR_TICK_MASK && a.hops <= TIME_ANCHOR_HOPS_MAX;
}
// Written whole or not at all as far as a reader can tell: the mark goes last, and is taken off first.
inline void set_time_anchor(TimeAnchor &a, uint64_t wall_ms, uint64_t ticks, uint32_t hops) {
  a.magic = 0;
  if (wall_ms < TIME_ANCHOR_WALL_MIN_MS) return;
  a.wall_lo = static_cast<uint32_t>(wall_ms);
  a.wall_hi = static_cast<uint32_t>(wall_ms >> 32);
  ticks &= TIME_ANCHOR_TICK_MASK;
  a.ticks_lo = static_cast<uint32_t>(ticks);
  a.ticks_hi = static_cast<uint32_t>(ticks >> 32);
  a.hops = hops < TIME_ANCHOR_HOPS_MAX ? hops : TIME_ANCHOR_HOPS_MAX;
  a.check = time_anchor_check(a);
  a.magic = TIME_ANCHOR_MAGIC;
}
// What the time is now by the anchor: its wall clock plus what the count has gone on by since, `period` being one
// count in microseconds (see TIME_ANCHOR_PERIOD_PLACES). 0 when it cannot be told: no whole anchor, no calibration,
// a count that stands before the anchor's (it began again: the clock chip lost its power or was reset), one that
// has gone on by more than TIME_ANCHOR_MAX_GAP_MS, or an anchor already passed on TIME_ANCHOR_HOPS_MAX times.
// `gone_ms`, when given, is how long the anchor says it has been.
inline uint64_t time_by_anchor(const TimeAnchor &a, uint64_t ticks_now, uint32_t period, uint32_t *gone_ms = nullptr) {
  if (!valid_time_anchor(a) || a.hops >= TIME_ANCHOR_HOPS_MAX) return 0;
  if (period < TIME_ANCHOR_PERIOD_MIN || period > TIME_ANCHOR_PERIOD_MAX) return 0;
  // The count is 48 bits and wraps (after decades): the difference is taken within those bits, so a count that
  // began again shows as one that has gone on impossibly far.
  const uint64_t ticks = ((ticks_now & TIME_ANCHOR_TICK_MASK) - time_anchor_ticks(a)) & TIME_ANCHOR_TICK_MASK;
  // Within the bound the count fits 32 bits with room to spare (five minutes at a count a microsecond: 3e8), and
  // its product with the period fits 64.
  if (ticks > 0xFFFFFFFFULL) return 0;
  const uint64_t gone_us = (ticks * period) >> TIME_ANCHOR_PERIOD_PLACES;
  if (gone_us > static_cast<uint64_t>(TIME_ANCHOR_MAX_GAP_MS) * 1000u) return 0;
  if (gone_ms != nullptr) *gone_ms = static_cast<uint32_t>(gone_us / 1000u);
  return time_anchor_wall(a) + gone_us / 1000u;
}
}  // namespace esphome::hatch_plus
