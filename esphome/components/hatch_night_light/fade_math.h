#pragma once

// The arithmetic of a fade that is even in light. No ESPHome dependencies: tested on the host
// (tests/host/hatch_night_light/fade_test.cpp).

#include <algorithm>
#include <cstdint>

namespace esphome::hatch_night_light::fade {

inline constexpr uint32_t LONG_FADE_MS = 2500;

// How far a fade is, from the share of its time that has passed. Short fades (turning on and off, a favourite
// gliding in) ease in and out, as ESPHome's own do. Long ones (one colour drifting into the next) keep an even pace:
// eased, a chain of them would stop at every colour.
inline float progress(float elapsed_share, uint32_t length_ms) {
  const float x = std::clamp(elapsed_share, 0.0f, 1.0f);
  return length_ms >= LONG_FADE_MS ? x : x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f);
}

// The light of each channel part-way between two lights.
inline void mix(const float from[4], const float to[4], float share, float out[4]) {
  for (int i = 0; i < 4; i++)
    out[i] = from[i] + (to[i] - from[i]) * share;
}

// Four channel levels as one brightness and four shares of it (what a light's colour values hold). Returns the
// brightness; all shares are 0 when it is 0.
inline float split(const float level[4], float share[4]) {
  const float top = std::max(std::max(level[0], level[1]), std::max(level[2], level[3]));
  for (int i = 0; i < 4; i++)
    share[i] = top > 0.0f ? level[i] / top : 0.0f;
  return top;
}

}  // namespace esphome::hatch_night_light::fade
