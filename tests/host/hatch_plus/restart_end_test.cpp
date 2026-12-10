// A restart (an update, the Restart button) in the middle of a schedule with a length: the light and the sound come
// back, and so does the end. Found missing on hardware on 2026-11-22 with an evening lullaby (18:40, 95 minutes).
#include "hatch_plus.h"
#include "ring_model.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace esphome;
using namespace esphome::hatch_plus;
static const uint32_t MIN = 60000;
// The wall clock: runs with the millisecond clock of the test, through restarts too; `wall_known` false reads 1970.
// `wall_behind`: what the system clock reads before it has been set after a restart, a time from before it.
static bool wall_known = true;
static uint32_t wall_behind = 0;
static uint64_t wall() { return wall_known ? 1795000000000ULL + clock_ms - wall_behind : 5000; }
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  Rig(ResumeRecord *resume, RoutineResume *routine, MinuteMark *mark, NoteTime *noted, bool orderly) {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    controller.set_stock_interaction(true);
    controller.set_resume_uri([this]() { return player.playing ? player.uri : std::string(); });
    controller.set_resume_store(resume); controller.set_routine_resume_store(routine);
    controller.set_minute_mark_store(mark);
    controller.set_note_time_store(noted);
    controller.set_wall_clock([]() { return wall(); });
    controller.set_orderly_restart(orderly);
    controller.setup();
  }
  // The clock is set (a time source's sync) as soon as the wall clock reads the right time.
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { clock_ms += 10; if (wall_known && wall_behind == 0 && !controller.clock_set()) controller.mark_clock_set(); if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
};
static Favorite fav(const char *name, const char *uri, float volume) {
  FavoriteSpec s;
  s.light_on = true; s.rgbw[0] = 255; s.brightness = 0.04f; s.volume = volume; s.uri = uri; s.name = name;
  Favorite f{};
  assert(favorite_from_spec(s, f));
  return f;
}
// minute of the day -> tick; day 1 (Sunday), date 7000
static void tick(Rig &r, int m) { r.controller.minute_tick(1, m / 60, m % 60, 7000); }
struct Case {
  const char *what;
  bool plan;                 // the favourite has a plan record (made on the Hatch's page), its first step timed
  bool keep_memory;          // the memory a restart keeps came through (the Restart button) or not (an update)
  uint32_t hold_ms;          // how long the update held the Hatch before it restarted
  int wall_after_ms;         // when the wall clock is known after the start: 0 at once, -1 never
  bool expect_on_time;
  bool note_without_time = false;   // the note was written by a build without NoteTime (the update from -8)
  bool no_mark = false;             // and no minute mark either
};
static void scenario(const Case &c) {
  preferences = Preferences{}; clock_ms += 100000; wall_known = true;
  ResumeRecord note{}; RoutineResume routine{}; MinuteMark mark{}; NoteTime noted{};
  const int start = 18 * 60 + 40;
  uint32_t due = 0;          // the end, on the millisecond clock of the test
  uint32_t minute0 = 0;      // when the minute `start` began, on that clock: the wall clock's minutes are counted from it
  {
    Rig r(&note, &routine, &mark, &noted, true);
    ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
    ring::When w; w.days = 127; w.hour = 18; w.minute = 40; w.minutes = 95;
    assert(ring::schedule_put(st, -1, fav("Lullaby", "hatch-library:///lullaby.wav", 0.16f), w) == ring::Result::OK);
    assert(r.controller.replace_stores(st.favorites, st.schedules));
    if (c.plan) {
      RoutinePlan p{}; p.child_lock = 1; p.first = {95 * 60, StepEnd::TIMER};
      ring::Stores st2{r.controller.favorite_store(), r.controller.schedule_store()};
      assert(r.controller.replace_routine(st2.favorites, st2.schedules, st2.schedules.entries[0].slot, p));
    }
    r.run(7000);
    for (int m = start - 2; m <= start + 30; m++) { if (m == start) minute0 = clock_ms; tick(r, m); r.run(MIN); }
    assert(r.player.playing && r.light.remote_values.is_on());
    const uint32_t left = r.controller.off_in_ms();
    assert(left > 63 * MIN && left <= 64 * MIN);
    due = clock_ms + left;
    // The update: the loop is held (no note is written meanwhile), then the orderly restart.
    clock_ms += c.hold_ms;
    r.controller.on_shutdown();
  }
  if (c.note_without_time) { preferences.disk.erase(NOTE_TIME_CARRY_KEY); std::memset(&noted, 0, sizeof(noted)); }
  if (c.no_mark) { preferences.disk.erase(MINUTE_CARRY_KEY); std::memset(&mark, 0, sizeof(mark)); }
  if (!c.keep_memory) {
    std::memset(&note, 0xA5, sizeof(note)); std::memset(&routine, 0xA5, sizeof(routine));
    std::memset(&mark, 0xA5, sizeof(mark)); std::memset(&noted, 0xA5, sizeof(noted));
  }
  clock_ms += 4000;          // the start itself
  wall_known = c.wall_after_ms == 0;
  Rig r(&note, &routine, &mark, &noted, true);
  r.player.volume = 0.16f;
  const uint32_t boot = clock_ms;
  // From here the minute ticks come when the clock reaches a new minute, as on the Hatch.
  int m = start + static_cast<int>((clock_ms - minute0) / MIN) + 1;
  const auto step = [&]() {
    if (c.wall_after_ms > 0 && clock_ms - boot >= static_cast<uint32_t>(c.wall_after_ms)) wall_known = true;
    r.run(100);
    if (clock_ms - minute0 >= static_cast<uint32_t>(m - start) * MIN) tick(r, m++);
  };
  while (clock_ms - boot < 3 * MIN) step();
  assert(r.player.playing && r.light.remote_values.is_on());
  if (c.plan) assert(r.controller.routine_step() == 0);
  const int32_t late = static_cast<int32_t>(clock_ms + r.controller.off_in_ms() - due);
  std::printf("%-44s the end is now %+d s from where it was due\n", c.what, late / 1000);
  // By the minute mark: never early, at most a minute late.
  const bool by_mark = c.note_without_time || c.wall_after_ms < 0;
  if (c.expect_on_time) assert(by_mark ? late >= -1000 && late <= 61000 : late >= -2000 && late <= 2000);
  else assert(late > 61000);
  const int32_t slack = by_mark ? 61000 : 2000;
  // And it does end: within a few seconds of that.
  while (r.controller.off_in_ms() > 0 && r.player.playing) step();
  r.run(5000);
  assert(!r.player.playing && !r.light.remote_values.is_on());
  const int32_t ended = static_cast<int32_t>(clock_ms - due);
  if (c.expect_on_time) assert(ended >= -2000 && ended <= slack + 12000);
}

