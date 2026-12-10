// LightSound (light_sound.h) with a pretend lamp and player: built from light_sound.cpp alone. The fades between
// sounds, the original's fade times, the volume limit and its glide, a schedule's slow sound and slow light, a
// favourite's light and effect, the night-light button's light over it, and the volume and brightness buttons' steps.
// Run at three uptimes.
#include "light_sound.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>
using namespace esphome::hatch_plus;

#ifndef HATCH_TEST_CLOCK_BASE
#define HATCH_TEST_CLOCK_BASE 0u
#endif

static bool near(float a, float b, float by = 0.0005f) { return std::fabs(a - b) < by; }

struct Out : Outputs {
  uint32_t now{HATCH_TEST_CLOCK_BASE};
  // The player.
  bool playing{false}, muted{false}, repeat{false}, follows{true};
  float volume{0.5f};
  std::string plays, asked;
  std::vector<float> volumes;
  std::vector<std::string> started;
  int stops{0}, changing{0}, steps_up{0}, steps_down{0};
  // The lamp.
  bool on{false};
  LightSnapshot light{1, 1, 1, 0, 1, 1};
  uint8_t effect{EFFECT_NONE};
  std::vector<uint8_t> effects;       // every effect asked for, in order
  uint32_t light_ms{0};
  bool ended_effect{false};
  int light_calls{0}, offs{0}, taken{0};
  bool sunrise{false};
  LightSnapshot sunrise_to{};
  uint32_t out_now_ms() const override { return now; }
  bool out_playing() const override { return playing; }
  bool out_muted() const override { return muted; }
  float out_volume() const override { return volume; }
  void out_set_volume(float v) override { volume = v; volumes.push_back(v); }
  void out_repeat(bool r) override { repeat = r; }
  void out_play(const std::string &uri) override { asked = uri; if (follows) { plays = uri; playing = true; started.push_back(uri); } }
  void out_stop_sound() override { ++stops; asked.clear(); if (follows) { playing = false; plays.clear(); } }
  void out_volume_step(bool up) override { (up ? steps_up : steps_down)++; volume += up ? 0.05f : -0.05f; }
  void out_sound_changing() override { ++changing; }
  bool out_light_on() const override { return on; }
  LightSnapshot out_light() const override { return light; }
  void out_light_to(bool state, const LightSnapshot &to, uint32_t ms, bool end_effect) override {
    on = state; light = to; light_ms = ms; ended_effect = end_effect; ++light_calls;
    if (end_effect) effect = EFFECT_NONE;
  }
  void out_light_off() override { on = false; ++offs; }
  void out_brightness(float b, uint32_t ms) override { light.brightness = b; light_ms = ms; ++light_calls; }
  void out_light_level(bool state, float b) override { on = state; light.brightness = b; light_ms = 0; ++light_calls; }
  uint8_t out_effect() const override { return effect; }
  void out_set_effect(uint8_t e) override { effect = e; effects.push_back(e); }
  void out_light_taken() override { ++taken; }
  void out_sunrise_goal(LightSnapshot &l) override { if (sunrise) l = sunrise_to; }
};
struct Rig {
  Out o;
  NightLightStore night{};
  LightSound ls{o, night};
  void pass(uint32_t ms, uint32_t step = 10) { for (uint32_t t = 0; t < ms; t += step) { o.now += step; ls.fade_loop(); ls.ramp_loop(); } }
  void sound_on(const char *uri, float volume) { o.playing = true; o.plays = uri; o.volume = volume; }
};
static std::unique_ptr<Favorite> favourite(bool light_on, float brightness, uint8_t effect = EFFECT_NONE) {
  auto f = std::make_unique<Favorite>();
  f->light_on = light_on;
  f->red = 1.0f; f->green = 0.2f; f->blue = 0.1f; f->white = 0.0f; f->color_brightness = 1.0f; f->brightness = brightness;
  f->flags = flags_with_effect(FLAG_STOCK_SCALE, effect);
  return f;
}

