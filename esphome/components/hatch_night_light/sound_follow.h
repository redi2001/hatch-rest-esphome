#pragma once

// "With the sound": the night light's brightness follows the sound now leaving the speaker. Arithmetic with no
// ESPHome dependencies: tested on the host (tests/host/hatch_night_light/sound_follow_test.cpp).
//
// The level comes from the media player (speaker_source: get_audio_level()), already lined up with the speaker: each
// 20 ms block of audio is measured as it is handed over, before the volume, and counts only once it has been played
// out. That level is 0..1 relative to the last second or two (steady sound a little below the middle, a beat or an
// accent 1, the gap after it 0), so the light follows the music's swings, not the volume setting.
//
// Here it is smoothed once more for the eye (a quick rise, a slower fall) and mapped between a floor and the
// brightness that is set. While nothing plays (a level below 0), the light glides back to the brightness that is set
// and stays there.

#include <cstdint>

namespace esphome::hatch_night_light::sound {

// Time constants of the smoothing, in milliseconds: rising to a louder moment, falling after it, and going back to
// the set brightness when the sound has stopped.
inline constexpr float ATTACK_MS = 50.0f, RELEASE_MS = 300.0f, IDLE_MS = 500.0f;
// The floor, as a share of the brightness that is set (on the light's own scale, which the curve squares), at the
// gentlest depth (0) and the deepest (1). The light's "Pulse Strength" (0-100 %) is the depth: 20 % gives 0.5, 50 %
// 0.35, 80 % (its first value) 0.2.
inline constexpr float FLOOR_GENTLEST = 0.6f, FLOOR_DEEPEST = 0.1f;
// A depth that is not a number (no setting yet) counts as this one.
inline constexpr float DEPTH_UNKNOWN = 0.5f;
// Steps further apart than this (the light was not rendered for a while) count as this long.
inline constexpr uint32_t LONGEST_STEP_MS = 1000;

inline float clamp01(float x) { return x > 0.0f ? (x < 1.0f ? x : 1.0f) : 0.0f; }

// The lowest the light goes, as a share of the brightness that is set, for a depth 0..1.
inline float floor_of(float depth) {
  const float d = depth == depth ? clamp01(depth) : DEPTH_UNKNOWN;
  return FLOOR_GENTLEST - (FLOOR_GENTLEST - FLOOR_DEEPEST) * d;
}
// The share of the brightness that is set for a smoothed level 0..1 at a depth: the floor at 0, all of it at 1.
inline float share(float envelope, float depth) {
  const float f = floor_of(depth);
  return f + (1.0f - f) * clamp01(envelope);
}

// The smoothed level. One per light; step() is called at each render with the time and the level now.
struct Follow {
  float envelope{1.0f};  // 1: the set brightness, where it begins and where it rests while nothing plays
  uint32_t at_ms{0};
  void start(uint32_t now_ms) {
    envelope = 1.0f;
    at_ms = now_ms;
  }
  // `level`: 0..1, or below 0 (or not a number) while nothing plays. A first-order low-pass whose time constant is
  // ATTACK_MS going up and RELEASE_MS going down (IDLE_MS back to 1 when nothing plays), about the same at any step
  // length.
  float step(float level, uint32_t now_ms) {
    uint32_t dt = now_ms - at_ms;
    at_ms = now_ms;
    if (dt == 0) return envelope;
    if (dt > LONGEST_STEP_MS) dt = LONGEST_STEP_MS;
    float target, tau;
    if (!(level >= 0.0f)) {
      target = 1.0f;
      tau = IDLE_MS;
    } else {
      target = level < 1.0f ? level : 1.0f;
      tau = target > envelope ? ATTACK_MS : RELEASE_MS;
    }
    const float t = static_cast<float>(dt);
    envelope += (target - envelope) * (t / (tau + t));
    return envelope;
  }
};

}  // namespace esphome::hatch_night_light::sound