static void set_up(Rig &r, int schedule_minutes, int favourite_minutes) {
  ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
  ring::When w; w.days = 127; w.hour = 18; w.minute = 40; w.minutes = schedule_minutes;
  assert(ring::schedule_put(st, -1, fav("Lullaby", "hatch-library:///lullaby.wav", 0.16f), w) == ring::Result::OK);
  assert(r.controller.replace_stores(st.favorites, st.schedules));
  if (favourite_minutes) assert(r.controller.set_favorite_timer(r.controller.schedule_store().entries[0].slot, favourite_minutes));
}
// A schedule's own length when it has one; the favourite's when it has none.
static void lengths() {
  const int start = 18 * 60 + 40;
  struct L { int schedule, favourite, expect; } cases[] = {{95, 30, 95}, {0, 30, 30}, {0, 0, 0}, {20, 0, 20}};
  for (const auto &c : cases) {
    preferences = Preferences{}; clock_ms += 100000; wall_known = true;
    ResumeRecord note{}; RoutineResume routine{}; MinuteMark mark{}; NoteTime noted{};
    Rig r(&note, &routine, &mark, &noted, true);
    set_up(r, c.schedule, c.favourite);
    r.run(7000);
    tick(r, start); r.run(3000);
    assert(r.player.playing);
    const uint32_t left = r.controller.off_in_ms();
    std::printf("schedule %2d min, favourite %2d min: ends after %u min\n", c.schedule, c.favourite, (left + 59999) / 60000);
    assert(c.expect == 0 ? left == 0 : left > static_cast<uint32_t>(c.expect) * MIN - 5000 && left <= static_cast<uint32_t>(c.expect) * MIN);
  }
  {
    // Missed by a restart, a schedule without a length of its own is started late for what is left of the favourite's.
    preferences = Preferences{}; clock_ms += 100000;
    ResumeRecord note{}; RoutineResume routine{}; MinuteMark mark{}; NoteTime noted{};
    {
      Rig r(&note, &routine, &mark, &noted, true);
      set_up(r, 0, 30);
      r.run(7000); tick(r, start - 1); r.run(MIN - 7000);
      r.controller.on_shutdown();
    }
    clock_ms += 3 * MIN;
    Rig r(&note, &routine, &mark, &noted, true);
    r.run(7000); tick(r, start + 3); r.run(3000);
    assert(r.player.playing && r.controller.off_in_ms() > 27 * MIN - 15000 && r.controller.off_in_ms() <= 27 * MIN);
  }
}
// A wind-down under way at the restart goes on from where the light had got to, and down by the end.
static void wind_down() {
  preferences = Preferences{}; clock_ms += 100000; wall_known = true;
  ResumeRecord note{}; RoutineResume routine{}; MinuteMark mark{}; NoteTime noted{};
  const int start = 18 * 60 + 40;
  uint32_t due = 0;
  {
    Rig r(&note, &routine, &mark, &noted, true);
    set_up(r, 95, 0);
    assert(r.controller.set_schedule_fades(0, 0, 30));
    r.run(7000);
    for (int m = start; m <= start + 79; m++) { tick(r, m); r.run(MIN); }   // 15 minutes left: half way down
    assert(!r.light.remote_values.is_on() && r.player.playing);              // the light is on its way down
    due = clock_ms + r.controller.off_in_ms();
    assert(note.light_on == 1 && note.brightness > 0.017f && note.brightness < 0.023f);   // noted where it has got to
    clock_ms += 180000;
    r.controller.on_shutdown();
  }
  std::memset(&note, 0xA5, sizeof(note)); std::memset(&routine, 0xA5, sizeof(routine));
  std::memset(&mark, 0xA5, sizeof(mark)); std::memset(&noted, 0xA5, sizeof(noted));
  clock_ms += 4000;
  Rig r(&note, &routine, &mark, &noted, true);
  r.player.volume = 0.16f;
  r.run(6500);
  assert(r.light.remote_values.is_on() && r.light.remote_values.brightness > 0.017f && r.light.remote_values.brightness < 0.023f);
  r.run(2000);
  const uint32_t left = due - clock_ms;
  std::printf("wind-down: light back at %.3f, going down over %u s, %u s before the end\n", r.light.current_values.brightness,
              r.light.last_transition / 1000, left / 1000);
  assert(!r.light.remote_values.is_on() && r.light.last_transition > left - 2000 && r.light.last_transition <= left + 2000);
  assert(r.player.playing);
}
// "More time" in the seconds before the wall clock is known: the correction still comes, on top of it.
static void more_time_first() {
  preferences = Preferences{}; clock_ms += 100000; wall_known = true;
  ResumeRecord note{}; RoutineResume routine{}; MinuteMark mark{}; NoteTime noted{};
  const int start = 18 * 60 + 40;
  uint32_t due = 0;
  {
    Rig r(&note, &routine, &mark, &noted, true);
    set_up(r, 95, 0);
    r.run(7000);
    for (int m = start; m <= start + 30; m++) { tick(r, m); r.run(MIN); }
    due = clock_ms + r.controller.off_in_ms();
    clock_ms += 180000;
    r.controller.on_shutdown();
  }
  clock_ms += 4000; wall_known = false;
  Rig r(&note, &routine, &mark, &noted, true);
  r.run(8000);
  assert(r.controller.more_time(5));
  r.run(2000); wall_known = true; r.run(1000);
  const int32_t late = static_cast<int32_t>(clock_ms + r.controller.off_in_ms() - (due + 5 * MIN));
  std::printf("more time before the clock: %+d s from the due end plus 5 min\n", late / 1000);
  assert(late >= -2000 && late <= 2000);
}

