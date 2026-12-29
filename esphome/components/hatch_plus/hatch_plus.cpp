// The controller: sets its parts up, makes the passes of the main loop in their order, follows the clock, and is
// what the Scheduler acts through (Actuator). The parts' own work is in the hatch_plus_*.cpp files and the Scheduler.
#include "hatch_plus.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"
#include <cstdarg>
#include <cstdio>

#ifdef USE_ESP32
#include <esp_attr.h>
#include <esp_system.h>
// Kept by the chip through a restart, lost in a power cut, and not written when the program starts.
static RTC_NOINIT_ATTR esphome::hatch_plus::ResumeRecord rtc_resume_record;
static RTC_NOINIT_ATTR esphome::hatch_plus::RoutineResume rtc_routine_resume;
static RTC_NOINIT_ATTR esphome::hatch_plus::MinuteMark rtc_minute_mark;
static RTC_NOINIT_ATTR esphome::hatch_plus::NoteTime rtc_note_time;
static RTC_NOINIT_ATTR esphome::hatch_plus::ScheduleNote rtc_schedule_note;
static RTC_NOINIT_ATTR esphome::hatch_plus::DecisionNote rtc_decision_note;
static RTC_NOINIT_ATTR esphome::hatch_plus::RunNote rtc_run_note;
static RTC_NOINIT_ATTR esphome::hatch_plus::TimeAnchor rtc_time_anchor;
#include <sys/time.h>
#include <esp_sntp.h>
#include <soc/rtc.h>              // rtc_time_get(): the slow oscillator's count
#include <esp_private/esp_clk.h>  // esp_clk_slowclk_cal_get(): one count in microseconds, as measured at this start
#endif

