#pragma once
// A light's colour and brightness as one value. Owns nothing else: it must not know which light it came from, nor
// about ESPHome (the light, its values and its calls are template parameters).

namespace esphome::hatch_plus {
// As the light itself holds them (and as a favourite, the night-light button's record and the restart note store
// them, under the same names).
struct LightSnapshot {
  float red{0}, green{0}, blue{0}, white{0}, brightness{0}, color_brightness{0};
  // Of a light's values (its get_...() readers).
  template<typename Values> static LightSnapshot of(const Values &v) {
    return {v.get_red(), v.get_green(), v.get_blue(), v.get_white(), v.get_brightness(), v.get_color_brightness()};
  }
  // Of a record with these six fields.
  template<typename Record> static LightSnapshot of_record(const Record &r) {
    return {r.red, r.green, r.blue, r.white, r.brightness, r.color_brightness};
  }
  template<typename Record> void to_record(Record &r) const {
    r.red = red; r.green = green; r.blue = blue; r.white = white;
    r.brightness = brightness; r.color_brightness = color_brightness;
  }
  // Onto a light call (which then still needs its state and its transition).
  template<typename Call> void put(Call &call) const {
    call.set_brightness(brightness).set_rgb(red, green, blue).set_white(white).set_color_brightness(color_brightness);
  }
  // To the bit: "the light still holds exactly what it was sent".
  bool operator==(const LightSnapshot &o) const {
    return red == o.red && green == o.green && blue == o.blue && white == o.white && brightness == o.brightness &&
           color_brightness == o.color_brightness;
  }
  bool operator!=(const LightSnapshot &o) const { return !(*this == o); }
};
}  // namespace esphome::hatch_plus