// After the restart the system clock reads a time from before it until a time source sets it: the restart's length
// is not measured by that reading. It is measured once the clock has been set, and the end is then where it was due.
static void clock_not_set_yet() {
  preferences = Preferences{}; clock_ms += 100000; wall_known = true; wall_behind = 0;
  ResumeRecord note{}; RoutineResume routine{}; MinuteMark mark{}; NoteTime noted{};
  const int start = 18 * 60 + 40;
  uint32_t due = 0;
  {
    Rig r(&note, &routine, &mark, &noted, true);
    set_up(r, 95, 0);
    r.run(7000);
    for (int m = start; m <= start + 30; m++) { tick(r, m); r.run(MIN); }
    due = clock_ms + r.controller.off_in_ms();
    clock_ms += 180000;
    r.controller.on_shutdown();
  }
  clock_ms += 4000; wall_behind = 184000;
  Rig r(&note, &routine, &mark, &noted, true);
  r.player.volume = 0.16f;
  r.run(20000);
  assert(!r.controller.clock_set() && r.player.playing);
  int32_t late = static_cast<int32_t>(clock_ms + r.controller.off_in_ms() - due);
  assert(late > 180000 && late < 200000);            // as it came back: not yet put right, and not put wrong
  wall_behind = 0; r.run(1000);                      // the clock is set
  assert(r.controller.clock_set());
  late = static_cast<int32_t>(clock_ms + r.controller.off_in_ms() - due);
  std::printf("clock set 20 s after the start: the end is %+d s from where it was due\n", late / 1000);
  assert(late >= -2000 && late <= 2000);
}

