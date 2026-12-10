#pragma once

// Moments on the millisecond clock that may not be set. The clock wraps every 49.7 days and passes through every
// value on the way, 0 included, so "not set" is a flag of its own and never a value of the clock: a stored 0 read
// as "long ago" is right for the first 24.8 days of uptime and wrong for the 24.8 after them. No ESPHome
// dependencies: the caller gives the time.

#include <cstdint>

namespace esphome::hatch_plus {

// Since when something has been so.
struct Since {
  bool set{false};
  uint32_t at{0};
  void start(uint32_t now) {
    set = true;
    at = now;
  }
  void clear() { set = false; }
  // Set, and at least so long ago. Good for any length: the clock's wrap is in the subtraction.
  bool for_at_least(uint32_t now, uint32_t ms) const { return set && static_cast<uint32_t>(now - at) >= ms; }
};

// A moment that is still to come. Good for waits of under 24.8 days.
struct Deadline {
  bool set{false};
  uint32_t at{0};
  void arm(uint32_t when) {
    set = true;
    at = when;
  }
  void clear() { set = false; }
  // Set and reached.
  bool due(uint32_t now) const { return set && static_cast<int32_t>(now - at) >= 0; }
  // Set and not yet reached: something is being waited for.
  bool waiting(uint32_t now) const { return set && static_cast<int32_t>(now - at) < 0; }
};

}  // namespace esphome::hatch_plus
