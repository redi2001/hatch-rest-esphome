#pragma once

#include "esphome/components/light/light_output.h"
#include "esphome/components/light/light_state.h"
#include "esphome/components/light/light_transformer.h"
#include "esphome/components/output/float_output.h"
#include "esphome/components/select/select.h"
#include "esphome/components/switch/switch.h"
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "effects_math.h"
#include "fade_math.h"
#include "rainbow_math.h"
#include "sound_follow.h"
#include "stock_curve.h"

#include <functional>
#include <memory>

namespace esphome::hatch_night_light {

// A light's values as the light of each channel (0..1 of what the channel may give), on the original firmware's
// brightness curve (stock_curve.h): the brightness is the original's "intensity", so a percentage here is the same
// light as that percentage on a Hatch with the original firmware. The colour numbers are the ones Home Assistant
// and ESPHome hold, before the light's gamma, which is used for the colour only.
// `whole`: the values are where the light is to rest (not a moment of a fade), so a brightness that is a whole
// percent to within Home Assistant's rounding is taken as that percent (curve::whole_percent).
// The colour alone: each channel's share of its own light, in a straight line.
inline void colour_of(const light::LightState *state, const light::LightColorValues &values, float colour[4]) {
  const float gamma = state->get_gamma_correct(), colours = values.get_color_brightness();
  colour[0] = curve::straight(colours * values.get_red(), gamma);
  colour[1] = curve::straight(colours * values.get_green(), gamma);
  colour[2] = curve::straight(colours * values.get_blue(), gamma);
  colour[3] = curve::straight(values.get_white(), gamma);
}
inline void light_of(const light::LightState *state, const light::LightColorValues &values, float out[4], bool whole) {
  if (!values.is_on()) {
    for (int i = 0; i < 4; i++)
      out[i] = 0.0f;
    return;
  }
  float colour[4];
  colour_of(state, values, colour);
  curve::light(colour, whole ? curve::whole_percent(values.get_brightness()) : values.get_brightness(), out);
}

// A fade that is even in light. ESPHome's own fade moves the numbers that go *into* the brightness curve, so half-way
// between two colours each is at half its number, which a curve turns into a fraction of its light: green to blue
// passes through near-dark, and at a low brightness, where a channel has only a handful of PWM steps, through off.
// The original firmware fades the light itself (after its curve), and so does this: the two ends are turned into
// light, mixed, and turned back into a brightness and colour that give exactly that light (curve::split).
class LinearLightTransition final : public light::LightTransformer {
 public:
  explicit LinearLightTransition(light::LightState *state) : state_(state) {}

  void start() override {
    // Turning on fades up from dark in the colour it is going to; turning off fades the colour it has down to dark.
    this->shape_ = this->target_values_.is_on() ? this->target_values_ : this->start_values_;
    light_of(this->state_, this->start_values_, this->from_, true);
    light_of(this->state_, this->target_values_, this->to_, true);
  }

  optional<light::LightColorValues> apply() override {
    float lit[4], colour[4];
    fade::mix(this->from_, this->to_, fade::progress(this->get_progress_(), this->length_), lit);
    const float brightness = curve::split(lit, colour), gamma = this->state_->get_gamma_correct();
    light::LightColorValues values(this->shape_);
    values.set_state(true);
    values.set_brightness(brightness);
    values.set_color_brightness(1.0f);
    values.set_red(curve::number(colour[0], gamma));
    values.set_green(curve::number(colour[1], gamma));
    values.set_blue(curve::number(colour[2], gamma));
    values.set_white(curve::number(colour[3], gamma));
    return values;
  }

 protected:
  light::LightState *state_;
  light::LightColorValues shape_{};
  float from_[4]{};
  float to_[4]{};
};

class HatchNightLight;

// The "Rainbow" switch of the night light (see HatchNightLight::set_rainbow).
class RainbowSwitch final : public switch_::Switch {
 public:
  void set_parent(HatchNightLight *parent) { this->parent_ = parent; }

 protected:
  void write_state(bool state) override;
  HatchNightLight *parent_{nullptr};
};

// The "Light Effect" select of the night light: None, Rainbow, Candle, Ocean, Breathing, With the sound (see
// HatchNightLight::set_effect).
class EffectSelect final : public select::Select {
 public:
  void set_parent(HatchNightLight *parent) { this->parent_ = parent; }

