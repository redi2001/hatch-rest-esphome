#pragma once

// The original firmware's brightness curve for the night light (firmware 7.1.649, read out of the image by the
// owner). No ESPHome dependencies: tested on the host (tests/host/hatch_night_light/curve_test.cpp).
//
// The original takes a colour (r, g, b, w) and one "intensity" and gives each channel
//
//     light = colour share x scale,     scale = floor + (1 - floor) x intensity^2      (0 at intensity 0)
//
// so the colour's shares mix in a straight line and only the intensity is curved. The floor keeps the lowest
// settings visible (about six of a channel's PWM steps at 1 %). It depends on the channel and on which channels the
// colour uses. The per-channel limits (50 / 37.5 / 25 / 25 %) come after this, at the outputs.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace esphome::hatch_night_light::curve {

inline constexpr float GAMMA = 2.0f;        // the original's default exponent
inline constexpr float LOWEST_ON = 0.001f;  // a brightness that is "on" and adds nothing to the floor

struct Floors {
  float of[4];  // red, green, blue, white
};

// The firmware's table (k / 65535): the row is the channel, the column the colour's mix.
inline Floors floors(bool red, bool blue) {
  constexpr float u = 1.0f / 65535.0f;
  if (blue)
    return {{333.0f * u, 273.0f * u, 405.0f * u, 355.0f * u}};
  if (red)
    return {{203.0f * u, 238.0f * u, 405.0f * u, 355.0f * u}};
  return {{203.0f * u, 203.0f * u, 405.0f * u, 355.0f * u}};
}

// The floors of the rainbow's three colours, each pure: red and green 203, blue 405.
inline constexpr Floors RAINBOW_FLOORS = {{203.0f / 65535.0f, 203.0f / 65535.0f, 405.0f / 65535.0f, 355.0f / 65535.0f}};

// The share of a channel's light that a brightness gives.
inline float scale(float brightness, float floor) {
  if (!(brightness > 0.0f))
    return 0.0f;
  const float b = std::min(brightness, 1.0f);
  return floor + (1.0f - floor) * b * b;
}

// The light of each channel (0..1 of what the channel may give) for a colour at a brightness. The colour is each
// channel's share of its own light, 0..1, in a straight line (not the numbers before a gamma curve).
inline void light(const float colour[4], float brightness, float out[4]) {
  const Floors f = floors(colour[0] > 0.0f, colour[2] > 0.0f);
  for (int i = 0; i < 4; i++)
    out[i] = std::clamp(colour[i], 0.0f, 1.0f) * scale(brightness, f.of[i]);
}

// The other way: a brightness and a colour that give exactly these lights (light() of the result is the input).
// The brightness is the lowest at which no channel needs more than its whole share; lights at or under the floors
// come out as the lowest brightness that is on, with the colour scaled down. All dark gives brightness 0.
inline float split(const float lit[4], float colour[4]) {
  const Floors f = floors(lit[0] > 0.0f, lit[2] > 0.0f);
  bool any = false;
  float need = 0.0f;
  for (int i = 0; i < 4; i++) {
    any = any || lit[i] > 0.0f;
    if (lit[i] > f.of[i])
      need = std::max(need, (lit[i] - f.of[i]) / (1.0f - f.of[i]));
  }
  if (!any) {
    for (int i = 0; i < 4; i++)
      colour[i] = 0.0f;
    return 0.0f;
  }
  const float brightness = std::max(LOWEST_ON, std::sqrt(std::min(need, 1.0f)));
  for (int i = 0; i < 4; i++)
    colour[i] = lit[i] > 0.0f ? std::min(1.0f, lit[i] / scale(brightness, f.of[i])) : 0.0f;
  return brightness;
}

// The original's last step, to the PWM: the light as a 16-bit number, times the channel's cap, cut (not rounded) to
// 12 bits. `cap` is the share of the PWM range the channel may use (0.5 for red, 0.375 green, 0.25 blue and white).
// This matters at the bottom: the LEDs give no light for about the first six steps (measured on a unit), so around
// 1-6 % one step more or less is a fifth of the light or more.
inline uint32_t pwm_steps(float light, float cap) {
  const auto out16 = static_cast<uint64_t>(std::lround(std::clamp(light, 0.0f, 1.0f) * 65535.0f));
  const auto capbits = static_cast<uint64_t>(std::lround(std::clamp(cap, 0.0f, 1.0f) * 65536.0f));
  return static_cast<uint32_t>((out16 * capbits) >> 20);
}
// The level to give an ESPHome output that scales by `cap` and rounds to a 12-bit PWM (as the ledc output does at
// the original's 19.5 kHz), so that it comes out at exactly those steps.
inline constexpr float PWM_TOP = 4095.0f;
inline float level_for_steps(uint32_t steps, float cap) {
  return cap > 0.0f ? std::min(1.0f, static_cast<float>(steps) / (cap * PWM_TOP)) : 0.0f;
}
// Home Assistant sends a brightness as n/255. When that is a whole percent to within its rounding (0.2 of a
// percent), the whole percent is what was asked for: 5 % arrives as 13/255 = 5.1 %, which is a PWM step more.
inline float whole_percent(float brightness) {
  if (!(brightness > 0.0f))
    return 0.0f;
  const float pct = brightness * 100.0f, whole = std::round(pct);
  return whole >= 1.0f && std::fabs(pct - whole) <= 0.2f ? std::min(1.0f, whole / 100.0f) : brightness;
}

// A colour number as Home Assistant and ESPHome hold it (before the light's gamma) as a straight-line share, and
// back. A gamma of 0 or less means the light has no curve.
inline float straight(float number, float gamma) {
  if (!(number > 0.0f))
    return 0.0f;
  if (number >= 1.0f)
    return 1.0f;
  return gamma > 0.0f ? std::pow(number, gamma) : number;
}
inline float number(float straight_share, float gamma) {
  if (!(straight_share > 0.0f))
    return 0.0f;
  if (straight_share >= 1.0f)
    return 1.0f;
  return gamma > 0.0f ? std::pow(straight_share, 1.0f / gamma) : straight_share;
}

}  // namespace esphome::hatch_night_light::curve
