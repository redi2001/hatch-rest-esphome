// A favourite can hold the clock at a level of its own while it is on; without one the clock is the Hatch's (as
// bright as the night light, or as set by hand).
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
  ResumeRecord note{};
  Rig() {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_clock_follow_switch(&follow);
    controller.set_text(&text); controller.set_display(&display);
    repeat.state = true;
    stock.on_control = [&](const std::string &value) {
      if (value == "None") { player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); return; }
      player.make_call().set_media_url("hatch-library:///" + value + ".wav").perform();
    };
    controller.set_resume_uri([this]() { return player.playing ? player.uri : std::string(); });
    controller.set_resume_store(&note);
    clock.remote_values.on = true; clock.remote_values.brightness = 0.25f;
    follow.state = true;
    controller.setup();
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { clock_ms += 10; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  int step() const { return clock_step(clock.remote_values.brightness); }
  // Slot 0: red at 5 %, a card file, no clock of its own. Slot 1: blue at 40 %, another file, clock at 80 %.
  // Slot 2: a stock-sound preset, clock at its lowest.
  void favourites() {
    light.remote_values = {true, 1, 0, 0, 0, 0.05f, 1}; player.volume = 0.3f;
    assert(controller.configure_favorite(0, "hatch-library:///a.wav", true) && controller.capture(0));
    light.remote_values = {true, 0, 0, 1, 0, 0.40f, 1};
    assert(controller.configure_favorite(1, "hatch-library:///b.wav", true) && controller.capture(1));
    assert(controller.set_favorite_clock(1, 0.80f));
    stock.state = "Ocean"; text.state = "x";
    light.remote_values = {true, 0, 1, 0, 0, 1.0f, 1};
    assert(controller.store_preset(2, "3"));
    assert(controller.set_favorite_clock(2, 0.01f));
    light.remote_values.on = false; stock.state = "None";
    assert(controller.set_ring_count(3));
    run(100);
  }
};
int main() {
  // The clock setting a favourite is given: 80 % is step 16, 1 % the lowest, 100 % the top.
  assert(clock_step(0.80f) == 16 && clock_step(0.01f) == 0 && clock_step(1.0f) == 20);
  {
    preferences = Preferences{}; clock_ms = 1000;
    Rig r; r.favourites();
    assert(r.step() == 5 && !r.controller.clock_held());                // everything off: the Hatch's own, following
    // A favourite without a clock of its own: the clock is as bright as its light.
    assert(r.controller.play(0)); r.run(3000);
    assert(!r.controller.clock_held() && r.step() == follow_step(true, 0.05f) && r.step() == 6);
    // One with: held at 80 %, whatever its light does.
    assert(r.controller.play(1)); r.run(4000);
    assert(r.controller.clock_held() && r.step() == 16 && r.player.uri == "hatch-library:///b.wav");
    r.light.remote_values.brightness = 0.05f; r.run(200);
    assert(r.step() == 16);                                             // the light dims: the clock stays
    r.light.remote_values.brightness = 0.40f; r.run(200);
    // Back to the one without: following again.
    assert(r.controller.play(0)); r.run(4000);
    assert(!r.controller.clock_held() && r.step() == 6);
    // A preset (stock sound) with its clock at the lowest.
    assert(r.controller.play(2)); r.run(4000);
    assert(r.controller.clock_held() && r.step() == 0 && r.light.remote_values.green == 1);
    // Everything off: the clock is the Hatch's again (light off: step 5).
    r.controller.stop(); r.run(3500);
    assert(!r.controller.clock_held() && r.step() == 5 && !r.player.playing);
    // The setting is kept with the favourite, and taking it away again is too.
    assert(r.controller.play(1)); r.run(4000); assert(r.step() == 16);
    assert(r.controller.set_favorite_clock(1, 0.0f));
    assert(r.controller.play(0)); r.run(4000);
    assert(r.controller.play(1)); r.run(4000);
    assert(!r.controller.clock_held() && r.step() == follow_step(true, 0.40f));
    assert(r.controller.set_favorite_clock(1, 7.0f));                   // more than all: the top
    assert(r.controller.play(0)); r.run(4000);
    assert(r.controller.play(1)); r.run(4000); assert(r.step() == 20);
    assert(!r.controller.set_favorite_clock(7, 0.5f) && !r.controller.set_favorite_clock(-1, 0.5f) && !r.controller.set_favorite_clock(99, 0.5f));
    r.controller.stop(); r.run(3500);
  }
  {  // Saving a favourite's light again keeps its clock (a card-file favourite); it survives a new controller.
    preferences = Preferences{}; clock_ms = 1000;
    {
      Rig r; r.favourites();
      r.light.remote_values = {true, 0, 0, 1, 0, 0.60f, 1};
      assert(r.controller.capture(1));
      r.light.remote_values.on = false; r.run(100);
    }
    Rig r;
    assert(r.controller.play(1)); r.run(4000);
    assert(r.controller.clock_held() && r.step() == 16 && near(r.light.remote_values.brightness, 0.60f));
    r.controller.stop(); r.run(3500);
  }
  {  // Turned off from an app (the light and the sound, not through the controller): the hold ends a few seconds on.
    preferences = Preferences{}; clock_ms = 1000;
    Rig r; r.favourites();
    assert(r.controller.play(1)); r.run(4000); assert(r.step() == 16);
    r.light.remote_values.on = false;
    r.player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); r.run(1000);
    assert(r.controller.clock_held() && r.step() == 16);                // not yet
    r.run(3000);
    assert(!r.controller.clock_held() && r.step() == 5);
  }
  {  // The clock set by hand while it is held: it is theirs, and is not put back afterwards.
    preferences = Preferences{}; clock_ms = 1000;
    Rig r; r.favourites();
    assert(r.controller.play(1)); r.run(4000); assert(r.step() == 16);
    r.follow.state = false;                                             // as an app's clock slider does
    r.clock.remote_values.brightness = 0.5f; r.run(100);
    assert(!r.controller.clock_held() && near(r.clock.remote_values.brightness, 0.5f));
    r.controller.stop(); r.run(3500);
    assert(near(r.clock.remote_values.brightness, 0.5f));
  }
  {  // A Hatch that does not follow the light: after a favourite's clock, back to what the clock was set to.
    preferences = Preferences{}; clock_ms = 1000;
    Rig r; r.favourites();
    r.follow.state = false; r.clock.remote_values.brightness = 0.6f; r.clock.calls = 0;
    assert(r.controller.play(0)); r.run(4000);
    assert(r.clock.calls == 0 && near(r.clock.remote_values.brightness, 0.6f));    // none of its own: untouched
    assert(r.controller.play(1)); r.run(4000);
    assert(r.controller.clock_held() && r.step() == 16);
    assert(r.controller.play(0)); r.run(4000);
    assert(!r.controller.clock_held() && near(r.clock.remote_values.brightness, 0.6f));
    assert(r.controller.play(2)); r.run(4000); assert(r.step() == 0);
    assert(r.controller.play(1)); r.run(4000); assert(r.step() == 16);  // from one hold to another
    r.controller.stop(); r.run(3500);
    assert(near(r.clock.remote_values.brightness, 0.6f));               // still what it was set to before any of them
  }
  {  // The display switched off by hand stays off; the level is there when it comes back on.
    preferences = Preferences{}; clock_ms = 1000;
    Rig r; r.favourites();
    r.clock.remote_values.on = false;
    assert(r.controller.play(1)); r.run(4000);
    assert(!r.clock.remote_values.on && r.controller.clock_held());
    r.clock.remote_values.on = true; r.run(100);
    assert(r.step() == 16);
    r.controller.stop(); r.run(3500);
  }
  {  // A routine run from Home Assistant: hold_clock() for a step, let go for the next.
    preferences = Preferences{}; clock_ms = 1000;
    Rig r; r.favourites();
    r.light.remote_values = {true, 1, 0, 0, 0, 0.30f, 1}; r.run(100);
    const int following = r.step();
    r.controller.hold_clock(0.9f); r.run(200);
    assert(following == 10 && r.controller.clock_held() && r.step() == 18);
    r.run(10000); assert(r.controller.clock_held());                    // the light is on: it holds
    r.controller.hold_clock(0.0f); r.run(100);
    assert(!r.controller.clock_held() && r.step() == following);
    r.controller.hold_clock(0.9f); r.controller.hold_clock(-1.0f); r.controller.hold_clock(std::nanf("")); r.run(100);
    assert(!r.controller.clock_held() && r.step() == following);
    // With nothing on, a hold does not stay.
    r.light.remote_values.on = false; r.run(100);
    r.controller.hold_clock(0.9f); r.run(1000); assert(r.controller.clock_held());
    r.run(3000); assert(!r.controller.clock_held() && r.step() == 5);
  }
  {  // After a restart the Hatch goes back to what was on, the held clock with it.
    preferences = Preferences{}; clock_ms = 1000;
    ResumeRecord kept{};
    {
      Rig r; r.favourites();
      assert(r.controller.play(1)); r.run(9000);                        // long enough for the once-a-second note
      assert(r.step() == 16 && r.note.clock_held == 1 && r.note.clock_step == 16 && valid_resume(r.note));
      kept = r.note;
    }
    Rig r; r.note = kept;
    r.light.remote_values = {true, 0, 0, 1, 0, 0.40f, 1};               // ESPHome puts the light back by itself
    r.clock.remote_values.brightness = setting_of_step(16);             // and the clock light
    r.run(8000);
    assert(r.controller.clock_held() && r.step() == 16 && r.player.uri == "hatch-library:///b.wav");
    r.controller.stop(); r.run(3500);
    assert(!r.controller.clock_held() && r.step() == 5);
    // A note from a build before this one (those two bytes were spare, and 0): no hold.
    Rig o; kept.clock_held = 0; kept.clock_step = 0; kept.attempts = 0; kept.check = resume_check(kept); o.note = kept;
    o.light.remote_values = {true, 0, 0, 1, 0, 0.40f, 1};
    o.run(8000);
    assert(!o.controller.clock_held() && o.step() == follow_step(true, 0.40f));
  }
  return 0;
}
