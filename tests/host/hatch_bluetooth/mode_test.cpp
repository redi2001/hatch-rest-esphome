// Which mode the Hatch starts in (components/hatch_bluetooth/mode.h): Bluetooth only when it was asked for just
// before a restart, and only for that one start.
#include "mode.h"
#include <cassert>
#include <cstring>
#include <initializer_list>
#include <string>
using namespace esphome::hatch_bluetooth;
int main() {
  {  // Nothing asked: normal, after a restart and after a power-on.
    ModeNote n{0, 0};
    assert(take(n, false) == Mode::NORMAL && take(n, true) == Mode::NORMAL);
  }
  {  // Asked, then a restart: Bluetooth, once. The start after that is normal again, whatever ended the first.
    ModeNote n{0, 0};
    ask_for_bluetooth(n);
    assert(take(n, false) == Mode::BLUETOOTH);
    assert(n.magic == 0 && n.check == 0);
    assert(take(n, false) == Mode::NORMAL);
  }
  {  // Asked, then the power went: normal (the memory means nothing after a power-on), and the note is gone.
    ModeNote n{0, 0};
    ask_for_bluetooth(n);
    assert(take(n, true) == Mode::NORMAL && n.magic == 0);
    assert(take(n, false) == Mode::NORMAL);
  }
  {  // Whatever happens to be in that memory is not a request: both words must be right.
    for (ModeNote n : {ModeNote{MODE_MAGIC, 0}, ModeNote{0, ~MODE_MAGIC}, ModeNote{0xffffffff, 0xffffffff}, ModeNote{MODE_MAGIC, MODE_MAGIC},
                       ModeNote{0x12345678, ~0x12345678u}, ModeNote{~MODE_MAGIC, MODE_MAGIC}}) {
      assert(take(n, false) == Mode::NORMAL);
      assert(n.magic == 0 && n.check == 0);  // and it is wiped either way
    }
  }
  {  // Asked and then taken back (the button pressed in Bluetooth mode): normal.
    ModeNote n{0, 0};
    ask_for_bluetooth(n); forget(n);
    assert(take(n, false) == Mode::NORMAL);
  }
  // The sample rate a phone picked, from the codec's 4-bit field.
  assert(sbc_sample_rate(0x1) == 48000 && sbc_sample_rate(0x2) == 44100 && sbc_sample_rate(0x4) == 32000 && sbc_sample_rate(0x8) == 16000);
  assert(sbc_sample_rate(0) == 0 && sbc_sample_rate(0x3) == 48000);
  // Volume in step with the phone: its 0-127 and the Hatch's 0-1, there and back.
  assert(volume_for_phone(0.0f) == 0 && volume_for_phone(1.0f) == 127 && volume_for_phone(2.0f) == 127 && volume_for_phone(-1.0f) == 0);
  assert(volume_from_phone(0) == 0.0f && volume_from_phone(127) == 1.0f && volume_from_phone(200) == 1.0f);
  for (int steps = 0; steps <= 127; steps++) assert(volume_for_phone(volume_from_phone(static_cast<uint8_t>(steps))) == steps);
  for (int pct = 0; pct <= 100; pct++) {  // a Hatch volume in whole percent comes back within half a phone step
    const float v = pct / 100.0f, back = volume_from_phone(volume_for_phone(v));
    assert(back > v - 0.004f && back < v + 0.004f);
  }
  // Going back to the last phone: at 2 s, then every 10 s, six tries, then no more.
  assert(!reconnect_due(1999, 0) && reconnect_due(2000, 0) && !reconnect_due(2000, 1) && !reconnect_due(11999, 1) && reconnect_due(12000, 1));
  assert(reconnect_due(52000, 5) && !reconnect_due(3600000, 6) && !reconnect_due(3600000, 200));
  {
    const uint8_t none[6] = {0, 0, 0, 0, 0, 0}, blank[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff}, phone[6] = {0x3c, 0x22, 0xfb, 0x01, 0x02, 0x03};
    assert(!known_phone(none) && !known_phone(blank) && known_phone(phone));
  }
  // A title for the clock: printable characters only, spaces squeezed and trimmed, cut at the limit.
  {
    char out[49];
    const auto title = [&out](const char *text, int limit = 48) {
      const int n = title_for_clock(reinterpret_cast<const uint8_t *>(text), static_cast<int>(std::strlen(text)), out, limit);
      assert(n == static_cast<int>(std::strlen(out)));
      return std::string(out);
    };
    assert(title("Twinkle Twinkle") == "Twinkle Twinkle");
    assert(title("  Row,   row  your boat  ") == "Row, row your boat");
    assert(title("Caf\xc3\xa9 \xf0\x9f\x8e\xb5 song") == "Caf song");          // accents and emoji are left out
    assert(title("\xe6\x97\xa5\xe6\x9c\xac") == "");                          // nothing printable: nothing shown
    assert(title("abcdefghij", 4) == "abcd" && title("ab  cd", 3) == "ab" && title("") == "");
    const uint8_t raw[] = {'O', 'k', 0, 'x'};                                       // stops at a terminator inside the length
    assert(title_for_clock(raw, 4, out, 48) == 2 && std::string(out) == "Ok");
  }
  // Bluetooth mode's own time limit: none at 0, otherwise after that long, across the millisecond counter's wrap.
  assert(!time_is_up(5000000, 0, 0));
  assert(!time_is_up(1000 + 1799999, 1000, 1800000) && time_is_up(1000 + 1800000, 1000, 1800000));
  assert(!time_is_up(100, 0xfffffff0u, 1000) && time_is_up(1000, 0xfffffff0u, 1000));
  return 0;
}
