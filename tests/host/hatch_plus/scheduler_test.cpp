// The Scheduler alone, with a stand-in for the Hatch (no controller, no ESPHome component): a start on the minute,
// a minute that was missed, a power cut, skip then once, an end with its wind-down, a snooze and its return, and a
// restart in the middle of a slow start and of a snooze; what a power cut must not undo, a time without a clock,
// skip and once on every path, the nights the clocks change, a restart in a start's first seconds, a sound started
// by hand. Built for several uptimes (HATCH_TEST_CLOCK_BASE).
#include "scheduler.h"
#include <cassert>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#ifndef HATCH_TEST_CLOCK_BASE
#define HATCH_TEST_CLOCK_BASE 0u
#endif

using namespace esphome::hatch_plus;

namespace {
constexpr uint32_t MINUTE = 60000u;
constexpr uint32_t DATE = 2026u * 512u + 100u;

struct Hatch : Actuator {
  ScheduleBook book{};
  FavoriteStore favorites{};
  Scheduler scheduler{*this, book, favorites};
  uint32_t clock{0};
  uint64_t wall{0};
  bool is_settled{true}, power_cut{false}, on{false}, alarms{true}, apply_ok{true};
  bool has_plan[FAVORITE_COUNT]{};
  RoutinePlan plans[FAVORITE_COUNT]{};
  PlanNow plan{};
  LightNow light{};
  std::vector<int> applied;
  StartHow how{};
  int stops{0}, at_once{0}, minutes_begun{0};
  std::string stop_who;
  std::vector<std::string> notes, shown;
  std::vector<uint32_t> fades, offs;
  LightSnapshot held{};
  int holds{0};

  uint32_t now_ms() const override { return clock + HATCH_TEST_CLOCK_BASE; }
  uint64_t wall_clock() const override { return wall; }
  uint32_t started_ms() const override { return HATCH_TEST_CLOCK_BASE; }
  bool settled() const override { return is_settled; }
  bool may_catch_up() const override { return power_cut; }
  // What is on was started by a person; and the local clock's distance from UTC, which changes at `zone_change`
  // (a moment of the wall clock) from `zone_before` to `zone_after` (utc_offset_code(); all 0: not known).
  bool by_hand{false};
  uint64_t zone_change{0};
  uint8_t zone_before{0}, zone_after{0};
  bool on_by_hand() const override { return by_hand && on; }
  // (`offset_at`, where given, says it instead: a test that has a real timezone.)
  std::function<uint8_t(uint64_t)> offset_at;
  uint8_t utc_offset_at(uint64_t wall_ms) const override { return offset_at ? offset_at(wall_ms) : wall_ms < zone_change ? zone_before : zone_after; }
  void minute_begins(uint32_t, int) override { minutes_begun++; }
  bool apply_favorite(int slot, const StartHow &with) override {
    if (!apply_ok) return false;
    applied.push_back(slot);
    how = with;
    const auto &f = favorites.favorites[slot];
    light.on = f.light_on;
    light.values = LightSnapshot::of_record(f);
    on = true;
    plan = PlanNow{};
    if (has_plan[slot]) {
      plan.slot = slot;
      plan.step = with.start_step;
      plan.snooze_minutes = plans[slot].snooze_minutes;
      plan.extra_count = plans[slot].extra_count;
    }
    return true;
  }
  void stop(const char *who) override {
    stops++;
    stop_who = who != nullptr ? who : "";
    on = light.on = false;
    plan = PlanNow{};
    scheduler.everything_off();
  }
  bool anything_on() const override { return on; }
  bool alarms_enabled() const override { return alarms; }
  bool plan_of(const Favorite &favorite, RoutinePlan &out) override {
    const int slot = static_cast<int>(&favorite - favorites.favorites);
    if (slot < 0 || slot >= static_cast<int>(FAVORITE_COUNT) || !has_plan[slot]) return false;
    out = plans[slot];
    return true;
  }
  PlanNow plan_now() const override { return plan; }
  LightNow light_now() const override { return light; }
  void fade_light(const LightSnapshot &to, uint32_t ms) override {
    light.values = to;
    light.on = true;
    fades.push_back(ms);
  }
  void set_light(const LightSnapshot &to, uint32_t) override {
    held = to;
    holds++;
    light.values = to;
    light.on = true;
  }
  std::vector<CutNote> cuts;  // what was written to flash, in order
  void keep_cut_note(const CutNote &note) override { cuts.push_back(note); }
  void fade_light_off(uint32_t ms) override {
    light.on = false;
    offs.push_back(ms);
  }
  void light_at_once() override { at_once++; }
  bool store_schedules(const ScheduleBook &next) override {
    if (!valid_schedule_book(next)) return false;
    for (size_t i = 0; i < SCHEDULE_COUNT; i++)
      if (!same_schedule_time(book.entries[i], next.entries[i])) scheduler.entry_changing(i);
    book = next;
    return true;
  }
  std::string favorite_label(int slot) override { return "favourite " + std::to_string(slot + 1); }
  void note(const char *, const char *what) override { notes.push_back(what); }
  void show(const char *text) override { shown.push_back(text); }

