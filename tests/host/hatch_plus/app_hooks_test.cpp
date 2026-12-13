// What the web page uses of the controller: both records replaced at once, a sound started and stopped with the
// favourite's fade, and "everything off after N minutes".
#include "hatch_plus.h"
#include "ring_model.h"
#include <cassert>
#include <cmath>
using namespace esphome;
using namespace esphome::hatch_plus;
static bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  std::string now;   // what the card source says is playing
  Rig(ResumeRecord *resume = nullptr, RoutineResume *routine_resume = nullptr) {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    controller.set_stock_interaction(true);
    controller.set_resume_uri([this]() { return player.playing ? player.uri : std::string(); });
    controller.set_resume_store(resume); controller.set_routine_resume_store(routine_resume);
    controller.setup();
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { clock_ms += 10; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
};
static Favorite fav(const char *name, const char *uri, float volume) {
  FavoriteSpec s;
  s.light_on = true; s.rgbw[0] = 255; s.rgbw[3] = 0; s.brightness = 0.04f; s.volume = volume; s.uri = uri; s.name = name;
  Favorite f{};
  assert(favorite_from_spec(s, f));
  return f;
}
int main() {
  { // Both records at once, from an edited copy.
    Rig r;
    ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
    assert(ring::ring_put(st, 0, fav("Bedtime", "hatch-library:///a.wav", 0.2f)) == ring::Result::OK);
    ring::When w; w.days = 127; w.hour = 6; w.minute = 30; w.minutes = 2;
    assert(ring::schedule_put(st, -1, fav("Wake", "hatch-library:///b.wav", 0.3f), w) == ring::Result::OK);
    assert(r.controller.replace_stores(st.favorites, st.schedules));
    assert(r.controller.ring_count() == 1 && r.controller.schedule_count() == 1);
    assert(std::string(r.controller.favorite_store().favorites[0].name) == "Bedtime" && r.controller.schedule_store().entries[0].slot == 9);
    // the favourite written from values plays as one saved on the Hatch does
    assert(r.controller.play(0));
    r.run(3000);
    assert(r.player.playing && r.player.uri == "hatch-library:///a.wav" && near(r.player.volume, 0.2f) && r.player.repeat);
    assert(r.light.remote_values.is_on() && near(r.light.remote_values.get_brightness(), 0.04f) && near(r.light.remote_values.get_red(), 1.0f));
    assert(r.controller.current_favorite() == 0);
    // the schedule written from values runs at its time and turns everything off after its length
    r.controller.minute_tick(2, 6, 30, 100);
    r.run(8000);
    assert(r.player.playing && r.player.uri == "hatch-library:///b.wav" && near(r.player.volume, 0.3f));
    assert(r.controller.off_in_ms() > 100000 && r.controller.off_in_ms() <= 120000);
    r.run(121000);
    assert(!r.player.playing && !r.light.remote_values.is_on() && r.controller.off_in_ms() == 0);
    r.controller.minute_tick(2, 6, 30, 100);
    r.run(3000);
    assert(!r.player.playing);  // The repeated wall-clock hour has the same local date.
    // a record that is not valid changes nothing
    auto bad = st;
    bad.schedules.entries[3].used = 1;   // no days, and nothing in its slot
    assert(!r.controller.replace_stores(bad.favorites, bad.schedules));
    bad = st; bad.favorites.selected = 5;   // an empty slot
    assert(!r.controller.replace_stores(bad.favorites, bad.schedules));
    assert(r.controller.schedule_count() == 1 && r.controller.ring_count() == 1);
    // a paused schedule stays, and does not run
    w.paused = true;
    assert(ring::schedule_put(st, 0, fav("Wake", "hatch-library:///b.wav", 0.3f), w) == ring::Result::OK);
    assert(r.controller.replace_stores(st.favorites, st.schedules));
    r.controller.minute_tick(2, 6, 30);
    r.run(3000);
    assert(!r.player.playing && r.controller.schedule_count() == 1);
  }
  { // A sound from the app: faded in to its volume, not restarted when it is already playing, faded out on stop.
    Rig r;
    r.player.volume = 0.5f;
    assert(!r.controller.play_sound("", 0.3f, true) && !r.controller.play_sound("ftp://x/y.mp3", 0.3f, true) && !r.controller.play_sound("hatch-library:///a.wav", 1.5f, true));
    assert(r.controller.play_sound("hatch-library:///a.wav", 0.3f, true));
    r.run(3000);
    assert(r.player.playing && r.player.uri == "hatch-library:///a.wav" && r.player.starts == 1 && near(r.player.volume, 0.3f) && r.player.repeat);
    // from silence the volume starts low and rises: never a burst at the old 50 %
    float top = 0; for (float v : r.player.volumes) top = std::max(top, v);
    assert(top <= 0.3f + 1e-4f);
    // the same sound again: only the volume moves
    assert(r.controller.play_sound("hatch-library:///a.wav", 0.2f, true));
    r.run(3000);
    assert(r.player.starts == 1 && near(r.player.volume, 0.2f));
    // A slider sends the same sound again before the previous volume change has finished.
    r.player.volumes.clear();
    for (float volume : {0.36f, 0.45f, 0.47f}) {
      assert(r.controller.play_sound("hatch-library:///a.wav", volume, true));
      r.run(100);
    }
    assert(r.controller.play_sound("hatch-library:///a.wav", 0.49f, false));
    r.run(2000);
    assert(r.player.starts == 1 && near(r.player.volume, 0.49f) && !r.player.repeat);
    for (float v : r.player.volumes) assert(v >= 0.2f && v <= 0.49f);
    // another sound: the old one out, the new one in, without repeat
    r.player.volumes.clear();
    assert(r.controller.play_sound("hatch-library:///b.wav", 0.25f, false));
    r.run(4000);
    assert(r.player.uri == "hatch-library:///b.wav" && r.player.starts == 2 && near(r.player.volume, 0.25f) && !r.player.repeat);
    // stop: fades out, stops, and the volume is back where it was for next time
    r.light.remote_values = {true, 1, 0, 0, 0, 0.5f, 1};
    r.controller.stop_sound();
    r.run(3000);
    assert(!r.player.playing && near(r.player.volume, 0.25f) && r.light.remote_values.is_on());
    r.controller.stop_sound();   // nothing playing: nothing to do
    r.run(500);
    assert(!r.player.playing);
  }
  { // Everything off after a while, from the app.
    Rig r;
    assert(r.controller.play_sound("hatch-library:///a.wav", 0.3f, true));
    r.light.remote_values = {true, 1, 0, 0, 0, 0.5f, 1};
    r.run(3000);
    assert(r.controller.off_in_ms() == 0);
    r.controller.off_after(15);
    assert(r.controller.off_in_ms() > 899000 && r.controller.off_in_ms() <= 900000);
    r.run(60000);
    assert(r.player.playing && r.controller.off_in_ms() > 839000 && r.controller.off_in_ms() <= 840000);
    r.controller.off_after(0);
    assert(r.controller.off_in_ms() == 0);
    r.controller.off_after(1);
    r.run(61000 + 3000);
    assert(!r.player.playing && !r.light.remote_values.is_on() && r.controller.off_in_ms() == 0);
  }
  { // A timed step, a single track and a final light execute without Home Assistant.
    Rig r;
    ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
    const auto first = fav("Three steps", "", 0.2f);
    assert(ring::ring_put(st, 1, first) == ring::Result::OK);
    RoutinePlan plan{};
    plan.first = {5, StepEnd::TIMER};
    plan.child_lock = 1;
    plan.extra_count = 2;
    plan.extra[0].timing.end = StepEnd::TRACK;
    std::strcpy(plan.extra[0].uri, "hatch-library:///story.wav");
    plan.extra[1].light_on = 1;
    plan.extra[1].timing.light_fade_seconds = 0;
    plan.extra[1].rgbw[1] = 255;
    assert(r.controller.replace_routine(st.favorites, st.schedules, 1, plan));
    assert(r.controller.play(1));
    r.run(4990);
    assert(r.controller.routine_step() == 0 && r.controller.get_child_lock());
    r.run(2000);
    assert(r.controller.routine_step() == 1 && r.player.playing && !r.player.repeat);
    r.player.finish_stop();
    r.run(20);
    assert(r.controller.routine_step() == 2 && r.light.remote_values.get_green() == 1.0f);
    assert(r.light.current_values.get_green() == 1.0f);
    assert(r.controller.next_routine_step());
    assert(r.controller.routine_step() == -1 && !r.light.remote_values.is_on() && !r.controller.get_child_lock());
    assert(ring::ring_move(st, 1, 0) == ring::Result::OK);
    assert(r.controller.replace_stores(st.favorites, st.schedules));
    Rig after_restart;
    assert(after_restart.controller.play(0) && after_restart.controller.routine_step() == 0);
    assert(after_restart.controller.play_sound("hatch-library:///manual.wav", 0.3f, true));
    assert(after_restart.controller.routine_step() == -1);
  }
  { // A schedule can skip a busy Hatch and belongs to the local wake-alarm switch.
    preferences = {};
    Rig r;
    ring::Stores st{};
    ring::When when; when.days = 127; when.hour = 7; when.minute = 15;
    assert(ring::schedule_put(st, -1, fav("Alarm", "hatch-library:///wake.wav", 0.26f), when) == ring::Result::OK);
    const int slot = st.schedules.entries[0].slot;
    RoutinePlan plan{};
    plan.wake_alarm = 1;
    plan.wait_if_playing = 1;
    plan.snooze_minutes = 1;
    plan.first.tap = StepTap::SNOOZE;
    assert(r.controller.replace_routine(st.favorites, st.schedules, slot, plan));
    auto settings = r.controller.local_settings();
    settings.alarms_enabled = 0;
    assert(r.controller.set_local_settings(settings));
    r.controller.minute_tick(2, 7, 15, 100);
    assert(r.controller.routine_step() == -1 && r.controller.snooze_minutes() == 0);
    settings.alarms_enabled = 1;
    assert(r.controller.set_local_settings(settings));
    r.light.remote_values.on = true;
    r.controller.minute_tick(3, 7, 15, 101);
    assert(r.controller.routine_step() == -1);
    r.light.remote_values.on = false;
    r.controller.minute_tick(4, 7, 15, 102);
    r.run(1500);
    assert(r.controller.routine_step() == 0 && r.controller.snooze_minutes() == 1 && r.player.playing);
    assert(r.controller.snooze_schedule());
    // Another tap on the top while it is snoozed: it stays snoozed (it used to start a favourite from the ring,
    // which dropped the alarm), and the clock says so again.
    r.controller.add_button("touch", "next", "stop");
    r.display.overlays.clear();
    r.run(20000);
    r.controller.button_event("touch", true); r.run(60); r.controller.button_event("touch", false); r.run(2000);
    assert(!r.player.playing && !r.light.remote_values.is_on() && r.display.overlays.back() == "Snoo");
    r.run(37840);
    assert(!r.player.playing && !r.light.remote_values.is_on());
    r.run(1500);
    assert(r.controller.routine_step() == 0 && r.player.playing);
    // Holding the top ends it for good: no alarm comes back, and the ring is the ring again.
    assert(r.controller.snooze_schedule());
    r.controller.button_event("touch", true); r.run(1200); r.controller.button_event("touch", false); r.run(200);
    r.run(70000);
    assert(!r.player.playing && r.controller.routine_step() == -1);
    r.controller.stop();
    assert(!r.controller.snooze_schedule());
  }
  { // Resume the active routine step and its remaining time, with the saved card position.
    preferences = {};
    ResumeRecord resume{};
    RoutineResume routine{};
    Rig r(&resume, &routine);
    r.controller.set_resume_position([]() { return 1200; });
    r.run(6000);
    ring::Stores st{};
    assert(ring::ring_put(st, 0, fav("Resume", "hatch-library:///resume.wav", 0.3f)) == ring::Result::OK);
    RoutinePlan plan{};
    plan.first = {12, StepEnd::TIMER};
    plan.extra_count = 1;
    plan.extra[0].light_on = 1;
    plan.extra[0].rgbw[1] = 255;
    assert(r.controller.replace_routine(st.favorites, st.schedules, 0, plan));
    assert(r.controller.play(0));
    r.run(7000);
    assert(routine.elapsed_ms == 7000 && routine.position_ms == 1200);
    Rig recovered(&resume, &routine);
    uint32_t sought = 0;
    recovered.controller.set_resume_seek([&](uint32_t position) { sought = position; return true; });
    recovered.run(8500);
    assert(recovered.controller.routine_step() == 0 && sought == 1200);
    recovered.run(2600);
    assert(recovered.controller.routine_step() == 1 && recovered.light.remote_values.get_green() == 1.0f);
  }
  { // A schedule without a length that ran yesterday starts again today, whatever was turned on and off in between
    // through Home Assistant's entities, which the controller does not hear of.
    preferences = Preferences{};
    Rig r;
    ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
    assert(ring::ring_put(st, 0, fav("Bedtime", "hatch-library:///a.wav", 0.2f)) == ring::Result::OK);
    assert(r.controller.replace_stores(st.favorites, st.schedules));
    assert(r.controller.set_schedule(0, 127, 19, 0, 0, 0));
    r.controller.minute_tick(3, 19, 0, 1000);
    r.run(4000);
    assert(r.player.playing && r.player.uri == "hatch-library:///a.wav" && r.light.remote_values.get_red() == 1.0f);
    r.light.remote_values.on = false;                                   // the morning: off from an app
    r.player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); r.run(1000);
    assert(!r.player.playing);
    r.light.remote_values = {true, 0, 1, 0, 0, 0.5f, 1};                // the next evening a light is on, green
    r.controller.minute_tick(4, 19, 0, 1001);
    r.run(4000);
    assert(r.player.playing && r.player.uri == "hatch-library:///a.wav" && r.light.remote_values.get_red() == 1.0f && r.light.remote_values.get_green() == 0.0f);
    // The same minute a second time (the hour that repeats when the clocks go back) does not start it again.
    r.light.remote_values = {true, 0, 1, 0, 0, 0.5f, 1};
    r.controller.minute_tick(4, 19, 0, 1001);
    r.run(2000);
    assert(r.light.remote_values.get_green() == 1.0f);
  }
  { // A routine whose last step stays on is over once its light and sound were turned off some other way.
    preferences = Preferences{};
    Rig r;
    ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
    assert(ring::ring_put(st, 0, fav("Night", "", 0.2f)) == ring::Result::OK);
    RoutinePlan plan{};
    plan.child_lock = 1;
    assert(r.controller.replace_routine(st.favorites, st.schedules, 0, plan));
    assert(r.controller.play(0));
    r.run(20000);
    assert(r.controller.routine_step() == 0 && r.controller.get_child_lock());   // while it is on it stays a routine
    r.light.remote_values.on = false;                                              // the light switch in an app
    r.run(2500);
    assert(r.controller.routine_step() == 0);                                     // not at once (a fade, a moment between two steps)
    r.run(1000);
    assert(r.controller.routine_step() == -1 && !r.controller.get_child_lock());
    // Reading a plan does not make a new preference object each time (ESPHome never frees one).
    const int made = preferences.made;
    for (int i = 0; i < 5; i++) { assert(r.controller.play(0)); r.run(500); RoutinePlan again{}; assert(r.controller.load_routine(r.controller.favorite_store().favorites[0], again)); }
    assert(preferences.made == made);
  }
  { // A step that ends with its track gives up on a track that never starts; one that was heard ends with it.
    const StepTiming track{0, StepEnd::TRACK};
    RoutineProgress never{1000, false, 1000};
    assert(!never.advance(track, 1000 + TRACK_START_MS - 1, false, true, true));
    assert(!never.advance(track, 1000 + TRACK_START_MS + 5000, false, true, false));   // not in the middle of a fade
    assert(never.advance(track, 1000 + TRACK_START_MS, false, true, true));
    // Picked up after a restart four minutes into the track: the step "began" four minutes ago, but the wait for
    // the sound to be heard again starts now.
    RoutineProgress back{500000u - 240000u, false, 500000u};
    assert(!back.advance(track, 500000u + 6000, false, true, true) && back.advance(track, 500000u + TRACK_START_MS, false, true, true));
    RoutineProgress heard{1000, false, 1000};
    assert(!heard.advance(track, 3000, true, false, true) && !heard.advance(track, 1000 + TRACK_START_MS * 3, true, false, true));
    assert(heard.advance(track, 1000 + TRACK_START_MS * 3 + 10, false, true, true));
    RoutineProgress hold{1000, false, 1000};
    assert(!hold.advance(StepTiming{}, 1000 + TRACK_START_MS * 10, false, true, true));
  }
  { // After a power cut the schedule that should be running is picked up for the time it has left.
    ScheduleEntry night{};
    night.used = 1; night.days = 1 << 6; night.hour = 23; night.minute = 30; night.minutes = 510;      // Saturday 23:30 to Sunday 08:00
    assert(schedule_running_for(night, 7, 23, 30) == -1 && schedule_running_for(night, 7, 23, 31) == 1);   // its own minute is the schedule's to start
    assert(schedule_running_for(night, 1, 2, 0) == 150 && schedule_running_for(night, 1, 7, 59) == 509 && schedule_running_for(night, 1, 8, 0) == -1);
    assert(schedule_running_for(night, 7, 23, 0) == -1 && schedule_running_for(night, 2, 2, 0) == -1 && schedule_running_for(night, 0, 2, 0) == -1);
    night.days = 127; assert(schedule_running_for(night, 4, 2, 0) == 150);
    night.paused = 1; assert(schedule_running_for(night, 4, 2, 0) == -1);
    night.paused = 0; night.minutes = 0; assert(schedule_running_for(night, 4, 2, 0) == -1);                  // one that stays on: not known whether it still should
    const auto house = [](Rig &r) {
      // Bedtime 19:30 for two hours (red, a.wav), then overnight 21:30 until 06:00 (green, b.wav).
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      ring::When bed; bed.days = 127; bed.hour = 19; bed.minute = 30; bed.minutes = 120;
      ring::When over; over.days = 127; over.hour = 21; over.minute = 30; over.minutes = 510;
      assert(ring::schedule_put(st, -1, fav("Bedtime", "hatch-library:///a.wav", 0.2f), bed) == ring::Result::OK);
      Favorite green = fav("Overnight", "hatch-library:///b.wav", 0.1f);
      green.red = 0; green.green = 1;
      assert(ring::schedule_put(st, -1, green, over) == ring::Result::OK);
      assert(r.controller.replace_stores(st.favorites, st.schedules));
    };
    preferences = Preferences{};
    { Rig r; house(r); }
    {
      Rig r;                                         // the power comes back at 22:04
      r.controller.set_power_lost(true);
      r.run(3000);
      r.controller.minute_tick(3, 22, 4, 2000);      // too early: the card and the player are not up
      r.run(1000);
      assert(!r.player.playing && r.controller.off_in_ms() == 0);
      r.run(4000);
      r.controller.minute_tick(3, 22, 5, 2000);
      r.run(12000);
      assert(r.player.playing && r.player.uri == "hatch-library:///b.wav" && r.light.remote_values.get_green() == 1.0f);
      const uint32_t left = r.controller.off_in_ms();   // 510 minutes less the 35 that have passed
      assert(left > (475 * 60 - 20) * 1000u && left <= 475 * 60 * 1000u);
      // Once: turned off by hand afterwards, it is not started again a minute later.
      r.controller.stop(); r.run(3000);
      r.controller.minute_tick(3, 22, 6, 2000);
      r.run(3000);
      assert(!r.player.playing && !r.light.remote_values.is_on());
    }
    {
      Rig r;                                         // at 20:10 it is bedtime's turn, with 80 minutes to go, and it ends then
      r.controller.set_power_lost(true);
      r.run(7000);
      r.controller.minute_tick(3, 20, 10, 2000);
      r.run(12000);
      assert(r.player.playing && r.player.uri == "hatch-library:///a.wav" && r.light.remote_values.get_red() == 1.0f);
      assert(r.controller.off_in_ms() > (80 * 60 - 20) * 1000u && r.controller.off_in_ms() <= 80 * 60 * 1000u);
    }
    {
      Rig r;                                         // in the afternoon nothing is running: nothing starts
      r.controller.set_power_lost(true);
      r.run(7000);
      r.controller.minute_tick(3, 15, 0, 2000);
      r.run(3000);
      assert(!r.player.playing && !r.light.remote_values.is_on());
      r.controller.minute_tick(3, 22, 5, 2000);      // and what is looked at once is not looked at again that start
      r.run(3000);
      assert(!r.player.playing);
    }
    {
      Rig r;                                         // an ordinary restart (an update, a crash): this is not what brings things back
      r.run(7000);
      r.controller.minute_tick(3, 22, 5, 2000);
      r.run(3000);
      assert(!r.player.playing && !r.light.remote_values.is_on());
    }
    {
      Rig r;                                         // somebody was quicker than the clock
      r.controller.set_power_lost(true);
      r.run(7000);
      assert(r.controller.play_sound("hatch-library:///manual.wav", 0.3f, true));
      r.run(3000);
      r.controller.minute_tick(3, 22, 5, 2000);
      r.run(3000);
      assert(r.player.playing && r.player.uri == "hatch-library:///manual.wav");
    }
    {
      Rig r;                                         // a routine of several steps is left alone: where in it the night was is not known
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      const int slot = st.schedules.entries[1].slot;
      RoutinePlan plan{};
      plan.first = {600, StepEnd::TIMER};
      plan.extra_count = 1;
      plan.extra[0].light_on = 1; plan.extra[0].rgbw[1] = 255;
      assert(r.controller.replace_routine(st.favorites, st.schedules, slot, plan));
      Rig again;
      again.controller.set_power_lost(true);
      again.run(7000);
      again.controller.minute_tick(3, 22, 5, 2000);
      again.run(3000);
      assert(!again.player.playing && !again.light.remote_values.is_on() && again.controller.routine_step() == -1);
    }
    {
      // Two that are both running by the clock (a long one from 19:30 and the overnight one from 21:30): the one
      // that began last is what was on.
      preferences = Preferences{};
      Rig r;
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      ring::When evening; evening.days = 127; evening.hour = 19; evening.minute = 30; evening.minutes = 300;
      ring::When over; over.days = 127; over.hour = 21; over.minute = 30; over.minutes = 510;
      assert(ring::schedule_put(st, -1, fav("Evening", "hatch-library:///a.wav", 0.2f), evening) == ring::Result::OK);
      assert(ring::schedule_put(st, -1, fav("Overnight", "hatch-library:///b.wav", 0.1f), over) == ring::Result::OK);
      assert(r.controller.replace_stores(st.favorites, st.schedules));
      for (const bool swapped : {false, true}) {
        if (swapped) {      // the same two in the other order of entries
          auto a = r.controller.schedule_store().entries[0], b = r.controller.schedule_store().entries[1];
          assert(r.controller.set_schedule(0, b.days, b.hour, b.minute, b.slot, b.minutes) && r.controller.set_schedule(1, a.days, a.hour, a.minute, a.slot, a.minutes));
        }
        Rig again;
        again.controller.set_power_lost(true);
        again.run(7000);
        again.controller.minute_tick(3, 22, 5, 2000);
        again.run(12000);
        assert(again.player.playing && again.player.uri == "hatch-library:///b.wav");
      }
    }
    {
      // Where the note of what was on came through (the power only dipped), that is what is gone back to, not this.
      preferences = Preferences{};
      ResumeRecord note{}; RoutineResume routine{};
      { Rig r(&note, &routine); house(r); r.run(7000); r.light.remote_values = {true, 0, 0, 1, 0, 0.3f, 1}; r.run(1500); assert(valid_resume(note)); }
      Rig r(&note, &routine);
      r.controller.set_power_lost(true);
      r.run(7000);
      r.controller.minute_tick(3, 22, 5, 2000);
      r.run(3000);
      assert(r.light.remote_values.get_blue() == 1.0f && !r.player.playing && r.controller.off_in_ms() == 0);
    }
  }
  { // A slow light at the two ends of a schedule: a sunrise at its start, a wind-down over its last minutes.
    preferences = Preferences{};
    const uint32_t MIN = 60000;
    {
      Rig r;
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      ring::When wake; wake.days = 127; wake.hour = 6; wake.minute = 0; wake.minutes = 30;
      assert(ring::schedule_put(st, -1, fav("Wake", "hatch-library:///a.wav", 0.2f), wake) == ring::Result::OK);
      assert(r.controller.replace_stores(st.favorites, st.schedules));
      const int slot = r.controller.schedule_store().entries[0].slot;
      assert(!r.controller.set_schedule_fades(8, 1, 1) && !r.controller.set_schedule_fades(-1, 1, 1) && !r.controller.set_schedule_fades(0, 61, 0) && !r.controller.set_schedule_fades(0, 0, -1));
      assert(r.controller.schedule_fade_in(0) == 0 && r.controller.schedule_fade_out(0) == 0);
      assert(r.controller.set_schedule_fades(0, 15, 10) && r.controller.schedule_fade_in(0) == 15 && r.controller.schedule_fade_out(0) == 10);
      const int saves = preferences.saves;
      assert(r.controller.set_schedule_fades(0, 15, 10) && preferences.saves == saves);     // the same again: nothing written
      // Started by hand the favourite's light comes as any favourite's does.
      assert(r.controller.play(slot)); r.run(500);
      assert(r.light.last_transition == 1000);
      r.controller.stop(); r.run(3000);
      // Started by its schedule the light takes its fifteen minutes; the sound is there from the start.
      r.controller.minute_tick(3, 6, 0, 3000);
      r.run(2000);
      assert(r.light.remote_values.is_on() && r.light.last_transition == 15 * MIN && r.player.playing);
      const int calls = r.light.calls;
      r.run(19 * MIN - 2000);                        // nineteen minutes in: eleven to go, nothing yet
      assert(r.light.calls == calls && r.light.remote_values.is_on());
      r.run(MIN + 1000);                             // ten to go: the light begins to go down, for exactly what is left
      assert(r.light.calls == calls + 1 && !r.light.remote_values.is_on() && r.player.playing);
      assert(r.light.last_transition <= 10 * MIN && r.light.last_transition > 10 * MIN - 2000);
      r.run(9 * MIN);
      assert(r.player.playing && r.light.calls == calls + 1);                                 // once, and the sound stays to the end
      r.run(MIN + 3000);
      assert(!r.player.playing && r.controller.off_in_ms() == 0);
      // Turned off by hand, a schedule's wind-down does not come later on its own.
      r.controller.minute_tick(4, 6, 0, 3001); r.run(2000);
      r.controller.stop(); r.run(3000);
      const int after_stop = r.light.calls;
      r.run(25 * MIN);
      assert(r.light.calls == after_stop);
      // ... and the same favourite started by hand after its schedule has run still comes at once.
      assert(r.controller.play(slot)); r.run(500);
      assert(r.light.last_transition == 1000);
      r.controller.stop(); r.run(3000);
      // A light that somebody turned off meanwhile is left alone: nothing to wind down.
      r.controller.minute_tick(5, 6, 0, 3002); r.run(2000);
      r.light.remote_values.on = false;
      const int dark = r.light.calls;
      r.run(21 * MIN);
      assert(r.light.calls == dark && r.player.playing);
      r.run(10 * MIN);
      assert(!r.player.playing);
      // A wind-down longer than the schedule is as long as the schedule; one that stays on has no end to wind down to.
      assert(r.controller.set_schedule(0, 127, 6, 0, slot, 5) && r.controller.set_schedule_fades(0, 0, 10));
      r.controller.minute_tick(6, 6, 0, 3003); r.run(1500);
      assert(r.light.last_transition > 5 * MIN - 3000 && r.light.last_transition <= 5 * MIN && !r.light.remote_values.is_on() && r.player.playing);
      r.run(5 * MIN + 3000);
      assert(r.controller.set_schedule(0, 127, 6, 0, slot, 0));
      r.controller.minute_tick(7, 6, 0, 3004); r.run(2000);
      const int stays = r.light.calls;
      r.run(70 * MIN);
      assert(r.light.calls == stays && r.light.remote_values.is_on() && r.player.playing);
      r.controller.stop(); r.run(3000);
      assert(r.controller.set_schedule(0, 127, 6, 0, slot, 30) && r.controller.set_schedule_fades(0, 15, 10));
    }
    {
      // Kept through a restart. Picked up after a power cut with eight minutes to go: the wind-down is those eight.
      Rig r;
      assert(r.controller.schedule_fade_in(0) == 15 && r.controller.schedule_fade_out(0) == 10);
      r.controller.set_power_lost(true);
      r.run(7000);
      r.controller.minute_tick(3, 6, 22, 3010);
      r.run(1500);
      assert(r.player.playing && !r.light.remote_values.is_on() && r.light.last_transition > 8 * MIN - 3000 && r.light.last_transition <= 8 * MIN);
      // Taken off with the schedule; and another schedule put into the entry from the Hatch's page does not inherit them.
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      assert(r.controller.replace_stores(st.favorites, st.schedules) && r.controller.schedule_fade_in(0) == 15);   // nothing changed: kept
      // (The options are part of the schedule's record: the page's editor, ring::schedule_put, is what gives a
      // schedule at another time a record without them.)
      ring::When later; later.days = st.schedules.entries[0].days; later.hour = 7; later.minute = st.schedules.entries[0].minute; later.minutes = st.schedules.entries[0].minutes;
      assert(ring::schedule_put(st, 0, st.favorites.favorites[st.schedules.entries[0].slot], later) == ring::Result::OK);
      assert(r.controller.replace_stores(st.favorites, st.schedules) && r.controller.schedule_fade_in(0) == 0 && r.controller.schedule_fade_out(0) == 0);
      assert(r.controller.set_schedule_fades(0, 5, 5) && r.controller.clear_schedule(0) && r.controller.schedule_fade_in(0) == 0);
      Rig again;
      assert(again.controller.schedule_fade_in(0) == 0 && again.controller.schedule_fade_out(0) == 0);
    }
  }
  { // "Bedtime now" and "a little longer", for a parent with a phone.
    preferences = Preferences{};
    const uint32_t MIN = 60000;
    Rig r;
    ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
    ring::When bed; bed.days = 127; bed.hour = 19; bed.minute = 30; bed.minutes = 120;
    ring::When over; over.days = 127; over.hour = 21; over.minute = 30; over.minutes = 510;
    assert(ring::schedule_put(st, -1, fav("Bedtime", "hatch-library:///a.wav", 0.2f), bed) == ring::Result::OK);
    assert(ring::schedule_put(st, -1, fav("Overnight", "hatch-library:///b.wav", 0.1f), over) == ring::Result::OK);
    assert(r.controller.replace_stores(st.favorites, st.schedules));
    // Without the time nothing can be "next"; nor in the morning, with bedtime more than six hours away.
    assert(!r.controller.start_next_schedule());
    r.controller.refresh_local_settings(4, 13 * 60);
    assert(!r.controller.start_next_schedule() && !r.player.playing);
    // 19:10: bedtime starts now, and ends at 21:30 as it would have (140 minutes from now, not its 120).
    r.controller.refresh_local_settings(4, 19 * 60 + 10);
    assert(r.controller.start_next_schedule());
    r.run(12000);
    assert(r.player.playing && r.player.uri == "hatch-library:///a.wav");
    assert(r.controller.off_in_ms() > (140 * 60 - 20) * 1000u && r.controller.off_in_ms() <= 140 * MIN);
    // A parent turns it down by hand; its own minute, 19:30, does not start it over (the volume would jump back).
    r.player.volume = 0.05f;
    r.run(20 * MIN - 12000);
    r.controller.refresh_local_settings(4, 19 * 60 + 30); r.controller.minute_tick(4, 19, 30, 4000);
    r.run(3000);
    assert(r.player.playing && near(r.player.volume, 0.05f) && r.controller.off_in_ms() > 119 * MIN && r.controller.off_in_ms() <= 120 * MIN);
    // The next day its minute starts it as usual.
    r.controller.stop(); r.run(3000);
    r.controller.refresh_local_settings(5, 19 * 60 + 30); r.controller.minute_tick(5, 19, 30, 4001);
    r.run(12000);
    assert(r.player.playing && r.player.uri == "hatch-library:///a.wav" && r.controller.off_in_ms() > 119 * MIN);
    // "A little longer": its end is put off, more than once if asked more than once; what may not be asked.
    const uint32_t left = r.controller.off_in_ms();
    assert(r.controller.more_time(15) && r.controller.off_in_ms() > left + 15 * MIN - 2000 && r.controller.off_in_ms() <= left + 15 * MIN);
    assert(r.controller.more_time(15) && r.controller.off_in_ms() > left + 30 * MIN - 2000);
    assert(!r.controller.more_time(0) && !r.controller.more_time(241) && !r.controller.more_time(-5));
    // After everything has gone off: the favourite that was last on comes back for that long, then off again.
    r.controller.stop(); r.run(3000);
    assert(!r.player.playing && !r.light.remote_values.is_on());
    r.controller.refresh_local_settings(5, 22 * 60);          // (an end waits a moment for a schedule that starts in its minute: none does now)
    assert(r.controller.more_time(15));
    r.run(12000);
    assert(r.player.playing && r.player.uri == "hatch-library:///a.wav" && r.controller.off_in_ms() > 14 * MIN && r.controller.off_in_ms() <= 15 * MIN);
    r.run(15 * MIN);
    assert(!r.player.playing && !r.light.remote_values.is_on());
    // Something on that has no end (started by hand, no length): there is nothing to put off.
    assert(r.controller.play_sound("hatch-library:///manual.wav", 0.3f, true)); r.run(3000);
    assert(!r.controller.more_time(15));
    r.controller.stop(); r.run(3000);
    // A light that was already on its way down comes back, and goes down again before the new end.
    assert(r.controller.set_schedule_fades(0, 0, 10));
    r.controller.refresh_local_settings(6, 19 * 60 + 30); r.controller.minute_tick(6, 19, 30, 4002);
    r.run(111 * MIN);
    assert(!r.light.remote_values.is_on() && r.player.playing);           // nine minutes to go: winding down
    assert(r.controller.more_time(15));
    assert(r.light.remote_values.is_on());
    r.run(13 * MIN);                                                        // eleven to go again
    assert(r.light.remote_values.is_on());
    r.run(2 * MIN);
    assert(!r.light.remote_values.is_on() && r.player.playing);
    r.run(10 * MIN);
    assert(!r.player.playing);
    // A schedule whose time is changed forgets that it was started early.
    r.controller.refresh_local_settings(7, 19 * 60 + 10);
    assert(r.controller.start_next_schedule()); r.run(3000);
    const auto e = r.controller.schedule_store().entries[0];
    assert(r.controller.set_schedule(0, e.days, 19, 20, e.slot, e.minutes));
    r.controller.stop(); r.run(3000);
    r.controller.refresh_local_settings(7, 19 * 60 + 20); r.controller.minute_tick(7, 19, 20, 4003);
    r.run(12000);
    assert(r.player.playing);
  }
  { // Edge cases found by reading the code a second time (2026-11-21).
    const uint32_t MIN = 60000;
    const auto two = [](Rig &r, int ah, int am, int alen, int bh, int bm, int blen) {
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      ring::When a; a.days = 127; a.hour = ah; a.minute = am; a.minutes = alen;
      ring::When b; b.days = 127; b.hour = bh; b.minute = bm; b.minutes = blen;
      assert(ring::schedule_put(st, -1, fav("First", "hatch-library:///a.wav", 0.2f), a) == ring::Result::OK);
      assert(ring::schedule_put(st, -1, fav("Second", "hatch-library:///b.wav", 0.1f), b) == ring::Result::OK);
      assert(r.controller.replace_stores(st.favorites, st.schedules));
    };
    {
      // After a power cut: a long schedule that a later, shorter one had replaced does not come back once that
      // later one has ended (13:00 for two hours, 14:00 for half an hour, the power back at 14:45).
      preferences = Preferences{};
      { Rig r; two(r, 13, 0, 120, 14, 0, 30); }
      Rig r; r.controller.set_power_lost(true); r.run(7000);
      r.controller.minute_tick(3, 14, 45, 5000); r.run(5000);
      assert(!r.player.playing && !r.light.remote_values.is_on());
      // ... and at 14:10 it is the later one that is picked up.
      Rig s; s.controller.set_power_lost(true); s.run(7000);
      s.controller.minute_tick(3, 14, 10, 5000); s.run(12000);
      assert(s.player.playing && s.player.uri == "hatch-library:///b.wav" && s.controller.off_in_ms() <= 20 * MIN && s.controller.off_in_ms() > 19 * MIN);
    }
    {
      // Going back to what was on has been given up after two tries: the pick-up does not bring the same thing
      // back by another door.
      preferences = Preferences{};
      ResumeRecord note{}; RoutineResume routine{};
      { Rig r(&note, &routine); two(r, 19, 30, 120, 21, 30, 510); r.run(7000); r.light.remote_values = {true, 0, 0, 1, 0, 0.3f, 1}; r.run(1500); }
      assert(valid_resume(note));
      note.attempts = 2; note.check = resume_check(note);
      Rig r(&note, &routine); r.controller.set_orderly_restart(false); r.controller.set_power_lost(true);
      r.run(7000);
      r.controller.minute_tick(3, 22, 5, 5000); r.run(5000);
      assert(!r.player.playing);
    }
    {
      // "Bedtime now", then turned off by hand before its own minute: at its minute it starts after all. And the
      // mark of an early start does not outlive that minute.
      preferences = Preferences{};
      Rig r; two(r, 19, 30, 120, 21, 30, 510);
      r.controller.refresh_local_settings(4, 19 * 60 + 10);
      assert(r.controller.start_next_schedule()); r.run(5000);
      r.controller.stop(); r.run(3000);
      r.controller.refresh_local_settings(4, 19 * 60 + 30); r.controller.minute_tick(4, 19, 30, 6000); r.run(12000);
      assert(r.player.playing && r.player.uri == "hatch-library:///a.wav");
      r.controller.stop(); r.run(3000);
      r.controller.refresh_local_settings(5, 19 * 60 + 10);
      assert(r.controller.start_next_schedule()); r.run(5000);
      r.player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); r.light.remote_values.on = false;   // off from an app; no tick at 19:30 (say it was paused)
      r.run(25 * MIN);
      r.controller.refresh_local_settings(6, 19 * 60 + 30); r.controller.minute_tick(6, 19, 30, 6002); r.run(12000);
      assert(r.player.playing && r.player.uri == "hatch-library:///a.wav");                                // the next day's start is not skipped
      r.controller.stop(); r.run(3000);
      // A wake alarm is never what "bedtime now" starts.
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      RoutinePlan alarm{}; alarm.wake_alarm = 1;
      assert(r.controller.replace_routine(st.favorites, st.schedules, st.schedules.entries[1].slot, alarm));
      auto settings = r.controller.local_settings(); settings.alarms_enabled = 1; assert(r.controller.set_local_settings(settings));
      r.controller.refresh_local_settings(6, 20 * 60);
      assert(!r.controller.start_next_schedule() && !r.player.playing);
    }
    {
      // A wind-down as long as the schedule: the light is there at once, then goes down over all of it. A sunrise
      // comes first where both are asked for, and the wind-down gets what is left.
      preferences = Preferences{};
      Rig r; two(r, 19, 30, 30, 23, 0, 30);
      assert(r.controller.set_schedule_fades(0, 0, 60));
      r.controller.minute_tick(3, 19, 30, 7000); r.run(300);
      assert(r.light.current_values.on && !r.light.remote_values.is_on() && r.light.last_transition > 30 * MIN - 2000 && r.light.last_transition <= 30 * MIN && r.controller.off_in_ms() > 29 * MIN);
      r.controller.stop(); r.run(3000);
      assert(r.controller.set_schedule_fades(0, 20, 60));
      r.controller.minute_tick(4, 19, 30, 7001); r.run(2000);
      assert(r.light.remote_values.is_on() && r.light.last_transition == 20 * MIN);
      const int calls = r.light.calls;
      r.run(20 * MIN - 3000); assert(r.light.calls == calls);
      r.run(4000); assert(r.light.calls == calls + 1 && !r.light.remote_values.is_on() && r.light.last_transition > 10 * MIN - 4000 && r.light.last_transition <= 10 * MIN);
      // While it winds down the Hatch still counts as having something on: "15 more minutes" finds the light to bring back.
      assert(r.controller.more_time(15) && r.light.remote_values.is_on());
      r.controller.stop(); r.run(3000);
      // After that schedule's end, "more time" for something else leaves a light alone that a parent has dimmed.
      r.controller.minute_tick(5, 19, 30, 7002); r.run(31 * MIN);
      assert(!r.player.playing);
      assert(r.controller.set_favorite_timer(r.controller.schedule_store().entries[1].slot, 30) && r.controller.play(r.controller.schedule_store().entries[1].slot));
      r.run(3000);
      r.light.remote_values.brightness = 0.01f; const int dimmed = r.light.calls;
      assert(r.controller.more_time(15) && r.light.calls == dimmed && r.light.remote_values.brightness == 0.01f);
      // More time has a ceiling: an end is never put more than a day off.
      for (int i = 0; i < 5; i++) assert(r.controller.more_time(240));
      assert(!r.controller.more_time(240) && r.controller.off_in_ms() <= 24u * 60 * MIN);
      r.controller.stop(); r.run(3000);
      // A schedule keeps its slow light when its favourite moves to another slot, and when the older setter stores
      // it again, at the same time or another (the setter changes what it names; schedule_fade changes the fades).
      assert(r.controller.schedule_fade_in(0) == 20);
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      const int from = st.schedules.entries[0].slot, to = from == 5 ? 6 : 5;
      st.favorites.favorites[to] = st.favorites.favorites[from]; st.favorites.favorites[from] = Favorite{}; st.schedules.entries[0].slot = to;
      assert(r.controller.replace_stores(st.favorites, st.schedules) && r.controller.schedule_fade_in(0) == 20);
      const auto e = r.controller.schedule_store().entries[0];
      assert(r.controller.set_schedule(0, e.days, e.hour, e.minute, e.slot, e.minutes) && r.controller.schedule_fade_in(0) == 20);
      assert(r.controller.set_schedule(0, e.days, 20, 0, e.slot, e.minutes) && r.controller.schedule_fade_in(0) == 20);
      assert(r.controller.set_schedule_fades(0, 0, 0) && r.controller.schedule_fade_in(0) == 0 && r.controller.schedule_fade_out(0) == 0);
    }
    {
      // A schedule's sunrise also where its favourite has a plan; and a routine whose last step is a light keeps
      // running while that light winds down, and is not taken for quiet in its first seconds.
      preferences = Preferences{};
      Rig r;
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      ring::When w; w.days = 127; w.hour = 6; w.minute = 0; w.minutes = 30;
      assert(ring::schedule_put(st, -1, fav("Light", "", 0.2f), w) == ring::Result::OK);
      RoutinePlan plan{}; plan.child_lock = 1;
      assert(r.controller.replace_routine(st.favorites, st.schedules, st.schedules.entries[0].slot, plan));
      assert(r.controller.set_schedule_fades(0, 10, 5));
      r.controller.minute_tick(3, 6, 0, 8000); r.run(2000);
      assert(r.controller.routine_step() == 0 && r.light.last_transition == 10 * MIN && r.controller.get_child_lock());
      r.run(25 * MIN + 2000);
      assert(!r.light.remote_values.is_on() && r.light.last_transition > 5 * MIN - 5000);                 // winding down
      r.run(2 * MIN);
      assert(r.controller.routine_step() == 0 && r.controller.get_child_lock());                           // still its routine, lock and all
      r.run(4 * MIN);
      assert(r.controller.routine_step() == -1 && !r.controller.get_child_lock());                         // the schedule's end
      // Started by hand with the light switched off at once from an app: not "quiet" in the first seconds, then it is.
      assert(r.controller.play(r.controller.schedule_store().entries[0].slot)); r.run(500);
      r.light.remote_values.on = false;
      r.run(10000); assert(r.controller.routine_step() == 0);
      r.run(14000); assert(r.controller.routine_step() == -1);
    }
  }
  { // What Home Assistant's app tells the Hatch about an item it keeps: its name, and a length for one step.
    preferences = Preferences{};
    Rig r;
    // As the app writes a ring item with a card sound: the address, then the light and volume that are on.
    r.light.remote_values = {true, 1, 0, 0, 0, 0.3f, 1}; r.player.volume = 0.2f;
    assert(r.controller.configure_favorite(0, "hatch-library:///Downloaded/lullaby.mp3", true) && r.controller.capture(0));
    // ... and one without: a stored preset, which the app names by its place ("2").
    r.stock.state = "None"; r.text.state = "";
    assert(r.controller.store_preset(1, "2"));
    assert(r.controller.set_ring_count(2));
    // Names: kept with the favourite, a second time is no write, and what a name may not be.
    assert(r.controller.set_favorite_name(0, "Brahms Lullaby") && r.controller.set_favorite_name(1, "White light"));
    assert(std::string(r.controller.favorite_store().favorites[0].name) == "Brahms Lullaby");
    assert(std::string(r.controller.favorite_store().favorites[1].name) == "White light");
    const int saves = preferences.saves;
    assert(r.controller.set_favorite_name(0, "Brahms Lullaby") && preferences.saves == saves);
    assert(!r.controller.set_favorite_name(5, "Nothing there") && !r.controller.set_favorite_name(-1, "x") && !r.controller.set_favorite_name(10, "x"));
    assert(!r.controller.set_favorite_name(0, std::string(33, 'x')) && r.controller.set_favorite_name(0, std::string(32, 'x')));
    assert(!r.controller.set_favorite_name(0, "two\nlines") && r.controller.set_favorite_name(0, "Brahms Lullaby"));
    assert(r.controller.set_favorite_name(1, "") && r.controller.set_favorite_name(1, "White light"));
    // On the ring a tap still shows the place, for both kinds, whatever they are called.
    r.display.overlays.clear();
    assert(r.controller.play(0)); r.run(200);
    assert(r.display.overlays.back() == "  1 ");
    assert(r.controller.play(1)); r.run(200);
    assert(r.display.overlays.back() == "  2 ");
    // Without a ring size from an editor a stored preset shows its name, as before.
    assert(r.controller.set_ring_count(0));
    assert(r.controller.play(1)); r.run(200);
    assert(r.display.overlays.back() == "White light");
    assert(r.controller.set_ring_count(2));
    // A length of its own: counted on the Hatch from a start by hand, then everything off.
    assert(length_code(0) == 0 && length_code(-5) == 0 && length_minutes(length_code(1)) == 1 && length_minutes(length_code(95)) == 95 && length_minutes(length_code(120)) == 120);
    assert(length_minutes(length_code(124)) == 120 && length_minutes(length_code(125)) == 130 && length_minutes(length_code(510)) == 510 && length_minutes(length_code(1440)) == 1440 && length_minutes(length_code(5000)) == 1440);
    assert(r.controller.set_favorite_timer(0, 2) && r.controller.favorite_store().favorites[0].reserved == 2);
    const int before = preferences.saves;
    assert(r.controller.set_favorite_timer(0, 2) && preferences.saves == before);              // the same again: nothing written
    r.light.remote_values.on = false;
    assert(r.controller.play(0));
    r.run(3000);
    assert(r.controller.routine_step() == -1 && r.player.playing && r.player.uri == "hatch-library:///Downloaded/lullaby.mp3" && r.light.remote_values.is_on());
    assert(r.controller.off_in_ms() > 115000 && r.controller.off_in_ms() <= 120000);
    r.run(112000);
    assert(r.player.playing && r.light.remote_values.is_on());
    r.run(9000);
    assert(!r.player.playing && !r.light.remote_values.is_on() && r.controller.off_in_ms() == 0);
    // A stored preset takes one as well (the item with a length in the house is one of those).
    assert(r.controller.set_favorite_timer(1, 1));
    assert(r.controller.play(1));
    r.run(2000);
    assert(r.light.remote_values.is_on() && r.controller.off_in_ms() > 50000);
    // Another favourite is another length: the one that is on counts, and one without a length stays on.
    assert(r.controller.set_favorite_timer(0, 0) && r.controller.favorite_store().favorites[0].reserved == 0);
    assert(r.controller.play(0));
    r.run(130000);
    assert(r.controller.off_in_ms() == 0 && r.player.playing && r.light.remote_values.is_on());
    // A schedule that starts the favourite goes by the schedule's own length, not the favourite's.
    assert(r.controller.set_favorite_timer(0, 1));
    r.controller.stop(); r.run(3000);
    assert(!r.light.remote_values.is_on());
    assert(r.controller.set_schedule(0, 127, 6, 0, 0, 3));
    r.controller.minute_tick(3, 6, 0);
    r.run(70000);
    assert(r.light.remote_values.is_on() && r.controller.off_in_ms() > 100000);            // the favourite's minute has passed
    r.run(115000);
    assert(!r.light.remote_values.is_on());
    // ... and a schedule without a length goes by the favourite's own (the schedule's length is used whenever it
    // has one).
    assert(r.controller.set_schedule(0, 127, 7, 0, 0, 0));
    r.controller.minute_tick(3, 7, 0);
    r.run(30000);
    assert(r.light.remote_values.is_on() && r.controller.off_in_ms() > 25000 && r.controller.off_in_ms() <= 30000);
    r.run(40000);
    assert(!r.light.remote_values.is_on());
    r.controller.stop(); r.run(3000);
    assert(r.controller.clear_schedule(0));
    // After a restart it is still there (it is kept in flash with the favourite), and it moves with the favourite.
    {
      Rig again;
      assert(again.controller.favorite_store().favorites[0].reserved == 1 && again.controller.favorite_store().favorites[1].reserved == 1);
      ring::Stores st{again.controller.favorite_store(), again.controller.schedule_store()};
      assert(again.controller.set_favorite_timer(1, 45));
      st = ring::Stores{again.controller.favorite_store(), again.controller.schedule_store()};
      assert(ring::ring_move(st, 1, 0) == ring::Result::OK && again.controller.replace_stores(st.favorites, st.schedules));
      assert(again.controller.favorite_store().favorites[0].reserved == 45 && std::string(again.controller.favorite_store().favorites[0].name) == "White light");
      assert(ring::ring_move(st, 0, 1) == ring::Result::OK && again.controller.replace_stores(st.favorites, st.schedules));
    }
    // What cannot take one: an empty slot, a length out of range, a favourite with a plan from the Hatch's page.
    assert(!r.controller.set_favorite_timer(5, 10) && !r.controller.set_favorite_timer(0, -1) && !r.controller.set_favorite_timer(0, 1441) && r.controller.set_favorite_timer(0, 1440));
    ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
    RoutinePlan steps{}, plan{};
    steps.first = {60, StepEnd::TIMER};
    steps.extra_count = 1;
    steps.extra[0].light_on = 1; steps.extra[0].rgbw[1] = 255;
    assert(r.controller.replace_routine(st.favorites, st.schedules, 0, steps));
    assert(!r.controller.set_favorite_timer(0, 30));
    assert(r.controller.load_routine(r.controller.favorite_store().favorites[0], plan) && plan.extra_count == 1 && plan.first.seconds == 60);
    // ... and while it has a plan, the plan is what counts when it is played.
    assert(r.controller.play(0));
    r.run(2000);
    assert(r.controller.routine_step() == 0 && r.controller.off_in_ms() == 0);
    // Given a new sound it is a new favourite: no plan, and neither the name nor the length of the one before
    // (an editor says both again). It takes a name and a length like any other.
    assert(r.controller.set_favorite_name(1, "White light") && r.controller.set_favorite_timer(1, 30));
    assert(r.controller.configure_favorite(0, "hatch-library:///Downloaded/lullaby.mp3", true) && r.controller.capture(0));
    assert(!r.controller.load_routine(r.controller.favorite_store().favorites[0], plan));
    assert(r.controller.favorite_store().favorites[0].name[0] == 0 && r.controller.favorite_store().favorites[0].reserved == 0);
    assert(r.controller.configure_favorite(1, "hatch-library:///Downloaded/other.mp3", true));
    assert(r.controller.favorite_store().favorites[1].name[0] == 0 && r.controller.favorite_store().favorites[1].reserved == 0);
    assert(r.controller.set_favorite_name(0, "Brahms Lullaby") && r.controller.set_favorite_timer(0, 95) && r.controller.favorite_store().favorites[0].reserved == 95);
    r.light.remote_values = {true, 1, 0, 0, 0, 0.3f, 1};
    // A preset stored anew starts without one.
    r.stock.state = "None"; r.text.state = "";
    assert(r.controller.store_preset(1, "2") && r.controller.favorite_store().favorites[1].reserved == 0);
  }
  return 0;
}
