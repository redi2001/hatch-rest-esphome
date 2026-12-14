// Keep Same Sound (keep_sound_switch_id):
// - off, or not configured: a schedule that starts over its own sound fades it out and starts it again;
// - on: the same looping sound plays on through the schedule's start and through a later step with that sound, and
//   only the volume moves;
// - on: another sound, or a step that plays its track once, still starts afresh.
#include "hatch_plus.h"
#include "ring_model.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace esphome;
using namespace esphome::hatch_plus;
static const char *NIGHT = "hatch-library:///night.wav";
static const char *OTHER = "hatch-library:///other.wav";
static bool near(float a, float b, float d = 0.02f) { return std::fabs(a - b) < d; }

struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock, keep;
  text::Text text;
  hatch_display::HatchDisplay display;
  hatch_night_light::HatchNightLight effects;
  HatchPlus controller;
  explicit Rig(bool with_switch) {
    preferences = Preferences{};  // each case on a Hatch of its own
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    controller.set_night_light(&effects);
    controller.set_stock_interaction(true);
    if (with_switch) controller.set_keep_sound_switch(&keep);
    controller.set_resume_uri([this]() { return player.playing ? player.uri : std::string(); });
    controller.add_button("touch", "next", "stop");
    controller.setup();
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 20) { clock_ms += 20; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  // The lowest volume written from `from` on (1 when none was).
  float lowest_since(size_t from) const {
    float low = 1.0f;
    for (size_t i = from; i < player.volumes.size(); i++) low = std::min(low, player.volumes[i]);
    return low;
  }
};
// A bedtime every day at 19:00 for 12 hours: amber light and `uri` at half volume for a minute, then the same sound
// at a fifth with the light off. Gives the slot of its favourite.
static int bedtime(Rig &r, const char *uri, bool loops = true) {
  ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
  FavoriteSpec s;
  s.light_on = true; s.rgbw[0] = 255; s.rgbw[1] = 120; s.rgbw[2] = 0; s.rgbw[3] = 0;
  s.brightness = 0.3f; s.volume = 0.5f; s.uri = uri; s.repeat = loops; s.name = "Bedtime";
  Favorite f{};
  assert(favorite_from_spec(s, f));
  ring::When w; w.days = 127; w.hour = 19; w.minute = 0; w.minutes = 720;
  assert(ring::schedule_put(st, -1, f, w) == ring::Result::OK);
  const int slot = st.schedules.entries[0].slot;
  RoutinePlan plan{};
  plan.first = {60, StepEnd::TIMER};
  plan.extra_count = 1;
  plan.extra[0].volume = 20;
  plan.extra[0].repeat = 1;
  std::snprintf(plan.extra[0].uri, sizeof(plan.extra[0].uri), "%s", NIGHT);
  assert(r.controller.replace_routine(st.favorites, st.schedules, slot, plan));
  return slot;
}
// `first` is on already (the bedtime's own favourite, started from the card at 18:45, or another one); then 19:00
// comes, 40 s later.
static void on_then_bedtime(Rig &r, int first, const char *uri) {
  r.run(7000);
  assert(r.controller.play(first));
  r.run(40000);
  assert(r.player.playing && r.player.uri == uri && r.player.starts == 1 && near(r.player.volume, 0.5f));
  r.controller.minute_tick(2, 19, 0, 100);
}
// Another favourite in the ring, at half volume.
static int other_favorite(Rig &r, const char *uri) {
  ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
  FavoriteSpec s;
  s.volume = 0.5f; s.uri = uri; s.name = "Other";
  Favorite f{};
  assert(favorite_from_spec(s, f));
  assert(ring::ring_put(st, 0, f) == ring::Result::OK);
  assert(r.controller.replace_stores(st.favorites, st.schedules));
  return 0;
}

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  {  // Not configured: the schedule's start fades the sound out and starts it again.
    Rig r(false);
    const int slot = bedtime(r, NIGHT);
    on_then_bedtime(r, slot, NIGHT);
    r.run(10000);
    assert(r.player.starts == 2 && r.player.uri == NIGHT && near(r.player.volume, 0.5f));
    std::printf("not configured: ok\n");
  }
  {  // Configured but off: the same.
    Rig r(true);
    const int slot = bedtime(r, NIGHT);
    on_then_bedtime(r, slot, NIGHT);
    r.run(10000);
    assert(r.player.starts == 2);
    std::printf("off: ok\n");
  }
  {  // On: the sound plays on through the schedule's start, never dipping, and through the next step with the same
     // sound, where only the volume goes down.
    Rig r(true);
    r.keep.turn_on();
    const int slot = bedtime(r, NIGHT);
    on_then_bedtime(r, slot, NIGHT);
    const size_t at_start = r.player.volumes.size();
    r.run(10000);
    assert(r.player.starts == 1 && r.player.playing && r.lowest_since(at_start) > 0.45f);
    assert(r.controller.routine_slot() == slot && r.controller.routine_step() == 0);
    r.run(45000);
    assert(r.controller.routine_step() == 0);  // the run began again at 19:00, not at the card's start
    r.run(10000);
    assert(r.controller.routine_step() == 1);
    r.run(3000);
    assert(r.player.starts == 1 && r.player.playing && near(r.player.volume, 0.2f) && r.lowest_since(at_start) > 0.15f);
    assert(r.player.repeat);
    std::printf("on, same sound: ok\n");
  }
  {  // On, but another sound plays when the schedule starts: the schedule's own fades in in its place.
    Rig r(true);
    r.keep.turn_on();
    bedtime(r, NIGHT);
    on_then_bedtime(r, other_favorite(r, OTHER), OTHER);
    r.run(15000);
    assert(r.player.starts == 2 && r.player.uri == NIGHT);
    std::printf("on, other sound: ok\n");
  }
  {  // On, but the step plays its track once: it starts from the top.
    Rig r(true);
    r.keep.turn_on();
    const int slot = bedtime(r, NIGHT, false);
    on_then_bedtime(r, slot, NIGHT);
    r.run(10000);
    assert(r.player.starts == 2);
    std::printf("on, played once: ok\n");
  }
  std::printf("keep sound: ok\n");
  return 0;
}
