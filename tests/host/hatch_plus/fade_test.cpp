// Favourites fade like the stock firmware: the light glides, the old sound fades out, the new one fades in.
#include "hatch_plus.h"
#include <cassert>
#include <cmath>
using namespace esphome;
using namespace esphome::hatch_plus;
static const float FLOOR = 0.02f;
static bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  Rig() {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    repeat.on_control = [&](bool value) { player.make_call().set_command(value ? media_player::MEDIA_PLAYER_COMMAND_REPEAT_ONE : media_player::MEDIA_PLAYER_COMMAND_REPEAT_OFF).perform(); };
    stock.on_control = [&](const std::string &value) {
      if (value == "None") { player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); return; }
      player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_REPEAT_ONE).perform();
      player.make_call().set_media_url("hatch-library:///" + value + ".wav").perform();
    };
    controller.setup();
  }
  // Time passes and loop() runs; the player does not move.
  void wait(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { clock_ms += 10; controller.loop(); } }
  // Time passes, the player follows its queue, loop() runs.
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { clock_ms += 10; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  // Two favourites: 0 = a file at 60 %, 1 = the stock sound Ocean at 30 % (a named preset).
  void seed() {
    assert(controller.configure_favorite(0, "hatch-library:///a.wav", true));
    light.remote_values = {true, 1, 0, 0, 0, 0.5f, 1}; player.volume = 0.6f;
    assert(controller.capture(0));
    stock.state = "Ocean"; text.state = "two"; light.remote_values = {true, 0, 0, 1, 0, 0.2f, 1}; player.volume = 0.3f;
    assert(controller.store_preset(1, "Two"));
    stock.state = "None"; player.volume = 0.6f; player.volumes.clear(); light.finish_transition();
  }
  void start0() { assert(controller.play(0)); run(1500); assert(player.playing && player.uri == "hatch-library:///a.wav" && near(player.volume, 0.6f)); player.volumes.clear(); }
};
static bool falling(const std::vector<float> &v) { for (size_t i = 1; i < v.size(); ++i) if (v[i] > v[i-1] + 1e-6f) return false; return true; }
static bool rising(const std::vector<float> &v) { for (size_t i = 1; i < v.size(); ++i) if (v[i] < v[i-1] - 1e-6f) return false; return true; }
int main() {
  { // Nothing playing: the sound is asked for at once, starts quiet, and fades in. The light gets a transition.
    preferences = Preferences{}; clock_ms = 1000;
    Rig r; r.seed();
    r.light.remote_values.on = false; r.light.finish_transition();
    assert(r.controller.play(0));
    assert(r.player.queue.size() == 2 && r.player.queue[1].uri == "hatch-library:///a.wav");
    assert(near(r.player.volume, FLOOR));
    assert(r.light.remote_values.on && r.light.remote_values.red == 1 && !r.light.current_values.on); // gliding, not jumped
    r.run(100); assert(r.player.playing && near(r.player.volume, FLOOR)); // started, still quiet
    r.run(1000); assert(near(r.player.volume, 0.6f));
    assert(rising(r.player.volumes) && r.player.volumes.size() >= 8);
    const auto writes = r.player.volumes.size();
    r.run(2000); assert(r.player.volumes.size() == writes); // the fade is over: nothing more touches the volume
  }
  { // Something playing: it fades out first, only then is the new sound asked for; then that fades in.
    preferences = Preferences{}; clock_ms = 5000;
    Rig r; r.seed(); r.start0();
    r.text.state = "old";
    assert(r.controller.apply_preset(1));
    assert(r.player.queue.empty() && r.stock.state == "None" && near(r.player.volume, 0.6f));
    assert(r.text.state == "two" && r.display.overlays.back() == "Two"); // clock and label do not wait for the sound
    assert(r.controller.current_favorite() == 1);
    r.wait(240);
    assert(r.player.queue.empty() && r.stock.state == "None" && r.player.uri == "hatch-library:///a.wav");
    assert(falling(r.player.volumes) && r.player.volumes.size() >= 5 && r.player.volume < 0.1f && r.player.volume >= FLOOR);
    r.wait(20);
    assert(r.stock.state == "Ocean" && !r.player.queue.empty() && near(r.player.volume, FLOOR));
    r.player.volumes.clear();
    r.run(1500);
    assert(r.player.uri == "hatch-library:///Ocean.wav" && r.player.playing && near(r.player.volume, 0.3f) && rising(r.player.volumes));
  }
  { // A second favourite during the fade-out replaces the first: the first one's sound is never started.
    preferences = Preferences{}; clock_ms = 9000;
    Rig r; r.seed(); r.start0();
    assert(r.controller.configure_favorite(2, "hatch-library:///never.wav", true)); r.player.volume = 0.6f; assert(r.controller.capture(2));
    const int starts = r.player.starts;
    assert(r.controller.play(2)); r.wait(100);
    const float level = r.player.volume; assert(level < 0.6f && level > FLOOR);
    assert(r.controller.apply_preset(1)); r.player.volumes.clear(); r.run(2500);
    assert(r.player.starts == starts + 1 && r.player.uri == "hatch-library:///Ocean.wav" && near(r.player.volume, 0.3f));
    for (float v : r.player.volumes) assert(v <= level + 1e-6f); // no jump back up on the way
    assert(r.controller.current_favorite() == 1);
  }
  { // stop(): the light goes off, the sound fades out and stops, and the volume ends where it was.
    preferences = Preferences{}; clock_ms = 20000;
    Rig r; r.seed(); r.start0();
    r.controller.stop();
    assert(!r.light.remote_values.on && r.player.queue.empty());
    r.wait(240); assert(r.player.queue.empty() && r.player.playing && falling(r.player.volumes));
    r.run(1500); assert(!r.player.playing && near(r.player.volume, 0.6f));
    // With nothing playing, stop() is immediate and does not touch the volume.
    r.player.volumes.clear(); r.controller.stop();
    assert(r.player.queue.size() == 1); r.run(1500); assert(r.player.volumes.empty() && !r.player.playing);
    // stop() during a fade-in ends at the volume that fade was heading to.
    assert(r.controller.apply_preset(1)); r.run(350); r.controller.stop(); r.run(2000);
    assert(!r.player.playing && near(r.player.volume, 0.3f));
  }
  { // Saving during a fade records where the fade is heading, and finishes the pending sound change.
    preferences = Preferences{}; clock_ms = 30000;
    Rig r; r.seed(); r.start0();
    assert(r.controller.apply_preset(1)); r.wait(100);
    assert(r.stock.state == "None" && r.player.volume < 0.6f);
    assert(r.controller.store_preset(5, "five"));
    assert(r.stock.state == "Ocean" && near(r.player.volume, 0.3f));
    Rig again; assert(again.controller.apply_preset(5)); again.run(1500);
    assert(again.stock.state == "Ocean" && near(again.player.volume, 0.3f));
  }
  { // Muted: the old sound is not ramped (that would unmute it); a favourite switches at once, stop() leaves the mute alone.
    preferences = Preferences{}; clock_ms = 35000;
    Rig r; r.seed(); r.start0();
    r.player.muted = true;
    r.controller.stop();
    assert(r.player.queue.size() == 1 && r.player.volumes.empty()); r.run(1500);
    assert(!r.player.playing && r.player.muted && r.player.volumes.empty() && near(r.player.volume, 0.6f));
    r.player.muted = false; r.start0(); r.player.muted = true;
    assert(r.controller.apply_preset(1));
    assert(r.stock.state == "Ocean" && r.player.volumes.size() == 1 && near(r.player.volumes[0], FLOOR)); // no ramp of the old sound
    r.run(1500); assert(r.player.uri == "hatch-library:///Ocean.wav" && near(r.player.volume, 0.3f) && !r.player.muted);
  }
  { // A tap does not wait for flash. The label and the light come first, in the same call; the selection is written
    // once, two seconds after the last change. A file favourite shows its place on the ring (1, 2, 3 ...).
    preferences = Preferences{}; clock_ms = 37000;
    Rig r; r.seed(); r.start0(); r.run(3000);
    const int saves = preferences.saves, light = r.light.calls; const auto shown = r.display.overlays.size();
    assert(r.controller.next());
    assert(preferences.saves == saves && r.light.calls == light + 1);
    assert(r.display.overlays.size() == shown + 1 && r.display.overlays.back() == "Two" && r.controller.current_favorite() == 1);
    r.wait(100); assert(r.controller.next());
    assert(r.display.overlays.back() == "1" && r.controller.current_favorite() == 0 && preferences.saves == saves);
    // Back at the favourite that is already stored as the selected one: nothing to write.
    r.run(2200); assert(preferences.saves == saves);
    // Another one: its number is written once, two seconds after the tap, into the selection's own small record.
    // The favourites record (some 5 KB, a tenth of a second of flash writing) is not written for it.
    const auto favourites_on_disk = preferences.disk.at(STORAGE_KEY);
    assert(r.controller.next() && r.controller.current_favorite() == 1);
    r.run(1900); assert(preferences.saves == saves);
    r.run(300); assert(preferences.saves == saves + 1);
    r.run(5000); assert(preferences.saves == saves + 1);
    assert(preferences.disk.at(STORAGE_KEY) == favourites_on_disk && preferences.disk.at(SELECTION_STORAGE_KEY).size() == sizeof(SelectionRecord));
    Rig reboot; assert(reboot.controller.current_favorite() == 1);
  }
  { // The ring: a tap acts the moment the finger lifts, with no wait for a possible second tap, and a quick second
    // tap is the next favourite. The old sound is gone a quarter of a second after the last tap.
    preferences = Preferences{}; clock_ms = 38000;
    Rig r; r.seed(); r.start0(); r.controller.add_button("touch", "next", "stop");
    const auto shown = r.display.overlays.size(); const int starts = r.player.starts;
    r.controller.button_event("touch", true); clock_ms += 60; r.controller.button_event("touch", false);
    assert(r.controller.current_favorite() == 1 && r.display.overlays.size() == shown + 1); // no loop() ran in between
    r.wait(150);
    r.controller.button_event("touch", true); clock_ms += 60; r.controller.button_event("touch", false);
    assert(r.controller.current_favorite() == 0 && r.display.overlays.back() == "1");
    assert(r.stock.state == "None" && r.player.queue.empty()); // the favourite skipped over never started
    r.wait(260); assert(!r.player.queue.empty());
    r.run(1500); assert(r.player.starts == starts + 1 && r.player.uri == "hatch-library:///a.wav" && near(r.player.volume, 0.6f));
  }
  { // A volume button during a fade acts on the level the fade was heading to.
    preferences = Preferences{}; clock_ms = 40000;
    Rig r; r.seed(); r.start0();
    r.controller.add_button("up", "volume_up", "none");
    assert(r.controller.apply_preset(1)); r.wait(100);
    r.controller.button_event("up", true); clock_ms += 10; r.controller.button_event("up", false);
    assert(near(r.player.volume, 0.35f) && r.stock.state == "Ocean");
    r.run(1500); assert(near(r.player.volume, 0.35f));
  }
  { // The toddler lock stops the buttons, not a fade (Home Assistant can apply a favourite on a locked Hatch).
    preferences = Preferences{}; clock_ms = 50000;
    Rig r; r.seed(); r.start0();
    r.controller.set_child_lock(true);
    assert(r.controller.apply_preset(1)); r.run(1500);
    assert(r.player.uri == "hatch-library:///Ocean.wav" && near(r.player.volume, 0.3f));
  }
  { // The millisecond clock wrapping mid-fade changes nothing.
    preferences = Preferences{}; clock_ms = UINT32_MAX - 150;
    Rig r; r.seed(); r.start0();
    clock_ms = UINT32_MAX - 150;
    assert(r.controller.apply_preset(1)); r.run(1500);
    assert(r.player.uri == "hatch-library:///Ocean.wav" && near(r.player.volume, 0.3f));
  }
  { // If the new sound never starts, the volume is still restored (after a few seconds), not left near zero.
    preferences = Preferences{}; clock_ms = 60000;
    Rig r; r.seed();
    assert(r.controller.play(0)); r.wait(2900); assert(near(r.player.volume, FLOOR));
    r.wait(700); assert(near(r.player.volume, 0.6f));
  }
  { // A favourite saved at volume 0 stays silent, and one with no sound stops the old sound and restores its volume.
    preferences = Preferences{}; clock_ms = 70000;
    Rig r; r.seed(); r.start0();
    r.player.volume = 0; r.stock.state = "Ocean"; assert(r.controller.store_preset(3, "mute")); r.stock.state = "None";
    r.player.volume = 0.6f; r.player.volumes.clear();
    assert(r.controller.apply_preset(3)); r.run(2000);
    assert(r.player.volume == 0 && r.player.uri == "hatch-library:///Ocean.wav");
    assert(r.controller.configure_favorite(4, "", false)); r.player.volume = 0.45f; assert(r.controller.capture(4));
    r.player.volume = 0.6f; assert(r.controller.play(4)); r.run(2000);
    assert(!r.player.playing && near(r.player.volume, 0.45f));
  }
  return 0;
}
