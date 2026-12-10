#pragma once
// When a restart this firmware asked for may happen. No ESPHome dependencies: tested on the host
// (tests/host/hatch_web/restart_gate_test.cpp).
//
// The original bootloader, which stays on every Hatch, starts its maker's recovery program when the bottom button
// (the two arrows) is down at the first moment of a start and stays down for five seconds. That program then looks
// for a network to fetch the original firmware over. Starting over is asked for with that same button held (ten
// seconds on a Rest), so a finger that is still on it when this firmware restarts would land the Hatch there instead
// of in its own fresh start. A restart therefore waits for the button to be let go, for a while.

#include <cstdint>

namespace esphome::hatch_web {

// A finger that never lifts is not waited for longer than this: the Hatch must not stay half reset.
inline constexpr uint32_t RESTART_PATIENCE_MS = 20000;

// `due_ms` is when the restart was meant to happen. True once that moment has come and the button is up, or the
// patience has run out.
constexpr bool restart_now(uint32_t now_ms, uint32_t due_ms, bool button_down) {
  if (static_cast<int32_t>(now_ms - due_ms) < 0) return false;
  return !button_down || static_cast<uint32_t>(now_ms - due_ms) >= RESTART_PATIENCE_MS;
}

}  // namespace esphome::hatch_web