// A restart within the schedule's own first minute, the next tick in that same minute (the per-second tick runs as
// soon as the clock is set): the schedule is not started a second time, and ends when it was due.
static void same_minute() {
  preferences = Preferences{}; clock_ms += 100000; wall_known = true;
  ResumeRecord note{}; RoutineResume routine{}; MinuteMark mark{}; NoteTime noted{};
  const int start = 18 * 60 + 40;
  uint32_t due = 0;
  {
    Rig r(&note, &routine, &mark, &noted, true);
    set_up(r, 8, 0);
    r.run(7000);
    tick(r, start - 1); r.run(MIN - 7000);
    tick(r, start); r.run(20000);
    assert(r.player.playing);
    due = clock_ms - 20000 + 8 * MIN;
    r.controller.on_shutdown();
  }
  clock_ms += 4000;
  Rig r(&note, &routine, &mark, &noted, true);
  r.player.volume = 0.16f;
  r.run(2000); tick(r, start);              // too early: ignored (what was on is not decided yet)
  r.run(5000); tick(r, start);              // the same minute again, now looked at: already had
  const int starts = r.player.starts;
  r.run(20000);
  const int32_t late = static_cast<int32_t>(clock_ms + r.controller.off_in_ms() - due);
  std::printf("same minute: %d start(s) after the restart, end %+d s from due\n", r.player.starts, late / 1000);
  assert(r.player.playing && r.player.starts == starts && starts <= 1);
  assert(late >= -2000 && late <= 2000);
}
int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  const Case cases[] = {
    {"update held 3 min, wall known at once", false, false, 180000, 0, true},
    {"update held 3 min, wall known after 20 s", false, false, 180000, 20000, true},
    {"update held 40 s, memory kept", false, true, 40000, 0, true},
    {"timed routine step, update held 3 min", true, false, 180000, 5000, true},
    {"timed routine step, memory kept", true, true, 90000, 0, true},
    {"wall clock never known: by the minute mark", false, false, 180000, -1, true},
    {"note from a build without its time (from -8)", false, false, 180000, 0, true, true},
    {"no time and no minute mark: as before, late", false, false, 180000, 0, false, true, true},
  };
  for (const auto &c : cases) scenario(c);
  lengths();
  wind_down();
  more_time_first();
  clock_not_set_yet();
  same_minute();
  return 0;
}