  void favorite(int slot, float brightness = 0.5f) {
    auto &f = favorites.favorites[slot];
    f = Favorite{};
    f.used = 1;
    f.light_on = 1;
    f.red = f.green = f.blue = 1.0f;
    f.color_brightness = 1.0f;
    f.brightness = brightness;
    f.volume = 0.3f;
    f.flags = FLAG_STOCK_SCALE;
  }
  void alarm(int slot, int snooze) {
    favorite(slot);
    set_routine_reference(favorites.favorites[slot], 0);
    has_plan[slot] = true;
    plans[slot] = RoutinePlan{};
    plans[slot].wake_alarm = 1;
    plans[slot].snooze_minutes = static_cast<uint8_t>(snooze);
  }
  Schedule at(int hour, int minute, int slot, int minutes) {
    Schedule s{};
    s.used = 1;
    s.days = 127;
    s.hour = static_cast<uint8_t>(hour);
    s.minute = static_cast<uint8_t>(minute);
    s.slot = static_cast<uint8_t>(slot);
    s.minutes = static_cast<uint16_t>(minutes);
    return s;
  }
  // The clock's tick for a minute of DATE + `day` (Monday first).
  void tick(int hour, int minute, int day = 0) {
    scheduler.set_local_time(2 + day, hour * 60 + minute);
    scheduler.minute_tick(2 + day, hour, minute, DATE + static_cast<uint32_t>(day));
  }
  std::vector<Decision> decisions() {
    std::vector<Decision> out;
    ScheduleDecision d{};
    while (scheduler.next_decision(d)) out.push_back(d.what);
    return out;
  }
};
uint32_t near(uint32_t value, uint32_t want, uint32_t slack = 2) { return value + slack >= want && value <= want + slack; }

void on_the_minute() {
  Hatch h;
  h.favorite(2);
  assert(h.scheduler.put_schedule(0, h.at(7, 0, 2, 30)));
  h.tick(6, 59);
  assert(h.applied.empty() && h.scheduler.active_schedule() == -1 && h.scheduler.off_in_ms() == 0);
  h.clock += MINUTE;
  h.tick(7, 0);
  assert(h.applied == std::vector<int>{2} && h.scheduler.active_schedule() == 0);
  assert(h.scheduler.off_in_ms() == 30 * MINUTE && h.scheduler.end_set());
  assert(h.decisions() == std::vector<Decision>{Decision::STARTED});
  assert(h.notes.size() == 1 && h.notes[0] == "Started favourite 3 (07:00)");
  // The same minute a second time (the clock set back within it) does not start it again.
  h.tick(7, 0);
  assert(h.applied.size() == 1);
  // An entry that is not valid is refused, and nothing is stored.
  assert(!h.scheduler.put_schedule(1, h.at(24, 0, 2, 30)) && !h.book.entries[1].used);
  assert(h.minutes_begun == 3);
}

void missed_minute() {
  Hatch h;
  MinuteMark mark{};
  h.scheduler.set_minute_mark_store(&mark);
  h.favorite(1);
  assert(h.scheduler.put_schedule(0, h.at(7, 5, 1, 30)));
  h.tick(7, 4);
  assert(h.applied.empty() && valid_minute_mark(mark));
  // Ten minutes without a tick (a restart covered them): the schedule is started for the time it has left.
  h.clock += 10 * MINUTE;
  h.tick(7, 14);
  assert(h.applied == std::vector<int>{1});
  assert(h.scheduler.off_in_ms() == 21 * MINUTE);
  assert(h.decisions() == std::vector<Decision>{Decision::STARTED});
  // Missed by more than its own length, it is not started at all.
  Hatch late;
  MinuteMark late_mark{};
  late.scheduler.set_minute_mark_store(&late_mark);
  late.favorite(1);
  assert(late.scheduler.put_schedule(0, late.at(7, 5, 1, 5)));
  late.tick(7, 4);
  late.clock += 10 * MINUTE;
  late.tick(7, 14);
  assert(late.applied.empty() && late.decisions() == std::vector<Decision>{Decision::MISSED});
}

void power_cut() {
  Hatch h;
  h.power_cut = true;
  h.favorite(4);
  assert(h.scheduler.put_schedule(0, h.at(19, 0, 4, 120)));
  // Not while the start is still settling: the next minute then.
  h.is_settled = false;
  h.tick(19, 40);
  assert(h.applied.empty());
  h.is_settled = true;
  h.clock += MINUTE;
  h.tick(19, 41);
  assert(h.applied == std::vector<int>{4} && h.scheduler.off_in_ms() == 79 * MINUTE);
  assert(h.decisions() == std::vector<Decision>{Decision::STARTED});
  // Only once.
  h.stop(nullptr);
  h.clock += MINUTE;
  h.tick(19, 42);
  assert(h.applied.size() == 1);
}

void skip_then_once() {
  Hatch h;
  h.favorite(0);
  Schedule s = h.at(6, 0, 0, 0);
  s.skip = 1;
  s.once = 1;
  assert(h.scheduler.put_schedule(3, s));
  h.tick(6, 0, 0);
  assert(h.applied.empty() && h.book.entries[3].skip == 0 && h.book.entries[3].once == 1);
  assert(h.decisions() == std::vector<Decision>{Decision::SKIPPED});
  h.clock += 1440 * MINUTE;
  h.tick(6, 0, 1);
  assert(h.applied == std::vector<int>{0} && h.book.entries[3].paused == 1 && h.book.entries[3].once == 0);
  assert(h.scheduler.off_in_ms() == 0);  // no length: it stays on
  assert(h.decisions() == std::vector<Decision>{Decision::STARTED});
  h.clock += 1440 * MINUTE;
  h.tick(6, 0, 2);
  assert(h.applied.size() == 1 && h.decisions().empty());
}

void end_with_wind_down() {
  Hatch h;
  h.favorite(5);
  Schedule s = h.at(20, 0, 5, 10);
  s.fade_out = 3;
  assert(h.scheduler.put_schedule(0, s));
  h.tick(20, 0);
  assert(h.applied.size() == 1 && h.light.on);
  h.decisions();
  h.clock += 7 * MINUTE - 10;
  h.scheduler.loop();
  assert(h.offs.empty() && !h.scheduler.winding_down());
  h.clock += 20;
  h.scheduler.loop();
  assert(h.offs.size() == 1 && near(h.offs[0], 3 * MINUTE - 10) && h.scheduler.winding_down() && h.stops == 0);
  // The note of the light in a wind-down: where it has got to, not "off".
  h.clock += 90000;
  ResumeRecord r{};
  assert(h.scheduler.note_light(r) == 3 * MINUTE && r.light_on == 1 && r.brightness > 0.2f && r.brightness < 0.3f);
  // "A little longer" puts the end off, and the wind-down begins again before the new end.
  assert(h.scheduler.put_off_end(5) && !h.scheduler.winding_down());
  assert(near(h.scheduler.off_in_ms(), 5 * MINUTE + 90000 - 10));
  h.light.on = true;
  h.clock += 5 * MINUTE + 90000;
  h.scheduler.loop();
  assert(h.stops == 1 && h.stop_who == "its schedule" && !h.scheduler.end_set() && h.scheduler.off_in_ms() == 0);
  assert(h.decisions() == std::vector<Decision>{Decision::ENDED});
  // A timer from an app has no wind-down; turned off by hand it is "stopped", not "ended".
  Hatch t;
  t.favorite(5);
  assert(t.scheduler.put_schedule(0, t.at(20, 0, 5, 10)));
  t.tick(20, 0);
  t.stop(nullptr);
  t.scheduler.loop();
  assert(t.decisions() == (std::vector<Decision>{Decision::STARTED, Decision::STOPPED}));
  t.scheduler.set_local_time(2, 20 * 60 + 5);  // no schedule begins in this minute or the next
  t.scheduler.off_after(2);
  assert(t.scheduler.off_in_ms() == 2 * MINUTE);
  t.clock += 2 * MINUTE;
  t.scheduler.loop();
  assert(t.stops == 2 && t.offs.empty());
}

void snooze_and_return() {
  Hatch h;
  h.alarm(6, 5);
  assert(h.scheduler.put_schedule(1, h.at(6, 30, 6, 60)));
  h.tick(6, 30);
  assert(h.applied.size() == 1 && h.scheduler.snooze_minutes() == 5);
  h.alarms = false;
  assert(h.scheduler.snooze_minutes() == 0);
  h.alarms = true;
  h.clock += 2 * MINUTE;
  assert(h.scheduler.snooze() && h.stops == 1 && h.scheduler.snoozed() && h.scheduler.active_schedule() == -1);
  assert(h.shown == std::vector<std::string>{"Snoo"} && h.scheduler.off_in_ms() == 0);
  // What is left of the snooze, in whole minutes rounded up; while the alarm rings it is 0.
  assert(h.scheduler.snoozed_minutes_left() == 5 && h.scheduler.snooze_minutes() == 0);
  h.clock += 1;
  assert(h.scheduler.snoozed_minutes_left() == 5);
  h.clock += MINUTE;
  assert(h.scheduler.snoozed_minutes_left() == 4);
  h.clock += 4 * MINUTE - 2;
  assert(h.scheduler.snoozed_minutes_left() == 1);
  h.clock -= 5 * MINUTE - 1;
  h.scheduler.loop();
  assert(h.decisions() == (std::vector<Decision>{Decision::STARTED, Decision::SNOOZED}));
  assert(!h.scheduler.snooze());  // nothing is on to snooze
  h.clock += 5 * MINUTE - 1;
  h.scheduler.loop();
  assert(h.applied.size() == 1);
  h.clock += 1;
  h.scheduler.loop();
  assert(h.applied.size() == 2 && h.how.returning_alarm && h.how.light_fade_ms == 0 && !h.scheduler.snoozed());
  assert(h.scheduler.active_schedule() == 1 && h.scheduler.off_in_ms() == 53 * MINUTE);
  assert(h.decisions() == std::vector<Decision>{Decision::BACK});
  assert(h.scheduler.snoozed_minutes_left() == 0 && h.scheduler.snooze_minutes() == 5);
  // Snoozed again and then turned off: it does not come back.
  assert(h.scheduler.snooze());
  h.stop(nullptr);
  h.clock += 10 * MINUTE;
  h.scheduler.loop();
  assert(h.applied.size() == 2 && !h.scheduler.snoozed() && h.scheduler.snoozed_minutes_left() == 0);
}

// The end of a run that a restart interrupted is told like any other: the run is kept in a note of its own.
void end_told_after_restart() {
  auto line = [](Hatch &h) {
    ScheduleDecision d{};
    assert(h.scheduler.next_decision(d));
    return d;
  };
  // Gone back to: its own end is "ended", and the line names the minute and the day the run was for.
  RunNote run{};
  {
    Hatch h;
    h.scheduler.set_run_store(&run);
    h.favorite(2);
    assert(h.scheduler.put_schedule(3, h.at(19, 0, 2, 30)));
    h.tick(19, 0);
    assert(valid_run_note(run) && run.entry == 3 && run.hour == 19 && run.minute == 0 && run.local_date == DATE);
  }
  {
    Hatch h;  // the next start
    h.scheduler.set_run_store(&run);
    h.favorite(2);
    h.book.entries[3] = h.at(19, 0, 2, 30);
    h.on = true;
    h.scheduler.resume_end(20 * MINUTE);
    h.scheduler.restore_run(2);
    assert(h.scheduler.active_schedule() == 3);
    h.scheduler.loop();
    // No line was kept from before the restart (no store here): the run is told again, with count 0.
    const auto again = line(h);
    assert(again.what == Decision::STARTED && again.count == 0 && again.entry == 3 && again.hour == 19 && again.local_date == DATE);
    assert(h.decisions().empty());
    h.clock += 20 * MINUTE;
    h.scheduler.loop();
    h.scheduler.loop();
    const auto d = line(h);
    assert(d.what == Decision::ENDED && d.entry == 3 && d.hour == 19 && d.minute == 0 && d.local_date == DATE);
    assert(h.decisions().empty() && !valid_run_note(run));
  }
  // Gone back to and then turned off by hand: "stopped".
  {
    Hatch h;
    h.scheduler.set_run_store(&run);
    h.favorite(2);
    assert(h.scheduler.put_schedule(3, h.at(19, 0, 2, 0)));
    h.tick(19, 0);
    h.decisions();
    Hatch next;
    next.scheduler.set_run_store(&run);
    next.favorite(2);
    next.book.entries[3] = next.at(19, 0, 2, 0);
    next.scheduler.restore_run(2);
    next.scheduler.loop();
    assert(next.decisions() == std::vector<Decision>{Decision::STARTED});
    next.stop(nullptr);
    next.scheduler.loop();
    assert(next.decisions() == std::vector<Decision>{Decision::STOPPED} && !valid_run_note(run));
    // A third start finds no run to go on with.
    Hatch third;
    third.scheduler.set_run_store(&run);
    third.scheduler.restore_run(2);
    third.scheduler.loop();
    assert(third.decisions().empty() && third.scheduler.active_schedule() == -1);
  }
  // Not gone back to (nothing came back, or another favourite did): the restart stopped it.
  for (int back : {-1, 5}) {
    Hatch h;
    h.scheduler.set_run_store(&run);
    h.favorite(2);
    assert(h.scheduler.put_schedule(3, h.at(19, 0, 2, 30)));
    h.tick(19, 0);
    Hatch next;
    next.scheduler.set_run_store(&run);
    next.favorite(2);
    next.book.entries[3] = next.at(19, 0, 2, 30);
    next.scheduler.restore_run(back);
    assert(next.decisions() == std::vector<Decision>{Decision::STOPPED} && next.scheduler.active_schedule() == -1 && !valid_run_note(run));
  }
  // With its alarm snoozed: the run goes on through the restart, comes back, and its end is told.
  {
    ScheduleNote snoozed{};
    Hatch h;
    h.scheduler.set_run_store(&run);
    h.scheduler.set_schedule_note_store(&snoozed);
    h.alarm(6, 9);
    assert(h.scheduler.put_schedule(1, h.at(6, 30, 6, 0)));
    h.tick(6, 30);
    assert(h.scheduler.snooze());
    ResumeRecord none{};
    h.scheduler.note_schedule(none);
    Hatch next;
    next.scheduler.set_run_store(&run);
    next.scheduler.set_schedule_note_store(&snoozed);
    next.alarm(6, 9);
    next.book.entries[1] = next.at(6, 30, 6, 0);
    next.scheduler.restore_snooze();
    next.scheduler.restore_run(-1);
    next.scheduler.loop();
    assert(next.decisions() == std::vector<Decision>{Decision::SNOOZED} && next.scheduler.snoozed_minutes_left() == 9);
    next.clock = 9 * MINUTE;
    next.scheduler.loop();
    assert(next.decisions() == std::vector<Decision>{Decision::BACK});
    next.stop(nullptr);
    next.scheduler.loop();
    assert(next.decisions() == std::vector<Decision>{Decision::STOPPED});
  }
  // A note that is not whole is no run.
  {
    RunNote bad{};
    bad.magic = RUN_NOTE_MAGIC;
    bad.entry = 3;
    Hatch h;
    h.scheduler.set_run_store(&bad);
    h.favorite(2);
    h.book.entries[3] = h.at(19, 0, 2, 30);
    h.scheduler.restore_run(2);
    assert(h.decisions().empty() && h.scheduler.active_schedule() == -1);
  }
}

void restart_mid_run() {
  // In a slow start of the light, with an end coming.
  ScheduleNote kept{};
  ResumeRecord r{};
  {
    Hatch h;
    h.scheduler.set_schedule_note_store(&kept);
    h.favorite(2, 0.8f);
    Schedule s = h.at(6, 0, 2, 45);
    s.fade_in = 10;
    assert(h.scheduler.put_schedule(0, s));
    h.tick(6, 0);
    assert(h.how.light_fade_ms == 10 * MINUTE && h.how.sound_ramp_ms == 0);
    h.clock += 4 * MINUTE;
    r.light_on = 1;
    h.light.values.to_record(r);
    assert(h.scheduler.note_light(r) == 0);
    r.off_in_ms = h.scheduler.off_in_ms();
    r.magic = RESUME_MAGIC;
    r.check = resume_check(r);
    h.scheduler.note_schedule(r);
    assert(valid_schedule_note(kept) && kept.light_ms == 10 * MINUTE && kept.light_gone_ms == 4 * MINUTE && kept.snooze_set == 0);
    assert(r.off_in_ms == 41 * MINUTE && slow_start_noted(r, kept));
  }
  {
    Hatch h;  // the next start: its clock begins again
    h.scheduler.set_schedule_note_store(&kept);
    h.favorite(2, 0.8f);
    assert(h.scheduler.hold_slow_light(r, kept) && h.holds == 1 && h.held.brightness > 0.01f && h.held.brightness < 0.8f);
    h.light.on = true;
    h.light.values = LightSnapshot::of_record(r);
    h.scheduler.resume_begins();
    h.scheduler.resume_slow_light(kept.light_ms, kept.light_gone_ms);
    h.scheduler.resume_end(r.off_in_ms);
    h.scheduler.mark_restored();
    h.scheduler.resume_wind_down(0, h.now_ms());
    assert(h.scheduler.off_in_ms() == 41 * MINUTE && h.scheduler.end_as_restored());
    // The restart took half a minute that nobody counted.
    assert(h.scheduler.shift_by_gap(30000) && h.scheduler.off_in_ms() == 41 * MINUTE - 30000);
    assert(!h.scheduler.shift_by_gap(30000));  // once
    // The slow start goes on being noted from where it was.
    h.clock += MINUTE;
    h.scheduler.note_schedule(r);
    assert(valid_schedule_note(kept) && kept.light_gone_ms == 5 * MINUTE);
    h.clock += 41 * MINUTE;
    h.scheduler.loop();
    assert(h.stops == 1);
  }
  // With an alarm snoozed.
  ScheduleNote snoozed{};
  {
    Hatch h;
    h.scheduler.set_schedule_note_store(&snoozed);
    h.alarm(6, 9);
    assert(h.scheduler.put_schedule(1, h.at(6, 30, 6, 0)));
    h.tick(6, 30);
    assert(h.scheduler.snooze());
    h.clock += 4 * MINUTE;
    ResumeRecord none{};
    h.scheduler.note_schedule(none);
    assert(valid_schedule_note(snoozed) && snoozed.snooze_set == 1 && snoozed.snooze_left_ms == 5 * MINUTE && snoozed.snooze_schedule == 1);
  }
  {
    Hatch h;
    h.scheduler.set_schedule_note_store(&snoozed);
    h.alarm(6, 9);
    h.book.entries[1] = h.at(6, 30, 6, 0);
    h.clock = 6000;  // the start's own seconds are not added to the wait
    h.scheduler.restore_snooze();
    assert(h.scheduler.snoozed() && h.notes.size() == 1);
    h.clock = 5 * MINUTE - 1;
    h.scheduler.loop();
    assert(h.applied.empty());
    h.clock = 5 * MINUTE;
    h.scheduler.loop();
    assert(h.applied == std::vector<int>{6} && h.how.returning_alarm && h.scheduler.active_schedule() == 1);
    assert(snoozed.magic == 0);  // spent before the alarm starts
  }
}
// ---- What a power cut must not undo (CutNote) ------------------------------------------------------
// The Hatch as a power cut leaves it: the book and the favourites as they were, and the record flash kept.
void after_cut(Hatch &next, const Hatch &before) {
  next.power_cut = true;
  next.book = before.book;
  next.favorites = before.favorites;
  for (size_t i = 0; i < FAVORITE_COUNT; i++) {
    next.has_plan[i] = before.has_plan[i];
    next.plans[i] = before.plans[i];
  }
  if (!before.cuts.empty()) next.scheduler.set_cut_note(before.cuts.back());
}
void ended_by_hand_and_power_cut() {
  { // Brahms from 19:00 for two hours, turned off by hand at 19:40, a blip at 20:10: it stays off.
    Hatch h;
    h.favorite(4);
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 4, 120)));
    h.tick(19, 0);
    h.clock += 40 * MINUTE;
    h.stop(nullptr);
    h.scheduler.loop();
    assert(h.decisions() == (std::vector<Decision>{Decision::STARTED, Decision::STOPPED}));
    assert(h.cuts.size() == 1 && h.cuts[0].what == CutWhat::ENDED && h.cuts[0].entry == 0 && h.cuts[0].local_date == DATE);
    h.scheduler.loop();
    assert(h.cuts.size() == 1);  // one write for the stop, and no more
    Hatch cut;
    after_cut(cut, h);
    cut.tick(20, 10);
    assert(cut.applied.empty() && cut.decisions().empty());
    // The next evening's run is another run: a cut then picks it up.
    Hatch tomorrow;
    after_cut(tomorrow, h);
    tomorrow.tick(20, 10, 1);
    assert(tomorrow.applied == std::vector<int>{4} && tomorrow.scheduler.off_in_ms() == 50 * MINUTE);
  }
  { // Its own end, and another schedule taking over, write nothing.
    Hatch h;
    h.favorite(4);
    h.favorite(5);
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 4, 30)) && h.scheduler.put_schedule(1, h.at(19, 10, 5, 10)));
    h.tick(19, 0);
    h.clock += 10 * MINUTE;
    h.tick(19, 10);
    h.scheduler.loop();
    h.clock += 10 * MINUTE;
    h.scheduler.set_local_time(2, 19 * 60 + 20);
    h.scheduler.loop();
    h.scheduler.loop();
    assert(h.decisions() == (std::vector<Decision>{Decision::STARTED, Decision::STOPPED, Decision::STARTED, Decision::ENDED}));
    assert(h.cuts.empty());
  }
  { // Left out as asked at 19:00; the cut at 19:30 does not start it after all, and takes no second skip.
    Hatch h;
    h.favorite(4);
    Schedule s = h.at(19, 0, 4, 120);
    s.skip = 2;
    assert(h.scheduler.put_schedule(0, s));
    h.tick(19, 0);
    assert(h.applied.empty() && h.book.entries[0].skip == 1 && h.cuts.size() == 1 && h.cuts[0].what == CutWhat::ENDED);
    Hatch cut;
    after_cut(cut, h);
    cut.tick(19, 30);
    assert(cut.applied.empty() && cut.book.entries[0].skip == 1 && cut.decisions().empty());
  }
  { // A skip still asked for, and the power out over the schedule's minute: the skip is used on it.
    Hatch h;
    h.favorite(4);
    Schedule s = h.at(19, 0, 4, 120);
    s.skip = 1;
    assert(h.scheduler.put_schedule(0, s));
    Hatch cut;
    after_cut(cut, h);
    cut.tick(19, 30);
    assert(cut.applied.empty() && cut.book.entries[0].skip == 0);
    assert(cut.decisions() == std::vector<Decision>{Decision::SKIPPED} && cut.cuts.size() == 1);
  }
  { // "Not tomorrow" asked for while tonight's run is on: a cut picks tonight's up, and the skip stays for tomorrow.
    Hatch h;
    h.favorite(4);
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 4, 120)));
    h.tick(19, 0);
    assert(h.scheduler.set_schedule_skip(0, 1));
    assert(h.cuts.size() == 1 && h.cuts[0].what == CutWhat::RUN_ON);
    assert(h.scheduler.set_schedule_skip(0, 1) && h.cuts.size() == 1);  // said again: nothing written
    Hatch cut;
    after_cut(cut, h);
    cut.tick(19, 30);
    assert(cut.applied == std::vector<int>{4} && cut.book.entries[0].skip == 1 && cut.scheduler.off_in_ms() == 90 * MINUTE);
  }
  { // Picked up after a cut, one that runs once has had its run.
    Hatch h;
    h.favorite(4);
    Schedule s = h.at(19, 0, 4, 120);
    s.once = 1;
    assert(h.scheduler.put_schedule(0, s));
    Hatch cut;
    after_cut(cut, h);
    cut.tick(19, 30);
    assert(cut.applied == std::vector<int>{4} && cut.book.entries[0].paused == 1 && cut.book.entries[0].once == 0);
  }
  { // Started ahead of its time, turned off, and started at its own minute after all: the note of the stop is not
    // about the run that is on now, and a cut picks that one up.
    Hatch h;
    h.favorite(4);
    assert(h.scheduler.put_schedule(0, h.at(19, 30, 4, 120)));
    h.tick(19, 0);
    assert(h.scheduler.start_next_schedule());
    h.stop(nullptr);
    h.scheduler.loop();
    assert(h.cuts.size() == 1 && h.cuts[0].what == CutWhat::ENDED);
    h.clock += 30 * MINUTE;
    h.tick(19, 30);
    assert(h.applied.size() == 2 && h.cuts.size() == 2 && !valid_cut_note(h.cuts[1]));
    Hatch cut;
    after_cut(cut, h);
    cut.tick(20, 0);
    assert(cut.applied == std::vector<int>{4} && cut.scheduler.off_in_ms() == 90 * MINUTE);
  }
  { // What is not picked up is told: a routine of several steps as missed, a wake alarm with alarms off as that.
    Hatch h;
    h.alarm(6, 5);
    h.plans[6].wake_alarm = 0;
    h.plans[6].snooze_minutes = 0;
    h.plans[6].extra_count = 1;
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 6, 120)));
    Hatch cut;
    after_cut(cut, h);
    cut.tick(19, 30);
    assert(cut.applied.empty() && cut.decisions() == std::vector<Decision>{Decision::MISSED});
    Hatch a;
    a.alarm(6, 5);
    assert(a.scheduler.put_schedule(0, a.at(6, 0, 6, 30)));
    Hatch off;
    after_cut(off, a);
    off.alarms = false;
    off.tick(6, 10);
    assert(off.applied.empty() && off.decisions() == std::vector<Decision>{Decision::ALARMS_OFF});
  }
}

