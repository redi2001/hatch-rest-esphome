// The clock's tick in the controller (HatchPlus::clock_tick, once a second): a minute is looked at once, when the
// clock has been set since the start; a minute a restart covered is caught up; a clock that reads a time from before
// the restart, or goes back, starts nothing twice; and what Home Assistant shows is published where it changed.
#include "hatch_plus.h"
#include "ring_model.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
using namespace esphome;
using namespace esphome::hatch_plus;

static const uint32_t DAY = 2026u * 512 + 100;
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  ClockReading now{};
  int asked{0};
  std::vector<int> favorites, steps, snoozes;
  std::vector<std::string> decisions;
  explicit Rig(MinuteMark *mark = nullptr, bool with_clock = true) {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    controller.set_stock_interaction(true);
    if (mark != nullptr) controller.set_minute_mark_store(mark);
    if (with_clock) controller.set_clock_source([this]() { asked++; return now; });
    controller.set_favorite_sensor(this);
    controller.set_routine_step_sensor(&step_sensor);
    controller.set_snooze_sensor(&snooze_sensor);
    controller.set_decision_sensor(&decision_sensor);
    controller.setup();
  }
  // The sensors, as the controller is given them: anything with publish_state().
  void publish_state(int value) { favorites.push_back(value); }
  struct Numbers { std::vector<int> *to; void publish_state(int value) { to->push_back(value); } };
  struct Lines { std::vector<std::string> *to; void publish_state(const std::string &line) { to->push_back(line); } };
  Numbers step_sensor{&steps}, snooze_sensor{&snoozes};
  Lines decision_sensor{&decisions};
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 20) { clock_ms += 20; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  void set(int day, int hour, int minute, uint32_t date = DAY) { now.valid = true; now.day_of_week = day; now.hour = hour; now.minute = minute; now.local_date = date; }
  // One second: the tick, then the loop for the rest of it.
  bool second() { const bool redraw = controller.clock_tick(); run(1000); return redraw; }
  void off() { controller.stop(); run(4000); assert(!player.playing); }
};
static Favorite fav(const char *uri) {
  FavoriteSpec s;
  s.light_on = true; s.rgbw[0] = 255; s.brightness = 0.3f; s.volume = 0.4f; s.uri = uri; s.name = "Wake";
  Favorite f{};
  assert(favorite_from_spec(s, f));
  return f;
}
// A schedule every day at that time, ten minutes long.
static void at(Rig &r, int hour, int minute, const char *uri) {
  ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
  ring::When w; w.days = 127; w.hour = hour; w.minute = minute; w.minutes = 10;
  assert(ring::schedule_put(st, -1, fav(uri), w) == ring::Result::OK);
  assert(r.controller.replace_stores(st.favorites, st.schedules));
}
static void fresh() { preferences = Preferences{}; clock_ms += 200000; }

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  {  // The question itself.
    ClockReading t; t.valid = true; t.hour = 6; t.minute = 30;
    assert(minute_tick_due(true, true, t, -1) && minute_tick_due(true, true, t, 389) && !minute_tick_due(true, true, t, 390));
    assert(!minute_tick_due(false, true, t, -1) && !minute_tick_due(true, false, t, -1));
    t.hour = 0; t.minute = 0;
    assert(minute_tick_due(true, true, t, 1439) && minute_tick_due(true, true, t, -1) && !minute_tick_due(true, true, t, 0));
    std::printf("due: ok\n");
  }
  {  // The minute changes: its schedule starts, once; the next minute's starts at the next minute.
    fresh();
    Rig r;
    at(r, 6, 0, "hatch-library:///a.wav"); at(r, 6, 1, "hatch-library:///b.wav");
    r.run(7000);
    r.controller.mark_clock_set();
    r.set(2, 5, 59);
    assert(r.second() && !r.player.playing);                 // the first look at a minute: the display is drawn
    for (int i = 0; i < 5; i++) assert(!r.second());         // the same minute: nothing more
    r.set(2, 6, 0);
    assert(r.second());
    r.run(2000);
    assert(r.player.playing && r.player.uri == "hatch-library:///a.wav" && r.player.starts == 1);
    r.off();
    for (int i = 0; i < 20; i++) assert(!r.second());        // still 06:00: not started again
    assert(!r.player.playing && r.player.starts == 1);
    r.set(2, 6, 1);
    assert(r.second());
    r.run(2000);
    assert(r.player.playing && r.player.uri == "hatch-library:///b.wav" && r.player.starts == 2);
    // The local settings follow the same clock (the day and minute "bedtime now" counts from).
    r.off();
    r.set(2, 5, 30);
    assert(r.second() && r.controller.start_next_schedule());
    std::printf("minute change: ok\n");
  }
  {  // Without a clock source, or with a clock that is not valid, nothing ticks (and nothing breaks).
    fresh();
    {
      Rig r(nullptr, false);
      at(r, 6, 0, "hatch-library:///a.wav");
      r.run(7000); r.controller.mark_clock_set();
      for (int i = 0; i < 5; i++) r.second();
      assert(!r.player.playing && !r.controller.clock_now().valid);
    }
    Rig r;
    at(r, 6, 0, "hatch-library:///a.wav");
    r.run(7000); r.controller.mark_clock_set();
    r.set(2, 6, 0); r.now.valid = false;
    for (int i = 0; i < 5; i++) r.second();
    assert(!r.player.playing && r.player.starts == 0);
    r.now.valid = true;
    assert(r.second()); r.run(2000);
    assert(r.player.playing);
    std::printf("no clock: ok\n");
  }
  {  // The clock has not been set since the start: it may read a time from before the restart, and is not used. Set,
     // it is used from the next second; the time it read before counts for nothing.
    fresh();
    Rig r;
    at(r, 8, 29, "hatch-library:///early.wav"); at(r, 8, 49, "hatch-library:///now.wav");
    r.run(7000);
    r.set(2, 8, 29);                                         // what the clock says; it is 08:49
    for (int i = 0; i < 12; i++) r.second();
    assert(!r.player.playing && r.player.starts == 0 && r.asked == 0 && !r.controller.clock_now().valid);
    r.set(2, 8, 49);
    r.controller.mark_clock_set();
    assert(r.controller.clock_now().valid && r.second());
    r.run(2000);
    assert(r.player.playing && r.player.uri == "hatch-library:///now.wav" && r.player.starts == 1);
    std::printf("clock not set: ok\n");
  }
  {  // The clock goes back after it was set (it was ahead): the minutes it shows again start nothing a second time.
    fresh();
    MinuteMark mark{};
    Rig r(&mark);
    at(r, 8, 48, "hatch-library:///a.wav"); at(r, 8, 49, "hatch-library:///b.wav");
    r.run(7000);
    r.controller.mark_clock_set();
    r.set(2, 8, 48); assert(r.second()); r.run(2000); assert(r.player.starts == 1);
    r.set(2, 8, 49); assert(r.second()); r.run(2000); assert(r.player.starts == 2 && r.player.uri == "hatch-library:///b.wav");
    r.off();
    r.set(2, 8, 47); assert(r.second()); r.run(2000);        // put back two minutes
    r.set(2, 8, 48); assert(r.second()); r.run(2000);
    r.set(2, 8, 49); assert(r.second()); r.run(2000);
    assert(!r.player.playing && r.player.starts == 2);
    r.set(3, 8, 48, DAY + 1); assert(r.second()); r.run(2000);   // the day after: as usual
    assert(r.player.playing && r.player.starts == 3);
    std::printf("clock put back: ok\n");
  }
  {  // A minute that a restart covered is caught up at the first tick after it, for the time it has left; the tick
     // waits for the first seconds after a start.
    fresh();
    MinuteMark mark{};
    {
      Rig r(&mark);
      at(r, 6, 0, "hatch-library:///a.wav");
      r.run(7000);
      r.controller.mark_clock_set();
      r.set(2, 5, 59); assert(r.second() && !r.player.playing);
    }
    Rig r(&mark);
    r.controller.mark_clock_set();
    r.set(2, 6, 2);
    r.second();                                              // too early: the card and the player are not up
    assert(!r.player.playing && r.player.queue.empty());
    r.run(7000);
    r.set(2, 6, 3);
    assert(r.second()); r.run(2000);
    assert(r.player.playing && r.player.uri == "hatch-library:///a.wav");
    const uint32_t left = r.controller.off_in_ms();
    assert(left > 6 * 60000u && left <= 7 * 60000u);         // ten minutes from 06:00, three of them gone
    std::printf("missed minute: ok\n");
  }
  {  // What is published: each value once at first and then when it changes; the decisions one line a tick.
    fresh();
    Rig r;
    at(r, 6, 0, "hatch-library:///a.wav"); at(r, 6, 0, "hatch-library:///b.wav");
    r.run(7000);
    r.controller.mark_clock_set();
    r.set(2, 5, 59);
    r.second();
    assert(r.favorites == std::vector<int>{-1} && r.steps == std::vector<int>{-1} && r.snoozes == std::vector<int>{0} && r.decisions.empty());
    for (int i = 0; i < 5; i++) r.second();
    assert(r.favorites.size() == 1 && r.steps.size() == 1 && r.snoozes.size() == 1);
    r.set(2, 6, 0);
    r.second();                                              // two schedules in the minute: two decisions
    const int slot = r.controller.schedule_store().entries[0].slot;
    assert(r.favorites == (std::vector<int>{-1, slot}) && r.decisions.size() == 1 && r.decisions[0].find("started") != std::string::npos);
    r.second();
    assert(r.decisions.size() == 2 && r.decisions[1].find("second") != std::string::npos);
    r.second();
    assert(r.decisions.size() == 2 && r.favorites.size() == 2);
    std::printf("published: ok\n");
  }
  std::printf("schedule tick: ok\n");
  return 0;
}
