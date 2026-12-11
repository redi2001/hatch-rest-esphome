// The Scheduler's book and clock: storing an entry, the minute tick and its catch-up, skip and once, what was
// decided about each schedule, and starting one. Hardware-free: see scheduler.h for what it must not know.
#include "scheduler.h"
#include "esphome/core/log.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>

namespace esphome::hatch_plus {
static const char *const TAG = "hatch_plus";
void Scheduler::note_(const char *who, const char *fmt, ...) {
  char what[sizeof(RecentEvent::what)];
  va_list args;
  va_start(args, fmt);
  vsnprintf(what, sizeof(what), fmt, args);
  va_end(args);
  act_.note(who, what);
}
void Scheduler::restore_decision() {
  if (decision_note_ == nullptr || !valid_decision_note(*decision_note_)) return;
  decision_count_ = decision_note_->last.count;
  decisions_.push(decision_note_->last);
  line_restored_ = true;
}
void Scheduler::tell_run_again_(Decision what) {
  if (line_restored_ || decision_count_ != 0 || run_.entry < 0) return;
  line_restored_ = true;
  const ScheduleDecision d{0, run_.local_date, static_cast<uint8_t>(run_.entry), run_.hour, run_.minute, what};
  decisions_.push(d);
  if (decision_note_ != nullptr) {
    decision_note_->magic = DECISION_NOTE_MAGIC;
    decision_note_->last = d;
    decision_note_->check = decision_note_check(*decision_note_);
  }
}
// A snoozed alarm is dropped when its schedule is gone, is paused by this edit (one that ran once paused itself
// before the snooze, and stays snoozed), has other days or another time (that is another alarm), or has no plan any
// more. Stored again at the same days and time it stays snoozed: an edit writes the plan to another record, and the
// alarm comes back by that one.
void Scheduler::stores_replacing(const FavoriteStore &favorites, const ScheduleBook &schedules) {
  if (snoozed_schedule_ < 0) return;
  const auto &e = schedules.entries[snoozed_schedule_];
  const auto &old = schedules_.entries[snoozed_schedule_];
  const bool paused_now = e.paused && !old.paused;
  const int record = e.used ? routine_reference(favorites.favorites[e.slot]) : -1;
  if (!e.used || paused_now || record < 0 || !same_schedule_time(old, e)) {
    forget_snooze_();
    return;
  }
  snoozed_record_ = record;
}
bool Scheduler::put_schedule(int index, const Schedule &schedule) {
  ScheduleBook next = schedules_;
  if (!put_schedule_in(next, index, schedule)) return false;
  // A snoozed alarm stays snoozed when its schedule is stored again as it is (an app sends every field with every
  // save); other days, another time or another favourite is another alarm, and one that is paused now does not
  // come back (one that ran once paused itself before the snooze, and stays snoozed).
  const auto &old = schedules_.entries[index];
  const bool drop_snooze = snoozed_schedule_ == index && (!same_schedule_time(old, schedule) || old.slot != schedule.slot ||
                                                         (schedule.paused && !old.paused));
  if (!act_.store_schedules(next)) return false;
  if (drop_snooze) forget_snooze_();
  return true;
}
bool Scheduler::clear_schedule(int index) {
  ScheduleBook next = schedules_;
  if (!clear_schedule_in(next, index) || !act_.store_schedules(next)) return false;
  if (snoozed_schedule_ == index) forget_snooze_();
  return true;
}
bool Scheduler::set_schedule(int index, int days, int hour, int minute, int slot, int minutes) {
  if (!valid_schedule_index(index) || days < 1 || days > 127 || hour < 0 || hour > 23 || minute < 0 || minute > 59 ||
      !valid_index(slot) || minutes < 0 || minutes > SCHEDULE_MAX_MINUTES) return false;
  // An entry that holds a schedule keeps everything this call does not name, also at other days or another time:
  // paused or not (nothing but schedule_pause and "once" changes that), the starts to leave out, "once", the slow
  // light and sound, the sunrise. Whoever wants them otherwise says so with their own setters.
  Schedule s = schedules_.entries[index].used ? schedules_.entries[index] : Schedule{};
  s.used = 1; s.days = days; s.hour = hour; s.minute = minute; s.slot = slot; s.minutes = minutes;
  return put_schedule(index, s);
}
bool Scheduler::set_schedule_fades(int index, int in_minutes, int out_minutes) {
  if (!valid_schedule_index(index) || in_minutes < 0 || in_minutes > FADE_MAX_MINUTES || out_minutes < 0 ||
      out_minutes > FADE_MAX_MINUTES) return false;
  Schedule s = schedules_.entries[index];
  s.fade_in = static_cast<uint8_t>(in_minutes);
  s.fade_out = static_cast<uint8_t>(out_minutes);
  return put_schedule(index, s);
}
bool Scheduler::set_schedule_options(int index, int sound_in_minutes, bool once) {
  if (!valid_schedule_index(index) || sound_in_minutes < 0 || sound_in_minutes > SOUND_IN_MAX_MINUTES) return false;
  Schedule s = schedules_.entries[index];
  s.sound_in = static_cast<uint8_t>(sound_in_minutes);
  s.once = once ? 1 : 0;
  return put_schedule(index, s);
}
bool Scheduler::set_schedule_skip(int index, int times) {
  if (!valid_schedule_index(index) || times < 0 || times > SKIP_MAX) return false;
  Schedule s = schedules_.entries[index];
  s.skip = static_cast<uint8_t>(times);
  if (!put_schedule(index, s)) return false;
  // Asked for while this schedule's run is on: the skip is for a later minute. A power cut must not take the run
  // that is on for the one to leave out (see CutNote).
  if (times > 0 && run_.entry == index && (active_schedule_ == index || snoozed_schedule_ == index))
    keep_cut_(index, run_.local_date, run_.hour, run_.minute, CutWhat::RUN_ON);
  return true;
}
void Scheduler::keep_cut_(int entry, uint32_t local_date, int hour, int minute, CutWhat what) {
  if (local_date == 0) return;  // a run whose day is not known cannot be told from another day's
  const CutNote note = cut_note(entry, local_date, hour, minute, what);
  if (cut_note_for(cut_note_, entry, local_date, hour, minute) && cut_note_.what == what) return;  // kept already
  cut_note_ = note;
  act_.keep_cut_note(note);
}
bool Scheduler::use_skip_(int index, uint32_t local_date, int hour, int minute, bool leave_out) {
  const uint8_t skip = schedules_.entries[index].skip;
  if (skip == 0) return false;
  ScheduleBook next = schedules_;
  next.entries[index].skip--;
  act_.store_schedules(next);
  if (!leave_out) return true;
  ESP_LOGI(TAG, "The schedule of %02d:%02d is skipped this time (%d more to skip)", hour, minute, skip - 1);
  note_("a schedule", "Skipped the %02d:%02d schedule, as asked", hour, minute);
  decide_(index, local_date, hour, minute, Decision::SKIPPED);
  keep_cut_(index, local_date, hour, minute, CutWhat::ENDED);
  return true;
}
void Scheduler::use_once_(int index) {
  const auto &e = schedules_.entries[index];
  if (!e.once) return;
  const int hour = e.hour, minute = e.minute;
  ScheduleBook next = schedules_;
  next.entries[index].paused = 1;
  next.entries[index].once = 0;
  act_.store_schedules(next);
  ESP_LOGI(TAG, "The schedule of %02d:%02d was for once: it is paused now", hour, minute);
  note_("a schedule", "The %02d:%02d schedule was for once: off now", hour, minute);
}
bool Scheduler::set_schedule_sunrise(int index, bool sunrise) {
  if (!valid_schedule_index(index)) return false;
  Schedule s = schedules_.entries[index];
  s.sunrise = sunrise ? 1 : 0;
  return put_schedule(index, s);
}
bool Scheduler::set_schedule_paused(int index, bool paused) {
  if (!valid_schedule_index(index)) return false;
  Schedule s = schedules_.entries[index];
  s.paused = paused ? 1 : 0;
  return put_schedule(index, s);
}
// A schedule's length: its own whenever it has one; otherwise the length of the favourite it starts (0: it stays
// on). A favourite with a plan ends as its plan says, and has no length of its own.
ScheduleEntry Scheduler::with_length_(const ScheduleEntry &e) const {
  ScheduleEntry out = e;
  if (out.minutes == 0 && out.slot < FAVORITE_COUNT) {
    const auto &f = store_.favorites[out.slot];
    if (f.used && routine_reference(f) < 0) out.minutes = static_cast<uint16_t>(length_minutes(f.timer_code));
  }
  return out;
}
// After a power cut the Hatch comes up with nothing on, and nothing remembers what was (the note of it is in memory
// the cut erased): a night's schedule would stay off until the next one. So at the first minute the
// clock is known again, the schedule that began before now and has not reached its end is started once more, for
// the time it has left; of several, the one that began last (and only that one). Not when anyone has done anything
// at the Hatch since the start, and not for a schedule that stays on (whether it is still wanted is not known).
// What was done about that run before the cut still counts (CutNote, kept in flash): one that was ended by hand or
// left out is not started again. A skip that is still asked for is used on it (its minute fell in the cut), unless
// it was asked for while the run was on. A routine of several steps or one that ends with its track is not picked
// up (where in it the night was is not known) and is told as missed; a wake alarm while alarms are off as that.
// After any other restart the note of what was on is still there and is what counts.
void Scheduler::catch_up_(int day_of_week, int hour, int minute, uint32_t local_date) {
  if (catch_up_done_) return;
  // The card and the player are not up in the first seconds, and what was on is decided first: the next minute then.
  if (!act_.settled()) return;
  catch_up_done_ = true;
  if (!act_.may_catch_up()) return;
  // The schedule that began last is the one that was on (it replaced whatever ran before it). It is picked up if
  // it is still inside its length; if it has ended, or stays on, or cannot be picked up, nothing is: an earlier,
  // longer one that it had replaced must not come back in its place.
  int found = -1, since = 0;
  for (size_t index = 0; index < SCHEDULE_COUNT; index++) {
    const auto e = with_length_(schedules_.entries[index]);
    const int began = schedule_began_ago(e, day_of_week, hour, minute);
    if (began < 0 || !store_.favorites[e.slot].used || (found >= 0 && began >= since)) continue;
    found = static_cast<int>(index);
    since = began;
  }
  // Ended already, or one that stays on: whether its minute fell in the cut is not known, and nothing is said.
  if (found < 0 || schedule_running_for(with_length_(schedules_.entries[found]), day_of_week, hour, minute) < 0) return;
  const auto e = with_length_(schedules_.entries[found]);
  // The day its minute was on: today, or a day before for each midnight since.
  uint32_t date = local_date;
  for (int back = since - (hour * 60 + minute); back > 0; back -= 1440) date = local_date_before(date);
  const bool noted = cut_note_for(cut_note_, found, date, e.hour, e.minute);
  if (noted && cut_note_.what == CutWhat::ENDED) {
    ESP_LOGI(TAG, "The power was out: the schedule of %02d:%02d was ended or left out before, and stays off", e.hour, e.minute);
    return;
  }
  if (!(noted && cut_note_.what == CutWhat::RUN_ON) && use_skip_(found, date, e.hour, e.minute)) return;
  {
    RoutinePlan plan{};
    if (act_.plan_of(store_.favorites[e.slot], plan)) {
      if (plan.wake_alarm && !act_.alarms_enabled()) {
        decide_(found, date, e.hour, e.minute, Decision::ALARMS_OFF);
        return;
      }
      // An alarm does not ring long after its minute, whatever its length.
      if (plan.extra_count != 0 || plan.first.end != StepEnd::HOLD || (plan.wake_alarm && since > LATE_ALARM_MINUTES_MAX)) {
        decide_(found, date, e.hour, e.minute, Decision::MISSED);
        return;
      }
    }
  }
  ESP_LOGI(TAG, "The power was out: the schedule of %02d:%02d is picked up, %d minutes in, %d to go", e.hour, e.minute, since,
           static_cast<int>(e.minutes) - since);
  const bool started = start_schedule_(found, since, tick_into_ms_);
  decide_(found, date, e.hour, e.minute, started ? Decision::STARTED : Decision::FAILED);
  if (started) use_once_(found);
}
// ---- What was decided about a schedule (decisions.h) ---------------------------------------------
void Scheduler::decide_(int entry, uint32_t local_date, int hour, int minute, Decision what) {
  if (entry < 0 || entry >= static_cast<int>(SCHEDULE_COUNT)) return;
  const bool begins = what == Decision::STARTED || what == Decision::EARLY;
  // Another schedule takes over from the one that was on: that one's end is told first.
  if (begins && run_.entry >= 0 && run_.entry != entry) decide_run_(Decision::STOPPED);
  const ScheduleDecision d{++decision_count_, local_date, static_cast<uint8_t>(entry), static_cast<uint8_t>(hour),
                           static_cast<uint8_t>(minute), what};
  decisions_.push(d);
  if (decision_note_ != nullptr) {
    decision_note_->magic = DECISION_NOTE_MAGIC;
    decision_note_->last = d;
    decision_note_->check = decision_note_check(*decision_note_);
  }
  if (begins) {
    run_.entry = entry;
    run_.local_date = local_date;
    run_.hour = static_cast<uint8_t>(hour);
    run_.minute = static_cast<uint8_t>(minute);
    // A run that was noted as ended (started ahead of its time and turned off, and now started at its own minute
    // after all) is on again: the note must not keep a power cut from picking it up.
    if (cut_note_for(cut_note_, entry, local_date, hour, minute) && cut_note_.what == CutWhat::ENDED) {
      cut_note_ = CutNote{};
      act_.keep_cut_note(cut_note_);
    }
    // Begun on its own minute, the start is not whole until the Hatch says so (see RunNote::spare). One begun late
    // or ahead of its time is not begun again after a restart: how far in it was is not in the note.
    run_.starting = what == Decision::STARTED && fresh_start_ ? 1 : 0;
    run_started_at_ = act_.now_ms();
    note_run_();
  }
}
void Scheduler::decide_run_(Decision what) {
  if (run_.entry < 0) return;
  const auto run = run_;
  if (what == Decision::ENDED || what == Decision::STOPPED) {
    run_.entry = -1;
    note_run_();
  }
  decide_(run.entry, run.local_date, run.hour, run.minute, what);
}
void Scheduler::note_run_() {
  if (run_note_ == nullptr) return;
  RunNote n{};
  if (run_.entry >= 0) {
    n.magic = RUN_NOTE_MAGIC;
    n.local_date = run_.local_date;
    n.entry = static_cast<uint8_t>(run_.entry);
    n.hour = run_.hour;
    n.minute = run_.minute;
    n.spare = run_.starting;
    n.check = run_note_check(n);
  }
  *run_note_ = n;
}
void Scheduler::start_whole() {
  if (run_.starting == 0) return;
  run_.starting = 0;
  note_run_();
}
bool Scheduler::begin_again() {
  if (run_note_ == nullptr || run_.entry >= 0 || !valid_run_note(*run_note_) || run_note_->spare == 0) return false;
  RunNote &n = *run_note_;
  const auto &e = schedules_.entries[n.entry];
  // The entry still holds that schedule (a "once" has paused itself at its start: that is this start), its
  // favourite is there, and it has not been begun too often.
  bool fits = e.used && e.hour == n.hour && e.minute == n.minute && store_.favorites[e.slot].used && n.spare < RUN_START_TRIES &&
              snoozed_schedule_ < 0;
  // How far in it is by now, where the time is known. Not known, it is taken as its minute still: the start was cut
  // short within START_WINDOW_MS of it, so its end comes late by no more than the restart took.
  int already = 0;
  uint32_t into = 0;
  if (fits && local_day_ >= 1 && local_day_ <= 7) {
    already = (local_minute_ - (n.hour * 60 + n.minute) + 1440) % 1440;
    into = ms_into_minute(act_.wall_clock(), local_minute_);
    const uint16_t length = with_length_(e).minutes;
    if (already > START_AGAIN_MINUTES_MAX || (length != 0 && already >= static_cast<int>(length))) fits = false;
  }
  if (!fits) {
    n.spare = 0;  // the run is gone back to, or told as stopped, like any other (restore_run())
    return false;
  }
  n.spare++;  // counted before anything starts
  const RunNote run = n;
  ESP_LOGI(TAG, "The restart cut the start of the %02d:%02d schedule short: begun again (%d)", run.hour, run.minute, run.spare - 1);
  if (!start_schedule_(run.entry, already, into)) {
    n.spare = 0;
    return false;
  }
  run_.entry = run.entry;
  run_.local_date = run.local_date;
  run_.hour = run.hour;
  run_.minute = run.minute;
  run_.starting = run.spare;
  run_started_at_ = act_.now_ms();
  note_run_();
  tell_run_again_(Decision::STARTED);
  return true;
}
void Scheduler::restore_run(int slot_back) {
  // A schedule that began since the start has a run of its own, and the note is that one's already.
  if (run_note_ == nullptr || run_.entry >= 0 || !valid_run_note(*run_note_)) return;
  const RunNote n = *run_note_;
  run_.entry = n.entry;
  run_.local_date = n.local_date;
  run_.hour = n.hour;
  run_.minute = n.minute;
  run_.starting = 0;
  run_note_->spare = 0;
  if (snoozed_schedule_ == run_.entry) {
    tell_run_again_(Decision::SNOOZED);
    return;
  }
  const auto &e = schedules_.entries[n.entry];
  if (e.used && slot_back >= 0 && e.slot == slot_back && (active_schedule_ < 0 || active_schedule_ == run_.entry)) {
    active_schedule_ = run_.entry;
    tell_run_again_(Decision::STARTED);
    return;
  }
  decide_run_(Decision::STOPPED);
}
// Once a pass: the schedule that was started is neither on nor snoozed any more. Not by its own end, it was ended
// by hand (everything turned off, a favourite or a sound started, its light and sound switched off from an app):
// that is kept where a power cut does not erase it, so the cut does not bring the run back (see CutNote). A
// schedule that takes over from another is told in decide_(), and writes nothing.
void Scheduler::watch_run() {
  if (run_.entry >= 0 && active_schedule_ != run_.entry && snoozed_schedule_ != run_.entry) {
    const auto run = run_;
    const bool own = own_end_;
    decide_run_(own ? Decision::ENDED : Decision::STOPPED);
    if (!own || hand_timer_end_) keep_cut_(run.entry, run.local_date, run.hour, run.minute, CutWhat::ENDED);
  } else if (run_.starting != 0 && static_cast<uint32_t>(act_.now_ms() - run_started_at_) >= START_WINDOW_MS) {
    start_whole();
  }
  own_end_ = hand_timer_end_ = false;
}
// The mark no longer says how far its clock was from UTC: the difference to now is then never taken for the hour
// summer time moves (kept so across a restart that comes before the next tick).
void Scheduler::clock_moved() {
  zone_changed_ = true;
  if (minute_mark_ != nullptr && valid_minute_mark(*minute_mark_)) minute_mark_->reserved = 0;
}
void Scheduler::minute_tick(int day_of_week, int hour, int minute, uint32_t local_date) {
  today_ = local_date;
  tick_into_ms_ = ms_into_minute(act_.wall_clock(), hour * 60 + minute);
  catch_up_(day_of_week, hour, minute, local_date);
  act_.minute_begins(local_date, hour * 60 + minute);
  // A "started ahead of its time" mark that has run out is taken off here, not only at its schedule's minute: a mark
  // left standing (its schedule paused meanwhile) would read as still to come once the millisecond clock wraps.
  for (size_t index = 0; index < SCHEDULE_COUNT; index++) {
    if (skip_start_set_[index] && static_cast<int32_t>(act_.now_ms() - skip_start_until_[index]) >= 0) skip_start_set_[index] = false;
  }
  const int minute_of_day = hour * 60 + minute;
  const uint64_t wall = act_.wall_clock();
  const uint8_t offset = utc_offset_code(wall, minute_of_day);
  // Not in the first seconds after a start (the card and the player are not up, and what was on is decided first):
  // the minutes that were missed keep until the next look.
  const bool settled = act_.settled();
  Due due{};
  if (minute_mark_ != nullptr && settled) {
    const bool zone_changed = zone_changed_;  // see clock_moved()
    zone_changed_ = false;
    // The minutes the clock itself was put forward or back since the mark (the night summer time begins or ends)
    // are no minutes that passed: a schedule in the hour that never came is started now, as on its minute, and one
    // from before the change is as late as the time that really went by (true_lateness()).
    const uint8_t offset_then = !zone_changed && valid_minute_mark(*minute_mark_) ? minute_mark_->reserved : 0;
    const int shift = clock_shift_minutes(offset_then, offset);
    // The clock was put back by more than an hour and a bit: it was set anew. The schedules marked as had today
    // whose minute is now, or still to come, were had by a clock that was ahead; they are to come again.
    // (Not when the timezone was changed: what started on this date stays had.)
    if (!zone_changed && shift == 0 && set_back_from_mark(*minute_mark_, local_date, minute_of_day)) {
      for (size_t index = 0; index < SCHEDULE_COUNT; index++) {
        const auto &e = schedules_.entries[index];
        if (last_schedule_date_[index] > local_date ||
            (last_schedule_date_[index] == local_date && e.hour * 60 + e.minute >= minute_of_day))
          last_schedule_date_[index] = 0;
      }
    }
    // The Hatch ran all the while and less than five minutes went by: then a gap is the clock's own jump.
    // (After a change of the timezone the minutes gone over are looked at however many they are.)
    const bool clock_jumped = !zone_changed && ticked_ && static_cast<uint32_t>(act_.now_ms() - last_tick_ms_) < 5 * 60000U;
    const int missed = missed_minutes(*minute_mark_, local_date, minute_of_day, clock_jumped);
    const auto code_at = [&](int minutes_ago) -> uint8_t {
      return wall >= WALL_CLOCK_VALID_MS ? act_.utc_offset_at(wall - static_cast<uint64_t>(minutes_ago) * 60000u) : 0;
    };
    for (int late = missed; late >= 1; late--) {
      int at = minute_of_day - late, day = day_of_week;
      uint32_t date = local_date;
      while (at < 0) {  // before midnight: a day earlier
        at += 1440;
        day = day == 1 ? 7 : day - 1;
        date = local_date_before(date);
      }
      run_minute_(day, at / 60, at % 60, date, true_lateness(late, shift, offset_then, offset, code_at), due, false);
    }
  }
  // A minute already looked at (the mark says so: a restart within it, its mark carried through) is not looked at
  // again: its schedule would start a second time, from its start, with a new end.
  const bool already = minute_mark_ != nullptr && valid_minute_mark(*minute_mark_) && local_date != 0 &&
                       minute_mark_->local_date == local_date && minute_mark_->minute == minute_of_day;
  if (!already) run_minute_(day_of_week, hour, minute, local_date, 0, due, true);
  start_due_(due);
  if (minute_mark_ != nullptr && settled && local_date != 0 && day_of_week >= 1 && day_of_week <= 7)
    set_minute_mark(*minute_mark_, local_date, minute_of_day, day_of_week, offset);
  last_tick_ms_ = act_.now_ms();
  ticked_ = true;
  tick_into_ms_ = 0;
}
// The schedules of one minute. `late_minutes`: 0 at the minute itself; otherwise the minute was not looked at when
// it came (a restart or a time without a clock covered it, or the clock jumped over it). The one to start is put
// in `due` (and whatever an earlier minute had put there is told as missed: see the rule at the top of
// scheduler.h); start_due_() makes the start. `present`: this is the minute the clock shows now. Skip and once: the rule is there too. True when this minute has one.
bool Scheduler::run_minute_(int day_of_week, int hour, int minute, uint32_t local_date, int late_minutes, Due &due, bool present) {
  bool found = false;
  for (size_t index = 0; index < SCHEDULE_COUNT; index++) {
    const auto &e = schedules_.entries[index];
    if (!schedule_due(e, day_of_week, hour, minute)) continue;
    if (local_date != 0 && last_schedule_date_[index] == local_date) continue;
    // Mark the entire matching minute, including ties, before a fall-back hour repeats it.
    last_schedule_date_[index] = local_date;
    // It was started ahead of its time today (start_next_schedule()): this is that start's minute, already had. A
    // skip that was asked for is used up on it all the same: it was for this minute.
    if (skip_start_set_[index]) {
      skip_start_set_[index] = false;
      if (static_cast<int32_t>(act_.now_ms() - skip_start_until_[index]) < 0) {
        use_skip_(index, local_date, hour, minute, false);
        decide_(index, local_date, hour, minute, Decision::ALREADY);
        continue;
      }
    }
    // Left out this time ("not tomorrow"): one fewer to leave out, whatever would have become of this minute.
    if (use_skip_(index, local_date, hour, minute)) continue;
    if (found) {
      decide_(index, local_date, hour, minute, Decision::SECOND);
      continue;
    }
    RoutinePlan plan{};
    const bool has_plan = store_.favorites[e.slot].used && act_.plan_of(store_.favorites[e.slot], plan);
    // Late: only within its bounds, and never over what a person started since (the rule at the top of scheduler.h).
    if (late_minutes != 0) {
      const uint16_t length = with_length_(e).minutes;
      const int most = has_plan && plan.wake_alarm ? LATE_ALARM_MINUTES_MAX : length != 0 ? LATE_START_MINUTES_MAX : MISSED_MINUTES_MAX;
      if (late_minutes > most || (length != 0 && late_minutes >= static_cast<int>(length)) || act_.on_by_hand()) {
        decide_(index, local_date, hour, minute, Decision::MISSED);
        continue;
      }
    }
    if (!store_.favorites[e.slot].used) {
      ESP_LOGW(TAG, "Schedule for %02d:%02d skipped: favorite %d is empty", hour, minute, static_cast<int>(e.slot));
      decide_(index, local_date, hour, minute, Decision::EMPTY);
      continue;
    }
    // A schedule that is still the one running is started again like any other: "the one running" is not known for
    // sure here (a light or sound turned on or off through Home Assistant's entities does not pass the controller).
    // The date mark above is what keeps a repeated hour from repeating it.
    if (has_plan && ((plan.wake_alarm && !act_.alarms_enabled()) || (plan.wait_if_playing && act_.anything_on()))) {
      decide_(index, local_date, hour, minute,
              plan.wake_alarm && !act_.alarms_enabled() ? Decision::ALARMS_OFF : Decision::WAITING);
      continue;
    }
    // One schedule per minute, the lowest working entry; and of the minutes gone through, the latest.
    if (due.index >= 0) decide_(due.index, due.local_date, due.hour, due.minute, Decision::MISSED);
    due = Due{static_cast<int>(index), local_date, hour, minute, late_minutes};
    found = true;
    // The present minute is the last one gone through: its start is made here, so that what is told about the
    // minute's other schedules follows it, as it does on any minute.
    if (present) start_due_(due);
  }
  return found;
}
void Scheduler::start_due_(Due &due) {
  if (due.index < 0) return;
  const Due d = due;
  due = Due{};
  if (d.late != 0)
    ESP_LOGI(TAG, "The schedule of %02d:%02d is started %d minute(s) late: its minute was missed (a restart, or the clock moved on)",
             d.hour, d.minute, d.late);
  const bool started = start_schedule_(d.index, d.late, tick_into_ms_);
  decide_(d.index, d.local_date, d.hour, d.minute, started ? Decision::STARTED : Decision::FAILED);
  // One that runs once pauses itself now that it has run (kept: it can be switched on again).
  if (started) use_once_(d.index);
}
NextStart Scheduler::next_start() {
  ComingEntry coming[SCHEDULE_COUNT]{};
  for (size_t index = 0; index < SCHEDULE_COUNT; index++) {
    const auto &e = schedules_.entries[index];
    if (!e.used || e.paused || !store_.favorites[e.slot].used) continue;
    RoutinePlan plan{};
    if (act_.plan_of(store_.favorites[e.slot], plan) && plan.wake_alarm && !act_.alarms_enabled()) continue;
    // Started ahead of its time: its own minute passes without a start, and uses up a skip if one was asked for.
    const bool had = skip_start_set_[index] && static_cast<int32_t>(act_.now_ms() - skip_start_until_[index]) < 0;
    coming[index] = ComingEntry{true, e.days, e.hour, e.minute, static_cast<uint8_t>(had && e.skip == 0 ? 1 : e.skip)};
  }
  return hatch_plus::next_start(coming, SCHEDULE_COUNT, local_day_, local_minute_);
}
bool Scheduler::start_next_schedule() {
  if (local_day_ < 1 || local_day_ > 7) return false;
  const int week = 7 * 1440, now = (local_day_ - 1) * 1440 + local_minute_;
  int found = -1, wait = 0;
  for (size_t index = 0; index < SCHEDULE_COUNT; index++) {
    const auto &e = schedules_.entries[index];
    if (!e.used || e.paused || !store_.favorites[e.slot].used) continue;
    RoutinePlan plan{};
    // Never a wake alarm: started in the night by "bedtime now", it would ring at once, and not when it should.
    if (act_.plan_of(store_.favorites[e.slot], plan) && plan.wake_alarm) continue;
    for (int day = 0; day < 7; day++) {
      if (!(e.days & (1 << day))) continue;
      const int until = (day * 1440 + e.hour * 60 + e.minute - now + week) % week;
      if (until >= 1 && until <= NEXT_SCHEDULE_WITHIN_MINUTES && (found < 0 || until < wait)) {
        found = static_cast<int>(index);
        wait = until;
      }
    }
  }
  if (found < 0 || !start_schedule_(found)) return false;
  const auto e = with_length_(schedules_.entries[found]);
  // Its end stays where it was: the time until its own start comes on top of its length.
  if (e.minutes != 0) off_timer_at_ = act_.now_ms() + static_cast<uint32_t>(wait + e.minutes) * 60000U;
  skip_start_set_[found] = true;
  skip_start_until_[found] = act_.now_ms() + static_cast<uint32_t>(wait + 2) * 60000U;
  decide_(found, local_minute_ + wait >= 1440 ? local_date_after(today_) : today_, e.hour, e.minute, Decision::EARLY);
  // This was its one run. (A skip is left for its own minute: see the rule at the top of scheduler.h.)
  use_once_(found);
  return true;
}
// `already_minutes` and `into_minute_ms`: how far into the schedule this start is (picked up after a power cut, or
// made late in its minute); its end and its slow light are counted from the schedule's own start.
bool Scheduler::start_schedule_(int index, int already_minutes, uint32_t into_minute_ms) {
  if (into_minute_ms >= 60000U) into_minute_ms = 0;
  // The length is read before the favourite is applied: applying it cannot change it, but this is plainer.
  const auto e = with_length_(schedules_.entries[index]);
  const int left = e.minutes == 0 ? 0 : std::max(1, static_cast<int>(e.minutes) - already_minutes);
  // Picked up late, the light takes what is left of its sunrise.
  const int fade_in = std::max(0, static_cast<int>(schedules_.entries[index].fade_in) - already_minutes);
  StartHow how{};
  how.light_fade_ms = fade_in > 0 ? static_cast<uint32_t>(fade_in) * 60000U - into_minute_ms : 0;
  // Picked up late, the sound takes what is left of its slow start too.
  const int sound_in = std::max(0, static_cast<int>(schedules_.entries[index].sound_in) - already_minutes);
  how.sound_ramp_ms = sound_in > 0 ? static_cast<uint32_t>(sound_in) * 60000U - into_minute_ms : 0;
  if (!act_.apply_favorite(e.slot, how)) return false;
  note_("a schedule", already_minutes > 0 ? "Started %s (%02d:%02d, %d min late)" : "Started %s (%02d:%02d)",
        act_.favorite_label(e.slot).c_str(), e.hour, e.minute, already_minutes);
  fresh_start_ = already_minutes == 0;
  active_schedule_ = index;
  hand_timer_ = false;
  off_timer_active_ = e.minutes != 0;
  // At least a minute of the schedule is left, and less than a minute of that minute is gone: the end is to come.
  off_timer_at_ = act_.now_ms() + static_cast<uint32_t>(left) * 60000U - (e.minutes != 0 ? into_minute_ms : 0U);
  // A wind-down needs an end to wind down to, and comes after the sunrise: it is cut to the time that is left once
  // the light is up. Not for a routine of several steps (a later step's light would come on in the middle of it).
  const PlanNow plan = act_.plan_now();
  int out = e.minutes == 0 || (plan.slot >= 0 && plan.extra_count != 0) ? 0 : std::min<int>(schedules_.entries[index].fade_out, left - fade_in);
  if (out < 0) out = 0;
  end_wind_down_();
  wind_down_ms_ = static_cast<uint32_t>(out) * 60000U;
  // One that begins with the schedule (the light goes down over all of it): the light is put up at once, with no
  // fade of its own, or the wind-down would begin from a light that is still dark.
  LightNow light = act_.light_now();
  if (out > 0 && out == left && !light.night_button && light.on) {
    act_.light_at_once();
    light = act_.light_now();
  }
  handover_tried_ = false;
  // The slow start is under way from here: only with time still to run, for a light of the schedule's own that is
  // on and plays no effect (the rainbow, a candle...). With the colours of a sunrise where the schedule asks for
  // them; picked up late, the sunrise goes on from where it would be by now.
  const auto &f = store_.favorites[e.slot];
  if (fade_in > 0 && f.used && f.light_on && effect_of_flags(f.flags) == EFFECT_NONE && !light.night_button && light.on) {
    const uint32_t total = static_cast<uint32_t>(schedules_.entries[index].fade_in) * 60000U;
    const uint32_t already =
        static_cast<uint32_t>(static_cast<int>(schedules_.entries[index].fade_in) - fade_in) * 60000U + into_minute_ms;
    if (schedules_.entries[index].sunrise) {
      begin_sunrise_(f, total, already);
    } else {
      slow_light_active_ = true;
      slow_light_started_ = act_.now_ms() - already;
      slow_light_ms_ = total;
      slow_light_to_ = light.values;
    }
  }
  return true;
}
// Whether another schedule that would really start is set for this minute or the next (the seconds are not known
// here; local_day_ and local_minute_ are kept current by refresh_local_settings()).
bool Scheduler::schedule_follows_() {
  if (local_day_ < 1 || local_day_ > 7) return false;
  for (int ahead = 0; ahead < 2; ahead++) {
    int minute = local_minute_ + ahead, day = local_day_;
    if (minute >= 1440) {
      minute -= 1440;
      day = day % 7 + 1;
    }
    for (size_t i = 0; i < SCHEDULE_COUNT; i++) {
      const auto &e = schedules_.entries[i];
      if (static_cast<int>(i) == active_schedule_ || !schedule_due(e, day, minute / 60, minute % 60) ||
          !store_.favorites[e.slot].used) continue;
      RoutinePlan plan{};
      // One that waits while the Hatch is busy, or an alarm while alarms are off, would not take over.
      if (act_.plan_of(store_.favorites[e.slot], plan) &&
          (plan.wait_if_playing || (plan.wake_alarm && !act_.alarms_enabled()))) continue;
      return true;
    }
  }
  return false;
}
}  // namespace esphome::hatch_plus