namespace esphome::hatch_plus {
static const char *const TAG = "hatch_plus";
// ---- The time through a restart (time_anchor.h) ---------------------------------------------------
bool internet_time_arrived() {
#ifdef USE_ESP32
  // Set by the internet time client when it has set the clock, and taken off by this reading of it.
  return sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED;
#else
  return true;
#endif
}
bool HatchPlus::waiting_for_source_() const {
  return clock_set_ && !clock_confirmed_ && static_cast<uint32_t>(millis() - started_at_) < KEPT_CLOCK_WAIT_MS;
}
// A clock that was only kept and reads a minute before the last one looked at before the restart: it is behind, for
// that minute has been. No minute is looked at by it (that would put the mark back, and the minutes since would come
// a second time, with their schedules): it waits for a time source, however long.
bool HatchPlus::kept_clock_behind_(uint32_t local_date, int minute_of_day) const {
  if (!clock_set_ || clock_confirmed_ || local_date == 0) return false;
  const MinuteMark *mark = scheduler_.minute_mark();
  return mark != nullptr && valid_minute_mark(*mark) && minutes_since_mark(*mark, local_date, minute_of_day) < 0;
}
bool HatchPlus::clock_firm() const { return clock_confirmed_ || (clock_set_ && !waiting_for_source_()); }
#ifdef USE_ESP32
static uint64_t system_wall_ms() {
  struct timeval tv;
  if (gettimeofday(&tv, nullptr) != 0 || tv.tv_sec <= 0) return 0;
  return static_cast<uint64_t>(tv.tv_sec) * 1000u + static_cast<uint64_t>(tv.tv_usec) / 1000u;
}
// The slow oscillator's count, read as the system reads it (under its own lock: the reading is a request and an
// answer, and two at once would mix).
static uint64_t slow_count() {
  esp_clk_private_lock();
  const uint64_t ticks = rtc_time_get();
  esp_clk_private_unlock();
  return ticks;
}
#endif
// At the start, before anything reads the clock: the system clock is set from the anchor, if there is one to go by.
// What the chip itself kept is only logged, with how far it was from that.
void HatchPlus::take_kept_clock_() {
#ifdef USE_ESP32
  const auto reason = esp_reset_reason();
  // After the power was gone or dipped, the memory the anchor is in holds nothing meant, or cannot be relied on.
  if (reason == ESP_RST_POWERON || reason == ESP_RST_BROWNOUT) {
    rtc_time_anchor.magic = 0;
    return;
  }
  const TimeAnchor anchor = rtc_time_anchor;
  uint32_t gone = 0;
  const uint64_t wall = time_by_anchor(anchor, slow_count(), esp_clk_slowclk_cal_get(), &gone);
  const uint64_t chip = system_wall_ms();
  if (wall == 0) {
    ESP_LOGI(TAG, "The time was not kept through this restart (%s): the clock waits for a time source",
             !valid_time_anchor(anchor) ? "nothing whole to go by" : anchor.hops >= TIME_ANCHOR_HOPS_MAX ? "too many restarts without a time source" : "too long ago");
    return;
  }
  struct timeval tv;
  tv.tv_sec = static_cast<time_t>(wall / 1000u);
  tv.tv_usec = static_cast<suseconds_t>((wall % 1000u) * 1000u);
  if (settimeofday(&tv, nullptr) != 0) return;
  kept_hops_ = anchor.hops + 1;
  ESP_LOGI(TAG, "The time is kept through the restart: %u.%03u s since it was last noted (restart %u without a time source); the chip's own clock read %+lld ms from that",
           static_cast<unsigned>(gone / 1000u), static_cast<unsigned>(gone % 1000u), static_cast<unsigned>(kept_hops_),
           chip == 0 ? 0LL : static_cast<long long>(chip) - static_cast<long long>(wall));
  clock_kept();
#endif
}
// About once a second while the clock is known, and at an orderly restart (`now`).
void HatchPlus::keep_clock_(bool now) {
#ifdef USE_ESP32
  if (!clock_set_) return;
  if (!now && static_cast<uint32_t>(millis() - anchor_kept_at_) < 1000u) return;
  anchor_kept_at_ = millis();
  // The two readings belong together: when something came between them for long (another task, the clock being
  // set), this second's anchor is left out and the last one stands.
  const uint64_t before = system_wall_ms();
  const uint64_t ticks = slow_count();
  const uint64_t wall = system_wall_ms();
  if (wall < before || wall - before > 20u) return;
  set_time_anchor(rtc_time_anchor, wall, ticks, clock_confirmed_ ? 0 : kept_hops_);
#else
  (void) now;
#endif
}
void HatchPlus::setup() {
  started_at_ = millis();
  take_kept_clock_();
  local_settings_preference_ = global_preferences->make_preference<LocalSettings>(LOCAL_SETTINGS_KEY);
  LocalSettings local;
  if (local_settings_preference_.load(&local) && valid_local_settings(local)) {
    local_settings_ = local;
    clock_policy_dirty_ = true;
  }
  button_jobs_preference_ = global_preferences->make_preference<ButtonJobs>(BUTTON_JOBS_KEY);
  ButtonJobs jobs;
  if (button_jobs_preference_.load(&jobs) && valid_button_jobs(jobs)) {
    button_jobs_ = jobs;
    for (int i = 0; i < BUTTON_JOB_COUNT; i++)
      input_.set_job(BUTTON_JOB_NAMES[i], !((jobs.no_act >> i) & 1u), !((jobs.no_tell >> i) & 1u));
  }
#ifdef USE_ESP32
  if (resume_uri_ && resume_ == nullptr) {
    resume_ = &rtc_resume_record;
    routine_resume_ = &rtc_routine_resume;
    // After a power-on that memory holds nothing meant.
    if (esp_reset_reason() == ESP_RST_POWERON) {
      resume_->magic = 0;
      routine_resume_->check = 0;
    }
  }
  if (scheduler_.minute_mark() == nullptr) {
    if (esp_reset_reason() == ESP_RST_POWERON) rtc_minute_mark.magic = 0;
    scheduler_.set_minute_mark_store(&rtc_minute_mark);
  }
  if (note_time_ == nullptr) {
    note_time_ = &rtc_note_time;
    if (esp_reset_reason() == ESP_RST_POWERON) note_time_->magic = 0;
  }
  if (scheduler_.schedule_note() == nullptr) {
    if (esp_reset_reason() == ESP_RST_POWERON) rtc_schedule_note.magic = 0;
    scheduler_.set_schedule_note_store(&rtc_schedule_note);
  }
  if (scheduler_.decision_note() == nullptr) {
    if (esp_reset_reason() == ESP_RST_POWERON) rtc_decision_note.magic = 0;
    scheduler_.set_decision_store(&rtc_decision_note);
  }
  if (scheduler_.run_note() == nullptr) {
    if (esp_reset_reason() == ESP_RST_POWERON) rtc_run_note.magic = 0;
    scheduler_.set_run_store(&rtc_run_note);
  }
  orderly_restart_ = esp_reset_reason() == ESP_RST_SW;
  // Only a start from no power at all. After a sag in the supply (a brownout) the note of what was on is usually
  // still there, and if starting light and sound is what makes the supply sag, starting them again here, start
  // after start, would be a loop that the two-attempts rule exists to end.
  power_lost_ = esp_reset_reason() == ESP_RST_POWERON;
#endif
  carry_in_();
  // The last decision from before a restart is told again, and the count goes on from it. Memory or flash, the one
  // with the higher count (see DecisionNote).
  decision_keep_preference_ = global_preferences->make_preference<DecisionNote>(DECISION_KEEP_KEY);
  if (scheduler_.decision_note() != nullptr) {
    DecisionNote kept{};
    if (!decision_keep_preference_.load(&kept)) kept = DecisionNote{};
    kept_decision_ = kept;
    *scheduler_.decision_note() = pick_decision_note(*scheduler_.decision_note(), kept);
  }
  scheduler_.restore_decision();
#ifdef USE_ESP32
  {
    const auto reason = esp_reset_reason();
    note_("the Hatch", "Started (%s)", reason == ESP_RST_POWERON ? "power on" : reason == ESP_RST_SW ? "a restart that was asked for"
                       : reason == ESP_RST_BROWNOUT ? "the power dipped" : reason == ESP_RST_PANIC ? "after a crash"
                       : (reason == ESP_RST_TASK_WDT || reason == ESP_RST_INT_WDT || reason == ESP_RST_WDT) ? "after it hung" : "other");
  }
#endif
  // Restoring the selection never starts audio or changes the light.
  stores_.load(night_default_);
  if (resume_ != nullptr) load_power_favorite_();
  switch (stores_.book_from()) {
    case BookFrom::OLDER_BUILD: ESP_LOGI(TAG, "Schedules stored by another build are taken over"); break;
    case BookFrom::EARLIER_BOOK:
    case BookFrom::EARLIER_RECORDS: ESP_LOGI(TAG, "The schedules are kept as one checked record from now on"); break;
    case BookFrom::BOOK_ALONE: ESP_LOGI(TAG, "The schedule records for earlier builds are written again"); break;
    default: break;
  }
  if (!stores_.copies_in_step() || (stores_.book_generation() == 0 && schedule_count() != 0)) ESP_LOGW(TAG, "Schedule save failed");
  // What was done about a run before a power cut (see CutNote).
  cut_note_preference_ = global_preferences->make_preference<CutNote>(CUT_NOTE_KEY);
  CutNote cut{};
  if (cut_note_preference_.load(&cut) && valid_cut_note(cut)) scheduler_.set_cut_note(cut);
}
// A new line is handed to flash; flash takes it at its next write (ESPHome's interval, or the shutdown).
bool HatchPlus::keep_decision_() {
  const DecisionNote *note = scheduler_.decision_note();
  if (note == nullptr || !valid_decision_note(*note) || same_decision_note(*note, kept_decision_)) return false;
  if (!decision_keep_preference_.save(note)) return false;
  kept_decision_ = *note;
  return true;
}
void HatchPlus::keep_cut_note(const CutNote &note) {
  cut_note_waiting_ = note;
  cut_note_dirty_ = true;
}
void HatchPlus::write_cut_note_() {
  if (!cut_note_dirty_) return;
  cut_note_dirty_ = false;
  if (!(cut_note_preference_.save(&cut_note_waiting_) && global_preferences->sync())) ESP_LOGW(TAG, "A run's end was not saved");
}
void HatchPlus::dump_config() {
  ESP_LOGCONFIG(TAG, "Hatch Plus: 10 favorites, URI limit 255 bytes, current %d", static_cast<int>(store_.selected));
}
ClockReading HatchPlus::clock_now() const {
  ClockReading now{};
  settle_clock();
  if (clock_source_ && clock_set_) now = clock_source_();
  return now;
}
bool HatchPlus::clock_tick() {
  const ClockReading now = clock_now();
  bool redraw = false;
  if (minute_tick_due(now.valid, ticks_ready() && !kept_clock_behind_(now.local_date, now.hour * 60 + now.minute), now, ticked_minute_)) {
    ticked_minute_ = now.hour * 60 + now.minute;
    minute_tick(now.day_of_week, now.hour, now.minute, now.local_date);
    redraw = true;
  }
  if (refresh_local_settings(now.valid ? now.day_of_week : 0, now.valid ? now.hour * 60 + now.minute : 0)) redraw = true;
  publish_changes_();
  return redraw;
}
void HatchPlus::publish_changes_() {
  const int favorite = current_favorite(), step = runner_.step(), snooze = snooze_minutes(), snoozed = snoozed_minutes();
  if (publish_favorite_ && (!published_ || favorite != sent_favorite_)) publish_favorite_(favorite);
  if (publish_step_ && (!published_ || step != sent_step_)) publish_step_(step);
  if (publish_snooze_ && (!published_ || snooze != sent_snooze_)) publish_snooze_(snooze);
  if (publish_snoozed_ && (!published_ || snoozed != sent_snoozed_)) publish_snoozed_(snoozed);
  published_ = true;
  sent_favorite_ = favorite;
  sent_step_ = step;
  sent_snooze_ = snooze;
  sent_snoozed_ = snoozed;
  // One a tick: each line is a state of its own for Home Assistant.
  std::string line;
  if (publish_decision_ && next_schedule_decision(line)) publish_decision_(line);
  publish_moments_();
}
bool HatchPlus::next_schedule(int &index, uint64_t &at_ms) {
  const uint64_t wall = wall_clock();
  if (wall == 0 || !clock_now().valid) return false;
  const NextStart next = scheduler_.next_start();
  if (next.index < 0) return false;
  index = next.index;
  at_ms = start_moment_ms(wall, next.minutes);
  if (local_minute_at_) at_ms = settle_moment_ms(at_ms, next.minute_of_day, local_minute_at_(at_ms));
  return true;
}
bool HatchPlus::skip_next_schedule() {
  const NextStart next = scheduler_.next_start();
  return next.index >= 0 && next.leave_out < 60 && set_schedule_skip(next.index, next.leave_out + 1);
}
// When the next schedule starts and when what is on turns off, each told when it changes. The next schedule is
// worked out every fifth second (and at once the first time); the end is told again when it moves by more than two
// seconds, so that the clock's own small steps do not make a new state of it.
void HatchPlus::publish_moments_() {
  if (!publish_next_ && !publish_next_name_ && !publish_turns_off_) return;
  const bool first = !moments_published_;
  moments_published_ = true;
  if (first || ++moments_tick_ >= 5) {
    moments_tick_ = 0;
    int index = -1;
    uint64_t at_ms = 0;
    std::string when, name;
    if (next_schedule(index, at_ms)) {
      when = moment_text(at_ms / 1000u);
      const auto &favorite = store_.favorites[schedules_.entries[index].slot];
      name.assign(favorite.name, strnlen(favorite.name, sizeof(favorite.name)));
    }
    if (publish_next_ && (first || when != sent_next_)) publish_next_(when);
    if (publish_next_name_ && (first || name != sent_next_name_)) publish_next_name_(name);
    sent_next_ = when;
    sent_next_name_ = name;
  }
  if (!publish_turns_off_) return;
  const uint64_t wall = wall_clock();
  const uint64_t off = scheduler_.end_set() && wall != 0 ? (wall + off_in_ms()) / 1000u : 0;
  const uint64_t moved = off > sent_turns_off_ ? off - sent_turns_off_ : sent_turns_off_ - off;
  if (!first && (off == sent_turns_off_ || (off != 0 && sent_turns_off_ != 0 && moved <= 2))) return;
  sent_turns_off_ = off;
  publish_turns_off_(off != 0 ? moment_text(off) : std::string());
}
bool HatchPlus::next_schedule_decision(std::string &text) {
  ScheduleDecision d{};
  if (!scheduler_.next_decision(d)) return false;
  text = decision_text(d);
  return true;
}
void HatchPlus::minute_tick(int day_of_week, int hour, int minute, uint32_t local_date) {
  if (!ticks_ready() || kept_clock_behind_(local_date, hour * 60 + minute)) return;  // the caller asks again (see ticks_ready())
  scheduler_.minute_tick(day_of_week, hour, minute, local_date);
}
bool HatchPlus::more_time(int minutes) {
  if (minutes < 1 || minutes > 240) return false;
  if (scheduler_.end_set()) {
    // A light that the wind-down had already sent on its way down comes back as it was when the wind-down began
    // (the favourite's, or what a hand had made of it since), and goes down again before the new end.
    Favorite back{};
    LightSnapshot from;
    const bool relight = scheduler_.wind_down_from(from) && !light_sound_.night_active();
    if (!scheduler_.put_off_end(minutes)) return false;
    if (relight) {
      back.light_on = 1;
      from.to_record(back);
      back.flags = FLAG_STOCK_SCALE;
      light_sound_.show_light(back);
    }
    return true;
  }
  if (routine_on_() || !valid_index(store_.selected) || !store_.favorites[store_.selected].used) return false;
  if (!play(store_.selected)) return false;
  off_after(static_cast<uint32_t>(minutes));
  return true;
}
// ---- What the Scheduler asks of the Hatch (Actuator) ----------------------------------------------
uint32_t HatchPlus::now_ms() const { return millis(); }
// Not before the clock is known since this start (set by a time source, or kept by the anchor): what the chip keeps
// by itself through a restart can be seconds or minutes out.
uint64_t HatchPlus::wall_clock() const { return clock_set_ ? wall_ms_() : 0; }
uint32_t HatchPlus::started_ms() const { return started_at_; }
// Not in the first seconds after a start: the card and the player are not up, and what was on is decided first.
bool HatchPlus::settled() const {
  return static_cast<uint32_t>(millis() - started_at_) >= RESUME_DELAY_MS && (resume_ == nullptr || resume_decided_);
}
bool HatchPlus::may_catch_up() const { return power_lost_ && !touched_ && !resume_applied_ && !resume_given_up_; }
bool HatchPlus::on_by_hand() const { return started_by_hand_ && routine_on_(); }
uint8_t HatchPlus::utc_offset_at(uint64_t wall_ms) const {
  return local_minute_at_ ? utc_offset_code(wall_ms, local_minute_at_(wall_ms)) : 0;
}
// While play() runs for a schedule, the members below say how (see StartHow).
bool HatchPlus::apply_favorite(int slot, const StartHow &how) {
  applying_schedule_ = true;
  start_step_ = how.start_step;
  light_sound_.begin_schedule_start(how.light_fade_ms, how.sound_ramp_ms, !how.returning_alarm);
  const bool ok = play(slot);
  light_sound_.end_schedule_start();
  applying_schedule_ = false;
  start_step_ = 0;
  return ok;
}
void HatchPlus::stop(const char *who) {
  const WhoScope by(who_, who != nullptr ? who : who_);
  stop();
}
bool HatchPlus::anything_on() const { return routine_on_(); }
bool HatchPlus::alarms_enabled() const { return local_settings_.alarms_enabled; }
bool HatchPlus::plan_of(const Favorite &favorite, RoutinePlan &plan) { return load_routine(favorite, plan); }
PlanNow HatchPlus::plan_now() const {
  PlanNow now;
  if (runner_.slot() < 0) return now;
  now.slot = runner_.slot();
  now.step = runner_.step();
  now.snooze_minutes = runner_.plan().snooze_minutes;
  now.extra_count = runner_.plan().extra_count;
  return now;
}
LightNow HatchPlus::light_now() const { return light_sound_.light_now(); }
void HatchPlus::fade_light(const LightSnapshot &to, uint32_t ms) { out_light_to(true, to, ms, false); }
void HatchPlus::set_light(const LightSnapshot &to, uint32_t ms) { light_sound_.send_light(to, ms); }
void HatchPlus::fade_light_off(uint32_t ms) { light_->turn_off().set_transition_length(ms).perform(); }
void HatchPlus::light_at_once() { light_->make_call().set_transition_length(0).perform(); }
bool HatchPlus::store_schedules(const ScheduleBook &next) { return commit_schedules_(next); }
std::string HatchPlus::favorite_label(int slot) { return favorite_label_for_(slot); }
void HatchPlus::show(const char *text) { show_scene_feedback_(text); }
uint64_t HatchPlus::wall_ms_() const {
  if (wall_clock_) return wall_clock_();
#ifdef USE_ESP32
  struct timeval tv;
  if (gettimeofday(&tv, nullptr) == 0 && tv.tv_sec > 0)
    return static_cast<uint64_t>(tv.tv_sec) * 1000u + static_cast<uint64_t>(tv.tv_usec) / 1000u;
#endif
  return 0;
}
void HatchPlus::note_(const char *who, const char *fmt, ...) {
  uint32_t wall_s = 0;
  if (clock_set_) {
    const uint64_t wall = wall_ms_();
    if (wall >= WALL_CLOCK_VALID_MS) wall_s = static_cast<uint32_t>(wall / 1000u);
  }
  va_list args;
  va_start(args, fmt);
  recent_.add(millis() / 1000u, wall_s, who, fmt, args);
  va_end(args);
}
std::vector<RecentEvent> HatchPlus::recent() const { return recent_.newest_first(); }
uint8_t HatchPlus::child_lock_causes(uint8_t *lifted) const {
  if (lifted != nullptr) *lifted = child_lock_.lifted;
  return local_lock_causes(local_settings_.lock, local_day_, local_minute_, routine_on_(),
                           runner_.slot() >= 0 && runner_.plan().child_lock);
}
// Someone locks or unlocks (the page, Home Assistant's switch). Unlocking while the lock is on by itself lifts what
// holds it until that is over (ChildLock).
void HatchPlus::set_child_lock(bool locked) {
  child_lock_.hand(locked);
  this->apply_child_lock_();
}
void HatchPlus::ask_child_lock(bool locked) {
  child_lock_.ask(locked, this->child_lock_causes(), input_.locked());
  this->apply_child_lock_();
}
// The lock as it follows from what is asked and what holds now: after every change of time, rule or routine.
void HatchPlus::apply_child_lock_() { input_.set_locked(child_lock_.on(this->child_lock_causes())); }

ButtonJobs HatchPlus::button_jobs(uint32_t *offered) const {
  if (offered != nullptr) {
    *offered = 0;
    for (const auto &button : input_.buttons())
      for (int i = 0; i < BUTTON_JOB_COUNT; i++)
        if (button.name == BUTTON_JOB_NAMES[i] && (button.own_tap != "none" || button.own_hold != "none")) *offered |= 1u << i;
  }
  return button_jobs_;
}
bool HatchPlus::set_button_jobs(uint32_t buttons, int acts, int tells) {
  uint32_t offered = 0;
  this->button_jobs(&offered);
  buttons &= offered;
  if (buttons == 0) return false;
  ButtonJobs jobs = button_jobs_;
  if (acts >= 0) jobs.no_act = acts ? (jobs.no_act & ~buttons) : (jobs.no_act | buttons);
  if (tells >= 0) jobs.no_tell = tells ? (jobs.no_tell & ~buttons) : (jobs.no_tell | buttons);
  if ((jobs.no_act != button_jobs_.no_act || jobs.no_tell != button_jobs_.no_tell) &&
      (!button_jobs_preference_.save(&jobs) || !global_preferences->sync())) return false;
  button_jobs_ = jobs;
  for (int i = 0; i < BUTTON_JOB_COUNT; i++)
    if (buttons & (1u << i)) input_.set_job(BUTTON_JOB_NAMES[i], !((jobs.no_act >> i) & 1u), !((jobs.no_tell >> i) & 1u));
  return true;
}

bool HatchPlus::set_local_settings(const LocalSettings &settings) {
  if (!valid_local_settings(settings)) return false;
  if (!local_settings_preference_.save(&settings) || !global_preferences->sync()) return false;
  // A new rule for the lock is a new statement: nothing unlocked under the old one stands against it.
  const LocalRule &was = local_settings_.lock, &is = settings.lock;
  if (was.mode != is.mode || was.days != is.days || was.start != is.start || was.end != is.end) child_lock_.lifted &= LOCK_BY_ROUTINE;
  local_settings_ = settings;
  clock_policy_dirty_ = true;
  this->apply_child_lock_();
  return true;
}

bool HatchPlus::refresh_local_settings(int day, int minute) {
  local_day_ = day;
  local_minute_ = minute;
  scheduler_.set_local_time(day, minute);
  this->apply_child_lock_();
  const bool visible = clock_held_ || show_local_clock(local_settings_.clock, day, minute, routine_on_());
  const bool changed = visible != clock_policy_visible_ || clock_policy_dirty_;
  clock_policy_visible_ = visible;
  clock_policy_dirty_ = false;
  return changed;
}

void HatchPlus::loop() {
  // Stored favourites were given the original firmware's brightness scale at this start: saved at the first loop,
  // where the light's own remembered brightness is converted as well.
  if (stores_.take_rescaled()) {
    persist_();
    const auto &v = light_->remote_values;
    const float floor = stock_floor(v.get_color_brightness() * v.get_red(), v.get_color_brightness() * v.get_green(),
                                    v.get_color_brightness() * v.get_blue(), v.get_white());
    light_->make_call().set_brightness(to_stock_brightness(v.get_brightness(), floor)).set_transition_length(0).perform();
    ESP_LOGI(TAG, "Stored favorites and the light's brightness are now on the original firmware's scale");
  }
  light_sound_.fade_loop();  // Before the lock check: Home Assistant can apply a favourite on a locked Hatch.
  scheduler_.snooze_loop();
  interlude_loop_();
  // While a spoken line has taken a sound's place, a plan does not look at the player: a step that ends with its
  // track would take the line for the track's end.
  if (!interlude_.on()) runner_.loop();
  resume_loop_();
  correct_restart_gap_();
  light_sound_.ramp_loop();
  scheduler_.sunrise_loop();
  handback_loop_();
  follow_clock_();
  keep_clock_(false);
  scheduler_.end_loop();
  scheduler_.watch_run();
  keep_decision_();
  save_loop_();
  stock_sound_loop_();
  input_.taps_loop();
  input_.buttons_loop();
}
}  // namespace esphome::hatch_plus
