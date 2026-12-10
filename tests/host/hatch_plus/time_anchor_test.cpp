// The time through a restart (time_anchor.h): the anchor's own arithmetic. An anchor is the wall clock and the slow
// oscillator's count read together; the time after a restart is the anchor's plus what the count went on by.
#include "time_anchor.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
using namespace esphome::hatch_plus;
static const uint64_t WALL = 1796000000123ULL;
// One count in microseconds with 19 binary places: 150 kHz is 6.667 us.
static uint32_t period_of(double hz) { return static_cast<uint32_t>(1e6 / hz * (1u << TIME_ANCHOR_PERIOD_PLACES)); }
static uint64_t counts(double hz, double seconds) { return static_cast<uint64_t>(hz * seconds); }
static int64_t off(uint64_t got, uint64_t want) { return static_cast<int64_t>(got) - static_cast<int64_t>(want); }
int main() {
  const double HZ = 150000.0;
  const uint32_t period = period_of(HZ);
  // A restart of nine seconds, days after the power came on: the time is the anchor's plus nine seconds, to the
  // millisecond, wherever the count stands.
  for (uint64_t at : {counts(HZ, 0.0), counts(HZ, 0.01), counts(HZ, 86400.0), counts(HZ, 30 * 86400.0), counts(HZ, 20 * 365 * 86400.0)}) {
    TimeAnchor a{};
    set_time_anchor(a, WALL, at, 0);
    assert(valid_time_anchor(a));
    uint32_t gone = 0;
    const uint64_t now = time_by_anchor(a, at + counts(HZ, 9.0), period, &gone);
    assert(now != 0 && off(now, WALL + 9000) >= -2 && off(now, WALL + 9000) <= 2);
    assert(gone >= 8998 && gone <= 9002);
    // No time at all has passed.
    assert(time_by_anchor(a, at, period) == WALL);
  }
  // The oscillator a hundredth off from what the calibration says: a hundredth of the restart, not of the days.
  {
    TimeAnchor a{};
    const uint64_t at = counts(HZ, 12 * 86400.0);
    set_time_anchor(a, WALL, at, 0);
    const uint64_t now = time_by_anchor(a, at + counts(HZ * 1.01, 9.0), period);
    assert(off(now, WALL + 9000) >= 85 && off(now, WALL + 9000) <= 95);
  }
  // A 32 kHz crystal's count.
  {
    TimeAnchor a{};
    set_time_anchor(a, WALL, 5000, 0);
    const uint64_t now = time_by_anchor(a, 5000 + 32768 * 9, period_of(32768.0));
    assert(off(now, WALL + 9000) >= -2 && off(now, WALL + 9000) <= 2);
  }
  // The count is 48 bits wide and wraps: an anchor just before the wrap, a start just after it.
  {
    TimeAnchor a{};
    const uint64_t at = TIME_ANCHOR_TICK_MASK - counts(HZ, 4.0);
    set_time_anchor(a, WALL, at, 0);
    const uint64_t now = time_by_anchor(a, (at + counts(HZ, 9.0)) & TIME_ANCHOR_TICK_MASK, period);
    assert(now != 0 && off(now, WALL + 9000) >= -2 && off(now, WALL + 9000) <= 2);
    // Bits above the 48 in what is read are not the count's.
    assert(time_by_anchor(a, ((at + counts(HZ, 9.0)) & TIME_ANCHOR_TICK_MASK) | (1ULL << 50), period) == now);
  }
  // The count began again (the clock chip lost its power, or was reset): it stands before the anchor's.
  {
    TimeAnchor a{};
    set_time_anchor(a, WALL, counts(HZ, 3600.0), 0);
    assert(time_by_anchor(a, counts(HZ, 2.0), period) == 0);
    assert(time_by_anchor(a, counts(HZ, 3600.0) - 1, period) == 0);
  }
  // Older than the bound: up to five minutes is a restart, more is not.
  {
    TimeAnchor a{};
    set_time_anchor(a, WALL, 777, 0);
    assert(time_by_anchor(a, 777 + counts(HZ, 299.0), period) != 0);
    assert(time_by_anchor(a, 777 + counts(HZ, 301.0), period) == 0);
    assert(time_by_anchor(a, 777 + counts(HZ, 3600.0), period) == 0);
    assert(time_by_anchor(a, 777 + counts(HZ, 40 * 86400.0), period) == 0);   // more counts than 32 bits hold
    uint32_t gone = 12345;
    assert(time_by_anchor(a, 777 + counts(HZ, 301.0), period, &gone) == 0 && gone == 12345);
  }
  // No anchor: memory as a power-on leaves it (anything), all zeroes, all ones.
  {
    TimeAnchor a;
    for (int fill : {0x00, 0xFF, 0xA5, 0x5A}) {
      std::memset(&a, fill, sizeof(a));
      assert(!valid_time_anchor(a) && time_by_anchor(a, 1000000, period) == 0);
    }
  }
  // A damaged anchor: any one bit of it turned over.
  {
    TimeAnchor a{};
    set_time_anchor(a, WALL, 123456789, 3);
    assert(time_by_anchor(a, 123456789 + 1000, period) != 0);
    for (size_t bit = 0; bit < sizeof(a) * 8; bit++) {
      TimeAnchor b = a;
      reinterpret_cast<unsigned char *>(&b)[bit / 8] ^= static_cast<unsigned char>(1u << (bit % 8));
      assert(!valid_time_anchor(b) && time_by_anchor(b, 123456789 + 1000, period) == 0);
    }
  }
  // A wall clock that was never set is not anchored, and takes a whole anchor away.
  {
    TimeAnchor a{};
    set_time_anchor(a, WALL, 1, 0);
    set_time_anchor(a, 5000, 2, 0);
    assert(!valid_time_anchor(a));
    set_time_anchor(a, 0, 2, 0);
    assert(!valid_time_anchor(a));
  }
  // No calibration, or one no oscillator has.
  {
    TimeAnchor a{};
    set_time_anchor(a, WALL, 10, 0);
    assert(time_by_anchor(a, 10 + 1000, 0) == 0);
    assert(time_by_anchor(a, 10 + 1000, TIME_ANCHOR_PERIOD_MIN - 1) == 0);
    assert(time_by_anchor(a, 10 + 1000, TIME_ANCHOR_PERIOD_MAX + 1) == 0);
    assert(time_by_anchor(a, 10 + 1000, 0xFFFFFFFFu) == 0);
  }
  // Passed from restart to restart without a time source: so often and no more.
  {
    TimeAnchor a{};
    uint64_t wall = WALL, at = 1000;
    uint32_t hops = 0;
    int taken = 0;
    for (int restart = 0; restart < 100; restart++) {
      set_time_anchor(a, wall, at, hops);
      at += counts(HZ, 9.0);
      const uint64_t now = time_by_anchor(a, at, period);
      if (now == 0) break;
      taken++;
      wall = now;
      hops = a.hops + 1;
    }
    assert(taken == TIME_ANCHOR_HOPS_MAX);
    assert(off(wall, WALL + 9000ULL * TIME_ANCHOR_HOPS_MAX) >= -40 && off(wall, WALL + 9000ULL * TIME_ANCHOR_HOPS_MAX) <= 40);
    // A time source in between begins the count again.
    set_time_anchor(a, wall, at, 0);
    assert(time_by_anchor(a, at + counts(HZ, 9.0), period) != 0);
    // A count of restarts beyond the most is kept as the most, and is whole.
    set_time_anchor(a, wall, at, 1000);
    assert(valid_time_anchor(a) && a.hops == TIME_ANCHOR_HOPS_MAX && time_by_anchor(a, at + 10, period) == 0);
  }
  std::printf("time anchor: ok\n");
  return 0;
}
