// A schedule's run through what happens to it in a house: a restart in the first seconds of its start (a card sound
// and a web sound; a crash and an update), a power cut after it was turned off by hand, a brightness button in its
// slow light, a sound started over it from an app, its alarm snoozed across a restart before the clock is set again,
// and its own record stored again while it runs. And the revision of what is kept: every write moves it, and a
// restart never gives a number again.
#include "hatch_plus.h"
#include "ring_model.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>
using namespace esphome;
using namespace esphome::hatch_plus;
static const uint32_t MIN = 60000;
// The memory a restart keeps (not a power cut).
static ResumeRecord note;
static RoutineResume routine_note;
static MinuteMark minute_mark;
static NoteTime note_time;
static ScheduleNote schedule_note;
static DecisionNote decision_note;
static RunNote run_note;
static void forget_notes() {
  std::memset(&note, 0, sizeof(note)); std::memset(&routine_note, 0, sizeof(routine_note));
  std::memset(&minute_mark, 0, sizeof(minute_mark)); std::memset(&note_time, 0, sizeof(note_time));
  std::memset(&schedule_note, 0, sizeof(schedule_note)); std::memset(&decision_note, 0, sizeof(decision_note));
  std::memset(&run_note, 0, sizeof(run_note));
}
// The system clock: `wall_base` 0 reads 1970; `wall_behind` is how far it reads behind the time (a clock that came
// through a restart and has not been set again).
static uint64_t wall_base = 0;
static uint32_t wall_behind = 0;
static const char *CARD = "hatch-library:///wake.wav", *WEB = "https://radio.example/stream.mp3";
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock;
  text::Text text;
  hatch_display::HatchDisplay display;
  hatch_night_light::HatchNightLight effects;
  HatchPlus controller;
  explicit Rig(bool orderly = false, bool power_lost = false) {
    controller.set_resume_store(&note); controller.set_routine_resume_store(&routine_note);
    controller.set_minute_mark_store(&minute_mark);
    controller.set_note_time_store(&note_time); controller.set_schedule_note_store(&schedule_note);
    controller.set_decision_store(&decision_note); controller.set_run_note_store(&run_note);
    controller.set_wall_clock([]() { return wall_base != 0 ? wall_base + clock_ms - wall_behind : 0; });
    controller.set_orderly_restart(orderly); controller.set_power_lost(power_lost);
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    controller.set_night_light(&effects);
    controller.set_stock_interaction(true);
    controller.set_resume_uri([this]() { return player.playing ? player.uri : std::string(); });
    controller.add_button("touch", "next", "stop");
    controller.add_button("brightness_up", "brightness_up", "none");
    controller.setup();
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 20) { clock_ms += 20; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  void tick(int h, int m, uint32_t date = 100) { controller.minute_tick(2, h, m, 2026u * 512u + date); }
  void tap(const char *name) { controller.button_event(name, true); run(60); controller.button_event(name, false); run(100); }
  // What was decided since the last look, the words only.
  std::vector<std::string> said() {
    std::vector<std::string> out;
    std::string line;
    while (controller.next_schedule_decision(line)) out.push_back(line.substr(line.rfind(' ') + 1));
    return out;
  }
};
static Favorite fav(const char *uri = CARD, float brightness = 0.3f) {
  FavoriteSpec s;
  s.light_on = true; s.rgbw[0] = 40; s.rgbw[1] = 200; s.rgbw[2] = 255; s.rgbw[3] = 0;
  s.brightness = brightness; s.volume = 0.5f; s.uri = uri; s.name = "Wake";
  Favorite f{};
  assert(favorite_from_spec(s, f));
  return f;
}
// One schedule in entry 0, every day at `hour`:00, `minutes` long; with `plan`, its favourite gets that plan.
static void schedule(Rig &r, int hour, int minutes, const Favorite &f, const RoutinePlan *plan = nullptr) {
  ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
  ring::When w; w.days = 127; w.hour = hour; w.minute = 0; w.minutes = minutes;
  assert(ring::schedule_put(st, -1, f, w) == ring::Result::OK);
  const int slot = st.schedules.entries[0].slot;
  if (plan != nullptr) assert(r.controller.replace_routine(st.favorites, st.schedules, slot, *plan));
  else assert(r.controller.replace_stores(st.favorites, st.schedules));
}
static void fresh(uint32_t at) { preferences = Preferences{}; clock_ms = at; forget_notes(); wall_base = 0; wall_behind = 0; }
static bool has(const std::vector<std::string> &lines, const char *word) {
  for (const auto &line : lines) if (line == word) return true;
  return false;
}

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  {  // A restart in the first seconds after a schedule's start. The minute counts as looked at from its tick, and
     // the note of what is on names the sound only from the first once-a-second note after the player plays it (a
     // web sound never): a restart in between found the light without the sound, or nothing. The schedule is begun
     // again, whole.
    for (const char *uri : {CARD, WEB}) {
      for (uint32_t after : {20u, 300u, 700u, 1100u, 2500u}) {
        for (bool orderly : {false, true}) {
          fresh(50000 + after);
          {
            Rig r; schedule(r, 19, 30, fav(uri));
            r.run(7000); r.tick(18, 59); r.run(MIN); r.tick(19, 0); r.run(after);
            if (orderly) r.controller.on_shutdown();   // an update, the Restart button
          }
          if (orderly) forget_notes();                 // the new program finds its memory elsewhere: flash counts
          clock_ms += 4000;
          Rig r(orderly);
          r.run(6200 + 3000);
          assert(r.player.playing && r.player.uri == uri && r.light.remote_values.on);
          assert(r.light.remote_values.brightness == fav().brightness && r.player.starts == 1);
          const uint32_t left = r.controller.off_in_ms();
          assert(left > 29 * MIN && left <= 30 * MIN);
          // It is that run still: nothing is told as stopped, and its own end is told once.
          assert(!has(r.said(), "stopped"));
          r.run(left + 5000);
          assert(!r.player.playing && !r.light.remote_values.on);
          const auto lines = r.said();
          assert(lines.size() == 1 && lines[0] == "ended");
        }
      }
    }
    // Once the start is whole a restart goes back to what was on, as ever: nothing is begun again.
    fresh(50000);
    {
      Rig r; schedule(r, 19, 30, fav(CARD));
      r.run(7000); r.tick(19, 0); r.run(5000);
      assert(valid_run_note(run_note) && run_note.spare == 0 && valid_resume(note) && note.playing == 1);
    }
    // A start that is itself what makes the Hatch restart is begun again twice, and then left be.
    fresh(50000);
    {
      Rig r; schedule(r, 19, 30, fav(WEB));
      r.run(7000); r.tick(19, 0); r.run(100);
    }
    for (int start = 1; start <= 3; start++) {
      clock_ms += 4000;
      Rig r;
      r.run(6100);
      assert(r.player.playing == (start <= 2));
    }
    std::printf("a restart in a start: ok\n");
  }
  {  // Turned off by hand, then a power cut inside its length: it stays off. Left alone, the cut picks it up.
    for (bool stopped : {true, false}) {
      fresh(70000);
      {
        Rig r; schedule(r, 19, 120, fav());
        r.run(7000); r.tick(19, 0); r.run(40 * MIN);
        assert(r.player.playing);
        if (stopped) { r.controller.stop(); r.run(3000); }
      }
      forget_notes();          // the cut: only flash is left
      clock_ms += 30 * MIN;
      Rig r(false, true);
      r.run(7000); r.tick(20, 10); r.run(3000);
      assert(r.player.playing == !stopped && r.light.remote_values.on == !stopped);
      if (!stopped) assert(r.controller.off_in_ms() > 49 * MIN && r.controller.off_in_ms() <= 50 * MIN);
    }
    std::printf("a power cut after a stop: ok\n");
  }
  {  // A brightness button during a plain slow light: one step from what is seen, not from where the fade ends.
    fresh(90000);
    Rig r; schedule(r, 6, 60, fav(CARD, 0.8f));
    assert(r.controller.set_schedule_fades(0, 20, 0));
    r.run(7000); r.tick(6, 0); r.run(5 * MIN);
    assert(r.light.remote_values.brightness == 0.8f);   // the light reads as where its fade ends
    r.tap("brightness_up");
    const float after = r.light.remote_values.brightness;
    assert(after > 0.02f && after < 0.6f);
    r.tap("brightness_up");
    assert(r.light.remote_values.brightness > after && r.light.remote_values.brightness < after + 0.02f);
    std::printf("a button in a slow light: ok\n");
  }
  {  // A sound started from an app while a schedule runs: the run is over (told as stopped), with its end.
    fresh(110000);
    Rig r; schedule(r, 20, 60, fav());
    assert(r.controller.set_schedule_fades(0, 0, 5));
    r.run(7000); r.tick(20, 0); r.run(50 * MIN);
    assert(r.controller.off_in_ms() > 0 && has(r.said(), "started"));
    assert(r.controller.play_sound("hatch-library:///rain.wav", 0.3f, true));
    r.run(3000);
    assert(r.controller.off_in_ms() == 0 && has(r.said(), "stopped"));
    r.run(15 * MIN);
    assert(r.player.playing && r.player.uri == "hatch-library:///rain.wav" && r.light.remote_values.on);
    // Stopping the sound of a run leaves its light, which still goes off at the schedule's end.
    fresh(110000);
    Rig s; schedule(s, 20, 60, fav());
    s.run(7000); s.tick(20, 0); s.run(50 * MIN);
    s.controller.stop_sound(); s.run(3000);
    assert(!s.player.playing && s.light.remote_values.on && s.controller.off_in_ms() > 9 * MIN);
    s.run(11 * MIN);
    assert(!s.light.remote_values.on);
    std::printf("a sound by hand: ok\n");
  }
  {  // A snoozed alarm kept through a restart, and a system clock that reads twenty minutes behind until it is set
     // again: the alarm is not judged by that clock. It comes back when it was due.
    fresh(130000);
    RoutinePlan plan{};
    plan.wake_alarm = 1; plan.snooze_minutes = 9; plan.first.tap = StepTap::SNOOZE;
    uint32_t snoozed_at = 0;
    wall_base = 1800000000000ULL;
    {
      Rig r; schedule(r, 6, 30, fav(), &plan);
      r.controller.mark_clock_set();
      r.run(7000); r.tick(6, 0); r.run(MIN);
      r.tap("touch"); snoozed_at = clock_ms; r.run(2 * MIN);
      assert(valid_schedule_note(schedule_note) && schedule_note_snooze_wall(schedule_note) != 0);
    }
    clock_ms += 4000;
    wall_behind = 20 * MIN;
    Rig r;
    r.run(30000);
    wall_behind = 0;
    r.controller.mark_clock_set();
    r.run(snoozed_at + 9 * MIN - clock_ms - 3000);
    assert(!r.player.playing);
    r.run(8000);
    assert(r.player.playing && r.controller.snooze_minutes() == 9);
    std::printf("a snooze and a clock not yet set: ok\n");
  }
  {  // The schedule that is running is stored again (the page's editor, an app): its run goes on by the plan it
     // started with, to its own end, with its wind-down. What the edit changed counts from its next start.
    fresh(150000);
    RoutinePlan plan{};
    plan.child_lock = 1;
    Rig r; schedule(r, 19, 60, fav(), &plan);
    assert(r.controller.set_schedule_fades(0, 0, 10));
    r.run(7000); r.tick(19, 0); r.run(20 * MIN);
    assert(r.controller.routine_step() == 0 && r.controller.get_child_lock() && r.player.uri == CARD);
    const uint32_t due = clock_ms + r.controller.off_in_ms();
    {
      // Another sound, another light, another length, other options; the same days and time.
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      ring::When w; w.days = 127; w.hour = 19; w.minute = 0; w.minutes = 90;
      int entry = -1;
      assert(ring::schedule_put(st, 0, fav("hatch-library:///other.wav", 0.6f), w, &entry) == ring::Result::OK && entry == 0);
      st.schedules.entries[0].fade_out = 3;
      st.schedules.entries[0].sound_in = 2;
      assert(r.controller.replace_routine(st.favorites, st.schedules, st.schedules.entries[0].slot, plan));
    }
    r.run(2000);
    assert(r.controller.routine_step() == 0 && r.controller.get_child_lock());
    assert(r.player.playing && r.player.uri == CARD && r.light.remote_values.brightness == 0.3f);
    assert(clock_ms + r.controller.off_in_ms() == due && r.said().size() == 1);   // "started", and nothing since
    // The wind-down it started with (ten minutes before its end), and its end.
    r.run(due - clock_ms - 11 * MIN);
    assert(r.light.remote_values.on);
    r.run(2 * MIN);
    assert(!r.light.remote_values.on && r.player.playing);
    r.run(9 * MIN + 5000);
    assert(!r.player.playing && r.controller.routine_step() == -1 && !r.controller.get_child_lock());
    assert(r.said() == std::vector<std::string>{"ended"});
    // The next evening: as it was stored.
    r.tick(19, 0, 101); r.run(3000);
    assert(r.player.uri == "hatch-library:///other.wav" && r.light.remote_values.brightness == 0.6f);
    assert(r.controller.off_in_ms() > 89 * MIN);
    // A time edit of the schedule that is on leaves the run alone as well.
    {
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      ring::When w; w.days = 127; w.hour = 21; w.minute = 15; w.minutes = 90;
      assert(ring::schedule_put(st, 0, fav("hatch-library:///other.wav", 0.6f), w) == ring::Result::OK);
      assert(r.controller.replace_routine(st.favorites, st.schedules, st.schedules.entries[0].slot, plan));
    }
    r.run(2000);
    assert(r.controller.routine_step() == 0 && r.player.playing && r.controller.off_in_ms() > 88 * MIN);
    // Taken out altogether, its routine is over (its light and sound stay until they are turned off).
    {
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      assert(ring::schedule_remove(st, 0) == ring::Result::OK && r.controller.replace_stores(st.favorites, st.schedules));
    }
    assert(r.controller.routine_step() == -1);
    std::printf("an edit of the schedule that is on: ok\n");
  }
  {  // The revision: every write of the ring, the schedules or their options moves it, whoever made it; what
     // changes nothing does not; a restart never gives a number again.
    fresh(170000);
    std::set<uint32_t> seen;
    uint32_t last = 0;
    {
      Rig r;
      assert(preferences.saves == 0);                       // a Hatch nobody reads writes nothing for it
      const auto moved = [&]() {
        const uint32_t now = r.controller.stores_revision();
        const bool changed = now != last && seen.count(now) == 0 && now != 0;
        last = now;
        seen.insert(now);
        return changed;
      };
      assert(moved() && !moved());
      schedule(r, 6, 30, fav());                            // the page's editor, an app's request
      assert(moved());
      assert(r.controller.set_schedule(0, 127, 6, 0, r.controller.schedule_store().entries[0].slot, 20) && moved());   // the older actions
      assert(r.controller.set_schedule_fades(0, 5, 5) && moved());
      assert(r.controller.set_schedule_fades(0, 5, 5) && !moved());                                                      // as it is: no write
      assert(r.controller.set_schedule_skip(0, 1) && moved());                                                           // a skip asked for
      assert(r.controller.set_schedule_options(0, 0, true) && moved());
      assert(r.controller.set_favorite_name(0, "x") == false && !moved());                                               // refused: nothing
      r.run(7000);
      r.tick(6, 0); r.run(1000);
      assert(!r.player.playing && r.controller.schedule_store().entries[0].skip == 0 && moved());                        // a skip used up
      r.tick(6, 0, 101); r.run(1000);
      assert(r.player.playing && r.controller.schedule_store().entries[0].paused == 1 && moved());                       // "once" pausing itself
      assert(r.controller.set_schedule_paused(0, false) && moved());
      assert(r.controller.set_ring_count(1) && moved());
      assert(r.controller.configure_favorite(0, CARD, true) && moved());                                                 // a favourite stored
      assert(r.controller.set_favorite_name(0, "Rain") && moved() && r.controller.set_favorite_timer(0, 30) && moved());
      assert(r.controller.play(0) && !moved());                                                                          // starting one is no write of them
      r.run(5000);
      assert(!moved());
      assert(r.controller.erase(0) && moved() && r.controller.clear_schedule(0) && moved());
    }
    for (int start = 0; start < 3; start++) {
      Rig r;
      const uint32_t now = r.controller.stores_revision();
      assert(seen.count(now) == 0 && now > last);
      seen.insert(now);
      last = now;
      schedule(r, 6, 30, fav());
      assert(r.controller.stores_revision() != now && seen.count(r.controller.stores_revision()) == 0);
      seen.insert(last = r.controller.stores_revision());
    }
    std::printf("the revision: ok\n");
  }
  {  // How late a schedule may start, through the controller. The night's restart with the network down: no clock
     // until 07:40. The wake of 06:00 (two hours) is told as missed and does not start; the next morning it does.
    fresh(900000);
    {
      Rig r; schedule(r, 6, 120, fav());
      r.run(7000); r.controller.mark_clock_set(); r.tick(2, 1); r.run(MIN); r.tick(2, 2); r.run(1000);
    }
    clock_ms += 4000;
    {
      Rig r;
      r.run(7000);
      r.tick(7, 40); r.run(3000);
      assert(!r.player.playing && !r.light.remote_values.on && r.controller.off_in_ms() == 0);
      assert(r.said() == std::vector<std::string>{"missed"});
      r.tick(6, 0, 101); r.run(3000);
      assert(r.player.playing && r.light.remote_values.on && has(r.said(), "started"));
    }
    // Twenty minutes late it starts, for the time it has left; but not over a favourite a person started meanwhile.
    for (const bool by_hand : {false, true}) {
      fresh(1000000);
      {
        Rig r; schedule(r, 6, 120, fav());
        ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
        assert(ring::ring_put(st, 0, fav("hatch-library:///ocean.wav")) == ring::Result::OK && r.controller.replace_stores(st.favorites, st.schedules));
        r.run(7000); r.tick(5, 49); r.run(MIN); r.tick(5, 50); r.run(1000);
      }
      clock_ms += 4000;
      Rig r;
      r.run(7000);
      if (by_hand) { assert(r.controller.play(0)); r.run(3000); assert(r.player.uri == "hatch-library:///ocean.wav"); }
      r.tick(6, 20); r.run(3000);
      if (by_hand) {
        assert(r.player.playing && r.player.uri == "hatch-library:///ocean.wav" && r.said() == std::vector<std::string>{"missed"});
      } else {
        assert(r.player.playing && r.player.uri == CARD && has(r.said(), "started"));
        assert(r.controller.off_in_ms() > 99 * MIN && r.controller.off_in_ms() <= 100 * MIN);
      }
    }
    std::printf("how late a schedule may start: ok\n");
  }
  {  // The night summer time ends, and a restart over the change, with the zone known to the Hatch (02:00 at UTC-5
     // becomes 01:00 at UTC-6, at 07:00 UTC): the mark is 01:50 before the change, the Hatch is back at 02:05 after
     // it. The schedule of 02:00 is five minutes late, not sixty-five.
    fresh(1100000);
    const uint64_t day = (1800000000000ULL / 86400000ULL + 1) * 86400000ULL, change = day + 7 * 60 * MIN;
    const auto zone = [change](uint64_t wall) {
      const int utc = static_cast<int>((wall / 60000u) % 1440u);
      return (utc - (wall < change ? 300 : 360) + 1440) % 1440;
    };
    {
      Rig r; schedule(r, 2, 30, fav());
      r.controller.set_local_minute_at(zone);
      wall_base = day + (6 * 60 + 50) * MIN - clock_ms - 7000;      // 01:50 local when the tick comes
      r.run(7000); r.controller.mark_clock_set(); r.tick(1, 50); r.run(1000);
      assert(minute_mark.reserved == utc_offset_code(day + 600 * MIN, 300));
    }
    clock_ms += 4000;
    Rig r;
    r.controller.set_local_minute_at(zone);
    wall_base = day + (8 * 60 + 5) * MIN - clock_ms - 7000;         // 02:05 local, after the change
    r.run(7000); r.controller.mark_clock_set();
    r.tick(2, 5); r.run(3000);
    assert(r.player.playing && has(r.said(), "started"));
    assert(r.controller.off_in_ms() > 24 * MIN && r.controller.off_in_ms() <= 25 * MIN);
    std::printf("a restart over the end of summer time: ok\n");
  }
  {  // A schedule's light switched off from an app in the first seconds of its start (the controller is not told),
     // then a restart: the schedule is not begun again, whole, over that. The sound comes back, the light stays off.
    fresh(1200000);
    {
      Rig r; schedule(r, 19, 30, fav(WEB));
      r.run(7000); r.tick(18, 59); r.run(MIN); r.tick(19, 0); r.run(5000);
      assert(r.controller.scheduler().start_pending());             // a web sound: the start stays open for a minute
      r.light.turn_off().set_transition_length(300).perform();
      r.run(3000);
      assert(!r.controller.scheduler().start_pending() && run_note.spare == 0);
    }
    clock_ms += 4000;
    {
      Rig r;
      r.run(6200 + 3000);
      assert(r.player.starts == 0);                                  // not begun again (a web sound is not gone back to)
    }
    // A button at the Hatch in those seconds is a hand too.
    fresh(1300000);
    {
      Rig r; schedule(r, 19, 30, fav(WEB));
      r.run(7000); r.tick(18, 59); r.run(MIN); r.tick(19, 0); r.run(1000);
      assert(r.controller.scheduler().start_pending());
      r.tap("brightness_up");
      assert(!r.controller.scheduler().start_pending());
    }
    // One that runs once has paused itself at its start. A restart in those seconds begins that same start again;
    // it stays paused, and does not start the next day.
    fresh(1400000);
    {
      Rig r; schedule(r, 19, 30, fav());
      assert(r.controller.set_schedule_options(0, 0, true));
      r.run(7000); r.tick(18, 59); r.run(MIN); r.tick(19, 0); r.run(300);
      assert(r.controller.schedule_store().entries[0].paused == 1 && r.controller.schedule_store().entries[0].once == 0);
    }
    clock_ms += 4000;
    {
      Rig r;
      r.run(6200 + 3000);
      assert(r.player.playing && r.player.starts == 1 && r.controller.schedule_store().entries[0].paused == 1);
      r.run(31 * MIN);
      assert(!r.player.playing);
      r.tick(19, 0, 101); r.run(3000);
      assert(!r.player.playing && r.player.starts == 1);
    }
    std::printf("a hand in a start, and once: ok\n");
  }
  {  // What is kept for a power cut about a run's end is written when no sound is fading: the write holds the loop.
    fresh(1500000);
    Rig r; schedule(r, 19, 120, fav());
    r.run(7000); r.tick(19, 0); r.run(10 * MIN);
    assert(r.player.playing);
    const auto on_disk = []() { return preferences.disk.count(CUT_NOTE_KEY) != 0; };
    assert(!on_disk());
    r.controller.stop();
    bool faded = false;
    for (int i = 0; i < 400 && !on_disk(); i++) {
      r.run(20);
      if (r.player.playing) assert(!on_disk());                      // never while the sound is still on its way out
      else faded = true;
    }
    assert(faded && on_disk());
    // An orderly restart in the middle of the fade does not lose it.
    fresh(1600000);
    Rig u; schedule(u, 19, 120, fav());
    u.run(7000); u.tick(19, 0); u.run(10 * MIN);
    u.controller.stop(); u.run(60);
    assert(u.player.playing && !on_disk());
    u.controller.on_shutdown();
    assert(on_disk());
    std::printf("the cut note waits for the fade: ok\n");
  }
  {  // A plan whose last step stays on, with only a sound, and the sound goes quiet by itself (a web sound that broke
     // off): that is the run's own end, and a power cut afterwards picks the schedule up. With a light of its own
     // that somebody turned off with the sound, it was a hand, and the cut leaves it off.
    for (const bool with_light : {false, true}) {
      fresh(1700000);
      {
        Rig r;
        FavoriteSpec s;
        s.light_on = with_light; s.rgbw[0] = 255; s.rgbw[3] = 0; s.brightness = 0.3f; s.volume = 0.4f; s.uri = CARD; s.name = "Night";
        Favorite f{};
        assert(favorite_from_spec(s, f));
        RoutinePlan plan{};
        plan.child_lock = 1;
        schedule(r, 19, 120, f, &plan);
        r.run(7000); r.tick(19, 0); r.run(2 * MIN);
        assert(r.player.playing && r.controller.routine_step() == 0);
        r.said();
        // Stopped at the player (not through the controller), the light too where there is one.
        r.player.playing = false; r.player.uri.clear(); r.player.state = media_player::MEDIA_PLAYER_STATE_IDLE;
        if (with_light) r.light.turn_off().set_transition_length(300).perform();
        r.run(3 * MIN);
        assert(r.controller.routine_step() == -1);
        assert(r.said() == std::vector<std::string>{with_light ? "stopped" : "ended"});
        assert((preferences.disk.count(CUT_NOTE_KEY) != 0) == with_light);
      }
      forget_notes();
      clock_ms += 30000;
      Rig r(false, true);
      r.run(7000); r.tick(19, 20); r.run(3000);
      assert(r.player.playing == !with_light);
    }
    std::printf("quiet by itself, or by a hand: ok\n");
  }
  std::printf("run through: ok\n");
  return 0;
}
