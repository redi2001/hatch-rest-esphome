#pragma once
// One look around for Wi-Fi networks that does not make the main loop wait. The radio is asked to look and says
// later that it has (wifi_scan.cpp); in between the Hatch goes on with its sound and its buttons. This file keeps
// count of where such a look is; it touches nothing (tested on a host: tests/host/hatch_web/scan_test.cpp).
//
//   want(at)      a look is wanted from `at` on
//   tick(...)     every pass of the main loop: START when the radio is to be asked now (answer with started()),
//                 RESULT when what it saw is there to be collected, GAVE_UP when no look came of it
//   started(ok)   the radio took the request, or refused it (it does while a network is being joined: the look
//                 then waits RETRY_MS and asks again, `tries` times in all)
#include <cstdint>

namespace esphome::hatch_web::scan {

constexpr uint32_t TIMEOUT_MS = 8000;   // a look around all channels takes about a second and a half
constexpr uint32_t RETRY_MS = 2000;

enum class Step : uint8_t { NOTHING, START, RESULT, GAVE_UP };

class Scan {
 public:
  explicit constexpr Scan(uint8_t tries = 1) : tries_(tries == 0 ? 1 : tries) {}
  // A look that is running already is the look that was asked for.
  constexpr void want(uint32_t at) {
    if (state_ == State::RUNNING) return;
    state_ = State::WANTED;
    at_ = at;
    tried_ = 0;
  }
  constexpr bool wanted() const { return state_ == State::WANTED; }
  constexpr bool running() const { return state_ == State::RUNNING; }
  constexpr bool idle() const { return state_ == State::IDLE; }
  // `done`: the radio says the look it was asked for is over.
  constexpr Step tick(uint32_t now, bool done) {
    switch (state_) {
      case State::IDLE: return Step::NOTHING;
      case State::WANTED: return static_cast<int32_t>(now - at_) >= 0 ? Step::START : Step::NOTHING;
      case State::RUNNING:
        if (done) { state_ = State::IDLE; return Step::RESULT; }
        if (now - at_ >= TIMEOUT_MS) { state_ = State::IDLE; return Step::GAVE_UP; }
        return Step::NOTHING;
    }
    return Step::NOTHING;
  }
  // The answer to START.
  constexpr Step started(bool ok, uint32_t now) {
    if (state_ != State::WANTED) return Step::NOTHING;
    if (ok) { state_ = State::RUNNING; at_ = now; return Step::NOTHING; }
    if (++tried_ >= tries_) { state_ = State::IDLE; return Step::GAVE_UP; }
    at_ = now + RETRY_MS;
    return Step::NOTHING;
  }
  // The radio is needed for something else: whatever comes of the look is not wanted.
  constexpr void cancel() { state_ = State::IDLE; }

 protected:
  enum class State : uint8_t { IDLE, WANTED, RUNNING };
  State state_{State::IDLE};
  uint32_t at_{0};
  uint8_t tries_{1}, tried_{0};
};

}  // namespace esphome::hatch_web::scan
