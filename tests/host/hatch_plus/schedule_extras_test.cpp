// What a schedule can have besides its light fades (ScheduleExtras, 2026-11-22): a slow sound, "skip the next N",
// "once"; and the tone a wake alarm falls back to when its own sound does not play.
#include "hatch_plus.h"
#include "ring_model.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>
using namespace esphome;
using namespace esphome::hatch_plus;
static const uint32_t MIN = 60000;
static bool near(float a, float b, float d = 0.02f) { return std::fabs(a - b) < d; }
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  explicit Rig(ResumeRecord *note = nullptr) {
    if (note != nullptr) controller.set_resume_store(note);
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    controller.set_stock_interaction(true);
    controller.set_resume_uri([this]() { return player.playing ? player.uri : std::string(); });
    controller.add_button("volume_up", "volume_up", "none");
    controller.setup();
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 20) { clock_ms += 20; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  void tick(int day, int h, int m, uint32_t date) { controller.minute_tick(day, h, m, date); }
};
static Favorite fav(const char *uri, float volume) {
  FavoriteSpec s;
  s.light_on = true; s.rgbw[0] = 255; s.brightness = 0.3f; s.volume = volume; s.uri = uri; s.name = "Wake";
  Favorite f{};
  assert(favorite_from_spec(s, f));
  return f;
}
// One schedule: every day at 06:00, `minutes` long, its favourite playing `uri` at `volume`.
static void wake(Rig &r, int minutes, const char *uri = "hatch-library:///wake.wav", float volume = 0.5f) {
  ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
  ring::When w; w.days = 127; w.hour = 6; w.minute = 0; w.minutes = minutes;
  assert(ring::schedule_put(st, -1, fav(uri, volume), w) == ring::Result::OK);
  assert(r.controller.replace_stores(st.favorites, st.schedules));
}
static void off(Rig &r) { r.controller.stop(); r.run(4000); assert(!r.player.playing); }
int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  {  // Skip the next one, then two; kept across a restart; a new time takes it off.
    preferences = Preferences{}; clock_ms = 10000;
    { Rig r; wake(r, 10); r.run(7000); assert(r.controller.set_schedule_skip(0, 1)); }
    Rig r; r.run(7000);
    assert(r.controller.schedule_extras().skip[0] == 1);           // kept in flash
    r.tick(2, 6, 0, 100); r.run(3000);
    assert(!r.player.playing && r.controller.schedule_extras().skip[0] == 0);   // skipped, and that was the one
    r.tick(3, 6, 0, 101); r.run(3000);
    assert(r.player.playing);                                       // the day after: as usual
    off(r);
    assert(r.controller.set_schedule_skip(0, 2));
    r.tick(4, 6, 0, 102); r.run(3000); assert(!r.player.playing);
    r.tick(5, 6, 0, 103); r.run(3000); assert(!r.player.playing);
    r.tick(6, 6, 0, 104); r.run(3000); assert(r.player.playing);
    off(r);
    assert(r.controller.set_schedule_skip(0, 3) && r.controller.set_schedule_skip(0, 0));   // taken off again
    r.tick(7, 6, 0, 105); r.run(3000); assert(r.player.playing);
    off(r);
    assert(r.controller.set_schedule_skip(0, 1));
    const auto e = r.controller.schedule_store().entries[0];
    assert(r.controller.set_schedule(0, e.days, 6, 30, e.slot, e.minutes));   // another time: the skip stays until it is taken off
    assert(r.controller.schedule_extras().skip[0] == 1 && r.controller.set_schedule_skip(0, 0) && r.controller.schedule_extras().skip[0] == 0);
    assert(!r.controller.set_schedule_skip(0, 61) && !r.controller.set_schedule_skip(8, 1));
    std::printf("skip: ok\n");
  }
  {  // Once: it runs, then pauses itself; switched on again only by saying so.
    preferences = Preferences{}; clock_ms += 100000;
    Rig r; wake(r, 10); r.run(7000);
    assert(r.controller.set_schedule_options(0, 0, true));
    r.tick(2, 6, 0, 200); r.run(3000);
    assert(r.player.playing && r.controller.schedule_store().entries[0].paused == 1 && r.controller.schedule_extras().once[0] == 0);
    off(r);
    r.tick(3, 6, 0, 201); r.run(3000); assert(!r.player.playing);   // not again
    const auto e = r.controller.schedule_store().entries[0];
    assert(r.controller.set_schedule(0, e.days, e.hour, e.minute, e.slot, e.minutes));   // stored again as it is: still paused
    assert(r.controller.schedule_store().entries[0].paused == 1);
    r.tick(4, 6, 0, 202); r.run(3000); assert(!r.player.playing);
    assert(r.controller.set_schedule_paused(0, false) && r.controller.schedule_store().entries[0].paused == 0);
    r.tick(5, 6, 0, 203); r.run(3000); assert(r.player.playing);     // a normal schedule again
    std::printf("once: ok\n");
  }
  {  // The slow sound: from a tenth, up over its minutes; a volume button ends it; without it, as before.
    preferences = Preferences{}; clock_ms += 100000;
    Rig r; wake(r, 30, "hatch-library:///wake.wav", 0.6f); r.run(7000);
    assert(r.controller.set_schedule_options(0, 4, false));
    r.tick(2, 6, 0, 300); r.run(5000);
    assert(r.player.playing && near(r.player.volume, 0.06f));
    r.run(2 * MIN - 5000);
    std::printf("slow sound: %.2f after 2 of 4 minutes\n", r.player.volume);
    assert(near(r.player.volume, 0.33f, 0.03f));
    r.run(2 * MIN + 2000);
    assert(near(r.player.volume, 0.6f, 0.005f));
    r.run(MIN); assert(near(r.player.volume, 0.6f, 0.005f));         // stays there
    off(r);
    r.tick(3, 6, 0, 301); r.run(MIN);
    const float at = r.player.volume;
    r.controller.button_event("volume_up", true); r.run(60); r.controller.button_event("volume_up", false); r.run(40);
    const float mine = r.player.volume;
    assert(mine > at);
    r.run(MIN);
    assert(near(r.player.volume, mine, 0.005f));                       // left where it was put
    off(r);
    // Changed from an app: the same.
    r.tick(4, 6, 0, 302); r.run(MIN);
    r.player.make_call().set_volume(0.45f).perform(); r.run(MIN);
    assert(near(r.player.volume, 0.45f, 0.005f));
    off(r);
    assert(r.controller.set_schedule_options(0, 0, false));
    r.tick(5, 6, 0, 303); r.run(10000);
    assert(near(r.player.volume, 0.6f, 0.005f));                       // option off: as any favourite
    // Started by hand, the favourite is never slow.
    off(r); assert(r.controller.set_schedule_options(0, 4, false));
    assert(r.controller.play(r.controller.schedule_store().entries[0].slot)); r.run(10000);
    assert(near(r.player.volume, 0.6f, 0.005f));
    assert(!r.controller.set_schedule_options(0, 61, false));
    std::printf("slow sound: ok\n");
  }
  {  // A wake alarm whose sound cannot play: the built-in tone after 15 s, on repeat, no quieter than 0.3.
    preferences = Preferences{}; clock_ms += 100000;
    Rig r; wake(r, 20, "hatch-library:///alarm.wav", 0.2f); r.run(7000);
    ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
    RoutinePlan alarm{}; alarm.wake_alarm = 1; alarm.snooze_minutes = 9;
    assert(r.controller.replace_routine(st.favorites, st.schedules, st.schedules.entries[0].slot, alarm));
    r.player.broken = "hatch-library:///alarm.wav";
    r.tick(2, 6, 0, 400); r.run(14000);
    assert(!r.player.playing);
    r.run(4000);
    assert(r.player.playing && r.player.uri == FALLBACK_TONE_URI && r.player.repeat && near(r.player.volume, 0.3f, 0.005f));
    off(r);
    // Its sound plays: no tone. And when that sound stops by itself in the middle (the card fails), the tone.
    r.player.broken.clear();
    r.tick(3, 6, 0, 401); r.run(20000);
    assert(r.player.playing && r.player.uri == "hatch-library:///alarm.wav");
    r.player.playing = false; r.player.state = media_player::MEDIA_PLAYER_STATE_IDLE; r.player.uri.clear();
    r.run(16000);
    assert(r.player.playing && r.player.uri == FALLBACK_TONE_URI);
    off(r);
    // The file cannot be opened and the player shows "playing" for a moment at each try (seen on hardware): the
    // tone all the same.
    r.player.broken = "hatch-library:///alarm.wav";
    r.tick(4, 6, 0, 402);
    for (int i = 0; i < 180; i++) {        // 18 s of tries, one every 100 ms, "playing" for 20 ms each
      if (r.player.uri != FALLBACK_TONE_URI) { r.player.playing = true; r.player.state = media_player::MEDIA_PLAYER_STATE_PLAYING; }
      r.run(20);
      if (r.player.uri != FALLBACK_TONE_URI) { r.player.playing = false; r.player.state = media_player::MEDIA_PLAYER_STATE_IDLE; }
      r.run(80);
    }
    r.run(2000);
    assert(r.player.playing && r.player.uri == FALLBACK_TONE_URI);
    off(r);
    // Not for a schedule that is not a wake alarm.
    preferences = Preferences{}; clock_ms += 100000;
    Rig n; wake(n, 20, "hatch-library:///alarm.wav", 0.2f); n.run(7000);
    n.player.broken = "hatch-library:///alarm.wav";
    n.tick(2, 6, 0, 500); n.run(20000);
    assert(!n.player.playing);
    std::printf("fallback tone: ok\n");
  }
  {  // Music from elsewhere over a schedule's sound: when it stops, the schedule's own sound comes back.
    preferences = Preferences{}; clock_ms += 100000;
    Rig r; wake(r, 60, "hatch-library:///lullaby.wav", 0.16f); r.run(7000);
    r.tick(2, 6, 0, 600); r.run(12000);
    assert(r.player.playing && r.player.uri == "hatch-library:///lullaby.wav");
    r.player.make_call().set_volume(0.8f).perform();                      // Music Assistant, louder
    r.player.make_call().set_media_url("sendspin://current").perform(); r.run(500);
    assert(r.player.uri == "sendspin://current");
    r.run(MIN);                                                             // a song
    r.player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); r.run(2000);
    assert(!r.player.playing);                                              // quiet for a moment
    r.run(4000); r.run(12000);
    std::printf("handback: playing=%d uri=%s vol=%.2f\n", r.player.playing, r.player.uri.c_str(), r.player.volume);
    assert(r.player.playing && r.player.uri == "hatch-library:///lullaby.wav" && near(r.player.volume, 0.16f, 0.01f));
    // Turned off altogether (light and music) while the music plays: nothing comes back.
    r.player.make_call().set_media_url("sendspin://current").perform(); r.run(MIN);
    r.light.remote_values.on = false;
    r.player.make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform(); r.run(20000);
    assert(!r.player.playing);
    // Another card sound picked meanwhile is theirs: the schedule's does not take over again.
    off(r);
    r.tick(3, 6, 0, 601); r.run(12000);
    r.player.make_call().set_media_url("sendspin://current").perform(); r.run(MIN);
    r.player.make_call().set_media_url("hatch-library:///other.wav").perform(); r.run(20000);
    assert(r.player.playing && r.player.uri == "hatch-library:///other.wav");
    // After the schedule's end, nothing either.
    off(r);
    std::printf("handback: ok\n");
  }
  {  // A schedule made a wake-up alarm with a snooze by Home Assistant (set_schedule_alarm): set, read back, changed,
     // cleared, refused; and the record is the one the Hatch's page stores for the same alarm.
    const auto same = [](const RoutinePlan &a, const RoutinePlan &b) {
      return a.version == b.version && a.extra_count == b.extra_count && a.child_lock == b.child_lock &&
             a.wait_if_playing == b.wait_if_playing && a.wake_alarm == b.wake_alarm && a.snooze_minutes == b.snooze_minutes &&
             a.first.end == b.first.end && a.first.seconds == b.first.seconds && a.first.tap == b.first.tap &&
             a.first.light_fade_seconds == b.first.light_fade_seconds;
    };
    // What the page's editor sends for it becomes this plan (the page's half is checked in hatch_web's api_test).
    const auto page_plan = [](int snooze) {
      RoutinePlan p{};
      p.wake_alarm = 1; p.snooze_minutes = static_cast<uint8_t>(snooze);
      if (snooze > 0) p.first.tap = StepTap::SNOOZE;
      return p;
    };
    preferences = Preferences{}; clock_ms += 100000;
    Favorite page_favorite{}; RoutinePlan page_stored{};
    {
      Rig r; wake(r, 20); r.run(7000);
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      assert(r.controller.replace_routine(st.favorites, st.schedules, st.schedules.entries[0].slot, page_plan(9)));
      page_favorite = r.controller.favorite_store().favorites[r.controller.schedule_store().entries[0].slot];
      assert(r.controller.load_routine(page_favorite, page_stored));
    }
    preferences = Preferences{}; clock_ms += 100000;
    {
      Rig r; wake(r, 20); r.run(7000);
      const int slot = r.controller.schedule_store().entries[0].slot;
      const auto favorite = [&]() -> const Favorite & { return r.controller.favorite_store().favorites[slot]; };
      RoutinePlan got{};
      assert(!r.controller.load_routine(favorite(), got));
      assert(r.controller.set_schedule_alarm(0, false, 0));                 // nothing to take off
      assert(routine_reference(favorite()) < 0);
      assert(r.controller.set_schedule_alarm(0, true, 9));
      assert(r.controller.load_routine(favorite(), got) && same(got, page_stored) && same(got, page_plan(9)));
      assert(std::memcmp(&favorite(), &page_favorite, sizeof(Favorite)) == 0);   // the same record, the same reference
      // Refused, and what is stored stays: no such entry, an entry without a schedule, minutes out of range.
      assert(!r.controller.set_schedule_alarm(-1, true, 9) && !r.controller.set_schedule_alarm(static_cast<int>(SCHEDULE_COUNT), true, 9));
      assert(!r.controller.set_schedule_alarm(1, true, 9) && !r.controller.set_schedule_alarm(1, false, 0));
      assert(!r.controller.set_schedule_alarm(0, true, -1) && !r.controller.set_schedule_alarm(0, true, 61));
      assert(!r.controller.set_schedule_alarm(0, false, 61));
      assert(r.controller.load_routine(favorite(), got) && same(got, page_plan(9)));
      // The same again writes nothing: the record stays the one it was.
      const int record = routine_reference(favorite());
      assert(r.controller.set_schedule_alarm(0, true, 9) && routine_reference(favorite()) == record);
      // It runs as the page's does: a tap on the top snoozes it, and it comes back.
      r.controller.add_button("touch", "next", "stop");
      r.tick(2, 6, 0, 700); r.run(3000);
      assert(r.player.playing && r.controller.snooze_minutes() == 9);
      r.controller.button_event("touch", true); r.run(60); r.controller.button_event("touch", false); r.run(4000);
      assert(!r.player.playing && r.controller.snooze_minutes() == 0);
      r.run(9 * MIN);
      assert(r.player.playing && r.controller.snooze_minutes() == 9);
      off(r);
      // Wake alarms switched off on the Hatch: it does not start.
      auto settings = r.controller.local_settings();
      settings.alarms_enabled = 0; assert(r.controller.set_local_settings(settings));
      r.tick(3, 6, 0, 701); r.run(3000);
      assert(!r.player.playing);
      settings.alarms_enabled = 1; assert(r.controller.set_local_settings(settings));
      // Another snooze length; no snooze (the tap is the ring's again); kept across a restart.
      assert(r.controller.set_schedule_alarm(0, true, 15));
      assert(r.controller.load_routine(favorite(), got) && same(got, page_plan(15)));
      assert(r.controller.set_schedule_alarm(0, true, 0));
      assert(r.controller.load_routine(favorite(), got) && same(got, page_plan(0)) && got.first.tap == StepTap::FAVORITE);
    }
    {
      Rig r; r.run(7000);
      const int slot = r.controller.schedule_store().entries[0].slot;
      RoutinePlan got{};
      assert(r.controller.load_routine(r.controller.favorite_store().favorites[slot], got) && same(got, page_plan(0)));
      // Cleared: a plain favourite again, and its schedule runs without a snooze.
      assert(r.controller.set_schedule_alarm(0, false, 0));
      assert(routine_reference(r.controller.favorite_store().favorites[slot]) < 0);
      assert(!r.controller.load_routine(r.controller.favorite_store().favorites[slot], got));
      r.tick(2, 6, 0, 702); r.run(3000);
      assert(r.player.playing && r.controller.snooze_minutes() == 0);
      off(r);
      // Storing the favourite anew takes the alarm off with it.
      assert(r.controller.set_schedule_alarm(0, true, 5));
      assert(r.controller.configure_favorite(slot, "hatch-library:///wake.wav", true));
      assert(routine_reference(r.controller.favorite_store().favorites[slot]) < 0);
      // A named preset cannot be an alarm; taking the alarm off one is nothing to do.
      assert(r.controller.store_preset(slot, "Wake"));
      assert(!r.controller.set_schedule_alarm(0, true, 9) && r.controller.set_schedule_alarm(0, false, 0));
    }
    std::printf("schedule alarm: ok\n");
  }
  {  // The sunrise flag: stored with the other options, read back, kept; a record from before it still loads.
    preferences = Preferences{}; clock_ms += 100000;
    {
      Rig r; wake(r, 30); r.run(7000);
      assert(!r.controller.schedule_sunrise(0) && r.controller.schedule_extras().sunrise[0] == 0);
      assert(!r.controller.set_schedule_sunrise(8, true) && !r.controller.set_schedule_sunrise(-1, true) && !r.controller.schedule_sunrise(8));
      assert(r.controller.set_schedule_options(0, 4, true) && r.controller.set_schedule_skip(0, 2));
      assert(r.controller.set_schedule_sunrise(0, true) && r.controller.schedule_sunrise(0));
      const int saves = preferences.saves;
      assert(r.controller.set_schedule_sunrise(0, true) && preferences.saves == saves);         // the same again: nothing written
      assert(r.controller.set_schedule_options(0, 4, true) && r.controller.schedule_sunrise(0)); // the other options leave it
      // Every save also writes the record an earlier build reads (it has no sunrise), and the stamp.
      assert(preferences.disk.count(EXTRAS_STORAGE_KEY) == 1 && preferences.disk.count(LEGACY_EXTRAS_STORAGE_KEY) == 1 && preferences.disk.count(EXTRAS_STAMP_KEY) == 1);
      LegacyScheduleExtras mirror;
      std::memcpy(&mirror, preferences.disk.at(LEGACY_EXTRAS_STORAGE_KEY).data(), sizeof(mirror));
      assert(valid_legacy_schedule_extras(mirror) && mirror.sound_in[0] == 4 && mirror.skip[0] == 2 && mirror.once[0] == 1);
    }
    {
      Rig r; r.run(7000);
      const auto &x = r.controller.schedule_extras();
      assert(x.version == EXTRAS_VERSION && x.sunrise[0] == 1 && x.sound_in[0] == 4 && x.skip[0] == 2 && x.once[0] == 1);
      assert(r.controller.set_schedule_sunrise(0, false) && !r.controller.schedule_sunrise(0) && x.sound_in[0] == 4);
      assert(r.controller.set_schedule_sunrise(0, true));
      const auto e = r.controller.schedule_store().entries[0];
      assert(r.controller.set_schedule(0, e.days, 6, 30, e.slot, e.minutes) && r.controller.schedule_sunrise(0));    // another time: kept until it is taken off
      assert(r.controller.set_schedule_sunrise(0, true) && r.controller.clear_schedule(0) && !r.controller.schedule_sunrise(0));
    }
    // What a build from before the sunrise left in flash: read as it is, the sunrise off everywhere, and written
    // at once in the new shape beside it, with the stamp; the earlier record keeps its bytes until an option changes,
    // and is kept the same as the new one from then on (an earlier build would find the options as they are).
    preferences = Preferences{};
    LegacyScheduleExtras old{};
    old.sound_in[0] = 4; old.skip[0] = 2; old.once[1] = 1; old.sound_in[7] = 60;
    const auto *bytes = reinterpret_cast<const uint8_t *>(&old);
    const std::vector<uint8_t> stored(bytes, bytes + sizeof(old));
    assert(sizeof(old) == 28 && sizeof(ScheduleExtras) == 36);
    preferences.disk[LEGACY_EXTRAS_STORAGE_KEY] = stored; preferences.exists = true;
    // (Options are kept for the entries that hold a schedule: the three that have some here.)
    ScheduleStore three{};
    for (int i : {0, 1, 7}) { auto &e = three.entries[i]; e.used = 1; e.days = 127; e.hour = static_cast<uint8_t>(6 + i); e.slot = 9; }
    const auto *schedule_bytes = reinterpret_cast<const uint8_t *>(&three);
    preferences.disk[SCHEDULE_STORAGE_KEY].assign(schedule_bytes, schedule_bytes + sizeof(three));
    {
      Rig r; r.run(7000);
      const auto &x = r.controller.schedule_extras();
      assert(x.version == EXTRAS_VERSION && x.sound_in[0] == 4 && x.skip[0] == 2 && x.once[0] == 0 && x.once[1] == 1 && x.sound_in[7] == 60);
      for (size_t i = 0; i < SCHEDULE_COUNT; i++) assert(x.sunrise[i] == 0);
      assert(preferences.disk.count(EXTRAS_STORAGE_KEY) == 1 && preferences.disk.count(EXTRAS_STAMP_KEY) == 1 && preferences.disk[LEGACY_EXTRAS_STORAGE_KEY] == stored);
      assert(r.controller.set_schedule_sunrise(1, true));
      assert(preferences.disk[LEGACY_EXTRAS_STORAGE_KEY] == stored);                             // the sunrise is not in it
      assert(r.controller.set_schedule_skip(0, 3));
      LegacyScheduleExtras mirror;
      std::memcpy(&mirror, preferences.disk.at(LEGACY_EXTRAS_STORAGE_KEY).data(), sizeof(mirror));
      assert(mirror.skip[0] == 3 && mirror.sound_in[0] == 4 && mirror.once[1] == 1 && mirror.sound_in[7] == 60);
      assert(r.controller.set_schedule_skip(0, 2));
    }
    {
      Rig r; r.run(7000);                                                                        // from now on the new record
      const auto &x = r.controller.schedule_extras();
      assert(x.sunrise[1] == 1 && x.sound_in[0] == 4 && x.skip[0] == 2 && x.once[1] == 1 && x.sound_in[7] == 60);
    }
    // One that is not whole is not taken.
    preferences = Preferences{};
    old.skip[3] = 61;
    preferences.disk[LEGACY_EXTRAS_STORAGE_KEY].assign(bytes, bytes + sizeof(old)); preferences.exists = true;
    preferences.disk[SCHEDULE_STORAGE_KEY].assign(schedule_bytes, schedule_bytes + sizeof(three));
    { Rig r; r.run(7000); assert(r.controller.schedule_extras().sound_in[0] == 0 && r.controller.schedule_extras().skip[0] == 0); }
    std::printf("sunrise flag: ok\n");
  }
  {  // The sunrise itself: red first, orange to amber half-way, the schedule's own light at the end, to the value.
    preferences = Preferences{}; clock_ms += 100000;
    const auto dawn = [](bool rainbow = false) {
      FavoriteSpec s;
      s.light_on = true; s.rainbow = rainbow; s.rgbw[0] = 0; s.rgbw[1] = 128; s.rgbw[2] = 255; s.rgbw[3] = 200;
      s.brightness = 0.5f; s.volume = 0.3f; s.uri = "hatch-library:///wake.wav"; s.name = "Dawn";
      Favorite f{};
      assert(favorite_from_spec(s, f));
      return f;
    };
    const auto put = [&](Rig &r, bool rainbow = false) {
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      ring::When w; w.days = 127; w.hour = 6; w.minute = 0; w.minutes = 30;
      assert(ring::schedule_put(st, -1, dawn(rainbow), w) == ring::Result::OK);
      assert(r.controller.replace_stores(st.favorites, st.schedules));
    };
    const Favorite f = dawn();
    const auto at_its_own = [&](const Rig &r) {
      const auto &v = r.light.remote_values;
      return v.is_on() && v.red == f.red && v.green == f.green && v.blue == f.blue && v.white == f.white &&
             v.brightness == f.brightness && v.color_brightness == f.color_brightness;
    };
    ResumeRecord note{};
    {
      Rig r(&note); put(r); r.run(7000);
      assert(r.controller.set_schedule_fades(0, 4, 0) && r.controller.set_schedule_sunrise(0, true));
      r.tick(2, 6, 0, 800); r.run(100);
      const auto &v = r.light.remote_values;
      std::printf("sunrise: first %.2f %.2f %.2f w%.2f cb%.2f b%.3f over %u ms\n", v.red, v.green, v.blue, v.white, v.color_brightness, v.brightness, static_cast<unsigned>(r.light.last_transition));
      assert(v.is_on() && v.red == 1.0f && v.green < 0.02f && v.blue == 0.0f && v.white == 0.0f && v.color_brightness == 1.0f);
      assert(v.brightness > 0.0f && v.brightness < 0.1f && r.light.last_transition == 3000);
      // The brightness only rises on the way; white comes late.
      float last = v.brightness;
      for (int s = 0; s < 11; s++) { r.run(10000); assert(v.brightness >= last && v.brightness < f.brightness); last = v.brightness; }
      r.run(8000);                                                    // two of four minutes
      std::printf("sunrise: half-way %.2f %.2f %.2f w%.2f b%.3f\n", v.red, v.green, v.blue, v.white, v.brightness);
      assert(v.red == 1.0f && v.green > 1.0f / 3.0f && v.green < 2.0f / 3.0f && v.blue < 0.06f && v.white == 0.0f && v.color_brightness == 1.0f);
      assert(near(v.brightness, f.brightness * std::sqrt(0.5f), 0.02f));
      // The note of what is on names the schedule's own light, not the point the sunrise is at.
      assert(valid_resume(note) && note.light_on == 1 && note.red == f.red && note.green == f.green && note.blue == f.blue &&
             note.white == f.white && note.brightness == f.brightness && note.color_brightness == f.color_brightness);
      r.run(MIN);
      assert(v.white > 0.0f && v.white < f.white && v.blue > 0.06f && !at_its_own(r));
      r.run(MIN + 1000);
      assert(at_its_own(r));
      const int calls = r.light.calls;
      r.run(3 * MIN);
      assert(r.light.calls == calls && at_its_own(r) && r.player.playing);   // and there it stays
      off(r);
      // Given another light on the way (a brightness button, an app): it is left as it was put.
      r.tick(3, 6, 0, 801); r.run(MIN);
      r.light.make_call().set_brightness(0.9f).set_rgb(0.0f, 1.0f, 0.0f).perform();
      const int mine = r.light.calls;
      r.run(4 * MIN);
      assert(r.light.calls == mine && v.brightness == 0.9f && v.green == 1.0f && v.red == 0.0f);
      assert(valid_resume(note) && note.brightness == 0.9f && note.green == 1.0f && note.red == 0.0f);
      off(r);
      // Turned off on the way: it stays off.
      r.tick(4, 6, 0, 802); r.run(MIN);
      r.light.turn_off().perform();
      r.run(4 * MIN);
      assert(!v.is_on());
      off(r);
      // Without the flag: one slow fade in the schedule's own colour, as before.
      assert(r.controller.set_schedule_sunrise(0, false));
      r.tick(5, 6, 0, 803); r.run(100);
      const int plain = r.light.calls;
      assert(at_its_own(r) && r.light.last_transition == 4 * MIN);
      r.run(5 * MIN);
      assert(r.light.calls == plain);
      off(r);
      // The flag without a slow start does nothing.
      assert(r.controller.set_schedule_fades(0, 0, 0) && r.controller.set_schedule_sunrise(0, true));
      r.tick(6, 6, 0, 804); r.run(100);
      const int quick = r.light.calls;
      assert(at_its_own(r) && r.light.last_transition == 1000);
      r.run(5 * MIN);
      assert(r.light.calls == quick && at_its_own(r));
      off(r);
      // Started by hand, the favourite has no sunrise either.
      assert(r.controller.set_schedule_fades(0, 4, 0));
      assert(r.controller.play(r.controller.schedule_store().entries[0].slot)); r.run(100);
      const int by_hand = r.light.calls;
      assert(at_its_own(r));
      r.run(5 * MIN);
      assert(r.light.calls == by_hand);
      off(r);
    }
    {
      // A power cut two minutes into the four: picked up, the sunrise goes on from half-way (not from red again),
      // after a short fade to that point, and ends when it would have.
      Rig r; r.controller.set_power_lost(true); r.run(7000);
      assert(r.controller.schedule_sunrise(0) && r.controller.schedule_fade_in(0) == 4);
      r.tick(7, 6, 2, 805); r.run(100);
      const auto &v = r.light.remote_values;
      std::printf("sunrise: picked up at %.2f %.2f %.2f b%.3f over %u ms\n", v.red, v.green, v.blue, v.brightness, static_cast<unsigned>(r.light.last_transition));
      assert(r.player.playing && v.is_on() && v.red == 1.0f && v.green > 1.0f / 3.0f && v.green < 2.0f / 3.0f && v.white == 0.0f);
      assert(near(v.brightness, f.brightness * std::sqrt(0.5f), 0.02f) && r.light.last_transition == 1000);
      r.run(2 * MIN - 6000);
      assert(!at_its_own(r) && v.white > 0.0f);
      r.run(7000);
      assert(at_its_own(r));
      off(r);
      // Picked up after its slow start is over: the schedule's own light, no sunrise.
      Rig late; late.controller.set_power_lost(true); late.run(7000);
      late.tick(1, 6, 9, 806); late.run(100);
      const int calls = late.light.calls;
      assert(late.player.playing && at_its_own(late));
      late.run(5 * MIN);
      assert(late.light.calls == calls);
      off(late);
    }
    {
      // A rainbow has no sunrise.
      preferences = Preferences{};
      Rig r; put(r, true); r.run(7000);
      assert(r.controller.set_schedule_fades(0, 4, 0) && r.controller.set_schedule_sunrise(0, true));
      r.tick(2, 6, 0, 810); r.run(100);
      const int calls = r.light.calls;
      assert(r.light.remote_values.is_on() && r.light.remote_values.blue == 1.0f);
      r.run(5 * MIN);
      assert(r.light.calls == calls);
    }
    std::printf("sunrise: ok\n");
  }
  return 0;
}
