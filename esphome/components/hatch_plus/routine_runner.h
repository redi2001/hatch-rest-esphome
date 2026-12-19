#pragma once
// A favourite's plan while it runs: which step it is at, when a step is over (its track ended, its time is up, a
// tap), the tone that stands in for a wake alarm's sound that does not play, and the end of a last step that went
// dark and quiet by itself. It has the plan and its own progress and nothing else: what it needs to know of the
// Hatch and what it asks of it go through RoutineHost, so that it runs on a host with a pretend one
// (tests/host/hatch_plus/routine_runner_test.cpp). No ESPHome types.
#include <string>
#include "routine.h"
#include "timers.h"

namespace esphome::hatch_plus {
class RoutineHost {
 public:
  virtual ~RoutineHost() = default;
  virtual uint32_t routine_now_ms() const = 0;
  // ---- What is so ----
  virtual bool routine_sound_playing() const = 0;
  virtual bool routine_player_idle() const = 0;
  virtual bool routine_fade_idle() const = 0;        // no sound change is under way
  virtual bool routine_fading_out() const = 0;       // what plays is on its way out
  // Whether the Hatch can say what plays, and what it says then.
  virtual bool routine_knows_playing() const = 0;
  virtual const std::string &routine_playing_uri() = 0;
  // The plan's light is on (or on its way down at a schedule's end): the night-light button's own does not count.
  virtual bool routine_light_on() const = 0;
  // ---- What is asked ----
  // A step begins: its light in `fade_ms` (a schedule's slow start may take the first step's instead), its clock.
  virtual void routine_show_step(const Favorite &step, bool first, uint32_t fade_ms) = 0;
  // Its sound ("": silence). `opening`: the plan's first sound, which a schedule's slow sound may open quietly.
  virtual void routine_start_sound(float volume, const std::string &uri, bool repeat, bool opening) = 0;
  // A plan began, moved on or ended: what depends on it (its Child Lock, the clock) is looked at again.
  virtual void routine_changed(bool ended) = 0;
  // The sound that plays is to go on from `position_ms`. True when that was done.
  virtual bool routine_seek(uint32_t position_ms) = 0;
  // The wake alarm's own sound does not play, and the built-in tone takes over (for the log and "Recent").
  virtual void routine_tone_instead() = 0;
  // The run ended by the plan's own doing (its last step was over, its sound went quiet by itself).
  virtual void routine_own_end() = 0;
  // The run is over without everything having been turned off.
  virtual void routine_run_over() = 0;
  virtual void routine_everything_off() = 0;
  virtual bool routine_snooze() = 0;
  // A step began (routine.h: RoutineStepEvent). Its `routine` and `schedule` are left to the host.
  virtual void routine_step_event(const RoutineStepEvent & /*event*/) {}
};

class RoutineRunner {
 public:
  explicit RoutineRunner(RoutineHost &host) : host_(host) {}
  bool on() const { return slot_ >= 0; }
  int slot() const { return slot_; }
  int step() const { return step_; }
  // The plan that runs (while on()); and where the plan of a favourite about to be started is read to.
  const RoutinePlan &plan() const { return plan_; }
  RoutinePlan &plan_buffer() { return plan_; }
  // The step's sound, its volume, whether it has a light of its own, and whether the tone has taken over.
  const std::string &uri() const { return uri_; }
  float volume() const { return volume_; }
  bool has_light() const { return light_; }
  bool tone_instead() const { return tone_; }
  uint32_t step_started() const { return progress_.started; }

  // The plan in plan_buffer() begins for the favourite in `slot`, at `start_step` where the plan has that step (an
  // alarm back from a snooze), else at its first.
  void begin(int slot, int start_step, const Favorite &first);
  // Over, without touching light or sound.
  void cancel();
  // On to the next step; after the last, everything off. False when nothing runs or the step cannot be made.
  bool next_step();
  // A tap on the top: true when the plan took it (on to the next step, a snooze, or nothing on purpose).
  bool tap();
  void loop();
  // The favourite moved to another slot (an editor stored the ring again).
  void moved_to(int slot) { slot_ = slot; }
  // After a restart: the plan in plan_buffer() goes on at `step`, `elapsed_ms` into it, without starting anything.
  void restore(int slot, int step, const char *uri, uint32_t elapsed_ms);
  // The sound that comes back is taken to `position_ms` once it plays (tried until `until_ms` on the clock).
  void seek_when_playing(uint32_t position_ms, uint32_t until_ms) {
    seek_position_ = position_ms;
    seek_until_.arm(until_ms);
  }
  // The step began so much earlier than was thought (time that passed while the Hatch was restarting); negative:
  // later, where a first measure took too much.
  void shift_start(int32_t gap_ms) { progress_.started -= static_cast<uint32_t>(gap_ms); }

 protected:
  void apply_step_(const Favorite &step);
  const StepTiming &timing_() const { return step_ == 0 ? plan_.first : plan_.extra[step_ - 1].timing; }
  RoutineHost &host_;
  RoutinePlan plan_{};
  RoutineProgress progress_{};
  int slot_{-1}, step_{-1};
  std::string uri_;
  float volume_{0.3f};
  bool light_{false};
  // A wake alarm whose sound does not play (the card failed, the stream cannot be reached): a tone made on the unit
  // instead, which needs neither (FALLBACK_TONE_URI; see sd_cache).
  bool tone_{false};
  Since silent_since_{}, playing_since_{};
  // Since when a last, staying step has had neither light nor sound (while quiet_).
  uint32_t quiet_since_{0};
  bool quiet_{false};
  static constexpr uint32_t QUIET_MS = 3000;
  Deadline seek_until_{};
  uint32_t seek_position_{0};
};
}  // namespace esphome::hatch_plus
