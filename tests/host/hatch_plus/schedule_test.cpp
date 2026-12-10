// On-device schedules, the ring size, hold-to-off without waiting for the release, and the volume shown on the clock.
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
  switch_::Switch repeat, show_clock;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  Trigger<std::string, std::string> trigger;
  std::vector<std::string> events;
  // `mark`: where the last minute looked at is kept across a restart; `orderly`: this start follows an asked-for restart.
  explicit Rig(MinuteMark *mark = nullptr, bool orderly = false) {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    repeat.on_control = [&](bool value) { player.make_call().set_command(value ? media_player::MEDIA_PLAYER_COMMAND_REPEAT_ONE : media_player::MEDIA_PLAYER_COMMAND_REPEAT_OFF).perform(); };
    stock.on_control = [&](const std::string &value) {
      if (value == "None") { player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); return; }
      player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_REPEAT_ONE).perform();
      player.make_call().set_media_url("hatch-library:///" + value + ".wav").perform();
    };
    trigger.callbacks.push_back([&](auto name, auto gesture) { events.push_back(name + ":" + gesture); });
    controller.add_button_trigger(&trigger);
    if (mark != nullptr) controller.set_minute_mark_store(mark);
    controller.set_orderly_restart(orderly);
    controller.setup();
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { clock_ms += 10; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  // Ring: 0 = file a at 60 %, 1 = file b at 40 %. Slot 9 = what a schedule plays: Ocean at 20 %, dim light.
  void seed() {
    assert(controller.configure_favorite(0, "hatch-library:///a.wav", true)); light.remote_values = {true, 1, 0, 0, 0, 0.5f, 1}; player.volume = 0.6f; assert(controller.capture(0));
    assert(controller.configure_favorite(1, "hatch-library:///b.wav", true)); player.volume = 0.4f; assert(controller.capture(1));
    stock.state = "Ocean"; light.remote_values = {true, 1, 0, 0, 0, 0.15f, 1}; player.volume = 0.2f; assert(controller.store_preset(9, "Bed"));
    stock.state = "None"; light.remote_values.on = false; light.finish_transition(); player.volume = 0.5f;
    assert(controller.set_ring_count(2));
  }
};
int main() {
  { // The pure rules.
    ScheduleEntry e{}; e.used = 1; e.days = 0b0111110; e.hour = 6; e.minute = 0; e.slot = 9; e.minutes = 60;  // Monday to Friday
    assert(valid_schedule_entry(e));
    assert(!schedule_due(e, 1, 6, 0) && schedule_due(e, 2, 6, 0) && schedule_due(e, 6, 6, 0) && !schedule_due(e, 7, 6, 0));
    assert(!schedule_due(e, 2, 6, 1) && !schedule_due(e, 2, 7, 0) && !schedule_due(e, 0, 6, 0) && !schedule_due(e, 8, 6, 0));
    e.days = 0; assert(!valid_schedule_entry(e)); e.days = 127; e.hour = 24; assert(!valid_schedule_entry(e));
    e.hour = 23; e.minute = 60; assert(!valid_schedule_entry(e)); e.minute = 59; e.slot = 10; assert(!valid_schedule_entry(e));
    e.slot = 9; e.minutes = 1441; assert(!valid_schedule_entry(e)); e.minutes = 1440; assert(valid_schedule_entry(e));
    FavoriteStore s{}; s.favorites[0].used = s.favorites[1].used = s.favorites[9].used = 1;
    s.selected = 1; assert(adjacent_favorite(s, 1) == 9 && adjacent_favorite(s, 1, 2) == 0 && adjacent_favorite(s, -1, 2) == 0);
    s.selected = 9; assert(adjacent_favorite(s, 1, 2) == 0 && adjacent_favorite(s, -1, 2) == 1);  // from a schedule's slot: first / last ring item
    s.selected = -1; assert(adjacent_favorite(s, 1, 2) == 0 && adjacent_favorite(s, -1, 2) == 1);
    s.selected = 0; assert(adjacent_favorite(s, 1, 0) == 1 && adjacent_favorite(s, 1, 10) == 1 && adjacent_favorite(s, 1, 1) == 0);
    s.favorites[0].used = s.favorites[1].used = 0; assert(adjacent_favorite(s, 1, 2) == -1);
    ScheduleStore st{}; assert(valid_schedule_store(st)); st.ring_count = 11; assert(!valid_schedule_store(st)); st.ring_count = 3; st.version = 2; assert(!valid_schedule_store(st));
  }
  { // A schedule applies its slot at its minute on its days, fades like any favourite, and survives a restart.
    preferences = Preferences{}; clock_ms = 1000;
    Rig r; r.seed();
    assert(!r.controller.set_schedule(8, 127, 18, 40, 9, 95) && !r.controller.set_schedule(0, 0, 18, 40, 9, 95));
    assert(!r.controller.set_schedule(0, 127, 24, 0, 9, 0) && !r.controller.set_schedule(0, 127, 18, 60, 9, 0));
    assert(!r.controller.set_schedule(0, 127, 18, 40, 10, 0) && !r.controller.set_schedule(0, 127, 18, 40, 9, 1441));
    assert(r.controller.schedule_count() == 0);
    assert(r.controller.set_schedule(0, 0b0111110, 6, 0, 9, 2) && r.controller.schedule_count() == 1);
    Rig reboot; assert(reboot.controller.schedule_count() == 1 && reboot.controller.ring_count() == 2);
    reboot.controller.minute_tick(1, 6, 0); assert(reboot.player.queue.empty() && reboot.light.calls == 0);  // Sunday: not a weekday
    reboot.controller.minute_tick(2, 5, 59); assert(reboot.player.queue.empty());
    reboot.controller.minute_tick(2, 6, 0);
    assert(reboot.controller.current_favorite() == 9 && reboot.light.remote_values.on);
    assert(reboot.display.overlays.empty());  // a schedule shows no label on the clock; a tap or the app does
    reboot.run(1500); assert(reboot.stock.state == "Ocean" && reboot.player.playing && near(reboot.player.volume, 0.2f));
    // Two minutes later everything goes off again, with the fade.
    reboot.run(118000); assert(reboot.player.playing && reboot.light.remote_values.on);
    reboot.run(3000); assert(!reboot.player.playing && !reboot.light.remote_values.on && near(reboot.player.volume, 0.2f));
    reboot.run(200000); assert(!reboot.player.playing);
    assert(reboot.controller.play(9) && reboot.display.overlays.back() == "Bed");  // applied by hand, the label shows
  }
  { // A tap, another favourite or a stop during a schedule takes over: the schedule's "off" no longer fires.
    preferences = Preferences{}; clock_ms = 2000;
    Rig r; r.seed(); r.controller.add_button("touch", "next", "stop");
    assert(r.controller.set_schedule(1, 127, 18, 40, 9, 1));
    r.controller.minute_tick(4, 18, 40); r.run(1500); assert(r.controller.current_favorite() == 9);
    r.controller.button_event("touch", true); clock_ms += 60; r.controller.button_event("touch", false);
    assert(r.controller.current_favorite() == 0);  // from the schedule's slot a tap goes to the first ring item
    r.run(90000); assert(r.player.playing && r.player.uri == "hatch-library:///a.wav" && r.light.remote_values.on);
    r.controller.minute_tick(4, 18, 40); r.run(1500); r.controller.stop(); r.run(2000); assert(!r.player.playing);
    assert(r.controller.play(1)); r.run(90000); assert(r.player.playing && r.player.uri == "hatch-library:///b.wav");
    // The ring never steps into the schedule's slot.
    for (int i = 0; i < 6; ++i) { assert(r.controller.next()); assert(r.controller.current_favorite() < 2); r.run(300); }
    assert(r.controller.previous() && r.controller.current_favorite() < 2);
  }
  { // Schedules run on a toddler-locked Hatch; an empty slot or a cleared entry does nothing; one schedule per minute.
    preferences = Preferences{}; clock_ms = 3000;
    Rig r; r.seed(); r.controller.set_child_lock(true);
    assert(r.controller.set_schedule(0, 127, 7, 0, 5, 0));  // slot 5 is empty
    assert(r.controller.set_schedule(1, 127, 7, 0, 9, 1) && r.controller.set_schedule(2, 127, 7, 0, 1, 0));
    r.controller.minute_tick(3, 7, 0); r.run(1500);
    assert(r.controller.current_favorite() == 9 && r.stock.state == "Ocean");  // entry 0 skipped, entry 1 wins over entry 2
    r.run(62000); assert(!r.player.playing && !r.light.remote_values.on);       // its "off" ran although locked
    assert(r.controller.clear_schedule(1) && r.controller.clear_schedule(0) && r.controller.schedule_count() == 1);
    r.controller.minute_tick(3, 7, 0); r.run(1500); assert(r.controller.current_favorite() == 1);
    assert(!r.controller.clear_schedule(8) && !r.controller.set_ring_count(11) && !r.controller.set_ring_count(-1));
    assert(r.controller.set_ring_count(0));
  }
  { // A schedule that ends in the minute the next one starts hands over to it: no darkness and silence in between,
    // whichever of "this one's end" and "that one's start" comes due first.
    preferences = Preferences{}; clock_ms = 5000;
    Rig r; r.seed();
    assert(r.controller.configure_favorite(8, "hatch-library:///b.wav", true)); r.player.volume = 0.3f; assert(r.controller.capture(8));
    assert(r.controller.set_schedule(0, 127, 19, 30, 9, 2) && r.controller.set_schedule(1, 127, 19, 32, 8, 0));
    r.controller.refresh_local_settings(4, 19 * 60 + 30); r.controller.minute_tick(4, 19, 30); r.run(1500);
    assert(r.controller.current_favorite() == 9 && r.stock.state == "Ocean");
    r.controller.refresh_local_settings(4, 19 * 60 + 31); r.run(119000);          // its two minutes are over ...
    assert(r.stock.state == "Ocean" && r.light.remote_values.on);                  // ... and it is still on: 19:32 is the next minute
    r.run(3000); assert(r.stock.state == "Ocean" && r.light.remote_values.on);
    r.controller.refresh_local_settings(4, 19 * 60 + 32); r.controller.minute_tick(4, 19, 32); r.run(1500);
    assert(r.controller.current_favorite() == 8 && r.player.playing && r.player.uri == "hatch-library:///b.wav");
    r.run(300000); assert(r.player.playing && r.player.uri == "hatch-library:///b.wav");   // the first one's end never comes back
  }
  { // The wait is short and happens once: a follower that never starts only delays the end by a minute and a half.
    preferences = Preferences{}; clock_ms = 6000;
    Rig r; r.seed();
    assert(r.controller.configure_favorite(8, "hatch-library:///b.wav", true)); assert(r.controller.capture(8));
    assert(r.controller.set_schedule(0, 127, 19, 30, 9, 2) && r.controller.set_schedule(1, 127, 19, 32, 8, 0));
    r.controller.refresh_local_settings(4, 19 * 60 + 30); r.controller.minute_tick(4, 19, 30); r.run(1500);
    r.controller.refresh_local_settings(4, 19 * 60 + 32); r.run(122000); assert(r.light.remote_values.on);   // waiting (no tick came)
    r.run(95000); assert(!r.player.playing && !r.light.remote_values.on);                                    // then off
  }
  { // No follower, a follower on another day, or one whose slot is empty: the end comes on time.
    for (int kind = 0; kind < 3; kind++) {
      preferences = Preferences{}; clock_ms = 7000 + kind;
      Rig r; r.seed();
      assert(r.controller.set_schedule(0, 127, 19, 30, 9, 2));
      if (kind == 1) { assert(r.controller.configure_favorite(8, "hatch-library:///b.wav", true) && r.controller.capture(8)); assert(r.controller.set_schedule(1, 0b0000001, 19, 32, 8, 0)); }  // Sundays only
      if (kind == 2) assert(r.controller.set_schedule(1, 127, 19, 32, 5, 0));   // slot 5 is empty
      r.controller.refresh_local_settings(4, 19 * 60 + 30); r.controller.minute_tick(4, 19, 30); r.run(1500);
      r.controller.refresh_local_settings(4, 19 * 60 + 31); r.run(118000); assert(r.light.remote_values.on);
      r.run(4000); assert(!r.player.playing && !r.light.remote_values.on);
    }
  }
  { // Holding the ring turns everything off as soon as the hold is long enough, not when the finger lifts.
    preferences = Preferences{}; clock_ms = 4000;
    Rig r; r.seed(); r.controller.add_button("touch", "next", "stop");
    assert(r.controller.play(0)); r.run(1500); assert(r.player.playing && r.light.remote_values.on);
    r.controller.button_event("touch", true);
    r.run(790); assert(r.light.remote_values.on && r.events.empty());
    r.run(20); assert(!r.light.remote_values.on && r.events.empty());             // light going off while still held
    r.run(1500); assert(!r.player.playing);                                       // sound faded out and stopped, still held
    const int calls = r.light.calls;
    r.controller.button_event("touch", false);
    assert(r.events == std::vector<std::string>{"touch:hold"} && r.light.calls == calls);  // the release only reports it
    assert(r.controller.current_favorite() == 0);                                 // and the selection is kept
    // A release that arrives before any loop() ran still turns off, once.
    assert(r.controller.play(0)); r.run(1500);
    r.controller.button_event("touch", true); clock_ms += 900; r.controller.button_event("touch", false);
    assert(!r.light.remote_values.on && r.events.back() == "touch:hold");
  }
  { // The volume buttons show the new volume on the clock, as the original firmware does.
    preferences = Preferences{}; clock_ms = 5000;
    Rig r; r.seed(); r.controller.add_button("up", "volume_up", "none"); r.controller.add_button("down", "volume_down", "none");
    r.player.volume = 0.5f; const auto shown = r.display.overlays.size();
    r.controller.button_event("up", true); clock_ms += 30; r.controller.button_event("up", false);
    assert(near(r.player.volume, 0.55f) && r.display.overlays.size() == shown + 1 && r.display.overlays.back() == "55");
    r.controller.button_event("down", true); clock_ms += 30; r.controller.button_event("down", false);
    r.controller.button_event("down", true); clock_ms += 30; r.controller.button_event("down", false);
    assert(r.display.overlays.back() == "45");
    r.player.volume = 0.04f; r.controller.button_event("down", true); clock_ms += 30; r.controller.button_event("down", false);
    assert(r.display.overlays.back() == "0");
    // A favourite's fade moves the volume in many small steps and shows nothing but the favourite's label.
    const auto before = r.display.overlays.size(); assert(r.controller.play(0)); r.run(1500);
    assert(r.display.overlays.size() == before + 1 && r.display.overlays.back() == "1");
  }
  { // With a ring size set, a scene saved from the buttons lands right after the ring and joins it; schedule slots stay out.
    preferences = Preferences{}; clock_ms = 6000;
    Rig r; r.seed(); r.controller.add_button("lamp", "toggle_light", "manage_preset");
    r.stock.state = "Rain";
    r.controller.button_event("lamp", true); clock_ms += 5000; r.controller.button_event("lamp", false);
    assert(r.display.overlays.back() == "SAV2" && r.controller.ring_count() == 3);
    for (int i = 3; i < 9; ++i) { assert(r.controller.store_preset(i, "x")); }
    assert(r.controller.set_ring_count(9));
    r.controller.button_event("lamp", true); clock_ms += 5000; r.controller.button_event("lamp", false);
    assert(r.display.overlays.back() == "FULL" && r.controller.ring_count() == 9);  // slot 9 belongs to a schedule
  }
  { // A minute that was never looked at: a restart covered its first second, or the clock jumped over it.
    // The pure rules first. Dates are year * 512 + day of the year.
    const uint32_t D = 2026u * 512 + 326, NEXT = D + 1;
    MinuteMark m{}; assert(!valid_minute_mark(m) && missed_minutes(m, D, 420, false) == 0);
    set_minute_mark(m, D, 419, 1); assert(valid_minute_mark(m));
    assert(minutes_since_mark(m, D, 419) == 0 && minutes_since_mark(m, D, 421) == 2 && minutes_since_mark(m, D, 300) == -1);
    assert(missed_minutes(m, D, 419, false) == 0 && missed_minutes(m, D, 420, false) == 0);   // this minute, the next: nothing missed
    assert(missed_minutes(m, D, 421, false) == 1 && missed_minutes(m, D, 435, false) == 15);
    assert(missed_minutes(m, D, 436, false) == 16 && missed_minutes(m, D, 1439, false) == 1019); // after a restart: every minute since
    assert(missed_minutes(m, D, 480, true) == 60 && missed_minutes(m, D, 486, true) == 0);      // the clock's own jump: an hour
    assert(missed_minutes(m, D, 300, false) == 0 && missed_minutes(m, 0, 421, false) == 0);     // put back; no date
    set_minute_mark(m, D, 1439, 7);
    assert(minutes_since_mark(m, NEXT, 1) == 2 && missed_minutes(m, NEXT, 1, false) == 1);      // over midnight
    assert(minutes_since_mark(m, D + 2, 1) == -1);
    MinuteMark last{}; set_minute_mark(last, 2026u * 512 + 365, 1439, 5);
    assert(minutes_since_mark(last, 2027u * 512 + 1, 0) == 1);                                  // over New Year
    m.minute = 5; assert(!valid_minute_mark(m));                                                // changed without its check

    // The wake light is at 07:00 for 30 minutes. An update is sent at 06:59:40; the Hatch is back at 07:00:25.
    preferences = Preferences{}; clock_ms = 1000;
    MinuteMark mark{};
    {
      Rig r(&mark); r.seed();
      assert(r.controller.set_schedule(0, 127, 7, 0, 9, 30));
      r.run(7000);
      r.controller.minute_tick(1, 6, 58, D); r.controller.minute_tick(1, 6, 59, D);
      assert(valid_minute_mark(mark) && mark.minute == 6 * 60 + 59 && !r.light.remote_values.on);
      r.controller.on_shutdown();   // an orderly restart writes the mark to flash as well
    }
    {
      MinuteMark fresh{};           // the new program finds its memory elsewhere: the copy in flash is what counts
      Rig r(&fresh, true);
      assert(valid_minute_mark(fresh) && fresh.minute == 6 * 60 + 59);
      r.run(7000);
      r.controller.minute_tick(1, 7, 1, D); r.run(1500);
      assert(r.controller.current_favorite() == 9 && r.light.remote_values.on);                 // started, a minute late
      assert(fresh.minute == 7 * 60 + 1);
      // It ends when it would have: 30 minutes from 07:00, so 29 from now.
      r.run(28 * 60000); assert(r.light.remote_values.on);
      r.run(90000); assert(!r.light.remote_values.on);
      // Looked at again in the same and in later minutes, it does not start a second time.
      r.controller.minute_tick(1, 7, 31, D); r.controller.minute_tick(1, 7, 32, D); r.run(1500);
      assert(!r.light.remote_values.on);
    }
    { // The copy in flash was used up: a later power cut does not find an old one.
      MinuteMark fresh{}; Rig r(&fresh, true);
      assert(!valid_minute_mark(fresh));
    }
    { // A crash: nothing was written to flash, the mark in the kept memory is what counts. Inside its length it is
      // started for the time it has left, however late; a schedule shorter than its lateness is over already.
      preferences = Preferences{}; clock_ms = 1000;
      MinuteMark kept{};
      Rig r(&kept); r.seed();
      assert(r.controller.set_schedule(0, 127, 7, 0, 9, 30) && r.controller.set_schedule(1, 127, 12, 0, 9, 3));
      r.run(7000);
      set_minute_mark(kept, D, 6 * 60 + 40, 1);
      r.controller.minute_tick(1, 7, 16, D); r.run(1500);                                      // 16 minutes late: 14 to go
      assert(r.controller.current_favorite() == 9 && r.light.remote_values.on && r.controller.off_in_ms() > 13 * 60000u && r.controller.off_in_ms() <= 14 * 60000u);
      r.controller.stop(); r.run(4000);
      set_minute_mark(kept, D, 11 * 60 + 59, 1);
      r.controller.minute_tick(1, 12, 5, D); r.run(1500); assert(!r.light.remote_values.on);   // a 3-minute one, 5 late: over
      set_minute_mark(kept, D + 1, 6 * 60 + 50, 2);
      r.controller.minute_tick(2, 7, 5, D + 1); r.run(1500);                                              // the next day, 5 late: yes
      assert(r.controller.current_favorite() == 9 && r.light.remote_values.on);
    }
    { // In the first seconds after a start nothing missed is started; it keeps until the next look.
      preferences = Preferences{}; clock_ms = 1000;
      MinuteMark kept{};
      Rig r(&kept); r.seed();
      assert(r.controller.set_schedule(0, 127, 7, 0, 9, 30));
      set_minute_mark(kept, D, 6 * 60 + 59, 1);
      r.controller.minute_tick(1, 7, 1, D); r.run(1500);
      assert(!r.light.remote_values.on && kept.minute == 6 * 60 + 59);
      r.run(7000);
      r.controller.minute_tick(1, 7, 2, D); r.run(1500);
      assert(r.controller.current_favorite() == 9 && kept.minute == 7 * 60 + 2);
    }
    { // The night summer time begins: 01:59 is followed by 03:00, and a schedule at 02:30 has no minute of its own.
      preferences = Preferences{}; clock_ms = 1000;
      MinuteMark kept{};
      Rig r(&kept); r.seed();
      assert(r.controller.set_schedule(0, 127, 2, 30, 9, 120));
      r.run(7000);
      r.controller.minute_tick(1, 1, 59, D); r.run(60000);
      r.controller.minute_tick(1, 3, 0, D); r.run(1500);
      assert(r.controller.current_favorite() == 9 && r.light.remote_values.on);
      // The night it ends, 01:59 is followed by 01:00: nothing was missed, and what ran in the first hour does not run again.
      r.controller.stop(); r.run(4000);
      assert(r.controller.set_schedule(0, 127, 1, 30, 9, 20));
      r.controller.minute_tick(1, 1, 30, NEXT); r.run(1500); assert(r.light.remote_values.on);
      r.controller.stop(); r.run(4000);
      r.controller.minute_tick(1, 1, 59, NEXT); r.run(60000);
      r.controller.minute_tick(1, 1, 0, NEXT); r.run(60000 * 30);
      r.controller.minute_tick(1, 1, 30, NEXT); r.run(1500);
      assert(!r.light.remote_values.on);
    }
    { // Without a date (the older three-argument call) nothing changes, and nothing is marked.
      preferences = Preferences{}; clock_ms = 1000;
      MinuteMark kept{};
      Rig r(&kept); r.seed();
      assert(r.controller.set_schedule(0, 127, 7, 0, 9, 30));
      r.run(7000);
      r.controller.minute_tick(1, 6, 59); r.controller.minute_tick(1, 7, 1); r.run(1500);
      assert(!r.light.remote_values.on && !valid_minute_mark(kept));
    }
  }

  return 0;
}
