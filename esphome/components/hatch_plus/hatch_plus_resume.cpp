// Going back to what was on after a restart: the note of the light, the sound and the plan's step, its copy in
// flash across an orderly restart, and the correction for the time the restart took. What a schedule adds to the
// note is the Scheduler's.
#include "hatch_plus.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"
#include <cstring>
#include <memory>

namespace esphome::hatch_plus {
static const char *const TAG = "hatch_plus";
// ---- Going back to what was on after a restart (see ResumeRecord) ---------------------------------
// Once, a few seconds after the start: if the note is whole, nothing has been started in the meantime, and it has
// not already failed twice in a row, the light and the card sound it describes come back, with the usual fades.
// From then on the note is refreshed every second from what is on.
void HatchPlus::resume_loop_() {
  if (resume_ == nullptr) return;
  const uint32_t now = millis();
  if (!resume_decided_) {
    // At the first pass, before the decision: a slow start that the restart interrupted has its light put where it
    // had got to. ESPHome has just put the light back where it was heading, which is all the way up.
    if (!early_hold_tried_) {
      early_hold_tried_ = true;
      if (!touched_ && scheduler_.schedule_note() != nullptr && valid_resume(*resume_) && resume_tries_() < 2)
        scheduler_.hold_slow_light(*resume_, *scheduler_.schedule_note());
    }
    if (static_cast<uint32_t>(now - started_at_) < RESUME_DELAY_MS) return;
    resume_decided_ = true;
    resume_noted_at_ = now;
    // A snoozed alarm has nothing on, so the note of what was on does not speak for it: it has its own.
    if (!touched_ && !playing_()) scheduler_.restore_snooze();
    // A schedule whose start the restart cut short. From its minute until its sound plays and the next note says
    // so (the old sound's fade-out, the player's start, up to RESUME_NOTE_MS to the note; a web sound is never in
    // the note), the note of what was on holds the light without the sound, or still what was on before, or
    // nothing, while the minute already counts as looked at. Going back to that note would bring half of the
    // schedule or none of it: it is begun again instead, whole.
    if (!touched_ && !playing_() && scheduler_.begin_again()) {
      resume_->magic = 0;
      return;
    }
    // The light being on already says nothing: ESPHome puts the light back by itself after a restart, as it was,
    // without the rainbow. A button, a favourite or a sound since the start means someone was quicker.
    if (touched_ || playing_() || !valid_resume(*resume_) || resume_tries_() >= 2) {
      // Given up after two tries: nothing else may bring the same thing back at this start either (the Scheduler's catch-up).
      resume_given_up_ = valid_resume(*resume_) && resume_tries_() >= 2;
      resume_->magic = 0;
      if (routine_resume_ != nullptr) routine_resume_->check = 0;
      scheduler_.restore_run(-1);
      return;
    }
    const ResumeRecord record = *resume_;
    resume_attempts_ = resume_tries_() + 1;
    resumed_at_ = now;
    // Counted before anything starts: if this is what makes the Hatch restart, the third start leaves it be.
    resume_->attempts = resume_attempts_;
    resume_->check = resume_check(*resume_);
    resume_applied_ = true;
    apply_resume_(record);
    scheduler_.restore_run(record.slot);
    // The time of the note stays with it: a restart before the next note still finds it.
    if (note_time_ != nullptr && valid_note_time(*note_time_, record.check))
      set_note_time(*note_time_, resume_->check, note_time_wall(*note_time_), note_time_->wind_down_ms);
    if (scheduler_.schedule_note() != nullptr && valid_schedule_note(*scheduler_.schedule_note()) && scheduler_.schedule_note()->base_check == record.check) {
      scheduler_.schedule_note()->base_check = resume_->check;
      scheduler_.schedule_note()->check = schedule_note_check(*scheduler_.schedule_note());
    }
    return;
  }
  if (static_cast<uint32_t>(now - resume_noted_at_) < RESUME_NOTE_MS) return;
  // During a spoken line the note stays the one from before it: a restart inside the line (leaving travel mode)
  // brings back the sound that gave way, not the line.
  if (interlude_.on()) return;
  resume_noted_at_ = now;
  if (resume_attempts_ != 0 && static_cast<uint32_t>(now - resumed_at_) >= RESUME_SETTLED_MS) resume_attempts_ = 0;
  note_resume_();
}
// The note as flash holds it from the restart that was asked for (see ResumeCarry). It is erased before anything is
// done with it, and used only when the restart was an orderly one. It is then the note to go by even when the
// memory holds a whole one: it was written last, and after an update the memory may be laid out differently, so
// that what is whole there can be a note from an earlier program.
void HatchPlus::carry_in_() {
  // The minute mark first, carried the same way in a record of its own. Erased before it is used, like the notes.
  minute_carry_preference_ = global_preferences->make_preference<MinuteMark>(MINUTE_CARRY_KEY);
  {
    MinuteMark carried{};
    if (minute_carry_preference_.load(&carried) && carried.magic == MINUTE_MARK_MAGIC) {
      MinuteMark spent{};
      if (minute_carry_preference_.save(&spent) && global_preferences->sync() && orderly_restart_ &&
          scheduler_.minute_mark() != nullptr && valid_minute_mark(carried))
        *scheduler_.minute_mark() = carried;
    }
  }
  // The time of the note, carried the same way in a record of its own (see NoteTime).
  note_time_carry_preference_ = global_preferences->make_preference<NoteTime>(NOTE_TIME_CARRY_KEY);
  {
    NoteTime carried{};
    if (note_time_carry_preference_.load(&carried) && carried.magic == NOTE_TIME_MAGIC) {
      NoteTime spent{};
      if (note_time_carry_preference_.save(&spent) && global_preferences->sync() && orderly_restart_ && note_time_ != nullptr)
        *note_time_ = carried;
    }
  }
  // The schedule's note (see ScheduleNote), the same way. After an orderly restart the one in flash is the one that
  // counts, also when it says "nothing": the memory may hold one that is not this restart's.
  schedule_note_carry_preference_ = global_preferences->make_preference<ScheduleNote>(SCHEDULE_NOTE_CARRY_KEY);
  {
    ScheduleNote carried{};
    bool usable = false;
    if (schedule_note_carry_preference_.load(&carried) && carried.magic == SCHEDULE_NOTE_MAGIC) {
      ScheduleNote spent{};
      usable = schedule_note_carry_preference_.save(&spent) && global_preferences->sync() && valid_schedule_note(carried);
    }
    if (orderly_restart_ && scheduler_.schedule_note() != nullptr) {
      if (usable) *scheduler_.schedule_note() = carried;
      else scheduler_.schedule_note()->magic = 0;
    }
  }
  // The run note (see RunNote), the same way.
  run_note_carry_preference_ = global_preferences->make_preference<RunNote>(RUN_CARRY_KEY);
  {
    RunNote carried{};
    bool usable = false;
    if (run_note_carry_preference_.load(&carried) && carried.magic == RUN_NOTE_MAGIC) {
      RunNote spent{};
      usable = run_note_carry_preference_.save(&spent) && global_preferences->sync() && valid_run_note(carried);
    }
    if (orderly_restart_ && scheduler_.run_note() != nullptr) {
      if (usable) *scheduler_.run_note() = carried;
      else scheduler_.run_note()->magic = 0;
    }
  }
  // Read and erased whether or not this build goes back to anything: one left lying would be taken, weeks old, by
  // a later build that does.
  carry_preference_ = global_preferences->make_preference<ResumeCarry>(CARRY_STORAGE_KEY);
  auto carry = std::make_unique<ResumeCarry>();
  if (!carry_preference_.load(carry.get()) || carry->magic != CARRY_MAGIC) return;
  auto spent = std::make_unique<ResumeCarry>();
  std::memset(spent.get(), 0, sizeof(ResumeCarry));
  // If it cannot be erased it is not used: it would be there again, the same, at every restart after this one.
  if (!carry_preference_.save(spent.get()) || !global_preferences->sync()) return;
  if (resume_ == nullptr || !orderly_restart_) return;
  // What flash carried is what was so at the restart, also when that was "nothing on": a whole note in the memory
  // then is not this restart's (after an update the memory may be laid out differently, and hold an earlier one).
  if (!valid_resume(carry->resume)) {
    resume_->magic = 0;
    if (routine_resume_ != nullptr) routine_resume_->check = 0;
    return;
  }
  if (!valid_resume(*resume_)) ESP_LOGI(TAG, "What was on before the restart is taken from flash: the memory it is kept in came up empty");
  *resume_ = carry->resume;
  if (routine_resume_ != nullptr) *routine_resume_ = carry->routine;
  // The restart was one that was asked for (an update, leaving travel mode or Bluetooth mode, the Restart button):
  // going back to this did not cause it, so it is not one of the two tries (see resume_tries_).
  resume_asked_ = true;
}
// A cold start cannot trust the retained memory. A saved loop is eligible only while the same
// favorite still exists. The ordinary restart and schedule records have their own recovery paths.
bool HatchPlus::power_matches_(const ResumeRecord &r) const {
  if (!r.playing || !r.repeat || r.volume <= 0 || r.off_in_ms || !valid_index(r.slot) ||
      store_.selected != r.slot) return false;
  const auto &f = store_.favorites[r.slot];
  return f.used && !f.snapshot && !f.timer_code && f.repeat && routine_reference(f) < 0 &&
         card_uri(f.uri) && std::strcmp(f.uri, r.uri) == 0;
}

bool HatchPlus::clear_power_favorite_() {
  power_slot_ = -1;
  power_candidate_ = 0;
  if (!power_saved_) return true;
  ResumeRecord empty{};
  if (!power_favorite_preference_.save(&empty) || !global_preferences->sync()) {
    ESP_LOGW(TAG, "Could not clear the saved favorite");
    return false;
  }
  power_saved_ = false;
  return true;
}

void HatchPlus::load_power_favorite_() {
  power_favorite_preference_ = global_preferences->make_preference<ResumeRecord>(POWER_FAVORITE_KEY);
  auto saved = std::make_unique<ResumeRecord>();
  if (!power_favorite_preference_.load(saved.get()) || !valid_resume(*saved)) return;
  // Consume it before playback. An unstable supply cannot keep replaying the same loop at every start.
  power_saved_ = true;
  if (!clear_power_favorite_() || !power_matches_(*saved) || saved->attempts != 0) return;
  if (power_lost_) *resume_ = *saved;
  // A warm restart must still use the newer retained snapshot, including a stop or mute.
  if (valid_resume(*resume_) && power_matches_(*resume_) && resume_->slot == saved->slot)
    power_slot_ = saved->slot;
}

void HatchPlus::note_power_favorite_(const ResumeRecord &r) {
  if (power_slot_ < 0 || power_slot_ != r.slot || !power_matches_(r) || scheduler_.snoozed() ||
      scheduler_.end_set() || runner_.slot() >= 0) {
    if (power_saved_) clear_power_favorite_();
    power_candidate_ = 0;
    return;
  }
  // A recovered loop earns another cold start only after a minute of stable playback.
  if (r.attempts || !light_sound_.fade_idle() || (power_saved_ && r.check == power_check_)) {
    power_candidate_ = 0;
    return;
  }
  const uint32_t now = millis();
  if (power_candidate_ != r.check) {
    power_candidate_ = r.check;
    power_changed_at_ = now;
    return;
  }
  // Coalesce slider movements. No writes for elapsed time or playback position.
  if (now - power_changed_at_ < 3000) return;
  power_changed_at_ = now;
  if (power_favorite_preference_.save(&r) && global_preferences->sync()) {
    power_check_ = r.check;
    power_saved_ = true;
  } else {
    ESP_LOGW(TAG, "Could not save the playing favorite");
  }
}

void HatchPlus::on_shutdown() {
  keep_clock_(true);
  write_cut_note_();  // one that still waited for a fade to end
  if (keep_decision_()) global_preferences->sync();  // the last decision about a schedule (see DecisionNote)
  // The last minute looked at: an update's restart then does not lose the minutes it covers (see MinuteMark).
  if (scheduler_.minute_mark() != nullptr && valid_minute_mark(*scheduler_.minute_mark()) && minute_carry_preference_.save(scheduler_.minute_mark()))
    global_preferences->sync();
  if (scheduler_.schedule_note() != nullptr && valid_schedule_note(*scheduler_.schedule_note()) && schedule_note_carry_preference_.save(scheduler_.schedule_note()))
    global_preferences->sync();
  if (scheduler_.run_note() != nullptr && valid_run_note(*scheduler_.run_note()) && run_note_carry_preference_.save(scheduler_.run_note()))
    global_preferences->sync();
  if (resume_ == nullptr) return;
  // The time of the note goes first: the next start takes it only with the note it belongs to.
  if (note_time_ != nullptr && valid_resume(*resume_) && valid_note_time(*note_time_, resume_->check) &&
      note_time_carry_preference_.save(note_time_))
    global_preferences->sync();
  auto carry = std::make_unique<ResumeCarry>();
  std::memset(carry.get(), 0, sizeof(ResumeCarry));
  carry->magic = CARRY_MAGIC;
  // With nothing on, the note says so (its own mark stays 0): the next start then goes back to nothing.
  if (valid_resume(*resume_)) {
    carry->resume = *resume_;
    if (routine_resume_ != nullptr) carry->routine = *routine_resume_;
  }
  if (carry_preference_.save(carry.get())) global_preferences->sync();
}
void HatchPlus::note_resume_() {
  ResumeRecord r;
  std::memset(&r, 0, sizeof(r));
  const auto &v = light_->remote_values;
  r.light_on = v.is_on() ? 1 : 0;
  LightSnapshot::of(v).to_record(r);
  r.effect = r.light_on ? light_effect() : EFFECT_NONE;
  const uint32_t wind_down = scheduler_.note_light(r);
  // A sound that is muted or paused is not brought back as a sound that plays.
  const std::string uri = playing_() && !player_->is_muted() && resume_uri_ ? resume_uri_() : std::string();
  if (resumable_uri(uri)) {
    r.playing = 1;
    std::memcpy(r.uri, uri.data(), uri.size());
  }
  r.volume = light_sound_.volume_heading();
  r.repeat = loop_switch_ == nullptr || loop_switch_->state ? 1 : 0;
  r.slot = static_cast<int8_t>(store_.selected);
  r.clock_held = clock_held_ ? 1 : 0;
  r.clock_step = clock_held_ ? clock_held_step_ : 0;
  r.off_in_ms = scheduler_.off_in_ms();
  r.attempts = resume_attempts_;
  r.magic = r.light_on || r.playing ? RESUME_MAGIC : 0;
  r.check = resume_check(r);
  *resume_ = r;
  if (note_time_ != nullptr) {
    // The time only from a clock that has been set since this start (wall_clock()): a reading from before the
    // restart would make the next restart look hours long.
    if (r.magic != 0) set_note_time(*note_time_, r.check, wall_clock(), wind_down);
    else note_time_->magic = 0;
  }
  note_routine_(r);
  note_power_favorite_(r);
  scheduler_.note_schedule(r);
  // A schedule's start is whole once this note tells all of it: its sound by name (while the volume still comes up
  // the sound is on already), or that it has none. A web sound is never in the note: its start stays open until the
  // Scheduler closes it (START_WINDOW_MS), and a restart until then begins the schedule again.
  // A schedule's own light that is off while its start is still open was switched off by a person (from an app;
  // the controller is not told): a restart must not begin the schedule again, whole, over that.
  const int starting = scheduler_.start_pending() ? scheduler_.active_schedule() : -1;
  if (valid_schedule_index(starting) && schedules_.entries[starting].used && store_.favorites[schedules_.entries[starting].slot].light_on &&
      !light_->remote_values.is_on() && !scheduler_.winding_down())
    scheduler_.hand_at_start();
  if (scheduler_.start_pending() && (light_sound_.fade_idle() || light_sound_.fading_in()) && (!light_sound_.expects_sound() || r.playing == 1))
    scheduler_.start_whole();
}
void HatchPlus::note_routine_(const ResumeRecord &r) {
  if (routine_resume_ == nullptr) return;
  routine_resume_->check = 0;
  if (r.magic == 0 || runner_.slot() < 0 || (r.playing ? runner_.uri() != r.uri : !runner_.uri().empty())) return;
  const int record = routine_reference(store_.favorites[runner_.slot()]);
  if (record < 0) return;
  RoutineResume note{};
  note.base_check = r.check;
  note.elapsed_ms = millis() - runner_.step_started();
  const int32_t position = r.playing && resume_position_ ? resume_position_() : -1;
  note.position_ms = position > 0 ? static_cast<uint32_t>(position) : 0;
  note.record = static_cast<int8_t>(record);
  note.step = static_cast<int8_t>(runner_.step());
  note.schedule = static_cast<int8_t>(scheduler_.active_schedule());
  note.check = routine_resume_check(note);
  *routine_resume_ = note;
}
void HatchPlus::restore_routine_(const ResumeRecord &r) {
  if (routine_resume_ == nullptr) return;
  const auto note = *routine_resume_;
  routine_resume_->check = 0;
  if (note.check == 0 || note.base_check != r.check || note.check != routine_resume_check(note) ||
      note.record < 0 || note.record >= ROUTINE_RECORDS || note.step < 0) return;
  for (size_t slot = 0; slot < FAVORITE_COUNT; slot++) {
    const auto &f = store_.favorites[slot];
    if (routine_reference(f) != note.record || !load_routine(f, runner_.plan_buffer()) || note.step > runner_.plan().extra_count) continue;
    const char *uri = note.step == 0 ? f.uri : runner_.plan().extra[note.step - 1].uri;
    if (r.playing ? std::strcmp(uri, r.uri) != 0 : uri[0] != 0) return;
    // Only a scheduled start records a schedule index. A manual play can use that exact same favorite.
    step_run_scheduled_ = valid_schedule_index(note.schedule);
    runner_.restore(static_cast<int>(slot), note.step, uri, note.elapsed_ms);
    if (valid_schedule_index(note.schedule) && schedules_.entries[note.schedule].used &&
        schedules_.entries[note.schedule].slot == slot) scheduler_.set_active_schedule(note.schedule);
    if (r.playing && note.position_ms > 0 && resume_uri_ && resume_seek_) runner_.seek_when_playing(note.position_ms, millis() + 5000u);
    this->apply_child_lock_();
    auto retry = note;
    retry.base_check = resume_->check;
    retry.check = routine_resume_check(retry);
    *routine_resume_ = retry;
    return;
  }
}
// When the wall clock is known after a start that went back to what was on: the end that is coming and the time a
// step has run are moved by the time the restart took (see NoteTime). Not when they have been changed since
// (another favourite, a stop, "more time"): those were set from now, and are right as they are.
//
// By a clock that a time source has set since this start, that is done once and for good. By a clock that was only
// kept through the restart (clock_kept()) it is done at once too, but only when that cannot do harm that stays:
// the length it gives is one a restart can have (KEPT_GAP_MAX_MS at most) and leaves the end still to come. It is
// then looked at once more when a time source has set the clock, and the end moved by what the kept clock was out
// by (a second or more, and within RESTART_GAP_MAX_MS); nothing is started or begun again by that. A length the
// kept clock gives that is not believed waits for the time source; if none comes in ten minutes, what was on ends
// by the time its note said was left, which is late by the length of the restart at most.
void HatchPlus::correct_restart_gap_() {
  if (!gap_pending_ && !gap_recheck_) return;
  const uint32_t counted = millis() - gap_restored_at_;
  // The wall clock counts only once it is known since this start (wall_clock()).
  const uint64_t wall = wall_clock();
  if (wall < WALL_CLOCK_VALID_MS || (gap_recheck_ && !clock_confirmed_)) {
    // Not known (or not confirmed) within ten minutes: the times stay as they are.
    if (counted >= 10u * 60000u) gap_pending_ = gap_recheck_ = false;
    return;
  }
  if (gap_recheck_) {
    gap_recheck_ = false;
    if (wall < gap_noted_wall_) return;
    const uint64_t passed = wall - gap_noted_wall_;
    const uint64_t gap = passed > counted ? passed - counted : 0;
    if (gap > RESTART_GAP_MAX_MS) return;
    const int32_t out = static_cast<int32_t>(gap) - static_cast<int32_t>(gap_applied_);
    ESP_LOGI(TAG, "Restart length by the clock as now set: %u s from the note to now, %u s counted since; the kept clock had put it %d s from that",
             static_cast<unsigned>(passed / 1000u), static_cast<unsigned>(counted / 1000u), static_cast<int>(-out / 1000));
    if (out <= -static_cast<int32_t>(KEPT_GAP_TOLERANCE_MS) || out >= static_cast<int32_t>(KEPT_GAP_TOLERANCE_MS)) apply_gap_(out);
    return;
  }
  const uint32_t gap = restart_gap_ms(gap_noted_wall_, wall, counted);
  if (!clock_confirmed_) {
    if (gap == 0 || gap > KEPT_GAP_MAX_MS || !scheduler_.gap_leaves_time(gap)) {
      if (!gap_doubt_logged_)
        ESP_LOGI(TAG, "Restart length by the kept clock: %d s from the note to now; left for a time source to say",
                 static_cast<int>((static_cast<int64_t>(wall) - static_cast<int64_t>(gap_noted_wall_)) / 1000));
      gap_doubt_logged_ = true;
      if (counted >= 10u * 60000u) gap_pending_ = false;
      return;
    }
    gap_recheck_ = true;
    gap_applied_ = gap;
  }
  gap_pending_ = gap_by_mark_ = false;
  ESP_LOGI(TAG, "Restart length by the wall clock%s: %u s from the note to now, %u s counted since", clock_confirmed_ ? "" : " (kept, not yet set)",
           static_cast<unsigned>((wall - gap_noted_wall_) / 1000u), static_cast<unsigned>(counted / 1000u));
  apply_gap_(static_cast<int32_t>(gap));
}
// A minute is about to be looked at: the exact way first, if the wall clock is known by now; the minute mark only
// when it is not.
void HatchPlus::minute_begins(uint32_t local_date, int minute_of_day) {
  correct_restart_gap_();
  if (gap_by_mark_) {
    gap_by_mark_ = false;
    // The mark's way reads the minute off the clock: not off one that was only kept. The exact way stays open for
    // when a time source has set it.
    if (clock_set_ && !clock_confirmed_) return;
    gap_pending_ = false;
    // The minute ticks come at the minute's first second: from the middle of the mark's minute to now.
    const int since = local_date == 0 ? -1 : minutes_since_mark(gap_mark_, local_date, minute_of_day);
    if (since >= 1) {
      const uint32_t passed = static_cast<uint32_t>(since) * 60000u - MARK_GUESS_INTO_MINUTE_MS;
      const uint32_t counted = millis() - gap_restored_at_;
      ESP_LOGI(TAG, "Restart length by the minute mark: %d minute(s) since it, %u s counted since", since, static_cast<unsigned>(counted / 1000u));
      if (passed > counted && passed - counted <= RESTART_GAP_MAX_MS) apply_gap_(static_cast<int32_t>(passed - counted));
    }
  }
}
void HatchPlus::apply_gap_(int32_t gap) {
  if (gap == 0) return;
  bool moved = scheduler_.shift_by_gap(gap, gap_recheck_);
  if (gap_routine_slot_ >= 0 && runner_.slot() == gap_routine_slot_ && runner_.step() == gap_routine_step_ &&
      runner_.step_started() == gap_step_started_) {
    runner_.shift_start(gap);
    gap_step_started_ = runner_.step_started();
    moved = true;
  }
  if (gap < 0) {
    if (moved) ESP_LOGI(TAG, "The restart took %d s less than the kept clock said: the end and the step's time are put on by that", static_cast<int>(-gap / 1000));
    return;
  }
  if (moved) ESP_LOGI(TAG, "The restart took %u s more than was counted: the end and the step's time are put back by that", static_cast<unsigned>(gap / 1000));
  else ESP_LOGI(TAG, "The restart took %u s more than was counted, but the end was changed since (end %s, %s): left as it is",
                static_cast<unsigned>(gap / 1000), scheduler_.end_set() ? "on" : "off", scheduler_.end_as_restored() ? "same" : "moved");
}
void HatchPlus::apply_resume_(const ResumeRecord &r) {
  started_by_hand_ = false;
  ESP_LOGI(TAG, "Back to what was on before the restart: light %s, sound %s", r.light_on ? "on" : "off", r.playing ? r.uri : "none");
  note_("the Hatch", "Back to what was on before the restart");
  Favorite f{};
  f.light_on = r.light_on;
  LightSnapshot::of_record(r).to_record(f);
  f.flags = flags_with_effect(FLAG_STOCK_SCALE, r.effect);
  // A slow start that the restart interrupted goes on from where it was, over the time it had left: the light is
  // not brought up in a second as any other light is.
  ScheduleNote slow{};
  if (scheduler_.schedule_note() != nullptr) slow = *scheduler_.schedule_note();
  scheduler_.resume_begins();
  if (!slow_start_noted(r, slow)) {
    light_sound_.show_light(f);
  } else if (slow.light_sunrise != 0) {
    light_sound_.show_light(f, slow.light_ms - slow.light_gone_ms);
    scheduler_.resume_sunrise(f, slow.light_ms, slow.light_gone_ms);
  } else {
    scheduler_.hold_slow_light(r, slow);
    light_sound_.show_light(f, slow.light_ms - slow.light_gone_ms);
    scheduler_.resume_slow_light(slow.light_ms, slow.light_gone_ms);
  }
  if (r.clock_held == 1 && r.clock_step < CLOCK_STEPS) hold_clock_(setting_of_step(r.clock_step));
  if (r.off_in_ms != 0) scheduler_.resume_end(r.off_in_ms);
  restore_routine_(r);
  // The times just put back count from now; the restart took longer than that. Put right as soon as the wall clock
  // says by how much (see NoteTime), which may be now; or, for a note without a time, at the first minute.
  gap_pending_ = gap_by_mark_ = gap_recheck_ = gap_doubt_logged_ = false;
  gap_applied_ = 0;
  NoteTime noted{};
  if (note_time_ != nullptr) noted = *note_time_;
  const bool with_note = valid_note_time(noted, r.check);
  gap_restored_at_ = millis();
  scheduler_.mark_restored();
  gap_routine_slot_ = runner_.slot();
  gap_routine_step_ = runner_.step();
  gap_step_started_ = runner_.step_started();
  scheduler_.resume_wind_down(with_note ? noted.wind_down_ms : 0, millis() + LIGHT_FADE_MS + 200);
  // The minute mark is the fallback: for a note without a time, or a wall clock still not known at the first minute.
  if (scheduler_.minute_mark() != nullptr && valid_minute_mark(*scheduler_.minute_mark())) {
    gap_by_mark_ = true;
    gap_mark_ = *scheduler_.minute_mark();
  }
  ESP_LOGI(TAG, "Restart length: note time %s (wall %s, wind-down %u s), minute mark %s",
           with_note ? "found" : note_time_ == nullptr ? "not kept" : noted.magic != NOTE_TIME_MAGIC ? "missing" : "not for this note",
           with_note && note_time_wall(noted) >= WALL_CLOCK_VALID_MS ? "known" : "not known",
           static_cast<unsigned>(noted.wind_down_ms / 1000u), gap_by_mark_ ? "kept" : "not kept");
  if (with_note && note_time_wall(noted) >= WALL_CLOCK_VALID_MS) {
    gap_pending_ = true;
    gap_noted_wall_ = note_time_wall(noted);
    correct_restart_gap_();
  }
  if (r.playing) light_sound_.start_sound(r.volume, r.uri, r.repeat != 0);
}
}  // namespace esphome::hatch_plus
