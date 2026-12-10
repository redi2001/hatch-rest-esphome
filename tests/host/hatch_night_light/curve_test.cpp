// Host test for the night light's brightness curve (the original firmware's) and the fade through it.
// Driven by tests/test_hatch_night_light.py, with stand-ins for ESPHome's classes in mock/.
#include "hatch_night_light.h"
#include <cassert>
#include <cmath>
#include <cstdio>

using namespace esphome;
using namespace esphome::hatch_night_light;

static bool near(float a, float b, float tol = 1e-5f) { return std::fabs(a - b) < tol; }
static const float U = 1.0f / 65535.0f;

int main() {
  // ---- the scale: 0 at 0, the floor just above it, 1 at full, the square in between ----
  assert(curve::scale(0.0f, 203 * U) == 0.0f && curve::scale(-1.0f, 203 * U) == 0.0f);
  assert(near(curve::scale(1.0f, 203 * U), 1.0f) && near(curve::scale(7.0f, 405 * U), 1.0f));
  assert(near(curve::scale(0.04f, 203 * U), 203 * U + (1 - 203 * U) * 0.0016f));
  assert(near(curve::scale(0.5f, 405 * U), 405 * U + (1 - 405 * U) * 0.25f));
  // At 1 % a channel is at about six of its PWM steps (12 bits, after its cap), as on the original.
  assert(std::lround(curve::scale(0.01f, 203 * U) * 2047) == 7 && std::lround(curve::scale(0.01f, 405 * U) * 1023) == 6);
  // ---- the floors: by channel and by which channels the colour uses ----
  {
    const auto with_blue = curve::floors(false, true), both = curve::floors(true, true), red = curve::floors(true, false), neither = curve::floors(false, false);
    assert(near(with_blue.of[0], 333 * U) && near(with_blue.of[1], 273 * U) && near(with_blue.of[2], 405 * U) && near(with_blue.of[3], 355 * U));
    assert(near(both.of[0], 333 * U) && near(both.of[1], 273 * U));
    assert(near(red.of[0], 203 * U) && near(red.of[1], 238 * U) && near(red.of[2], 405 * U) && near(red.of[3], 355 * U));
    assert(near(neither.of[0], 203 * U) && near(neither.of[1], 203 * U) && near(neither.of[3], 355 * U));
  }
  // ---- a colour at a brightness ----
  {
    float out[4];
    const float red[4] = {1, 0, 0, 0};
    curve::light(red, 0.04f, out);                                  // the bedtime red at 4 %
    assert(near(out[0], curve::scale(0.04f, 203 * U)) && out[1] == 0 && out[2] == 0 && out[3] == 0);
    const float orange[4] = {1, 20560.0f / 65535, 0, 0};            // shares mix in a straight line
    curve::light(orange, 0.5f, out);
    assert(near(out[0], curve::scale(0.5f, 203 * U)) && near(out[1], orange[1] * curve::scale(0.5f, 238 * U)) && out[2] == 0);
    const float sky[4] = {0, 52171.0f / 65535, 1, 0};
    curve::light(sky, 0.1f, out);
    assert(out[0] == 0 && near(out[1], sky[1] * curve::scale(0.1f, 273 * U)) && near(out[2], curve::scale(0.1f, 405 * U)));
    const float white[4] = {0, 0, 0, 1};
    curve::light(white, 1.0f, out); assert(near(out[3], 1.0f) && out[0] == 0);
    curve::light(white, 0.0f, out); assert(out[3] == 0.0f);        // brightness 0 is dark, floor or not
    const float wild[4] = {3, -1, 0.5f, 0};
    curve::light(wild, 1.0f, out); assert(near(out[0], 1.0f) && out[1] == 0 && near(out[2], 0.5f));
  }
  // ---- and back: a brightness and colour that give exactly a light ----
  {
    const float colours[][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}, {1, 0.3137f, 0, 0}, {1, 0.8157f, 0, 0},
                                {0, 0.796f, 1, 0}, {0.6627f, 0, 1, 0}, {1, 0, 0.5882f, 0}, {0.2f, 0.1f, 0.05f, 0.4f}};
    for (const auto &c : colours)
      for (float b : {0.01f, 0.04f, 0.1f, 0.3f, 0.52f, 0.9f, 1.0f})
        for (float dim : {1.0f, 0.5f, 0.02f}) {                     // dim: part-way through a fade to dark
          float lit[4], colour[4], again[4];
          curve::light(c, b, lit);
          for (float &v : lit) v *= dim;
          const float brightness = curve::split(lit, colour);
          assert(brightness >= curve::LOWEST_ON && brightness <= 1.0f);
          for (float v : colour) assert(v >= 0.0f && v <= 1.0f);
          curve::light(colour, brightness, again);
          for (int i = 0; i < 4; i++) assert(near(again[i], lit[i], 2e-6f));
        }
    const float dark[4] = {0, 0, 0, 0};
    float colour[4] = {9, 9, 9, 9};
    assert(curve::split(dark, colour) == 0.0f && colour[0] == 0 && colour[3] == 0);
    // A full colour at a brightness comes back as that brightness.
    float lit[4]; const float red[4] = {1, 0, 0, 0};
    curve::light(red, 0.4f, lit); assert(near(curve::split(lit, colour), 0.4f, 1e-4f) && near(colour[0], 1.0f, 1e-4f));
  }
  // ---- colour numbers before the gamma, and back ----
  assert(near(curve::straight(0.5f, 2.8f), std::pow(0.5f, 2.8f)) && near(curve::number(curve::straight(0.3f, 2.8f), 2.8f), 0.3f));
  assert(curve::straight(0.0f, 2.8f) == 0 && curve::straight(1.5f, 2.8f) == 1 && curve::straight(0.5f, 0.0f) == 0.5f && curve::number(0.5f, 0.0f) == 0.5f);

  // ---- a light's values as light ----
  light::LightState state;
  auto values = [](bool on, float r, float g, float b, float w, float brightness) {
    light::LightColorValues v; v.set_state(on); v.set_rgbw(r, g, b, w); v.set_brightness(brightness); return v;
  };
  {
    float out[4];
    // What the app sends for Orange is the colour's share before the gamma; the light is the share itself.
    const float g_number = std::pow(20560.0f / 65535, 1 / 2.8f);
    light_of(&state, values(true, 1, g_number, 0, 0, 0.05f), out, true);
    assert(near(out[0], curve::scale(0.05f, 203 * U)) && near(out[1], (20560.0f / 65535) * curve::scale(0.05f, 238 * U), 2e-6f));
    light_of(&state, values(false, 1, 1, 1, 1, 1.0f), out, true);
    assert(out[0] == 0 && out[3] == 0);
    auto half = values(true, 1, 0, 0, 0, 1.0f); half.set_color_brightness(0.5f);
    light_of(&state, half, out, true); assert(near(out[0], std::pow(0.5f, 2.8f)));
  }
  // ---- a fade is a straight line in light, whatever the two ends are ----
  {
    struct Case { light::LightColorValues from, to; uint32_t ms; };
    const Case cases[] = {
        {values(true, 1, 0, 0, 0, 0.04f), values(true, 0, 0, 1, 0, 0.4f), 1000},     // red 4 % to blue 40 %
        {values(false, 0, 1, 0, 0, 0.3f), values(true, 0, 1, 0, 0, 0.3f), 1000},     // turning on
        {values(true, 1, 0.9f, 0, 0, 1.0f), values(false, 1, 0.9f, 0, 0, 1.0f), 1000},  // turning off
        {values(true, 0, 1, 0, 0, 0.16f), values(true, 0, 0, 1, 0, 0.16f), 25000},   // green to blue, a long even fade
        {values(true, 0, 0, 0, 1, 0.02f), values(true, 1, 0.5f, 0.2f, 0, 0.9f), 400},
    };
    for (const auto &c : cases) {
      LinearLightTransition t(&state);
      t.setup(c.from, c.to, c.ms);
      float from[4], to[4];
      light_of(&state, c.from, from, true); light_of(&state, c.to, to, true);
      for (int step = 0; step <= 20; step++) {
        t.progress = step / 20.0f;
        const auto now = *t.apply();
        float lit[4], want[4];
        light_of(&state, now, lit, false);
        fade::mix(from, to, fade::progress(t.progress, c.ms), want);
        for (int i = 0; i < 4; i++) assert(near(lit[i], want[i], 3e-5f));
        assert(now.is_on() && now.get_brightness() >= 0.0f && now.get_brightness() <= 1.0f);
      }
    }
    // Green to blue at 16 %: half-way both are at half their light, not near dark.
    LinearLightTransition t(&state);
    t.setup(values(true, 0, 1, 0, 0, 0.16f), values(true, 0, 0, 1, 0, 0.16f), 25000);
    t.progress = 0.5f;
    float lit[4]; light_of(&state, *t.apply(), lit, false);
    assert(near(lit[1], curve::scale(0.16f, 203 * U) / 2, 3e-5f) && near(lit[2], curve::scale(0.16f, 405 * U) / 2, 3e-5f));
  }
  // ---- to the PWM, as the original does it ----
  {
    // Red (cap 50 %): the bedtime settings, in steps of the 12-bit PWM. Cut, not rounded.
    const float red = 203 * U;
    assert(curve::pwm_steps(curve::scale(0.01f, red), 0.5f) == 6 && curve::pwm_steps(curve::scale(0.02f, red), 0.5f) == 7);
    assert(curve::pwm_steps(curve::scale(0.03f, red), 0.5f) == 8 && curve::pwm_steps(curve::scale(0.04f, red), 0.5f) == 9);
    assert(curve::pwm_steps(curve::scale(0.05f, red), 0.5f) == 11 && curve::pwm_steps(curve::scale(0.10f, red), 0.5f) == 26);
    // Full: the caps as the original has them.
    assert(curve::pwm_steps(1.0f, 0.5f) == 2047 && curve::pwm_steps(1.0f, 0.375f) == 1535 && curve::pwm_steps(1.0f, 0.25f) == 1023);
    assert(curve::pwm_steps(0.0f, 0.5f) == 0 && curve::pwm_steps(7.0f, 0.5f) == 2047 && curve::pwm_steps(-1.0f, 0.5f) == 0 && curve::pwm_steps(1.0f, 1.0f) == 4095);
    // The level handed to an output comes out of it at exactly those steps.
    for (float cap : {0.5f, 0.375f, 0.25f, 1.0f})
      for (uint32_t steps = 0; steps <= curve::pwm_steps(1.0f, cap); steps++)
        assert(std::lround(curve::level_for_steps(steps, cap) * cap * 4095.0f) == static_cast<long>(steps));
    assert(curve::level_for_steps(5, 0.0f) == 0.0f);
    // A whole percent, as Home Assistant sends it (n/255), is that percent; anything else is left as it is.
    assert(near(curve::whole_percent(13 / 255.0f), 0.05f) && near(curve::whole_percent(10 / 255.0f), 0.04f) && near(curve::whole_percent(3 / 255.0f), 0.01f));
    assert(near(curve::whole_percent(102 / 255.0f), 0.40f) && near(curve::whole_percent(1.0f), 1.0f) && near(curve::whole_percent(0.3f), 0.3f));
    assert(curve::whole_percent(14 / 255.0f) == 14 / 255.0f && curve::whole_percent(1 / 255.0f) == 1 / 255.0f && curve::whole_percent(0.0f) == 0.0f);
    for (int pct = 1; pct <= 100; pct++) assert(near(curve::whole_percent(std::round(pct * 2.55f) / 255.0f), pct / 100.0f, 1e-6f));
    // The night light itself: red at 5 % from Home Assistant (13/255) is 11 steps on a 50 % output, as on the original.
    output::FloatOutput ch[4];
    ch[0].max_power = 0.5f; ch[1].max_power = 0.375f; ch[2].max_power = 0.25f; ch[3].max_power = 0.25f;
    HatchNightLight lamp;
    lamp.set_red(&ch[0]); lamp.set_green(&ch[1]); lamp.set_blue(&ch[2]); lamp.set_white(&ch[3]);
    lamp.setup_state(&state);
    auto show = [&](float r, float g, float b, float w, float brightness) {
      state.remote_values = values(true, r, g, b, w, brightness); state.current_values = state.remote_values; lamp.write_state(&state);
    };
    show(1, 0, 0, 0, 13 / 255.0f); assert(ch[0].steps() == 11 && ch[1].steps() == 0 && ch[2].steps() == 0);
    show(1, 0, 0, 0, 10 / 255.0f); assert(ch[0].steps() == 9);
    show(1, 0, 0, 0, 3 / 255.0f); assert(ch[0].steps() == 6);
    show(1, 0, 0, 0, 1.0f); assert(ch[0].steps() == 2047);
    show(0, 1, 0, 0, 102 / 255.0f); assert(ch[1].steps() == curve::pwm_steps(curve::scale(0.40f, 203 * U), 0.375f) && ch[1].steps() == 249);
    show(0, 0, 1, 0, 1.0f); assert(ch[2].steps() == 1023);
    show(0, 0, 0, 1, 1.0f); assert(ch[3].steps() == 1023);
    // In the middle of a fade the brightness is used as it is (no whole percents: the fade stays even).
    state.current_values.set_brightness(0.0502f); lamp.write_state(&state);
    assert(ch[3].steps() == curve::pwm_steps(curve::scale(0.0502f, 355 * U), 0.25f));
  }
  puts("curve ok");
  return 0;
}
