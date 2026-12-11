// A restart in the middle of a schedule's run, with the wall clock set at once, late, only in the run's last minute,
// or never: what was on comes back within seconds from the time the note kept, is not cut short or begun again when
// the clock arrives, and ends where it was due; in a wind-down the light comes back where it had got to and goes on
// down. Also: the card late after the start, a run turned off by hand (it stays off), and a power cut. Driven as on
// the Hatch: clock_tick() once a second, so a minute is looked at as soon as the clock has been set.
//
// With one argument the test prints what happens second by second in each named case; with two it sweeps the moment
// of the restart in finer steps.
#include "hatch_plus.h"
#include "ring_model.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <cstring>
#include <string>
#include <vector>
using namespace esphome;
using namespace esphome::hatch_plus;
static const uint32_t MIN = 60000;
static const uint32_t DAY = 2026u * 512 + 100;
static const uint64_t WALL0 = 1794999600000ULL;   // a whole quarter hour of the wall clock: local midnight in the test
// The true time, in milliseconds since local midnight; it runs with the test's millisecond clock through restarts.
static uint32_t true_ms = 0;
static bool trace = false;
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  Rig(ResumeRecord *resume, RoutineResume *routine, MinuteMark *mark, NoteTime *noted, ScheduleNote *sched, RunNote *run_note,
      DecisionNote *decided, bool orderly, bool power_lost = false) {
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
    controller.set_wall_clock([]() { return WALL0 + true_ms; });
    controller.set_clock_source([]() {
      ClockReading now;
      now.valid = true; now.day_of_week = 3; now.local_date = DAY + true_ms / (1440 * MIN);
      const uint32_t minute = (true_ms / MIN) % 1440;
      now.hour = static_cast<int>(minute / 60); now.minute = static_cast<int>(minute % 60);
      return now;
    });
    controller.set_orderly_restart(orderly);
    if (power_lost) controller.set_power_lost(true);
    controller.setup();
  }
  // The card is not there yet (it mounts late, or its first try failed): a sound that is asked for does not start.
  // As the player does on the Hatch, one set to repeat is tried again every five seconds; one that is not is given up.
  bool card_ready{true};
  std::string waiting;
  uint32_t waiting_since{0};
  void pump() {
    while (!player.queue.empty()) {
      const auto request = player.queue.front();
      if (!request.uri.empty() && !card_ready) {
        player.queue.erase(player.queue.begin());
        waiting = player.repeat ? request.uri : std::string();
        waiting_since = clock_ms;
        continue;
      }
      if (request.uri.empty() && request.command == media_player::MEDIA_PLAYER_COMMAND_STOP) waiting.clear();
      if (!request.uri.empty()) waiting.clear();
      player.tick();
      if (player.stopping) { player.finish_stop(); continue; }
    }
    if (!waiting.empty() && clock_ms - waiting_since >= 5000) {
      waiting_since = clock_ms;
      if (card_ready && player.repeat) { player.uri = waiting; player.playing = true; ++player.starts; player.state = media_player::MEDIA_PLAYER_STATE_PLAYING; waiting.clear(); }
    }
  }
  void run(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += 20) {
      clock_ms += 20; true_ms += 20;
      pump();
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
  uint32_t restart_after_ms; // the restart, counted from the schedule's start
  bool keep_memory;          // the Restart button (the memory a restart keeps came through) or an update (it did not)
  uint32_t hold_ms;          // an update holds the Hatch so long before it restarts
  int clock_after_ms;        // the clock is set so long after the start; -1: never
  uint32_t card_after_ms = 0; // the card can play so long after the start (0: at once)
  bool stop_by_hand = false;  // everything is turned off by hand a quarter of a minute before
  bool power_cut = false;     // not a restart: the power goes, and comes back after hold_ms
};
struct Seen {
  int back_after_ms{-1};       // the sound plays again so long after the start (-1: never)
  int silent_ms{0};            // the longest time without sound after it had come back and before the end
  int starts{0};               // how often the player was started after the restart
  float volume_before{0}, volume_most{0};
  float light_before{0}, light_back{-1};   // the brightness noted before the restart, and the light's when it came back
  bool light_seen_on{false};   // the light was on at any moment after the start
  bool light_winding{false};   // after it came back the light was sent on its way down
  int light_fade_ms{0};        // over so long, as last sent
  int light_fade_left_ms{0};   // with so much of the run left at that moment
  int ended_ms{0};             // the sound ended so long after its due end (negative: early)
  bool ended{false}, light_off_at_end{false};
  std::string decision;        // the last thing said about the schedule
};
static const float VOLUME = 0.2f, BRIGHTNESS = 0.3f;
static Seen play_out(const Case &c) {
  preferences = Preferences{}; clock_ms += 200000;
  ResumeRecord note{}; RoutineResume routine{}; MinuteMark mark{}; NoteTime noted{}; ScheduleNote sched{}; RunNote run_note{};
  DecisionNote decided{};
  const uint32_t start_ms = static_cast<uint32_t>(c.start_minute) * MIN;
  const uint32_t due = start_ms + static_cast<uint32_t>(c.minutes) * MIN;
  true_ms = start_ms - 90000;
  Seen seen;
  {
    Rig r(&note, &routine, &mark, &noted, &sched, &run_note, &decided, true);
    ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
    ring::When w; w.days = 127; w.hour = c.start_minute / 60; w.minute = c.start_minute % 60; w.minutes = c.minutes;
    assert(ring::schedule_put(st, -1, fav("Night", "hatch-library:///rain.wav", VOLUME), w) == ring::Result::OK);
    assert(r.controller.replace_stores(st.favorites, st.schedules));
    if (c.wind_down) assert(r.controller.set_schedule_fades(0, 0, c.wind_down));
    r.repeat.state = true;
    r.controller.mark_clock_set();
    const uint32_t stop_at = start_ms + c.restart_after_ms - 15000;
    bool stopped = false;
    while (true_ms < start_ms + c.restart_after_ms) {
      if (c.stop_by_hand && !stopped && true_ms >= stop_at) { stopped = true; assert(r.player.playing); r.controller.stop(); }
      r.second();
    }
    assert(r.player.playing == !c.stop_by_hand);
    seen.volume_before = r.player.volume;
    seen.light_before = note.magic != 0 && note.light_on ? note.brightness : 0.0f;
    if (trace) std::printf("  before: sound %s at %.2f, light noted at %.3f, %u s to the end\n", r.player.playing ? "on" : "off", r.player.volume,
                           seen.light_before, r.controller.off_in_ms() / 1000);
    clock_ms += c.hold_ms; true_ms += c.hold_ms;
    if (!c.power_cut) r.controller.on_shutdown();
  }
  if (c.power_cut) {
    // What was handed to flash and not yet written is lost; the memory a restart keeps holds nothing.
    preferences.pending.clear();
    std::memset(&note, 0, sizeof(note)); std::memset(&routine, 0, sizeof(routine)); std::memset(&mark, 0, sizeof(mark));
    std::memset(&noted, 0, sizeof(noted)); std::memset(&sched, 0, sizeof(sched)); std::memset(&run_note, 0, sizeof(run_note));
    std::memset(&decided, 0, sizeof(decided));
  } else if (!c.keep_memory) {
    std::memset(&note, 0xA5, sizeof(note)); std::memset(&routine, 0xA5, sizeof(routine)); std::memset(&mark, 0xA5, sizeof(mark));
    std::memset(&noted, 0xA5, sizeof(noted)); std::memset(&sched, 0xA5, sizeof(sched)); std::memset(&run_note, 0xA5, sizeof(run_note));
    std::memset(&decided, 0xA5, sizeof(decided));
  }
  clock_ms += 2000; true_ms += 2000;   // the start itself
  Rig r(&note, &routine, &mark, &noted, &sched, &run_note, &decided, !c.power_cut, c.power_cut);
  r.repeat.state = true;
  r.player.volume = seen.volume_before;   // the player keeps its volume
  r.card_ready = c.card_after_ms == 0;
  const uint32_t boot = true_ms;
  bool was_playing = false, came_back = false, light_was_on = false;
  uint32_t quiet_since = 0;
  int light_calls = r.light.calls;
  std::string line;
  const uint32_t watch_until = std::max(due, true_ms) + 2 * MIN;
  while (true_ms < watch_until) {
    if (c.clock_after_ms >= 0 && !r.controller.clock_set() && true_ms - boot >= static_cast<uint32_t>(c.clock_after_ms)) {
      r.controller.mark_clock_set();
      if (trace) std::printf("  +%3u s  the clock is set\n", (true_ms - boot) / 1000);
    }
    if (!r.card_ready && true_ms - boot >= c.card_after_ms) r.card_ready = true;
    r.controller.clock_tick();
    for (int part = 0; part < 10; part++) {
      const int starts = r.player.starts;
      r.run(100);
      const bool playing = r.player.playing;
      const bool light_on = r.light.remote_values.is_on();
      if (playing && !came_back) { came_back = true; seen.back_after_ms = static_cast<int>(true_ms - boot); }
      seen.starts += r.player.starts - starts;
      if (playing) seen.volume_most = std::max(seen.volume_most, r.player.volume);
      if (playing != was_playing) {
        if (trace) std::printf("  +%3u s  sound %s (volume %.2f), %d s %s the due end\n", (true_ms - boot) / 1000, playing ? "on" : "off", r.player.volume,
                               std::abs(static_cast<int>(true_ms - due)) / 1000, true_ms < due ? "before" : "after");
        if (!playing && came_back) quiet_since = true_ms;
        if (playing && quiet_since != 0) { seen.silent_ms = std::max(seen.silent_ms, static_cast<int>(true_ms - quiet_since)); quiet_since = 0; }
        if (!playing && came_back) { seen.ended = true; seen.ended_ms = static_cast<int>(true_ms - due); }
        if (playing) seen.ended = false;   // that was not the end
        was_playing = playing;
      }
      if (light_on) seen.light_seen_on = true;
      if (light_on != light_was_on) {
        if (trace) std::printf("  +%3u s  light %s (brightness %.3f, over %u s), end in %u s\n", (true_ms - boot) / 1000, light_on ? "on" : "sent off",
                               r.light.remote_values.brightness, r.light.last_transition / 1000, r.controller.off_in_ms() / 1000);
        if (light_on && seen.light_back < 0) seen.light_back = r.light.remote_values.brightness;
        light_was_on = light_on;
      }
      // Sent on its way down, or sent again by a corrected end: the last such call before the end is what counts.
      if (r.light.calls != light_calls && !light_on && seen.light_back >= 0 && true_ms + 3000 < due) {
        seen.light_winding = true;
        seen.light_fade_ms = static_cast<int>(r.light.last_transition);
        seen.light_fade_left_ms = static_cast<int>(due - true_ms);
      }
      light_calls = r.light.calls;
    }
    while (r.controller.next_schedule_decision(line)) { seen.decision = line; if (trace) std::printf("  +%3u s  decision: %s\n", (true_ms - boot) / 1000, line.c_str()); }
  }
  seen.light_off_at_end = !r.light.remote_values.is_on();
  if (trace) for (const auto &e : r.controller.recent()) std::printf("  recent: %s: %s\n", e.who, e.what);
  return seen;
}
static void show(const Case &c, const Seen &s) {
  std::printf("%-56s back %+.1f s, starts %d, loudest %.2f, light back %.3f (noted %.3f)%s, silent %d s, ended %+d s%s, %s\n",
              c.what, s.back_after_ms / 1000.0, s.starts, s.volume_most, s.light_back, s.light_before,
              s.light_winding ? " going down" : "", s.silent_ms / 1000, s.ended_ms / 1000, s.ended ? "" : " (not seen)", s.decision.c_str());
}
static bool ends_with(const std::string &text, const char *end) {
  const size_t n = std::strlen(end);
  return text.size() >= n && text.compare(text.size() - n, n, end) == 0;
}
// What every restart inside a run must give, whenever the clock is set: the sound back within seconds, started
// once, never louder than the schedule's own volume, not interrupted again, the end where it was due (by the
// note's own count of the time left, while the clock is not known: late by what the restart took, never early),
// the light off after it, and the run told as ended.
static void expect_back(const Case &c, const Seen &s) {
  const uint32_t boot_at = c.restart_after_ms + c.hold_ms + 2000;   // from the schedule's start
  const uint32_t length = static_cast<uint32_t>(c.minutes) * MIN;
  const bool clock_in_time = c.clock_after_ms >= 0 && boot_at + static_cast<uint32_t>(c.clock_after_ms) + 3000 < length;
  const int back_by = static_cast<int>(std::max<uint32_t>(c.card_after_ms, 6000) + 6000);
  assert(s.back_after_ms >= 0 && s.back_after_ms <= back_by);
  assert(s.starts == 1);
  assert(s.silent_ms == 0);
  assert(s.volume_most <= VOLUME + 0.001f);
  assert(s.ended && s.ended_ms >= -2000);
  // With the clock: on time. Without: late by the hold, the start and the wait before going back, at most.
  assert(s.ended_ms <= (clock_in_time ? 3000 : static_cast<int>(c.hold_ms) + 12000));
  assert(s.light_off_at_end);
  assert(ends_with(s.decision, " ended"));
  // The light comes back where the note had it: at the schedule's own level, or where the wind-down had got to.
  assert(s.light_back > s.light_before - 0.01f && s.light_back < s.light_before + 0.01f);
  if (c.wind_down != 0) {
    const uint32_t wind = static_cast<uint32_t>(c.wind_down) * MIN;
    // Restarted in the wind-down, it comes back below the schedule's level; and either way it goes down to the end.
    if (c.restart_after_ms > length - wind + 5000) assert(s.light_back < BRIGHTNESS - 0.005f);
    assert(s.light_winding);
    // Down by the end exactly once the clock has said how long the restart took (looked at up to some seconds before
    // the end); until then by the note's count, which is late by that much and never early.
    const bool corrected = c.clock_after_ms >= 0 && boot_at + static_cast<uint32_t>(c.clock_after_ms) + 10000 < length;
    const int off = s.light_fade_ms - s.light_fade_left_ms;
    assert(off >= -2000 && off <= (corrected ? 2000 : static_cast<int>(c.hold_ms) + 12000));
  }
}
int main(int argc, char **) {
  setvbuf(stdout, nullptr, _IONBF, 0);
  trace = argc == 2;
  const int noon = 12 * 60 + 6, night = 21 * 60 + 30;
  const uint32_t in_wind_down = 182000, middle = 150000, overnight = 200 * MIN + 17000;
  // The run seen on hardware: 12:06 for 5 minutes, a wind-down over its last 3, restarted a minute into it.
  const Case back[] = {
    {"wind-down, Restart button, clock at once", noon, 5, 3, in_wind_down, true, 0, 0},
    {"wind-down, Restart button, clock after 5 s", noon, 5, 3, in_wind_down, true, 0, 5000},
    {"wind-down, Restart button, clock after 30 s", noon, 5, 3, in_wind_down, true, 0, 30000},
    {"wind-down, Restart button, clock after 65 s", noon, 5, 3, in_wind_down, true, 0, 65000},
    {"wind-down, Restart button, clock after 90 s", noon, 5, 3, in_wind_down, true, 0, 90000},
    {"wind-down, Restart button, clock in the last minute", noon, 5, 3, in_wind_down, true, 0, 100000},
    {"wind-down, Restart button, clock never", noon, 5, 3, in_wind_down, true, 0, -1},
    {"wind-down, update held 30 s, clock after 65 s", noon, 5, 3, middle, false, 30000, 65000},
    {"plain middle, Restart button, clock at once", noon, 5, 0, middle, true, 0, 0},
    {"plain middle, Restart button, clock after 5 s", noon, 5, 0, middle, true, 0, 5000},
    {"plain middle, Restart button, clock after 30 s", noon, 5, 0, middle, true, 0, 30000},
    {"plain middle, Restart button, clock after 65 s", noon, 5, 0, middle, true, 0, 65000},
    {"plain middle, Restart button, clock after 90 s", noon, 5, 0, middle, true, 0, 90000},
    {"plain middle, Restart button, clock never", noon, 5, 0, middle, true, 0, -1},
    {"20 s in, Restart button, clock at once", noon, 5, 0, 20000, true, 0, 0},
    {"20 s in, Restart button, clock after 65 s", noon, 5, 0, 20000, true, 0, 65000},
    {"overnight 510 min, update held 40 s, clock at once", night, 510, 0, overnight, false, 40000, 0},
    {"overnight 510 min, update held 40 s, clock after 65 s", night, 510, 0, overnight, false, 40000, 65000},
    {"overnight 510 min, Restart button, clock after 65 s", night, 510, 0, overnight, true, 0, 65000},
    {"overnight 510 min, update held 40 s, clock never", night, 510, 0, overnight, false, 40000, -1},
    // The card is late after the start: the sound waits for it, and for nothing else.
    {"wind-down, card after 20 s, clock at once", noon, 5, 3, in_wind_down, true, 0, 0, 20000},
    {"wind-down, card after 58 s, clock after 65 s", noon, 5, 3, in_wind_down, true, 0, 65000, 58000},
    {"wind-down, card after 58 s, clock after 30 s", noon, 5, 3, in_wind_down, true, 0, 30000, 58000},
    {"overnight, card after 58 s, update, clock after 65 s", night, 510, 0, overnight, false, 40000, 65000, 58000},
  };
  for (const auto &c : back) {
    if (trace) std::printf("%s\n", c.what);
    const Seen s = play_out(c);
    show(c, s);
    expect_back(c, s);
  }
  // Every moment of the run against every delay of the clock, by the button and by an update.
  int swept = 0;
  for (int wind = 0; wind <= 3; wind += 3)
    for (int keep = 0; keep <= 1; keep++)
      for (uint32_t at = 1000; at < 262000; at += (argc > 2 ? 3700 : 14300))
        for (int clock_after : {0, 4000, 9000, 30000, 65000, 90000, 140000, -1}) {
          const Case c{"sweep", noon, 5, wind, at, keep != 0, keep ? 0u : 15000u, clock_after};
          const Seen s = play_out(c);
          if (trace) { std::printf("wind-down %d, %s at %u s, clock after %d ms: ", wind, keep ? "button" : "update", at / 1000, clock_after); show(c, s); }
          expect_back(c, s);
          swept++;
        }
  std::printf("%d moments and delays: all back within seconds, once, and ended when due\n", swept);
  // Turned off by hand, a run stays off: after a restart, and after a power cut, whenever the clock is set.
  const Case off[] = {
    {"off by hand, Restart button, clock at once", noon, 5, 3, in_wind_down, true, 0, 0, 0, true},
    {"off by hand, Restart button, clock after 65 s", noon, 5, 3, in_wind_down, true, 0, 65000, 0, true},
    {"off by hand, update, clock after 30 s", noon, 5, 0, middle, false, 20000, 30000, 0, true},
    {"off by hand, power cut, clock after 5 s", noon, 5, 3, in_wind_down, false, 10000, 5000, 0, true, true},
    {"off by hand, power cut, clock after 65 s", noon, 5, 0, middle, false, 10000, 65000, 0, true, true},
    {"off by hand, overnight, power cut, clock after 65 s", night, 510, 0, overnight, false, 10000, 65000, 0, true, true},
  };
  for (const auto &c : off) {
    if (trace) std::printf("%s\n", c.what);
    const Seen s = play_out(c);
    show(c, s);
    assert(s.back_after_ms < 0 && s.starts == 0 && !s.light_seen_on && s.light_off_at_end);
    // What is told of it after the start, if anything (the last line is told again where it was kept): stopped.
    assert(s.decision.empty() || ends_with(s.decision, " stopped"));
  }
  // A power cut in a run that nobody ended: nothing is kept of what was on, so it is picked up at the first minute
  // the clock is known (and not before), for the time it has left, and ends when it was due.
  const Case cut[] = {
    {"power cut, plain middle, clock after 5 s", noon, 5, 0, 100000, false, 10000, 5000, 0, false, true},
    {"power cut, plain middle, clock after 65 s", noon, 5, 0, 100000, false, 10000, 65000, 0, false, true},
    {"power cut, overnight, clock after 65 s", night, 510, 0, overnight, false, 10000, 65000, 0, false, true},
  };
  for (const auto &c : cut) {
    if (trace) std::printf("%s\n", c.what);
    const Seen s = play_out(c);
    show(c, s);
    const int clock_at = std::max(c.clock_after_ms, 6000);
    assert(s.back_after_ms >= clock_at && s.back_after_ms <= clock_at + 4000);
    assert(s.starts == 1 && s.silent_ms == 0 && s.volume_most <= VOLUME + 0.001f);
    assert(s.ended && s.ended_ms >= -2000 && s.ended_ms <= 3000 && s.light_off_at_end);
    assert(ends_with(s.decision, " ended"));
  }
  { // What Home Assistant is told as moments: the next schedule with its name, and when what is on turns off.
    // Each is told when it changes, not every second.
    preferences = Preferences{}; clock_ms += 200000;
    ResumeRecord note{}; RoutineResume routine{}; MinuteMark mark{}; NoteTime noted{}; ScheduleNote sched{}; RunNote run_note{};
    DecisionNote decided{};
    const uint32_t at = 19 * 60 * MIN;
    true_ms = at - 90000;
    struct Told { std::vector<std::string> said; void publish_state(const std::string &text) { said.push_back(text); } } next, name, off;
    Rig r(&note, &routine, &mark, &noted, &sched, &run_note, &decided, true);
    r.controller.set_next_schedule_sensor(&next); r.controller.set_next_schedule_name_sensor(&name); r.controller.set_turns_off_sensor(&off);
    ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
    ring::When w; w.days = 127; w.hour = 19; w.minute = 0; w.minutes = 10;
    assert(ring::schedule_put(st, -1, fav("Night", "hatch-library:///rain.wav", VOLUME), w) == ring::Result::OK);
    assert(r.controller.replace_stores(st.favorites, st.schedules));
    r.repeat.state = true;
    int index = -1; uint64_t moment = 0;
    // The clock has not been set: nothing is known, and that is told once.
    r.second(); r.second();
    assert(!r.controller.next_schedule(index, moment) && !r.controller.skip_next_schedule());
    assert(next.said == std::vector<std::string>{""} && name.said == std::vector<std::string>{""} && off.said == std::vector<std::string>{""});
    r.controller.mark_clock_set();
    for (int i = 0; i < 7; i++) r.second();
    const uint64_t start = (WALL0 + at) / 1000u;   // 19:00 today
    assert(r.controller.next_schedule(index, moment) && index == 0 && moment == start * 1000u);
    assert(next.said.size() == 2 && next.said.back() == moment_text(start) && name.said.size() == 2 && name.said.back() == "Night");
    assert(off.said.size() == 1);
    // 19:00:30: it has started. The next is tomorrow's, and what is on turns off at 19:10.
    while (true_ms < at + 30000) r.second();
    assert(r.player.playing);
    assert(next.said.size() == 3 && next.said.back() == moment_text(start + 86400) && name.said.size() == 2);
    assert(off.said.size() == 2);
    bool at_its_end = false;
    for (int d = -2; d <= 2; d++) at_its_end = at_its_end || off.said.back() == moment_text(start + 600 + d);
    assert(at_its_end);
    for (int i = 0; i < 90; i++) r.second();       // nothing new to say for a minute and a half
    assert(next.said.size() == 3 && off.said.size() == 2);
    // "Skip Next Schedule": tomorrow's is left out, the one after it is next; a second press leaves that out too.
    assert(r.controller.skip_next_schedule() && r.controller.schedule_store().entries[0].skip == 1);
    for (int i = 0; i < 6; i++) r.second();
    assert(next.said.size() == 4 && next.said.back() == moment_text(start + 2 * 86400));
    assert(r.controller.skip_next_schedule() && r.controller.schedule_store().entries[0].skip == 2);
    assert(r.controller.set_schedule_skip(0, 0));
    for (int i = 0; i < 6; i++) r.second();
    assert(next.said.back() == moment_text(start + 86400));
    // Its ten minutes are over: nothing is set to end.
    while (true_ms < at + 10 * MIN + 30000) r.second();
    assert(!r.player.playing && off.said.size() == 3 && off.said.back().empty());
  }
  std::printf("restart clock: ok\n");
  return 0;
}
