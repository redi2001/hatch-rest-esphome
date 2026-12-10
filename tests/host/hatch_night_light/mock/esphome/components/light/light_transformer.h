#pragma once
#include "light_state.h"
namespace esphome::light {
class LightTransformer {
 public:
  virtual ~LightTransformer() = default;
  // As ESPHome's: the two ends and the length, then start().
  void setup(const LightColorValues &start_values, const LightColorValues &target_values, uint32_t length) {
    this->start_values_ = start_values; this->target_values_ = target_values; this->length_ = length;
    this->start();
  }
  virtual void start() {}
  virtual optional<LightColorValues> apply() = 0;
  float progress{0.0f};  // the share of the time that has passed; the test sets it

 protected:
  float get_progress_() { return this->progress; }
  LightColorValues start_values_, target_values_;
  uint32_t length_{0};
};
}  // namespace esphome::light
