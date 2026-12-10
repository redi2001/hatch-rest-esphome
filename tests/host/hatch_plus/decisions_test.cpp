// What the Hatch says it decided about a schedule (decisions.h): one line for each schedule whose minute comes and
// for what becomes of a run, in the order they were decided, and the last one again after a restart.
#include "hatch_plus.h"
#include "ring_model.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace esphome;
using namespace esphome::hatch_plus;
static const uint32_t MIN = 60000;
// 2026-03-08 and the days after it, as minute_tick() is given a day: year * 512 + day of the year.
static const uint32_t DAY = 2026u * 512u + 67u;
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  explicit Rig(DecisionNote *note = nullptr) {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    controller.set_stock_interaction(true);
    controller.set_resume_uri([this]() { return player.playing ? player.uri : std::string(); });
    controller.add_button("touch", "next", "stop");
    controller.set_decision_store(note);
    controller.setup();
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 20) { clock_ms += 20; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  void tick(int day, int h, int m, uint32_t date) { controller.minute_tick(day, h, m, date); }
  // The lines since the last look, without their count (which is checked apart).
  std::vector<std::string> said() {
    std::vector<std::string> out;
    std::string line;
    while (controller.next_schedule_decision(line)) {
      const unsigned count = static_cast<unsigned>(std::stoul(line));
      assert(count == last_count + 1);
      last_count = count;
      out.push_back(line.substr(line.find(' ') + 1));
    }
    return out;
  }
  unsigned last_count{0};
};
static Favorite fav(const char *uri) {
  FavoriteSpec s;
  s.light_on = true; s.rgbw[0] = 255; s.brightness = 0.3f; s.volume = 0.4f; s.uri = uri; s.name = "Wake";
  Favorite f{};
  assert(favorite_from_spec(s, f));
  return f;
}
// A schedule every day at hour:minute, `minutes` long. Returns its entry.
static int add(Rig &r, int hour, int minute, int minutes, const char *uri = "hatch-library:///wake.wav", const RoutinePlan *plan = nullptr) {
  ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
  ring::When w; w.days = 127; w.hour = hour; w.minute = minute; w.minutes = minutes;
  int entry = -1;
  assert(ring::schedule_put(st, -1, fav(uri), w, &entry) == ring::Result::OK);
  if (plan != nullptr) assert(r.controller.replace_routine(st.favorites, st.schedules, st.schedules.entries[entry].slot, *plan));
  else assert(r.controller.replace_stores(st.favorites, st.schedules));
  return entry;
}
static bool is(const std::vector<std::string> &got, std::vector<std::string> want) {
  if (got != want) {
    for (const auto &line : got) printf("  said: %s\n", line.c_str());
    for (const auto &line : want) printf("  want: %s\n", line.c_str());
  }
  return got == want;
}
int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  {  // The words, the date, the line.
    assert(std::string(decision_word(Decision::STARTED)) == "started" && std::string(decision_word(Decision::STOPPED)) == "stopped");
    assert(std::string(decision_word(Decision::ALARMS_OFF)) == "alarms_off");
    assert(local_date_text(DAY) == "2026-03-08" && local_date_text(2024u * 512u + 60u) == "2024-02-29");
    assert(local_date_text(2026u * 512u + 365u) == "2026-12-31" && local_date_text(0) == "-" && local_date_text(2026u * 512u + 366u) == "-");
    assert(local_date_before(2026u * 512u + 1u) == 2025u * 512u + 365u && local_date_before(2025u * 512u + 1u) == 2024u * 512u + 366u);
    assert(local_date_after(2026u * 512u + 365u) == 2027u * 512u + 1u && local_date_after(2024u * 512u + 365u) == 2024u * 512u + 366u);
    assert(local_date_after(0) == 0 && local_date_before(0) == 0);
    assert(decision_text(ScheduleDecision{12, DAY, 3, 6, 30, Decision::STARTED}) == "12 3 2026-03-08 06:30 started");
    DecisionQueue q;
    for (uint32_t n = 1; n <= 10; n++) q.push(ScheduleDecision{n, DAY, 0, 6, 0, Decision::STARTED});
    ScheduleDecision d{};
    assert(q.size() == 8 && q.pop(d) && d.count == 3);   // the two oldest gave way
  }
  {  // Started at its minute; ended by its own length; nothing said twice for one day.
    preferences = Preferences{}; clock_ms = 10000;
    Rig r; const int e = add(r, 6, 0, 2); r.run(7000);
    assert(e == 0 && r.said().empty());
    r.tick(1, 6, 0, DAY); r.run(3000);
    assert(r.player.playing && is(r.said(), {"0 2026-03-08 06:00 started"}));
    r.tick(1, 6, 0, DAY); r.run(1000);
    assert(r.said().empty());
    r.run(2 * MIN + 5000);
    assert(!r.player.playing && is(r.said(), {"0 2026-03-08 06:00 ended"}));
  }
  {  // Ended by hand: turned off before its end.
    preferences = Preferences{}; clock_ms = 10000;
    Rig r; add(r, 6, 0, 30); r.run(7000);
    r.tick(1, 6, 0, DAY); r.run(3000);
    assert(is(r.said(), {"0 2026-03-08 06:00 started"}));
    r.controller.stop(); r.run(4000);
    assert(is(r.said(), {"0 2026-03-08 06:00 stopped"}));
    // The next day it is a new decision, with that day's date.
    r.tick(2, 6, 0, DAY + 1); r.run(3000);
    assert(is(r.said(), {"0 2026-03-09 06:00 started"}));
    // Something else started by hand takes its place.
    assert(r.controller.play_sound("hatch-library:///other.wav", 0.3f, true)); r.run(4000);
    assert(is(r.said(), {"0 2026-03-09 06:00 stopped"}));
  }
  {  // Skipped this once, as asked; then as usual.
    preferences = Preferences{}; clock_ms = 10000;
    Rig r; add(r, 6, 0, 10); r.run(7000);
    assert(r.controller.set_schedule_skip(0, 1));
    r.tick(1, 6, 0, DAY); r.run(3000);
    assert(!r.player.playing && is(r.said(), {"0 2026-03-08 06:00 skipped"}));
    r.tick(2, 6, 0, DAY + 1); r.run(3000);
    assert(r.player.playing && is(r.said(), {"0 2026-03-09 06:00 started"}));
  }
  {  // A wake-up alarm: not while alarms are off; snoozed by a tap and back; ended by holding the top.
    preferences = Preferences{}; clock_ms = 10000;
    Rig r;
    RoutinePlan alarm{}; alarm.wake_alarm = 1; alarm.snooze_minutes = 9; alarm.first.tap = StepTap::SNOOZE;
    add(r, 6, 0, 30, "hatch-library:///alarm.wav", &alarm); r.run(7000);
    auto settings = r.controller.local_settings();
    settings.alarms_enabled = 0; assert(r.controller.set_local_settings(settings));
    r.tick(1, 6, 0, DAY); r.run(3000);
    assert(!r.player.playing && is(r.said(), {"0 2026-03-08 06:00 alarms_off"}));
    settings.alarms_enabled = 1; assert(r.controller.set_local_settings(settings));
    r.tick(2, 6, 0, DAY + 1); r.run(3000);
    assert(r.player.playing && is(r.said(), {"0 2026-03-09 06:00 started"}));
    r.controller.button_event("touch", true); r.run(60); r.controller.button_event("touch", false); r.run(4000);
    assert(!r.player.playing && is(r.said(), {"0 2026-03-09 06:00 snoozed"}));
    r.run(9 * MIN);
    assert(r.player.playing && is(r.said(), {"0 2026-03-09 06:00 back"}));
    r.controller.stop(); r.run(4000);
    assert(is(r.said(), {"0 2026-03-09 06:00 stopped"}));
  }
  {  // One that waits while something is playing; one whose favourite is gone.
    preferences = Preferences{}; clock_ms = 10000;
    Rig r;
    RoutinePlan waits{}; waits.wait_if_playing = 1;
    add(r, 6, 0, 30); add(r, 6, 5, 30, "hatch-library:///second.wav", &waits); r.run(7000);
    r.tick(1, 6, 0, DAY); r.run(3000);
    assert(is(r.said(), {"0 2026-03-08 06:00 started"}));
    r.tick(1, 6, 5, DAY); r.run(3000);
    assert(is(r.said(), {"1 2026-03-08 06:05 waiting"}));
  }
  {  // Two at one minute: the lowest entry starts, the other is told as second. A run is replaced by the next start.
    preferences = Preferences{}; clock_ms = 10000;
    Rig r; add(r, 6, 0, 30); add(r, 6, 0, 30, "hatch-library:///b.wav"); add(r, 6, 10, 30, "hatch-library:///c.wav"); r.run(7000);
    r.tick(1, 6, 0, DAY); r.run(3000);
    assert(is(r.said(), {"0 2026-03-08 06:00 started", "1 2026-03-08 06:00 second"}));
    r.tick(1, 6, 10, DAY); r.run(3000);
    assert(is(r.said(), {"0 2026-03-08 06:00 stopped", "2 2026-03-08 06:10 started"}));
  }
  {  // Started ahead of its time: early, with the day of its own minute; at that minute, already.
    preferences = Preferences{}; clock_ms = 10000;
    Rig r; add(r, 0, 20, 30); r.run(7000);
    r.tick(1, 23, 50, DAY); r.run(1000);
    r.controller.refresh_local_settings(1, 23 * 60 + 50);
    assert(r.controller.start_next_schedule()); r.run(3000);
    assert(r.player.playing && is(r.said(), {"0 2026-03-09 00:20 early"}));
    r.run(30 * MIN - 5000);
    r.tick(2, 0, 20, DAY + 1); r.run(1000);
    assert(is(r.said(), {"0 2026-03-09 00:20 already"}));
  }
  {  // The last line is kept through a restart and told again, with its count; the count goes on from it.
    preferences = Preferences{}; clock_ms = 10000;
    DecisionNote note{};
    {
      Rig r(&note); add(r, 6, 0, 0); r.run(7000);
      r.tick(1, 6, 0, DAY); r.run(3000);
      std::string line;
      assert(r.controller.next_schedule_decision(line) && line == "1 0 2026-03-08 06:00 started");
    }
    assert(valid_decision_note(note));
    {
      Rig r(&note); r.run(7000);
      std::string line;
      assert(r.controller.next_schedule_decision(line) && line == "1 0 2026-03-08 06:00 started");
      assert(!r.controller.next_schedule_decision(line));
      r.tick(2, 6, 0, DAY + 1); r.run(3000);
      assert(r.controller.next_schedule_decision(line) && line == "2 0 2026-03-09 06:00 started");
    }
    note.last.hour = 77;   // not a line any more: nothing is told from it
    { Rig r(&note); r.run(7000); std::string line; assert(!r.controller.next_schedule_decision(line)); }
  }
  {  // Kept in flash too: an update (the memory comes up laid out by another program) and a power cut (the memory
     // comes up empty) tell the last line again, with its own count, and the count goes on from it. A schedule
     // that runs on through an update therefore reads "started" again, never "unknown" and never a second start.
    for (const bool cut : {false, true}) {
      preferences = Preferences{}; clock_ms = 10000;
      DecisionNote note{};
      {
        Rig r(&note); add(r, 18, 40, 95); r.run(7000);
        r.tick(1, 18, 40, DAY); r.run(3000);
        std::string line;
        assert(r.controller.next_schedule_decision(line) && line == "1 0 2026-03-08 18:40 started");
        r.run(10 * MIN);
        if (cut) preferences.sync();               // flash's own write, a minute or so after the line
        else r.controller.on_shutdown();           // the update's orderly restart
      }
      if (cut) std::memset(&note, 0, sizeof(note));
      else std::memset(&note, 0xA5, sizeof(note));
      clock_ms += 5000;
      Rig r(&note); r.run(7000);
      std::string line;
      assert(r.controller.next_schedule_decision(line) && line == "1 0 2026-03-08 18:40 started");
      assert(!r.controller.next_schedule_decision(line));
      r.tick(2, 18, 40, DAY + 1); r.run(3000);
      std::vector<std::string> lines;
      while (r.controller.next_schedule_decision(line)) lines.push_back(line);
      // The first run's end (it was not gone back to here: no note of what was on), then the next start.
      assert(!lines.empty() && lines.back() == std::to_string(lines.size() + 1) + " 0 2026-03-09 18:40 started");
    }
    // A line made after flash last wrote is still in the memory a restart keeps: the newer of the two is told.
    preferences = Preferences{}; clock_ms = 10000;
    DecisionNote note{};
    {
      Rig r(&note); add(r, 6, 0, 0); r.run(7000);
      r.tick(1, 6, 0, DAY); r.run(3000);
      preferences.sync();
      r.tick(2, 6, 0, DAY + 1); r.run(3000);
      std::string line;
      while (r.controller.next_schedule_decision(line)) {}
      assert(line == "2 0 2026-03-09 06:00 started");
    }
    {
      Rig r(&note); r.run(7000);
      std::string line;
      assert(r.controller.next_schedule_decision(line) && line == "2 0 2026-03-09 06:00 started");
    }
    // The choice itself: whole beats broken, the higher count wins, neither whole is none.
    DecisionNote a{}, b{};
    a.magic = b.magic = DECISION_NOTE_MAGIC;
    a.last = ScheduleDecision{5, DAY, 1, 6, 0, Decision::STARTED};
    b.last = ScheduleDecision{7, DAY, 2, 7, 0, Decision::ENDED};
    a.check = decision_note_check(a); b.check = decision_note_check(b);
    assert(pick_decision_note(a, b).last.count == 7 && pick_decision_note(b, a).last.count == 7);
    DecisionNote broken = b; broken.check ^= 1;
    assert(pick_decision_note(broken, a).last.count == 5 && pick_decision_note(a, broken).last.count == 5);
    assert(!valid_decision_note(pick_decision_note(broken, DecisionNote{})));
  }
  printf("decisions: ok\n");
  return 0;
}