// ---- A minute that was not looked at ----------------------------------------------------------------
void minutes_without_a_clock() {
  // A crash at 05:50, the clock known again later. One rule: at most half an hour late and inside its length it
  // starts for what is left; otherwise it is told as missed. (One that stays on: up to MISSED_MINUTES_MAX late.)
  struct Case { int minutes, back_at, left; Decision said; } cases[] = {
      {30, 6 * 60 + 20, 10, Decision::STARTED},  {15, 6 * 60 + 20, 0, Decision::MISSED},  {120, 6 * 60 + 30, 90, Decision::STARTED},
      {120, 6 * 60 + 31, 0, Decision::MISSED},   {120, 7 * 60 + 30, 0, Decision::MISSED}, {120, 9 * 60, 0, Decision::MISSED},
      {720, 7 * 60 + 40, 0, Decision::MISSED},   {0, 6 * 60 + 10, 0, Decision::STARTED},  {0, 6 * 60 + 20, 0, Decision::MISSED}};
  for (const auto &c : cases) {
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    assert(h.scheduler.put_schedule(0, h.at(6, 0, 1, c.minutes)));
    h.tick(5, 50);
    Hatch next;  // the restart: the mark is all that is left
    next.scheduler.set_minute_mark_store(&mark);
    next.book = h.book;
    next.favorites = h.favorites;
    next.tick(c.back_at / 60, c.back_at % 60);
    assert(next.decisions() == std::vector<Decision>{c.said});
    assert(next.applied.size() == (c.said == Decision::STARTED ? 1u : 0u));
    assert(next.scheduler.off_in_ms() == static_cast<uint32_t>(c.left) * MINUTE);
    // And not a second time at the next look.
    next.clock += MINUTE;
    next.tick((c.back_at + 1) / 60, (c.back_at + 1) % 60);
    assert(next.decisions().empty());
  }
  { // Over midnight: the decision names the day the minute was on.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    assert(h.scheduler.put_schedule(0, h.at(23, 55, 1, 60)));
    h.tick(23, 50);
    h.clock += 30 * MINUTE;
    h.tick(0, 20, 1);
    ScheduleDecision d{};
    assert(h.scheduler.next_decision(d) && d.what == Decision::STARTED && d.local_date == DATE && d.hour == 23 && d.minute == 55);
    assert(h.scheduler.off_in_ms() == 35 * MINUTE);
  }
}

