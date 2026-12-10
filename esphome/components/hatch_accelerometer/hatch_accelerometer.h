#pragma once
#include "esphome/core/component.h"
#include "esphome/components/hatch_expander/hatch_expander.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "da213.h"
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
namespace esphome::hatch_accelerometer {
class HatchAccelerometer : public PollingComponent {
 public:
  void set_expander(hatch_expander::HatchExpander *v) { expander_=v; }
  void set_allow_initialization(bool v) { allow_initialization_=v; }
  void set_acceleration_x(sensor::Sensor *v) { axes_[0]=v; }
  void set_acceleration_y(sensor::Sensor *v) { axes_[1]=v; }
  void set_acceleration_z(sensor::Sensor *v) { axes_[2]=v; }
  void set_tilt_angle(sensor::Sensor *v) { tilt_=v; }
  void set_upright(binary_sensor::BinarySensor *v) { upright_=v; }
  void set_not_upright(binary_sensor::BinarySensor *v) { not_upright_=v; }
  bool valid() const { return valid_; }
  // Which part answered and was set up ("DA213 at 0x27" on most boards, "MSA311 at 0x62" on hardware 8.0.1), "none"
  // until one has. It was only in the start-up log.
  std::string part_text() const {
    if (part_ == nullptr) return "none";
    char text[32];
    snprintf(text, sizeof(text), "%s at 0x%02X", part_->name, part_->address);
    return text;
  }
  bool is_upright() const { return acceleration_.upright(part_ ? part_->up_sign : -1); }
  void update() override;
  void loop() override;
  void dump_config() override;
  // A shake (see ShakeDetector in da213.h). Looked for only while it is switched on and something wants to know:
  // it reads the part several times a second, which nothing else here needs.
  void add_on_shake_callback(std::function<void()> &&callback) { shake_callbacks_.push_back(std::move(callback)); }
  void set_shake_enabled(bool enabled) { shake_enabled_=enabled; shake_=ShakeDetector{}; }
  bool shake_enabled() const { return shake_enabled_; }
  void on_shutdown() override { stopped_=true; invalidate_(); }
 protected:
  void invalidate_();
  hatch_expander::HatchExpander *expander_{nullptr};
  sensor::Sensor *axes_[3]{}, *tilt_{nullptr};
  binary_sensor::BinarySensor *upright_{nullptr}, *not_upright_{nullptr};
  Acceleration acceleration_{};
  const Part *part_{nullptr};
  bool stopped_{false}, allow_initialization_{false}, initialized_{false}, valid_{false};
  // A little slower than the part's own 7.8 readings a second, so the same reading is never taken twice.
  static constexpr uint32_t SHAKE_READ_MS = 140, SHAKE_BACKOFF_MS = 1000;
  std::vector<std::function<void()>> shake_callbacks_;
  ShakeDetector shake_{};
  uint32_t shake_read_at_{0};
  bool shake_enabled_{false};
};
}
