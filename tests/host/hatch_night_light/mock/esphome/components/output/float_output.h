#pragma once
#include <cmath>
namespace esphome::output {
class FloatOutput {
 public:
  float level{-1.0f};
  float max_power{1.0f};
  int writes{0};
  float get_max_power() const { return max_power; }
  void set_level(float value) { level = value; writes++; }
  // The PWM step an ESPHome ledc output at 12 bits makes of that level.
  long steps() const { return std::lround(level * max_power * 4095.0f); }
};
}  // namespace esphome::output
