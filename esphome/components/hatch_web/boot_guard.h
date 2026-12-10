#pragma once
// A way out for a Hatch that cannot be opened: if it does not stay up for a minute three starts in a row, the web
// page is left off at the next start, so whatever in it brought the Hatch down is out of the way and the Hatch can be
// given another firmware over the air. The count lives in memory that a restart keeps and a power cut does not.
// Plain data and plain functions, tested on a computer (tests/host/hatch_web/boot_guard_test.cpp).
#include <cstdint>

namespace esphome::hatch_web {
constexpr uint32_t GUARD_MAGIC = 0x48574731;  // HWG1
constexpr uint8_t GUARD_LIMIT = 3;            // short starts in a row before the page is left off
constexpr uint32_t GUARD_SURVIVED_MS = 60000;
// No initial values: the memory it lives in must not be written when the program starts.
struct BootGuard {
  uint32_t magic;
  uint32_t check;  // ~count, so a note that is only noise is not believed
  uint32_t count;  // starts in a row that did not reach GUARD_SURVIVED_MS
};
inline bool guard_valid(const BootGuard &g) { return g.magic == GUARD_MAGIC && g.check == ~g.count && g.count <= 1000; }
inline void guard_set(BootGuard &g, uint32_t count) {
  g.magic = GUARD_MAGIC;
  g.count = count;
  g.check = ~count;
}
// At a start. `power_on`: the Hatch was just plugged in (the note is then worth nothing, and whoever plugged it in
// is giving it a fresh chance). True: the page may start.
inline bool guard_begin(BootGuard &g, bool power_on) {
  const uint32_t before = !power_on && guard_valid(g) ? g.count : 0;
  guard_set(g, before + 1);
  return before < GUARD_LIMIT;
}
// It has stayed up: the next start counts from nothing again.
inline void guard_survived(BootGuard &g) { guard_set(g, 0); }
}  // namespace esphome::hatch_web
