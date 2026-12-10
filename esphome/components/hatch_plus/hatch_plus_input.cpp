// What the buttons and the top ask of the Hatch (InputHost; what a press means is Input's: input.h): what each
// action does to the light, the sound and the favourites, the volume and brightness steps, and the texts they put on
// the clock. Must not know flash or the restart notes.
#include "hatch_plus.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"

namespace esphome::hatch_plus {
bool HatchPlus::presets_ready_() const {
  return stock_sound_ && loop_switch_ && clock_switch_ && clock_light_ && text_ && display_;
}
bool HatchPlus::scene_controls_ready_() const {
#ifdef USE_HATCH_PLUS_PRESETS
  return presets_ready_();
#else
  return false;
#endif
}
void HatchPlus::show_scene_feedback_(const std::string &message) {
#ifdef USE_HATCH_PLUS_PRESETS
  // Applying another scene must not hide a pending, fixed-target deletion preview.
  if (input_.previewing_delete()) return;
  display_->show_scrolling_text_once(message);
#else
  (void) message;
#endif
}
// The original shows " OFF" for about three seconds when the top is held, and only when something was on.
void HatchPlus::show_off_() {
#ifdef USE_HATCH_PLUS_PRESETS
  if (input_.previewing_delete()) return;
  if (display_ != nullptr) display_->show_text_overlay(" OFF", 3000);
#endif
}
uint32_t HatchPlus::input_now_ms() const { return millis(); }
const char *HatchPlus::input_by(const char *who) {
  const char *before = who_;
  who_ = who;
  return before;
}
void HatchPlus::input_by_hand() {
  touched_ = true;
  scheduler_.hand_at_start();
}
void HatchPlus::input_gesture(const std::string &button, const std::string &gesture) {
  for (auto *trigger : triggers_) trigger->trigger(button, gesture);
}
// The favourite a hold is about to delete: its text stays until the hold ends.
void HatchPlus::input_overlay(const std::string &text) {
#ifdef USE_HATCH_PLUS_PRESETS
  if (display_ != nullptr) display_->show_text_overlay(text, 0);
#else
  (void) text;
#endif
}
void HatchPlus::input_clear_overlay() {
#ifdef USE_HATCH_PLUS_PRESETS
  if (display_ != nullptr) display_->clear_overlay();
#endif
}
// The night-light button's light keeps the brightness the buttons give it (written a little later, like the
// selection).
void HatchPlus::keep_night_brightness_(float brightness) {
  NightLightStore kept = night_;
  kept.brightness = brightness;
  stores_.set_night_light(kept);
  night_dirty_ = true;
  night_changed_at_ = millis();
}
// A volume or brightness button of the original: `steps` of 1 %, up or down. As on the original, the brightness
// buttons do nothing when no light is on (and change the night-light button's light while that is on), and the
// volume buttons act only while a sound is playing. Brightness stops at the lowest step, which is dark or nearly:
// the light stays on.
void HatchPlus::input_step(const std::string &action, int steps) {
  input_by_hand();
  const float delta = 0.01f * static_cast<float>(steps) * (action == "brightness_up" || action == "volume_up" ? 1.0f : -1.0f);
  if (action == "brightness_up" || action == "brightness_down") {
    // A light that a wind-down is taking down is on, at the level it has reached: the step counts from there, and
    // the wind-down goes on from the light this gives (Scheduler::end_loop()).
    LightSnapshot winding;
    const bool wound = scheduler_.wind_down_light(winding);
    if (!light_->remote_values.is_on() && !wound) return;
    scheduler_.settle_sunrise();
    scheduler_.settle_slow_light();
    float brightness = 0.0f;
    if (light_sound_.step_brightness(delta, wound ? &winding : nullptr, brightness)) keep_night_brightness_(brightness);
    show_scene_feedback_(std::to_string(static_cast<int>(brightness * 100.0f + 0.5f)));
    return;
  }
  // The volume buttons: a schedule's slow sound ends there, playing or not.
  float volume = 0.0f;
  if (!light_sound_.step_volume(delta, volume)) return;
  show_scene_feedback_(std::to_string(static_cast<int>(volume * 100.0f + 0.5f)));
}
// What a button is set to do, where the press itself decided nothing more (Input::action_()). An action nobody
// knows does nothing.
bool HatchPlus::input_command(const std::string &action) {
  if (action == "next") return next();
  if (action == "previous") return previous();
  if (action == "play") return play(store_.selected);
  if (action == "save") return save_current();
  if (action == "stop") {
    const bool was_on = light_->remote_values.is_on() || playing_() || !light_sound_.fade_idle();
    stop();
    if (was_on) show_off_();
  }
  else if (action == "toggle_light") light_->toggle().perform();
  else if (action == "night_light") light_sound_.night_button();
  else if (action == "brightness_up" || action == "brightness_down") {
    scheduler_.settle_sunrise();
    scheduler_.settle_slow_light();
    // In a wind-down the step counts from the level the light has reached (see input_step()).
    LightSnapshot winding;
    const bool wound = scheduler_.wind_down_light(winding);
    float brightness = 0.0f;
    const bool night = light_sound_.nudge_brightness(action == "brightness_up", wound ? &winding : nullptr, brightness);
    if (night && brightness > 0) keep_night_brightness_(brightness);
    // Shown on the clock while it is being changed, like the volume (the original has a second 0-99 readout there).
    show_scene_feedback_(std::to_string(static_cast<int>(brightness * 100.0f + 0.5f)));
  }
  else if (action == "volume_up" || action == "volume_down") {
    // The original firmware shows the volume, 0-100, on the clock while it is being changed.
    const float volume = light_sound_.nudge_volume(action == "volume_up");
    show_scene_feedback_(std::to_string(static_cast<int>(volume * 100.0f + 0.5f)));
  }
  return true;
}
}  // namespace esphome::hatch_plus
