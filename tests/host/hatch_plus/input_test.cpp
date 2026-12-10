// Input (input.h) with a pretend Hatch: built from input.cpp alone. Taps, double and triple taps, holds; a hold that
// turns everything off before the finger lifts; buttons that repeat; the original's counted taps on the top and its
// 1 % ramps; the lock; a button down too long; the holds that save and delete a favourite. Run at three uptimes.
#include "input.h"
#include <cassert>
#include <cstdio>
#include <memory>
#include <utility>
#include <vector>
using namespace esphome::hatch_plus;

#ifndef HATCH_TEST_CLOCK_BASE
#define HATCH_TEST_CLOCK_BASE 0u
#endif

struct Host : InputHost {
  uint32_t now{HATCH_TEST_CLOCK_BASE};
  bool on{false}, snoozed{false}, scenes{false}, plan_takes{false}, play_ok{true}, command_ok{true}, erase_ok{true}, save_ok{true};
  const char *who{nullptr};
  const Input *input{nullptr};
  int hands{0}, plan_taps{0}, clears{0}, ring{-1};
  std::vector<std::string> commands, shown, overlays, gestures, by;   // by: who each command or start was by
  std::vector<std::pair<std::string, int>> steps;
  std::vector<int> played, erased, saved;
  std::vector<bool> from_taps;
  uint32_t input_now_ms() const override { return now; }
  bool input_anything_on() const override { return on; }
  bool input_alarm_snoozed() const override { return snoozed; }
  bool input_scenes_ready() const override { return scenes; }
  std::string input_label(int slot) const override { return "#" + std::to_string(slot + 1); }
  const char *input_by(const char *w) override { const char *before = who; who = w; return before; }
  void input_by_hand() override { ++hands; }
  bool input_plan_tap() override { ++plan_taps; return plan_takes; }
  bool input_play(int slot) override {
    played.push_back(slot); by.push_back(who ? who : ""); from_taps.push_back(input->starting_from_taps());
    return play_ok;
  }
  bool input_command(const std::string &action) override { commands.push_back(action); by.push_back(who ? who : ""); return command_ok; }
  void input_step(const std::string &action, int count) override { steps.emplace_back(action, count); }
  void input_gesture(const std::string &button, const std::string &gesture) override { gestures.push_back(button + ":" + gesture); }
  void input_show(const std::string &text) override { shown.push_back(text); }
  void input_overlay(const std::string &text) override { overlays.push_back(text); }
  void input_clear_overlay() override { ++clears; }
  bool input_erase(int slot) override { erased.push_back(slot); return erase_ok; }
  bool input_save_scene(int slot) override { saved.push_back(slot); return save_ok; }
  void input_set_ring_count(int count) override { ring = count; }
};
// The stores live on the heap: a favourite is half a kilobyte.
struct Rig {
  std::unique_ptr<FavoriteStore> store{std::make_unique<FavoriteStore>()};
  std::unique_ptr<ScheduleBook> book{std::make_unique<ScheduleBook>()};
  Host h;
  Input in{h, *store, *book};
  Rig() { h.input = &in; }
  void use(std::initializer_list<int> slots) { for (int s : slots) store->favorites[s].used = 1; }
  void pass(uint32_t ms, uint32_t step = 10) { for (uint32_t t = 0; t < ms; t += step) { h.now += step; in.taps_loop(); in.buttons_loop(); } }
  void press(const char *name, uint32_t held_ms) { in.button_event(name, true); pass(held_ms); in.button_event(name, false); }
  int steps_total() const { int n = 0; for (const auto &s : h.steps) n += s.second; return n; }
};

