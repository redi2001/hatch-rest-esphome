// A light changed by hand while a schedule runs changes only the light (the rule is in scheduler.h): the run, its
// sound and its end go on, and the wind-down takes down the light as it then is. By every way a hand has: a call
// to the light itself (the page, an app, Home Assistant all make one), the brightness buttons (the original's 1 %
// steps and the 10 % ones), the night-light button.
#include "hatch_plus.h"
#include "ring_model.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
using namespace esphome;
using namespace esphome::hatch_plus;
static const uint32_t MIN = 60000;
static bool near(float a, float b) { return std::fabs(a - b) < 0.0006f; }
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  Rig(bool stock_buttons, ResumeRecord *resume = nullptr, NoteTime *noted = nullptr) {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    controller.set_stock_interaction(stock_buttons);
    controller.set_resume_uri([this]() { return player.playing ? player.uri : std::string(); });
    controller.set_resume_store(resume); controller.set_note_time_store(noted);
    controller.set_night_light_brightness(0.58f);
    controller.add_button("night", "night_light", "none");
    controller.add_button("up", "brightness_up", "none");
    controller.add_button("down", "brightness_down", "none");
    controller.setup();
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { clock_ms += 10; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  void tap(const char *name) { controller.button_event(name, true); run(60); controller.button_event(name, false); run(400); }
  // As the page, an app or Home Assistant change the light: a call to the light itself, which the controller is not told of.
  void by_hand(float red, float green, float blue, float brightness) {
    light.make_call().set_state(true).set_rgb(red, green, blue).set_color_brightness(1).set_white(0).set_brightness(brightness).set_transition_length(300).perform();
  }
  bool is(float red, float green, float blue, float brightness) const {
    const auto &v = light.remote_values;
    return near(v.red, red) && near(v.green, green) && near(v.blue, blue) && near(v.brightness, brightness);
  }
  // Still the schedule's run: its sound plays, its end is where it was (`due`, on the test's clock), it is the schedule that is on.
  void still_running(uint32_t due) const {
    assert(player.playing && player.uri == "hatch-library:///lullaby.wav" && controller.scheduler().active_schedule() == 0);
    const int32_t off = static_cast<int32_t>(clock_ms + controller.off_in_ms() - due);
    assert(off >= -20 && off <= 20);
  }
};
// A schedule at 19:00 for 30 minutes, red at 40 % with a lullaby; `in` and `out`: its slow start and its wind-down.
static uint32_t begin(Rig &r, int in, int out, bool sunrise = false) {
  FavoriteSpec s;
  s.light_on = true; s.rgbw[0] = 255; s.rgbw[3] = 0; s.brightness = 0.4f; s.volume = 0.2f; s.uri = "hatch-library:///lullaby.wav"; s.name = "Bedtime";
  Favorite f{};
  assert(favorite_from_spec(s, f));
  ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
  ring::When w; w.days = 127; w.hour = 19; w.minute = 0; w.minutes = 30;
  assert(ring::schedule_put(st, -1, f, w) == ring::Result::OK);
  assert(r.controller.replace_stores(st.favorites, st.schedules));
  assert(r.controller.set_schedule_fades(0, in, out) && r.controller.set_schedule_sunrise(0, sunrise));
  r.run(7000);
  r.controller.minute_tick(2, 19, 0, 9000);
  const uint32_t due = clock_ms + 30 * MIN;
  r.run(3000);
  assert(r.player.playing && r.light.remote_values.is_on());
  return due;
}
// To the schedule's end from here: the sound stays to the end, then everything is off.
static void to_the_end(Rig &r, uint32_t due) {
  r.run(due - clock_ms - 2000);
  assert(r.player.playing);
  r.run(8000);
  assert(!r.player.playing && !r.light.remote_values.is_on() && r.controller.off_in_ms() == 0 && r.controller.scheduler().active_schedule() == -1);
}
int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  preferences = Preferences{}; clock_ms += 1000;
  { // Before the wind-down, a call to the light (the page, an app, Home Assistant): the wind-down begins at its
    // time from that light, over the ten minutes, and the end is the schedule's.
    preferences = Preferences{};
    Rig r(true);
    const uint32_t due = begin(r, 0, 10);
    r.run(5 * MIN);
    r.by_hand(0, 0, 1, 0.07f);
    const int calls = r.light.calls;
    r.run(14 * MIN);
    r.still_running(due);
    assert(r.light.calls == calls && r.is(0, 0, 1, 0.07f) && r.light.remote_values.is_on());      // nothing touched it since
    r.run(2 * MIN);
    assert(r.light.calls == calls + 1 && !r.light.remote_values.is_on() && r.is(0, 0, 1, 0.07f));  // sent down from blue at 7 %
    assert(r.light.last_transition <= 10 * MIN && r.light.last_transition > 10 * MIN - 2000);
    LightSnapshot from;
    assert(r.controller.scheduler().wind_down_from(from) && near(from.blue, 1) && near(from.red, 0) && near(from.brightness, 0.07f));
    r.still_running(due);
    to_the_end(r, due);
  }
  { // In the wind-down, a call to the light: that light is up at once, and the wind-down goes on from it over the
    // time that is left. A restart then finds that light, not the one the wind-down began from; "a little longer"
    // brings that light back.
    preferences = Preferences{};
    ResumeRecord note{}; NoteTime noted{};
    Rig r(true, &note, &noted);
    const uint32_t due = begin(r, 0, 10);
    r.run(24 * MIN);                                            // six minutes to go: 40 % of the way down
    assert(!r.light.remote_values.is_on() && r.controller.scheduler().winding_down());
    r.by_hand(0, 1, 0, 0.5f);
    const int calls = r.light.calls;
    r.run(300);
    assert(r.light.calls == calls + 2 && !r.light.remote_values.is_on() && r.is(0, 1, 0, 0.5f));    // put up at once, then sent down
    assert(near(r.light.current_values.green, 1) && near(r.light.current_values.brightness, 0.5f) && r.light.current_values.on);
    const uint32_t left = due - clock_ms;
    assert(r.light.last_transition <= left + 300 && r.light.last_transition + 2000 > left);
    r.still_running(due);
    r.run(3 * MIN);                                             // half of what was left
    assert(r.light.calls == calls + 2);                         // once: not sent down again and again
    assert(valid_resume(note) && note.light_on == 1 && near(note.green, 1) && near(note.red, 0) && note.brightness > 0.23f && note.brightness < 0.27f);
    assert(r.controller.more_time(15) && r.light.remote_values.is_on() && r.is(0, 1, 0, 0.5f));
    r.run(2000);
    assert(r.player.playing && r.controller.scheduler().active_schedule() == 0 && r.light.remote_values.is_on());
    to_the_end(r, due + 15 * MIN);
  }
  { // In the wind-down, a brightness button (the original's 1 % steps): it steps from the level the wind-down has
    // reached, in the colour that was going down, and the wind-down goes on from there.
    preferences = Preferences{};
    Rig r(true);
    const uint32_t due = begin(r, 0, 10);
    r.run(22 * MIN);                                            // eight minutes to go: at 32 %
    assert(!r.light.remote_values.is_on());
    r.tap("up");
    assert(!r.light.remote_values.is_on() && r.is(1, 0, 0, 0.33f));                                 // 32 % + 1 %, and on its way down again
    const uint32_t left = due - clock_ms;
    assert(r.light.last_transition <= left + 500 && r.light.last_transition + 2000 > left);
    assert(!r.display.overlays.empty() && r.display.overlays.back() == "33");
    r.tap("down"); r.tap("down");
    assert(!r.light.remote_values.is_on() && r.is(1, 0, 0, 0.31f));
    r.still_running(due);
    to_the_end(r, due);
  }
  { // The same with the 10 % steps of a Hatch without the original's buttons.
    preferences = Preferences{};
    Rig r(false);
    const uint32_t due = begin(r, 0, 10);
    r.run(25 * MIN);                                            // five minutes to go: at 20 %
    assert(!r.light.remote_values.is_on());
    r.tap("up");
    assert(!r.light.remote_values.is_on() && near(r.light.remote_values.red, 1) && r.light.remote_values.brightness > 0.29f && r.light.remote_values.brightness < 0.31f);
    r.still_running(due);
    to_the_end(r, due);
  }
  { // Before the wind-down, the brightness buttons: the wind-down begins from the level they left.
    preferences = Preferences{};
    Rig r(true);
    const uint32_t due = begin(r, 0, 10);
    r.run(2 * MIN);
    for (int i = 0; i < 5; i++) r.tap("down");
    assert(r.is(1, 0, 0, 0.35f) && r.light.remote_values.is_on());
    r.still_running(due);
    r.run(due - clock_ms - 9 * MIN);
    LightSnapshot from;
    assert(!r.light.remote_values.is_on() && r.controller.scheduler().wind_down_from(from) && near(from.brightness, 0.35f));
    r.still_running(due);
    to_the_end(r, due);
  }
  { // The night-light button, before the wind-down: its light covers the schedule's and the wind-down leaves it; the
    // run goes on to its end, where everything goes off. Pressed again before then, the schedule's light is back
    // and the wind-down takes that down.
    preferences = Preferences{};
    Rig r(true);
    const uint32_t due = begin(r, 0, 10);
    r.run(5 * MIN);
    r.tap("night");
    assert(r.light.remote_values.is_on() && near(r.light.remote_values.white, 1) && near(r.light.remote_values.brightness, 0.58f));
    r.still_running(due);
    const int calls = r.light.calls;
    r.run(17 * MIN);                                            // well into the wind-down's time
    assert(r.light.calls == calls && r.light.remote_values.is_on() && !r.controller.scheduler().winding_down());
    r.still_running(due);
    to_the_end(r, due);
  }
  { // The night-light button in the wind-down: its light is left as it is, and is no longer the wind-down's.
    preferences = Preferences{};
    ResumeRecord note{}; NoteTime noted{};
    Rig r(true, &note, &noted);
    const uint32_t due = begin(r, 0, 10);
    r.run(24 * MIN);
    assert(r.controller.scheduler().winding_down());
    r.tap("night");
    const int calls = r.light.calls;
    assert(r.light.remote_values.is_on() && near(r.light.remote_values.white, 1) && !r.controller.scheduler().winding_down());
    r.run(2 * MIN);
    assert(r.light.calls == calls && r.light.remote_values.is_on());
    assert(valid_resume(note) && note.light_on == 1 && near(note.white, 1) && near(note.brightness, 0.58f));   // what a restart would bring back
    r.still_running(due);
    to_the_end(r, due);
  }
  { // A slow start (plain, and a sunrise) and a call to the light: the slow start is over, the light stays as it was
    // put, and the run goes on; the wind-down later begins from that light.
    for (const bool sunrise : {false, true}) {
      preferences = Preferences{};
      Rig r(true);
      const uint32_t due = begin(r, 10, 5, sunrise);
      r.run(3 * MIN);
      r.by_hand(0, 0, 1, 0.1f);
      const int calls = r.light.calls;
      r.run(12 * MIN);
      assert(r.light.calls == calls && r.is(0, 0, 1, 0.1f) && r.light.remote_values.is_on());
      r.still_running(due);
      r.run(due - clock_ms - 4 * MIN);
      LightSnapshot from;
      assert(!r.light.remote_values.is_on() && r.controller.scheduler().wind_down_from(from) && near(from.blue, 1) && near(from.brightness, 0.1f));
      to_the_end(r, due);
    }
  }
  { // A light turned off by hand before the wind-down stays off: nothing to take down, and the sound goes on to the end.
    preferences = Preferences{};
    Rig r(true);
    const uint32_t due = begin(r, 0, 10);
    r.run(5 * MIN);
    r.light.turn_off().set_transition_length(300).perform();
    const int calls = r.light.calls;
    r.run(20 * MIN);
    assert(r.light.calls == calls && !r.controller.scheduler().winding_down());
    r.still_running(due);
    to_the_end(r, due);
  }
  std::printf("hand light: ok\n");
  return 0;
}
