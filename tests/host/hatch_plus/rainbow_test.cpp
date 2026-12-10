// A favourite remembers the night light's rainbow and starts it again, with no Home Assistant in between.
#include "hatch_plus.h"
#include <cassert>
#include <cstring>
using namespace esphome;
using namespace esphome::hatch_plus;
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock, rainbow;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  int light_calls_at_rainbow_on{-1}, rainbow_ons{0}, rainbow_offs{0};
  explicit Rig(bool with_rainbow = true) {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    if (with_rainbow) controller.set_rainbow_switch(&rainbow);
    repeat.on_control = [&](bool value) { player.make_call().set_command(value ? media_player::MEDIA_PLAYER_COMMAND_REPEAT_ONE : media_player::MEDIA_PLAYER_COMMAND_REPEAT_OFF).perform(); };
    stock.on_control = [&](const std::string &value) {
      if(value=="None") { player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); return; }
      player.make_call().set_media_url("hatch-library:///"+value+".wav").perform();
    };
    show_clock.on_control = [&](bool) { display.underlying = "clock"; };
    text.on_control = [&](const std::string &value) { display.underlying = value; };
    rainbow.on_control = [&](bool on) { if (on) { ++rainbow_ons; light_calls_at_rainbow_on = light.calls; } else ++rainbow_offs; };
    controller.setup();
  }
  void drain() { for(int i=0; i<250; ++i) { clock_ms+=20; if(!player.queue.empty()) { player.tick(); if(player.stopping)player.finish_stop(); } controller.loop(); } assert(player.queue.empty()); }
};
int main() {
  preferences = Preferences{};
  {
    Rig r;
    r.stock.state="Ocean"; r.text.state="x"; r.player.volume=0.3f;
    // Slot 1: the rainbow, saved while it plays. The light's own colour (what the rainbow began from) is kept too.
    r.light.remote_values={true,1.0f,0.0f,0.0f,0.0f,0.4f,1.0f};
    r.rainbow.state=true;
    assert(r.controller.store_preset(1,"Rainbow"));
    // Slot 2: a plain colour.
    r.rainbow.state=false;
    r.light.remote_values={true,0.0f,0.0f,1.0f,0.0f,0.8f,1.0f};
    assert(r.controller.store_preset(2,"Blue"));
    // Slot 3: the switch left on with the light off is no rainbow.
    r.rainbow.state=true;
    r.light.remote_values.on=false;
    assert(r.controller.store_preset(3,"Dark"));
    assert(r.rainbow_ons==0 && r.rainbow_offs==0);   // saving does not touch the switch
  }
  {
    // After a restart (a new controller reading the same flash): a tap on slot 1 starts the rainbow.
    Rig r;
    assert(!r.rainbow.state && r.rainbow_ons==0);     // nothing starts by itself
    assert(r.controller.apply_preset(1)); r.drain();
    assert(r.rainbow.state && r.rainbow_ons==1 && r.rainbow_offs==0);
    assert(r.light_calls_at_rainbow_on==1);           // after the light was given its colour, not before
    assert(r.light.remote_values.on && r.light.remote_values.red==1.0f && r.light.remote_values.brightness==0.4f);
    assert(r.player.uri=="hatch-library:///Ocean.wav");
    // The same slot again: the switch is told once more (the light keeps its place in the round, see the
    // night light's own test), and nothing turns it off.
    assert(r.controller.apply_preset(1)); r.drain();
    assert(r.rainbow.state && r.rainbow_offs==0);
    // On to a plain colour: the rainbow ends.
    assert(r.controller.apply_preset(2)); r.drain();
    assert(!r.rainbow.state && r.rainbow_offs==1);
    assert(r.light.remote_values.blue==1.0f && r.light.remote_values.brightness==0.8f);
    // A plain colour while no rainbow plays: the switch is left alone.
    assert(r.controller.apply_preset(2)); r.drain();
    assert(r.rainbow_offs==1);
    // Back through the ring's own next(): the rainbow again.
    assert(r.controller.play(1)); r.drain();
    assert(r.rainbow.state && r.rainbow_ons==3);
    // A slot saved with the light off: off, and no rainbow.
    assert(r.controller.apply_preset(3)); r.drain();
    assert(!r.rainbow.state && !r.light.remote_values.on);
    // Saving over a slot from the Hatch's buttons keeps the rainbow as it is at that moment.
    assert(r.controller.apply_preset(2)); r.drain();
    r.rainbow.state=true;
    assert(r.controller.capture(2));
    r.rainbow.state=false;
    assert(r.controller.apply_preset(2)); r.drain();
    assert(r.rainbow.state);
    r.rainbow.state=false;
    assert(r.controller.capture(2));
    r.rainbow.state=true;
    assert(r.controller.apply_preset(2)); r.drain();
    assert(!r.rainbow.state);
  }
  {
    // A build without the rainbow switch: the same records play as plain favourites, and saving over another slot
    // leaves slot 1's rainbow in the flash for a later build.
    Rig r(false);
    assert(r.controller.apply_preset(1)); r.drain();
    assert(r.light.remote_values.on && r.rainbow_ons==0 && r.rainbow_offs==0);
    assert(r.controller.store_preset(4,"Other"));
  }
  {
    Rig r;
    assert(r.controller.apply_preset(1)); r.drain();
    assert(r.rainbow.state);
    assert(r.controller.apply_preset(4)); r.drain();
    assert(!r.rainbow.state);
  }
  // The byte the rainbow is kept in was a spare: whatever a record holds there, the store stays valid.
  {
    FavoriteStore s{};
    s.favorites[0].used = 1;
    for (int v : {0, 1, 2, 0x80, 0x81, 255}) { s.favorites[0].flags = static_cast<uint8_t>(v); assert(valid_store(s)); }
  }
  return 0;
}
