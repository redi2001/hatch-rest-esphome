#pragma once
// The Scheduler owns when things start and end: the minute tick and its catch-up, skip and once, what was decided
// about each schedule, the end that is coming and its wind-down, a slow start of the light and a sunrise, a snoozed
// alarm, and the restart note of all of these. It must not know about ESPHome, the light, the player, the display
// or flash: what it needs done is asked of an Actuator, and the favourites and the schedule book are read only.
//
// Skip and once. A schedule's minute can come by four ways: on the minute, late (a restart or a time without a clock
// covered it, or the clock jumped over it), picked up after a power cut, and ahead of its time ("start the next one
// now"). On every one of them:
// - skip counts the schedule's minutes, not its starts. Each time its minute comes while a skip is asked for, one is
//   taken off and nothing starts, whatever else would have been decided about that minute (alarms off, waiting,
//   empty, missed, second in its minute): the decision is SKIPPED. A start ahead of its time leaves the skip for
//   the schedule's own minute, which takes it off either way: as ALREADY when the early start still stands, as
//   SKIPPED when everything was turned off again before then.
// - once is used up by a start (STARTED or EARLY), by whichever way: the schedule pauses itself. A minute that
//   starts nothing (skipped, alarms off, waiting, empty, missed, failed, second) leaves it for the next one.
//
// A minute that was not looked at when it came (a restart, a time without a clock, or the clock moved over it): its
// schedule is started late, for the time it has left, only if all of this holds; otherwise it is told as MISSED:
// - it is at most LATE_START_MINUTES_MAX late and now is still inside its length (one that stays on: at most
//   MISSED_MINUTES_MAX late; a wake alarm: at most LATE_ALARM_MINUTES_MAX late);
// - what is on was not started by a person since (Actuator::on_by_hand()): a late start never replaces that;
// - it is the latest of the minutes gone through that may start: of several schedules missed, one starts, and the
//   earlier ones are told as MISSED. A schedule of the present minute comes before any late one.
// The minutes gone through reach a day back at most (REPLAY_MINUTES_MAX). A clock that is put back by a little (a
// time source's correction, the hour summer time gives back) shows minutes again, and they start nothing a second
// time. One put back by more than CLOCK_JUMP_MINUTES_MAX was set anew: the "had today" marks of the schedules that
// are now still to come are taken off again, so that a first reading that was ahead does not keep the day's real
// starts from happening. (Put forward by more than that while the Hatch runs, nothing is gone through.)
//
// After a power cut the minutes that were not looked at are not known, so only the schedule that began last is
// judged: it is picked up for the time it has left while now is inside its length, however far in that is (it was
// most likely on when the power went: a night's sound must come back); a wake alarm only up to
// LATE_ALARM_MINUTES_MAX after its minute.
//
// A light changed by hand while a schedule runs (the page, an app, Home Assistant, the brightness buttons, the
// night-light button) changes only the light. The run stays the schedule's: its sound, its plan, its end and what is
// told about it go on as they were. For the light itself:
// - a slow start or a sunrise under way ends there, and the light stays as it was put (a brightness button in a
//   sunrise first gives the light the schedule's own colour: settle_sunrise());
// - a wind-down still to come begins at its time from the light as it then is, over the time that is left;
// - a wind-down under way goes on from the light it was given, over the time that is left, and a brightness button
//   steps from the level the wind-down has reached;
// - the wind-down never takes down a light that is off, the night-light button's own light, or a light that plays
//   an effect: that light stays as it was put;
// - "a little longer" in a wind-down brings back the light the wind-down began from, not the favourite's;
// - at the end everything goes off, whatever light is on by then.
// What cannot be seen from here: a light turned off by hand while the wind-down is taking it down (it was already
// heading to off) still counts as on its way down until the end.

#include "decisions.h"
#include "favorites.h"
#include "light_snapshot.h"
#include "next_start.h"
#include "routine.h"
#include "schedules.h"
#include "timers.h"
#include <string>

