// Starting a favourite, what its plan asks of the Hatch while it runs (the plan's own stepping is RoutineRunner's:
// routine_runner.h), and the routine's own sound back after music from elsewhere. Must not decide when a schedule starts or
// ends (the Scheduler does) nor touch flash.
#include "hatch_plus.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"
#include <cstring>
#include <memory>

namespace esphome::hatch_plus {
static const char *const TAG = "hatch_plus";
void HatchPlus::begin_favorite_(int index) {
  cancel_routine_();
  scheduler_.forget_run();
  handed_over_ = false;
  if (applying_schedule_) return;
  light_sound_.end_slow_sound();
  scheduler_.clear_end();
  // What is seen comes first: the number, then the light. The sound follows, and the flash write waits (select_()).
  // A schedule shows nothing: its slot is not on the ring, and nobody asked for it just now.
  if (!input_.starting_from_taps()) show_scene_feedback_(favorite_label_(index));
}
// A favourite without a plan, after begin_favorite_(): its own length, its light (over the schedule's slow start
// when a schedule asks for one and the light plays no effect), its clock, and it is the selected one.
void HatchPlus::show_favorite_(const Favorite &f, int index) {
  if (!applying_schedule_) off_after(length_minutes(f.timer_code));
  light_sound_.show_start_light(f, true);
  apply_clock_(f);
  select_(index);
}
bool HatchPlus::play(int index) { return start_favorite_(index, true); }
// The same start for a favourite kept as a named preset; a build without the preset controls has none.
bool HatchPlus::apply_preset(int index) {
#ifndef USE_HATCH_PLUS_PRESETS
  (void) index;
  return false;
#else
  if (!presets_ready_()) {
    touched_ = true;
    return false;
  }
  // (Asked for by this name, a preset's start is not written to "Recent"; any other favourite's is.)
  return start_favorite_(index, valid_index(index) && store_.favorites[index].used && !store_.favorites[index].snapshot);
#endif
}
// Every start of a favourite. Either kind's sound is an address for the player (sound_of). A named preset differs
// in this: it has no plan, opens at its own volume, and sets the repeat and clock switches and the text.
bool HatchPlus::start_favorite_(int index, bool noted) {
  touched_ = true;
  if (!valid_index(index) || !store_.favorites[index].used) return false;
  if (noted && !applying_schedule_) note_(who_now_(), "Started %s", favorite_label_for_(index).c_str());
  started_by_hand_ = !applying_schedule_;
  const auto &f = store_.favorites[index];
  const bool preset = f.snapshot != 0;
#ifdef USE_HATCH_PLUS_PRESETS
  if (preset && (!presets_ready_() || !preset_sound_known(f))) return false;
#else
  if (preset) return false;
#endif
  step_run_scheduled_ = applying_schedule_;
  clear_power_favorite_();
  begin_favorite_(index);
  if (!preset && load_routine(f, runner_.plan_buffer())) {
    select_(index);
    // An alarm back from a snooze goes on at the step it was at.
    runner_.begin(index, start_step_, f);
    return true;
  }
  show_favorite_(f, index);
  if (!applying_schedule_ && !preset && f.repeat && !f.timer_code && card_uri(f.uri))
    power_slot_ = index;
  // A favourite without a plan is its only step, which ends after its own length where it has one (as the web page
  // shows it); under a schedule the schedule's length applies.
  if (!preset) {
    StepTiming timing{};
    const int minutes = applying_schedule_ ? 0 : length_minutes(f.timer_code);
    if (minutes > 0) {
      timing.end = StepEnd::TIMER;
      timing.seconds = static_cast<uint32_t>(minutes) * 60u;
    }
    send_step_event_(step_event_of(f, timing), index);
  }
  const std::string sound = sound_of(f);
  const bool has_sound = !sound.empty();
  // The original does not start a sound again that is already playing: it only moves the volume.
  if (has_sound && light_sound_.may_glide() && resume_uri_ && resume_uri_() == sound && light_sound_.glide_volume(f.volume)) {
#ifdef USE_HATCH_PLUS_PRESETS
    if (preset) loop_switch_->control(f.repeat);
#endif
    return true;
  }
  light_sound_.crossfade(preset ? f.volume : light_sound_.opening_volume(f.volume), has_sound, [this, index, preset]() { start_favorite_sound_(index, preset); });
#ifdef USE_HATCH_PLUS_PRESETS
  if (preset) {
    // The clock's light (on or off, how bright) is a setting of the Hatch, not of a favourite, and is left alone
    // here: a favourite's stored values would undo whatever the clock was set to at every tap and every schedule.
    // (The record still holds them, so older records stay valid.)
    clock_switch_->control(f.clock_on);
    // The clock/text scripts these start may run later; the display keeps their updates beneath the label.
    text_->make_call().set_value(f.text).perform();
  }
#endif
  return true;
}
// The sound change itself, once what played before has faded out.
void HatchPlus::start_favorite_sound_(int index, bool preset) {
  // Read the slot again: it may have been erased or changed while the old sound faded out.
  const auto &f = store_.favorites[index];
  const auto repeat = f.repeat ? media_player::MEDIA_PLAYER_COMMAND_REPEAT_ONE : media_player::MEDIA_PLAYER_COMMAND_REPEAT_OFF;
  const std::string sound = f.used && (f.snapshot != 0) == preset ? sound_of(f) : std::string();
#ifdef USE_HATCH_PLUS_PRESETS
  if (preset && f.used && f.snapshot) loop_switch_->control(f.repeat);
#endif
  player_->make_call().set_command(repeat).perform();
  if (!sound.empty()) out_play(sound);
  else out_stop_sound();
}
bool HatchPlus::next() { return play(adjacent_favorite(store_, 1, schedules_.ring_count)); }
bool HatchPlus::previous() { return play(adjacent_favorite(store_, -1, schedules_.ring_count)); }
// ---- What the plan that runs asks of the Hatch (RoutineHost) ---------------------------------------
uint32_t HatchPlus::routine_now_ms() const { return millis(); }
bool HatchPlus::routine_light_on() const {
  return light_sound_.favourite_light_on() || scheduler_.winding_down();
}
void HatchPlus::routine_step_event(const RoutineStepEvent &event) { send_step_event_(event, runner_.slot()); }
void HatchPlus::send_step_event_(RoutineStepEvent event, int slot) {
  if (!valid_index(slot) || step_triggers_.empty()) return;
  event.routine = store_.favorites[slot].name;
  // How this run began, not what else uses its favourite: a schedule can play a touch-ring item too.
  event.schedule = step_run_scheduled_;
  ESP_LOGI(TAG, "Step %d of %d of %s began (event \"%s\")", event.step, event.steps, favorite_label_for_(slot).c_str(),
           event.event.c_str());
  for (auto *trigger : step_triggers_) trigger->trigger(event);
}
void HatchPlus::routine_show_step(const Favorite &f, bool first, uint32_t fade_ms) {
  light_sound_.show_start_light(f, first, fade_ms);
  apply_clock_(f);
  if (!first) light_sound_.end_slow_sound();
}
void HatchPlus::routine_start_sound(float volume, const std::string &uri, bool repeat, bool opening) {
  // With Keep Same Sound on, a looping sound that already plays goes on: only the volume moves to the step's, as a
  // favorite's does with the original's interaction. A step that plays its track once starts it from the top.
  if (keep_sound_ != nullptr && keep_sound_->state && repeat && !uri.empty() && resume_uri_ && playing_() &&
      (light_sound_.fade_idle() || light_sound_.fading_in()) && resume_uri_() == uri) {
    player_->make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_REPEAT_ONE).perform();
    light_sound_.glide_volume(volume);
    return;
  }
  // A plan's sounds keep the original's fades, even when an app or the page started the plan.
  const bool quick = light_sound_.quick();
  light_sound_.set_quick(false);
  light_sound_.start_sound(opening ? light_sound_.opening_volume(volume) : volume, uri, repeat);
  light_sound_.set_quick(quick);
}
void HatchPlus::routine_changed(bool ended) {
  if (ended && routine_resume_ != nullptr) routine_resume_->check = 0;
  this->apply_child_lock_();
  request_clock_refresh();
}
void HatchPlus::routine_tone_instead() {
  ESP_LOGW(TAG, "The wake alarm's sound (%s) is not playing: the built-in tone instead", runner_.uri().c_str());
  note_("the Hatch", "The alarm's sound did not play: the built-in tone");
}
void HatchPlus::handback_loop_() {
  // What this routine or schedule plays: only a sound from the card is brought back (it is sure to be there).
  // Looked at on every pass of the main loop: no string is made here unless a sound is started.
  const char *uri = "";
  float volume = 0.3f;
  bool repeat = true, light = false;
  if (runner_.on() && !runner_.tone_instead()) {
    uri = runner_.uri().c_str();
    volume = runner_.volume();
    light = !runner_.has_light() || light_->remote_values.is_on() || light_sound_.night_active();  // turned off altogether: not brought back
  } else if (scheduler_.active_schedule() >= 0 && valid_index(store_.selected) && store_.favorites[store_.selected].used) {
    const auto &f = store_.favorites[store_.selected];
    uri = f.uri;
    volume = f.volume;
    repeat = f.repeat;
    light = !f.light_on || light_->remote_values.is_on();  // turned off altogether (the light too): not brought back
  }
  if (!card_uri(uri)) {
    handed_over_ = false;
    return;
  }
  const uint32_t now = millis();
  if (playing_() && light_sound_.fade_idle()) {
    const std::string &current = playing_uri_();
    if (current.empty() || current.compare(0, 8, "sendspin") == 0) {
      if (!handed_over_) {
        ESP_LOGI(TAG, "Music from elsewhere over the routine's sound; it comes back when that stops");
        note_("Music Assistant", "Music over the routine's sound");
      }
      handed_over_ = true;
      handback_quiet_since_.clear();
      return;
    }
  }
  if (!handed_over_) return;
  if (playing_() || !light_sound_.fade_idle()) {  // something else plays now (picked by someone): that is theirs
    handed_over_ = false;
    return;
  }
  if (!light) {
    handed_over_ = false;
    return;
  }
  if (!handback_quiet_since_.set) {
    handback_quiet_since_.start(now);
  } else if (handback_quiet_since_.for_at_least(now, HANDBACK_QUIET_MS)) {
    handed_over_ = false;
    ESP_LOGI(TAG, "The music from elsewhere stopped: the routine's own sound again (%s)", uri);
    note_("the Hatch", "The music stopped: the routine's own sound again");
    light_sound_.start_sound(volume, uri, repeat);
  }
}
}  // namespace esphome::hatch_plus
