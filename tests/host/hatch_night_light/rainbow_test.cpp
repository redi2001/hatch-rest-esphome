// Host test for the night light's rainbow: the arithmetic of the cycle, and how the light plays, begins and ends it.
// Driven by tests/test_hatch_night_light.py, with stand-ins for ESPHome's classes in mock/.
#include "hatch_night_light.h"
#include <cassert>
#include <cmath>
#include <cstdio>

using namespace esphome;
using namespace esphome::hatch_night_light;

static bool near(float a, float b, float tol = 0.004f) { return std::fabs(a - b) < tol; }
static bool is(const float v[4], float r, float g, float b, float w, float tol = 0.004f) {
  return near(v[0], r, tol) && near(v[1], g, tol) && near(v[2], b, tol) && near(v[3], w, tol);
}

struct Rig {
  output::FloatOutput ch[4];
  light::LightState state;
  HatchNightLight light;
  RainbowSwitch sw;
  explicit Rig(bool with_switch = true) {
    light.set_red(&ch[0]); light.set_green(&ch[1]); light.set_blue(&ch[2]); light.set_white(&ch[3]);
    if (with_switch) { sw.set_parent(&light); light.set_rainbow_switch(&sw); }
    light.setup_state(&state);
    light.setup();
  }
  // The light as it stands (no fade in progress): on or off, a colour, a brightness.
  void set(bool on, float r, float g, float b, float w, float brightness) {
    state.remote_values.set_state(on); state.remote_values.set_rgbw(r, g, b, w); state.remote_values.set_brightness(brightness);
    state.current_values = state.remote_values;
    light.write_state(&state);
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { mock_now_ms += 10; light.loop(); } }
  bool shows(float r, float g, float b, float w, float tol = 0.004f) const { return near(ch[0].level, r, tol) && near(ch[1].level, g, tol) && near(ch[2].level, b, tol) && near(ch[3].level, w, tol); }
};

