// The original firmware's way with the buttons and the sound (set_stock_interaction), as its code was read by the
// owner: counted taps on the top, 1 % steps and ramps, sound fades that depend on the volume, " OFF", " Loc".
#include "hatch_plus.h"
#include "ring_model.h"
#include <cassert>
#include <cmath>
#include <cstring>
using namespace esphome;
using namespace esphome::hatch_plus;
static bool near(float a, float b, float tol = 0.0005f) { return std::fabs(a - b) < tol; }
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
  explicit Rig(uint32_t tap_start = 500) {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display); controller.set_rainbow_switch(&rainbow);
    repeat.state = true;
    stock.on_control = [&](const std::string &value) {
      if (value == "None") { player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); return; }
      player.make_call().set_media_url("hatch-library:///" + value + ".wav").perform();
    };
    controller.set_resume_uri([this]() { return player.playing ? player.uri : std::string(); });
    controller.set_stock_interaction(true);
    controller.set_tap_start_ms(tap_start);
    controller.set_hold_ms(1000);
    controller.set_night_light_brightness(0.58f);
    controller.add_button("touch", "next", "stop");
    controller.add_button("night", "night_light", "none");
    controller.add_button("up", "brightness_up", "none");
    controller.add_button("down", "brightness_down", "none");
    controller.add_button("louder", "volume_up", "none");
    controller.add_button("quieter", "volume_down", "none");
    controller.add_button("bottom", "none", "none");
    trigger.callbacks.push_back([this](std::string b, std::string g) { events.push_back(b + ":" + g); });
    controller.add_button_trigger(&trigger);
    controller.setup();
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { clock_ms += 10; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  void press(const std::string &name) { controller.button_event(name, true); }
  void release(const std::string &name) { controller.button_event(name, false); }
  void tap(const std::string &name, uint32_t after = 100) { press(name); run(60); release(name); run(after); }
  // Three favourites on the ring, each a card file with its own light.
  void favourites() {
    const struct { float r, g, b; const char *uri; float volume; } F[] = {{1, 0, 0, "hatch-library:///a.wav", 0.5f}, {0, 0, 1, "hatch-library:///b.wav", 0.5f}, {0, 1, 0, "hatch-library:///c.wav", 0.2f}};
    for (int i = 0; i < 3; i++) {
      light.remote_values = {true, F[i].r, F[i].g, F[i].b, 0, 0.3f, 1}; player.volume = F[i].volume;
      assert(controller.configure_favorite(i, F[i].uri, true) && controller.capture(i));
    }
    light.remote_values.on = false; player.volume = 0.5f;
    assert(controller.set_ring_count(3));
    display.overlays.clear();
  }
  const std::string &shown() const { return display.overlays.back(); }
};
int main() {
  preferences = Preferences{}; clock_ms = 1000;
  {
    Rig r; r.favourites();
    // ---- taps on the top ----
    // From everything off, one tap: the first favourite's number at once, and nothing starts yet.
    r.tap("touch", 100);
    assert(r.shown() == "  1 " && r.light.calls == 0 && r.player.starts == 0 && r.controller.current_favorite() != 0 + 100);
    r.run(300); assert(r.player.starts == 0 && !r.light.remote_values.on);          // 0.46 s after the tap
    r.run(200);                                                                      // past half a second: it starts
    assert(r.light.remote_values.on && r.light.remote_values.red == 1 && r.controller.current_favorite() == 0);
    r.run(1500); assert(r.player.playing && r.player.uri == "hatch-library:///a.wav" && r.player.starts == 1);
    assert(r.display.overlays.size() == 1);                                          // its number was shown once, at the tap
    // While it plays, two quick taps go on by two (the third), showing each number, and only the last one starts.
    r.tap("touch", 100); assert(r.shown() == "  2 ");
    r.tap("touch", 100); assert(r.shown() == "  3 " && r.player.uri == "hatch-library:///a.wav");
    r.run(3000);
    assert(r.controller.current_favorite() == 2 && r.player.uri == "hatch-library:///c.wav" && r.player.starts == 2 && r.light.remote_values.green == 1);
    // After the last comes the first: there is no "off" place on the ring.
    r.tap("touch", 100); assert(r.shown() == "  1 ");
    r.run(3000); assert(r.controller.current_favorite() == 0 && r.light.remote_values.on);
    // ---- hold: everything off ----
    // The sound fades out for a time that depends on the volume (3 s from full: 1.5 s from 50 %), the clock says " OFF".
    assert(near(r.player.volume, 0.5f) && r.player.playing);
    r.press("touch"); r.run(1010);
    assert(!r.light.remote_values.on && r.shown() == " OFF" && r.display.overlay_duration == 3000);
    r.run(700); assert(r.player.playing && r.player.volume < 0.5f && r.player.volume > 0.1f);   // 0.7 s into the fade
    r.release("touch");
    r.run(1200); assert(!r.player.playing);
    r.run(500); assert(near(r.player.volume, 0.5f));                                 // the volume is back for next time
    // From off, three taps start the third; the count does not carry on from the favourite last used.
    r.tap("touch", 100); r.tap("touch", 100); r.tap("touch", 100);
    assert(r.shown() == "  3 ");
    r.run(600); assert(r.controller.current_favorite() == 2);
    r.run(3000);
    // A hold ends everything, also taps that have not started anything yet: here the hold is complete before the
    // half second after the tap is up (a 300 ms hold time for this one check), and nothing starts.
    r.press("touch"); r.run(1010); r.release("touch"); r.run(2500);
    const int starts = r.player.starts;
    r.controller.set_hold_ms(300);
    r.tap("touch", 50); r.press("touch"); r.run(320); r.release("touch"); r.run(2000);
    r.controller.set_hold_ms(1000);
    assert(r.player.starts == starts && !r.light.remote_values.on && !r.player.playing);
    // ---- sound fades ----
    // A favourite at 50 % fades in over a second (2 s for the whole range).
    r.tap("touch", 100); r.run(450);                                                 // it starts now
    r.run(100); const float early = r.player.volume;
    r.run(500); const float mid = r.player.volume;
    r.run(700); assert(near(r.player.volume, 0.5f) && early < 0.15f && mid > 0.15f && mid < 0.45f);
    // The same track asked for again plays on: it is not started again.
    const int before = r.player.starts;
    assert(r.controller.play(0)); r.run(1500);
    assert(r.player.starts == before && r.player.playing && near(r.player.volume, 0.5f));
    // ... and with another volume the volume moves there, at 5 s for the whole range (0.5 to 0.2: 1.5 s).
    assert(r.controller.configure_favorite(1, "hatch-library:///a.wav", true));       // slot 2 now has the same track, at 50 %
    r.player.volume = 0.2f; r.light.remote_values = {true, 0, 0, 1, 0, 0.3f, 1}; assert(r.controller.capture(1));
    r.player.volume = 0.5f;
    assert(r.controller.play(1)); r.run(700);
    assert(r.player.starts == before && r.player.volume < 0.45f && r.player.volume > 0.25f);
    r.run(1000); assert(near(r.player.volume, 0.2f) && r.player.starts == before);
    r.controller.stop(); r.run(3000);
  }
  {
    // ---- by hand from an app or the page: a third of a second ----
    // A request from the page or Home Assistant (set_by_hand, or by_hand() for one of Home Assistant's own actions)
    // fades in and out over 330 ms at most; the Hatch's own buttons, a plan and a schedule keep the original's times.
    preferences = Preferences{};
    Rig r; r.favourites();
    r.controller.set_by_hand(true);
    assert(r.controller.play_sound("hatch-library:///a.wav", 0.5f, true));
    r.controller.set_by_hand(false);
    r.run(150); assert(r.player.playing && r.player.volume < 0.15f);              // started quiet ...
    r.run(400); assert(near(r.player.volume, 0.5f));                              // ... and up in a third of a second
    // Another sound by hand: the old one is gone in a third of a second too (1.5 s from 50 % otherwise).
    r.controller.set_by_hand(true);
    assert(r.controller.play_sound("hatch-library:///b.wav", 0.5f, true));
    r.controller.set_by_hand(false);
    r.run(400); assert(r.player.uri == "hatch-library:///b.wav");
    r.run(500); assert(near(r.player.volume, 0.5f));
    // Stopped by hand: gone in a third of a second, and the volume back for next time.
    r.controller.set_by_hand(true); r.controller.stop_sound(); r.controller.set_by_hand(false);
    r.run(200); assert(r.player.playing && r.player.volume < 0.5f);
    r.run(400); assert(!r.player.playing);
    r.run(300); assert(near(r.player.volume, 0.5f));
    // A favourite through Home Assistant's own action (favorite_play): the same, while by_hand() lives.
    { auto by_hand = r.controller.by_hand(); assert(r.controller.play(0)); }
    r.run(150); assert(r.player.playing && r.player.uri == "hatch-library:///a.wav" && r.player.volume < 0.15f);
    r.run(400); assert(near(r.player.volume, 0.5f));
    // Turned off from the page: the sound is gone in a third of a second.
    r.controller.set_by_hand(true); r.controller.stop(); r.controller.set_by_hand(false);
    r.run(600); assert(!r.player.playing);
    r.run(500); assert(near(r.player.volume, 0.5f));
    // When the request is over the Hatch's own times are back: a tap fades in over a second at 50 %.
    r.tap("touch", 100); r.run(450);
    r.run(100); const float early = r.player.volume;
    r.run(500); const float mid = r.player.volume;
    r.run(700); assert(near(r.player.volume, 0.5f) && early < 0.15f && mid > 0.15f && mid < 0.45f);
    // A hold to turn it off: 1.5 s from 50 %.
    r.press("touch"); r.run(1010); r.release("touch");
    r.run(600); assert(r.player.playing && r.player.volume > 0.1f);
    r.run(1500); assert(!r.player.playing);
    r.run(500);
    // A favourite with a plan, started from the page: its sound keeps the original's fade in (1 s at 50 %).
    {
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      RoutinePlan plan{};
      plan.child_lock = 1;
      assert(r.controller.replace_routine(st.favorites, st.schedules, 1, plan));
    }
    r.controller.set_by_hand(true); assert(r.controller.play(1)); r.controller.set_by_hand(false);
    assert(r.controller.routine_step() == 0);
    r.run(600); assert(r.player.playing && r.player.volume > 0.1f && r.player.volume < 0.45f);
    r.run(1000); assert(near(r.player.volume, 0.5f));
    r.controller.stop(); r.run(3000);
  }
  {
    // A schedule starts its sound more slowly: 10 s for the whole range (5 s to 50 %).
    preferences = Preferences{};
    Rig r; r.favourites();
    assert(r.controller.set_schedule(0, 127, 6, 0, 0, 0));
    r.controller.minute_tick(3, 6, 0);
    r.run(2500); assert(r.player.playing && r.player.volume > 0.1f && r.player.volume < 0.3f);
    r.run(3000); assert(near(r.player.volume, 0.5f));
    assert(r.display.overlays.empty());                                              // a schedule shows nothing
    // ---- volume and brightness buttons ----
    // One step of 1 % at the press, not at the release; the new value on the clock.
    assert(near(r.light.remote_values.brightness, 0.3f));
    const int calls = r.light.calls;
    r.press("up"); assert(near(r.light.remote_values.brightness, 0.31f) && r.light.calls == calls + 1 && r.shown() == "31");
    r.run(100); r.release("up"); r.run(500);
    assert(near(r.light.remote_values.brightness, 0.31f) && r.events.back() == "up:tap");
    // Held: nothing more for 1.25 s, then 1 % every 40 ms.
    r.press("up"); assert(near(r.light.remote_values.brightness, 0.32f));
    r.run(1240); assert(near(r.light.remote_values.brightness, 0.32f));
    r.run(410); assert(near(r.light.remote_values.brightness, 0.42f));               // 0.4 s of ramp: ten steps
    r.release("up"); r.run(300);
    assert(near(r.light.remote_values.brightness, 0.42f) && r.events.back() == "up:hold");
    // Down stops at the lowest step and the light stays on; up stops at 100 %.
    r.press("down"); r.run(1250 + 40 * 60); r.release("down");
    assert(near(r.light.remote_values.brightness, 0.01f) && r.light.remote_values.on && r.shown() == "1");
    r.press("up"); r.run(1250 + 40 * 110); r.release("up");
    assert(near(r.light.remote_values.brightness, 1.0f) && r.shown() == "100");
    // The volume buttons, the same way.
    r.press("louder"); assert(near(r.player.volume, 0.51f) && r.shown() == "51"); r.run(80); r.release("louder");
    // With a loudest volume set, the buttons stop there and the clock shows what is heard, not what was asked for.
    r.controller.set_volume_limit(0.53f);
    for (int i = 0; i < 5; i++) { r.press("louder"); r.run(80); r.release("louder"); r.run(80); }
    assert(near(r.player.volume, 0.53f) && r.shown() == "53");
    r.controller.set_volume_limit(1.0f);
    // A button that stays down for 20 s is dropped, as on the original ("held too long"): its ramp ends, so a stuck
    // button no longer holds the volume at its top against every change, and its release does nothing.
    r.player.volume = 0.90f;
    r.press("louder"); r.run(1250 + 40 * 20); assert(near(r.player.volume, 1.0f));
    r.player.volume = 0.30f; r.run(200); assert(r.player.volume > 0.30f);              // still held: it climbs again
    r.run(20000); r.player.volume = 0.30f; r.run(2000); assert(near(r.player.volume, 0.30f));  // dropped
    {
      const size_t events = r.events.size();
      r.release("louder"); r.run(300); assert(r.events.size() == events);              // the release says nothing
    }
    r.press("louder"); assert(near(r.player.volume, 0.31f)); r.run(80); r.release("louder");   // and it works again
    r.player.volume = 0.51f;
    r.press("quieter"); r.run(1250 + 40 * 11 + 5); r.release("quieter");
    assert(near(r.player.volume, 0.39f) && r.events.back() == "quieter:hold");
    // They do nothing when there is nothing to change: no light on, no sound playing.
    r.controller.stop(); r.run(3000);
    const int quiet_calls = r.light.calls; const float volume = r.player.volume; const size_t texts = r.display.overlays.size();
    r.tap("up"); r.tap("down"); r.tap("louder"); r.tap("quieter");
    assert(r.light.calls == quiet_calls && !r.light.remote_values.on && r.player.volume == volume && r.display.overlays.size() == texts);
    // With the night-light button's light on they change that light, 1 % at a time, for next time too.
    r.tap("night"); assert(r.light.remote_values.on && near(r.light.remote_values.brightness, 0.58f));
    r.tap("up"); assert(near(r.light.remote_values.brightness, 0.59f));
    r.run(2500); r.tap("night"); r.tap("night"); assert(near(r.light.remote_values.brightness, 0.59f));
    r.tap("night");
    // The bottom button does nothing.
    const size_t n = r.events.size(); r.tap("bottom", 500);
    assert(!r.light.remote_values.on && !r.player.playing && r.events.size() == n + 1 && r.events.back() == "bottom:tap");
    // ---- the lock ----
    r.controller.set_child_lock(true);
    r.tap("touch", 700); assert(r.shown() == " Loc" && !r.light.remote_values.on && !r.player.playing);
    r.light.remote_values = {true, 1, 0, 0, 0, 0.3f, 1};
    r.tap("up"); assert(near(r.light.remote_values.brightness, 0.3f));               // brightness is locked
    r.light.remote_values.on = false;
    r.tap("night"); assert(r.light.remote_values.on && r.light.remote_values.white == 1);   // the night-light button is not
    r.tap("night"); assert(!r.light.remote_values.on);
    // With nothing given to a hold, that button acts when the finger lifts, however long it was down.
    for (uint32_t down : {1500u, 4000u}) {
      r.press("night"); r.run(down); assert(!r.light.remote_values.on);
      r.release("night"); r.run(100); assert(r.light.remote_values.on && r.light.remote_values.white == 1);
      r.press("night"); r.run(down); r.release("night"); r.run(100); assert(!r.light.remote_values.on);
    }
    // Only its tap is free. Held, that button saves a favourite (5 s) or deletes one (10 s) where it is given
    // manage_preset: not while locked, however long.
    r.controller.add_button("night_and_scenes", "night_light", "manage_preset");
    r.light.remote_values = {true, 0, 1, 1, 0, 0.3f, 1};
    for (uint32_t held : {1500u, 6000u, 11000u}) {
      r.display.overlays.clear();
      r.press("night_and_scenes"); r.run(held); r.release("night_and_scenes"); r.run(200);
      assert(r.controller.ring_count() == 3 && r.display.overlays.empty());
      for (int i = 0; i < 3; i++) assert(r.controller.play(i));
      assert(!r.controller.play(3));
      r.controller.stop(); r.run(3000);
      r.light.remote_values = {true, 0, 1, 1, 0, 0.3f, 1};
    }
    r.light.remote_values.on = false;
    r.tap("night_and_scenes"); assert(r.light.remote_values.on && r.light.remote_values.white == 1);
    r.tap("night_and_scenes"); assert(!r.light.remote_values.on);
    r.controller.set_child_lock(false);
    r.tap("touch", 700); assert(r.shown() == "  1 " && r.light.remote_values.on);
    r.controller.stop(); r.run(3000);
  }
  {
    // ---- a stock-sound favourite starts its sound when another sound is playing, whatever the selector says ----
    // The selector keeps its last option ("Ocean") while a card file plays. Going back to the Ocean favourite must
    // start Ocean, not take the card file for it.
    preferences = Preferences{};
    Rig r;
    r.stock.state = "Ocean"; r.text.state = "x"; r.player.volume = 0.4f;
    r.light.remote_values = {true, 0, 0, 1, 0, 0.3f, 1};
    assert(r.controller.store_preset(0, "1"));
    r.light.remote_values = {true, 1, 0, 0, 0, 0.3f, 1}; r.player.volume = 0.5f;
    assert(r.controller.configure_favorite(1, "hatch-library:///a.wav", true) && r.controller.capture(1));
    r.light.remote_values.on = false; r.stock.state = "None";
    assert(r.controller.play(0)); r.run(3000);
    assert(r.player.playing && r.player.uri == "hatch-library:///Ocean.wav" && r.stock.state == "Ocean");
    int starts = r.player.starts;
    assert(r.controller.play(1)); r.run(4000);
    assert(r.player.uri == "hatch-library:///a.wav" && r.player.starts == starts + 1 && r.stock.state == "Ocean");
    assert(r.controller.play(0)); r.run(4000);
    assert(r.player.playing && r.player.uri == "hatch-library:///Ocean.wav" && r.player.starts == starts + 2);
    // Ocean again while Ocean plays: it plays on, and the volume goes back to the favourite's.
    starts = r.player.starts; r.player.volume = 0.8f;
    assert(r.controller.play(0)); r.run(100);
    assert(r.player.starts == starts && r.player.volume < 0.8f && r.player.volume > 0.7f);
    r.run(3000); assert(r.player.starts == starts && near(r.player.volume, 0.4f) && r.player.uri == "hatch-library:///Ocean.wav");
    // Something else started from outside (the app plays a file): Ocean is started again.
    r.player.make_call().set_media_url("hatch-library:///story.mp3").perform(); r.run(500);
    assert(r.player.uri == "hatch-library:///story.mp3");
    starts = r.player.starts;
    assert(r.controller.play(0)); r.run(4000);
    assert(r.player.uri == "hatch-library:///Ocean.wav" && r.player.starts == starts + 1);
    // The selector set from outside to the sound a favourite has, with nothing learnt for it: started, not assumed.
    r.controller.stop(); r.run(3000);
    assert(!r.player.playing);
    r.controller.stop(); r.run(3000);
  }
  {
    // ---- a favourite with no light of its own leaves the night-light button's light on ----
    preferences = Preferences{};
    Rig r; r.favourites();
    r.light.remote_values.on = false; r.player.volume = 0.4f;
    assert(r.controller.configure_favorite(5, "hatch-library:///quiet.wav", true) && r.controller.capture(5));
    r.tap("night"); r.run(1100);
    assert(r.light.remote_values.on && r.light.remote_values.white == 1);
    assert(r.controller.play(5)); r.run(3000);
    assert(r.player.playing && r.light.remote_values.on && r.light.remote_values.white == 1);
    r.tap("night"); r.run(1100);
    assert(!r.light.remote_values.on && r.player.playing);      // nothing underneath: dark, and the sound plays on
    // One with a light takes the lamp, and the button then covers and uncovers that light.
    r.tap("night"); r.run(1100);
    assert(r.controller.play(0)); r.run(4000);
    assert(r.light.remote_values.on && r.light.remote_values.red == 1 && r.light.remote_values.white == 0);
    r.tap("night"); r.run(1100);
    assert(r.light.remote_values.white == 1 && r.player.playing && r.player.uri == "hatch-library:///a.wav");
    r.tap("night"); r.run(1100);
    assert(r.light.remote_values.on && r.light.remote_values.red == 1 && r.light.remote_values.white == 0 && r.player.playing);
    r.controller.stop(); r.run(3000);
    assert(!r.light.remote_values.on && !r.player.playing);
  }
  {
    // ---- numbers on the clock ----
    preferences = Preferences{};
    Rig r;
    r.stock.state = "None"; r.text.state = "x";
    r.light.remote_values = {true, 1, 0, 0, 0, 0.3f, 1};
    assert(r.controller.store_preset(1, "2"));            // what the app gives a ring item: its place
    assert(r.controller.store_preset(2, "Bedtime"));
    assert(r.controller.configure_favorite(9, "hatch-library:///z.wav", true) && r.controller.capture(9));
    r.light.remote_values.on = false; r.display.overlays.clear();
    assert(r.controller.play(1)); assert(r.shown() == "  2 ");
    assert(r.controller.play(2)); assert(r.shown() == "Bedtime");
    assert(r.controller.play(9)); assert(r.shown() == " 10 ");
    r.controller.stop(); r.run(3000);
  }
  {
    // With no wait after the last tap (tap_start_delay 0) a tap is "next", at once.
    preferences = Preferences{};
    Rig r(0); r.favourites();
    r.tap("touch", 50); assert(r.light.remote_values.on && r.controller.current_favorite() == 0);
    r.tap("touch", 50); assert(r.controller.current_favorite() == 1);
  }
  return 0;
}
