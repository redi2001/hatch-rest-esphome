#include "input.h"
#include "esphome/core/log.h"
#include <algorithm>

namespace esphome::hatch_plus {
static const char *const TAG = "hatch_plus";
namespace {
// Who the changes are by, for as long as one call lasts.
struct By {
  InputHost &host;
  const char *before;
  By(InputHost &h, const char *who) : host(h), before(h.input_by(who)) {}
  ~By() { host.input_by(before); }
};
bool is_adjustment_action(const std::string &action) {
  return action == "volume_up" || action == "volume_down" ||
         action == "brightness_up" || action == "brightness_down";
}
// Stepping through the favourites acts on every release, with no wait to see whether a second tap follows:
// a quick second tap is simply the next favourite.
// The night-light button is a light switch: it acts at once as well.
bool is_stepping_action(const std::string &action) {
  return action == "next" || action == "previous" || action == "night_light";
}
}  // namespace
int free_scene_slot(const FavoriteStore &favorites, int ring_count) {
  const size_t limit = ring_count > 0 ? std::min<size_t>(FAVORITE_COUNT, static_cast<size_t>(ring_count) + 1) : FAVORITE_COUNT;
  for (size_t i = 0; i < limit; ++i) {
    if (!favorites.favorites[i].used) return static_cast<int>(i);
  }
  return -1;
}
bool Input::previewing_delete() const {
  for (const auto &button : buttons_) if (button.delete_preview) return true;
  return false;
}
void Input::preview_scene_delete_(Button &button) {
  if (button.delete_preview || !host_.input_scenes_ready()) return;
  button.delete_preview = true;
  button.delete_target = store_.selected;
  host_.input_overlay(valid_index(button.delete_target) && store_.favorites[button.delete_target].used
                          ? "DEL" + std::to_string(button.delete_target) : "NONE");
}
// Called only where the host says the holds can be used.
void Input::finish_scene_hold_(Button &button, uint32_t duration) {
  if (duration >= SCENE_DELETE_MS) {
    // A release must enforce thresholds even when no loop ran during the hold.
    this->preview_scene_delete_(button);
    const int target = button.delete_target;
    button.delete_preview = false;
    if (!valid_index(target) || !store_.favorites[target].used)
      host_.input_show("NONE");
    else
      host_.input_show(host_.input_erase(target) ? "DEL" + std::to_string(target) : "ERR");
  } else if (duration >= SCENE_SAVE_MS) {
    const int ring = schedules_.ring_count;
    const int target = free_scene_slot(store_, ring);
    if (target < 0) host_.input_show("FULL");
    else if (!host_.input_save_scene(target)) host_.input_show("ERR");
    else if (ring > 0 && target == ring) host_.input_set_ring_count(ring + 1);
  }
  button.scene_hold = button.delete_preview = false;
}
// ---- The original's interaction (set_stock) -------------------------------------------------------
// A tap on the top. Each one moves on by one favourite at once and shows its number; the favourite starts half a
// second after the last tap (taps_loop()). From everything off the count starts before the first favourite, so one,
// two, three taps start the first, second, third; with something on it starts from the one that is playing.
// After the last comes the first.
void Input::tap_next_() {
  if (pending_taps_ == 0) pending_target_ = host_.input_anything_on() ? store_.selected : -1;
  const int target = adjacent_favorite_from(store_, pending_target_, 1, schedules_.ring_count);
  if (target < 0) {
    ESP_LOGW(TAG, "No favourite to go to");
    return;
  }
  pending_target_ = target;
  if (pending_taps_ < 255) pending_taps_++;
  tap_deadline_ = host_.input_now_ms() + tap_start_ms_;
  host_.input_show(host_.input_label(target));
}
void Input::action_(const std::string &action) {
  host_.input_by_hand();
  const By by(host_, "a button");
  bool ok = true;
  if (action == "next") {
    if (host_.input_plan_tap()) return;
    // An alarm that was snoozed stays snoozed at another tap (holding the top is what ends it): the tap starts
    // nothing from the ring, which would drop the alarm.
    if (host_.input_alarm_snoozed()) {
      host_.input_show("Snoo");
      return;
    }
    if (stock_ && tap_start_ms_ != 0) this->tap_next_();
    else ok = host_.input_command(action);
  } else {
    ok = host_.input_command(action);
  }
  if (!ok) ESP_LOGW(TAG, "Button action %s failed", action.c_str());
}
void Input::finish_clicks_(Button &button) {
  const uint8_t clicks = button.clicks;
  button.clicks = 0;
  if (clicks == 0) return;
  // Classify before acting: a double/triple must never advance native favorites.
  if (clicks == 1) this->action_(button.tap);
  host_.input_gesture(button.name, clicks == 1 ? "tap" : clicks == 2 ? "double" : "triple");
}
void Input::taps_loop() {
  // The favourite the taps on the top have reached starts now: half a second has passed since the last tap.
  if (pending_taps_ != 0 && static_cast<int32_t>(host_.input_now_ms() - tap_deadline_) >= 0) {
    const int target = pending_target_;
    pending_taps_ = 0;
    starting_from_taps_ = true;
    const By by(host_, "the top");
    if (!host_.input_play(target)) ESP_LOGW(TAG, "Favourite %d did not start", target);
    starting_from_taps_ = false;
  }
}
void Input::buttons_loop() {
  if (this->lock_on_()) return;
  const uint32_t now = host_.input_now_ms();
  // A volume or brightness button starts to repeat after this long (its own time when one is set, else a hold's).
  const uint32_t repeat_after = repeat_delay_ms_ != 0 ? repeat_delay_ms_ : hold_ms_;
  for (auto &button : buttons_) {
    if (button.cancelled) continue;
    // A button down for 20 s is dropped, as on the original ("held too long"): its ramp ends and its release does
    // nothing. A button that sticks, or a bus that stops reporting the release, would otherwise keep the volume or
    // the brightness at its end against every change from the app, and hold a favourite's delete open for good.
    if (button.pressed && static_cast<uint32_t>(now - button.pressed_at) >= HELD_TOO_LONG_MS) {
      ESP_LOGW(TAG, "Button %s held too long (%u s): dropped until it is released", button.name.c_str(),
               unsigned(HELD_TOO_LONG_MS / 1000));
      button.cancelled = true;
      button.repeating = false;
      button.clicks = 0;
      if (button.delete_preview) host_.input_clear_overlay();
      button.scene_hold = button.delete_preview = false;
      continue;
    }
    if (button.pressed && button.scene_hold && host_.input_scenes_ready() &&
        static_cast<uint32_t>(now - button.pressed_at) >= SCENE_DELETE_MS)
      this->preview_scene_delete_(button);
    if (!button.pressed && button.clicks != 0 &&
        static_cast<uint32_t>(now - button.released_at) >= multi_click_ms_) {
      this->finish_clicks_(button);
    }
    // Turning everything off does not wait for the finger to lift: it happens as soon as the hold is long enough.
    // The release then only reports the gesture.
    if (button.pressed && !button.scene_hold && !button.repeating && button.hold == "stop" &&
        static_cast<uint32_t>(now - button.pressed_at) >= hold_ms_) {
      this->finish_clicks_(button);
      button.repeating = true;
      this->action_(button.hold);
      continue;
    }
    // Other explicit hold mappings keep their release-only behavior.
    if (!button.pressed || button.scene_hold || button.hold != "none" || !is_adjustment_action(button.tap)) continue;
    if (stock_) {
      // The original's ramp: after the first step (made at the press) nothing for a while, then 1 % every 40 ms,
      // counted from the time that has passed, so a slow loop does not slow the ramp.
      const uint32_t held = now - button.pressed_at, delay = repeat_delay_ms_ != 0 ? repeat_delay_ms_ : RAMP_DELAY_MS;
      if (held < delay) continue;
      button.repeating = true;
      const uint32_t due = (held - delay) / RAMP_INTERVAL_MS;
      if (due > button.ramp_steps) {
        host_.input_step(button.tap, static_cast<int>(due - button.ramp_steps));
        button.ramp_steps = due;
      }
      continue;
    }
    if (!button.repeating) {
      if (static_cast<uint32_t>(now - button.pressed_at) < repeat_after) continue;
      this->finish_clicks_(button);
      button.repeating = true;
    } else if (static_cast<uint32_t>(now - button.last_repeat_at) < REPEAT_INTERVAL_MS) {
      continue;
    }
    // One step per loop at most; a stalled loop must not cause a catch-up burst.
    button.last_repeat_at = now;
    this->action_(button.tap);
  }
}
void Input::button_event(const std::string &name, bool pressed) {
  for (auto &button : buttons_) {
    if (button.name != name || button.pressed == pressed) continue;
    const uint32_t now = host_.input_now_ms();
    // The lock. On the original it does not cover the night-light button, and a locked top shows " Loc". Only that
    // button's tap is free: what a hold on it is given here (saving and deleting favourites) stays locked.
    const bool lock_on = this->lock_on_();
    const bool locked = lock_on && !(stock_ && button.tap == "night_light");
    if (locked) {
      if (stock_ && !pressed && button.pressed && button.tap == "next") host_.input_show(" Loc");
      button.pressed = pressed;
      button.clicks = 0;
      button.cancelled = pressed;
      if (pressed) { button.pressed_at = now; button.repeating = false; }
      return;
    }
    const bool ramps = stock_ && button.hold == "none" && is_adjustment_action(button.tap);
    if (pressed) {
      // Latch the physical press before callbacks so a callback lock cancels it until release.
      button.pressed = true;
      button.pressed_at = now;
      button.repeating = false;
      button.ramp_steps = 0;
      // A late loop must not join two clicks outside the configured window.
      if (button.clicks != 0 && static_cast<uint32_t>(now - button.released_at) >= multi_click_ms_)
        this->finish_clicks_(button);
      if (button.cancelled) return;
      button.delete_preview = false;
      button.scene_hold = button.hold == "manage_preset" && !lock_on;
      button.delete_target = -1;
      if (ramps) host_.input_step(button.tap, 1);  // the original steps at the press, not at the release
      return;
    }
    if (button.cancelled) {
      button.pressed = button.cancelled = false;
      return;
    }
    if (ramps) {
      // Its step was made at the press and its ramp, if any, in buttons_loop(): the release only says which it was.
      button.pressed = false;
      host_.input_gesture(button.name, button.repeating ? "hold" : "tap");
      button.repeating = false;
      return;
    }
    const uint32_t duration = static_cast<uint32_t>(now - button.pressed_at);
    // The night-light button with nothing given to a hold acts when the finger lifts, however long it was down
    // (as the original's does): a slow press is still a press.
    const bool release_only = button.tap == "night_light" && button.hold == "none";
    // A button that has started to repeat was held, however short of a "hold" its release comes.
    const bool held = !release_only &&
                      (duration >= hold_ms_ || button.repeating || (button.scene_hold && duration >= SCENE_SAVE_MS));
    if (held) {
      // A preceding short click is a separate gesture, not a double-and-hold.
      this->finish_clicks_(button);
      button.pressed = false;
      if (button.cancelled || lock_on) {
        button.cancelled = false;
        return;
      }
      if (button.scene_hold) {
        if (host_.input_scenes_ready()) this->finish_scene_hold_(button, duration);
      } else if (!button.repeating) this->action_(button.hold);
      host_.input_gesture(button.name, "hold");
    } else {
      button.pressed = false;
      button.released_at = now;
      // Adjustment taps act on every release instead of joining a multi-click gesture.
      if (++button.clicks == 3 || is_adjustment_action(button.tap) || is_stepping_action(button.tap))
        this->finish_clicks_(button);
    }
    return;
  }
}
void Input::set_locked(bool locked) {
  if (locked_ == locked) return;
  locked_ = locked;
  if (!locked || allow_when_locked_) return;
  for (auto &button : buttons_) {
    button.clicks = 0;
    button.cancelled = button.pressed;
    if (button.delete_preview) host_.input_clear_overlay();
    button.scene_hold = button.delete_preview = false;
  }
  pending_taps_ = 0;
}
}  // namespace esphome::hatch_plus
