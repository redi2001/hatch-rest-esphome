// The Scheduler's runs: the end that is coming and its wind-down, a slow start of the light and a sunrise, a snoozed
// alarm, and what a restart note says of them. Hardware-free: see scheduler.h for what it must not know.
#include "scheduler.h"
#include "sunrise.h"
#include "esphome/core/log.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace esphome::hatch_plus {
static const char *const TAG = "hatch_plus";
bool Scheduler::put_off_end(int minutes) {
  const int32_t left = static_cast<int32_t>(off_timer_at_ - act_.now_ms());
  if (left > 0 && static_cast<uint32_t>(left) + static_cast<uint32_t>(minutes) * 60000U > MORE_TIME_CEILING_MS) return false;
  off_timer_at_ += static_cast<uint32_t>(minutes) * 60000U;
  gap_off_at_ += static_cast<uint32_t>(minutes) * 60000U;  // a correction still to come applies on top of it
  wind_down_begun_ = wind_down_light_ = false;
  return true;
}
void Scheduler::everything_off() {
  forget_run();
  off_timer_active_ = hand_timer_ = false;
  end_wind_down_();
  sunrise_active_ = slow_light_active_ = false;
  // Nothing is under way or snoozed any more, and the note says so at once (a restart in the next second would
  // otherwise bring back an alarm that was just turned off).
  if (schedule_note_ != nullptr) schedule_note_->magic = 0;
  // Turned off before its own minute, a schedule that was started early starts at its minute after all.
  for (auto &set : skip_start_set_) set = false;
}
void Scheduler::take_light_down_(uint32_t left_ms) {
  const LightNow light = act_.light_now();
  wind_down_light_ = false;
  if (left_ms == 0 || light.night_button || !light.on || light.effect != EFFECT_NONE) return;
  wind_down_from_ = light.values;
  wind_down_span_ms_ = left_ms;
  wind_down_light_at_ = act_.now_ms();
  act_.fade_light_off(left_ms);
  wind_down_light_ = true;
}
bool Scheduler::wind_down_light(LightSnapshot &at) const {
  if (!winding_down() || wind_down_span_ms_ == 0) return false;
  const uint32_t gone = act_.now_ms() - wind_down_light_at_;
  if (gone >= wind_down_span_ms_) return false;
  at = wind_down_from_;
  at.brightness = std::max(0.01f, wind_down_from_.brightness * (1.0f - static_cast<float>(gone) / static_cast<float>(wind_down_span_ms_)));
  return true;
}
void Scheduler::end_loop() {
  // Wind-down: over the last minutes of a schedule that asks for it the light goes down to nothing; the sound
  // stays until the end. Not over the night-light button's light, a rainbow or another effect: such a light is left
  // as it was put (it goes off at the end like any other).
  if (off_timer_active_ && wind_down_ms_ != 0 && !wind_down_begun_ && !wind_down_hold_.waiting(act_.now_ms())) {
    const int32_t left = static_cast<int32_t>(off_timer_at_ - act_.now_ms());
    if (left <= static_cast<int32_t>(wind_down_ms_)) {
      wind_down_begun_ = true;
      take_light_down_(left > 0 ? static_cast<uint32_t>(left) : 0);
    }
  } else if (winding_down() && static_cast<uint32_t>(act_.now_ms() - wind_down_looked_at_) >= LIGHT_LOOK_MS &&
             (wind_down_looked_at_ = act_.now_ms(), act_.light_now().on)) {
    // The light was sent to off, and is on again: given a light by hand (the page, an app, a button) while it was
    // going down. That light is put up at once (taken down from the middle of its own short fade it would never
    // be seen) and the wind-down goes on from it, over the time that is left.
    const int32_t left = static_cast<int32_t>(off_timer_at_ - act_.now_ms());
    act_.light_at_once();
    take_light_down_(left > 0 ? static_cast<uint32_t>(left) : 0);
  }
  if (off_timer_active_ && static_cast<int32_t>(act_.now_ms() - off_timer_at_) >= 0) {
    // A schedule that ends in the minute another begins (bedtime until 21:30, the night's sound from 21:30) hands
    // over to it. Its end and the other's start come due within the same second, in either order; ending first
    // meant a moment of darkness and silence before the next one faded in. So the end waits once, a minute and a
    // half at most, for that start, which then replaces this timer. If nothing starts, the end comes then.
    if (!handover_tried_ && schedule_follows_()) {
      handover_tried_ = true;
      off_timer_at_ = act_.now_ms() + SCHEDULE_HANDOVER_MS;
    } else {
      own_end_ = true;
      hand_timer_end_ = hand_timer_;
      act_.stop(hand_timer_ ? "a timer" : "its schedule");
    }
  }
}
bool Scheduler::sunrise_goal(LightSnapshot &goal) const {
  if (!sunrise_active_ || !sunrise_untouched_()) return false;
  goal = sunrise_to_;
  return true;
}
uint32_t Scheduler::note_light(ResumeRecord &r) const {
  // On its way down in a wind-down, the light is noted where it has got to (the light itself says only where it is
  // heading: off). A restart then takes it on from there.
  uint32_t wind_down = 0;
  if (off_timer_active_ && wind_down_ms_ != 0 && (!wind_down_begun_ || wind_down_light_)) wind_down = wind_down_ms_;
  LightSnapshot at;
  if (wind_down_light(at)) {
    r.light_on = 1;
    at.to_record(r);
  }
  // In a sunrise the light is noted as the schedule's own, where it is going (the light itself says only the point
  // it is being sent to just now), as it is in a plain slow start. How far the slow start has got is noted beside
  // it (note_schedule_()).
  if (sunrise_active_ && sunrise_untouched_()) {
    r.light_on = 1;
    sunrise_to_.to_record(r);
  }
  return wind_down;
}
void Scheduler::resume_sunrise(const Favorite &f, uint32_t total_ms, uint32_t already_ms) {
  begin_sunrise_(f, total_ms, already_ms);
  gap_sunrise_ = sunrise_active_;
  gap_sunrise_started_ = sunrise_started_;
}
void Scheduler::resume_slow_light(uint32_t total_ms, uint32_t already_ms) {
  slow_light_active_ = true;
  slow_light_started_ = act_.now_ms() - already_ms;
  slow_light_ms_ = total_ms;
  slow_light_to_ = act_.light_now().values;
}
void Scheduler::resume_end(uint32_t off_in_ms) {
  off_timer_active_ = true;
  off_timer_at_ = act_.now_ms() + off_in_ms;
}
void Scheduler::mark_restored() {
  gap_off_active_ = off_timer_active_;
  gap_off_at_ = off_timer_at_;
}
// The wind-down goes on once the light is back (it fades in first), from where the note says the light was.
void Scheduler::resume_wind_down(uint32_t ms, uint32_t hold_until) {
  end_wind_down_();
  if (!off_timer_active_ || ms == 0) return;
  wind_down_ms_ = ms;
  wind_down_hold_.arm(hold_until);
}
bool Scheduler::shift_by_gap(int32_t gap, bool again) {
  bool moved = false;
  if (gap_off_active_ && off_timer_active_ && off_timer_at_ == gap_off_at_) {
    off_timer_at_ -= static_cast<uint32_t>(gap);
    if (again) gap_off_at_ = off_timer_at_;  // still "as put back" for the better measure
    moved = true;
    // A wind-down already under way goes down by the new end.
    if (winding_down()) {
      const int32_t left = static_cast<int32_t>(off_timer_at_ - act_.now_ms());
      if (left > 0) act_.fade_light_off(static_cast<uint32_t>(left));
    }
  }
  // A sunrise taken up again is that much further on its way.
  if (gap_sunrise_ && sunrise_active_ && sunrise_started_ == gap_sunrise_started_) {
    sunrise_started_ -= static_cast<uint32_t>(gap);
    gap_sunrise_started_ = sunrise_started_;
    moved = true;
  }
  if (!again) gap_sunrise_ = false;
  return moved;
}
bool Scheduler::gap_leaves_time(uint32_t gap) const {
  if (!gap_off_active_ || !off_timer_active_ || off_timer_at_ != gap_off_at_) return true;
  const int32_t left = static_cast<int32_t>(off_timer_at_ - act_.now_ms());
  return left > 0 && static_cast<uint32_t>(left) > gap + 1000u;
}
void Scheduler::off_after(uint32_t minutes) {
  end_wind_down_();  // a wind-down is a schedule's
  off_timer_active_ = hand_timer_ = minutes != 0;
  off_timer_at_ = act_.now_ms() + minutes * 60000U;
}
uint32_t Scheduler::off_in_ms() const {
  if (!off_timer_active_) return 0;
  const int32_t left = static_cast<int32_t>(off_timer_at_ - act_.now_ms());
  return left > 0 ? static_cast<uint32_t>(left) : 1;
}
// The brightness a slow start has reached at `progress` (0..1) of its way to `to`. The fade is even in light, and
// the light of a brightness is the original's curve (a floor, and above it the square: see to_stock_brightness()).
static float slow_start_brightness(const LightSnapshot &to, float progress) {
  if (!(progress > 0.0f)) return 0.01f;
  if (progress >= 1.0f) return to.brightness;
  const float floor = stock_floor(to.color_brightness * to.red, to.color_brightness * to.green, to.color_brightness * to.blue, to.white);
  const float light = (floor + (1.0f - floor) * to.brightness * to.brightness) * progress;
  const float b = light > floor ? std::sqrt((light - floor) / (1.0f - floor)) : 0.0f;
  return std::max(0.01f, std::min(to.brightness, b));
}
// A plain slow start is still under way: its time has not run out and the light is still what the schedule sent.
bool Scheduler::slow_light_under_way_() {
  if (!slow_light_active_) return false;
  const LightNow light = act_.light_now();
  if (static_cast<uint32_t>(act_.now_ms() - slow_light_started_) >= slow_light_ms_ || !light.on || light.night_button ||
      light.effect != EFFECT_NONE || light.values != slow_light_to_)
    slow_light_active_ = false;
  return slow_light_active_;
}
// ---- A schedule's sunrise (see sunrise.h) ---------------------------------------------------------
// The way is sent as a chain of fades, each to the point the sunrise has reached at its end. A fade is even in
// light between its two ends (hatch_night_light), so the chain follows the way closely; a step is never shorter
// than three seconds (a shorter fade eases in and out, and the light would move in jerks) and there are 120 at most.
void Scheduler::begin_sunrise_(const Favorite &f, uint32_t total_ms, uint32_t already_ms) {
  if (total_ms == 0 || already_ms >= total_ms) return;
  sunrise_to_ = LightSnapshot::of_record(f);
  sunrise_ms_ = total_ms;
  sunrise_step_ms_ = std::max<uint32_t>(3000u, total_ms / 120u);
  const uint32_t now = act_.now_ms();
  sunrise_started_ = now - already_ms;
  sunrise_next_at_ = now;
  sunrise_sent_ = act_.light_now().values;
  sunrise_active_ = true;
  slow_light_active_ = false;
  sunrise_catching_up_ = already_ms != 0;
  // Picked up part-way (after a power cut), the light first comes to where the sunrise is, in a short fade.
  sunrise_loop();
}
bool Scheduler::sunrise_untouched_() const {
  const LightNow light = act_.light_now();
  return light.on && !light.night_button && light.effect == EFFECT_NONE && light.values == sunrise_sent_;
}
void Scheduler::settle_sunrise() {
  if (!sunrise_active_) return;
  const bool untouched = sunrise_untouched_();
  sunrise_active_ = false;
  if (!untouched) return;
  LightSnapshot to = sunrise_to_;
  to.brightness = act_.light_now().values.brightness;
  act_.fade_light(to, DEFAULT_LIGHT_FADE_MS);
}
void Scheduler::settle_slow_light() {
  if (!slow_light_under_way_()) return;
  slow_light_active_ = false;
  LightSnapshot at = slow_light_to_;
  at.brightness = slow_start_brightness(at, static_cast<float>(static_cast<uint32_t>(act_.now_ms() - slow_light_started_)) /
                                                static_cast<float>(slow_light_ms_));
  act_.set_light(at, 0);
}
void Scheduler::sunrise_loop() {
  if (!sunrise_active_) return;
  const uint32_t now = act_.now_ms();
  // The light is looked at before every point that is sent, and a few times a second in between (not on every
  // pass of the main loop: nothing is sent between two points).
  const bool point_due = static_cast<int32_t>(now - sunrise_next_at_) >= 0;
  if (!point_due && static_cast<uint32_t>(now - sunrise_looked_at_) < LIGHT_LOOK_MS) return;
  sunrise_looked_at_ = now;
  // Given another light meanwhile, or turned off: it is theirs.
  if (!sunrise_untouched_()) {
    sunrise_active_ = false;
    return;
  }
  if (!point_due) return;
  const uint32_t gone = now - sunrise_started_;
  uint32_t step = sunrise_catching_up_ ? DEFAULT_LIGHT_FADE_MS : sunrise_step_ms_;  // see begin_sunrise_()
  sunrise_catching_up_ = false;
  if (gone >= sunrise_ms_) step = 0;
  else if (sunrise_ms_ - gone <= step + step / 2) step = sunrise_ms_ - gone;  // no stub of a step at the end
  const bool last = gone + step >= sunrise_ms_;
  // At the last step the schedule's own light, value for value as its favourite holds it.
  LightSnapshot point = sunrise_to_;
  if (!last) {
    const float progress = static_cast<float>(gone + step) / static_cast<float>(sunrise_ms_);
    const auto &to = sunrise_to_;
    const float target[4] = {to.color_brightness * to.red, to.color_brightness * to.green, to.color_brightness * to.blue, to.white};
    float at[4];
    sunrise::colour(progress, target, at);
    // As the light holds a colour: the three colours scaled so the strongest is 1, their common strength beside them.
    const float strength = std::max(at[0], std::max(at[1], at[2]));
    if (strength > 0.0f) {
      point.red = at[0] / strength;
      point.green = at[1] / strength;
      point.blue = at[2] / strength;
    } else {
      point.red = point.green = point.blue = 1.0f;
    }
    point.color_brightness = strength;
    point.white = at[3];
    // Never 0: a light told to be on at no brightness is turned off.
    point.brightness = std::max(0.002f, sunrise::brightness(progress, to.brightness));
  }
  act_.fade_light(point, step);
  if (last) {
    sunrise_active_ = false;
    return;
  }
  sunrise_sent_ = act_.light_now().values;
  sunrise_next_at_ = now + step;
}
// `active_schedule_` is what says an alarm is this schedule's: it is set when the schedule starts its favourite and
// taken off when anything else starts or everything is turned off. Whether the entry is paused is not asked: a
// schedule that runs once pauses itself the moment it starts, and its alarm is on all the same.
uint8_t Scheduler::snooze_minutes() const {
  if (active_schedule_ < 0) return 0;
  const PlanNow plan = act_.plan_now();
  if (plan.slot < 0 || !act_.alarms_enabled()) return 0;
  const auto &entry = schedules_.entries[active_schedule_];
  return entry.used && entry.slot == plan.slot ? plan.snooze_minutes : 0;
}
bool Scheduler::snooze() {
  const uint8_t minutes = snooze_minutes();
  if (minutes == 0) return false;
  const PlanNow plan = act_.plan_now();
  const int index = active_schedule_, record = routine_reference(store_.favorites[plan.slot]), step = plan.step;
  const bool end_set = off_timer_active_;
  const uint32_t end_at = off_timer_at_;
  start_whole();  // snoozed in its first seconds: a restart keeps the snooze, and does not begin the alarm again
  act_.stop(nullptr);
  snoozed_schedule_ = index;
  snoozed_record_ = record;
  snoozed_step_ = step;
  snoozed_end_set_ = end_set;
  snoozed_end_at_ = end_at;
  snoozed_until_ = act_.now_ms() + static_cast<uint32_t>(minutes) * 60000u;
  const uint64_t wall = act_.wall_clock();
  snoozed_due_wall_ = wall >= WALL_CLOCK_VALID_MS ? wall + static_cast<uint64_t>(minutes) * 60000u : 0;
  snooze_wall_pending_ = false;
  note_(nullptr, "Alarm snoozed for %d min", minutes);
  if (run_.entry == index) decide_run_(Decision::SNOOZED);
  act_.show("Snoo");
  return true;
}
uint8_t Scheduler::snoozed_minutes_left() const {
  if (snoozed_schedule_ < 0) return 0;
  const int32_t left = static_cast<int32_t>(snoozed_until_ - act_.now_ms());
  if (left <= 60000) return 1;
  return static_cast<uint8_t>(std::min<uint32_t>((static_cast<uint32_t>(left) + 59999u) / 60000u, SNOOZE_MAX_MS / 60000u));
}
void Scheduler::snooze_loop() {
  if (snoozed_schedule_ < 0) return;
  if (!act_.alarms_enabled()) {
    snoozed_schedule_ = -1;
    return;
  }
  const uint32_t now = act_.now_ms();
  // Put back after a restart, the wait was counted from the note, and the restart took time on top: once the wall
  // clock is known, the alarm is due when it was due (looked at once a second).
  if (snooze_wall_pending_ && static_cast<uint32_t>(now - snooze_wall_checked_at_) >= 1000u) {
    snooze_wall_checked_at_ = now;
    const uint64_t wall = act_.wall_clock();
    // Not by a clock that was only kept through the restart while a time source may still come: this is done once.
    if (wall >= WALL_CLOCK_VALID_MS && act_.clock_firm()) {
      snooze_wall_pending_ = false;
      const uint64_t left = snoozed_due_wall_ > wall ? snoozed_due_wall_ - wall : 0;
      if (left <= SNOOZE_MAX_MS) {
        const uint32_t until = now + static_cast<uint32_t>(left);
        snoozed_end_at_ += until - snoozed_until_;
        snoozed_until_ = until;
      }
    }
  }
  if (static_cast<int32_t>(now - snoozed_until_) < 0) return;
  const int index = snoozed_schedule_;
  snoozed_schedule_ = -1;
  const auto &e = schedules_.entries[index];
  if (e.used && snoozed_record_ >= 0 && routine_reference(store_.favorites[e.slot]) == snoozed_record_)
    return_from_snooze_(index);
}
// The snoozed alarm comes back as the alarm it was: the step of its plan it was at, the light at that step's own
// colour and level and the sound at its own volume in the usual second or two (the schedule's slow light, its
// sunrise and its slow sound were for its start, and are over), and its own end where it was. An end that has
// passed meanwhile, or is nearly there, is put off a little: an alarm that was snoozed sounds again.
void Scheduler::return_from_snooze_(int index) {
  const auto &e = schedules_.entries[index];
  const bool end_set = snoozed_end_set_;
  const uint32_t end_at = snoozed_end_at_;
  // The note of the snooze goes before anything starts: if this start is what makes the Hatch restart, the next
  // start does not bring the alarm back a second time.
  if (schedule_note_ != nullptr) schedule_note_->magic = 0;
  StartHow how{};
  how.returning_alarm = true;
  how.start_step = snoozed_step_;
  if (!act_.apply_favorite(e.slot, how)) return;
  note_("the Hatch", "The snoozed alarm is back (%02d:%02d)", e.hour, e.minute);
  active_schedule_ = index;
  if (run_.entry == index) decide_run_(Decision::BACK);
  const uint32_t now = act_.now_ms();
  off_timer_active_ = end_set;
  hand_timer_ = false;
  uint32_t left = 0;
  if (end_set) {
    const int32_t to_end = static_cast<int32_t>(end_at - now);
    left = to_end > static_cast<int32_t>(ALARM_RETURN_MIN_MS) ? static_cast<uint32_t>(to_end) : ALARM_RETURN_MIN_MS;
    off_timer_at_ = now + left;
  }
  // The wind-down as at a start (see start_schedule_()), within the time that is left.
  end_wind_down_();
  const PlanNow plan = act_.plan_now();
  if (end_set && !(plan.slot >= 0 && plan.extra_count != 0)) {
    wind_down_ms_ = std::min(static_cast<uint32_t>(schedules_.entries[index].fade_out) * 60000U, left);
    const LightNow light = act_.light_now();
    if (wind_down_ms_ != 0 && wind_down_ms_ == left && !light.night_button && light.on) act_.light_at_once();
  }
  handover_tried_ = false;
}
void Scheduler::note_schedule(const ResumeRecord &r) {
  if (schedule_note_ == nullptr) return;
  ScheduleNote n;
  std::memset(&n, 0, sizeof(n));
  const uint32_t now = act_.now_ms();
  if (r.magic != 0) {
    uint32_t gone = 0;
    if (sunrise_active_ && sunrise_untouched_()) {
      n.light_ms = sunrise_ms_;
      n.light_sunrise = 1;
      gone = now - sunrise_started_;
    } else if (slow_light_under_way_()) {
      n.light_ms = slow_light_ms_;
      gone = now - slow_light_started_;
    }
    if (n.light_ms != 0 && n.light_ms <= SLOW_LIGHT_MAX_MS && gone < n.light_ms) {
      n.light_gone_ms = gone;
      n.base_check = r.check;
    } else {
      n.light_ms = n.light_sunrise = 0;
    }
  }
  if (snoozed_schedule_ >= 0) {
    const int32_t left = static_cast<int32_t>(snoozed_until_ - now);
    n.snooze_set = 1;
    n.snooze_left_ms = left > 0 ? static_cast<uint32_t>(left) : 0;
    n.snooze_wall_lo = static_cast<uint32_t>(snoozed_due_wall_);
    n.snooze_wall_hi = static_cast<uint32_t>(snoozed_due_wall_ >> 32);
    n.snooze_end_set = snoozed_end_set_ ? 1 : 0;
    n.snooze_end_after_ms = snoozed_end_set_ ? static_cast<int32_t>(snoozed_end_at_ - snoozed_until_) : 0;
    n.snooze_schedule = snoozed_schedule_;
    n.snooze_record = snoozed_record_;
    n.snooze_step = snoozed_step_;
  }
  if (n.light_ms == 0 && n.snooze_set == 0) {
    schedule_note_->magic = 0;
    return;
  }
  n.magic = SCHEDULE_NOTE_MAGIC;
  n.check = schedule_note_check(n);
  *schedule_note_ = n;
}
// A slow start was under way when this note of the light was written (the two notes belong together), and it was a
// light without an effect.
bool slow_start_noted(const ResumeRecord &r, const ScheduleNote &n) {
  return valid_schedule_note(n) && n.base_check == r.check && n.light_ms != 0 && n.light_gone_ms < n.light_ms &&
         r.light_on == 1 && r.effect == EFFECT_NONE;
}
bool Scheduler::hold_slow_light(const ResumeRecord &r, const ScheduleNote &n) {
  // A sunrise needs no holding: its light was sent from point to point, and comes back at the last of them.
  if (!slow_start_noted(r, n) || n.light_sunrise != 0) return false;
  LightSnapshot at = LightSnapshot::of_record(r);
  at.brightness = slow_start_brightness(at, static_cast<float>(n.light_gone_ms) / static_cast<float>(n.light_ms));
  act_.set_light(at, 0);
  return true;
}
void Scheduler::restore_snooze() {
  if (schedule_note_ == nullptr) return;
  const ScheduleNote n = *schedule_note_;
  if (!valid_schedule_note(n) || n.snooze_set == 0 || !act_.alarms_enabled()) return;
  const auto &e = schedules_.entries[n.snooze_schedule];
  if (!e.used || routine_reference(store_.favorites[e.slot]) != n.snooze_record) return;
  const uint32_t now = act_.now_ms();
  snoozed_schedule_ = n.snooze_schedule;
  snoozed_record_ = n.snooze_record;
  snoozed_step_ = n.snooze_step;
  // The wait counts from the note, taken as written when this start began (the seconds this start has waited
  // before deciding are known, and are not added); what the restart itself took is put right once the wall clock
  // is known.
  snoozed_until_ = act_.started_ms() + n.snooze_left_ms;
  snoozed_end_set_ = n.snooze_end_set != 0;
  snoozed_end_at_ = snoozed_until_ + static_cast<uint32_t>(n.snooze_end_after_ms);
  snoozed_due_wall_ = schedule_note_snooze_wall(n);
  snooze_wall_pending_ = snoozed_due_wall_ >= WALL_CLOCK_VALID_MS;
  snooze_wall_checked_at_ = now - 1000u;
  ESP_LOGI(TAG, "A snoozed alarm is kept through the restart: back in %u s", static_cast<unsigned>(n.snooze_left_ms / 1000u));
  note_("the Hatch", "The snoozed alarm is kept through the restart");
}
}  // namespace esphome::hatch_plus
