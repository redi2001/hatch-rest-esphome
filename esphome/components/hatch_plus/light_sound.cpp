#include "light_sound.h"
#include <algorithm>
#include <cmath>

namespace esphome::hatch_plus {
// ---- The sound ------------------------------------------------------------------------------
void LightSound::start_sound(float volume, const std::string &uri, bool repeat) {
  this->crossfade(volume, !uri.empty(), [this, uri, repeat]() {
    out_.out_repeat(repeat);
    if (!uri.empty()) out_.out_play(uri);
    else out_.out_stop_sound();
  });
}
void LightSound::fade_out_and_stop() {
  if (fade_ == Fade::IDLE && !this->audible()) {
    // Nothing to fade out: stopped at once, without touching the volume (or a mute).
    out_.out_stop_sound();
    return;
  }
  const float volume = fade_ == Fade::IDLE ? out_.out_volume() : fade_target_;
  this->crossfade(volume, false, [this]() { out_.out_stop_sound(); });
}
// ---- Fades ----------------------------------------------------------------------------------
// The stock firmware fades every volume change over 400 ms and glides the light between colours.
// A favourite is applied the same way here: the light transitions, the sound that is playing fades
// out, the new one starts quiet and fades in to the favourite's volume. Turning everything off fades out,
// stops, and puts the volume back. Nothing blocks: fade_loop() advances the fade.
//
//   OUT   volume ramps from where it is to FADE_FLOOR                      (FADE_OUT_MS)
//   WAIT  the sound change has been issued; wait for the player to follow  (120 ms .. 3 s)
//   IN    volume ramps to the target                                       (FADE_IN_MS)
//
// A new favourite or a stop during a fade replaces it: a sound change that was still waiting for
// its fade-out is dropped (the new one supersedes it) and the ramp continues from the current level.
void LightSound::crossfade(float volume, bool expect_sound, std::function<void()> &&change) {
  fade_target_ = volume;
  fade_expect_sound_ = expect_sound;
  fade_change_ = std::move(change);
  fade_from_ = out_.out_volume();
  // The original's times are for the whole volume range and shrink with the volume: 3 s out, 2 s in, and 10 s in
  // when a schedule starts the sound. (The volume is squared afterwards, so a straight ramp of it is the original's.)
  if (stock_) {
    fade_out_ms_ = std::max<uint32_t>(FADE_STEP_MS, static_cast<uint32_t>(3000.0f * fade_from_));
    fade_in_ms_ = std::max<uint32_t>(FADE_STEP_MS, static_cast<uint32_t>((long_fade_in_ ? 10000.0f : 2000.0f) * volume));
    // By hand from an app or the page: a third of a second at most (a schedule's start keeps its long fade).
    if (quick_ && !long_fade_in_) {
      fade_out_ms_ = std::min(fade_out_ms_, QUICK_FADE_MS);
      fade_in_ms_ = std::min(fade_in_ms_, QUICK_FADE_MS);
    }
  } else {
    fade_out_ms_ = FADE_OUT_MS;
    fade_in_ms_ = FADE_IN_MS;
  }
  fade_started_ = fade_stepped_ = out_.out_now_ms();
  if (this->audible()) {
    fade_ = Fade::OUT;
    return;
  }
  this->fade_change_now_();  // Nothing to fade out (silent, or muted: ramping the volume would unmute the old sound).
}
void LightSound::fade_change_now_() {
  // Quiet first, so the new sound does not start at the old volume.
  this->set_volume(std::min(FADE_FLOOR, fade_target_));
  fade_ = Fade::WAIT;
  fade_started_ = out_.out_now_ms();
  out_.out_sound_changing();
  auto change = std::move(fade_change_);
  fade_change_ = nullptr;
  if (change) change();
}
void LightSound::fade_loop() {
  if (fade_ == Fade::IDLE) return;
  const uint32_t now = out_.out_now_ms();
  const uint32_t elapsed = now - fade_started_;
  if (fade_ == Fade::WAIT) {
    if (elapsed < SOUND_CHANGE_MIN_MS) return;
    // Wait until the player has started the new sound (or stopped, if there is none), within reason.
    if (this->playing() != fade_expect_sound_ && elapsed < SOUND_CHANGE_MAX_MS) return;
    if (!fade_expect_sound_) {  // Silence: nothing to fade in, just restore the level.
      this->set_volume(fade_target_);
      fade_ = Fade::IDLE;
      return;
    }
    fade_ = Fade::IN;
    fade_from_ = out_.out_volume();
    fade_started_ = fade_stepped_ = now;
    return;
  }
  const float to = fade_ == Fade::OUT ? FADE_FLOOR : fade_target_;
  const uint32_t length = fade_ == Fade::OUT ? fade_out_ms_ : fade_in_ms_;
  if (elapsed >= length) {
    if (fade_ == Fade::OUT) {
      this->fade_change_now_();
    } else {
      this->set_volume(to);
      fade_ = Fade::IDLE;
    }
    return;
  }
  if (static_cast<uint32_t>(now - fade_stepped_) < FADE_STEP_MS) return;
  fade_stepped_ = now;
  this->set_volume(fade_from_ + (to - fade_from_) * static_cast<float>(elapsed) / length);
}
void LightSound::finish_fade() {
  if (fade_ == Fade::IDLE) return;
  if (fade_ == Fade::OUT) this->fade_change_now_();
  this->set_volume(fade_target_);
  fade_ = Fade::IDLE;
}
// False when there is nothing to move (the caller then has nothing more to do either, but says so by its own return).
bool LightSound::glide_volume(float volume) {
  const float from = out_.out_volume();
  fade_change_ = nullptr;
  fade_target_ = volume;
  fade_expect_sound_ = true;
  if (std::fabs(volume - from) < 0.005f) {
    fade_ = Fade::IDLE;
    return true;
  }
  fade_from_ = from;
  fade_in_ms_ = std::max<uint32_t>(FADE_STEP_MS, static_cast<uint32_t>(5000.0f * std::fabs(volume - from)));
  fade_started_ = fade_stepped_ = out_.out_now_ms();
  fade_ = Fade::IN;
  return true;
}
float LightSound::opening_volume(float target) {
  if (schedule_sound_ramp_ms_ == 0 || !(target > 0.0f)) return target;
  ramp_active_ = true;
  ramp_to_ = target;
  ramp_from_ = ramp_set_ = std::max(0.01f, target * 0.1f);
  ramp_ms_ = schedule_sound_ramp_ms_;
  ramp_started_ = ramp_last_ = out_.out_now_ms();
  return ramp_from_;
}
// Once a second, after the opening fade: the volume a little further on its way. Ends when it is there, and when
// the volume is changed from anywhere else (a button, an app): that is the volume then.
void LightSound::ramp_loop() {
  if (!ramp_active_ || fade_ != Fade::IDLE) return;
  const uint32_t now = out_.out_now_ms();
  if (static_cast<uint32_t>(now - ramp_last_) < 1000u) return;
  ramp_last_ = now;
  if (std::fabs(out_.out_volume() - std::min(ramp_set_, volume_limit_)) > 0.02f) {
    ramp_active_ = false;
    return;
  }
  const uint32_t gone = now - ramp_started_;
  const float share = gone >= ramp_ms_ ? 1.0f : static_cast<float>(gone) / static_cast<float>(ramp_ms_);
  const float v = ramp_from_ + (ramp_to_ - ramp_from_) * share;
  if (share >= 1.0f) ramp_active_ = false;
  if (std::fabs(v - ramp_set_) >= 0.005f || share >= 1.0f) {
    ramp_set_ = v;
    this->set_volume(v);
  }
}
bool LightSound::step_volume(float delta, float &volume) {
  ramp_active_ = false;  // a schedule's slow sound ends there
  if (!this->playing()) return false;
  this->finish_fade();
  volume = std::round((out_.out_volume() + delta) * 100.0f) / 100.0f;
  volume = volume < 0.0f ? 0.0f : volume > volume_limit_ ? volume_limit_ : volume;
  this->set_volume(volume);
  return true;
}
float LightSound::nudge_volume(bool up) {
  ramp_active_ = false;  // turned up or down by hand: that is the volume now
  this->finish_fade();   // The button changes the level a fade was heading to, not one it was passing through.
  out_.out_volume_step(up);
  return out_.out_volume();
}
// ---- The light ------------------------------------------------------------------------------
void LightSound::show_light(const Favorite &f, uint32_t ms) {
  // The night-light button's light gives way to a favourite that brings a light of its own. One without a light
  // leaves it on, as the original does: there is then nothing underneath for the button to go back to.
  if (night_active_ && !f.light_on && out_.out_light_on()) {
    under_ = Under{};
    return;
  }
  night_active_ = false;
  out_.out_light_taken();
  out_.out_light_to(f.light_on, LightSnapshot::of_record(f), ms, true);
  // After the light has its colour: a rainbow (or another effect) begins from it, and ends when the light is given
  // another one.
  out_.out_set_effect(f.light_on ? effect_of_flags(f.flags) : EFFECT_NONE);
  // The volume belongs to the sound change: see crossfade().
}
// The night-light button. On the original it switches a light of its own that covers whatever light a routine has:
// on, the lamp shows that light (white at a little over half until another is saved) while the routine goes on
// underneath; off, the routine's light comes back, or, with nothing playing, the lamp goes dark. Both ways in a
// second. While it is on, the brightness buttons change its brightness, for next time as well. A favourite that
// brings its own light, and turning everything off, end it.
void LightSound::night_button() {
  if (night_active_ && !out_.out_light_on()) night_active_ = false;  // turned off from somewhere else
  if (night_active_) {
    night_active_ = false;
    if (!under_.on) {
      out_.out_light_off();
      return;
    }
    this->send_light(under_.light, LIGHT_FADE_MS);
    if (under_.effect != EFFECT_NONE) out_.out_set_effect(under_.effect);
    return;
  }
  under_.on = out_.out_light_on();
  // In the middle of a sunrise the light holds one colour of the way, which is nobody's light: what the button
  // covers, and gives back, is the schedule's own light, where the sunrise was going.
  under_.light = out_.out_light();
  out_.out_sunrise_goal(under_.light);
  out_.out_light_taken();
  under_.effect = under_.on ? out_.out_effect() : EFFECT_NONE;
  out_.out_set_effect(EFFECT_NONE);
  this->send_light(LightSnapshot::of_record(night_), LIGHT_FADE_MS);
  night_active_ = true;
}
bool LightSound::night_showing() const {
  if (!night_active_ || !out_.out_light_on()) return false;
  const LightSnapshot v = out_.out_light();
  const auto same = [](float a, float b) { return std::fabs(a - b) < 0.004f; };
  return same(v.red, night_.red) && same(v.green, night_.green) && same(v.blue, night_.blue) &&
         same(v.white, night_.white) && same(v.color_brightness, night_.color_brightness);
}
LightNow LightSound::light_now() const {
  LightNow now;
  now.on = out_.out_light_on();
  now.night_button = night_active_;
  now.effect = out_.out_effect();
  now.values = out_.out_light();
  return now;
}
bool LightSound::step_brightness(float delta, const LightSnapshot *winding, float &brightness) {
  const bool night = this->night_showing();
  brightness = std::round(((winding != nullptr ? winding->brightness : out_.out_light().brightness) + delta) * 100.0f) / 100.0f;
  brightness = brightness < 0.01f ? 0.01f : brightness > 1.0f ? 1.0f : brightness;
  if (winding != nullptr) {
    LightSnapshot to = *winding;
    to.brightness = brightness;
    this->send_light(to, 100);
  } else {
    out_.out_brightness(brightness, 100);
  }
  return night;
}
bool LightSound::nudge_brightness(bool up, const LightSnapshot *winding, float &brightness) {
  brightness = (winding != nullptr ? winding->brightness : out_.out_light().brightness) + (up ? 0.1f : -0.1f);
  if (brightness < 0) brightness = 0;
  if (brightness > 1) brightness = 1;
  const bool night = this->night_showing();
  out_.out_light_level(brightness > 0, brightness);
  if (!(brightness > 0)) night_active_ = false;
  return night;
}
}  // namespace esphome::hatch_plus
