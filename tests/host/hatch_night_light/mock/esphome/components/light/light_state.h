#pragma once
// A stand-in for ESPHome's light classes: just what the night light component uses, with the same curve (2.8).
#include <cmath>
#include <initializer_list>
#include <memory>
#include <optional>
namespace esphome {
template<typename T> using optional = std::optional<T>;
namespace light {
enum class ColorMode { RGB_WHITE };
class LightTraits {
 public:
  void set_supported_color_modes(std::initializer_list<ColorMode>) {}
};
class LightColorValues {
 public:
  bool is_on() const { return state_ != 0.0f; }
  float get_brightness() const { return brightness_; }
  float get_color_brightness() const { return color_brightness_; }
  float get_red() const { return red_; }
  float get_green() const { return green_; }
  float get_blue() const { return blue_; }
  float get_white() const { return white_; }
  void set_state(bool on) { state_ = on ? 1.0f : 0.0f; }
  void set_brightness(float v) { brightness_ = v; }
  void set_color_brightness(float v) { color_brightness_ = v; }
  void set_red(float v) { red_ = v; }
  void set_green(float v) { green_ = v; }
  void set_blue(float v) { blue_ = v; }
  void set_white(float v) { white_ = v; }
  void set_rgbw(float r, float g, float b, float w) { red_ = r; green_ = g; blue_ = b; white_ = w; }
  // Before the curve, as ESPHome's as_rgbw().
  void as_rgbw(float *r, float *g, float *b, float *w) const {
    const float colour = state_ * brightness_ * color_brightness_;
    *r = colour * red_; *g = colour * green_; *b = colour * blue_; *w = state_ * brightness_ * white_;
  }

 protected:
  float state_{0.0f}, brightness_{1.0f}, color_brightness_{1.0f}, red_{1.0f}, green_{1.0f}, blue_{1.0f}, white_{0.0f};
};
class LightState;
class LightCall {
 public:
  explicit LightCall(LightState *parent) : parent_(parent) {}
  void perform();

 protected:
  LightState *parent_;
};
class LightState {
 public:
  LightColorValues remote_values, current_values;
  int turned_on{0};
  float get_gamma_correct() const { return 2.8f; }
  float gamma_correct_lut(float v) const { return v <= 0.0f ? 0.0f : v >= 1.0f ? 1.0f : std::pow(v, 2.8f); }
  float gamma_uncorrect_lut(float v) const { return v <= 0.0f ? 0.0f : v >= 1.0f ? 1.0f : std::pow(v, 1.0f / 2.8f); }
  void current_values_as_rgbw(float *r, float *g, float *b, float *w) {
    current_values.as_rgbw(r, g, b, w);
    *r = gamma_correct_lut(*r); *g = gamma_correct_lut(*g); *b = gamma_correct_lut(*b); *w = gamma_correct_lut(*w);
  }
  // Turning on sets where the light is going; the test moves current_values itself, as a fade would.
  LightCall turn_on() { return LightCall(this); }
};
inline void LightCall::perform() { parent_->remote_values.set_state(true); parent_->turned_on++; }
}  // namespace light
}  // namespace esphome
