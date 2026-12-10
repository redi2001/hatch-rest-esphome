// The night-light button has a light of its own that covers a favourite's light (as on the original firmware), and
// a volume or brightness button can start repeating sooner than a "hold".
#include "hatch_plus.h"
#include <cassert>
#include <cmath>
#include <cstring>
using namespace esphome;
using namespace esphome::hatch_plus;
static bool near(float a, float b) { return std::fabs(a - b) < 0.0005f; }
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock, rainbow;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  std::vector<std::string> events;
  Trigger<std::string, std::string> trigger;
  explicit Rig(uint32_t repeat_delay = 0) {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display); controller.set_rainbow_switch(&rainbow);
    stock.on_control = [&](const std::string &value) {
      if (value == "None") { player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); return; }
      player.make_call().set_media_url("hatch-library:///" + value + ".wav").perform();
    };
    controller.set_night_light_brightness(0.58f);
    if (repeat_delay) controller.set_repeat_delay_ms(repeat_delay);
    controller.add_button("night", "night_light", "none");
    controller.add_button("up", "brightness_up", "none");
    controller.add_button("down", "brightness_down", "none");
    trigger.callbacks.push_back([this](std::string b, std::string g) { events.push_back(b + ":" + g); });
    controller.add_button_trigger(&trigger);
    controller.setup();
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { clock_ms += 10; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  void tap(const std::string &name) { controller.button_event(name, true); run(60); controller.button_event(name, false); run(400); }
  // White alone, as a light holds it: the colours at brightness 0, white at 1.
  bool is_night(float brightness) const { const auto &v = light.remote_values; return v.on && v.color_brightness == 0 && v.white == 1 && near(v.brightness, brightness); }
  bool is_red(float brightness) const { const auto &v = light.remote_values; return v.on && v.red == 1 && v.green == 0 && v.color_brightness == 1 && v.white == 0 && near(v.brightness, brightness); }
};
int main() {
  preferences = Preferences{}; clock_ms = 1000;
  {
    Rig r;
    // Everything off: the button turns on its own light, white at the brightness it starts with. It acts as the
    // finger lifts, without waiting to see whether a second tap follows.
    r.controller.button_event("night", true); r.run(60); r.controller.button_event("night", false); r.run(20);
    assert(r.is_night(0.58f) && r.light.calls == 1);
    r.run(400); assert(r.light.calls == 1 && r.events == std::vector<std::string>{"night:tap"});
    // Again, with nothing underneath: dark.
    r.tap("night"); assert(!r.light.remote_values.on);
    // A favourite is playing: red at 5 % with the ocean.
    r.stock.state = "Ocean"; r.text.state = "x"; r.player.volume = 0.3f;
    r.light.remote_values = {true, 1, 0, 0, 0, 0.05f, 1};
    assert(r.controller.store_preset(0, "Red")); assert(r.controller.apply_preset(0)); r.run(3000);
    assert(r.is_red(0.05f) && r.player.playing);
    // The button covers its light with the night light; the sound goes on.
    r.tap("night"); assert(r.is_night(0.58f) && r.player.playing);
    // And uncovers it: the favourite's red is back.
    r.tap("night"); assert(r.is_red(0.05f) && r.player.playing);
    // The rainbow under it is put back as well.
    r.rainbow.state = true;
    r.tap("night"); assert(r.is_night(0.58f) && !r.rainbow.state);
    r.tap("night"); assert(r.is_red(0.05f) && r.rainbow.state);
    r.rainbow.state = false;
    // A favourite that brings its own light ends the night light: the next press covers that favourite.
    r.tap("night"); assert(r.is_night(0.58f));
    assert(r.controller.apply_preset(0)); r.run(3000); assert(r.is_red(0.05f));
    r.tap("night"); assert(r.is_night(0.58f));
    r.tap("night"); assert(r.is_red(0.05f));
    // Turning everything off ends it too; then the button is the night light alone again.
    r.tap("night"); r.controller.stop(); r.run(3000);
    assert(!r.light.remote_values.on && !r.player.playing);
    r.tap("night"); assert(r.is_night(0.58f));
    // Turned off from somewhere else (Home Assistant) while it was on: the next press turns it on, it does not "uncover".
    r.light.remote_values.on = false;
    r.tap("night"); assert(r.is_night(0.58f));
    // The brightness buttons change the night light's brightness, and it keeps that for next time.
    const int saves = preferences.saves;
    r.tap("up"); assert(r.is_night(0.68f));
    r.run(1000); assert(preferences.saves == saves);     // written a little later, not at the press
    r.run(2000); assert(preferences.saves == saves + 1);
    r.tap("night"); r.tap("night"); assert(r.is_night(0.68f));
  }
  {
    Rig r;                                               // after a restart: the brightness it was left at
    r.tap("night"); assert(r.is_night(0.68f));
    r.tap("night"); assert(!r.light.remote_values.on);
    // A favourite's light is not the night light: its brightness is its own.
    assert(r.controller.apply_preset(0)); r.run(3000);
    r.tap("up"); assert(r.is_red(0.15f)); r.run(2500);
    r.tap("night"); assert(r.is_night(0.68f));
    r.tap("night"); assert(r.is_red(0.15f));
    r.controller.stop(); r.run(3000);
    // "This light, as it is now" becomes the night light (the action Home Assistant has for it).
    assert(!r.controller.capture_night_light());         // nothing is on: nothing to take
    r.light.remote_values = {true, 0, 0.92f, 1, 0, 0.3f, 1};
    assert(r.controller.capture_night_light());
    r.light.remote_values.on = false;
    r.tap("night");
    assert(r.light.remote_values.on && r.light.remote_values.blue == 1 && near(r.light.remote_values.green, 0.92f) && near(r.light.remote_values.brightness, 0.3f));
  }
  {
    Rig r;                                               // and that is kept too
    r.tap("night");
    assert(r.light.remote_values.blue == 1 && near(r.light.remote_values.brightness, 0.3f));
  }
  {
    // A damaged setting is replaced by the starting one.
    NightLightStore bad{}; bad.brightness = 0.0f;
    auto pref = global_preferences->make_preference<NightLightStore>(NIGHT_LIGHT_STORAGE_KEY);
    assert(pref.save(&bad) && global_preferences->sync());
    Rig r; r.tap("night"); assert(r.is_night(0.58f));
  }
  // ---- held volume and brightness buttons, without the original's ramp ----
  {
    // With a repeat delay of its own (400 ms) a held button starts to step sooner than a "hold" (800 ms), and its
    // release, short of a hold, is still the end of a hold: no extra step, and reported as one.
    preferences = Preferences{};
    Rig r(400);
    r.light.remote_values = {true, 1, 0, 0, 0, 0.2f, 1};
    r.controller.button_event("up", true);
    r.run(390); assert(near(r.light.remote_values.brightness, 0.2f));
    r.run(20); assert(near(r.light.remote_values.brightness, 0.3f));       // the first step, at 400 ms
    r.run(150); assert(near(r.light.remote_values.brightness, 0.4f));      // then every 150 ms
    r.run(40); r.controller.button_event("up", false); r.run(600);         // let go at 600 ms
    assert(near(r.light.remote_values.brightness, 0.4f));
    assert(r.events == std::vector<std::string>{"up:hold"});
    r.events.clear(); r.tap("up"); r.run(500);
    assert(near(r.light.remote_values.brightness, 0.5f) && r.events == std::vector<std::string>{"up:tap"});
  }
  return 0;
}
