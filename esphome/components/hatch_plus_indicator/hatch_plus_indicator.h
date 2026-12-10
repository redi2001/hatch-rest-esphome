#pragma once

#include "esphome/core/component.h"
#include "esphome/components/light/light_output.h"
#include "esphome/components/light/light_effect.h"
#include "esphome/components/light/light_state.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/hatch_plus_power/hatch_plus_power.h"
#include "esphome/components/hatch_plus/hatch_plus.h"

namespace esphome::hatch_plus_indicator {

enum Indicator : uint8_t { WIFI = 0, BATTERY = 1, LOCK = 2 };

class HatchPlusIndicator : public light::LightOutput, public Component {
 public:
  void set_power(hatch_plus_power::HatchPlusPower *power) { power_ = power; }
  void set_hatch_plus(hatch_plus::HatchPlus *hatch) { hatch_ = hatch; }
  void set_indicator(uint8_t indicator) { indicator_ = indicator; }
  // Optional: "the Hatch stands upright". The indicators are on its underside; the original firmware lights them
  // only while it is tipped, and so does the automatic status with this set. A colour set by hand is not hidden.
  void set_upright(binary_sensor::BinarySensor *upright) { upright_ = upright; }
  // Optional, for the Wi-Fi indicator: "connected to Home Assistant". The original shows yellow while Wi-Fi is up
  // but its cloud is not reached; with this set, yellow means Wi-Fi without Home Assistant.
  void set_connected(binary_sensor::BinarySensor *connected) { connected_ = connected; }
  // Optional, for the Wi-Fi indicator: "the Wi-Fi is off on purpose" (travel mode). Yellow while it is on: neither
  // joined (green) nor looking for a network it cannot find (red).
  void set_away(binary_sensor::BinarySensor *away) { away_ = away; }
  void setup_state(light::LightState *state) override { state_ = state; }
  void set_start_automatic(bool value) { start_automatic_ = value; }
  void set_automatic_active(bool value) {
    automatic_active_ = value;
    if (value)
      update_automatic_color();
  }
  void update_automatic_color() { automatic_desired_ = automatic_color(); }
  light::LightTraits get_traits() override;
  void write_state(light::LightState *state) override;
  void loop() override;
  void dump_config() override;
  uint8_t automatic_color() const;

  // Gives the light its built-in "Automatic" effect. ESPHome before 2026.11 adds effects from a list; from 2026.11
  // it takes an array that must outlive the light (kept here).
  void attach_automatic(light::LightState *state, light::LightEffect *effect) {
    this->own_effects_[0] = effect;
    add_effects_(state, this->own_effects_, 0);
  }

 protected:
  template<typename S> static auto add_effects_(S *state, light::LightEffect **effects, int)
      -> decltype(state->add_effects(effects, size_t{1}), void()) { state->add_effects(effects, 1); }
  template<typename S> static void add_effects_(S *state, light::LightEffect **effects, long) {
    state->add_effects({effects[0]});
  }
  light::LightEffect *own_effects_[1]{nullptr};
  hatch_plus_power::HatchPlusPower *power_{nullptr};
  hatch_plus::HatchPlus *hatch_{nullptr};
  light::LightState *state_{nullptr};
  binary_sensor::BinarySensor *upright_{nullptr}, *connected_{nullptr}, *away_{nullptr};
  bool start_automatic_{false}, automatic_active_{false};
  uint8_t indicator_{WIFI}, desired_{0}, automatic_desired_{0}, applied_{0};
  bool applied_valid_{false}, attempted_{false};
  uint32_t last_attempt_{0}, last_success_{0};
};

class AutomaticEffect : public light::LightEffect {
 public:
  explicit AutomaticEffect(HatchPlusIndicator *output) : LightEffect("Automatic"), output_(output) {}
  void start() override {
    first_ = true;
    output_->set_automatic_active(true);
  }
  void stop() override { output_->set_automatic_active(false); }
  void apply() override;

 protected:
  HatchPlusIndicator *output_;
  uint32_t last_update_{0};
  bool first_{true};
};

}  // namespace esphome::hatch_plus_indicator
