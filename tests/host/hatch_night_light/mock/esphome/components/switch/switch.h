#pragma once
namespace esphome::switch_ {
class Switch {
 public:
  virtual ~Switch() = default;
  bool state{false};
  int published{0};
  void publish_state(bool value) { state = value; published++; }
  void turn_on() { this->write_state(true); }
  void turn_off() { this->write_state(false); }

 protected:
  virtual void write_state(bool state) = 0;
};
}  // namespace esphome::switch_
