#pragma once
#include <cstdint>
#include <string>

// Things that can go wrong in the power component with nothing telling anyone, made visible. Nothing in here
// switches anything: it counts and names.
namespace esphome::hatch_plus_power {

// "Power Owner Fault" is one flag for every cause and never clears. These name the cause: one bit each, kept since
// the start.
enum PowerFault : uint16_t {
  FAULT_ADC_SETUP = 1 << 0,         // the ADC's configuration reported an error
  FAULT_SUPPLY_READ = 1 << 1,       // the supply voltage could not be read at the start
  FAULT_CHIP_START = 1 << 2,        // the power chip's start-up check reported an error (-101: its stored program
                                    // differs from the expected one and reprogramming is refused)
  FAULT_CHIP_MISSING = 1 << 3,      // the power chip did not answer
  FAULT_CHIP_FIRST_WRITE = 1 << 4,  // the first write to the power chip failed
  FAULT_OUTPUTS_SETUP = 1 << 5,     // the light and amplifier enables could not be set up
  FAULT_CHIP_RESET = 1 << 6,        // a reset of the power chip failed
  FAULT_POWER_OFF_WRITE = 1 << 7,   // the write that switches the unit off failed
  FAULT_LOAD_WRITE = 1 << 8,        // a write of the light's enable failed
};
inline constexpr const char *const POWER_FAULT_NAMES[] = {
    "ADC set-up",
    "supply reading at the start",
    "power chip start-up check",
    "power chip not answering",
    "first write to the power chip",
    "light and amplifier enables set-up",
    "power chip reset",
    "power-off write",
    "light enable write",
};
inline std::string power_fault_text(uint16_t causes) {
  std::string text;
  for (unsigned bit = 0; bit < sizeof(POWER_FAULT_NAMES) / sizeof(POWER_FAULT_NAMES[0]); bit++) {
    if (!(causes & (1u << bit))) continue;
    if (!text.empty()) text += "; ";
    text += POWER_FAULT_NAMES[bit];
  }
  return text.empty() ? "none" : text;
}

// The amplifier's enable (an expander output, written and read back) is asked for again on every pass while it does
// not take, and nothing said so: Home Assistant showed "playing" over a silent room. This counts the failed requests
// and calls it a problem once sound has been wanted for GRACE_MS with the enable still off.
struct AmplifierWatch {
  static constexpr uint32_t GRACE_MS = 3000;
  uint32_t failures = 0, since = 0;
  bool waiting = false, problem = false;
  void failed() { failures++; }
  // `wanted`: sound is playing and the speaker runs. `enabled`: the enable reads on. True when `problem` changed.
  bool update(bool wanted, bool enabled, uint32_t now) {
    const bool before = problem;
    if (wanted && !enabled) {
      if (!waiting) {
        waiting = true;
        since = now;
      }
      if (uint32_t(now - since) >= GRACE_MS) problem = true;
    } else {
      waiting = false;
      problem = false;
    }
    return problem != before;
  }
};
}  // namespace esphome::hatch_plus_power
