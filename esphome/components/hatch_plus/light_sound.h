#pragma once
// The light and the sound as they are set: a favourite's or a step's light with its effect, the night-light button's
// own light over it, the fades between sounds, the volume's glide, a schedule's slow light and slow sound, and the
// steps of the volume and brightness buttons. It decides how the lamp and the player get from what is on to what is
// asked for, and nothing else: the lamp and the player themselves are reached through Outputs, so that it runs on a
// host with pretend ones (tests/host/hatch_plus/light_sound_test.cpp). No ESPHome types; it must not know
// schedules, plans or flash.
#include <cstdint>
#include <functional>
#include <string>
#include "favorites.h"
#include "light_snapshot.h"
#include "scheduler.h"

namespace esphome::hatch_plus {
// The lamp and the player, and the two things the keeper of a slow light is told.
class Outputs {
 public:
  virtual ~Outputs() = default;
  virtual uint32_t out_now_ms() const = 0;
  // ---- The player ----
  virtual bool out_playing() const = 0;
  virtual bool out_muted() const = 0;
  virtual float out_volume() const = 0;
  virtual void out_set_volume(float volume) = 0;
  virtual void out_repeat(bool repeat) = 0;
  virtual void out_play(const std::string &uri) = 0;
  virtual void out_stop_sound() = 0;
  // The player's own step up or down.
  virtual void out_volume_step(bool up) = 0;
  // What plays is about to change (whatever was read of it before is stale).
  virtual void out_sound_changing() = 0;
  // ---- The lamp ----
  virtual bool out_light_on() const = 0;
  // Where the light is, or is heading.
  virtual LightSnapshot out_light() const = 0;
  // On or off at these values in so long. `end_effect`: an effect that plays ends; otherwise it is left alone.
  virtual void out_light_to(bool on, const LightSnapshot &to, uint32_t ms, bool end_effect) = 0;
  // Off, in the light's own time.
  virtual void out_light_off() = 0;
  // Only the brightness, in so long.
  virtual void out_brightness(float brightness, uint32_t ms) = 0;
  // The brightness at once, and the light on or off with it.
  virtual void out_light_level(bool on, float brightness) = 0;
  // The effect that plays (EFFECT_...), and starting one (the light must have its colour first) or ending it.
  virtual uint8_t out_effect() const = 0;
  virtual void out_set_effect(uint8_t effect) = 0;
  // ---- A slow start or a sunrise that someone else keeps ----
  // The light is given other values: a slow start or sunrise is over.
  virtual void out_light_taken() = 0;
  // In a sunrise nobody has touched, `light` becomes where it is going; otherwise it is left as given.
  virtual void out_sunrise_goal(LightSnapshot &light) = 0;
};

class LightSound {
 public:
  LightSound(Outputs &out, const NightLightStore &night) : out_(out), night_(night) {}
  // The original's way with the sound: fade times that depend on the volume, and a sound that already plays is not
  // started again.
  void set_stock(bool on) { stock_ = on; }
  // A start or stop asked for by hand from an app or the Hatch's page: with the original's times the fades are a
  // third of a second at most (QUICK_FADE_MS) instead of up to 3 s out and 2 s in, so a press is heard at once. The
  // Hatch's own buttons, schedules, alarms, plans and resumes keep the original's times. Read when a fade begins.
  void set_quick(bool on) { quick_ = on; }
  bool quick() const { return quick_; }
  // The loudest the volume can be set (0.1 to 1), as the player has it.
  void set_volume_limit(float limit) { volume_limit_ = !(limit >= 0.1f) ? 0.1f : limit > 1.0f ? 1.0f : limit; }
  float volume_limit() const { return volume_limit_; }

  // ---- The sound ----
  bool playing() const { return out_.out_playing(); }
  // Something can be heard, so there is something to fade out.
  bool audible() const { return this->playing() && !out_.out_muted() && out_.out_volume() > FADE_FLOOR; }
  bool fade_idle() const { return fade_ == Fade::IDLE; }
  bool fading_out() const { return fade_ == Fade::OUT; }
  bool fading_in() const { return fade_ == Fade::IN; }
  // The sound change under way ends with a sound playing (not with silence).
  bool expects_sound() const { return fade_expect_sound_; }
  // The volume as it is, or where a fade is taking it.
  float volume_heading() const { return fade_ == Fade::IDLE ? out_.out_volume() : fade_target_; }
  // Never above the limit.
  void set_volume(float volume) { out_.out_set_volume(volume < volume_limit_ ? volume : volume_limit_); }
  // What plays fades out, `change` is made, and the volume fades in to `volume` (see the notes in light_sound.cpp).
  void crossfade(float volume, bool expect_sound, std::function<void()> &&change);
  // The usual sound change: what plays fades out, `uri` starts with that repeat ("": the player is stopped), and the
  // volume fades in to `volume`.
  void start_sound(float volume, const std::string &uri, bool repeat);
  // What plays fades out and is stopped; the volume then goes back to where it was (or was heading).
  void fade_out_and_stop();
  // The original does not start again what is already playing: where this is true, a caller that finds the same
  // sound playing only glides the volume.
  // A slider can change the target during a glide or fade-in. During OUT or WAIT the sound may still change.
  bool may_glide(bool retarget = false) const {
    return stock_ && this->playing() && (this->fade_idle() || (retarget && this->fading_in()));
  }
  // The same track plays on and only its volume moves, at the original's 5 s for the whole range.
  bool glide_volume(float volume);
  // Ends a running fade at once: a sound change still waiting for its fade-out happens now and the volume goes to
  // the target. Used where the real level matters (saving a favourite, volume buttons).
  void finish_fade();
  void fade_loop();
  // The volume a favourite opens at: its own, or, while a schedule with a slow sound is being started, a tenth of
  // it, from which ramp_loop() brings it up.
  float opening_volume(float target);
  bool slow_sound() const { return ramp_active_; }
  void end_slow_sound() { ramp_active_ = false; }
  void ramp_loop();
  // While a schedule starts its favourite: how long its light takes to come up (0: as any favourite's), how long its
  // sound (0: no slow sound), and whether the sound opens with the long fade a schedule's start has.
  void begin_schedule_start(uint32_t light_fade_ms, uint32_t sound_ramp_ms, bool long_fade_in) {
    schedule_light_fade_ms_ = light_fade_ms;
    ramp_active_ = false;
    schedule_sound_ramp_ms_ = sound_ramp_ms;
    long_fade_in_ = long_fade_in;
  }
  void end_schedule_start() {
    schedule_light_fade_ms_ = schedule_sound_ramp_ms_ = 0;
    long_fade_in_ = false;
  }
  // A volume button of the original: `delta` up or down from where the volume is, to the whole per cent. Acts only
  // while a sound is playing; false when it did nothing. A schedule's slow sound ends there either way.
  bool step_volume(float delta, float &volume);
  // A volume button without the original's interaction: the player's own step. Returns the volume after it.
  float nudge_volume(bool up);

