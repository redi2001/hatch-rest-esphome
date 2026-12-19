#include "routine_runner.h"
#include <algorithm>
#include <memory>

namespace esphome::hatch_plus {
void RoutineRunner::begin(int slot, int start_step, const Favorite &first) {
  slot_ = slot;
  step_ = 0;
  // (A favourite is half a kilobyte: not on the stack of a start that came down through the Scheduler.)
  auto at_step = std::make_unique<Favorite>();
  if (start_step > 0 && start_step <= plan_.extra_count && make_routine_favorite(plan_.extra[start_step - 1], *at_step))
    step_ = start_step;
  this->apply_step_(step_ == 0 ? first : *at_step);
}
void RoutineRunner::apply_step_(const Favorite &f) {
  seek_until_.clear();
  quiet_ = false;
  const uint32_t now = host_.routine_now_ms();
  progress_ = {now, false, now};
  uri_ = f.uri;
  host_.routine_show_step(f, step_ == 0, static_cast<uint32_t>(this->timing_().light_fade_seconds) * 1000u);
  host_.routine_changed(false);
  volume_ = f.volume;
  light_ = f.light_on;
  tone_ = false;
  silent_since_.clear();
  playing_since_.clear();
  host_.routine_start_sound(f.volume, uri_, f.repeat, step_ == 0);
  // Only where a step begins: a step taken up again after a restart (restore()) has sent its event already.
  RoutineStepEvent event = step_event_of(f, this->timing_());
  event.event = step_event(plan_, step_);
  event.step = step_ + 1;
  event.steps = plan_.extra_count + 1;
  host_.routine_step_event(event);
}
void RoutineRunner::cancel() {
  if (slot_ < 0) return;
  slot_ = step_ = -1;
  uri_.clear();
  seek_until_.clear();
  host_.routine_changed(true);
}
void RoutineRunner::restore(int slot, int step, const char *uri, uint32_t elapsed_ms) {
  slot_ = slot;
  step_ = step;
  uri_ = uri;
  const uint32_t now = host_.routine_now_ms();
  progress_ = {now - elapsed_ms, false, now};
  quiet_ = false;
}
bool RoutineRunner::next_step() {
  if (step_ < 0) return false;
  if (step_ >= plan_.extra_count) {
    host_.routine_everything_off();
    return true;
  }
  Favorite next{};
  if (!make_routine_favorite(plan_.extra[step_], next)) {
    host_.routine_everything_off();
    return false;
  }
  ++step_;
  this->apply_step_(next);
  return true;
}
bool RoutineRunner::tap() {
  if (step_ < 0) return false;
  switch (this->timing_().tap) {
    case StepTap::NEXT: return this->next_step();
    case StepTap::SNOOZE: return host_.routine_snooze();
    case StepTap::IGNORE: return true;
    default: return false;
  }
}
void RoutineRunner::loop() {
  if (step_ < 0) return;
  if (seek_until_.set) {
    if (seek_until_.due(host_.routine_now_ms()) ||
        (host_.routine_sound_playing() && host_.routine_playing_uri() == uri_ && host_.routine_seek(seek_position_))) {
      seek_until_.clear();
    } else {
      return;
    }
  }
  const auto &timing = this->timing_();
  // A wake alarm that has been silent for a while, at its start or after its sound stopped, while it should be
  // sounding: its own sound did not play (the card failed, the stream cannot be reached). A tone made on the unit
  // takes over. Not for a step that ends with its track once the track has been heard: that silence is its end.
  if (plan_.wake_alarm && !uri_.empty() && !tone_ && !(timing.end == StepEnd::TRACK && progress_.heard_track)) {
    const uint32_t now = host_.routine_now_ms();
    // Only what plays counts, and only once it has played for a few seconds: the opening fade waits for the sound
    // (up to a while), which is silence too, and a file that cannot be opened shows "playing" for a moment at each
    // try, a dozen times a second, which is not sound either.
    if (!host_.routine_sound_playing()) playing_since_.clear();
    else if (!playing_since_.set) playing_since_.start(now);
    if (playing_since_.for_at_least(now, ALARM_HEARD_MS) || host_.routine_fading_out()) {
      silent_since_.clear();
    } else if (!silent_since_.set) {
      silent_since_.start(now);
    } else if (silent_since_.for_at_least(now, ALARM_SILENT_MS)) {
      host_.routine_tone_instead();
      tone_ = true;
      uri_ = FALLBACK_TONE_URI;
      host_.routine_start_sound(std::max(volume_, FALLBACK_TONE_MIN_VOLUME), uri_, timing.end != StepEnd::TRACK, false);
    }
  }
  // A last step that stays on has no end of its own. Its light and sound can be turned off without the Hatch
  // hearing of it (an app's light switch, the page's): the routine is over then all the same, so that its
  // Child Lock ends with it and schedules that wait for a quiet Hatch can start.
  // Not in the step's first seconds, while a sound may still be starting (a web sound takes a while), and a light
  // that a wind-down has sent on its way down still counts as on.
  if (timing.end == StepEnd::HOLD) {
    const bool light = host_.routine_light_on();
    const uint32_t now = host_.routine_now_ms();
    if (light || host_.routine_sound_playing() || !host_.routine_fade_idle() ||
        static_cast<uint32_t>(now - progress_.wait_from) < TRACK_START_MS) {
      quiet_ = false;
    } else if (!quiet_) {
      quiet_ = true;
      quiet_since_ = now;
    } else if (static_cast<uint32_t>(now - quiet_since_) >= QUIET_MS) {
      // Whose end this is (see CutNote). A step with a light of its own went dark by a hand: a light does not turn
      // itself off. One with only a sound went quiet by itself (a web sound that broke off, a track that ended):
      // that is the run's own end, and a power cut afterwards may pick its schedule up again.
      if (!light_) host_.routine_own_end();
      this->cancel();
      host_.routine_run_over();
      return;
    }
  }
  const bool belongs = timing.end == StepEnd::TRACK && host_.routine_sound_playing() && !host_.routine_fading_out() &&
                       (!host_.routine_knows_playing() || host_.routine_playing_uri() == uri_);
  if (progress_.advance(timing, host_.routine_now_ms(), belongs, host_.routine_player_idle(), host_.routine_fade_idle())) {
    host_.routine_own_end();  // if this was the plan's last step, the plan ended it
    this->next_step();
  }
}
}  // namespace esphome::hatch_plus
