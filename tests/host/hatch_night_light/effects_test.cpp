// Host test for the night light's candle, ocean and breathing: the arithmetic (effects_math.h), and how the light
// plays, begins and ends them beside the rainbow. Driven by tests/test_hatch_night_light.py, with stand-ins for
// ESPHome's classes in mock/.
#include "hatch_night_light.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>

using namespace esphome;
using namespace esphome::hatch_night_light;

static bool near(float a, float b, float tol = 0.004f) { return std::fabs(a - b) < tol; }

struct Rig {
  output::FloatOutput ch[4];
  light::LightState state;
  HatchNightLight light;
  RainbowSwitch sw;
  EffectSelect sel;
  Rig() {
    light.set_red(&ch[0]); light.set_green(&ch[1]); light.set_blue(&ch[2]); light.set_white(&ch[3]);
    sw.set_parent(&light); light.set_rainbow_switch(&sw);
    sel.set_parent(&light); light.set_effect_select(&sel);
    light.setup_state(&state);
    light.setup();
  }
  void set(bool on, float r, float g, float b, float w, float brightness) {
    state.remote_values.set_state(on); state.remote_values.set_rgbw(r, g, b, w); state.remote_values.set_brightness(brightness);
    state.current_values = state.remote_values;
    light.write_state(&state);
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { mock_now_ms += 10; light.loop(); } }
  bool shows(float r, float g, float b, float w, float tol = 0.004f) const { return near(ch[0].level, r, tol) && near(ch[1].level, g, tol) && near(ch[2].level, b, tol) && near(ch[3].level, w, tol); }
};

