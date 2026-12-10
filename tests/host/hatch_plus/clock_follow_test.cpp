// The clock is kept as bright as the night light while the "follows" switch is on, and favourites leave the
// clock's light alone.
#include "hatch_plus.h"
#include <cassert>
#include <cmath>
using namespace esphome;
using namespace esphome::hatch_plus;
static bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock, follow;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  explicit Rig(bool with_switch = true) {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    if (with_switch) controller.set_clock_follow_switch(&follow);
    controller.set_text(&text); controller.set_display(&display);
    repeat.on_control = [&](bool value) { player.make_call().set_command(value ? media_player::MEDIA_PLAYER_COMMAND_REPEAT_ONE : media_player::MEDIA_PLAYER_COMMAND_REPEAT_OFF).perform(); };
    stock.on_control = [&](const std::string &value) {
      if (value == "None") { player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); return; }
      player.make_call().set_media_url("hatch-library:///" + value + ".wav").perform();
    };
    clock.remote_values.on = true; clock.remote_values.brightness = 0.25f;   // where the display starts
    follow.state = true;
    controller.setup();
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { clock_ms += 10; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  // The display's step (0-20).
  int step_now() const { return clock_step(clock.remote_values.brightness); }
};
int main() {
  // ---- the steps ----
  // The light's brightness is on the original firmware's scale: 4-5 % is a dim bedtime light (step 2), 40 % a
  // wake-up light (step 8). Any light at all is at least step 2; only a light that is off is step 1.
  // On the display the follower uses steps 5-20: the light off is step 5 (where the original's clock was set on the
  // owner's units), any light is at least step 6, the brightest is the top step.
  assert(CLOCK_STEPS == 21 && follow_step(false, 1.0f) == 5 && follow_step(true, 0.0f) == 5 && follow_step(true, -1.0f) == 5);
  assert(follow_step(true, 0.01f) == 6 && follow_step(true, 0.04f) == 6 && follow_step(true, 0.05f) == 6);
  assert(follow_step(true, 0.40f) == 12 && follow_step(true, 0.6f) == 15 && follow_step(true, 1.0f) == 20 && follow_step(true, 7.0f) == 20);
  for (int pct = 1, last = 6; pct <= 100; pct++) { const int step = follow_step(true, pct / 100.0f); assert(step >= last && step <= 20); last = step; }
  assert(clock_step(0.0f) == 0 && clock_step(1.0f / 65535.0f) == 0 && clock_step(16383.0f / 65535.0f) == 5 && clock_step(0.25f) == 5);
  assert(clock_step(1.0f) == 20 && clock_step(9.0f) == 20 && clock_step(-1.0f) == 0);
  for (int step = 0; step <= 20; step++) assert(clock_step(setting_of_step(step)) == step);
  // Home Assistant holds a brightness as n/255: the middle of a step stays in the step after that rounding.
  for (int step = 0; step <= 20; step++) assert(clock_step(std::round(setting_of_step(step) * 255.0f) / 255.0f) == step);
  assert(clock_level(true, 1.0f) == 15 && clock_level(true, 0.40f) == 8 && clock_level(true, 0.05f) == 2 && clock_level(true, 0.04f) == 2);
  assert(clock_level(true, 0.01f) == 2 && clock_level(true, 0.0f) == 1 && clock_level(true, 0.6f) == 10 && clock_level(true, 0.2f) == 5);
  assert(clock_level(false, 1.0f) == 1 && clock_level(true, 7.0f) == 15 && clock_level(true, -1.0f) == 1);
  assert(clock_level(true, std::nanf("")) == 1);

  {  // The clock goes where the light is, in the display's steps.
    preferences = Preferences{}; clock_ms = 1000;
    Rig r;
    r.light.remote_values = {true, 1, 0, 0, 0, 0.05f, 1};
    r.controller.loop();
    assert(r.step_now() == 6 && r.clock.calls == 1 && r.clock.remote_values.on);
    r.controller.loop(); r.controller.loop();
    assert(r.clock.calls == 1);                                   // settled: nothing more is sent
    r.light.remote_values.brightness = 0.04f; r.controller.loop();
    assert(r.clock.calls == 1);                                   // the same step
    r.light.remote_values.brightness = 1.0f; r.controller.loop();
    assert(r.step_now() == 20 && r.clock.calls == 2);
    r.light.remote_values.on = false; r.controller.loop();        // light off: the lowest step, not dark
    assert(r.step_now() == 5 && r.clock.remote_values.on && r.clock.calls == 3);
    r.light.remote_values = {true, 0, 0, 1, 0, 0.40f, 1}; r.controller.loop();
    assert(r.step_now() == 12);
  }
  {  // Switched off: the clock keeps what it was given.
    preferences = Preferences{}; clock_ms = 1000;
    Rig r;
    r.follow.state = false;
    r.light.remote_values = {true, 1, 0, 0, 0, 0.05f, 1};
    r.controller.loop();
    assert(r.clock.calls == 0 && near(r.clock.remote_values.brightness, 0.25f));
    r.clock.remote_values.brightness = 0.4f;                      // set by hand
    r.light.remote_values.brightness = 1.0f; r.controller.loop();
    assert(r.clock.calls == 0 && near(r.clock.remote_values.brightness, 0.4f));
    r.follow.state = true; r.controller.loop();                   // switched back on: it catches up at once
    assert(r.step_now() == 20);
  }
  {  // No switch in the config: nothing follows.
    preferences = Preferences{}; clock_ms = 1000;
    Rig r(false);
    r.light.remote_values = {true, 1, 0, 0, 0, 0.05f, 1};
    r.controller.loop();
    assert(r.clock.calls == 0);
  }
  {  // The display switched off by hand stays off, and a light effect is not chased.
    preferences = Preferences{}; clock_ms = 1000;
    Rig r;
    r.clock.remote_values.on = false;
    r.light.remote_values = {true, 1, 0, 0, 0, 0.05f, 1};
    r.controller.loop();
    assert(r.clock.calls == 0 && !r.clock.remote_values.on);
    r.clock.remote_values.on = true; r.controller.loop();
    assert(r.step_now() == 6);
    const int calls = r.clock.calls;
    r.light.effect_index = 1;                                     // the sound pulse is moving the brightness
    for (float b : {0.9f, 0.1f, 0.6f}) { r.light.remote_values.brightness = b; r.controller.loop(); }
    assert(r.clock.calls == calls && r.step_now() == 6);
    r.light.effect_index = 0; r.controller.loop();                // effect over: follows again
    assert(r.step_now() == 15);
  }
  {  // A favourite saved with a bright clock does not bring that clock back; the clock follows the favourite's light.
    preferences = Preferences{}; clock_ms = 1000;
    Rig r;
    r.follow.state = false;
    r.stock.state = "Ocean"; r.text.state = "x"; r.player.volume = 0.3f;
    r.light.remote_values = {true, 1, 0, 0, 0, 0.05f, 1};
    r.clock.remote_values.on = true; r.clock.remote_values.brightness = 1.0f;
    assert(r.controller.store_preset(0, "Dim"));
    r.light.remote_values = {true, 0, 1, 0, 0, 1.0f, 1};
    r.clock.remote_values.brightness = 0.4f; r.clock.calls = 0;   // the clock set by hand since
    assert(r.controller.apply_preset(0)); r.run(2000);
    assert(near(r.light.remote_values.brightness, 0.05f));
    assert(r.clock.calls == 0 && near(r.clock.remote_values.brightness, 0.4f));   // not following: untouched
    r.follow.state = true; r.run(50);
    assert(r.step_now() == 6);                          // following: as dim as the favourite's light
    r.light.remote_values.brightness = 1.0f; r.run(50);
    assert(r.step_now() == 20);
    assert(r.controller.apply_preset(0)); r.run(2000);
    assert(r.step_now() == 6);
  }
  return 0;
}
