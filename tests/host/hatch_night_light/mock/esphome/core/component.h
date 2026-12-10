#pragma once
namespace esphome {
namespace setup_priority { inline constexpr float HARDWARE = 800.0f; }
class Component {
 public:
  virtual ~Component() = default;
  virtual void setup() {}
  virtual void loop() {}
  virtual float get_setup_priority() const { return 0.0f; }
};
}  // namespace esphome