uint64_t utc(int minute_of_day);
// ---- How late a schedule may start --------------------------------------------------------------------
// The Hatch as a restart leaves it: the mark, the book and the favourites are all that is kept.
void restarted(Hatch &next, const Hatch &before, MinuteMark &mark) {
  next.scheduler.set_minute_mark_store(&mark);
  next.book = before.book;
  next.favorites = before.favorites;
  for (size_t i = 0; i < FAVORITE_COUNT; i++) {
    next.has_plan[i] = before.has_plan[i];
    next.plans[i] = before.plans[i];
  }
}
void late_start_bounds() {
  { // The night's restart at 02:02 with the network down, the clock set at 07:40: the wake of 06:00 (two hours
    // long) does not start an hour and forty minutes late. It is told as missed, and the next day it starts.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    assert(h.scheduler.put_schedule(0, h.at(6, 0, 1, 120)));
    h.tick(2, 2);
    Hatch next;
    restarted(next, h, mark);
    next.tick(7, 40);
    assert(next.applied.empty() && next.decisions() == std::vector<Decision>{Decision::MISSED} && !next.scheduler.end_set());
    next.clock += 1340 * MINUTE;
    next.tick(6, 0, 1);
    assert(next.applied == std::vector<int>{1} && next.decisions() == std::vector<Decision>{Decision::STARTED});
  }
  { // A wake alarm: ten minutes late at most, whatever its length.
    for (const int back : {6 * 60 + 10, 6 * 60 + 11}) {
      Hatch h;
      MinuteMark mark{};
      h.scheduler.set_minute_mark_store(&mark);
      h.alarm(6, 5);
      assert(h.scheduler.put_schedule(0, h.at(6, 0, 6, 60)));
      h.tick(5, 50);
      Hatch next;
      restarted(next, h, mark);
      next.tick(back / 60, back % 60);
      const bool starts = back == 6 * 60 + 10;
      assert(next.applied.size() == (starts ? 1u : 0u));
      assert(next.decisions() == std::vector<Decision>{starts ? Decision::STARTED : Decision::MISSED});
      if (starts) assert(next.scheduler.off_in_ms() == 50 * MINUTE);
    }
  }
  { // What a person started since is not replaced by a late start; on its own minute a schedule starts over it as ever.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    h.favorite(2);
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 1, 120)) && h.scheduler.put_schedule(1, h.at(19, 30, 2, 60)));
    h.tick(18, 50);
    Hatch next;
    restarted(next, h, mark);
    next.on = next.by_hand = true;       // a favourite started at the Hatch while it had no clock
    next.tick(19, 10);
    assert(next.applied.empty() && next.decisions() == std::vector<Decision>{Decision::MISSED});
    next.clock += 20 * MINUTE;
    next.tick(19, 30);
    assert(next.applied == std::vector<int>{2} && next.decisions() == std::vector<Decision>{Decision::STARTED});
  }
  { // Several were missed: the latest that may start does, once; the earlier ones are told as missed, in their order.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    for (int slot = 1; slot <= 4; slot++) h.favorite(slot);
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 1, 120)) && h.scheduler.put_schedule(1, h.at(19, 10, 2, 120)) &&
           h.scheduler.put_schedule(2, h.at(19, 20, 3, 5)) && h.scheduler.put_schedule(3, h.at(18, 0, 4, 600)));
    h.tick(17, 50);
    Hatch next;
    restarted(next, h, mark);
    next.tick(19, 26);
    // 18:00: more than half an hour late. 19:00 and 19:10 both could start: 19:10 does. 19:20: its five minutes are over.
    assert(next.applied == std::vector<int>{2} && next.scheduler.active_schedule() == 1 && next.scheduler.off_in_ms() == 104 * MINUTE);
    ScheduleDecision d{};
    std::vector<std::pair<int, Decision>> said;
    while (next.scheduler.next_decision(d)) said.push_back({d.entry, d.what});
    assert(said == (std::vector<std::pair<int, Decision>>{{3, Decision::MISSED}, {0, Decision::MISSED}, {2, Decision::MISSED}, {1, Decision::STARTED}}));
  }
  { // A schedule of the present minute comes before any late one: one start, not two back to back.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    h.favorite(2);
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 1, 120)) && h.scheduler.put_schedule(1, h.at(19, 20, 2, 60)));
    h.tick(18, 50);
    Hatch next;
    restarted(next, h, mark);
    next.tick(19, 20);
    assert(next.applied == std::vector<int>{2} && next.scheduler.off_in_ms() == 60 * MINUTE);
    assert(next.decisions() == (std::vector<Decision>{Decision::MISSED, Decision::STARTED}));
  }
  { // No further back than a day: a mark from the day before yesterday is no use, and one from yesterday morning
    // has each schedule told once, the last day's.
    assert(missed_minutes(MinuteMark{}, DATE, 10, false) == 0);
    MinuteMark old{};
    set_minute_mark(old, DATE, 5, 2);
    assert(missed_minutes(old, DATE + 1, 1439, false) == REPLAY_MINUTES_MAX && missed_minutes(old, DATE + 2, 0, false) == 0);
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    assert(h.scheduler.put_schedule(0, h.at(12, 0, 1, 600)));
    h.tick(6, 0);
    Hatch next;
    restarted(next, h, mark);
    next.tick(20, 0, 1);                 // a day and fourteen hours on
    assert(next.applied.empty());
    ScheduleDecision d{};
    assert(next.scheduler.next_decision(d) && d.what == Decision::MISSED && d.local_date == DATE + 1 && !next.scheduler.next_decision(d));
  }
}
// The first reading of the clock after a start is wrong, and is put right a moment later.
void clock_set_twice() {
  { // Six hours ahead (the zone came after the clock): at "12:00" the wake of 06:00 is long over and is not started;
    // the lullaby of 11:45 is fifteen minutes late by that clock, and that cannot be known better. Put right to
    // 06:00, the day's schedules are still to come, and come: 06:00 on the minute, 11:45 at 11:45.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    h.favorite(2);
    h.favorite(3);
    assert(h.scheduler.put_schedule(0, h.at(6, 0, 1, 120)) && h.scheduler.put_schedule(1, h.at(11, 45, 2, 60)) &&
           h.scheduler.put_schedule(2, h.at(9, 0, 3, 30)));
    h.tick(5, 58);
    Hatch next;
    restarted(next, h, mark);
    next.wall = utc(12 * 60);
    next.tick(12, 0);
    assert(next.applied == std::vector<int>{2});          // only what is within half an hour of that reading
    assert(next.decisions() == (std::vector<Decision>{Decision::MISSED, Decision::MISSED, Decision::STARTED}));
    next.clock += 20000;
    next.tick(6, 0);                                     // the same wall clock, now read in its zone
    assert(next.applied == (std::vector<int>{2, 1}) && next.scheduler.active_schedule() == 0 && next.scheduler.off_in_ms() == 120 * MINUTE);
    next.clock += 180 * MINUTE;
    next.scheduler.loop();
    next.tick(9, 0);
    next.clock += 165 * MINUTE;
    next.scheduler.loop();
    next.tick(11, 45);
    assert(next.applied == (std::vector<int>{2, 1, 3, 2}));
  }
  { // Set by hand on the page two hours behind (05:00), then the network's time (07:00) while the Hatch runs: a
    // clock set anew replays nothing, and the schedules after it start on their minutes.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    h.favorite(2);
    assert(h.scheduler.put_schedule(0, h.at(5, 30, 1, 30)) && h.scheduler.put_schedule(1, h.at(7, 15, 2, 30)));
    h.tick(5, 0);
    h.clock += MINUTE;
    h.tick(7, 0);
    assert(h.applied.empty() && h.decisions().empty());
    h.clock += 15 * MINUTE;
    h.tick(7, 15);
    assert(h.applied == std::vector<int>{2} && h.decisions() == std::vector<Decision>{Decision::STARTED});
  }
  { // The hour summer time gives back is not a clock set anew: what ran in it does not run again (clock_change_nights()).
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(2);
    assert(h.scheduler.put_schedule(0, h.at(1, 30, 2, 10)));
    h.wall = utc(6 * 60 + 30);
    h.tick(1, 30);
    h.clock += 29 * MINUTE;
    h.wall = utc(6 * 60 + 59);
    h.tick(1, 59);
    h.clock += MINUTE;
    h.wall = utc(7 * 60);
    h.tick(1, 0);
    h.clock += 30 * MINUTE;
    h.wall = utc(7 * 60 + 30);
    h.tick(1, 30);
    assert(h.applied.size() == 1);
  }
}
// The timezone is changed while the Hatch runs (Scheduler::clock_moved()): by its people, or because Home Assistant
// reported another. Nothing starts twice, nothing is passed over without being told, and what is on ends when it
// would have.
void timezone_changed() {
  const uint8_t central = utc_offset_code(utc(600), 600 - 360), eastern = utc_offset_code(utc(600), 600 - 300);
  { // Put forward seven hours ten minutes into a bedtime of two hours. The bedtime goes on and ends 110 minutes
    // from now. Of what the clock went over: the hour-long schedule of 01:40 is thirty minutes late and starts for
    // the thirty it has left; the one of 23:00, long over, is told as missed. Then the day goes on as usual.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    h.favorite(2);
    h.favorite(3);
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 1, 120)) && h.scheduler.put_schedule(1, h.at(23, 0, 2, 20)));
    h.tick(19, 0);
    h.clock += 10 * MINUTE;
    h.tick(19, 10);
    assert(h.applied == std::vector<int>{1} && h.scheduler.off_in_ms() == 110 * MINUTE);
    h.scheduler.clock_moved();
    h.clock += 1000;
    h.tick(2, 10, 1);
    assert(h.applied == std::vector<int>{1} && h.scheduler.active_schedule() == 0 && near(h.scheduler.off_in_ms(), 110 * MINUTE - 1000));
    assert(h.decisions() == (std::vector<Decision>{Decision::STARTED, Decision::MISSED}));
    assert(h.scheduler.put_schedule(2, h.at(1, 40, 3, 60)));
    Hatch again;  // the same change with a schedule half an hour back in what the clock went over
    MinuteMark mark2{};
    again.scheduler.set_minute_mark_store(&mark2);
    again.favorite(1);
    again.favorite(3);
    assert(again.scheduler.put_schedule(0, again.at(19, 0, 1, 120)) && again.scheduler.put_schedule(2, again.at(1, 40, 3, 60)));
    again.tick(19, 0);
    again.clock += 10 * MINUTE;
    again.tick(19, 10);
    again.scheduler.clock_moved();
    again.tick(2, 10, 1);
    assert(again.applied == (std::vector<int>{1, 3}) && again.scheduler.active_schedule() == 2 && again.scheduler.off_in_ms() == 30 * MINUTE);
    // Without the word that the timezone changed, a clock put forward that far goes through nothing (a clock set anew).
    Hatch silent;
    MinuteMark mark3{};
    silent.scheduler.set_minute_mark_store(&mark3);
    silent.favorite(1);
    silent.favorite(3);
    assert(silent.scheduler.put_schedule(0, silent.at(19, 0, 1, 120)) && silent.scheduler.put_schedule(2, silent.at(1, 40, 3, 60)));
    silent.tick(19, 0);
    silent.clock += 10 * MINUTE;
    silent.tick(19, 10);
    silent.tick(2, 10, 1);
    assert(silent.applied == std::vector<int>{1});
  }
  { // Put back two hours, ten minutes into an hour-long bedtime. It goes on and ends fifty minutes from now. When
    // the clock comes to 19:00 a second time that day, the bedtime does not start again; the schedule of 18:00,
    // which that day has not had, starts on its minute.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    h.favorite(2);
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 1, 60)) && h.scheduler.put_schedule(1, h.at(18, 0, 2, 5)));
    h.tick(17, 59);
    h.clock += MINUTE;
    h.tick(18, 0);
    h.clock += 60 * MINUTE;
    h.tick(19, 0);
    h.clock += 10 * MINUTE;
    h.tick(19, 10);
    assert(h.applied == (std::vector<int>{2, 1}));
    h.scheduler.clock_moved();
    h.tick(17, 10);
    assert(h.applied.size() == 2 && h.scheduler.active_schedule() == 0 && h.scheduler.off_in_ms() == 50 * MINUTE);
    h.clock += 50 * MINUTE;
    h.scheduler.loop();
    h.tick(18, 0);
    assert(h.applied.size() == 2 && !h.on);            // 18:00 was had today, and the bedtime ended at its time
    h.clock += 60 * MINUTE;
    h.tick(19, 0);
    assert(h.applied.size() == 2);                      // not a second time
    h.clock += 1380 * MINUTE;
    h.tick(18, 0, 1);
    h.clock += 60 * MINUTE;
    h.tick(19, 0, 1);
    assert(h.applied == (std::vector<int>{2, 1, 2, 1}));  // the next day as ever
  }
  { // Put back before a schedule the day has not had: it starts on its minute, once.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 1, 60)));
    h.tick(21, 30);
    h.scheduler.clock_moved();
    h.tick(18, 30);
    h.clock += 30 * MINUTE;
    h.tick(19, 0);
    h.tick(19, 0);
    assert(h.applied == std::vector<int>{1} && h.decisions() == std::vector<Decision>{Decision::STARTED});
  }
  { // The change lands on a schedule's minute: 17:58 becomes 19:00. The schedule of 19:00 starts as on its minute,
    // whole, and once.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 1, 60)));
    h.tick(17, 58);
    h.clock += 30000;
    h.scheduler.clock_moved();
    h.tick(19, 0);
    assert(h.applied == std::vector<int>{1} && h.scheduler.off_in_ms() == 60 * MINUTE);
    h.clock += 1000;
    h.tick(19, 0);
    assert(h.applied.size() == 1 && h.decisions() == std::vector<Decision>{Decision::STARTED});
  }
  { // The change comes in the minute a schedule started in, and the clock still reads a minute of its own: the
    // schedule of the old 19:00 is on, the one of the new 20:00 starts over it on its minute, each once.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    h.favorite(2);
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 1, 60)) && h.scheduler.put_schedule(1, h.at(20, 0, 2, 30)));
    h.tick(19, 0);
    h.clock += 20000;
    h.scheduler.clock_moved();
    h.tick(20, 0);
    assert(h.applied == (std::vector<int>{1, 2}) && h.scheduler.active_schedule() == 1);
    assert(h.decisions().size() >= 2);
    h.clock += 23 * 60 * MINUTE;
    h.tick(19, 0, 1);
    assert(h.applied == (std::vector<int>{1, 2, 1}));
  }
  { // Exactly an hour forward (US Central to Eastern at 18:30) is not the hour summer time skips: the two-hour
    // bedtime of 19:00 is half an hour late by the new clock and gets the ninety minutes it has left, with the
    // Hatch running on and with a restart between the change and the next look at the clock alike.
    for (const bool restart : {false, true}) {
      Hatch h;
      MinuteMark mark{};
      h.scheduler.set_minute_mark_store(&mark);
      h.favorite(1);
      assert(h.scheduler.put_schedule(0, h.at(19, 0, 1, 120)));
      h.zone_before = h.zone_after = central;
      h.wall = utc(30);  // 18:30 at UTC-6
      h.tick(18, 30);
      assert(mark.reserved == central);
      h.scheduler.clock_moved();
      Hatch next;
      Hatch &now = restart ? next : h;
      if (restart) restarted(next, h, mark);
      now.zone_before = now.zone_after = eastern;
      now.clock += 2000;
      now.wall = utc(30) + 2000;
      now.tick(19, 30);
      assert(now.applied == std::vector<int>{1} && now.scheduler.off_in_ms() == 90 * MINUTE - 2000);
      assert(now.decisions() == std::vector<Decision>{Decision::STARTED});
    }
  }
  { // Exactly an hour back, a minute after a bedtime started, is not the hour summer time gives back either way:
    // it does not start again at the second 19:00.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 1, 30)));
    h.zone_before = h.zone_after = eastern;
    h.wall = utc(0);
    h.tick(19, 0);
    h.scheduler.clock_moved();
    h.zone_before = h.zone_after = central;
    h.clock += MINUTE;
    h.wall = utc(1);
    h.tick(18, 1);
    h.clock += 59 * MINUTE;
    h.scheduler.loop();
    h.wall = utc(60);
    h.tick(19, 0);
    assert(h.applied.size() == 1);
  }
}
// A restart across the night the clocks change, with the Hatch knowing where its zone changes.
void restart_over_a_clock_change() {
  const uint8_t cst = utc_offset_code(utc(600), 600 - 360), cdt = utc_offset_code(utc(600), 600 - 300);
  { // Summer time ends at 02:00 (07:00 UTC). The mark is 01:50 (UTC-5), the Hatch is back at 02:05 (UTC-6), 75
    // minutes on. The schedule of 02:00 is five minutes late (its minute came after the change), with 25 to go;
    // the one of 01:52 (before the change, by the clock as it then stood) is 73 minutes late, and over.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    h.favorite(2);
    assert(h.scheduler.put_schedule(0, h.at(2, 0, 1, 30)));
    h.wall = utc(6 * 60 + 50);
    h.tick(1, 50);
    Hatch next;
    restarted(next, h, mark);
    next.zone_change = utc(7 * 60); next.zone_before = cdt; next.zone_after = cst;
    next.wall = utc(8 * 60 + 5);
    next.tick(2, 5);
    assert(next.applied == std::vector<int>{1} && next.scheduler.off_in_ms() == 25 * MINUTE);
    assert(next.decisions() == std::vector<Decision>{Decision::STARTED});
  }
  { // The same night, the Hatch back at 01:20 (UTC-6): the hour-long schedule of 00:55 is 85 minutes late.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(2);
    assert(h.scheduler.put_schedule(0, h.at(0, 55, 2, 100)));
    h.wall = utc(5 * 60 + 50);
    h.tick(0, 50);
    Hatch next;
    restarted(next, h, mark);
    next.zone_change = utc(7 * 60); next.zone_before = cdt; next.zone_after = cst;
    next.wall = utc(7 * 60 + 20);
    next.tick(1, 20);
    assert(next.applied.empty() && next.decisions() == std::vector<Decision>{Decision::MISSED});
  }
  { // Summer time begins at 02:00 (08:00 UTC). The mark is 01:50 (UTC-6), the Hatch is back at 03:10 (UTC-5),
    // twenty minutes on. 01:55 is fifteen minutes late; 03:05 five; 02:30, whose minute never came, starts as on
    // its minute. Each alone, so that each is seen to start.
    struct Case { int hour, minute, left; } cases[] = {{1, 55, 45}, {3, 5, 55}, {2, 30, 60}};
    for (const auto &c : cases) {
      Hatch h;
      MinuteMark mark{};
      h.scheduler.set_minute_mark_store(&mark);
      h.favorite(1);
      assert(h.scheduler.put_schedule(0, h.at(c.hour, c.minute, 1, 60)));
      h.wall = utc(7 * 60 + 50);
      h.tick(1, 50);
      Hatch next;
      restarted(next, h, mark);
      next.zone_change = utc(8 * 60); next.zone_before = cst; next.zone_after = cdt;
      next.wall = utc(8 * 60 + 10);
      next.tick(3, 10);
      assert(next.applied == std::vector<int>{1} && next.scheduler.off_in_ms() == static_cast<uint32_t>(c.left) * MINUTE);
    }
  }
}
// ---- A timer set by hand ends a run ----------------------------------------------------------------------
void hand_timer_and_power_cut() {
  // The lullaby from 19:00 for two hours; at 19:15 a person sets "off in 30 minutes"; it ends at 19:45. A blip at
  // 20:00 does not bring the lullaby back until 21:00: the timer's end is a hand's.
  Hatch h;
  h.favorite(4);
  assert(h.scheduler.put_schedule(0, h.at(19, 0, 4, 120)));
  h.tick(19, 0);
  h.clock += 15 * MINUTE;
  h.scheduler.off_after(30);
  h.clock += 30 * MINUTE;
  h.scheduler.loop();
  assert(h.stops == 1 && h.stop_who == "a timer");
  h.scheduler.loop();
  assert(h.decisions() == (std::vector<Decision>{Decision::STARTED, Decision::ENDED}));
  assert(h.cuts.size() == 1 && h.cuts[0].what == CutWhat::ENDED && h.cuts[0].entry == 0);
  Hatch cut;
  after_cut(cut, h);
  cut.tick(20, 0);
  assert(cut.applied.empty());
  // Its own end at 21:00 writes nothing, as before.
  Hatch own;
  own.favorite(4);
  assert(own.scheduler.put_schedule(0, own.at(19, 0, 4, 120)));
  own.tick(19, 0);
  own.clock += 120 * MINUTE;
  own.scheduler.loop();
  own.scheduler.loop();
  assert(own.stop_who == "its schedule" && own.cuts.empty());
}
// After a power cut a wake alarm rings only within ten minutes of its minute; a night's sound comes back however
// far in it is.
void power_cut_alarm() {
  for (const int at : {6 * 60 + 10, 6 * 60 + 11}) {
    Hatch a;
    a.alarm(6, 5);
    assert(a.scheduler.put_schedule(0, a.at(6, 0, 6, 60)));
    Hatch cut;
    after_cut(cut, a);
    cut.tick(at / 60, at % 60);
    const bool rings = at == 6 * 60 + 10;
    assert(cut.applied.size() == (rings ? 1u : 0u) && cut.decisions() == std::vector<Decision>{rings ? Decision::STARTED : Decision::MISSED});
  }
  Hatch n;
  n.favorite(4);
  assert(n.scheduler.put_schedule(0, n.at(19, 0, 4, 720)));
  Hatch cut;
  after_cut(cut, n);
  cut.tick(1, 0, 1);
  assert(cut.applied == std::vector<int>{4} && cut.scheduler.off_in_ms() == 360 * MINUTE);
}

