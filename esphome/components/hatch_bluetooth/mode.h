#pragma once

// Which of its two modes the Hatch starts in. No ESPHome dependencies: tested on the host
// (tests/host/hatch_bluetooth/mode_test.cpp).
//
// Normal mode is the Hatch as it was: Wi-Fi, Home Assistant, no Bluetooth. Bluetooth mode makes it a Bluetooth
// speaker and leaves Wi-Fi off (one radio serves both, and there is not the memory for both stacks plus audio).
// The modes are chosen when the firmware starts, because that is when Bluetooth's memory is either handed back to
// the rest of the firmware or kept for it.
//
// Bluetooth mode is asked for with a note in memory that survives a restart but not a power cut, and the note is
// used up by the start that reads it. So a crash, a restart or a power cut in Bluetooth mode always lands in normal
// mode: on a unit with no way back to an older firmware, Bluetooth can never be what keeps it off the network.

#include <cstdint>

namespace esphome::hatch_bluetooth {

inline constexpr uint32_t MODE_MAGIC = 0x48425431;  // HBT1

struct ModeNote {
  uint32_t magic;
  uint32_t check;
};

enum class Mode : uint8_t { NORMAL, BLUETOOTH };

inline void ask_for_bluetooth(ModeNote &note) {
  note.magic = MODE_MAGIC;
  note.check = ~MODE_MAGIC;
}
inline void forget(ModeNote &note) {
  note.magic = 0;
  note.check = 0;
}
// The mode for this start. Uses the note up, whatever it said. After a power-on the memory holds nothing meant.
inline Mode take(ModeNote &note, bool power_on) {
  const bool asked = !power_on && note.magic == MODE_MAGIC && note.check == ~MODE_MAGIC;
  forget(note);
  return asked ? Mode::BLUETOOTH : Mode::NORMAL;
}

// The sample rate a phone chose, from the 4-bit field of the SBC codec information (0 when it names none).
inline uint32_t sbc_sample_rate(uint8_t samp_freq) {
  if (samp_freq & 0x1) return 48000;
  if (samp_freq & 0x2) return 44100;
  if (samp_freq & 0x4) return 32000;
  if (samp_freq & 0x8) return 16000;
  return 0;
}

// Volume in step with the phone. A phone gives 0-127; the Hatch's volume is 0-1. Both ways round to the nearest
// step, and going there and back comes out where it started.
inline float volume_from_phone(uint8_t steps) { return (steps > 127 ? 127 : steps) / 127.0f; }
inline uint8_t volume_for_phone(float volume) {
  if (!(volume > 0.0f)) return 0;
  if (volume >= 1.0f) return 127;
  return static_cast<uint8_t>(volume * 127.0f + 0.5f);
}

// When to try the last phone again after entering Bluetooth mode: at 2 s, then every 10 s, six times in all. After
// that the Hatch only waits to be found (the phone may simply not be there).
inline constexpr uint32_t RECONNECT_FIRST_MS = 2000, RECONNECT_EVERY_MS = 10000;
inline constexpr uint8_t RECONNECT_TRIES = 6;
inline bool reconnect_due(uint32_t since_start_ms, uint8_t tries_made) {
  if (tries_made >= RECONNECT_TRIES) return false;
  return since_start_ms >= RECONNECT_FIRST_MS + static_cast<uint32_t>(tries_made) * RECONNECT_EVERY_MS;
}
// An address with nothing in it is no phone.
inline bool known_phone(const uint8_t address[6]) {
  uint8_t any = 0, all = 0xff;
  for (int i = 0; i < 6; i++) {
    any |= address[i];
    all &= address[i];
  }
  return any != 0 && all != 0xff;
}

// A track's title for the clock: plain printable characters only (the display has no others), spaces squeezed, at
// most `limit` of them. Returns the length written (without the terminator); `out` needs limit + 1 bytes.
inline int title_for_clock(const uint8_t *text, int length, char *out, int limit) {
  int n = 0;
  bool space = true;  // no leading space
  for (int i = 0; i < length && n < limit; i++) {
    const uint8_t c = text[i];
    if (c == 0) break;
    if (c < 0x20 || c > 0x7e) continue;  // other alphabets, accents and emoji are left out
    if (c == ' ') {
      if (space) continue;
      space = true;
    } else {
      space = false;
    }
    out[n++] = static_cast<char>(c);
  }
  while (n > 0 && out[n - 1] == ' ') n--;
  out[n] = 0;
  return n;
}

// Bluetooth mode can end by itself after a while (0: never), so a test of it always comes back to the network.
inline bool time_is_up(uint32_t now_ms, uint32_t started_ms, uint32_t limit_ms) {
  return limit_ms != 0 && static_cast<uint32_t>(now_ms - started_ms) >= limit_ms;
}

}  // namespace esphome::hatch_bluetooth
