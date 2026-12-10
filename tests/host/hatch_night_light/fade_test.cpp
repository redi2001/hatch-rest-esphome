// Host test for the night light's fade arithmetic; driven by tests/test_hatch_night_light.py.
#include "fade_math.h"
#include <cassert>
#include <cmath>
#include <cstdio>

using namespace esphome::hatch_night_light;

static const float GAMMA = 2.8f;
static float curve(float x) { return powf(x, GAMMA); }
static float uncurve(float x) { return powf(x, 1.0f / GAMMA); }
static bool near(float a, float b, float tol = 1e-5f) { return fabsf(a - b) <= tol; }

int main() {
  // ---- pace ----
  for (uint32_t length : {0u, 50u, 1000u, 2499u, 2500u, 10000u, 30000u}) {
    assert(near(fade::progress(0.0f, length), 0.0f) && near(fade::progress(1.0f, length), 1.0f));
    assert(near(fade::progress(0.5f, length), 0.5f));
    assert(fade::progress(-1.0f, length) == 0.0f && fade::progress(7.0f, length) == 1.0f);
    float last = 0.0f;
    for (int i = 1; i <= 100; i++) {  // never goes backwards
      const float p = fade::progress(i / 100.0f, length);
      assert(p >= last);
      last = p;
    }
  }
  assert(near(fade::progress(0.1f, 10000), 0.1f) && near(fade::progress(0.9f, 30000), 0.9f));  // long: even pace
  assert(fade::progress(0.1f, 1000) < 0.02f && fade::progress(0.9f, 1000) > 0.98f);            // short: eased

  // ---- green to blue at a dim setting (brightness 16 %): the case that went dark ----
  {
    const float b = 0.16f;
    const float green[4] = {0, curve(b), 0, 0}, blue[4] = {0, 0, curve(b), 0};
    float mid[4];
    fade::mix(green, blue, 0.5f, mid);
    // Half the green light and half the blue light: the sum is what either end gives.
    assert(near(mid[1] + mid[2], curve(b), 1e-7f) && near(mid[1], mid[2], 1e-7f) && mid[0] == 0 && mid[3] == 0);
    // ESPHome's own fade halves the numbers before the curve: about a seventh of the light on each channel.
    const float before = 2.0f * curve(0.5f * b);
    assert((mid[1] + mid[2]) / before > 3.4f);
    // On the blue channel's PWM (25 % of 12 bits = 1024 steps) that is 3 steps of 6 instead of less than 1.
    assert(mid[2] * 1024.0f > 2.9f && curve(0.5f * b) * 1024.0f < 0.9f);
    // All the way along, the light never drops below the dimmer end.
    for (int i = 0; i <= 20; i++) {
      float at[4];
      fade::mix(green, blue, i / 20.0f, at);
      assert(at[1] + at[2] >= curve(b) * 0.999f);
    }
    // The ends are the ends.
    float e0[4], e1[4];
    fade::mix(green, blue, 0.0f, e0);
    fade::mix(green, blue, 1.0f, e1);
    for (int i = 0; i < 4; i++)
      assert(e0[i] == green[i] && near(e1[i], blue[i], 1e-9f));
  }

  // ---- back to the numbers the output expects ----
  {
    const float level[4] = {uncurve(0.004f), uncurve(0.001f), 0.0f, uncurve(0.002f)};
    float share[4];
    const float brightness = fade::split(level, share);
    assert(near(brightness, level[0]) && near(share[0], 1.0f) && share[2] == 0.0f);
    for (int i = 0; i < 4; i++) {
      assert(share[i] >= 0.0f && share[i] <= 1.0f);
      assert(near(curve(brightness * share[i]), curve(level[i]), 1e-6f));  // what the light then shows
    }
    const float dark[4] = {0, 0, 0, 0};
    assert(fade::split(dark, share) == 0.0f && share[0] == 0.0f && share[3] == 0.0f);
    const float white_only[4] = {0, 0, 0, 0.3f};
    assert(near(fade::split(white_only, share), 0.3f) && near(share[3], 1.0f) && share[0] == 0.0f);
  }

  // ---- turning on and off: from dark, to dark ----
  {
    const float off[4] = {0, 0, 0, 0}, red[4] = {curve(0.52f), 0, 0, 0};
    float at[4];
    fade::mix(off, red, fade::progress(0.5f, 1000), at);
    assert(near(at[0], red[0] / 2) && at[1] == 0);
    fade::mix(red, off, 1.0f, at);
    assert(near(at[0], 0.0f, 1e-9f));
  }
  puts("fade ok");
  return 0;
}