int main() {
  const float base[4] = {0.2f, 0.9f, 0.4f, 0.1f};
  const effects::Kind moving[] = {effects::CANDLE, effects::OCEAN, effects::BREATHING, effects::AURORA, effects::SUNSET, effects::TWINKLE};

  // ---- every effect, any time, any seed: a colour within range, a brightness never above the one set ----
  for (effects::Kind kind : moving)
    for (uint32_t seed : {0u, 1u, 0xDEADBEEFu, 0xFFFFFFFFu})
      for (float set : {0.01f, 0.3f, 1.0f}) {
        float lowest = 1.0f, highest = 0.0f;
        for (uint32_t ms = 0; ms < 200000; ms += 7) {
          const effects::Frame f = effects::at(kind, ms, base, set, seed);
          for (float c : f.colour) assert(c >= 0.0f && c <= 1.0f);
          assert(f.brightness > 0.0f && f.brightness <= set);
          lowest = std::min(lowest, f.brightness / set); highest = std::max(highest, f.brightness / set);
          // The same time and seed: the same light.
          const effects::Frame again = effects::at(kind, ms, base, set, seed);
          assert(again.brightness == f.brightness && again.colour[0] == f.colour[0] && again.colour[1] == f.colour[1] && again.colour[2] == f.colour[2] && again.colour[3] == f.colour[3]);
        }
        assert(highest > 0.97f);   // it comes back up to (nearly) the brightness that is set
        assert(lowest >= (kind == effects::CANDLE ? 0.80f : kind == effects::OCEAN ? 0.70f : kind == effects::AURORA ? 0.75f : kind == effects::SUNSET ? 0.80f : kind == effects::TWINKLE ? 0.55f : 0.15f) - 1e-4f);
      }
  // Also at the very end of the millisecond counter, a brightness out of range, and with the light off.
  for (effects::Kind kind : moving) {
    for (uint32_t ms : {0xFFFFFFFFu, 0xFFFFFF00u, 0x80000000u}) {
      const effects::Frame f = effects::at(kind, ms, base, 0.5f, 0xFFFFFFFFu);
      assert(f.brightness > 0.0f && f.brightness <= 0.5f);
      for (float c : f.colour) assert(c >= 0.0f && c <= 1.0f);
    }
    assert(effects::at(kind, 1234, base, 7.0f, 1).brightness <= 1.0f);
    assert(effects::at(kind, 1234, base, 0.0f, 1).brightness == 0.0f && effects::at(kind, 1234, base, -1.0f, 1).brightness == 0.0f);
  }
  // No effect, and the rainbow (which has its own arithmetic): the colour as it is.
  {
    const effects::Frame f = effects::at(effects::NONE, 999, base, 0.4f, 3);
    assert(f.brightness == 0.4f && f.colour[1] == 0.9f);
    const float wild[4] = {3.0f, -1.0f, 0.5f, 0.0f};
    const effects::Frame w = effects::at(effects::BREATHING, 0, wild, 0.4f, 3);
    assert(w.colour[0] == 1.0f && w.colour[1] == 0.0f && w.colour[2] == 0.5f);
  }

  // ---- candle: warm (red on top, some green, no blue), dips of a fifth at most, no flashes, different by seed ----
  {
    float deepest = 1.0f, most_per_step = 0.0f, most_in_100 = 0.0f, greenest = 0.0f, least_green = 1.0f;
    int low_steps = 0, steps = 0;
    for (uint32_t seed : {1u, 77u, 0xC0FFEEu}) {
      float before = effects::candle(0, 1.0f, seed).brightness;
      for (uint32_t ms = 20; ms < 600000; ms += 20) {   // ten minutes at the light's own pace
        const effects::Frame f = effects::candle(ms, 1.0f, seed);
        assert(f.colour[0] == 1.0f && f.colour[2] == 0.0f && f.colour[1] < 0.45f && f.colour[1] > 0.25f && f.colour[3] < 0.1f);
        most_per_step = std::max(most_per_step, std::fabs(f.brightness - before));
        if (ms >= 100) most_in_100 = std::max(most_in_100, std::fabs(f.brightness - effects::candle(ms - 100, 1.0f, seed).brightness));
        deepest = std::min(deepest, f.brightness);
        greenest = std::max(greenest, f.colour[1]); least_green = std::min(least_green, f.colour[1]);
        if (f.brightness < 0.9f) low_steps++;
        steps++;
        before = f.brightness;
      }
    }
    assert(deepest >= 0.80f && deepest < 0.88f);            // a real flicker, never deeper than a fifth
    assert(most_per_step < 0.05f);                          // 20 ms apart: under 5 % of the set brightness
    assert(most_in_100 < 0.16f);                            // a whole dip takes longer than a tenth of a second
    assert(low_steps * 4 < steps);                          // most of the time it is near the top
    assert(greenest > least_green + 0.03f);                 // redder in the dips
    // Redder exactly when it is lower.
    const effects::Frame a = effects::candle(40000, 1.0f, 5), b = effects::candle(40100, 1.0f, 5);
    assert((a.brightness < b.brightness) == (a.colour[1] < b.colour[1]) || a.brightness == b.brightness);
    // Another seed is another candle.
    int same = 0;
    for (uint32_t ms = 0; ms < 60000; ms += 500) same += effects::candle(ms, 1.0f, 1).brightness == effects::candle(ms, 1.0f, 2).brightness;
    assert(same < 5);
    // The scale is the brightness that is set.
    assert(near(effects::candle(12345, 0.3f, 9).brightness, 0.3f * effects::candle(12345, 1.0f, 9).brightness, 1e-6f));
  }

  // ---- ocean: always within its three colours, all of them reached; a swell about every ten seconds ----
  {
    const auto &p = effects::OCEAN_PALETTE;
    bool blue = false, teal = false, green = false;
    float most_per_step = 0.0f, before = effects::ocean(0, 1.0f, 0).brightness;
    int tops = 0; bool rising = false;
    for (uint32_t ms = 0; ms < 100000; ms += 20) {
      const effects::Frame f = effects::ocean(ms, 1.0f, 0);
      for (int i = 0; i < 4; i++) {
        const float lo = std::min({p[0][i], p[1][i], p[2][i]}), hi = std::max({p[0][i], p[1][i], p[2][i]});
        assert(f.colour[i] >= lo - 1e-5f && f.colour[i] <= hi + 1e-5f);
      }
      assert(f.colour[0] <= 0.1f && f.colour[1] + f.colour[2] > 1.0f);   // never red, never dim in colour
      const auto is = [&](const float c[4]) { return near(f.colour[0], c[0], 0.01f) && near(f.colour[1], c[1], 0.01f) && near(f.colour[2], c[2], 0.01f); };
      blue = blue || is(p[0]); teal = teal || is(p[1]); green = green || is(p[2]);
      if (ms > 0) {
        most_per_step = std::max(most_per_step, std::fabs(f.brightness - before));
        if (f.brightness < before && rising) tops++;
        if (f.brightness != before) rising = f.brightness > before;
      }
      before = f.brightness;
    }
    assert(blue && teal && green);
    assert(tops >= 8 && tops <= 12);                        // 100 s: about ten swells
    assert(most_per_step < 0.003f);                         // slow
    // The way from blue to green and back takes 50 s: the same colour 50 s later, another 25 s later.
    const effects::Frame a = effects::ocean(3000, 1.0f, 0), b = effects::ocean(53000, 1.0f, 0), c = effects::ocean(28000, 1.0f, 0);
    assert(near(a.colour[1], b.colour[1], 1e-4f) && near(a.colour[2], b.colour[2], 1e-4f) && std::fabs(a.colour[2] - c.colour[2]) > 0.3f);
    assert(near(a.colour[2], 1.0f, 0.05f));                 // seed 0 begins in the deep blue
    // The seed says where it begins.
    assert(std::fabs(effects::ocean(0, 1.0f, 20000).colour[2] - effects::ocean(0, 1.0f, 0).colour[2]) > 0.2f);
  }

  // ---- breathing: the colour that is set, six breaths a minute, 6 s down and 4 s up, never under 15 % ----
  {
    const auto at = [&](uint32_t ms) { return effects::breathing(ms, base, 1.0f); };
    assert(at(0).brightness == 1.0f);                                   // begins at the top
    assert(near(at(6000).brightness, 0.15f, 1e-5f));                    // the bottom after six seconds
    assert(near(at(10000).brightness, 1.0f, 1e-5f) && near(at(9999).brightness, 1.0f, 1e-3f));   // back up four seconds later
    assert(near(at(3000).brightness, 0.575f, 1e-4f) && near(at(8000).brightness, 0.575f, 1e-4f));   // half-way, both ways
    float lowest = 1.0f, most_per_step = 0.0f, before = 1.0f;
    for (uint32_t ms = 0; ms <= 60000; ms += 20) {
      const effects::Frame f = at(ms);
      assert(f.colour[0] == base[0] && f.colour[1] == base[1] && f.colour[2] == base[2] && f.colour[3] == base[3]);
      assert(near(f.brightness, at(ms % 10000).brightness, 1e-6f));     // the same every ten seconds
      const uint32_t t = ms % 10000;
      if (t > 0 && t < 6000) assert(f.brightness < before);             // falling for six seconds
      if (t > 6000) assert(f.brightness > before);                      // rising for four
      lowest = std::min(lowest, f.brightness);
      most_per_step = std::max(most_per_step, std::fabs(f.brightness - before));
      before = f.brightness;
    }
    assert(near(lowest, 0.15f, 1e-4f) && most_per_step < 0.008f);
    assert(near(effects::breathing(6000, base, 0.4f).brightness, 0.06f, 1e-5f));   // 15 % of what is set
  }

  // ---- on the light ----
  const float half_red = curve::scale(0.5f, 203.0f / 65535);
  {
    mock_now_ms = 1000;
    Rig r;
    assert(r.sel.index == 0 && r.sel.published == 1 && !r.sw.state);
    r.set(true, 1, 0, 0, 0, 0.5f);                            // red at 50 %
    assert(r.shows(half_red, 0, 0, 0));
    // Breathing: begins from what shows, in the light's own colour; six seconds later at its lowest, 15 % of the
    // brightness (through the brightness curve, so the floor of the curve keeps it lit), then up again.
    r.sel.choose(effects::BREATHING);
    assert(r.light.effect() == effects::BREATHING && r.sel.index == effects::BREATHING && !r.sw.state && !r.light.rainbow());
    assert(r.shows(half_red, 0, 0, 0));
    r.run(6000);
    const float low = curve::scale(0.5f * 0.15f, 203.0f / 65535);
    assert(r.shows(low, 0, 0, 0, 0.0005f) && low > 0.0f && r.ch[0].steps() > 0);
    r.run(4000); assert(r.shows(half_red, 0, 0, 0, 0.002f));
    float top = 0.0f;
    for (int i = 0; i < 2000; i++) { r.run(10); top = std::max(top, r.ch[0].level); assert(r.ch[1].level == 0.0f && r.ch[2].level == 0.0f); }
    assert(top <= half_red + 1e-6f);                        // never above the light that is set
    // The brightness is the light's, as it is at this moment.
    r.state.remote_values.set_brightness(1.0f); r.state.current_values.set_brightness(1.0f);
    r.run(10000 - (mock_now_ms - 1000) % 10000); assert(r.light.effect() == effects::BREATHING && r.shows(1, 0, 0, 0, 0.002f));
    // On to the candle: a second's blend, then amber that never goes above the set brightness nor under four fifths of it.
    r.sel.choose(effects::CANDLE);
    assert(r.light.effect() == effects::CANDLE && r.sel.index == effects::CANDLE && r.shows(1, 0, 0, 0, 0.002f));
    r.run(1100);
    float least = 1.0f, jump = 0.0f, was = r.ch[0].level;
    for (int i = 0; i < 3000; i++) {
      r.run(10);
      assert(r.ch[0].level <= 1.0f && r.ch[1].level < 0.45f && r.ch[1].level > 0.1f && r.ch[2].level == 0.0f);
      least = std::min(least, r.ch[0].level); jump = std::max(jump, std::fabs(r.ch[0].level - was)); was = r.ch[0].level;
    }
    assert(least > 0.63f && least < 0.95f && jump < 0.09f);  // light = brightness squared: 0.8 of the brightness is 0.64 of the light
    // The rainbow switch takes over, and its "off" ends only the rainbow.
    r.sw.turn_on();
    assert(r.light.rainbow() && r.sw.state && r.sel.index == effects::RAINBOW);
    r.sel.choose(effects::OCEAN);
    assert(!r.sw.state && r.light.effect() == effects::OCEAN);
    r.sw.turn_off();
    assert(r.light.effect() == effects::OCEAN && r.sel.index == effects::OCEAN);
    r.run(1100);
    for (int i = 0; i < 1000; i++) { r.run(10); assert(r.ch[0].level <= 0.11f && r.ch[2].level > 0.1f && r.ch[1].level > 0.02f && r.ch[2].level <= 1.0f); }
    // None: back to the light's own colour over a second, then nothing more is written.
    r.sel.choose(effects::NONE);
    assert(r.light.effect() == effects::NONE && r.sel.index == 0);
    r.run(1100); assert(r.shows(1, 0, 0, 0));
    const int writes = r.ch[0].writes; r.run(500); assert(r.ch[0].writes == writes);
    // The rainbow through the select is the rainbow of the switch.
    r.sel.choose(effects::RAINBOW);
    assert(r.sw.state && r.light.rainbow());
    r.run(1000 + 25000); assert(r.shows(0, 1, 0, 0, 0.01f));
    r.sw.turn_off(); assert(r.sel.index == 0 && r.light.effect() == effects::NONE);
    r.sel.choose(17); assert(r.light.effect() == effects::NONE);   // no such place
  }
  // ---- an effect ends by itself when the light is given another colour, or turned off; brightness alone goes on ----
  for (effects::Kind kind : moving) {
    mock_now_ms = 50000;
    Rig r;
    r.set(true, 0, 1, 0, 0, 1.0f);
    r.sel.choose(kind); r.run(3000);
    r.state.remote_values.set_brightness(0.6f); r.state.current_values.set_brightness(0.6f);
    r.run(100); assert(r.light.effect() == kind);
    r.state.remote_values.set_rgbw(0, 0, 1, 0); r.state.current_values.set_rgbw(0, 0, 1, 0);
    r.run(10); assert(r.light.effect() == effects::NONE && r.sel.index == 0);
    r.run(1100); assert(r.shows(0, 0, curve::scale(0.6f, 405.0f / 65535), 0));
    r.sel.choose(kind); r.run(2000); assert(r.light.effect() == kind);
    r.state.remote_values.set_state(false);
    r.run(10); assert(r.light.effect() == effects::NONE && r.sel.index == 0);
    r.state.current_values.set_state(false); r.run(1100); assert(r.shows(0, 0, 0, 0));
    // Chosen while the light is off: the light comes on.
    r.sel.choose(kind);
    assert(r.state.turned_on == 1 && r.light.effect() == kind);
    // While the light itself is still dark (its fade-in has not begun) nothing shows.
    r.run(1100); assert(r.shows(0, 0, 0, 0));
  }
  // ---- part-way through a fade of the light (it reports the brightness it is at) the effect follows it ----
  {
    mock_now_ms = 777;
    Rig r;
    r.set(true, 0, 0, 1, 0, 1.0f);
    r.sel.choose(effects::BREATHING); r.run(10000);
    assert(r.shows(0, 0, 1, 0, 0.002f));
    r.state.current_values.set_brightness(0.5f);
    r.run(10000); assert(r.shows(0, 0, curve::scale(0.5f, 405.0f / 65535), 0, 0.002f));
  }
  // ---- without the select the light is as it was ----
  {
    HatchNightLight bare; bare.set_effect(effects::CANDLE); bare.loop(); assert(bare.effect() == effects::NONE);
  }
  std::puts("effects ok");
  return 0;
}
