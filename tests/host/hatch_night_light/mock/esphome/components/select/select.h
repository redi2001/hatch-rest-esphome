#pragma once
#include <cstddef>
namespace esphome::select {
class Select {
 public:
  virtual ~Select() = default;
  size_t index{0};
  int published{0};
  void publish_state(size_t value) { index = value; published++; }
  // As a call from Home Assistant: the option at this place.
  void choose(size_t value) { this->control(value); }

 protected:
  virtual void control(size_t index) = 0;
};
}  // namespace esphome::select
