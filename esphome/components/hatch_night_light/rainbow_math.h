#pragma once

// The rainbow of the original firmware (colour id 9997), as arithmetic with no ESPHome dependencies: tested on the
// host (tests/host/hatch_night_light/rainbow_test.cpp).
//
// The original keeps a table of four steps and plays it round and round. Each step fades each channel in a straight
// line from the colour before it to its own, over its duration; brightness and the per-channel caps go on top:
//
//     red for 1, then to green over 25, to blue over 25, back to red over 25
//
// So half-way between two colours both are at half (a half-bright yellow, then cyan, then magenta): it does not walk
// through the hues. The table's durations are taken to be seconds (25 ms per colour would be a strobe).

#include <cstddef>
#include <cstdint>

namespace esphome::hatch_night_light::rainbow {

struct Step {
  float light[4];  // red, green, blue, white, as a share of full
  uint32_t ms;
};

inline constexpr Step STEPS[] = {
    {{1.0f, 0.0f, 0.0f, 0.0f}, 1000},
    {{0.0f, 1.0f, 0.0f, 0.0f}, 25000},
    {{0.0f, 0.0f, 1.0f, 0.0f}, 25000},
    {{1.0f, 0.0f, 0.0f, 0.0f}, 25000},
};
inline constexpr size_t STEP_COUNT = sizeof(STEPS) / sizeof(STEPS[0]);

class Cycle {
 public:
  // Begin at the first step, fading from the light that is showing now (each channel as a share of full).
  void start(const float from[4], uint32_t now) {
    for (int i = 0; i < 4; i++)
      this->from_[i] = from[i] < 0.0f ? 0.0f : from[i] > 1.0f ? 1.0f : from[i];
    this->step_ = 0;
    this->step_started_ = now;
  }

  // The light of each channel at `now`. Moves on through the steps, and from the last one back to the first; a
  // long gap between calls is caught up. `now` may wrap (it is a millisecond counter).
  void at(uint32_t now, float out[4]) {
    uint32_t elapsed = now - this->step_started_;
    while (elapsed >= STEPS[this->step_].ms) {
      elapsed -= STEPS[this->step_].ms;
      this->step_started_ += STEPS[this->step_].ms;
      for (int i = 0; i < 4; i++)
        this->from_[i] = STEPS[this->step_].light[i];
      this->step_ = (this->step_ + 1) % STEP_COUNT;
    }
    const float share = static_cast<float>(elapsed) / static_cast<float>(STEPS[this->step_].ms);
    for (int i = 0; i < 4; i++)
      out[i] = this->from_[i] + (STEPS[this->step_].light[i] - this->from_[i]) * share;
  }

  size_t step() const { return this->step_; }

 protected:
  float from_[4]{};
  size_t step_{0};
  uint32_t step_started_{0};
};

}  // namespace esphome::hatch_night_light::rainbow
