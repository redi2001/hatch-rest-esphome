// Favourites saved before the night light took the original firmware's brightness scale are converted once, when
// they are loaded: each keeps the light it had.
#include "hatch_plus.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <memory>
using namespace esphome;
using namespace esphome::hatch_plus;
static bool near(float a, float b) { return std::fabs(a - b) < 0.0005f; }
static const float U = 1.0f / 65535.0f;
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock, rainbow;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  Rig() {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display); controller.set_rainbow_switch(&rainbow);
    stock.on_control = [&](const std::string &value) {
      if (value == "None") { player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); return; }
      player.make_call().set_media_url("hatch-library:///" + value + ".wav").perform();
    };
    controller.setup();
  }
  void drain() { for (int i = 0; i < 250; ++i) { clock_ms += 20; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } assert(player.queue.empty()); }
};
int main() {
  // ---- the arithmetic ----
  // The light of old^2.8, as the brightness that gives it with the original's floor and square.
  assert(near(to_stock_brightness(0.15f, 203 * U), 0.04f) && near(to_stock_brightness(0.16f, 203 * U), 0.05f));
  assert(near(to_stock_brightness(0.52f, 203 * U), 0.40f) && near(to_stock_brightness(0.73f, 203 * U), 0.64f));
  assert(near(to_stock_brightness(1.0f, 405 * U), 1.0f) && near(to_stock_brightness(7.0f, 203 * U), 1.0f));
  assert(to_stock_brightness(0.0f, 203 * U) == 0.0f && to_stock_brightness(-1.0f, 203 * U) == 0.0f);
  assert(near(to_stock_brightness(0.05f, 203 * U), 0.01f) && near(to_stock_brightness(0.001f, 405 * U), 0.01f));   // under the floor: the lowest setting
  // What it gives is the light it had (to within the rounding to a whole percent).
  for (float old : {0.2f, 0.3f, 0.45f, 0.6f, 0.8f, 0.95f}) {
    const float b = to_stock_brightness(old, 238 * U), light = 238 * U + (1 - 238 * U) * b * b;
    assert(std::fabs(light - std::pow(old, 2.8f)) < 0.012f);
  }
  // The floor is the one of the colour's brightest channel, in the column for the channels it uses.
  assert(near(stock_floor(1, 0, 0, 0), 203 * U) && near(stock_floor(0, 1, 0, 0), 203 * U) && near(stock_floor(0, 0, 1, 0), 405 * U));
  assert(near(stock_floor(0, 0, 0, 1), 355 * U) && near(stock_floor(1, 0.93f, 0, 0), 203 * U) && near(stock_floor(0.5f, 1, 0, 0), 238 * U));
  assert(near(stock_floor(0, 0.9f, 1, 0), 405 * U) && near(stock_floor(1, 0, 0.7f, 0), 333 * U) && near(stock_floor(0, 1, 0.2f, 0), 273 * U));
  assert(near(stock_floor(0, 0, 0, 0), 203 * U));

  // ---- a store as the earlier builds wrote it ----
  preferences = Preferences{};
  {
    auto s = std::make_unique<FavoriteStore>();
    auto put = [&](int i, float r, float g, float b, float brightness, uint8_t flags) {
      auto &f = s->favorites[i];
      f.used = 1; f.snapshot = 1; f.light_on = 1; f.red = r; f.green = g; f.blue = b; f.white = 0; f.brightness = brightness;
      f.color_brightness = 1; f.volume = 0.3f; f.flags = flags; std::strcpy(f.stock_sound, "None"); std::strcpy(f.name, "x");
    };
    put(0, 1, 0, 0, 0.73f, 0);        // red at 73 %
    put(1, 1, 0, 0, 0.16f, 1);        // red at 16 % with the rainbow (the first rainbow build's flag)
    put(2, 1, 0.93f, 0, 1.0f, 0);     // yellow at full
    put(8, 1, 0, 0, 0.15f, 0);        // the bedtime schedule's slot
    put(9, 0, 1, 0, 0.52f, 0);        // the wake-up schedule's slot
    s->favorites[5].brightness = 0.5f;   // an empty slot is left as it is
    s->selected = 9;
    auto pref = global_preferences->make_preference<FavoriteStore>(STORAGE_KEY);
    assert(pref.save(s.get()) && global_preferences->sync());
  }
  {
    Rig r;
    r.light.remote_values.brightness = 0.2f;   // what the light itself remembered, on the old scale
    const int saves = preferences.saves;
    r.controller.loop();
    assert(preferences.saves == saves + 2);                        // written back at once (with the selection's own record, which is new)
    assert(r.light.calls == 1 && near(r.light.remote_values.brightness, 0.09f) && !r.light.remote_values.on);
    r.controller.loop(); r.controller.loop();
    assert(preferences.saves == saves + 2 && r.light.calls == 1);  // once
    assert(r.controller.current_favorite() == 9);
    assert(r.controller.apply_preset(8)); r.drain();
    assert(near(r.light.remote_values.brightness, 0.04f) && r.light.remote_values.red == 1.0f && !r.rainbow.state);
    assert(r.controller.apply_preset(9)); r.drain();
    assert(near(r.light.remote_values.brightness, 0.40f) && r.light.remote_values.green == 1.0f);
    assert(r.controller.apply_preset(0)); r.drain();
    assert(near(r.light.remote_values.brightness, 0.64f));
    assert(r.controller.apply_preset(2)); r.drain();
    assert(near(r.light.remote_values.brightness, 1.0f));
    assert(r.controller.apply_preset(1)); r.drain();
    assert(near(r.light.remote_values.brightness, 0.05f) && r.rainbow.state);   // and it is still the rainbow
    assert(!r.controller.apply_preset(5));                                      // the empty slot stayed empty
  }
  {
    // The next start: nothing is converted a second time, and the light's brightness is left alone.
    Rig r;
    r.light.remote_values.brightness = 0.2f;
    const int saves = preferences.saves;
    r.controller.loop(); r.controller.loop();
    assert(preferences.saves == saves && r.light.calls == 0 && near(r.light.remote_values.brightness, 0.2f));
    assert(r.controller.apply_preset(8)); r.drain();
    assert(near(r.light.remote_values.brightness, 0.04f));
    // A favourite saved now holds the brightness as it is.
    r.stock.state = "None"; r.text.state = "x";
    r.light.remote_values = {true, 0, 0, 1, 0, 0.3f, 1};
    assert(r.controller.store_preset(4, "Blue"));
    assert(r.controller.configure_favorite(6, "hatch-library:///a.wav", true));
  }
  {
    Rig r;
    r.controller.loop();
    assert(r.light.calls == 0);
    assert(r.controller.apply_preset(4)); r.drain();
    assert(near(r.light.remote_values.brightness, 0.3f) && r.light.remote_values.blue == 1.0f);
  }
  return 0;
}
