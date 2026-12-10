#pragma once
#include <cmath>
#include <cstdint>
namespace esphome::hatch_accelerometer {
// The stock firmware picks its accelerometer driver by I2C address. Two parts have been seen on Rest+ 2nd gen
// boards; both answer 0x13 at register 0x01 and give X, Y, Z as left-justified little-endian int16 from 0x02.
struct Part {
  uint8_t address;
  bool soft_reset;    // write 0x00 <- 0x24 before the configuration
  uint8_t config[3];  // RANGE, ODR_AXIS, MODE_BW at 0x0F..0x11
  int8_t up_sign;     // sign of Z while the unit sits normally
  const char *name;
};
static constexpr uint8_t PART_ID = 0x13;
static constexpr Part PARTS[] = {
    // Hardware 8.0.2: exact stock645 DA213 reset and configuration. Z is -1 g sitting normally.
    {0x27, true, {0x00, 0x03, 0x06}, -1, "DA213"},
    // Hardware 8.0.1 (one unit, stock 7.1.649, read 2026-11-21): MSA311, a 12-bit part of the same register
    // family. The three bytes are what the stock firmware left in it (normal mode; after a reset the part is
    // suspended). Not a decompiled sequence, so no reset is sent. Z is +1 g sitting normally.
    {0x62, false, {0x00, 0x03, 0x14}, +1, "MSA311"},
};
struct Acceleration {
  int16_t counts[3];
  bool upright(int up_sign = -1) const { return up_sign < 0 ? counts[2] < -0x7ff : counts[2] > 0x7ff; }
  float g(unsigned axis) const { return counts[axis] / 4096.0f; }
  float tilt_degrees(int up_sign = -1) const {
    const float x=counts[0], y=counts[1], z=counts[2];
    const float norm=std::sqrt(x*x+y*y+z*z);
    if (norm==0) return NAN;
    const float cosine=(up_sign < 0 ? -z : z)/norm;
    return std::acos(cosine < -1 ? -1 : cosine > 1 ? 1 : cosine) * (180.0f / 3.14159265358979323846f);
  }
};
// A shake: the Hatch moved hard for about a second. Both parts are set to give a new reading about eight times a
// second (the stock setting, left as it is), so readings are taken a little slower than that and each is compared
// with the one before. A reading is "hard" when the pull on the Hatch is well off the one g it has at rest (lifted
// and thrown about, it is; turned over or tilted, it is not), or when it changed by most of a g since the last
// reading. Most of the last second hard is a shake. One knock, being set down, being carried or tipping over is a
// hard reading or two, not five. After a shake nothing counts for a while, so one shaking is one shake.
// The numbers are a first setting from how the parts work, to be corrected from a real shake's readings.
struct ShakeDetector {
  static constexpr int WINDOW = 8, NEEDED = 5;
  static constexpr int32_t ONE_G = 4096;
  static constexpr int32_t OFF_REST_LOW = ONE_G * 65 / 100, OFF_REST_HIGH = ONE_G * 135 / 100;  // the pull, at rest 1 g
  static constexpr int32_t CHANGE = ONE_G * 90 / 100;                                            // between two readings
  static constexpr uint32_t REST_MS = 3000;   // after a shake
  static constexpr uint32_t GAP_MS = 500;     // readings further apart than this are not compared
  Acceleration last{};
  uint32_t last_at{0}, shaken_at{0};
  uint8_t history{0};
  bool have{false}, shaken{false};
  static bool hard_reading(const Acceleration &before, const Acceleration &now) {
    int64_t pull = 0, change = 0;
    for (int i = 0; i < 3; i++) {
      const int64_t d = static_cast<int64_t>(now.counts[i]) - before.counts[i];
      pull += static_cast<int64_t>(now.counts[i]) * now.counts[i];
      change += d * d;
    }
    return pull <= static_cast<int64_t>(OFF_REST_LOW) * OFF_REST_LOW || pull >= static_cast<int64_t>(OFF_REST_HIGH) * OFF_REST_HIGH ||
           change >= static_cast<int64_t>(CHANGE) * CHANGE;
  }
  int hard() const { return __builtin_popcount(history); }
  // A reading of nothing at all on every axis is not a reading: it is what a bus that returned all ones or all
  // zeros decodes to, and what a part that has lost its set-up gives. (Falling freely gives nearly this too; a
  // Hatch that is falling has other worries.)
  static bool no_reading(const Acceleration &a) { return a.counts[0] == 0 && a.counts[1] == 0 && a.counts[2] == 0; }
  // Whether this reading would count as hard against the last one (so the caller can take it a second time first).
  bool would_be_hard(const Acceleration &reading, uint32_t now) const {
    return have && static_cast<uint32_t>(now - last_at) <= GAP_MS && hard_reading(last, reading);
  }
  // Two readings taken one after the other are the same reading (the part has a new one only every 128 ms): they
  // may differ by a new one arriving in between, not by much more.
  static bool same_reading(const Acceleration &a, const Acceleration &b) {
    for (int i = 0; i < 3; i++) {
      const int d = a.counts[i] - b.counts[i];
      if (d > ONE_G / 4 || d < -ONE_G / 4) return false;
    }
    return true;
  }
  // A read that failed, or was not believed: these readings are not compared, but a shake just had still rests.
  void skip() { have = false; history = 0; }
  // True once for each shake.
  bool feed(const Acceleration &reading, uint32_t now) {
    const bool compare = have && static_cast<uint32_t>(now - last_at) <= GAP_MS;
    const bool is_hard = compare && hard_reading(last, reading);
    if (!compare) history = 0;
    last = reading;
    last_at = now;
    have = true;
    if (shaken && static_cast<uint32_t>(now - shaken_at) < REST_MS) {
      history = 0;
      return false;
    }
    history = static_cast<uint8_t>((history << 1) | (is_hard ? 1 : 0));
    if (hard() < NEEDED) return false;
    shaken = true;
    shaken_at = now;
    history = 0;
    return true;
  }
};
inline Acceleration decode_da213(const uint8_t *raw) {
  Acceleration result{};
  for (unsigned i=0;i<3;i++)
    result.counts[i]=int16_t(uint16_t(raw[2*i]) | uint16_t(raw[2*i+1])<<8) / 4;
  return result;
}
}