  // ---- The light ----
  // On, at these values, in so long; an effect that plays ends.
  void send_light(const LightSnapshot &to, uint32_t ms) { out_.out_light_to(true, to, ms, true); }
  // A favourite's (or a step's) light and its effect. The night-light button's light gives way to one that brings a
  // light of its own; one without a light leaves it on.
  void show_light(const Favorite &f, uint32_t ms = LIGHT_FADE_MS);
  // The same while something is being started: the first light of a schedule with a slow start takes the
  // schedule's time instead of `ms`, unless it plays an effect.
  void show_start_light(const Favorite &f, bool first, uint32_t ms = LIGHT_FADE_MS) {
    this->show_light(f, first && schedule_light_fade_ms_ != 0 && effect_of_flags(f.flags) == EFFECT_NONE ? schedule_light_fade_ms_ : ms);
  }
  // The night-light button (see light_sound.cpp).
  void night_button();
  // The button's light is on (as far as is known here: turned off from elsewhere, it still counts until looked at).
  bool night_active() const { return night_active_; }
  void night_over() { night_active_ = false; }
  // The light that is on is still the night-light button's (nothing has given it another colour since).
  bool night_showing() const;
  // A favourite's light is on: the night-light button's own does not count, what it covers does.
  bool favourite_light_on() const { return night_active_ ? under_.on : out_.out_light_on(); }
  LightNow light_now() const;
  // A brightness button of the original: `delta` up or down, to the whole per cent, never below the lowest step.
  // `winding`: the light a wind-down is taking down, at the level it has reached (nullptr: none); the step counts
  // from there. Gives the new brightness; true when the light is the night-light button's.
  bool step_brightness(float delta, const LightSnapshot *winding, float &brightness);
  // A brightness button without the original's interaction: a tenth up or down, at once; at nothing the light is
  // off. The same return.
  bool nudge_brightness(bool up, const LightSnapshot *winding, float &brightness);

  static constexpr uint32_t LIGHT_FADE_MS = DEFAULT_LIGHT_FADE_MS;
  // A tap must feel immediate: the old sound is gone in a quarter of a second, the new one is up in under a second.
  static constexpr uint32_t FADE_OUT_MS = 250, FADE_IN_MS = 400, FADE_STEP_MS = 40;
  static constexpr uint32_t SOUND_CHANGE_MIN_MS = 120, SOUND_CHANGE_MAX_MS = 3000;
  static constexpr uint32_t QUICK_FADE_MS = 330;
  static constexpr float FADE_FLOOR = 0.02f;  // Not 0: the media player treats volume 0 as mute.

 protected:
  enum class Fade : uint8_t { IDLE, OUT, WAIT, IN };
  void fade_change_now_();
  Outputs &out_;
  const NightLightStore &night_;
  bool stock_{false};
  bool quick_{false};
  float volume_limit_{1.0f};
  Fade fade_{Fade::IDLE};
  bool fade_expect_sound_{false};
  uint32_t fade_started_{0}, fade_stepped_{0};
  uint32_t fade_out_ms_{0}, fade_in_ms_{0};
  float fade_from_{0}, fade_target_{0};
  std::function<void()> fade_change_;
  // The slow sound of a schedule: while the schedule is being started, how long it takes; then the ramp.
  uint32_t schedule_sound_ramp_ms_{0}, schedule_light_fade_ms_{0};
  bool long_fade_in_{false};
  bool ramp_active_{false};
  float ramp_from_{0}, ramp_to_{0}, ramp_set_{0};
  uint32_t ramp_started_{0}, ramp_ms_{0}, ramp_last_{0};
  // What the night-light button's light is covering (the favourite's light, to come back when it is switched off).
  struct Under { bool on{false}; uint8_t effect{0}; LightSnapshot light{}; } under_{};
  bool night_active_{false};
};
}  // namespace esphome::hatch_plus