// ---- Skip and once on every path ---------------------------------------------------------------------
void skip_and_once_everywhere() {
  // A skip is used up by the schedule's minute, whatever else would have been decided about it.
  enum What { ALARMS_OFF, WAITING, EMPTY, MISSED, SECOND };
  for (What what : {ALARMS_OFF, WAITING, EMPTY, MISSED, SECOND}) {
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.alarm(6, 5);
    h.favorite(2);
    if (what == WAITING) {
      h.plans[6].wake_alarm = 0;
      h.plans[6].snooze_minutes = 0;
      h.plans[6].wait_if_playing = 1;
      h.on = true;
    }
    if (what == ALARMS_OFF) h.alarms = false;
    if (what == SECOND) assert(h.scheduler.put_schedule(0, h.at(6, 30, 2, 20)));
    Schedule s = h.at(6, 30, 6, 20);
    s.skip = 1;
    assert(h.scheduler.put_schedule(1, s));
    if (what == EMPTY) h.favorites.favorites[6] = Favorite{};
    h.tick(6, 0);
    h.clock += (what == MISSED ? 60 : 30) * MINUTE;
    if (what == MISSED) h.tick(7, 0);
    else h.tick(6, 30);
    assert(h.book.entries[1].skip == 0);
    const auto said = h.decisions();
    assert(said.back() == Decision::SKIPPED && h.applied.size() == (what == SECOND ? 1u : 0u));
  }
  { // Started ahead of its time: that was its one run. A skip is left for its own minute, which uses it up.
    Hatch h;
    h.favorite(3);
    Schedule s = h.at(19, 30, 3, 60);
    s.once = 1;
    s.skip = 1;
    assert(h.scheduler.put_schedule(0, s));
    h.tick(19, 0);
    assert(h.scheduler.start_next_schedule() && h.applied == std::vector<int>{3});
    assert(h.book.entries[0].paused == 1 && h.book.entries[0].once == 0 && h.book.entries[0].skip == 1);
    assert(h.decisions() == std::vector<Decision>{Decision::EARLY});
  }
  { // Without "once": at its own minute the early start still stands (ALREADY), and the skip is used up with it.
    Hatch h;
    h.favorite(3);
    Schedule s = h.at(19, 30, 3, 60);
    s.skip = 1;
    assert(h.scheduler.put_schedule(0, s));
    h.tick(19, 0);
    assert(h.scheduler.start_next_schedule());
    h.clock += 30 * MINUTE;
    h.tick(19, 30);
    assert(h.applied.size() == 1 && h.book.entries[0].skip == 0);
    assert(h.decisions() == (std::vector<Decision>{Decision::EARLY, Decision::ALREADY}));
    // Turned off again before its minute, the skip is what counts there.
    Hatch off;
    off.favorite(3);
    assert(off.scheduler.put_schedule(0, s));
    off.tick(19, 0);
    assert(off.scheduler.start_next_schedule());
    off.stop(nullptr);
    off.scheduler.loop();
    off.clock += 30 * MINUTE;
    off.tick(19, 30);
    assert(off.applied.size() == 1 && off.book.entries[0].skip == 0);
    assert(off.decisions() == (std::vector<Decision>{Decision::EARLY, Decision::STOPPED, Decision::SKIPPED}));
  }
  { // Started late after a restart, one that runs once has had its run; told as missed, it has not.
    for (int length : {30, 5}) {
      Hatch h;
      MinuteMark mark{};
      h.scheduler.set_minute_mark_store(&mark);
      h.favorite(1);
      Schedule s = h.at(7, 5, 1, length);
      s.once = 1;
      assert(h.scheduler.put_schedule(0, s));
      h.tick(7, 4);
      h.clock += 10 * MINUTE;
      h.tick(7, 14);
      assert(h.book.entries[0].paused == (length == 30 ? 1 : 0) && h.book.entries[0].once == (length == 30 ? 0 : 1));
    }
  }
}