namespace esphome::hatch_plus {
// How long a schedule's end waits for the schedule that starts in the same minute (see Scheduler::end_loop()).
constexpr uint32_t SCHEDULE_HANDOVER_MS = 90000;
// A light put on or changed without a time of its own takes this long.
constexpr uint32_t DEFAULT_LIGHT_FADE_MS = 1000;

// How a schedule starts its favourite.
struct StartHow {
  uint32_t light_fade_ms{0};   // the light's slow start (0: as any favourite's)
  uint32_t sound_ramp_ms{0};   // the sound's slow start (0: none)
  bool returning_alarm{false}; // an alarm back from a snooze: no slow start a second time
  int start_step{0};           // the step of its plan it goes on at
};
// The light as it is now. `night_button`: it is the night-light button's own light.
struct LightNow {
  bool on{false}, night_button{false};
  uint8_t effect{EFFECT_NONE};
  LightSnapshot values{};
};
// The plan that is running (slot -1: none).
struct PlanNow {
  int slot{-1}, step{-1};
  uint8_t snooze_minutes{0}, extra_count{0};
};

// What the Scheduler asks of the Hatch. stop() must end with Scheduler::everything_off().
class Actuator {
 public:
  virtual ~Actuator() = default;
  virtual uint32_t now_ms() const = 0;
  // Milliseconds since 1970; below WALL_CLOCK_VALID_MS while not known.
  virtual uint64_t wall_clock() const = 0;
  // The wall clock can be acted on for good: a time source has set it since this start, or it was kept through the
  // restart and the wait for a source is over. (A kept clock is read at once; see HatchPlus::clock_kept().)
  virtual bool clock_firm() const { return true; }
  // now_ms() at the start of this run.
  virtual uint32_t started_ms() const = 0;
  // The first seconds after a start are over and what was on before it has been decided.
  virtual bool settled() const = 0;
  // The power was lost and nothing has been done at the Hatch since: the schedule that should be on may be started.
  virtual bool may_catch_up() const = 0;
  // What is on was started by a person (a favourite, a sound), not by a schedule and not brought back by a restart.
  virtual bool on_by_hand() const = 0;
  // How far the local clock is from UTC at that moment of the wall clock (utc_offset_code(); 0: not known).
  virtual uint8_t utc_offset_at(uint64_t wall_ms) const = 0;
  // A minute is about to be looked at (for a restart's length judged by the minute).
  virtual void minute_begins(uint32_t local_date, int minute_of_day) = 0;
  virtual bool apply_favorite(int slot, const StartHow &how) = 0;
  // Everything off. `who`: on whose account (nullptr: whoever is asking now).
  virtual void stop(const char *who) = 0;
  // A favourite's light or any sound is on.
  virtual bool anything_on() const = 0;
  virtual bool alarms_enabled() const = 0;
  virtual bool plan_of(const Favorite &favorite, RoutinePlan &plan) = 0;
  virtual PlanNow plan_now() const = 0;
  virtual LightNow light_now() const = 0;
  // The light on at these values in so long; an effect that plays is left alone.
  virtual void fade_light(const LightSnapshot &to, uint32_t ms) = 0;
  // The same, and any effect ends.
  virtual void set_light(const LightSnapshot &to, uint32_t ms) = 0;
  virtual void fade_light_off(uint32_t ms) = 0;
  // Whatever fade the light is in ends where it was heading, now.
  virtual void light_at_once() = 0;
  // Checks, writes and takes into use; false, and nothing changed, when that fails.
  virtual bool store_schedules(const ScheduleBook &next) = 0;
  virtual std::string favorite_label(int slot) = 0;
  // A line for "Recent". `who` nullptr: whoever is asking now.
  virtual void note(const char *who, const char *what) = 0;
  // A short text on the clock.
  virtual void show(const char *text) = 0;
  // Kept where a power cut does not erase it (see CutNote): one small write.
  virtual void keep_cut_note(const CutNote &note) = 0;
};

// A slow start was under way when this note of the light was written (the two notes belong together), and it was a
// light without an effect.
bool slow_start_noted(const ResumeRecord &r, const ScheduleNote &n);

class Scheduler {
 public:
  Scheduler(Actuator &act, const ScheduleBook &schedules, const FavoriteStore &favorites)
      : act_(act), schedules_(schedules), store_(favorites) {}
  // Where the notes that outlive a restart are kept (nullptr: not kept).
  void set_minute_mark_store(MinuteMark *store) { minute_mark_ = store; }
  void set_schedule_note_store(ScheduleNote *store) { schedule_note_ = store; }
  void set_decision_store(DecisionNote *store) { decision_note_ = store; }
  void set_run_store(RunNote *store) { run_note_ = store; }
  RunNote *run_note() const { return run_note_; }
  MinuteMark *minute_mark() const { return minute_mark_; }
  // The timezone was changed (by its people, or Home Assistant reported another): the local clock now reads another
  // time though no time passed. Told before the next minute_tick(). What that tick then does:
  // - what is on goes on and ends when it would have (ends are counted in time that passed, not by the local clock);
  // - put forward: the minutes the clock went over are gone through like minutes a restart covered. A schedule in
  //   them is started late within its bounds, for the time it has left by the new clock, or told as MISSED. However
  //   far the clock went, and never as "the hour summer time skips";
  // - put back: nothing is gone through, and a schedule that already started on this date does not start a second
  //   time when its minute comes again, however far back the clock went (unlike a clock that was set anew);
  // - the schedules of the minute it now is are looked at as on their minute.
  void clock_moved();
  ScheduleNote *schedule_note() const { return schedule_note_; }
  DecisionNote *decision_note() const { return decision_note_; }
  // At the start: the last decision from before a restart is told again, with its own count, and the count goes on
  // from it. With no line kept, a run that is gone back to (restore_run(), begin_again()) is told with count 0.
  void restore_decision();
  // The record a power cut did not erase (see CutNote), as the start found it.
  void set_cut_note(const CutNote &note) { cut_note_ = note; }
  // Once after a restart, before anything is gone back to: a schedule whose start the restart cut short (RunNote
  // with a count: its light or its sound had not come up, or the note of what was on did not yet say so) is begun
  // again, whole, for the time it has left. True when it was: nothing else is gone back to then. Counted in the
  // note before anything starts, so that a start that is what makes the Hatch restart is not begun a third time.
  bool begin_again();
  // The start is whole (see RunNote::spare), as the Hatch sees it.
  bool start_pending() const { return run_.entry >= 0 && run_.starting != 0; }
  void start_whole();
  // Once after a restart, when it is decided what comes back: the run that was on before it (RunNote) goes on, so
  // that its end is told, if its alarm is snoozed or the favourite that is back is its schedule's (`slot_back`;
  // -1: nothing came back). Otherwise the restart is what stopped it, and that is told.
  void restore_run(int slot_back);

