#pragma once
#include "esphome/core/automation.h"
#include "hatch_plus_power.h"
namespace esphome::hatch_plus_power {
// `on_before_power_off:` in the configuration.
class BeforePowerOffTrigger : public Trigger<> {
 public:
  explicit BeforePowerOffTrigger(HatchPlusPower *parent) {
    parent->add_before_power_off_callback([this]() { this->trigger(); });
  }
};
}  // namespace esphome::hatch_plus_power
