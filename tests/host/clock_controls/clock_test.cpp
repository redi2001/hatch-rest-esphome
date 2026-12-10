#include "hatch_display.h"
#include "local_settings.h"
#include "esphome/core/hal.h"
#include <cassert>
#include <iostream>
using esphome::clock_ms;
esphome::hatch_display::HatchDisplay clock_display;
struct { bool state{true}; } show_clock;
struct { std::string state; } display_text;
struct { float state{11}; } display_brightness;
struct Time {
  int hour{0}, minute{0}; bool valid{false};
  int day_of_week{2};
  bool is_valid() const { return valid; }
};
struct { Time value; Time now() const { return value; } } ha_time;
struct ClockPolicy {
  esphome::hatch_plus::LocalSettings settings;
  bool visible{true};
  void refresh_local_settings(int day, int minute) {
    visible = esphome::hatch_plus::show_local_clock(settings.clock, day, minute, false);
  }
  bool clock_policy_visible() const { return visible; }
  bool synced{true};   // set since the start (the clock before that is not shown: tested below)
  bool clock_set() const { return synced; }
  int settled{0};      // the timezone is put right before the clock is read
  void settle_clock() { settled++; }
  const auto &local_settings() const { return settings; }
} hatch_controller;
#define id(name) name
#include "config_lambdas.h"
#undef id
using Frame = std::vector<uint8_t>;
void tick() { clock_ms += 100; clock_display.loop(); }
void digits(Frame expected) {
  size_t before = clock_display.frames.size(); tick();
  assert(clock_display.frames.size() == before + 1);
  assert(clock_display.frames.back() == expected);
}
void quiet() {
  size_t before = clock_display.frames.size(); tick();
  assert(clock_display.frames.size() == before);
}
int main() {
  clock_display.setup();
  // Boot blanks before enabling light, and enforces the actual 100 ms frame gap.
  clock_display.loop(); assert(clock_display.frames.empty());
  digits({0x08,0,0,0,0,0});
  clock_ms += 99; clock_display.loop(); assert(clock_display.frames.size() == 1);
  ++clock_ms; clock_display.loop();
  assert(clock_display.frames.back() == Frame({0x18,0xde})); quiet();
  // Until the time is known the clock shows dashes, as the original firmware does; there is no fallback clock.
  update_display(); digits({0x08,0x40,0x40,0x40,0x40,0});
  ha_time.value = {0,0,true}; update_display();
  digits({0x08,0x06,0x5b,0x3f,0x3f,1}); // Midnight -> 12:00.
  ha_time.value = {12,0,true}; update_display();
  digits({0x08,0x06,0x5b,0x3f,0x3f,1}); // Noon -> 12:00.
  ha_time.value = {13,5,true}; update_display();
  digits({0x08,0,0x06,0x3f,0x6d,1}); // 1:05, no leading hour zero.
  ha_time.value.minute = 6; update_display();
  digits({0x08,0,0x06,0x3f,0x7d,1});
  ha_time.value = {23,59,true}; update_display();
  digits({0x08,0x06,0x06,0x6d,0x6f,1});
  // A clock not set since the start (it can read a time from before a restart) is not shown: the last digits stay.
  hatch_controller.synced = false; ha_time.value = {8,29,true}; update_display(); quiet(); hatch_controller.synced = true; ha_time.value = {23,59,true};
  // Invalid time after a valid clock deliberately retains the last digits.
  ha_time.value.valid = false; update_display(); quiet();
  show_clock.state = false; display_text.state = "1234"; update_display();
  digits({0x08,0x06,0x5b,0x4f,0x66,0}); // Text works even without HA time.
  display_text.state = "12.3"; update_display();
  digits({0x08,0,0x06,0xdb,0x4f,0}); // Decimal point and right alignment.
  display_text.state = "12345678"; update_display();
  if constexpr (text_scrolls) {
    digits({0x08,0x06,0x5b,0x4f,0x66,0}); // First four glyphs, then a 2s initial pause.
    const uint32_t first_frame = clock_ms;
    update_display(); quiet(); // Repeated update does not restart the scroller.
    clock_ms = first_frame + 1999; clock_display.loop();
    assert(clock_display.frames.back() == Frame({0x08,0x06,0x5b,0x4f,0x66,0}));
    ++clock_ms; clock_display.loop();
    assert(clock_display.frames.back() == Frame({0x08,0x5b,0x4f,0x66,0x6d,0}));
    clock_ms += 400; digits({0x08,0x4f,0x66,0x6d,0x7d,0});
  } else {
    digits({0x08,0x6d,0x7d,0x07,0x7f,0}); // Static mode keeps its last-four behavior.
  }
  display_text.state.clear(); update_display(); digits({0x08,0,0,0,0,0});
  show_clock.state = true; update_display(); quiet();
  ha_time.value = {7,9,true}; update_display();
  digits({0x08,0,0x07,0x3f,0x6f,1});
  clock_display.show_scrolling_text_once("12345");
  digits({0x08,0x06,0x5b,0x4f,0x66,0});
  ha_time.value = {8,10,true}; update_display(); quiet();
  clock_ms += 1800; digits({0x08,0x5b,0x4f,0x66,0x6d,0});
  ha_time.value.minute = 11; update_display(); quiet();
  clock_ms += 1800; digits({0x08,0,0x7f,0x06,0x06,1});
  quiet();
  hatch_controller.settings.clock_24h = 1;
  ha_time.value = {0,6,true}; update_display();
  digits({0x08,0x3f,0x3f,0x3f,0x7d,1}); // 00:06
  hatch_controller.settings.clock.mode = esphome::hatch_plus::LocalMode::ACTIVE;
  update_display(); digits({0x08,0,0,0,0,0});
  hatch_controller.settings = {};
  // Execute the generated number action for the entire allowed entity range.
  const uint8_t encoded[16] = {0xfe,0x7e,0xbe,0x3e,0xde,0x5e,0x9e,0x1e,
                               0xee,0x6e,0xae,0x2e,0xce,0x4e,0x8e,0x0e};
  if constexpr (brightness_steps) {
    // The clock light's output over its whole range: the original firmware's 21 steps (its setting times 21, cut
    // down), dimmest first; the upper fifteen are the lit levels above. 0 is off.
    const uint8_t steps[21] = {0x88,0x84,0x8c,0x82,0x8a,0x86,0x8e,0x4e,0xce,0x2e,0xae,
                               0x6e,0xee,0x1e,0x9e,0x5e,0xde,0x3e,0xbe,0x7e,0xfe};
    for (int n=0; n<15; ++n) assert(steps[6+n] == encoded[14-n]);
    set_display_brightness(0.0f);
    assert(clock_display.get_brightness() == 15 && clock_display.get_brightness_step() == -1);
    digits({0x18,0x0e});
    for (int step=0; step<=20; ++step) {
      set_display_brightness((step + 0.5f) / 21.0f);
      assert(clock_display.get_brightness_step() == step);
      digits({0x18,steps[step]});
      // The edges of the step: the original's own sum on the 0-65535 setting.
      for (uint32_t setting = 1; setting <= 65535; setting += 257) {
        set_display_brightness(setting / 65535.0f);
        assert(clock_display.get_brightness_step() == static_cast<int>((setting * 21u) >> 16));
      }
      tick();
    }
    // The setting the owner's units had on the original (16383): step 5. The lowest setting is lit, the top is 20.
    set_display_brightness(16383.0f / 65535.0f); assert(clock_display.get_brightness_step() == 5); digits({0x18,0x86});
    set_display_brightness(1.0f / 65535.0f); assert(clock_display.get_brightness_step() == 0); digits({0x18,0x88});
    set_display_brightness(1.0f); assert(clock_display.get_brightness_step() == 20); digits({0x18,0xfe});
    set_display_brightness(7.0f); assert(clock_display.get_brightness_step() == 20); tick();
    display_brightness.state = initial_brightness; boot_brightness();
    assert(clock_display.get_brightness_step() == 5); digits({0x18,0x86});
    clock_display.set_brightness(255);
    assert(clock_display.get_brightness() == 15 && clock_display.get_brightness_step() == -1);
    digits({0x18,0x0e});
    clock_display.set_brightness_step(255); assert(clock_display.get_brightness_step() == 20); digits({0x18,0xfe});
    // Latest-wins queue: one digits frame then one brightness frame, not a burst.
    clock_display.show_time(8,10); clock_display.show_time(9,11);
    set_display_brightness(0.1f); set_display_brightness(1.0f);
    digits({0x08,0,0x6f,0x06,0x06,1}); digits({0x18,0xfe}); quiet();
  } else {
    for (int ui=0; ui<=15; ++ui) {
      set_display_brightness(ui);
      assert(clock_display.get_brightness() == 15-ui);
      digits({0x18,encoded[15-ui]});
    }
    display_brightness.state = 11; boot_brightness();
    assert(clock_display.get_brightness() == 4); digits({0x18,0xde});
    clock_display.set_brightness(255); assert(clock_display.get_brightness() == 15);
    digits({0x18,0x0e});
    // Latest-wins queue: one digits frame then one brightness frame, not a burst.
    clock_display.show_time(8,10); clock_display.show_time(9,11);
    set_display_brightness(1); set_display_brightness(15);
    digits({0x08,0,0x6f,0x06,0x06,1}); digits({0x18,0xfe}); quiet();
  }
  assert(clock_display.flushes == clock_display.frames.size());
  std::cout << "clock: generated lambdas + real UART frames passed\n";
}