  // The book's entries (see HatchPlus for what each setter means). Each stores through the Actuator.
  bool put_schedule(int index, const Schedule &schedule);
  bool clear_schedule(int index);
  bool set_schedule(int index, int days, int hour, int minute, int slot, int minutes);
  bool set_schedule_fades(int index, int in_minutes, int out_minutes);
  bool set_schedule_options(int index, int sound_in_minutes, bool once);
  bool set_schedule_skip(int index, int times);
  bool set_schedule_sunrise(int index, bool sunrise);
  bool set_schedule_paused(int index, bool paused);
  // An entry is about to hold other days or another time: what is remembered about its days goes.
  void entry_changing(size_t index) {
    last_schedule_date_[index] = 0;
    skip_start_set_[index] = false;
  }
  // Both stores are about to be replaced: a snoozed alarm whose schedule or plan goes is dropped.
  void stores_replacing(const FavoriteStore &favorites, const ScheduleBook &schedules);

  // The local day (1 = Sunday ... 7; 0: not known) and minute of the day, kept current by the caller.
  void set_local_time(int day, int minute) {
    local_day_ = day;
    local_minute_ = minute;
  }
  // Once a minute with the local time while the clock is valid.
  void minute_tick(int day_of_week, int hour, int minute, uint32_t local_date);
  bool next_decision(ScheduleDecision &d) { return decisions_.pop(d); }
  bool start_next_schedule();
  // The start that comes next, by the rules a minute is looked at with: not a paused entry, not one whose favourite
  // is gone, not a wake-up alarm while alarms are off, and not the starts a skip (or a start made ahead of its
  // time) leaves out. Whether something playing will make it wait is not known before its minute.
  NextStart next_start();

  // The end that is coming, "everything off" at a moment: a schedule's length, a favourite's own, a timer, "a
  // little longer". One at a time.
  void off_after(uint32_t minutes);
  uint32_t off_in_ms() const;
  bool end_set() const { return off_timer_active_; }
  // The end so many minutes later; false when that would be further off than a day.
  bool put_off_end(int minutes);
  void clear_end() {
    off_timer_active_ = hand_timer_ = false;
    end_wind_down_();
  }
  // The wind-down is what is turning the light off: until the end it still counts as on.
  bool winding_down() const { return off_timer_active_ && wind_down_begun_ && wind_down_light_; }
  // While it is: the light where the wind-down has got to (the light it began from, at the brightness reached),
  // and the light it began from. False, and `at` untouched, otherwise.
  bool wind_down_light(LightSnapshot &at) const;
  bool wind_down_from(LightSnapshot &from) const {
    if (!winding_down()) return false;
    from = wind_down_from_;
    return true;
  }