// ---- The older setter keeps what it does not name ------------------------------------------------------
void set_schedule_keeps_the_rest() {
  Hatch h;
  h.favorite(2);
  Schedule s = h.at(19, 0, 2, 60);
  s.paused = 1;
  s.skip = 2;
  s.once = 1;
  s.fade_in = 10;
  s.fade_out = 5;
  s.sound_in = 3;
  s.sunrise = 1;
  assert(h.scheduler.put_schedule(0, s));
  // Another time and other days, as an app that stores a schedule again to move it.
  assert(h.scheduler.set_schedule(0, 62, 19, 30, 2, 45));
  const auto &e = h.book.entries[0];
  assert(e.hour == 19 && e.minute == 30 && e.days == 62 && e.minutes == 45);
  assert(e.paused == 1 && e.skip == 2 && e.once == 1 && e.fade_in == 10 && e.fade_out == 5 && e.sound_in == 3 && e.sunrise == 1);
  // A paused schedule moved to this very minute does not run.
  h.tick(19, 30);
  assert(h.applied.empty());
  // The setters still change each of them.
  assert(h.scheduler.set_schedule_paused(0, false) && h.scheduler.set_schedule_skip(0, 0) && h.scheduler.set_schedule_options(0, 0, false) &&
         h.scheduler.set_schedule_fades(0, 0, 0) && h.scheduler.set_schedule_sunrise(0, false));
  assert(e.paused == 0 && e.skip == 0 && e.once == 0 && e.fade_in == 0 && e.fade_out == 0 && e.sound_in == 0 && e.sunrise == 0);
  // An empty entry gets a schedule without options, not paused.
  assert(h.scheduler.set_schedule(1, 127, 6, 0, 2, 0) && h.book.entries[1].paused == 0 && h.book.entries[1].fade_in == 0);
}

