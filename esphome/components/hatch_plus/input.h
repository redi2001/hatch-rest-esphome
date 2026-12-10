#pragma once
// The buttons and the top: presses into taps, double and triple taps, holds and ramps; the taps on the top that are
// counted before a favourite starts (the original's interaction); the holds that save and delete a favourite; and
// the lock. It decides what a press means and nothing else: what it needs to know of the Hatch and what it asks of
// it go through InputHost, so that it runs on a host with a pretend one (tests/host/hatch_plus/input_test.cpp).
// No ESPHome types; it must not know the light, the player, the display or flash.
#include <cstdint>
#include <string>
#include <vector>
#include "favorites.h"
#include "schedules.h"

namespace esphome::hatch_plus {
struct Button {
  std::string name, tap, hold;
  bool pressed{false};
  uint32_t pressed_at{0}, last_repeat_at{0}, released_at{0};
  uint8_t clicks{0};
  bool repeating{false}, cancelled{false};
  bool scene_hold{false}, delete_preview{false};
  int delete_target{-1};
  uint32_t ramp_steps{0};  // steps a held volume or brightness button has made since it began to ramp
};
// Where a favourite saved from the buttons goes: the first free place. With a ring size set that is a place on the
// ring or right after it (the ring then grows by one), never one of the slots that schedules use. -1: none is free.
int free_scene_slot(const FavoriteStore &favorites, int ring_count);

class InputHost {
 public:
  virtual ~InputHost() = default;
  virtual uint32_t input_now_ms() const = 0;
  // ---- What is so ----
  // A favourite's light or any sound is on.
  virtual bool input_anything_on() const = 0;
  virtual bool input_alarm_snoozed() const = 0;
  // The holds that save and delete a favourite can be used (the build has the controls a saved favourite needs).
  virtual bool input_scenes_ready() const = 0;
  // What the clock shows for a favourite.
  virtual std::string input_label(int slot) const = 0;
  // ---- What is asked ----
  // Who the changes that follow are by (nullptr: nobody in particular). Returns who it was before.
  virtual const char *input_by(const char *who) = 0;
  // A hand is at the Hatch (before anything a press does).
  virtual void input_by_hand() = 0;
  // A tap on the top, offered to the plan that runs: true when the plan took it.
  virtual bool input_plan_tap() = 0;
  virtual bool input_play(int slot) = 0;
  // What a button is set to do ("next", "previous", "play", "save", "stop", "toggle_light", "night_light",
  // "brightness_up", ...), where it is not Input's own to decide. False when it failed.
  virtual bool input_command(const std::string &action) = 0;
  // The original's volume and brightness buttons: so many steps of 1 %, up or down as the action says.
  virtual void input_step(const std::string &action, int steps) = 0;
  // A button's gesture, for whoever listens: "tap", "double", "triple" or "hold".
  virtual void input_gesture(const std::string &button, const std::string &gesture) = 0;
  // A short text on the clock, once.
  virtual void input_show(const std::string &text) = 0;
  // A text that stays on the clock until it is cleared or something else is shown.
  virtual void input_overlay(const std::string &text) = 0;
  virtual void input_clear_overlay() = 0;
  virtual bool input_erase(int slot) = 0;
  // What is on now becomes the favourite in that slot.
  virtual bool input_save_scene(int slot) = 0;
  virtual void input_set_ring_count(int count) = 0;
};

class Input {
 public:
  Input(InputHost &host, const FavoriteStore &favorites, const ScheduleBook &schedules)
      : host_(host), store_(favorites), schedules_(schedules) {}
  void set_hold_ms(uint32_t ms) { hold_ms_ = ms; }
  void set_multi_click_ms(uint32_t ms) { multi_click_ms_ = ms; }
  // How long a volume or brightness button is held before it starts to repeat. 0: as long as a hold.
  void set_repeat_delay_ms(uint32_t ms) { repeat_delay_ms_ = ms; }
  // The original's interaction: taps on the top are counted and start a favourite a moment after the last one,
  // volume and brightness buttons move 1 % and ramp while held, a locked top shows " Loc" and the night-light
  // button is not locked.
  void set_stock(bool on) { stock_ = on; }
  // How long after the last tap on the top the favourite starts (0: at once, as without the original's interaction).
  void set_tap_start_ms(uint32_t ms) { tap_start_ms_ = ms; }
  void set_allow_when_locked(bool allow) { allow_when_locked_ = allow; }
  void add_button(const std::string &name, const std::string &tap, const std::string &hold) {
    buttons_.push_back({name, tap, hold});
  }

  // A button went down or came up.
  void button_event(const std::string &name, bool pressed);
  // The favourite the taps on the top have reached starts when the last tap is long enough ago.
  void taps_loop();
  // Taps that waited for a second one, holds that act before the finger lifts, ramps, a button down too long.
  void buttons_loop();

  // The lock as it is in force (Child Lock, a plan's, the local settings'): turned on, every press under way is
  // dropped until it is released, and the taps counted so far start nothing.
  void set_locked(bool locked);
  bool locked() const { return locked_; }
  // Taps on the top that have not started their favourite yet.
  bool taps_pending() const { return pending_taps_ != 0; }
  void cancel_taps() { pending_taps_ = 0; }
  // The favourite being started is the one the taps reached: its text is on the clock already.
  bool starting_from_taps() const { return starting_from_taps_; }
  // A hold has gone on long enough to show which favourite it will delete: that text stays on the clock.
  bool previewing_delete() const;

  static constexpr uint32_t REPEAT_INTERVAL_MS = 150;
  static constexpr uint32_t RAMP_DELAY_MS = 1250, RAMP_INTERVAL_MS = 40;
  // The original drops a button that has been down this long ("held too long") and clears its state.
  static constexpr uint32_t HELD_TOO_LONG_MS = 20000;
  static constexpr uint32_t SCENE_SAVE_MS = 5000, SCENE_DELETE_MS = 10000;

 protected:
  void action_(const std::string &action);
  void tap_next_();
  void finish_clicks_(Button &button);
  void preview_scene_delete_(Button &button);
  void finish_scene_hold_(Button &button, uint32_t duration);
  bool lock_on_() const { return locked_ && !allow_when_locked_; }
  InputHost &host_;
  const FavoriteStore &store_;
  const ScheduleBook &schedules_;
  std::vector<Button> buttons_;
  uint32_t hold_ms_{800}, multi_click_ms_{350}, repeat_delay_ms_{0};
  bool locked_{false}, allow_when_locked_{false};
  bool stock_{false};
  uint32_t tap_start_ms_{500};
  uint8_t pending_taps_{0};          // taps on the top not yet acted on
  int pending_target_{-1};           // the favourite they have reached
  uint32_t tap_deadline_{0};
  bool starting_from_taps_{false};
};
}  // namespace esphome::hatch_plus