  // The schedule that is on (-1: none) and the snoozed one.
  int active_schedule() const { return active_schedule_; }
  void set_active_schedule(int index) { active_schedule_ = index; }
  void end_active() { active_schedule_ = -1; }
  // Neither on nor snoozed any more. The note of a snooze goes at once: a restart in the next second must not bring
  // the alarm back.
  void forget_run() {
    if (snoozed_schedule_ >= 0 && schedule_note_ != nullptr) schedule_note_->magic = 0;
    snoozed_schedule_ = active_schedule_ = -1;
  }
  // A sound was started by hand (an app, the page) while a schedule's run was on or its alarm snoozed: the run is
  // over altogether. Its end and its wind-down go with it, or the new sound would be turned off at the schedule's
  // end; a timer the person set meanwhile stays. A schedule that starts later takes over as it always does.
  void taken_by_hand() {
    const bool run = active_schedule_ >= 0 || snoozed_schedule_ >= 0;
    forget_run();
    if (run && !hand_timer_) clear_end();
  }
  // What ends the run just now is its own length or its plan, not a hand.
  void own_end() { own_end_ = true; }
  // A person did something at the Hatch while a schedule's start was still open (see RunNote::spare): the start
  // counts as whole from here, so that a restart does not begin the schedule again over what they did.
  void hand_at_start() { start_whole(); }
  // Everything was turned off: nothing is on, ending, under way or snoozed any more.
  void everything_off();

  // How long a tap snoozes the alarm that is on (0: nothing to snooze), and the snooze itself.
  uint8_t snooze_minutes() const;
  bool snooze();
  bool snoozed() const { return snoozed_schedule_ >= 0; }
  // The whole minutes until the snoozed alarm is back, rounded up (0: none is snoozed).
  uint8_t snoozed_minutes_left() const;

  // The light was given something else (a favourite, the night-light button): a slow start or sunrise is over.
  void light_taken() { sunrise_active_ = slow_light_active_ = false; }
  // A brightness button during a sunrise ends it: the light takes the schedule's own colour, at the brightness it
  // had reached (left alone, the light would stay at whatever colour of the way it was at).
  void settle_sunrise();
  // The same for a slow start without the colours (one long fade the light makes by itself, and the light reads as
  // where that fade ends): the light is put where the fade has got to, at once, and the slow start is over. A step
  // of brightness then counts from what is seen, not from the level the fade was heading to.
  void settle_slow_light();
  // In a sunrise that nobody has touched: where it is going. False, and `goal` untouched, otherwise.
  bool sunrise_goal(LightSnapshot &goal) const;

  // The passes of the main loop, in the order the Hatch makes them.
  void snooze_loop();
  void sunrise_loop();
  void end_loop();
  void watch_run();
  void loop() {
    snooze_loop();
    sunrise_loop();
    end_loop();
    watch_run();
  }

  // The restart note. note_light(): the light as a restart should find it (part-way down a wind-down, or where a
  // sunrise is going); returns the wind-down's length still to be noted (0: none).
  uint32_t note_light(ResumeRecord &r) const;
  void note_schedule(const ResumeRecord &r);
  // The light of a slow start that a restart interrupted is put where it had got to, at once. True when the note
  // asks for it.
  bool hold_slow_light(const ResumeRecord &r, const ScheduleNote &n);
  void restore_snooze();
  // Going back to what was on: in this order as far as each applies.
  void resume_begins() { gap_sunrise_ = false; }
  void resume_sunrise(const Favorite &f, uint32_t total_ms, uint32_t already_ms);
  void resume_slow_light(uint32_t total_ms, uint32_t already_ms);
  void resume_end(uint32_t off_in_ms);
  void mark_restored();
  void resume_wind_down(uint32_t ms, uint32_t hold_until);
  // The restart took `gap` longer than was counted: an end and a sunrise that are still as they were put back are
  // moved by that. True when anything was. Once: unless `again` says a better measure may follow, which is then
  // given as what this one was out by (negative: the restart was shorter than was taken).
  bool shift_by_gap(int32_t gap, bool again = false);
  // Taking `gap` off would leave the end still to come (true also with no end, or one changed since the restart,
  // which is not moved at all).
  bool gap_leaves_time(uint32_t gap) const;
  bool end_as_restored() const { return off_timer_at_ == gap_off_at_; }