int main() {
  {  // A sound from silence: quiet first, started at once, and up to its volume once the player follows.
    Rig r;
    assert(r.ls.fade_idle() && !r.ls.audible() && near(r.ls.volume_heading(), 0.5f));
    r.ls.start_sound(0.4f, "a", true);
    assert(r.o.started == std::vector<std::string>{"a"} && r.o.repeat && near(r.o.volume, 0.02f) && r.o.changing == 1);
    assert(!r.ls.fade_idle() && !r.ls.fading_out() && !r.ls.fading_in() && r.ls.expects_sound() && near(r.ls.volume_heading(), 0.4f));
    r.pass(110);
    assert(!r.ls.fading_in());
    r.pass(10);
    assert(r.ls.fading_in());
    r.pass(200);
    assert(r.o.volume > 0.15f && r.o.volume < 0.27f);
    r.pass(200);
    assert(r.ls.fade_idle() && near(r.o.volume, 0.4f));
    for (size_t i = 1; i < r.o.volumes.size(); ++i) assert(r.o.volumes[i] >= r.o.volumes[i - 1]);
  }
  {  // Over a sound that can be heard: out in a quarter of a second, then the change, then in.
    Rig r;
    r.sound_on("old", 0.6f);
    r.ls.start_sound(0.3f, "new", false);
    assert(r.ls.fading_out() && r.o.started.empty() && r.o.changing == 0);
    r.pass(120);
    assert(r.o.volume < 0.6f && r.o.volume > 0.02f && r.o.plays == "old");
    // Another one in the middle replaces it: the first is never started, and the way down goes on from here.
    const float at = r.o.volume;
    r.ls.start_sound(0.5f, "newer", true);
    assert(r.ls.fading_out() && r.o.started.empty());
    r.pass(40);
    assert(r.o.volume < at);
    r.pass(210);
    assert(r.o.started == std::vector<std::string>{"newer"} && near(r.o.volume, 0.02f) && r.o.repeat);
    r.pass(120 + 400);
    assert(r.ls.fade_idle() && near(r.o.volume, 0.5f));
  }
  {  // Stopping: out, stopped, and the volume back where it was.
    Rig r;
    r.sound_on("old", 0.6f);
    r.ls.fade_out_and_stop();
    assert(r.ls.fading_out() && r.o.stops == 0 && !r.ls.expects_sound());
    r.pass(250);
    assert(r.o.stops == 1 && !r.o.playing && near(r.o.volume, 0.02f));
    r.pass(120);
    assert(r.ls.fade_idle() && near(r.o.volume, 0.6f));
    // Nothing to hear: stopped at once, and the volume is not touched.
    const size_t writes = r.o.volumes.size();
    r.ls.fade_out_and_stop();
    assert(r.o.stops == 2 && r.ls.fade_idle() && r.o.volumes.size() == writes);
    // Muted counts as nothing to hear: no ramp, which would be heard as the old sound coming back.
    r.sound_on("old", 0.6f);
    r.o.muted = true;
    r.ls.start_sound(0.3f, "new", true);
    assert(!r.ls.fading_out() && r.o.started.back() == "new");
    // A stop in the middle of a fade goes back to where that fade was heading.
    r.o.muted = false;
    r.pass(200);
    assert(r.ls.fading_in());
    r.ls.fade_out_and_stop();
    r.pass(1000);
    assert(r.ls.fade_idle() && !r.o.playing && near(r.o.volume, 0.3f));
  }
  {  // A player that never follows is waited for three seconds, no longer.
    Rig r;
    r.o.follows = false;
    r.ls.start_sound(0.4f, "a", true);
    r.pass(2990);
    assert(!r.ls.fade_idle() && !r.ls.fading_in());
    r.pass(10);
    assert(r.ls.fading_in());
    r.pass(400);
    assert(r.ls.fade_idle() && near(r.o.volume, 0.4f));
  }
  {  // The original's times go by the volume: 3 s out and 2 s in for the whole range, 10 s in at a schedule's start.
    Rig r;
    r.ls.set_stock(true);
    r.sound_on("old", 0.5f);
    r.ls.start_sound(0.5f, "new", true);
    r.pass(1490);
    assert(r.ls.fading_out() && r.o.started.empty());
    r.pass(10);
    assert(r.o.started.size() == 1);
    r.pass(120);
    assert(r.ls.fading_in());
    r.pass(990);
    assert(r.ls.fading_in());
    r.pass(10);
    assert(r.ls.fade_idle() && near(r.o.volume, 0.5f));
    r.ls.fade_out_and_stop(); r.pass(3000);
    r.ls.begin_schedule_start(0, 0, true);
    r.ls.start_sound(0.5f, "sched", true);
    r.ls.end_schedule_start();
    r.pass(120 + 4990);
    assert(r.ls.fading_in());
    r.pass(10);
    assert(r.ls.fade_idle());
    // An alarm back from a snooze opens as any sound does.
    r.ls.fade_out_and_stop(); r.pass(3000);
    r.ls.begin_schedule_start(0, 0, false);
    r.ls.start_sound(0.5f, "back", true);
    r.ls.end_schedule_start();
    r.pass(120 + 1000);
    assert(r.ls.fade_idle());
  }
  {  // By hand from an app or the page (set_quick): with the original's times, a third of a second out and in at most.
    Rig r;
    r.ls.set_stock(true);
    r.sound_on("old", 0.8f);
    r.ls.set_quick(true);
    r.ls.start_sound(0.8f, "new", true);
    r.ls.set_quick(false);                        // read when the fade begins: the fade keeps its times
    r.pass(320);
    assert(r.ls.fading_out() && r.o.started.empty());
    r.pass(10);
    assert(r.o.started.size() == 1);               // out in 330 ms (2.4 s otherwise)
    r.pass(120);
    assert(r.ls.fading_in());
    r.pass(320);
    assert(r.ls.fading_in());
    r.pass(10);
    assert(r.ls.fade_idle() && near(r.o.volume, 0.8f));   // in over 330 ms (1.6 s otherwise)
    // Quieter than a third of a second's worth by the original's times: the original's shorter time.
    r.ls.set_quick(true);
    r.ls.fade_out_and_stop();
    r.pass(330);
    assert(!r.o.playing);
    r.pass(200);
    assert(r.ls.fade_idle() && near(r.o.volume, 0.8f));
    r.ls.start_sound(0.1f, "soft", true);
    r.pass(120);
    assert(r.ls.fading_in());
    r.pass(200);
    assert(r.ls.fade_idle() && near(r.o.volume, 0.1f));   // 200 ms: 2 s x 0.1
    // A schedule's start keeps its long fade even then.
    r.ls.fade_out_and_stop(); r.pass(1000);
    r.ls.begin_schedule_start(0, 0, true);
    r.ls.start_sound(0.5f, "sched", true);
    r.ls.end_schedule_start();
    r.pass(120 + 4990);
    assert(r.ls.fading_in());
    r.pass(10);
    assert(r.ls.fade_idle());
    r.ls.set_quick(false);
    // Without the original's times nothing changes: 250 ms out, 400 ms in.
    r.ls.set_stock(false);
    r.ls.set_quick(true);
    r.ls.start_sound(0.5f, "plain", true);
    r.pass(240);
    assert(r.ls.fading_out());
    r.pass(10 + 120 + 400);
    assert(r.ls.fade_idle() && near(r.o.volume, 0.5f));
  }
  {  // What already plays is not started again: only the volume glides, 5 s for the whole range.
    Rig r;
    r.sound_on("a", 0.2f);
    assert(!r.ls.may_glide());     // not without the original's interaction
    r.ls.set_stock(true);
    assert(r.ls.may_glide());
    assert(r.ls.glide_volume(0.4f) && r.ls.fading_in() && near(r.ls.volume_heading(), 0.4f) && !r.ls.may_glide());
    r.pass(990);
    assert(r.ls.fading_in() && r.o.volume > 0.38f && r.o.started.empty() && r.o.stops == 0);
    r.pass(10);
    assert(r.ls.fade_idle() && near(r.o.volume, 0.4f));
    const size_t writes = r.o.volumes.size();
    assert(r.ls.glide_volume(0.402f) && r.ls.fade_idle() && r.o.volumes.size() == writes);  // as good as there
    assert(r.ls.glide_volume(0.1f));
    r.pass(1500);
    assert(r.ls.fade_idle() && near(r.o.volume, 0.1f));
    r.o.playing = false;
    assert(!r.ls.may_glide());
  }
  {  // The loudest volume holds every way the volume is set.
    Rig r;
    r.ls.set_volume_limit(0.05f);
    assert(near(r.ls.volume_limit(), 0.1f));
    r.ls.set_volume_limit(3.0f);
    assert(near(r.ls.volume_limit(), 1.0f));
    r.ls.set_volume_limit(0.6f);
    r.ls.set_volume(0.9f);
    assert(near(r.o.volume, 0.6f));
    r.ls.start_sound(0.8f, "a", true);
    r.pass(1000);
    assert(r.ls.fade_idle() && near(r.o.volume, 0.6f));
    float v = 0;
    assert(r.ls.step_volume(0.05f, v) && near(v, 0.6f) && near(r.o.volume, 0.6f));
    assert(r.ls.step_volume(-0.013f, v) && near(v, 0.59f));   // to the whole per cent
    r.o.volume = 0.01f;
    assert(r.ls.step_volume(-0.05f, v) && near(v, 0.0f));
    r.o.playing = false;
    assert(!r.ls.step_volume(0.05f, v));                      // only while a sound plays
    // The button changes the level a fade was heading to, not one it is passing through.
    r.sound_on("a", 0.5f);
    r.ls.start_sound(0.3f, "b", true);
    assert(r.ls.fading_out());
    assert(r.ls.step_volume(0.01f, v) && r.ls.fade_idle() && near(v, 0.31f) && r.o.plays == "b");
    r.ls.start_sound(0.2f, "c", true);
    assert(near(r.ls.nudge_volume(true), 0.25f) && r.o.steps_up == 1 && r.ls.fade_idle() && r.o.plays == "c");
    assert(near(r.ls.nudge_volume(false), 0.2f) && r.o.steps_down == 1);
  }
  {  // A schedule's slow sound: it opens at a tenth and comes up over the schedule's time, a step a second.
    Rig r;
    assert(near(r.ls.opening_volume(0.5f), 0.5f) && !r.ls.slow_sound());  // not outside a schedule's start
    r.ls.begin_schedule_start(0, 60000, true);
    assert(near(r.ls.opening_volume(0.0f), 0.0f) && !r.ls.slow_sound());
    r.ls.start_sound(r.ls.opening_volume(0.5f), "a", true);
    r.ls.end_schedule_start();
    assert(r.ls.slow_sound());
    r.pass(1000);
    assert(r.ls.fade_idle() && r.o.volume < 0.07f);
    r.pass(29000);
    assert(r.o.volume > 0.25f && r.o.volume < 0.30f && r.ls.slow_sound());
    r.pass(30000);
    assert(near(r.o.volume, 0.5f) && !r.ls.slow_sound());
    const size_t writes = r.o.volumes.size();
    r.pass(5000);
    assert(r.o.volumes.size() == writes);
    // A volume that someone else changed is the volume from then on.
    r.ls.begin_schedule_start(0, 60000, true);
    r.ls.start_sound(r.ls.opening_volume(0.5f), "b", true);
    r.ls.end_schedule_start();
    r.pass(10000);
    assert(r.ls.slow_sound());
    r.o.volume = 0.3f;
    r.pass(2000);
    assert(!r.ls.slow_sound() && near(r.o.volume, 0.3f));
    // So is one a button gave it, and a tenth of a quiet favourite is never nothing.
    r.ls.begin_schedule_start(0, 60000, true);
    assert(near(r.ls.opening_volume(0.05f), 0.01f) && r.ls.slow_sound());
    float v = 0;
    r.o.playing = false;
    assert(!r.ls.step_volume(0.01f, v) && !r.ls.slow_sound());
    assert(near(r.ls.opening_volume(0.5f), 0.05f) && r.ls.slow_sound());
    r.ls.begin_schedule_start(0, 0, true);    // the next start has none of the one before
    assert(!r.ls.slow_sound());
    r.ls.end_schedule_start();
    // Under the loudest volume the ramp is not mistaken for a hand at the volume.
    r.ls.set_volume_limit(0.2f);
    r.ls.begin_schedule_start(0, 10000, true);
    r.ls.start_sound(r.ls.opening_volume(0.5f), "c", true);
    r.ls.end_schedule_start();
    r.pass(8000);
    assert(r.ls.slow_sound() && near(r.o.volume, 0.2f));
  }
  {  // A favourite's light, its effect after its colour, and a schedule's slow light.
    Rig r;
    const auto plain = favourite(true, 0.4f), candle = favourite(true, 0.4f, EFFECT_CANDLE), dark = favourite(false, 0.4f);
    r.ls.show_light(*plain);
    assert(r.o.on && near(r.o.light.brightness, 0.4f) && near(r.o.light.green, 0.2f) && r.o.light_ms == 1000 && r.o.ended_effect);
    assert(r.o.taken == 1 && r.o.effects == std::vector<uint8_t>{EFFECT_NONE});
    r.ls.show_light(*candle, 300);
    assert(r.o.light_ms == 300 && r.o.effect == EFFECT_CANDLE && r.o.taken == 2);
    r.ls.show_light(*dark);
    assert(!r.o.on && r.o.effect == EFFECT_NONE);
    // Outside a schedule's start a first light takes its own time.
    r.ls.show_start_light(*plain, true, 2000);
    assert(r.o.light_ms == 2000);
    r.ls.begin_schedule_start(600000, 0, true);
    r.ls.show_start_light(*plain, true, 2000);
    assert(r.o.light_ms == 600000);
    r.ls.show_start_light(*plain, false, 2000);   // a later step's light
    assert(r.o.light_ms == 2000);
    r.ls.show_start_light(*candle, true);         // a light that plays an effect is not brought up slowly
    assert(r.o.light_ms == 1000 && r.o.effect == EFFECT_CANDLE);
    r.ls.end_schedule_start();
    r.ls.show_start_light(*plain, true);
    assert(r.o.light_ms == 1000);
    const LightNow now = r.ls.light_now();
    assert(now.on && !now.night_button && now.effect == EFFECT_NONE && near(now.values.brightness, 0.4f));
  }
  {  // The night-light button with nothing on: its own light, then dark.
    Rig r;
    r.night.brightness = 0.55f;
    r.ls.night_button();
    assert(r.o.on && r.ls.night_active() && r.ls.night_showing() && near(r.o.light.white, 1.0f) && near(r.o.light.brightness, 0.55f));
    assert(near(r.o.light.color_brightness, 0.0f) && r.o.light_ms == 1000 && r.o.taken == 1);
    assert(!r.ls.favourite_light_on() && r.ls.light_now().night_button);
    r.ls.night_button();
    assert(!r.o.on && !r.ls.night_active() && r.o.offs == 1);
    // Turned off from somewhere else, the next press turns it on again.
    r.ls.night_button();
    r.o.on = false;
    r.ls.night_button();
    assert(r.o.on && r.ls.night_active());
    // Everything off ends it.
    r.ls.night_over();
    assert(!r.ls.night_active() && !r.ls.night_showing());
  }
  {  // Over a favourite's light: that light and its effect come back.
    Rig r;
    const auto ocean = favourite(true, 0.3f, EFFECT_OCEAN), dark = favourite(false, 0.3f), plain = favourite(true, 0.7f);
    r.ls.show_light(*ocean);
    assert(r.ls.favourite_light_on());
    r.ls.night_button();
    assert(r.ls.night_showing() && r.o.effect == EFFECT_NONE && near(r.o.light.white, 1.0f) && r.ls.favourite_light_on());
    // Its brightness changed: still the button's light. Its colour changed: somebody else's.
    r.o.light.brightness = 0.2f;
    assert(r.ls.night_showing());
    r.o.light.red = 0.5f;
    assert(!r.ls.night_showing() && r.ls.night_active());
    r.ls.night_button();
    assert(!r.ls.night_active() && r.o.on && near(r.o.light.green, 0.2f) && near(r.o.light.brightness, 0.3f) && r.o.effect == EFFECT_OCEAN);
    // A favourite without a light leaves the button's light on, and there is then nothing under it.
    r.ls.night_button();
    const int calls = r.o.light_calls;
    r.ls.show_light(*dark);
    assert(r.o.light_calls == calls && r.ls.night_active() && r.o.on && !r.ls.favourite_light_on());
    r.ls.night_button();
    assert(!r.o.on);
    // One with a light takes over.
    r.ls.night_button();
    r.ls.show_light(*plain);
    assert(!r.ls.night_active() && near(r.o.light.brightness, 0.7f) && r.ls.favourite_light_on());
    // In a sunrise the button covers, and gives back, the light the sunrise was going to.
    r.o.sunrise = true;
    r.o.sunrise_to = LightSnapshot{1, 0.8f, 0.5f, 0, 0.9f, 1};
    r.ls.night_button();
    r.o.sunrise = false;
    r.ls.night_button();
    assert(near(r.o.light.brightness, 0.9f) && near(r.o.light.blue, 0.5f));
  }
  {  // The brightness buttons.
    Rig r;
    const auto plain = favourite(true, 0.404f);
    r.ls.show_light(*plain);
    float b = 0;
    assert(!r.ls.step_brightness(0.01f, nullptr, b) && near(b, 0.41f) && near(r.o.light.brightness, 0.41f) && r.o.light_ms == 100);
    assert(near(r.o.light.green, 0.2f));
    assert(!r.ls.step_brightness(-0.9f, nullptr, b) && near(b, 0.01f) && r.o.on);   // the lowest step: the light stays on
    assert(!r.ls.step_brightness(3.0f, nullptr, b) && near(b, 1.0f));
    // In a wind-down the step counts from the level the light has reached, and the light is sent as it is there.
    LightSnapshot winding{0.3f, 0.3f, 1.0f, 0, 0.25f, 1};
    assert(!r.ls.step_brightness(0.02f, &winding, b) && near(b, 0.27f) && near(r.o.light.blue, 1.0f) && near(r.o.light.brightness, 0.27f));
    assert(near(winding.brightness, 0.25f));
    // The night-light button's light says so, for its brightness to be kept.
    r.ls.night_button();
    assert(r.ls.step_brightness(0.01f, nullptr, b) && near(b, 0.56f) && r.ls.night_showing());
    // Without the original's interaction: a tenth at a time, at once; at nothing the light is off.
    assert(r.ls.nudge_brightness(true, nullptr, b) && near(b, 0.66f) && r.o.light_ms == 0 && r.o.on);
    r.o.light.brightness = 0.05f;
    assert(r.ls.nudge_brightness(false, nullptr, b) && near(b, 0.0f) && !r.o.on && !r.ls.night_active());
    r.ls.show_light(*plain);
    r.o.light.brightness = 0.95f;
    assert(!r.ls.nudge_brightness(true, nullptr, b) && near(b, 1.0f));
    assert(!r.ls.nudge_brightness(false, &winding, b) && near(b, 0.15f));
  }
  std::printf("light and sound: ok\n");
  return 0;
}