int main() {
  {  // Where a favourite saved from the buttons goes.
    const auto store = std::make_unique<FavoriteStore>();
    assert(free_scene_slot(*store, 0) == 0 && free_scene_slot(*store, 3) == 0);
    store->favorites[0].used = store->favorites[1].used = store->favorites[2].used = 1;
    assert(free_scene_slot(*store, 0) == 3);
    assert(free_scene_slot(*store, 3) == 3);   // right after the ring, which then grows
    assert(free_scene_slot(*store, 2) == -1);  // the ring and the place after it are taken: never a schedule's slot
    store->favorites[1].used = 0;
    assert(free_scene_slot(*store, 3) == 1);
    for (auto &f : store->favorites) f.used = 1;
    assert(free_scene_slot(*store, 0) == -1 && free_scene_slot(*store, static_cast<int>(FAVORITE_COUNT)) == -1);
  }
  {  // Taps. Stepping acts at the release; another action waits to see whether a second tap follows.
    Rig r;
    r.in.add_button("top", "next", "stop");
    r.in.add_button("side", "play", "save");
    r.in.button_event("nobody", true);
    r.in.button_event("top", false);  // a release without a press is nothing
    assert(r.h.hands == 0 && r.h.commands.empty());
    r.press("top", 100);
    assert(r.h.commands == std::vector<std::string>{"next"} && r.h.gestures == std::vector<std::string>{"top:tap"});
    assert(r.h.hands == 1 && r.h.plan_taps == 1 && r.h.by.back() == std::string("a button") && r.h.who == nullptr);
    r.press("side", 100);
    assert(r.h.commands.size() == 1);  // not yet: a second tap may follow
    r.pass(340);
    assert(r.h.commands.size() == 1);
    r.pass(20);
    assert(r.h.commands.back() == "play" && r.h.gestures.back() == "side:tap");
    // Two and three taps are gestures of their own and do nothing by themselves.
    r.press("side", 50); r.pass(100); r.press("side", 50); r.pass(400);
    assert(r.h.commands.size() == 2 && r.h.gestures.back() == "side:double");
    r.press("side", 50); r.pass(100); r.press("side", 50); r.pass(100); r.press("side", 50);
    assert(r.h.commands.size() == 2 && r.h.gestures.back() == "side:triple");  // the third does not wait
    // A hold acts at the release; a tap before it is its own gesture.
    r.press("side", 50); r.pass(100);
    r.press("side", 900);
    assert(r.h.commands.size() == 4 && r.h.commands[2] == "play" && r.h.commands[3] == "save");
    assert(r.h.gestures[r.h.gestures.size() - 2] == "side:tap" && r.h.gestures.back() == "side:hold");
    // Everything off does not wait for the finger to lift, and happens once.
    r.in.button_event("top", true);
    r.pass(790);
    assert(r.h.commands.size() == 4);
    r.pass(20);
    assert(r.h.commands.back() == "stop" && r.h.commands.size() == 5);
    r.pass(3000);
    assert(r.h.commands.size() == 5);
    const size_t gestures = r.h.gestures.size();
    r.in.button_event("top", false);
    assert(r.h.commands.size() == 5 && r.h.gestures.size() == gestures + 1 && r.h.gestures.back() == "top:hold");
    // A command that fails changes nothing here.
    r.h.command_ok = false;
    r.press("top", 100);
    assert(r.h.commands.back() == "next");
  }
  {  // The plan that runs takes the tap; a snoozed alarm stays snoozed.
    Rig r;
    r.in.add_button("top", "next", "stop");
    r.h.plan_takes = true;
    r.press("top", 100);
    assert(r.h.commands.empty() && r.h.shown.empty() && r.h.gestures.back() == "top:tap");
    r.h.plan_takes = false;
    r.h.snoozed = true;
    r.press("top", 100);
    assert(r.h.commands.empty() && r.h.shown == std::vector<std::string>{"Snoo"});
    // Holding the top is still everything off.
    r.press("top", 900);
    assert(r.h.commands == std::vector<std::string>{"stop"});
  }
  {  // A volume button that is held repeats: after a hold's time, then every 150 ms, one step a pass at most.
    Rig r;
    r.in.add_button("up", "volume_up", "none");
    r.press("up", 100);
    assert(r.h.commands.size() == 1 && r.h.gestures.back() == "up:tap");  // a tap acts at once
    r.in.button_event("up", true);
    r.pass(790);
    assert(r.h.commands.size() == 1);
    r.pass(10);
    assert(r.h.commands.size() == 2);
    r.pass(140);
    assert(r.h.commands.size() == 2);
    r.pass(10);
    assert(r.h.commands.size() == 3);
    r.h.now += 5000; r.in.buttons_loop();   // a stalled loop makes one step, not thirty
    assert(r.h.commands.size() == 4);
    r.in.button_event("up", false);
    assert(r.h.commands.size() == 4 && r.h.gestures.back() == "up:hold");
    // With a delay of its own it starts to repeat after that.
    r.in.set_repeat_delay_ms(300);
    r.in.button_event("up", true);
    r.pass(290);
    assert(r.h.commands.size() == 4);
    r.pass(10);
    assert(r.h.commands.size() == 5);
    r.in.button_event("up", false);
    assert(r.h.gestures.back() == "up:hold");  // short of a hold, but it repeated
  }
  {  // The original's taps on the top: counted, shown, and started a moment after the last.
    Rig r;
    r.use({0, 1, 2, 5});
    r.book->ring_count = 3;
    r.in.set_stock(true);
    r.in.add_button("top", "next", "stop");
    r.press("top", 50);
    assert(r.h.shown == std::vector<std::string>{"#1"} && r.in.taps_pending() && r.h.played.empty() && r.h.commands.empty());
    r.pass(300);
    r.press("top", 50);
    r.pass(300);
    r.press("top", 50);
    assert(r.h.shown.back() == "#3" && r.h.played.empty());
    r.pass(480);
    assert(r.h.played.empty());
    r.pass(30);
    assert(r.h.played == std::vector<int>{2} && !r.in.taps_pending() && r.h.by.back() == std::string("the top") && r.h.who == nullptr);
    assert(r.h.from_taps.back() && !r.in.starting_from_taps());
    // With something on the count starts from the favourite that is on; after the last on the ring comes the first.
    r.h.on = true;
    r.store->selected = 2;
    r.press("top", 50);
    assert(r.h.shown.back() == "#1");
    r.pass(600);
    assert(r.h.played.back() == 0);
    // Taps that are dropped start nothing.
    r.press("top", 50);
    assert(r.in.taps_pending());
    r.in.cancel_taps();
    r.pass(1000);
    assert(r.h.played.size() == 2);
    // With no wait set the tap is the plain "next".
    r.in.set_tap_start_ms(0);
    r.press("top", 50);
    assert(r.h.commands == std::vector<std::string>{"next"} && !r.in.taps_pending());
  }
  {  // Nothing on the ring: a tap finds no favourite.
    Rig r;
    r.in.set_stock(true);
    r.in.add_button("top", "next", "stop");
    r.press("top", 50);
    r.pass(1000);
    assert(r.h.shown.empty() && r.h.played.empty() && !r.in.taps_pending());
  }
  {  // The original's volume and brightness buttons: 1 % at the press, then a ramp counted from the time passed.
    Rig r;
    r.in.set_stock(true);
    r.in.add_button("up", "brightness_up", "none");
    r.in.button_event("up", true);
    assert(r.h.steps.size() == 1 && r.h.steps[0].first == "brightness_up" && r.h.steps[0].second == 1 && r.h.commands.empty());
    r.pass(1240);
    assert(r.steps_total() == 1);
    r.pass(10 + 400);
    assert(r.steps_total() == 1 + 10);
    r.h.now += 2000; r.in.buttons_loop();  // a slow loop does not slow the ramp
    assert(r.steps_total() == 1 + 60 && r.h.steps.back().second == 50);
    r.in.button_event("up", false);
    assert(r.h.gestures == std::vector<std::string>{"up:hold"} && r.steps_total() == 61);
    r.press("up", 100);
    assert(r.steps_total() == 62 && r.h.gestures.back() == "up:tap");
  }
  {  // The lock.
    Rig r;
    r.use({0, 1});
    r.in.add_button("top", "next", "stop");
    r.in.add_button("night", "night_light", "none");
    r.in.set_locked(true);
    assert(r.in.locked());
    r.press("top", 100); r.press("night", 100); r.press("top", 900);
    r.pass(1000);
    assert(r.h.commands.empty() && r.h.gestures.empty() && r.h.shown.empty() && r.h.hands == 0);
    // As on the original, a locked top says so and the night-light button stays free.
    r.in.set_stock(true);
    r.press("top", 100);
    assert(r.h.commands.empty() && r.h.shown == std::vector<std::string>{" Loc"});
    r.press("night", 100);
    assert(r.h.commands == std::vector<std::string>{"night_light"});
    r.press("night", 3000);  // a slow press of it is still a press
    assert(r.h.commands.size() == 2 && r.h.gestures.back() == "night:tap");
    // Unlocked, a press that began under the lock stays dropped until it is released.
    r.in.button_event("top", true);
    r.in.set_locked(false);
    r.pass(900);
    r.in.button_event("top", false);
    assert(r.h.commands.size() == 2);
    r.press("top", 50);
    assert(r.h.shown.back() == "#1" && r.in.taps_pending());
    // Locked in the middle: the taps counted start nothing, and a press under way is dropped.
    r.in.button_event("top", true);
    r.in.set_locked(true);
    assert(!r.in.taps_pending());
    r.pass(900);
    r.in.button_event("top", false);
    r.pass(1000);
    assert(r.h.played.empty() && r.h.commands.size() == 2);
    // A Hatch set to allow its buttons when locked is not held by the lock.
    r.in.set_locked(false);
    r.in.set_allow_when_locked(true);
    r.in.set_locked(true);
    r.press("top", 50);
    r.pass(600);
    assert(r.h.played.size() == 1);
  }
  {  // A button down for twenty seconds is dropped until it is released.
    Rig r;
    r.in.add_button("up", "volume_up", "none");
    r.in.add_button("side", "play", "save");
    r.in.button_event("up", true);
    r.pass(19990);
    const size_t before = r.h.commands.size();
    assert(before > 100);
    r.pass(5000);
    assert(r.h.commands.size() == before);  // the pass at twenty seconds drops it: its ramp ends
    r.in.button_event("up", false);
    assert(r.h.commands.size() == before && r.h.gestures.empty());
    r.press("up", 100);
    assert(r.h.commands.size() == before + 1 && r.h.gestures.back() == "up:tap");
    r.in.button_event("side", true);
    r.pass(21000);
    r.in.button_event("side", false);
    assert(r.h.commands.size() == before + 1 && r.h.gestures.size() == 1);
  }
  {  // The holds that save and delete a favourite.
    Rig r;
    r.use({0, 1});
    r.book->ring_count = 2;
    r.in.add_button("side", "play", "manage_preset");
    // Where the build has no such controls, the hold does nothing but report itself.
    r.press("side", 6000);
    assert(r.h.saved.empty() && r.h.gestures.back() == "side:hold" && r.h.commands.empty());
    r.h.scenes = true;
    r.press("side", 4000);  // a hold, but short of saving
    assert(r.h.saved.empty() && r.h.erased.empty());
    r.press("side", 6000);
    assert(r.h.saved == std::vector<int>{2} && r.h.ring == 3 && r.h.gestures.back() == "side:hold");
    r.store->favorites[2].used = 1; r.book->ring_count = 3;
    r.h.save_ok = false;
    r.press("side", 6000);
    assert(r.h.saved.back() == 3 && r.h.ring == 3 && r.h.shown.back() == "ERR");
    r.use({3});
    r.press("side", 6000);
    assert(r.h.saved.size() == 2 && r.h.shown.back() == "FULL");
    // Ten seconds: the favourite that is on is shown, and deleted at the release.
    r.store->selected = 1;
    r.in.button_event("side", true);
    r.pass(9990);
    assert(r.h.overlays.empty() && !r.in.previewing_delete());
    r.pass(20);
    assert(r.h.overlays == std::vector<std::string>{"DEL1"} && r.in.previewing_delete());
    r.store->selected = 0;  // what it deletes is what it showed
    r.in.button_event("side", false);
    assert(r.h.erased == std::vector<int>{1} && r.h.shown.back() == "DEL1" && !r.in.previewing_delete());
    r.h.erase_ok = false;
    r.press("side", 10500);
    assert(r.h.erased.back() == 0 && r.h.shown.back() == "ERR");
    // Nothing selected: nothing to delete.
    r.store->selected = -1;
    r.press("side", 10500);
    assert(r.h.overlays.back() == "NONE" && r.h.erased.size() == 2 && r.h.shown.back() == "NONE");
    // A release with no pass of the loop during the hold still goes by how long it was.
    r.store->selected = 1; r.h.erase_ok = true;
    r.in.button_event("side", true);
    r.h.now += 10500;
    r.in.button_event("side", false);
    assert(r.h.erased.back() == 1);
    // The lock, turned on while the text shows, takes it off the clock; the release deletes nothing.
    r.in.button_event("side", true);
    r.pass(10100);
    assert(r.in.previewing_delete() && r.h.clears == 0);
    r.in.set_locked(true);
    assert(r.h.clears == 1 && !r.in.previewing_delete());
    r.in.button_event("side", false);
    assert(r.h.erased.size() == 3);
    r.in.set_locked(false);
    // Down too long: the text goes and the release deletes nothing.
    r.in.button_event("side", true);
    r.pass(20100);
    assert(r.h.clears == 2 && !r.in.previewing_delete());
    r.in.button_event("side", false);
    assert(r.h.erased.size() == 3);
  }
  std::printf("input: ok\n");
  return 0;
}