 private:
  Actuator &act_;
  const ScheduleBook &schedules_;
  const FavoriteStore &store_;
  void note_(const char *who, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
  int local_day_{0}, local_minute_{0};
  // The last minute whose schedules were looked at (see MinuteMark).
  MinuteMark *minute_mark_{nullptr};
  uint32_t last_tick_ms_{0};
  bool ticked_{false};
  bool zone_changed_{false};  // see clock_moved(); taken by the next settled minute_tick()
  // The schedule a look at the minutes found to start: the start itself is made once, after all of them were gone
  // through (index -1: none).
  struct Due { int index{-1}; uint32_t local_date{0}; int hour{0}, minute{0}, late{0}; };
  bool run_minute_(int day_of_week, int hour, int minute, uint32_t local_date, int late_minutes, Due &due, bool present);
  void start_due_(Due &due);
  // The decisions about schedules (decisions.h). `run_`: the start whose end is still to be told (entry -1: none);
  // `own_end_`: what is ending it just now is its own length or its plan, not a hand.
  DecisionQueue decisions_;
  DecisionNote *decision_note_{nullptr};
  uint32_t decision_count_{0}, today_{0};
  struct { int entry{-1}; uint32_t local_date{0}; uint8_t hour{0}, minute{0}, starting{0}; } run_;
  bool own_end_{false};
  // The end just made was a timer's that a person set: the run's own end as far as what is told goes, a hand's for
  // a power cut (see CutNote): the cut must not bring back what the timer turned off.
  bool hand_timer_end_{false};
  // See RunNote::spare. A start counts as whole after this long whatever the Hatch sees (a sound that never plays).
  static constexpr uint32_t START_WINDOW_MS = 60000;
  // A start is begun again after a restart at most this many minutes after its minute.
  static constexpr int START_AGAIN_MINUTES_MAX = 10;
  uint32_t run_started_at_{0};
  bool fresh_start_{false};  // the start being made is on the schedule's own minute
  // See CutNote.
  CutNote cut_note_{};
  void keep_cut_(int entry, uint32_t local_date, int hour, int minute, CutWhat what);
  // Skip and once (the rule is at the top of this file). use_skip_(): true when one was taken off; `leave_out`
  // false takes it off without a word (the minute of a schedule that was started ahead of its time).
  bool use_skip_(int index, uint32_t local_date, int hour, int minute, bool leave_out = true);
  void use_once_(int index);
  void decide_(int entry, uint32_t local_date, int hour, int minute, Decision what);
  void decide_run_(Decision what);
  // A run gone back to after a restart, when no line was kept to tell again and none was made since the start:
  // its line is told with count 0 (decisions.h), so that it does not read as a new decision.
  void tell_run_again_(Decision what);
  bool line_restored_{false};
  RunNote *run_note_{nullptr};
  void note_run_();
  // See ScheduleNote: a slow start of the light that is under way, and a snoozed alarm.
  ScheduleNote *schedule_note_{nullptr};
  uint32_t last_schedule_date_[SCHEDULE_COUNT]{};
  // Started early by start_next_schedule(): its own minute passes without starting it. The mark is good until two
  // minutes after that minute and no longer, so it cannot fall on another day's start (the schedule paused
  // meanwhile, the clocks changed, the request crossing the minute itself).
  bool skip_start_set_[SCHEDULE_COUNT]{};
  uint32_t skip_start_until_[SCHEDULE_COUNT]{};
  // `already_minutes`: how far into the schedule the start is made; `into_minute_ms`: and how far into that minute
  // (0: not known), so that the end comes at the schedule's minute plus its length by the clock, however late in a
  // minute the start is made (after a power cut or a restart the first look at the clock is seldom on the second).
  bool start_schedule_(int index, int already_minutes = 0, uint32_t into_minute_ms = 0);
  // How far into its minute the minute being looked at is (see ms_into_minute()); 0 outside minute_tick().
  uint32_t tick_into_ms_{0};
  ScheduleEntry with_length_(const ScheduleEntry &e) const;
  // After a power cut: the schedule that should be running is started again for the time it has left.
  void catch_up_(int day_of_week, int hour, int minute, uint32_t local_date);
  bool catch_up_done_{false};
  // A sunrise under way: the light is sent from point to point of its way (sunrise.h), each a fade of its own,
  // until it is at the schedule's own light. It ends at once when the light is given anything else (by hand, an
  // app, a favourite, the wind-down): that light is left as it was put.
  bool sunrise_active_{false}, sunrise_catching_up_{false};
  uint32_t sunrise_started_{0}, sunrise_ms_{0}, sunrise_step_ms_{0}, sunrise_next_at_{0};
  LightSnapshot sunrise_to_{};    // where it ends
  LightSnapshot sunrise_sent_{};  // the light as the last point left it (what the light holds, read back)
  // While a sunrise or a wind-down is under way the light is read this often to see whether a hand has changed it.
  static constexpr uint32_t LIGHT_LOOK_MS = 250;
  uint32_t sunrise_looked_at_{0}, wind_down_looked_at_{0};
  void begin_sunrise_(const Favorite &f, uint32_t total_ms, uint32_t already_ms);
  bool sunrise_untouched_() const;
  // A slow start without the sunrise's colours is one long fade the light makes by itself. While it is under way
  // (and the light still is what the schedule sent) the restart note says how far it is.
  bool slow_light_active_{false};
  uint32_t slow_light_started_{0}, slow_light_ms_{0};
  LightSnapshot slow_light_to_{};
  bool slow_light_under_way_();
  // The running schedule's wind-down: how long before its end the light begins to go down, and whether it has.
  uint32_t wind_down_ms_{0};
  bool wind_down_begun_{false};
  // The wind-down is what turned the light off, and the light is on its way down.
  bool wind_down_light_{false};
  // The light as it was when the wind-down sent it down, and over how long: a note written meanwhile says the light
  // is at the point it has reached, and a restart then takes the wind-down on from there (see note_light()).
  LightSnapshot wind_down_from_{};
  uint32_t wind_down_span_ms_{0}, wind_down_light_at_{0};
  // After a restart the light is first put back (it fades in); the wind-down takes it on after that.
  Deadline wind_down_hold_{};
  // The light as it is now is sent down over `left_ms`, if it is one the wind-down takes down (see the rule at the
  // top of this file); otherwise it is left, and the wind-down has no light.
  void take_light_down_(uint32_t left_ms);
  void end_wind_down_() {
    wind_down_ms_ = 0;
    wind_down_begun_ = wind_down_light_ = false;
    wind_down_hold_.clear();
  }
  // put_off_end() never puts an end further off than this.
  static constexpr uint32_t MORE_TIME_CEILING_MS = 24u * 3600u * 1000u;
  // A schedule that ends as another begins hands over to it (see end_loop()).
  bool schedule_follows_();
  bool handover_tried_{false};
  int active_schedule_{-1}, snoozed_schedule_{-1}, snoozed_record_{-1};
  // The snoozed alarm as it was: the step of its plan, and its own end (when it had one).
  int snoozed_step_{0};
  bool snoozed_end_set_{false};
  uint32_t snoozed_end_at_{0}, snoozed_until_{0};
  // After a restart: when it comes back by the wall clock, to put `snoozed_until_` right once that clock is known.
  uint64_t snoozed_due_wall_{0};
  bool snooze_wall_pending_{false};
  uint32_t snooze_wall_checked_at_{0};
  void return_from_snooze_(int index);
  // The snoozed alarm will not come back, and its note says so at once.
  void forget_snooze_() {
    if (snoozed_schedule_ >= 0 && schedule_note_ != nullptr) schedule_note_->magic = 0;
    snoozed_schedule_ = -1;
  }
  // An alarm that comes back when its own end is already past, or nearly, still sounds this long.
  static constexpr uint32_t ALARM_RETURN_MIN_MS = 60000;
  static constexpr int NEXT_SCHEDULE_WITHIN_MINUTES = 360;
  bool off_timer_active_{false};
  // The end that is coming is a timer set by hand (off_after()), not the run's own.
  bool hand_timer_{false};
  uint32_t off_timer_at_{0};
  // The end and the sunrise as a restart put them back, for the correction of the restart's length (shift_by_gap()).
  bool gap_off_active_{false}, gap_sunrise_{false};
  uint32_t gap_off_at_{0}, gap_sunrise_started_{0};
};
}  // namespace esphome::hatch_plus