 protected:
  void control(size_t index) override;
  HatchNightLight *parent_{nullptr};
};

// The night light: four PWM channels (red, green, blue, white) as one RGBW light, like ESPHome's `rgbw` platform
// without colour interlock, with the original firmware's brightness curve (light_of) and fades that are even in
// light.
//
// It also plays the original firmware's rainbow itself (rainbow_math.h), so that needs neither Home Assistant nor
// Wi-Fi once it is on. While the rainbow is on, the colour on the LEDs is the rainbow's and the light's own colour
// is not shown; everything else about the light still counts: its brightness (also while that fades, or while an
// effect such as the sound pulse moves it) and whether it is on. The rainbow begins with a fade from whatever is
// showing, and ends, with a short fade to the light's own colour, when it is switched off, when the light is turned
// off, or when the light is given another colour.
//
// Three more moving lights are played the same way (effects_math.h): a candle and the ocean, which bring their own
// colours, and breathing, which is the light's own colour swelling and fading. One plays at a time; each begins and
// ends as the rainbow does, with a one-second blend. The "Rainbow" switch is on while the rainbow is the one playing.
//
// "With the sound" (sound_follow.h) is the light's own colour with its brightness following the sound now leaving
// the speaker, whatever plays it: the level and the depth come from the config (set_sound_level, set_sound_depth).
// Like the others it moves only the LEDs: nothing is published or saved while it plays.
class HatchNightLight final : public light::LightOutput, public Component {
 public:
  void set_red(output::FloatOutput *red) { this->out_[0] = red; }
  void set_green(output::FloatOutput *green) { this->out_[1] = green; }
  void set_blue(output::FloatOutput *blue) { this->out_[2] = blue; }
  void set_white(output::FloatOutput *white) { this->out_[3] = white; }
  void set_rainbow_switch(RainbowSwitch *value) { this->rainbow_switch_ = value; }
  void set_effect_select(EffectSelect *value) { this->effect_select_ = value; }
  // For "With the sound": how loud the sound now leaving the speaker is, 0..1 relative to the last second or two, or
  // below 0 while nothing plays; and how deep the light follows it, 0..1. Read at each render (50 times a second)
  // while that effect plays, on the main loop. Without a level the effect holds the brightness that is set.
  void set_sound_level(std::function<float()> &&level) { this->sound_level_ = std::move(level); }
  void set_sound_depth(std::function<float()> &&depth) { this->sound_depth_ = std::move(depth); }

  light::LightTraits get_traits() override {
    auto traits = light::LightTraits();
    traits.set_supported_color_modes({light::ColorMode::RGB_WHITE});
    return traits;
  }
  void setup_state(light::LightState *state) override { this->state_ = state; }
  std::unique_ptr<light::LightTransformer> create_default_transition() override {
    if (this->state_ == nullptr)
      return light::LightOutput::create_default_transition();
    return std::make_unique<LinearLightTransition>(this->state_);
  }
  void write_state(light::LightState *state) override {
    this->state_ = state;
    this->render_(millis());
  }
  void setup() override {
    if (this->rainbow_switch_ != nullptr)
      this->rainbow_switch_->publish_state(false);
    if (this->effect_select_ != nullptr)
      this->effect_select_->publish_state(static_cast<size_t>(effects::NONE));
  }
  float get_setup_priority() const override { return setup_priority::HARDWARE; }
  void loop() override {
    if (this->state_ == nullptr || (this->effect_ == effects::NONE && !this->blending_))
      return;
    if (this->effect_ != effects::NONE) {
      // Turned off, or given another colour than it had when the rainbow (or another effect) began: it is over.
      const auto &remote = this->state_->remote_values;
      if (!remote.is_on() || !this->same_colour_(remote))
        this->set_effect(effects::NONE);
    }
    const uint32_t now = millis();
    if (static_cast<uint32_t>(now - this->rendered_at_) >= RENDER_MS)
      this->render_(now);
  }

  bool rainbow() const { return this->effect_ == effects::RAINBOW; }
  // The switch: on starts the rainbow (in place of another effect), off ends the rainbow and nothing else.
  void set_rainbow(bool on) {
    if (on)
      this->set_effect(effects::RAINBOW);
    else if (this->effect_ == effects::RAINBOW)
      this->set_effect(effects::NONE);
    else
      this->publish_();
  }
  effects::Kind effect() const { return this->effect_; }
  void set_effect(effects::Kind kind) {
    if (this->state_ == nullptr || kind == this->effect_ || kind >= effects::KIND_COUNT) {
      this->publish_();
      return;
    }
    const uint32_t now = millis();
    if (kind != effects::NONE) {
      // An effect needs the light on: at the brightness it last had.
      if (!this->state_->remote_values.is_on())
        this->state_->turn_on().perform();
      this->colour_at_start_ = this->state_->remote_values;
    }
    if (kind == effects::RAINBOW) {
      // The first step fades from what is showing, taken as a share of each channel's light at the present brightness.
      float from[4];
      for (int i = 0; i < 4; i++) {
        const float full = this->full_(i);
        from[i] = full > 0.0f ? this->shown_[i] / full : 0.0f;
      }
      this->cycle_.start(from, now);
      this->blending_ = false;
    } else {
      // The others, and the light's own colour afterwards, come in over a blend from what is showing.
      for (int i = 0; i < 4; i++)
        this->blend_from_[i] = this->shown_[i];
      this->blend_started_ = now;
      this->blending_ = true;
      if (kind != effects::NONE) {
        colour_of(this->state_, this->colour_at_start_, this->base_);
        this->effect_started_ = now;
        this->seed_ = (now + 1u) * 2654435761u;
        this->follow_.start(now);
      }
    }
    this->effect_ = kind;
    this->publish_();
    this->render_(now);
  }