int main() {
  // ---- the cycle: red for 1 s, then 25 s each to green, to blue and back to red, and round again ----
  {
    rainbow::Cycle c;
    const float black[4] = {0, 0, 0, 0};
    float v[4];
    c.start(black, 5000);
    c.at(5000, v); assert(is(v, 0, 0, 0, 0));
    c.at(5500, v); assert(is(v, 0.5f, 0, 0, 0));                 // fading in to red
    c.at(6000, v); assert(is(v, 1, 0, 0, 0) && c.step() == 1);
    c.at(6000 + 12500, v); assert(is(v, 0.5f, 0.5f, 0, 0));      // half-way: both at half, not a full yellow
    c.at(6000 + 25000, v); assert(is(v, 0, 1, 0, 0) && c.step() == 2);
    c.at(6000 + 37500, v); assert(is(v, 0, 0.5f, 0.5f, 0));
    c.at(6000 + 50000, v); assert(is(v, 0, 0, 1, 0) && c.step() == 3);
    c.at(6000 + 62500, v); assert(is(v, 0.5f, 0, 0.5f, 0));
    c.at(6000 + 75000, v); assert(is(v, 1, 0, 0, 0) && c.step() == 0);   // round again: red holds for a second
    c.at(6000 + 75500, v); assert(is(v, 1, 0, 0, 0));
    c.at(6000 + 76000 + 12500, v); assert(is(v, 0.5f, 0.5f, 0, 0) && c.step() == 1);
    // A long gap between two looks is caught up: three and a half rounds later it is where it should be.
    c.at(6000 + 76000 * 4 + 12500, v); assert(is(v, 0.5f, 0.5f, 0, 0) && c.step() == 1);
    // From a colour: the first second goes from that colour to red, channel by channel.
    const float sky[4] = {0, 0.8f, 1, 0.2f};
    c.start(sky, 100); c.at(600, v); assert(is(v, 0.5f, 0.4f, 0.5f, 0.1f));
    // What it starts from is kept within what a light can be.
    const float wild[4] = {7, -3, 0.5f, 2};
    c.start(wild, 0); c.at(0, v); assert(is(v, 1, 0, 0.5f, 1));
    // The millisecond counter wrapping (every 49 days) is not a jump.
    c.start(black, 0xFFFFFE00u); c.at(0xFFFFFE00u + 500, v); assert(is(v, 0.5f, 0, 0, 0));
    c.at(0xFFFFFE00u + 13500u, v); assert(c.step() == 1 && is(v, 0.5f, 0.5f, 0, 0));   // 1 s + 12.5 s after the start, past the wrap
  }
  // The light of a rainbow colour's channel, fully on, at brightness 50 % (the original's curve: red and green have
  // one floor, blue another).
  const float half = curve::scale(0.5f, 203.0f / 65535), half_blue = curve::scale(0.5f, 405.0f / 65535);
  const float yellow_green = std::pow(0.8f, 2.8f);   // the share of light of a colour number of 0.8

  // ---- on the light: the rainbow's colour at the light's brightness ----
  {
    mock_now_ms = 1000;
    Rig r;
    assert(!r.sw.state && !r.light.rainbow());
    r.set(true, 1, 0.8f, 0, 0, 0.5f);                            // a yellow at 50 %
    const float own_green = yellow_green * curve::scale(0.5f, 238.0f / 65535);
    assert(r.shows(half, own_green, 0, 0));
    r.sw.turn_on();
    assert(r.light.rainbow() && r.sw.state && r.state.turned_on == 0);
    assert(r.shows(half, own_green, 0, 0));                     // begins from what was showing: no jump
    r.run(1000); assert(r.shows(half, 0, 0, 0, 0.01f));           // one second later: red
    r.run(12500); assert(r.shows(half / 2, half / 2, 0, 0, 0.01f));
    r.run(12500); assert(r.shows(0, half, 0, 0, 0.01f));
    // Brightness is the light's, as it is at this moment: brighter at once, without touching the colour's progress.
    r.state.remote_values.set_brightness(1.0f); r.state.current_values.set_brightness(1.0f);
    r.run(12500); assert(r.light.rainbow() && r.shows(0, 0.5f, 0.5f, 0, 0.01f));
    // Part-way through a brightness fade (the light reports the brightness it is at) the rainbow follows it.
    r.state.current_values.set_brightness(0.5f);
    r.run(20); assert(r.shows(0, half * 0.5f, half_blue * 0.5f, 0, 0.01f));
    r.state.current_values.set_brightness(1.0f);
    // Switched off: a second's blend to the light's own colour, starting from what the rainbow was showing.
    const float g0 = r.ch[1].level, b0 = r.ch[2].level;
    r.sw.turn_off();
    assert(!r.light.rainbow() && !r.sw.state && near(r.ch[1].level, g0) && near(r.ch[2].level, b0));
    r.run(500); assert(r.shows(0.5f, (g0 + yellow_green) / 2, b0 / 2, 0, 0.02f));
    r.run(600); assert(r.shows(1, yellow_green, 0, 0));
    const int writes = r.ch[0].writes; r.run(500); assert(r.ch[0].writes == writes);   // then nothing more is written
  }
  // ---- it ends by itself when the light is given another colour, or turned off ----
  {
    mock_now_ms = 50000;
    Rig r;
    r.set(true, 1, 0, 0, 0, 1.0f);
    r.sw.turn_on(); r.run(1000 + 25000);
    assert(r.shows(0, 1, 0, 0, 0.01f));
    r.state.remote_values.set_brightness(0.6f); r.state.current_values.set_brightness(0.6f);   // brightness alone: goes on
    r.run(100); assert(r.light.rainbow());
    r.state.remote_values.set_rgbw(0, 0, 1, 0); r.state.current_values.set_rgbw(0, 0, 1, 0);   // a colour is picked
    r.run(10); assert(!r.light.rainbow() && !r.sw.state);
    r.run(1100); assert(r.shows(0, 0, curve::scale(0.6f, 405.0f / 65535), 0));

    r.sw.turn_on(); r.run(5000); assert(r.light.rainbow());
    r.state.remote_values.set_state(false);                      // turned off (the fade to dark is the light's)
    r.run(10); assert(!r.light.rainbow() && !r.sw.state);
    r.state.current_values.set_state(false); r.run(1100); assert(r.shows(0, 0, 0, 0));
  }
  // ---- switched on while the light is off: the light comes on, and the rainbow fades in from dark ----
  {
    mock_now_ms = 900000;
    Rig r;
    r.set(false, 0, 1, 0, 0, 0.5f);
    assert(r.shows(0, 0, 0, 0));
    r.sw.turn_on();
    assert(r.state.turned_on == 1 && r.light.rainbow() && r.shows(0, 0, 0, 0));
    r.state.current_values.set_state(true);                     // (the light's own fade-in, done at once here)
    r.run(500); assert(r.shows(half / 2, 0, 0, 0, 0.01f));
    r.run(500); assert(r.shows(half, 0, 0, 0, 0.01f));
    r.sw.turn_on(); r.run(12500); assert(r.shows(half / 2, half / 2, 0, 0, 0.01f));   // on again while on: not begun again
  }
  // ---- without the switch, and before the light exists, nothing is needed ----
  {
    mock_now_ms = 10;
    Rig r(false);
    r.set(true, 0, 0, 1, 0, 1.0f);
    r.light.set_rainbow(true); r.run(1000); assert(r.shows(1, 0, 0, 0, 0.01f));
    r.light.set_rainbow(false); r.run(1100); assert(r.shows(0, 0, 1, 0));
    HatchNightLight bare; bare.set_rainbow(true); bare.loop(); assert(!bare.rainbow());
  }
  puts("rainbow ok");
  return 0;
}