// ---- The night the clocks change ----------------------------------------------------------------------
// The wall clock (UTC) for a minute of the day there; the local time is given to the tick beside it.
uint64_t utc(int minute_of_day) { return (1800000000000ULL / 86400000ULL + 1) * 86400000ULL + static_cast<uint64_t>(minute_of_day) * MINUTE; }
// ---- A start made late in its minute ends by the clock ----------------------------------------------
// The first look at the clock after a power cut or a restart is seldom on the second. The end is the schedule's
// minute plus its length all the same, and the slow light, the slow sound and the wind-down are counted from that
// minute too.
void ends_by_the_clock() {
  assert(ms_into_minute(0, 100) == 0 && ms_into_minute(utc(100) + 40000, 100) == 40000);
  assert(ms_into_minute(utc(100) + 40000, 101) == 0 && ms_into_minute(utc(99) + 59900, 100) == 0);  // not that minute
  assert(ms_into_minute(utc(100) + 40000, 100 + 330) == 40000 && ms_into_minute(utc(100) + 40000, 1440) == 0);
  { // 15 minutes from 11:34; the power goes and is back, and the clock is known again at 11:34:40: the schedule is
    // on again and ends at 11:49:00, not 15 minutes from now.
    Hatch h;
    h.favorite(4);
    assert(h.scheduler.put_schedule(0, h.at(11, 34, 4, 15)));
    h.wall = utc(11 * 60 + 34);
    h.tick(11, 34);
    assert(h.scheduler.off_in_ms() == 15 * MINUTE);
    Hatch cut;
    after_cut(cut, h);
    cut.wall = utc(11 * 60 + 34) + 40000;
    cut.tick(11, 34);
    assert(cut.applied == std::vector<int>{4} && cut.scheduler.active_schedule() == 0);
    assert(cut.scheduler.off_in_ms() == 15 * MINUTE - 40000);
    assert(cut.decisions() == std::vector<Decision>{Decision::STARTED});
    // 20 s later, at 11:35:00, 14 minutes are left; it ends at 11:49:00 and not a moment before.
    cut.clock += 20000;
    cut.wall += 20000;
    cut.tick(11, 35);
    assert(cut.applied.size() == 1 && cut.scheduler.off_in_ms() == 14 * MINUTE);
    cut.clock += 14 * MINUTE - 1;
    cut.scheduler.loop();
    assert(cut.stops == 0);
    cut.clock += 1;
    cut.scheduler.loop();
    assert(cut.stops == 1 && cut.stop_who == "its schedule");
  }
  { // A long cut: two hours from 19:00, the clock known again at 20:47:25. The end is 21:00:00.
    Hatch h;
    h.favorite(4);
    Schedule s = h.at(19, 0, 4, 120);
    s.fade_out = 5;
    assert(h.scheduler.put_schedule(0, s));
    Hatch cut;
    after_cut(cut, h);
    cut.wall = utc(20 * 60 + 47) + 25000;
    cut.tick(20, 47);
    assert(cut.applied == std::vector<int>{4} && cut.scheduler.off_in_ms() == 13 * MINUTE - 25000);
    // The wind-down begins five minutes before that end.
    cut.clock += 8 * MINUTE - 25000 - 10;
    cut.scheduler.loop();
    assert(cut.offs.empty());
    cut.clock += 20;
    cut.scheduler.loop();
    assert(cut.offs.size() == 1 && near(cut.offs[0], 5 * MINUTE - 10));
  }
  { // Picked up in its last minute, it has the rest of that minute.
    Hatch h;
    h.favorite(4);
    assert(h.scheduler.put_schedule(0, h.at(19, 0, 4, 15)));
    Hatch cut;
    after_cut(cut, h);
    cut.wall = utc(19 * 60 + 14) + 50000;
    cut.tick(19, 14);
    assert(cut.applied == std::vector<int>{4} && cut.scheduler.off_in_ms() == 10000);
  }
  { // Turned off by hand before the cut, it stays off, whatever second the clock comes back on.
    Hatch h;
    h.favorite(4);
    assert(h.scheduler.put_schedule(0, h.at(11, 34, 4, 15)));
    h.tick(11, 34);
    h.stop(nullptr);
    h.scheduler.loop();
    Hatch cut;
    after_cut(cut, h);
    cut.wall = utc(11 * 60 + 36) + 40000;
    cut.tick(11, 36);
    assert(cut.applied.empty());
  }
  { // A minute that a restart covered: started late, and the end is its minute plus its length; the light's slow
    // start and the sound's have what is left of theirs.
    MinuteMark mark{};
    Hatch h;
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(1);
    Schedule s = h.at(7, 5, 1, 30);
    s.fade_in = 10;
    s.sound_in = 4;
    assert(h.scheduler.put_schedule(0, s));
    h.wall = utc(7 * 60 + 4);
    h.tick(7, 4);
    Hatch next;
    restarted(next, h, mark);
    next.wall = utc(7 * 60 + 7) + 30000;
    next.tick(7, 7);
    assert(next.applied == std::vector<int>{1} && next.scheduler.off_in_ms() == 28 * MINUTE - 30000);
    assert(next.how.light_fade_ms == 8 * MINUTE - 30000 && next.how.sound_ramp_ms == 2 * MINUTE - 30000);
  }
  { // On its own minute, looked at 40 s in (the Hatch was starting): the same end.
    Hatch h;
    h.favorite(1);
    assert(h.scheduler.put_schedule(0, h.at(7, 5, 1, 30)));
    h.wall = utc(7 * 60 + 5) + 40000;
    h.tick(7, 5);
    assert(h.scheduler.off_in_ms() == 30 * MINUTE - 40000);
    // One that stays on has no end to move.
    Hatch stay;
    stay.favorite(1);
    assert(stay.scheduler.put_schedule(0, stay.at(7, 5, 1, 0)));
    stay.wall = utc(7 * 60 + 5) + 40000;
    stay.tick(7, 5);
    assert(stay.applied.size() == 1 && stay.scheduler.off_in_ms() == 0 && !stay.scheduler.end_set());
  }
  { // The wall clock not in the minute that is looked at (it was set between the two readings): counted from now.
    Hatch h;
    h.favorite(1);
    assert(h.scheduler.put_schedule(0, h.at(7, 5, 1, 30)));
    h.wall = utc(7 * 60 + 4) + 59000;
    h.tick(7, 5);
    assert(h.scheduler.off_in_ms() == 30 * MINUTE);
  }
  { // Started ahead of its time, its end stays its minute plus its length as before.
    Hatch h;
    h.favorite(4);
    assert(h.scheduler.put_schedule(0, h.at(19, 30, 4, 60)));
    h.wall = utc(19 * 60) + 20000;
    h.tick(19, 0);
    assert(h.scheduler.start_next_schedule() && h.scheduler.off_in_ms() == 90 * MINUTE);
  }
  { // A start that a restart cut short is begun again: with the time known, its end is by the clock too.
    RunNote run{};
    Hatch h;
    h.scheduler.set_run_store(&run);
    h.favorite(2);
    assert(h.scheduler.put_schedule(3, h.at(19, 0, 2, 30)));
    h.tick(19, 0);
    RunNote note = run;
    Hatch next;
    next.scheduler.set_run_store(&note);
    next.book = h.book;
    next.favorites = h.favorites;
    next.wall = utc(19 * 60 + 2) + 15000;
    next.scheduler.set_local_time(2, 19 * 60 + 2);
    assert(next.scheduler.begin_again() && next.scheduler.off_in_ms() == 28 * MINUTE - 15000);
  }
}
void clock_change_nights() {
  assert(utc_offset_code(0, 100) == 0 && clock_shift_minutes(0, 40) == 0);
  assert(clock_shift_minutes(utc_offset_code(utc(7 * 60 + 59), 1 * 60 + 59), utc_offset_code(utc(8 * 60), 3 * 60)) == 60);
  assert(clock_shift_minutes(utc_offset_code(utc(6 * 60 + 59), 1 * 60 + 59), utc_offset_code(utc(7 * 60), 1 * 60)) == -60);
  assert(clock_shift_minutes(utc_offset_code(utc(600), 600), utc_offset_code(utc(600), 600 + 330)) == 0);  // another timezone
  { // Summer time begins: 01:59 (UTC-6) is followed by 03:00 (UTC-5). The schedule of 02:30 has no minute of its
    // own: it starts when the hour is skipped, once, as on its minute (its whole length, its whole slow light).
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(2);
    Schedule s = h.at(2, 30, 2, 20);
    s.fade_in = 10;
    assert(h.scheduler.put_schedule(0, s));
    h.wall = utc(7 * 60 + 59);
    h.tick(1, 59);
    h.clock += MINUTE;
    h.wall = utc(8 * 60);
    h.tick(3, 0);
    assert(h.applied == std::vector<int>{2} && h.how.light_fade_ms == 10 * MINUTE && h.scheduler.off_in_ms() == 20 * MINUTE);
    assert(h.decisions() == std::vector<Decision>{Decision::STARTED} && h.notes.back() == "Started favourite 3 (02:30)");
    h.clock += MINUTE;
    h.wall = utc(8 * 60 + 1);
    h.tick(3, 1);
    assert(h.applied.size() == 1 && h.decisions().empty());
  }
  { // One due just before the change, and a restart over it: back at 03:01, four minutes after 01:57 by any clock
    // that ran. The schedule of 01:58 is three minutes late, not sixty-three.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(2);
    assert(h.scheduler.put_schedule(0, h.at(1, 58, 2, 30)));
    h.wall = utc(7 * 60 + 57);
    h.tick(1, 57);
    Hatch next;
    next.scheduler.set_minute_mark_store(&mark);
    next.book = h.book;
    next.favorites = h.favorites;
    next.wall = utc(8 * 60 + 1);
    next.tick(3, 1);
    assert(next.applied == std::vector<int>{2} && next.scheduler.off_in_ms() == 27 * MINUTE);
    assert(next.decisions() == std::vector<Decision>{Decision::STARTED});
  }
  { // Summer time ends: 01:59 (UTC-5) is followed by 01:00 (UTC-6). What ran in the first hour does not run again
    // in the second, and nothing counts as missed.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(2);
    assert(h.scheduler.put_schedule(0, h.at(1, 30, 2, 10)));
    h.wall = utc(6 * 60 + 29);
    h.tick(1, 29);
    h.clock += MINUTE;
    h.wall = utc(6 * 60 + 30);
    h.tick(1, 30);
    assert(h.applied.size() == 1);
    h.clock += 29 * MINUTE;
    h.wall = utc(6 * 60 + 59);
    h.scheduler.loop();
    h.tick(1, 59);
    h.clock += MINUTE;
    h.wall = utc(7 * 60);
    h.tick(1, 0);
    h.clock += 30 * MINUTE;
    h.wall = utc(7 * 60 + 30);
    h.tick(1, 30);
    assert(h.applied.size() == 1);
    h.scheduler.loop();
    assert(h.decisions() == (std::vector<Decision>{Decision::STARTED, Decision::ENDED}));
  }
  { // And a restart over that change: the mark is 00:50 (UTC-5), the Hatch is back at 01:20 (UTC-6), ninety minutes
    // on. The hour-long schedule of 00:55 is 85 minutes late and over, not 25 minutes late with 35 to go.
    Hatch h;
    MinuteMark mark{};
    h.scheduler.set_minute_mark_store(&mark);
    h.favorite(2);
    assert(h.scheduler.put_schedule(0, h.at(0, 55, 2, 60)));
    h.wall = utc(5 * 60 + 50);
    h.tick(0, 50);
    Hatch next;
    next.scheduler.set_minute_mark_store(&mark);
    next.book = h.book;
    next.favorites = h.favorites;
    next.wall = utc(7 * 60 + 20);
    next.tick(1, 20);
    assert(next.applied.empty() && next.decisions() == std::vector<Decision>{Decision::MISSED});
  }
}

// ---- A brightness button in a plain slow light ----------------------------------------------------------
void button_in_a_slow_light() {
  Hatch h;
  h.favorite(2, 0.8f);
  Schedule s = h.at(6, 0, 2, 45);
  s.fade_in = 20;
  assert(h.scheduler.put_schedule(0, s));
  h.tick(6, 0);
  h.clock += 5 * MINUTE;
  // The light reads as where the fade ends; it is put where the fade has got to.
  assert(h.light.values.brightness == 0.8f);
  h.scheduler.settle_slow_light();
  assert(h.holds == 1 && h.light.values.brightness > 0.01f && h.light.values.brightness < 0.6f);
  // Once: the slow start is over, and the light is the person's from here.
  h.scheduler.settle_slow_light();
  assert(h.holds == 1);
  ScheduleNote kept{};
  h.scheduler.set_schedule_note_store(&kept);
  ResumeRecord r{};
  r.light_on = 1;
  h.light.values.to_record(r);
  r.magic = RESUME_MAGIC;
  r.check = resume_check(r);
  h.scheduler.note_schedule(r);
  assert(!valid_schedule_note(kept));
  // With no slow start under way nothing is touched.
  Hatch plain;
  plain.favorite(2, 0.8f);
  assert(plain.scheduler.put_schedule(0, plain.at(6, 0, 2, 45)));
  plain.tick(6, 0);
  plain.scheduler.settle_slow_light();
  assert(plain.holds == 0);
}

// ---- A sound started by hand over a schedule ------------------------------------------------------------
void sound_by_hand() {
  { // The run is over with its end and its wind-down, and is told as stopped; a later schedule still takes over.
    Hatch h;
    h.favorite(2);
    h.favorite(3);
    Schedule s = h.at(20, 0, 2, 60);
    s.fade_out = 10;
    assert(h.scheduler.put_schedule(0, s) && h.scheduler.put_schedule(1, h.at(21, 30, 3, 30)));
    h.tick(20, 0);
    h.clock += 50 * MINUTE;
    h.scheduler.taken_by_hand();
    assert(!h.scheduler.end_set() && h.scheduler.active_schedule() == -1);
    h.scheduler.loop();
    assert(h.decisions() == (std::vector<Decision>{Decision::STARTED, Decision::STOPPED}));
    h.clock += 15 * MINUTE;
    h.scheduler.loop();
    assert(h.stops == 0 && h.offs.empty());
    h.clock += 25 * MINUTE;
    h.tick(21, 30);
    assert(h.applied == (std::vector<int>{2, 3}) && h.scheduler.off_in_ms() == 30 * MINUTE);
  }
  { // A timer the person set meanwhile is theirs, and stays.
    Hatch h;
    h.favorite(2);
    assert(h.scheduler.put_schedule(0, h.at(20, 0, 2, 60)));
    h.tick(20, 0);
    h.scheduler.off_after(10);
    h.scheduler.taken_by_hand();
    assert(h.scheduler.end_set() && h.scheduler.off_in_ms() == 10 * MINUTE);
  }
  { // With nothing of a schedule on, an end that is coming is left alone.
    Hatch h;
    h.scheduler.off_after(10);
    h.scheduler.taken_by_hand();
    assert(h.scheduler.off_in_ms() == 10 * MINUTE);
  }
  { // A snoozed alarm does not come back, and its note says so at once.
    Hatch h;
    ScheduleNote kept{};
    h.scheduler.set_schedule_note_store(&kept);
    h.alarm(6, 5);
    assert(h.scheduler.put_schedule(1, h.at(6, 30, 6, 60)));
    h.tick(6, 30);
    assert(h.scheduler.snooze());
    ResumeRecord none{};
    h.scheduler.note_schedule(none);
    assert(valid_schedule_note(kept));
    h.scheduler.taken_by_hand();
    assert(!h.scheduler.snoozed() && !valid_schedule_note(kept));
    h.clock += 10 * MINUTE;
    h.scheduler.loop();
    assert(h.applied.size() == 1);
  }
}

