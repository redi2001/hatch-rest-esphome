#pragma once
#include "light_state.h"
#include "light_transformer.h"
namespace esphome::light {
class LightOutput {
 public:
  virtual ~LightOutput() = default;
  virtual LightTraits get_traits() = 0;
  virtual void setup_state(LightState *) {}
  virtual void write_state(LightState *state) = 0;
  virtual std::unique_ptr<LightTransformer> create_default_transition() { return nullptr; }
};
}  // namespace esphome::light
