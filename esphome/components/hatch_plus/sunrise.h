#pragma once

// The colours of a schedule's sunrise (ScheduleExtras::sunrise): while the light comes up slowly, its colour goes
// from deep red through orange and amber to the schedule's own. No ESPHome dependencies: tested on the host
// (tests/host/hatch_plus/sunrise_test.cpp).
//
// A colour here is four channel levels, 0..1: red, green, blue (with the light's colour strength already in them)
// and white. The brightness is apart from it and rises as in a plain slow start.

#include <algorithm>
#include <cmath>

namespace esphome::hatch_plus::sunrise {

// The way there, as shares of the strongest channel of the colour it ends at: red at the start, a deep orange,
// then amber; from amber the colour goes straight to its end, and only on that last stretch does white come in.
inline constexpr float ORANGE_AT = 0.3f, AMBER_AT = 0.6f;
inline constexpr float ORANGE[3] = {1.0f, 0.25f, 0.0f};
inline constexpr float AMBER[3] = {1.0f, 0.6f, 0.05f};

// The colour at `progress` (0: the start, 1: the end) of a sunrise that ends at `target`. At 1 it is the target,
// to the bit. No channel goes above the target's strongest one.
inline void colour(float progress, const float target[4], float out[4]) {
  const float p = progress > 0.0f ? std::min(progress, 1.0f) : 0.0f;  // not a number counts as the start
  const float top = std::max(std::max(target[0], target[1]), std::max(target[2], target[3]));
  if (p >= 1.0f || !(top > 0.0f)) {
    for (int i = 0; i < 4; i++) out[i] = target[i];
    return;
  }
  out[3] = 0.0f;
  if (p < ORANGE_AT) {
    const float share = p / ORANGE_AT;
    out[0] = top;
    out[1] = top * ORANGE[1] * share;
    out[2] = 0.0f;
  } else if (p < AMBER_AT) {
    const float share = (p - ORANGE_AT) / (AMBER_AT - ORANGE_AT);
    for (int i = 0; i < 3; i++) out[i] = top * (ORANGE[i] + (AMBER[i] - ORANGE[i]) * share);
  } else {
    const float share = (p - AMBER_AT) / (1.0f - AMBER_AT);
    for (int i = 0; i < 3; i++) out[i] = top * AMBER[i] + (target[i] - top * AMBER[i]) * share;
    out[3] = target[3] * share;
  }
  for (int i = 0; i < 4; i++) out[i] = std::clamp(out[i], 0.0f, top);
}

// The brightness at `progress`. The light's brightness is curved (the light it gives goes with its square), and a
// plain slow start is even in light: so is this.
inline float brightness(float progress, float target) {
  const float p = progress > 0.0f ? std::min(progress, 1.0f) : 0.0f;
  return p >= 1.0f ? target : target * std::sqrt(p);
}

}  // namespace esphome::hatch_plus::sunrise