// ---- A restart in the first seconds of a start ------------------------------------------------------------
void start_cut_short() {
  RunNote run{};
  Hatch h;
  h.scheduler.set_run_store(&run);
  h.favorite(2);
  assert(h.scheduler.put_schedule(3, h.at(19, 0, 2, 30)));
  h.tick(19, 0);
  assert(valid_run_note(run) && run.spare == 1 && h.scheduler.start_pending());
  const RunNote cut = run;  // the note as a restart in that moment leaves it
  // The Hatch says when the start is whole; left unsaid, it counts as whole after a minute.
  h.scheduler.start_whole();
  assert(run.spare == 0 && !h.scheduler.start_pending());
  {
    Hatch slow;
    RunNote note{};
    slow.scheduler.set_run_store(&note);
    slow.favorite(2);
    assert(slow.scheduler.put_schedule(3, slow.at(19, 0, 2, 30)));
    slow.tick(19, 0);
    slow.clock += 59000;
    slow.scheduler.loop();
    assert(note.spare == 1);
    slow.clock += 1000;
    slow.scheduler.loop();
    assert(note.spare == 0 && valid_run_note(note));
  }
  const auto restarted = [&](Hatch &next, RunNote &note) {
    next.scheduler.set_run_store(&note);
    next.book = h.book;
    next.favorites = h.favorites;
  };
  { // Cut short: begun again, whole, and its end is told as that run's.
    RunNote note = cut;
    Hatch next;
    restarted(next, note);
    assert(next.scheduler.begin_again());
    assert(next.applied == std::vector<int>{2} && next.scheduler.active_schedule() == 3 && next.scheduler.off_in_ms() == 30 * MINUTE);
    // Not a new start: with no line kept from before (no store here), it is told again with count 0.
    assert(note.spare == 2 && valid_run_note(note) && next.decisions() == std::vector<Decision>{Decision::STARTED});
    next.scheduler.restore_run(-1);  // the run is this start's already
    next.clock += 30 * MINUTE;
    next.scheduler.loop();
    next.scheduler.loop();
    ScheduleDecision d{};
    assert(next.scheduler.next_decision(d) && d.what == Decision::ENDED && d.entry == 3 && d.local_date == DATE);
  }
  { // With the time known, for the time it has left.
    RunNote note = cut;
    Hatch next;
    restarted(next, note);
    next.scheduler.set_local_time(2, 19 * 60 + 2);
    assert(next.scheduler.begin_again() && next.scheduler.off_in_ms() == 28 * MINUTE);
  }
  { // Whole before the restart: nothing is begun again, and the run is gone back to like any other.
    RunNote note = cut;
    note.spare = 0;
    Hatch next;
    restarted(next, note);
    assert(!next.scheduler.begin_again() && next.applied.empty());
  }
  { // Begun twice already (each start of the Hatch cut it short): it is left be, and the note stops asking.
    RunNote note = cut;
    note.spare = RUN_START_TRIES;
    Hatch next;
    restarted(next, note);
    assert(!next.scheduler.begin_again() && next.applied.empty() && note.spare == 0 && valid_run_note(note));
    next.scheduler.restore_run(-1);
    assert(next.decisions() == std::vector<Decision>{Decision::STOPPED});
  }
  { // The entry holds another time by now, or the minute is long past: not that start any more.
    RunNote note = cut;
    Hatch next;
    restarted(next, note);
    next.book.entries[3].minute = 5;
    assert(!next.scheduler.begin_again() && next.applied.empty());
    RunNote late = cut;
    Hatch later;
    restarted(later, late);
    later.scheduler.set_local_time(2, 19 * 60 + 20);
    assert(!later.scheduler.begin_again() && later.applied.empty());
  }
  { // A start that was late itself, or ahead of its time, is not begun again: how far in it was is not in the note.
    Hatch late;
    MinuteMark mark{};
    RunNote note{};
    late.scheduler.set_minute_mark_store(&mark);
    late.scheduler.set_run_store(&note);
    late.favorite(1);
    assert(late.scheduler.put_schedule(0, late.at(7, 5, 1, 30)));
    late.tick(7, 4);
    late.clock += 10 * MINUTE;
    late.tick(7, 14);
    assert(late.applied.size() == 1 && valid_run_note(note) && note.spare == 0);
    Hatch early;
    RunNote ahead{};
    early.scheduler.set_run_store(&ahead);
    early.favorite(1);
    assert(early.scheduler.put_schedule(0, early.at(19, 30, 1, 30)));
    early.tick(19, 0);
    assert(early.scheduler.start_next_schedule() && valid_run_note(ahead) && ahead.spare == 0);
  }
}

// ---- A snoozed alarm whose schedule is stored again ---------------------------------------------------------
void snooze_through_an_edit() {
  for (bool moved : {false, true}) {
    Hatch h;
    h.alarm(6, 5);
    assert(h.scheduler.put_schedule(1, h.at(6, 30, 6, 60)));
    h.tick(6, 30);
    assert(h.scheduler.snooze());
    // An edit writes the plan to another record, and both stores at once.
    FavoriteStore favorites = h.favorites;
    set_routine_reference(favorites.favorites[6], 3);
    ScheduleBook book = h.book;
    book.entries[1].fade_out = 5;
    if (moved) book.entries[1].minute = 45;
    h.scheduler.stores_replacing(favorites, book);
    h.favorites = favorites;
    h.book = book;
    assert(h.scheduler.snoozed() == !moved);
    h.clock += 5 * MINUTE;
    h.scheduler.loop();
    assert(h.applied.size() == (moved ? 1u : 2u));
  }
}
}  // namespace

#ifndef HATCH_SCHEDULER_HARNESS_ONLY
// "Next Schedule": the start that comes next and its moment, by the rules a minute is looked at with.
static void next_start_rules() {
  { // The rule by itself.
    ComingEntry e{true, 0b0111110, 6, 0, 0};  // Monday to Friday at 06:00
    assert(next_start(&e, 1, 2, 5 * 60).index == 0 && next_start(&e, 1, 2, 5 * 60).minutes == 60);
    assert(next_start(&e, 1, 2, 5 * 60).minute_of_day == 360);
    assert(next_start(&e, 1, 2, 6 * 60).minutes == 1440);              // its own minute is being had: tomorrow's
    assert(next_start(&e, 1, 6, 6 * 60 + 1).minutes == 3 * 1440 - 1);  // Friday after it: Monday's
    assert(next_start(&e, 1, 7, 0).minutes == 2 * 1440 + 360);         // Saturday midnight
    assert(next_start(&e, 1, 0, 0).index == -1 && next_start(&e, 1, 8, 0).index == -1 && next_start(&e, 1, 2, 1440).index == -1);
    e.leave_out = 1; assert(next_start(&e, 1, 2, 5 * 60).minutes == 1440 + 60 && next_start(&e, 1, 2, 5 * 60).leave_out == 1);
    e.leave_out = 4; assert(next_start(&e, 1, 2, 5 * 60).minutes == 4 * 1440 + 60);   // Friday's
    e.leave_out = 5; assert(next_start(&e, 1, 2, 5 * 60).minutes == WEEK_MINUTES + 60);
    e.leave_out = 0; e.runs = false; assert(next_start(&e, 1, 2, 5 * 60).index == -1);
    e.runs = true; e.days = 0; assert(next_start(&e, 1, 2, 5 * 60).index == -1);
    e.days = 127; e.hour = 24; assert(next_start(&e, 1, 2, 5 * 60).index == -1);
    const ComingEntry three[3] = {{true, 127, 19, 0, 0}, {true, 127, 6, 0, 0}, {true, 127, 6, 0, 0}};
    assert(next_start(three, 3, 2, 12 * 60).index == 0 && next_start(three, 3, 2, 12 * 60).minutes == 420);
    assert(next_start(three, 3, 2, 20 * 60).index == 1 && next_start(three, 3, 2, 20 * 60).minutes == 600);  // of two in a minute, the lower
    // The moment: from the start of the minute the wall clock is in; moved where the clock changes in between.
    assert(start_moment_ms(90000, 2) == 180000);
    const uint64_t x = 1796990400000ULL;
    assert(settle_moment_ms(x, 360, 360) == x && settle_moment_ms(x, 360, -1) == x);
    assert(settle_moment_ms(x, 360, 420) == x - 3600000 && settle_moment_ms(x, 360, 300) == x + 3600000);
    assert(settle_moment_ms(x, 30, 1410) == x + 3600000 && settle_moment_ms(x, 1410, 30) == x - 3600000);  // over midnight
    assert(moment_text(0) == "1970-01-01T00:00:00+00:00" && moment_text(1796990400) == "2026-12-11T12:00:00+00:00");
  }
  { // On the scheduler: what would not start is passed over.
    Hatch h;
    h.favorite(4);
    h.alarm(6, 5);
    assert(h.scheduler.next_start().index == -1);                       // no schedule
    assert(h.scheduler.put_schedule(0, h.at(19, 30, 4, 120)) && h.scheduler.put_schedule(1, h.at(6, 30, 6, 0)));
    assert(h.scheduler.next_start().index == -1);                       // the time is not known
    h.scheduler.set_local_time(2, 19 * 60);
    NextStart n = h.scheduler.next_start();
    assert(n.index == 0 && n.minutes == 30 && n.minute_of_day == 19 * 60 + 30 && n.leave_out == 0);
    h.scheduler.set_local_time(2, 20 * 60);
    n = h.scheduler.next_start(); assert(n.index == 1 && n.minutes == 630);
    h.alarms = false;                                                   // a wake-up alarm while alarms are off
    n = h.scheduler.next_start(); assert(n.index == 0 && n.minutes == 1410);
    h.alarms = true;
    assert(h.scheduler.set_schedule_skip(1, 1));                        // "not tomorrow"
    n = h.scheduler.next_start(); assert(n.index == 0 && n.minutes == 1410);
    assert(h.scheduler.set_schedule_skip(0, 1));                        // both: the alarm's of the day after is sooner
    n = h.scheduler.next_start(); assert(n.index == 1 && n.minutes == 630 + 1440 && n.leave_out == 1);
    assert(h.scheduler.set_schedule_skip(0, 0) && h.scheduler.set_schedule_skip(1, 0));
    assert(h.scheduler.set_schedule_paused(1, true));
    n = h.scheduler.next_start(); assert(n.index == 0 && n.minutes == 1410);
    assert(h.scheduler.set_schedule_paused(1, false));
    h.favorites.favorites[6].used = 0;                                  // its favourite is gone
    n = h.scheduler.next_start(); assert(n.index == 0 && n.minutes == 1410);
    h.favorites.favorites[6].used = 1;
    n = h.scheduler.next_start(); assert(n.index == 1 && n.minutes == 630);
  }
  { // Started ahead of its time: its own minute today will pass without a start, so the next is tomorrow's.
    Hatch h;
    h.favorite(4);
    assert(h.scheduler.put_schedule(0, h.at(19, 30, 4, 120)));
    h.tick(19, 0);
    assert(h.scheduler.next_start().minutes == 30);
    assert(h.scheduler.start_next_schedule());
    NextStart n = h.scheduler.next_start();
    assert(n.index == 0 && n.minutes == 1440 + 30 && n.leave_out == 1);
    h.clock += 30 * MINUTE;
    h.tick(19, 30);                                                     // "already"
    n = h.scheduler.next_start(); assert(n.index == 0 && n.minutes == 1440 && n.leave_out == 0);
  }
}

int main() {
  on_the_minute();
  missed_minute();
  power_cut();
  skip_then_once();
  end_with_wind_down();
  snooze_and_return();
  restart_mid_run();
  end_told_after_restart();
  ended_by_hand_and_power_cut();
  minutes_without_a_clock();
  late_start_bounds();
  hand_timer_and_power_cut();
  power_cut_alarm();
  skip_and_once_everywhere();
  set_schedule_keeps_the_rest();
  clock_change_nights();
  ends_by_the_clock();
  clock_set_twice();
  restart_over_a_clock_change();
  timezone_changed();
  button_in_a_slow_light();
  sound_by_hand();
  start_cut_short();
  snooze_through_an_edit();
  next_start_rules();
  std::printf("scheduler: ok\n");
  return 0;
}
#endif
