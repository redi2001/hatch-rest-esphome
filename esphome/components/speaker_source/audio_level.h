#pragma once

// The level a light can follow, from the strength of the sound now leaving the speaker. Arithmetic with no ESPHome
// dependencies: tested on the host (tests/host/speaker_source/audio_level_test.cpp).
//
// Two things make the level, 0..1:
//   - the swing: how the strength now compares with the last second or two. A beat or an accent is 1, the gap after
//     it 0, a steady sound a little below the middle. This alone cannot tell quiet from loud: a faint steady hiss
//     between a story's sentences read the same as the voice did.
//   - the share: how the strength now compares with the loudest of the last while (up at once, down over about
//     twelve seconds). A voice is near 1, the quiet under it near 0.
// level = share x (0.4 + 0.6 x swing): the quiet between sentences lets the light down, a steady sound holds it
// steady, and music still moves it on the beat.

#include <algorithm>
#include <cstdint>

namespace esphome::speaker_source::level {

inline constexpr float FAST_MS = 70.0f, SLOW_MS = 1500.0f, LOUD_MS = 12000.0f;
// Below this strength (of full scale) it is silence. The loudest of the last while never counts as less than
// LOUD_FLOOR, so that the hiss of a quiet recording is not taken for its loudest.
inline constexpr float SILENCE = 0.004f, LOUD_FLOOR = 0.012f;

struct Meter {
  float fast{0.0f}, slow{0.0f}, loud{0.0f}, level{0.0f};
  // `heard`: the strength now, 0..1 of full scale (0 in silence); `elapsed_ms` since the step before.
  float step(float heard, uint32_t elapsed_ms) {
    const float t = static_cast<float>(elapsed_ms);
    if (heard >= fast) fast = heard;
    else fast += (heard - fast) * std::min(1.0f, t / FAST_MS);
    slow += (fast - slow) * std::min(1.0f, t / SLOW_MS);
    if (fast >= loud) loud = fast;
    else loud += (fast - loud) * std::min(1.0f, t / LOUD_MS);
    const float swing = std::clamp((fast / std::max(slow, 0.02f) - 0.7f) / 0.7f, 0.0f, 1.0f);
    const float share = std::clamp(fast / std::max(loud, LOUD_FLOOR), 0.0f, 1.0f);
    level = fast < SILENCE ? 0.0f : share * (0.4f + 0.6f * swing);
    return level;
  }
};

}  // namespace esphome::speaker_source::level
