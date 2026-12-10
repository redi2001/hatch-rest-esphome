#pragma once
#include "esphome/core/automation.h"
#include "hatch_accelerometer.h"
namespace esphome::hatch_accelerometer {
// `on_shake:` in the configuration.
class ShakeTrigger : public Trigger<> {
 public:
  explicit ShakeTrigger(HatchAccelerometer *parent) {
    parent->add_on_shake_callback([this]() { this->trigger(); });
  }
};
}  // namespace esphome::hatch_accelerometer
