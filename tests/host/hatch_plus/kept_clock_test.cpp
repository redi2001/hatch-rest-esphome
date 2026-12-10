// A restart with a clock that is not the true time until a time source says it: kept through the restart (the
// controller is told so, as the device's start tells it from its time anchor) and out by seconds or minutes, or not
// kept at all while the system clock reads a wrong time that nobody may use. The true time arrives 10 to 20 seconds
// after the start, later, or never.
//
// What was on comes back at once and is not ended, cut short or drawn out for good by the clock that was not yet
// confirmed; when the true time arrives the end is where it was due, with no second start; a schedule whose minute
// fell in the restart starts once; what was turned off by hand stays off. Driven as on the Hatch: clock_tick() once
// a second. With an argument the test prints what happens in each case.
#include "hatch_plus.h"
#include "ring_model.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
using namespace esphome;
using namespace esphome::hatch_plus;
static const uint32_t MIN = 60000;
static const uint32_t DAY = 2026u * 512 + 100;
static const uint64_t WALL0 = 1794999600000ULL;   // a whole quarter hour of the wall clock: local midnight in the test
// The true time, in milliseconds since local midnight; it runs with the test's millisecond clock through restarts.
static uint32_t true_ms = 0;
// How far the clock the Hatch reads is from the true time (positive: ahead), until a time source sets it.
static int32_t clock_error = 0;
static bool trace = false;
// As on the device: the wall clock the controller is given reads whole seconds (the time component's timestamp), and
// a time source that answers in whole seconds sets the clock only when it is more than a second out (ESPHome's
// rule); it confirms the clock either way.
static bool whole_seconds = false;
static uint32_t read_ms() { return static_cast<uint32_t>(static_cast<int64_t>(true_ms) + clock_error); }
static void source_sets_clock() {
  if (!whole_seconds) {
    clock_error = 0;
    return;
  }
  const int32_t told = -static_cast<int32_t>(true_ms % 1000);   // the true time, to the whole second below it
  if (clock_error - told > 1000 || told - clock_error > 1000) clock_error = told;
}
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  Rig(ResumeRecord *resume, RoutineResume *routine, MinuteMark *mark, NoteTime *noted, ScheduleNote *sched, RunNote *run_note,
      DecisionNote *decided) {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    controller.set_stock_interaction(true);
    controller.set_resume_uri([this]() { return player.playing ? player.uri : std::string(); });
    controller.set_resume_store(resume); controller.set_routine_resume_store(routine);
    controller.set_minute_mark_store(mark);
    controller.set_note_time_store(noted);
    controller.set_schedule_note_store(sched);
    controller.set_run_note_store(run_note);
    controller.set_decision_store(decided);
    controller.set_wall_clock([]() { const uint64_t wall = WALL0 + read_ms(); return whole_seconds ? wall / 1000 * 1000 : wall; });
    controller.set_clock_source([]() {
      ClockReading now;
      now.valid = true; now.day_of_week = 3; now.local_date = DAY + read_ms() / (1440 * MIN);
      const uint32_t minute = (read_ms() / MIN) % 1440;
      now.hour = static_cast<int>(minute / 60); now.minute = static_cast<int>(minute % 60);
      return now;
    });
    controller.set_orderly_restart(true);
    controller.setup();
  }
  void run(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += 20) {
      clock_ms += 20; true_ms += 20;
      while (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); }
      controller.loop();
    }
  }
  void second() { controller.clock_tick(); run(1000); }
};
static Favorite fav(const char *name, const char *uri, float volume) {
  FavoriteSpec s;
  s.light_on = true; s.rgbw[0] = 255; s.brightness = 0.3f; s.volume = volume; s.uri = uri; s.name = name;
  Favorite f{};
  assert(favorite_from_spec(s, f));
  return f;
}
struct Case {
  const char *what;
  int start_minute;          // of the day
  int minutes;               // the schedule's length
  int wind_down;             // its wind-down, in minutes (0: none)
  // The restart begins so long after the schedule's start (negative: before it) and the Hatch is up again
  // `away_ms` later.
  int restart_after_ms;
  uint32_t away_ms;
  bool kept;                 // the clock is kept through the restart (an anchor); false: not known until a source sets it
  int32_t error_ms;          // how far the kept clock (or the system clock nobody may use) is out
  int arrive_after_ms;       // the true time arrives so long after the start; -1: never
  bool stop_by_hand = false; // everything is turned off by hand a quarter of a minute before the restart
};
struct Seen {
  int back_after_ms{-1};     // the sound plays so long after the start (-1: never)
  int silent_ms{0};          // the longest time without sound after it had come back and before the end
  int starts{0};             // how often the player was started after the restart
  bool light_seen_on{false}, light_winding{false}, light_off_at_end{false};
  float light_before{0}, light_back{-1};
  int light_fade_ms{0}, light_fade_left_ms{0};
  int ended_ms{0};           // the sound ended so long after its due end (negative: early)
  bool ended{false};
  int started_lines{0};      // how often a schedule was told as started after the restart
  std::string decision;      // the last thing said about the schedule
  int resumed_ms{-1};        // the Hatch went back to what was on so long after the start (within 100 ms)
};
static const float VOLUME = 0.2f, BRIGHTNESS = 0.3f;
static Seen play_out(const Case &c) {
  preferences = Preferences{}; clock_ms += 200000; clock_error = 0;
  ResumeRecord note{}; RoutineResume routine{}; MinuteMark mark{}; NoteTime noted{}; ScheduleNote sched{}; RunNote run_note{};
  DecisionNote decided{};
  const uint32_t start_ms = static_cast<uint32_t>(c.start_minute) * MIN;
  const uint32_t due = start_ms + static_cast<uint32_t>(c.minutes) * MIN;
  const uint32_t restart_at = static_cast<uint32_t>(static_cast<int64_t>(start_ms) + c.restart_after_ms);
  true_ms = std::min(start_ms, restart_at) - 90000;
  Seen seen;
  std::string told_before;   // the last thing said before the restart: it is said once more after it
  {
    Rig r(&note, &routine, &mark, &noted, &sched, &run_note, &decided);
    ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
    ring::When w; w.days = 127; w.hour = c.start_minute / 60; w.minute = c.start_minute % 60; w.minutes = c.minutes;
    assert(ring::schedule_put(st, -1, fav("Night", "hatch-library:///rain.wav", VOLUME), w) == ring::Result::OK);
    assert(r.controller.replace_stores(st.favorites, st.schedules));
    if (c.wind_down) assert(r.controller.set_schedule_fades(0, 0, c.wind_down));
    r.repeat.state = true;
    r.controller.mark_clock_set();
    bool stopped = false;
    while (true_ms < restart_at) {
      if (c.stop_by_hand && !stopped && true_ms + 15000 >= restart_at) { stopped = true; assert(r.player.playing); r.controller.stop(); }
      r.second();
    }
    assert(r.player.playing == (c.restart_after_ms > 0 && !c.stop_by_hand));
    seen.light_before = note.magic != 0 && note.light_on ? note.brightness : 0.0f;
    while (r.controller.next_schedule_decision(told_before)) {}
    r.controller.on_shutdown();
  }
  clock_ms += c.away_ms; true_ms += c.away_ms;
  clock_error = c.error_ms;
  Rig r(&note, &routine, &mark, &noted, &sched, &run_note, &decided);
  if (c.kept) r.controller.clock_kept();
  assert(r.controller.clock_set() == c.kept && !r.controller.clock_confirmed());
  r.repeat.state = true;
  r.player.volume = VOLUME;
  const uint32_t boot = true_ms;
  bool was_playing = false, came_back = false, light_was_on = false;
  uint32_t quiet_since = 0;
  int light_calls = r.light.calls;
  std::string line;
  const uint32_t watch_until = due + 12 * MIN;
  while (true_ms < watch_until) {
    if (c.arrive_after_ms >= 0 && !r.controller.clock_confirmed() && true_ms - boot >= static_cast<uint32_t>(c.arrive_after_ms)) {
      source_sets_clock();
      r.controller.mark_clock_set();
      if (trace) std::printf("  +%3u s  a time source sets the clock\n", (true_ms - boot) / 1000);
    }
    r.controller.clock_tick();
    for (int part = 0; part < 10; part++) {
      if (c.arrive_after_ms >= 0 && !r.controller.clock_confirmed() && true_ms - boot >= static_cast<uint32_t>(c.arrive_after_ms)) {
        source_sets_clock();
        r.controller.mark_clock_set();
      }
      if (seen.resumed_ms < 0)
        for (const auto &e : r.controller.recent())
          if (std::strcmp(e.what, "Back to what was on before the restart") == 0) seen.resumed_ms = static_cast<int>(true_ms - boot);
      const int starts = r.player.starts;
      r.run(100);
      const bool playing = r.player.playing;
      const bool light_on = r.light.remote_values.is_on();
      if (playing && !came_back) { came_back = true; seen.back_after_ms = static_cast<int>(true_ms - boot); }
      seen.starts += r.player.starts - starts;
      if (playing != was_playing) {
        if (trace) std::printf("  +%3u s  sound %s, %d s %s the due end, %u s to the end as the Hatch has it\n", (true_ms - boot) / 1000, playing ? "on" : "off",
                               std::abs(static_cast<int>(true_ms - due)) / 1000, true_ms < due ? "before" : "after", r.controller.off_in_ms() / 1000);
        if (!playing && came_back) quiet_since = true_ms;
        if (playing && quiet_since != 0) { seen.silent_ms = std::max(seen.silent_ms, static_cast<int>(true_ms - quiet_since)); quiet_since = 0; }
        if (!playing && came_back) { seen.ended = true; seen.ended_ms = static_cast<int>(true_ms - due); }
        if (playing) seen.ended = false;
        was_playing = playing;
      }
      if (light_on) seen.light_seen_on = true;
      if (light_on != light_was_on) {
        if (light_on && seen.light_back < 0) seen.light_back = r.light.remote_values.brightness;
        light_was_on = light_on;
      }
      if (r.light.calls != light_calls && !light_on && seen.light_back >= 0 && true_ms + 3000 < due) {
        seen.light_winding = true;
        seen.light_fade_ms = static_cast<int>(r.light.last_transition);
        seen.light_fade_left_ms = static_cast<int>(due - true_ms);
      }
      light_calls = r.light.calls;
    }
    while (r.controller.next_schedule_decision(line)) {
      seen.decision = line;
      if (line == told_before) { told_before.clear(); continue; }
      if (line.size() >= 8 && line.compare(line.size() - 8, 8, " started") == 0) seen.started_lines++;
      if (trace) std::printf("  +%3u s  decision: %s\n", (true_ms - boot) / 1000, line.c_str());
    }
  }
  seen.light_off_at_end = !r.light.remote_values.is_on();
  if (trace) for (const auto &e : r.controller.recent()) std::printf("  recent: %s: %s\n", e.who, e.what);
  return seen;
}
static void show(const Case &c, const Seen &s) {
  std::printf("%-34s %s %+7.0f s, source %3d s: back %+5.1f s, starts %d, silent %d s, ended %+4d s%s, %s\n",
              c.what, c.kept ? "kept " : "unset", c.error_ms / 1000.0, c.arrive_after_ms < 0 ? -1 : c.arrive_after_ms / 1000,
              s.back_after_ms / 1000.0, s.starts, s.silent_ms / 1000, s.ended_ms / 1000, s.ended ? "" : " (not seen)", s.decision.c_str());
}
static bool ends_with(const std::string &text, const char *end) {
  const size_t n = std::strlen(end);
  return text.size() >= n && text.compare(text.size() - n, n, end) == 0;
}
// The restart fell inside the run, and the true time arrives in good time before its end.
static void expect_back_on_time(const Case &c, const Seen &s) {
  assert(s.back_after_ms >= 0 && s.back_after_ms <= 12000);
  assert(s.starts == 1 && s.silent_ms == 0 && s.started_lines == 0);
  assert(s.ended && s.ended_ms >= -2000 && s.ended_ms <= 3000);
  assert(s.light_off_at_end && ends_with(s.decision, " ended"));
  assert(s.light_back > s.light_before - 0.01f && s.light_back < s.light_before + 0.01f);
  if (c.wind_down != 0) {
    const uint32_t length = static_cast<uint32_t>(c.minutes) * MIN, wind = static_cast<uint32_t>(c.wind_down) * MIN;
    if (static_cast<uint32_t>(c.restart_after_ms) > length - wind + 5000) assert(s.light_back < BRIGHTNESS - 0.005f);
    assert(s.light_winding);
    const int off = s.light_fade_ms - s.light_fade_left_ms;   // the light is down so long after the due end
    assert(off >= -2000 && off <= 2000);
  }
}
int main(int argc, char **) {
  setvbuf(stdout, nullptr, _IONBF, 0);
  trace = argc == 2;
  const int noon = 12 * 60 + 6, night = 21 * 60 + 30;
  const int middle = 180000, in_wind_down = 200000, overnight = 200 * 60000 + 17000;
  const uint32_t away = 9000;
  const int32_t errors[] = {0, -32000, 130000, 15000, -15000, 600000, -600000};
  int cases = 0;
  // ---- The true time arrives 10 to 20 seconds after the start --------------------------------------
  for (const bool kept : {true, false})
    for (const int32_t error : errors)
      for (const int arrive : {10000, 14000, 20000}) {
        const Case in_run[] = {
          {"5 min, two minutes left", noon, 5, 0, middle, away, kept, error, arrive},
          {"5 min, in its wind-down", noon, 5, 2, in_wind_down, away, kept, error, arrive},
          {"5 min, before its wind-down", noon, 5, 1, middle, away, kept, error, arrive},
          {"overnight, 510 min", night, 510, 0, overnight, away, kept, error, arrive},
        };
        for (const auto &c : in_run) {
          if (trace) std::printf("%s (%s, %+d s, source after %d s)\n", c.what, kept ? "kept" : "unset", error / 1000, arrive / 1000);
          const Seen s = play_out(c);
          show(c, s);
          expect_back_on_time(c, s);
          cases++;
        }
      }
  // ---- The time source arrives around the moment the Hatch goes back to what was on ----------------
  // (Asked of a unit where two restarts in twelve looked as if the restart's length had not been taken off: the
  // time source had confirmed the kept clock in the same second as the Hatch went back to what was on.) A kept
  // clock that is right to the second, as the anchor keeps it; the wall clock in whole seconds, the source's time
  // in whole seconds, and the clock set only when it is more than a second out, as on the device. The source comes
  // from three seconds before that moment to three seconds after it, in steps of a tenth of a second: the restart's
  // length is taken off once, whatever the order, and the run ends when due.
  {
    whole_seconds = true;
    const uint32_t restart_ms = 4000;
    int resumed_at = -1;
    for (const int32_t error : {0, 400, -400})
      for (int which = 0; which < 3; which++)
        for (int offset = -3000; offset <= 3000; offset += 100) {
          // The moment of going back is the same in every case (RESUME_DELAY_MS after the start): read off the first.
          const int arrive = (resumed_at < 0 ? 6000 : resumed_at) + offset;
          const Case c = which == 0 ? Case{"4 min, 8.7 s in", noon, 4, 2, 8700, restart_ms, true, error, arrive}
                       : which == 1 ? Case{"4 min, just before its wind-down", noon, 4, 2, 119700, restart_ms, true, error, arrive}
                                    : Case{"overnight, 510 min", night, 510, 0, 200 * 60000 + 8700, restart_ms, true, error, arrive};
          const Seen s = play_out(c);
          if (resumed_at < 0) resumed_at = s.resumed_ms;
          assert(s.resumed_ms == resumed_at);
          if (trace) show(c, s);
          expect_back_on_time(c, s);
          cases++;
        }
    whole_seconds = false;
  }
  // ---- No time source comes -----------------------------------------------------------------------
  // A kept clock that is right: everything as with a time source.
  for (const Case &c : {Case{"5 min, two minutes left", noon, 5, 0, middle, away, true, 0, -1},
                        Case{"5 min, in its wind-down", noon, 5, 2, in_wind_down, away, true, 0, -1},
                        Case{"overnight, 510 min", night, 510, 0, overnight, away, true, 0, -1}}) {
    const Seen s = play_out(c);
    show(c, s);
    expect_back_on_time(c, s);
    cases++;
  }
  // A kept clock that is out, and nothing to put it right. What it says of the restart's length is taken only
  // where that is a length a restart has and leaves the end to come: the run then ends early by what the clock is
  // ahead, and by no more. Otherwise the run ends by the time its note said was left: late by the restart, never early.
  // (Not looked at: a clock minutes behind that nothing ever puts right. By it the schedule's own minute is still
  // to come, and comes: the Hatch has no way to know better.)
  for (const int32_t error : errors)
    if (error > -60000)
    for (const Case &c : {Case{"5 min, two minutes left", noon, 5, 0, middle, away, true, error, -1},
                          Case{"overnight, 510 min", night, 510, 0, overnight, away, true, error, -1}}) {
      const Seen s = play_out(c);
      show(c, s);
      assert(s.back_after_ms >= 0 && s.back_after_ms <= 12000 && s.starts == 1 && s.silent_ms == 0 && s.started_lines == 0);
      assert(s.ended && s.light_off_at_end);
      const bool believed = error >= 0 && static_cast<uint32_t>(error) + away + 3000 < HatchPlus::KEPT_GAP_MAX_MS && (c.minutes > 5 || error < 100000);
      if (believed) assert(s.ended_ms >= -error - 2000 && s.ended_ms <= -error + 3000);
      else assert(s.ended_ms >= -2000 && s.ended_ms <= static_cast<int>(away) + 12000);
      cases++;
    }
  // No kept clock and no time source: by the note's own count.
  {
    const Case c{"5 min, two minutes left", noon, 5, 0, middle, away, false, 130000, -1};
    const Seen s = play_out(c);
    show(c, s);
    assert(s.starts == 1 && s.ended && s.ended_ms >= -2000 && s.ended_ms <= static_cast<int>(away) + 12000);
    cases++;
  }
  // ---- The clock that was ahead by more than the run had left: the run is not ended by it ----------
  // (Seen on a unit: two minutes of a schedule left, the clock two minutes ahead after the restart, and the Hatch
  // came back dark and silent.) The time source comes late, or never: the sound is on all the while until the end.
  for (const int arrive : {10000, 45000, 90000, -1}) {
    const Case c{"5 min, 100 s left", noon, 5, 0, 200000 - 9000, away, true, 130000, arrive};
    const Seen s = play_out(c);
    show(c, s);
    assert(s.back_after_ms >= 0 && s.back_after_ms <= 12000 && s.starts == 1 && s.silent_ms == 0);
    assert(s.ended && s.ended_ms >= -2000 && s.ended_ms <= (arrive >= 0 && arrive < 60000 ? 3000 : static_cast<int>(away) + 12000));
    cases++;
  }
  // ---- A bedtime whose minute fell in the restart ---------------------------------------------------
  // The restart begins five seconds before its minute and the Hatch is up four seconds after it. It starts once:
  // when the true time arrives, or, with a kept clock and no source, when the wait for one is over.
  for (const bool kept : {true, false})
    for (const int32_t error : errors)
      for (const int arrive : {10000, 20000}) {
        const Case c{"bedtime in the restart", night, 30, 0, -5000, away, kept, error, arrive};
        if (trace) std::printf("%s (%s, %+d s, source after %d s)\n", c.what, kept ? "kept" : "unset", error / 1000, arrive / 1000);
        const Seen s = play_out(c);
        show(c, s);
        assert(s.starts == 1 && s.started_lines == 1 && s.silent_ms == 0);
        // Up at four seconds past the minute: started within three seconds of the time arriving.
        assert(s.back_after_ms >= arrive && s.back_after_ms <= arrive + 3000);
        assert(s.ended && s.ended_ms >= -2000 && s.ended_ms <= 3000 && s.light_off_at_end && ends_with(s.decision, " ended"));
        cases++;
      }
  {
    const Case c{"bedtime in the restart", night, 30, 0, -5000, away, true, 0, -1};
    const Seen s = play_out(c);
    show(c, s);
    assert(s.starts == 1 && s.started_lines == 1 && s.silent_ms == 0);
    assert(s.back_after_ms >= static_cast<int>(HatchPlus::KEPT_CLOCK_WAIT_MS) - 1000 && s.back_after_ms <= static_cast<int>(HatchPlus::KEPT_CLOCK_WAIT_MS) + 3000);
    assert(s.ended && s.ended_ms >= -2000 && s.ended_ms <= 3000 && s.light_off_at_end);
    cases++;
  }
  // The time source comes only after the wait, and the kept clock was out: the bedtime has started by the kept
  // clock by then, and the true time's arrival (the clock put back, or on) starts nothing a second time.
  for (const int32_t error : errors) {
    const Case c{"bedtime in the restart", night, 30, 0, -5000, away, true, error, 75000};
    const Seen s = play_out(c);
    show(c, s);
    if (error > -60000) {
      assert(s.starts == 1 && s.started_lines == 1 && s.silent_ms == 0 && s.ended && s.light_off_at_end);
      // Its end is out by what the kept clock was, at most.
      assert(std::abs(s.ended_ms) <= std::abs(error) + 3000);
    } else {
      // The kept clock stood before the minute until the source came: started then, once, late within its bounds.
      assert(s.starts == 1 && s.started_lines == 1 && s.ended && s.ended_ms >= -2000 && s.ended_ms <= 3000);
    }
    cases++;
  }
  // ---- Turned off by hand, it stays off ------------------------------------------------------------
  for (const bool kept : {true, false})
    for (const int32_t error : errors)
      for (const int arrive : {12000, 75000, -1}) {
        const Case c{"off by hand before the restart", noon, 5, 0, middle, away, kept, error, arrive, true};
        const Seen s = play_out(c);
        show(c, s);
        assert(s.back_after_ms < 0 && s.starts == 0 && s.started_lines == 0 && !s.light_seen_on && s.light_off_at_end);
        assert(s.decision.empty() || ends_with(s.decision, " stopped"));
        cases++;
      }
  std::printf("%d cases\nkept clock: ok\n", cases);
  return 0;
}
