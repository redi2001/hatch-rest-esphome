// Host test for "With the sound": the smoothing (sound_follow.h) on known level shapes, the mapping with its depth,
// and the night light playing it with a level handed in (hatch_night_light.h). Driven by
// tests/test_hatch_night_light.py, with stand-ins for ESPHome's classes in mock/.
#include "hatch_night_light.h"
#include <cassert>
#include <cmath>
#include <cstdio>

using namespace esphome;
using namespace esphome::hatch_night_light;

static bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

// The envelope after `ms` of a steady level, starting from `from`, stepped every `step` ms.
static float after(float from, float level, uint32_t ms, uint32_t step) {
  sound::Follow f;
  f.start(1000);
  f.envelope = from;
  for (uint32_t t = step; t <= ms; t += step) f.step(level, 1000 + t);
  return f.envelope;
}

int main() {
  // ---- the smoothing: a quick rise, a slower fall, the same shape whatever the render pace ----
  for (uint32_t step : {10u, 20u, 25u}) {
    // Rise from 0 to a full swing: most of the way in two attack times, all of it soon after.
    const float rise = after(0.0f, 1.0f, 100, step);
    assert(rise > 0.75f && rise < 0.90f);
    assert(after(0.0f, 1.0f, 250, step) > 0.95f);
    // Fall from 1 to silence: about a third left after one release time, and still something after 150 ms.
    const float fall = after(1.0f, 0.0f, 300, step);
    assert(fall > 0.28f && fall < 0.45f);
    assert(after(1.0f, 0.0f, 150, step) > 0.5f);
    assert(after(1.0f, 0.0f, 1500, step) < 0.02f);
    // Nothing plays: back to the set brightness, gently (not in one step), from the deepest dip.
    assert(after(0.0f, -1.0f, 100, step) < 0.3f);
    assert(after(0.0f, -1.0f, 2000, step) > 0.97f);
    assert(after(0.0f, NAN, 2000, step) > 0.97f);   // not a number: as nothing playing
  }
  // The pace hardly matters: 10 ms and 33 ms steps end close together.
  assert(near(after(0.0f, 1.0f, 330, 10), after(0.0f, 1.0f, 330, 33), 0.05f));
  assert(near(after(1.0f, 0.0f, 330, 10), after(1.0f, 0.0f, 330, 33), 0.05f));
  // A level above 1 counts as 1; the envelope never leaves 0..1 for levels in range.
  assert(after(0.5f, 7.0f, 2000, 20) <= 1.0f + 1e-6f);
  {
    sound::Follow f; f.start(0);
    uint32_t now = 0; float lowest = 1.0f, highest = 0.0f;
    for (int i = 0; i < 5000; i++) {   // a beat: 100 ms full, 400 ms of nothing, at 20 ms steps
      now += 20;
      const float e = f.step((i % 25) < 5 ? 1.0f : 0.0f, now);
      assert(e >= 0.0f && e <= 1.0f);
      if (i > 100) { lowest = std::min(lowest, e); highest = std::max(highest, e); }
    }
    assert(highest > 0.8f && lowest < 0.35f);   // the beat shows as a clear swing
  }
  // Time standing still changes nothing; a long gap counts as one second; the counter wrapping round is a step.
  {
    sound::Follow f; f.start(500); f.envelope = 0.4f;
    assert(f.step(1.0f, 500) == 0.4f);
    f.step(0.0f, 500 + 60000);   // a minute without a render: as one second of the level
    assert(f.envelope < 0.1f);
    sound::Follow w; w.start(0xFFFFFFF0u); w.envelope = 0.0f;
    w.step(1.0f, 0x00000004u);   // 20 ms across the wrap
    assert(w.envelope > 0.2f && w.envelope < 0.4f);
  }

  // ---- the mapping: from the floor to the set brightness; the depth moves the floor ----
  assert(near(sound::floor_of(0.0f), 0.6f, 1e-6f) && near(sound::floor_of(1.0f), 0.1f, 1e-6f));
  assert(near(sound::floor_of(0.2f), 0.5f, 1e-6f) && near(sound::floor_of(0.5f), 0.35f, 1e-6f) && near(sound::floor_of(0.8f), 0.2f, 1e-6f));
  assert(sound::floor_of(-3.0f) == sound::floor_of(0.0f) && sound::floor_of(9.0f) == sound::floor_of(1.0f));
  assert(sound::floor_of(NAN) == sound::floor_of(sound::DEPTH_UNKNOWN));
  for (float depth : {0.0f, 0.2f, 0.5f, 0.8f, 1.0f}) {
    assert(near(sound::share(0.0f, depth), sound::floor_of(depth), 1e-6f));
    assert(sound::share(1.0f, depth) == 1.0f && sound::share(3.0f, depth) == 1.0f && sound::share(-1.0f, depth) == sound::floor_of(depth));
    float before = 0.0f;
    for (float e = 0.0f; e <= 1.0f; e += 0.05f) { const float s = sound::share(e, depth); assert(s >= before); before = s; }
  }
  assert(sound::share(0.3f, 0.8f) < sound::share(0.3f, 0.2f));   // deeper: lower in the quiet

  // ---- the light playing it ----
  {
    output::FloatOutput ch[4];
    light::LightState state;
    HatchNightLight light;
    EffectSelect sel;
    float level = -1.0f, depth = 0.8f;
    int level_reads = 0;
    light.set_red(&ch[0]); light.set_green(&ch[1]); light.set_blue(&ch[2]); light.set_white(&ch[3]);
    sel.set_parent(&light); light.set_effect_select(&sel);
    light.set_sound_level([&]() { ++level_reads; return level; });
    light.set_sound_depth([&]() { return depth; });
    light.setup_state(&state);
    light.setup();
    state.remote_values.set_state(true); state.remote_values.set_rgbw(0.0f, 0.0f, 1.0f, 0.0f); state.remote_values.set_brightness(0.6f);
    state.current_values = state.remote_values;
    light.write_state(&state);
    auto run = [&](uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { mock_now_ms += 10; light.loop(); } };
    run(100);
    const float steady = ch[2].level;
    assert(steady > 0.0f && ch[0].level == 0.0f);
    sel.choose(effects::SOUND);
    assert(light.effect() == effects::SOUND && sel.index == effects::SOUND);
    run(1500);
    // Nothing plays: the light's own colour at the brightness that is set, as if no effect played.
    assert(near(ch[2].level, steady, 0.002f) && ch[0].level == 0.0f && ch[1].level == 0.0f);
    assert(level_reads > 50 && level_reads < 200);   // read at the light's pace (50 a second), not every loop
    // Silence playing: down to the floor (0.2 of the brightness at a depth of 80 %), and still blue only.
    level = 0.0f; run(2000);
    const float quiet = ch[2].level;
    assert(quiet < steady * 0.3f && quiet > 0.0f && ch[0].level == 0.0f);
    // A loud moment: up to the set brightness, never above it.
    level = 1.0f; run(400);
    assert(near(ch[2].level, steady, steady * 0.03f) && ch[2].level <= steady + 1e-6f);
    // Shallower: the quiet sits higher.
    level = 0.0f; depth = 0.2f; run(2000);
    assert(ch[2].level > quiet * 2.0f && ch[2].level < steady);
    // The sound stops: back to the set brightness.
    level = -1.0f; run(3000);
    assert(near(ch[2].level, steady, 0.002f));
    // Nothing published while it plays: the light's own values are as they were.
    assert(state.remote_values.get_brightness() == 0.6f);
    // A new colour ends it, as for every effect.
    state.remote_values.set_rgbw(1.0f, 0.0f, 0.0f, 0.0f); state.current_values = state.remote_values;
    run(20);
    assert(light.effect() == effects::NONE);
  }
  {
    // Without a level (a config without follows_sound): it holds the brightness that is set.
    output::FloatOutput ch[4];
    light::LightState state;
    HatchNightLight light;
    light.set_red(&ch[0]); light.set_green(&ch[1]); light.set_blue(&ch[2]); light.set_white(&ch[3]);
    light.setup_state(&state);
    light.setup();
    state.remote_values.set_state(true); state.remote_values.set_rgbw(0.0f, 1.0f, 0.0f, 0.0f); state.remote_values.set_brightness(0.5f);
    state.current_values = state.remote_values;
    light.write_state(&state);
    for (int i = 0; i < 10; i++) { mock_now_ms += 10; light.loop(); }
    const float steady = ch[1].level;
    light.set_effect(effects::SOUND);
    for (int i = 0; i < 200; i++) { mock_now_ms += 10; light.loop(); }
    assert(near(ch[1].level, steady, 0.002f));
  }
  std::puts("sound follow: ok");
  return 0;
}
