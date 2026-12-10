// A restart this firmware asks for waits until the bottom button is let go (restart_gate.h).
#include "restart_gate.h"
#include <cassert>
#include <cstdio>

using namespace esphome::hatch_web;

int main() {
  // Not before its moment, button or no button.
  assert(!restart_now(1000, 2500, false));
  assert(!restart_now(1000, 2500, true));
  // At its moment with the button up.
  assert(restart_now(2500, 2500, false));
  assert(restart_now(2600, 2500, false));
  // The button still down (the hold that asked to start over): it waits...
  assert(!restart_now(2500, 2500, true));
  assert(!restart_now(2500 + RESTART_PATIENCE_MS - 1, 2500, true));
  // ...and goes the moment the button is let go,
  assert(restart_now(9000, 2500, false));
  // or when the patience has run out (a button stuck down must not leave the Hatch half reset).
  assert(restart_now(2500 + RESTART_PATIENCE_MS, 2500, true));
  // The millisecond counter going round does not confuse it.
  const uint32_t near_end = 0xFFFFFF00u;
  assert(!restart_now(near_end, near_end + 0x200u, false));
  assert(restart_now(near_end + 0x200u, near_end, false));
  assert(!restart_now(near_end + 0x200u, near_end, true));
  assert(restart_now(near_end + RESTART_PATIENCE_MS, near_end, true));
  std::puts("restart gate ok");
  return 0;
}