 protected:
  static constexpr uint32_t RENDER_MS = 20, BLEND_MS = 1000;

  // The light is where it was told to be: no fade is moving its brightness.
  bool at_rest_() const {
    const auto &now = this->state_->current_values, &goal = this->state_->remote_values;
    return now.is_on() == goal.is_on() && now.get_brightness() == goal.get_brightness();
  }
  // The light of a rainbow colour's channel when it is fully on, at the brightness the light has at this moment.
  float full_(int channel) const {
    const auto &now = this->state_->current_values;
    if (!now.is_on())
      return 0.0f;
    const float brightness = this->at_rest_() ? curve::whole_percent(now.get_brightness()) : now.get_brightness();
    return curve::scale(brightness, curve::RAINBOW_FLOORS.of[channel]);
  }
  bool same_colour_(const light::LightColorValues &v) const {
    const auto &a = this->colour_at_start_;
    return v.get_red() == a.get_red() && v.get_green() == a.get_green() && v.get_blue() == a.get_blue() &&
           v.get_white() == a.get_white() && v.get_color_brightness() == a.get_color_brightness();
  }
  void publish_() {
    if (this->rainbow_switch_ != nullptr && this->rainbow_switch_->state != this->rainbow())
      this->rainbow_switch_->publish_state(this->rainbow());
    if (this->effect_select_ != nullptr && this->published_ != this->effect_) {
      this->published_ = this->effect_;
      this->effect_select_->publish_state(static_cast<size_t>(this->effect_));
    }
  }
  // Puts on the LEDs what should show now: the rainbow or another effect at the light's brightness, or the light's
  // own colour, or, for a moment in between, a blend from the one to the other.
  void render_(uint32_t now) {
    float out[4];
    if (this->effect_ == effects::RAINBOW) {
      this->cycle_.at(now, out);
      for (int i = 0; i < 4; i++)
        out[i] *= this->full_(i);
    } else if (this->effect_ != effects::NONE) {
      // The brightness the light has at this moment (also while it fades, or the sound pulse moves it) is the most
      // the effect gives.
      const auto &values = this->state_->current_values;
      const float brightness = !values.is_on() ? 0.0f : this->at_rest_() ? curve::whole_percent(values.get_brightness()) : values.get_brightness();
      effects::Frame frame = effects::at(this->effect_, now - this->effect_started_, this->base_, brightness, this->seed_);
      if (this->effect_ == effects::SOUND) {
        const float level = this->sound_level_ ? this->sound_level_() : -1.0f;
        const float depth = this->sound_depth_ ? this->sound_depth_() : sound::DEPTH_UNKNOWN;
        frame.brightness *= sound::share(this->follow_.step(level, now), depth);
      }
      curve::light(frame.colour, frame.brightness, out);
    } else {
      light_of(this->state_, this->state_->current_values, out, this->at_rest_());
    }
    if (this->blending_) {
      const uint32_t elapsed = now - this->blend_started_;
      if (elapsed >= BLEND_MS) {
        this->blending_ = false;
      } else {
        fade::mix(this->blend_from_, out, static_cast<float>(elapsed) / BLEND_MS, out);
      }
    }
    // To the outputs with the original's arithmetic, so each channel is at the same PWM step as on the original.
    for (int i = 0; i < 4; i++) {
      this->shown_[i] = out[i];
      if (this->out_[i] == nullptr)
        continue;
      const float cap = this->out_[i]->get_max_power();
      this->out_[i]->set_level(curve::level_for_steps(curve::pwm_steps(out[i], cap), cap));
    }
    this->rendered_at_ = now;
  }

  output::FloatOutput *out_[4]{nullptr, nullptr, nullptr, nullptr};
  light::LightState *state_{nullptr};
  RainbowSwitch *rainbow_switch_{nullptr};
  EffectSelect *effect_select_{nullptr};
  rainbow::Cycle cycle_;
  sound::Follow follow_;
  std::function<float()> sound_level_, sound_depth_;
  light::LightColorValues colour_at_start_{};
  effects::Kind effect_{effects::NONE}, published_{effects::NONE};
  bool blending_{false};
  float shown_[4]{}, blend_from_[4]{}, base_[4]{};
  uint32_t rendered_at_{0}, blend_started_{0}, effect_started_{0}, seed_{0};
};

inline void RainbowSwitch::write_state(bool state) {
  if (this->parent_ != nullptr)
    this->parent_->set_rainbow(state);
}

inline void EffectSelect::control(size_t index) {
  if (this->parent_ != nullptr && index < effects::KIND_COUNT)
    this->parent_->set_effect(static_cast<effects::Kind>(index));
}

}  // namespace esphome::hatch_night_light
