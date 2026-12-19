// What must hold across a snooze, a restart, a long uptime and an update back and forth:
// - a wake alarm that ran "once" can be snoozed, and a snoozed alarm comes back as the alarm it was;
// - schedule_alarm changes the alarm settings of a plan and nothing else in it;
// - a restart in the middle of a slow start of the light (plain, or with a sunrise's colours) goes on from where it
//   was, and a snoozed alarm survives a restart;
// - the night-light and brightness buttons during a sunrise leave the schedule's own colour, not one of the way;
// - schedule options changed by an earlier build (after a roll-back) count after the next update;
// - the selection is written to a small record of its own, and an earlier record's selection is taken over once;
// - the main loop does not ask the player for its address on every pass;
// - a favourite saved as a preset ends a schedule's slow sound as any other favourite does.
// Built at several values of the millisecond clock (HATCH_TEST_CLOCK_BASE): every check holds at any uptime.
#include "hatch_plus.h"
#include "ring_model.h"
#include "timers.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>
using namespace esphome;
using namespace esphome::hatch_plus;
namespace fx = esphome::hatch_night_light::effects;
static const uint32_t MIN = 60000;
static bool near(float a, float b, float d = 0.02f) { return std::fabs(a - b) < d; }

// The stored records keep their sizes and the places of the bytes that have two names.
static_assert(sizeof(LegacyFavorite) == 288 && sizeof(Favorite) == 492 && sizeof(FavoriteStore) == 4928, "favourite records");
static_assert(sizeof(ResumeRecord) == 304 && sizeof(ResumeCarry) == 328 && sizeof(RoutineResume) == 20, "restart notes");
static_assert(sizeof(RoutineStep) == 276 && sizeof(PlanRecord) == 572 && sizeof(StepEvents) == 108, "plan records");
static_assert(sizeof(ScheduleStore) == 72 && sizeof(ScheduleFades) == 20 && sizeof(ScheduleExtras) == 36 && sizeof(LegacyScheduleExtras) == 28, "schedule records");
static_assert(sizeof(NoteTime) == 24 && sizeof(MinuteMark) == 16 && sizeof(NightLightStore) == 28, "small records");
static_assert(sizeof(RunNote) == 16, "the run note has no padding");
static_assert(sizeof(ScheduleNote) == 15 * 4 && sizeof(SelectionRecord) == 8 && sizeof(ExtrasStamp) == 8 + 4 * SCHEDULE_COUNT, "new records have no padding");

// The memory a restart keeps (not a power cut), and the wall clock.
static ResumeRecord note;
static RoutineResume routine_note;
static NoteTime note_time;
static ScheduleNote schedule_note;
static RunNote run_note;
static uint64_t wall_base = 0;   // 0: the wall clock is not known
static int uri_reads = 0;
static void forget_notes() {
  std::memset(&note, 0, sizeof(note)); std::memset(&routine_note, 0, sizeof(routine_note));
  std::memset(&note_time, 0, sizeof(note_time)); std::memset(&schedule_note, 0, sizeof(schedule_note));
  std::memset(&run_note, 0, sizeof(run_note));
}
struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock;
  text::Text text;
  hatch_display::HatchDisplay display;
  hatch_night_light::HatchNightLight effects;
  HatchPlus controller;
  explicit Rig(bool orderly = false) {
    controller.set_resume_store(&note); controller.set_routine_resume_store(&routine_note);
    controller.set_note_time_store(&note_time); controller.set_schedule_note_store(&schedule_note);
    controller.set_run_note_store(&run_note);
    controller.set_wall_clock([]() { return wall_base != 0 ? wall_base + clock_ms : 0; });
    controller.set_orderly_restart(orderly);
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    controller.set_night_light(&effects);
    controller.set_stock_interaction(true);
    controller.set_resume_uri([this]() { ++uri_reads; return player.playing ? player.uri : std::string(); });
    controller.add_button("touch", "next", "stop");
    controller.add_button("night", "night_light", "none");
    controller.add_button("brightness_up", "brightness_up", "none");
    controller.setup();
  }
  // (As on the Hatch, the wall clock counts from when the clock has been set since the start.)
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 20) { clock_ms += 20; if (wall_base != 0 && !controller.clock_set()) controller.mark_clock_set(); if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  void tick(int day, int h, int m, uint32_t date) { controller.minute_tick(day, h, m, date); }
  void tap(const char *name) { controller.button_event(name, true); run(60); controller.button_event(name, false); run(100); }
};
// The schedule's favourite: a light blue at 30 %, a card sound at half volume.
static Favorite fav(const char *uri = "hatch-library:///wake.wav") {
  FavoriteSpec s;
  s.light_on = true; s.rgbw[0] = 40; s.rgbw[1] = 200; s.rgbw[2] = 255; s.rgbw[3] = 0;
  s.brightness = 0.3f; s.volume = 0.5f; s.uri = uri; s.name = "Wake";
  Favorite f{};
  assert(favorite_from_spec(s, f));
  return f;
}
static bool is_own_light(const Rig &r) {
  const Favorite f = fav();
  const auto &v = r.light.remote_values;
  return v.on && v.red == f.red && v.green == f.green && v.blue == f.blue && v.white == f.white &&
         v.brightness == f.brightness && v.color_brightness == f.color_brightness;
}
// One schedule in entry 0: every day at 06:00, `minutes` long; with `plan`, its favourite gets that plan.
static void schedule(Rig &r, int minutes, const RoutinePlan *plan = nullptr) {
  ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
  ring::When w; w.days = 127; w.hour = 6; w.minute = 0; w.minutes = minutes;
  assert(ring::schedule_put(st, -1, fav(), w) == ring::Result::OK);
  const int slot = st.schedules.entries[0].slot;
  if (plan != nullptr) assert(r.controller.replace_routine(st.favorites, st.schedules, slot, *plan));
  else assert(r.controller.replace_stores(st.favorites, st.schedules));
}
static RoutinePlan alarm_plan(int snooze) {
  RoutinePlan p{};
  p.wake_alarm = 1; p.snooze_minutes = static_cast<uint8_t>(snooze);
  if (snooze > 0) p.first.tap = StepTap::SNOOZE;
  return p;
}
static void fresh(uint32_t at) { preferences = Preferences{}; clock_ms = at; forget_notes(); wall_base = 0; }

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  // A manual play of the same favorite as a schedule must stay manual after a restart.
  for (bool scheduled : {false, true}) {
    fresh(15000);
    RoutinePlan plan{};
    plan.extra_count = 1;
    plan.first.end = StepEnd::TIMER; plan.first.seconds = 120; plan.first.tap = StepTap::NEXT;
    auto &second = plan.extra[0];
    second.light_on = 1; second.rgbw[3] = 255; second.brightness = 80;
    assert(set_step_event(plan, 1, "lights_out"));
    std::vector<RoutineStepEvent> events;
    Trigger<RoutineStepEvent> trigger;
    trigger.callbacks.push_back([&](RoutineStepEvent e) { events.push_back(e); });
    {
      Rig r; schedule(r, 30, &plan);
      r.controller.add_step_trigger(&trigger);
      r.run(7000);
      if (scheduled) r.tick(2, 6, 0, 100);
      else assert(r.controller.play(r.controller.schedule_store().entries[0].slot));
      r.run(30000);
      assert(r.player.playing && valid_resume(note) && events.size() == 1 && events.front().schedule == scheduled);
    }
    {
      Rig r;
      r.controller.add_step_trigger(&trigger);
      r.run(12000);
      assert(r.controller.routine_step() == 0 && events.size() == 1);
      r.run(110000);
      assert(events.size() == 2 && events.back().step == 2 && events.back().event == "lights_out");
      assert(events.back().schedule == scheduled);
    }
  }
  {  // The two kinds of moment, at this uptime and across the clock's wrap.
    Since since; Deadline deadline;
    const uint32_t now = millis();
    assert(!since.for_at_least(now, 0) && !deadline.due(now) && !deadline.waiting(now));   // not set: neither long ago nor still to come
    since.start(now); deadline.arm(now + 500);
    assert(since.for_at_least(now, 0) && !since.for_at_least(now + 99, 100) && since.for_at_least(now + 100, 100));
    assert(deadline.waiting(now) && deadline.waiting(now + 499) && deadline.due(now + 500) && !deadline.waiting(now + 500));
    since.start(UINT32_MAX - 10); deadline.arm(5);
    assert(since.for_at_least(20, 30) && !since.for_at_least(20, 32) && deadline.waiting(UINT32_MAX - 3) && deadline.due(6));
    since.clear(); deadline.clear();
    assert(!since.for_at_least(now + 1000, 1) && !deadline.due(now + 1000));
    std::printf("moments: ok\n");
  }
  {  // A wake alarm that runs once: it pauses itself as it starts, and can be snoozed all the same, more than once.
    fresh(10000);
    Rig r; const RoutinePlan plan = alarm_plan(9); schedule(r, 30, &plan);
    assert(r.controller.set_schedule_options(0, 0, true));
    r.run(7000);
    r.tick(2, 6, 0, 100); r.run(8000);
    assert(r.player.playing && r.controller.schedule_store().entries[0].paused == 1);
    assert(r.controller.snooze_minutes() == 9);
    r.tap("touch"); r.run(5000);
    assert(!r.player.playing && !r.light.remote_values.on && r.controller.snooze_minutes() == 0);
    // Saving something else from the page meanwhile leaves the snooze (the schedule was paused before it, not by this).
    assert(r.controller.replace_stores(r.controller.favorite_store(), r.controller.schedule_store()));
    r.run(9 * MIN);
    assert(r.player.playing && is_own_light(r) && r.controller.snooze_minutes() == 9);
    r.tap("touch"); r.run(5000);
    assert(!r.player.playing);
    r.run(9 * MIN);
    assert(r.player.playing && r.controller.snooze_minutes() == 9);
    // Paused by hand while it is snoozed: it does not come back.
    r.tap("touch"); r.run(5000);
    {
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      st.schedules.entries[0].paused = 0;
      assert(r.controller.replace_stores(st.favorites, st.schedules));   // switched on again: still snoozed
      st.schedules.entries[0].paused = 1;
      assert(r.controller.replace_stores(st.favorites, st.schedules));   // and paused: the snooze is over
    }
    r.run(10 * MIN);
    assert(!r.player.playing && !r.light.remote_values.on);
    std::printf("once and snooze: ok\n");
  }
  {  // A step's event says whether a schedule began the run: the same favourite played by hand says it did not.
    fresh(15000);
    RoutinePlan plan{};
    assert(set_step_event(plan, 0, "lights_out"));
    Rig r; schedule(r, 30, &plan);
    Trigger<RoutineStepEvent> trigger; std::vector<std::string> sent;
    trigger.callbacks.push_back([&](RoutineStepEvent e) {
      sent.push_back(e.event + ":" + std::to_string(e.step) + "/" + std::to_string(e.steps) + (e.schedule ? ":schedule" : ":hand"));
    });
    r.controller.add_step_trigger(&trigger);
    r.run(7000);
    r.tick(2, 6, 0, 100); r.run(8000);
    assert(r.player.playing && sent == std::vector<std::string>{"lights_out:1/1:schedule"});
    assert(r.controller.play(r.controller.schedule_store().entries[0].slot));
    r.run(1000);
    assert(sent.size() == 2 && sent.back() == "lights_out:1/1:hand");
    // A favourite without a plan is its only step, and sends its event as one, with what it sets.
    fresh(15000);
    Rig plain; schedule(plain, 30);
    std::vector<RoutineStepEvent> got;
    Trigger<RoutineStepEvent> again;
    again.callbacks.push_back([&](RoutineStepEvent e) { got.push_back(e); });
    plain.controller.add_step_trigger(&again);
    plain.run(7000);
    plain.tick(2, 6, 0, 100); plain.run(8000);
    const Favorite &f = plain.controller.favorite_store().favorites[plain.controller.schedule_store().entries[0].slot];
    assert(plain.player.playing && got.size() == 1 && got[0].event.empty() && got[0].step == 1 && got[0].steps == 1);
    assert(got[0].schedule && got[0].routine == f.name && got[0].sound == sound_of(f) && got[0].end == "hold");
    // Played by hand with a length of its own (Home Assistant's favorite_timer), it says it ends after that time.
    const int slot = plain.controller.schedule_store().entries[0].slot;
    assert(plain.controller.set_favorite_timer(slot, 20) && plain.controller.play(slot));
    plain.run(1000);
    assert(got.size() == 2 && !got[1].schedule && got[1].end == "timer" && got[1].seconds == 1200);
    std::printf("step events: ok\n");
  }
  {  // A snoozed alarm comes back as the alarm it was: its light at once, its sound at its volume, its end kept.
    fresh(20000);
    Rig r; const RoutinePlan plan = alarm_plan(9); schedule(r, 30, &plan);
    assert(r.controller.set_schedule_fades(0, 10, 0) && r.controller.set_schedule_options(0, 5, false) && r.controller.set_schedule_sunrise(0, true));
    r.run(7000);
    r.tick(2, 6, 0, 100);
    const uint32_t started = clock_ms;
    r.run(12 * MIN);                                    // the sunrise and the slow sound are over
    assert(r.player.playing && is_own_light(r) && near(r.player.volume, 0.5f));
    r.tap("touch"); r.run(5000);
    assert(!r.player.playing && !r.light.remote_values.on);
    r.run(9 * MIN - 5000);
    // Back: the light is the schedule's own, in a second (not over ten minutes, and not a sunrise from red).
    assert(r.player.playing && is_own_light(r) && r.light.last_transition == 1000);
    assert(r.controller.routine_step() == 0 && r.controller.snooze_minutes() == 9);
    r.run(4000);
    assert(near(r.player.volume, 0.5f));               // not a tenth of it, on a five-minute way up
    r.run(60000);
    assert(is_own_light(r) && near(r.player.volume, 0.5f));
    // Its end is where it was: thirty minutes after the schedule's start.
    const uint32_t left = r.controller.off_in_ms(), due = 30 * MIN - (clock_ms - started);
    assert(left > due - 1000 && left < due + 1000);
    r.run(left + 5000);
    assert(!r.player.playing && !r.light.remote_values.on);
    std::printf("back from a snooze: ok\n");
  }
  {  // Snoozed near its end: it still sounds for a minute. And one of two steps comes back at the step it was at.
    fresh(30000);
    {
      Rig r; const RoutinePlan plan = alarm_plan(9); schedule(r, 10, &plan);
      r.run(7000); r.tick(2, 6, 0, 100); r.run(8 * MIN);
      r.tap("touch"); r.run(9 * MIN + 3000);
      assert(r.player.playing && r.controller.off_in_ms() > 50000 && r.controller.off_in_ms() <= 60000);
      r.run(63000); assert(!r.player.playing);
    }
    fresh(40000);
    {
      RoutinePlan plan{};
      plan.wake_alarm = 1; plan.snooze_minutes = 5; plan.extra_count = 1;
      plan.first.end = StepEnd::TIMER; plan.first.seconds = 120; plan.first.tap = StepTap::NEXT;
      auto &second = plan.extra[0];
      second.timing.tap = StepTap::SNOOZE;
      second.light_on = 1; second.rgbw[3] = 255; second.brightness = 80; second.volume = 70; second.repeat = 1;
      std::snprintf(second.uri, sizeof(second.uri), "hatch-library:///alarm.wav");
      Rig r; schedule(r, 0, &plan);
      r.run(7000); r.tick(2, 6, 0, 100); r.run(3 * MIN);
      assert(r.controller.routine_step() == 1 && r.player.uri == "hatch-library:///alarm.wav");
      r.tap("touch"); r.run(5000);
      assert(!r.player.playing && r.controller.routine_step() == -1);
      r.run(5 * MIN);
      assert(r.controller.routine_step() == 1 && r.player.playing && r.player.uri == "hatch-library:///alarm.wav");
      assert(near(r.light.remote_values.brightness, 0.8f) && r.light.remote_values.white == 1.0f && near(r.player.volume, 0.7f));
    }
    std::printf("snooze near the end, and in a later step: ok\n");
  }
  {  // schedule_alarm on a plan made on the page: the alarm settings change, the rest of the plan stays.
    fresh(50000);
    RoutinePlan plan{};
    plan.child_lock = 1; plan.wait_if_playing = 1; plan.extra_count = 2;
    plan.first.end = StepEnd::TIMER; plan.first.seconds = 600; plan.first.tap = StepTap::NEXT; plan.first.light_fade_seconds = 30;
    for (int i = 0; i < 2; i++) {
      auto &step = plan.extra[i];
      step.light_on = 1; step.rgbw[i] = 255; step.brightness = 60; step.volume = 40; step.repeat = 1; step.effect = EFFECT_CANDLE;
      std::snprintf(step.uri, sizeof(step.uri), "hatch-library:///step%d.wav", i);
    }
    plan.extra[0].timing.end = StepEnd::TIMER; plan.extra[0].timing.seconds = 300; plan.extra[0].timing.tap = StepTap::IGNORE;
    plan.extra[1].timing.light_fade_seconds = 5;
    Rig r; schedule(r, 0, &plan);
    const int slot = r.controller.schedule_store().entries[0].slot;
    const auto read = [&]() { RoutinePlan p{}; assert(r.controller.load_routine(r.controller.favorite_store().favorites[slot], p)); return p; };
    const auto rest_kept = [&](const RoutinePlan &p) {
      return p.child_lock == 1 && p.wait_if_playing == 1 && p.extra_count == 2 && p.first.end == StepEnd::TIMER && p.first.seconds == 600 &&
             p.first.tap == StepTap::NEXT && p.first.light_fade_seconds == 30 && p.extra[0].timing.end == StepEnd::TIMER &&
             p.extra[0].timing.seconds == 300 && p.extra[0].timing.tap == StepTap::IGNORE && p.extra[1].timing.light_fade_seconds == 5 &&
             p.extra[0].effect == EFFECT_CANDLE && p.extra[1].rgbw[1] == 255 && std::string(p.extra[1].uri) == "hatch-library:///step1.wav";
    };
    assert(r.controller.set_schedule_alarm(0, true, 9));
    RoutinePlan p = read();
    assert(rest_kept(p) && p.wake_alarm == 1 && p.snooze_minutes == 9 && p.extra[1].timing.tap == StepTap::SNOOZE);
    const int saves = preferences.saves;
    assert(r.controller.set_schedule_alarm(0, true, 9) && preferences.saves == saves);   // as it is: nothing written
    assert(r.controller.set_schedule_alarm(0, true, 0));
    p = read();
    assert(rest_kept(p) && p.wake_alarm == 1 && p.snooze_minutes == 0 && p.extra[1].timing.tap == StepTap::FAVORITE);
    assert(r.controller.set_schedule_alarm(0, true, 5) && r.controller.set_schedule_alarm(0, false, 0));
    p = read();
    assert(rest_kept(p) && p.wake_alarm == 0 && p.snooze_minutes == 0 && p.extra[1].timing.tap == StepTap::FAVORITE);
    assert(!r.controller.set_schedule_alarm(0, true, 61) && !r.controller.set_schedule_alarm(1, true, 5));
    std::printf("schedule_alarm keeps the plan: ok\n");
  }
  {  // A restart in the middle of a plain slow start: the light goes on from where it was.
    fresh(60000);
    {
      Rig r; schedule(r, 60);
      assert(r.controller.set_schedule_fades(0, 10, 0));
      r.run(7000); r.tick(2, 6, 0, 100);
      assert(r.light.last_transition == 10 * MIN);
      r.run(4 * MIN);
      assert(valid_resume(note) && valid_schedule_note(schedule_note) && schedule_note.base_check == note.check);
      assert(schedule_note.light_ms == 10 * MIN && schedule_note.light_sunrise == 0 && schedule_note.snooze_set == 0);
      assert(schedule_note.light_gone_ms > 4 * MIN - 2000 && schedule_note.light_gone_ms <= 4 * MIN);
    }
    {
      Rig r;                                            // a crash: the memory is as it was
      r.light.remote_values = {true, fav().red, fav().green, fav().blue, fav().white, fav().brightness, fav().color_brightness};   // ESPHome puts the light back: all the way up
      r.light.current_values = r.light.remote_values;
      r.controller.loop();
      // Held at once where it had got to: two fifths of the way in light is well under the full brightness.
      assert(r.light.remote_values.on && r.light.remote_values.green == fav().green && r.light.last_transition == 0);
      assert(r.light.remote_values.brightness > 0.15f && r.light.remote_values.brightness < 0.22f);
      r.run(6200);
      // And on from there, over the six minutes it had left: not up in a second.
      assert(is_own_light(r) && r.light.last_transition > 6 * MIN - 3000 && r.light.last_transition <= 6 * MIN);
      assert(r.player.playing);
      r.run(2000);
      assert(valid_schedule_note(schedule_note) && schedule_note.light_ms == 10 * MIN && schedule_note.light_gone_ms > 4 * MIN);   // a second restart finds it too
      r.run(7 * MIN);
      assert(is_own_light(r) && (!valid_schedule_note(schedule_note) || schedule_note.light_ms == 0));   // over: nothing more to note
    }
    {  // A light changed by hand during the slow start is nobody's slow start any more.
      fresh(70000);
      Rig r; schedule(r, 60);
      assert(r.controller.set_schedule_fades(0, 10, 0));
      r.run(7000); r.tick(2, 6, 0, 100); r.run(MIN);
      assert(valid_schedule_note(schedule_note));
      r.light.make_call().set_brightness(0.9f).perform();
      r.run(1500);
      assert(valid_resume(note) && !valid_schedule_note(schedule_note));
    }
    std::printf("restart in a slow start: ok\n");
  }
  {  // The same in a sunrise: its colours go on, and it still ends at the schedule's own light.
    fresh(80000);
    light::Values before;
    {
      Rig r; schedule(r, 60);
      assert(r.controller.set_schedule_fades(0, 10, 0) && r.controller.set_schedule_sunrise(0, true));
      r.run(7000); r.tick(2, 6, 0, 100); r.run(4 * MIN);
      before = r.light.remote_values;
      assert(!is_own_light(r) && before.red == 1.0f && before.blue < 0.2f);   // on its way: orange
      assert(valid_schedule_note(schedule_note) && schedule_note.light_sunrise == 1 && schedule_note.light_ms == 10 * MIN);
      assert(note.red == fav().red && note.brightness == fav().brightness);    // the note of the light says where it is going
    }
    {
      wall_base = 1800000000000ULL;
      Rig r;
      r.light.remote_values = r.light.current_values = before;   // ESPHome puts back the last point it was sent to
      r.run(6200);
      const auto &v = r.light.remote_values;
      assert(v.on && !is_own_light(r) && v.red == 1.0f && v.blue < 0.3f && v.brightness < fav().brightness);
      r.run(3 * MIN);
      assert(!is_own_light(r));
      r.run(3 * MIN + 10000);
      assert(is_own_light(r));
      wall_base = 0;
    }
    std::printf("restart in a sunrise: ok\n");
  }
  {  // A snoozed alarm survives a restart: a crash (the memory), an update (flash), and comes back when it was due.
    fresh(90000);
    const RoutinePlan plan = alarm_plan(9);
    uint32_t snoozed_at = 0;
    {
      Rig r; schedule(r, 30, &plan);
      r.run(7000); r.tick(2, 6, 0, 100); r.run(MIN);
      r.tap("touch"); snoozed_at = clock_ms; r.run(2 * MIN);
      assert(!valid_resume(note) && valid_schedule_note(schedule_note) && schedule_note.snooze_set == 1 && schedule_note.snooze_schedule == 0);
      assert(schedule_note.snooze_left_ms > 7 * MIN - 2000 && schedule_note.snooze_left_ms < 7 * MIN + 1000);
    }
    {
      Rig r;                                            // a crash
      r.run(6200);
      assert(!r.player.playing && !r.light.remote_values.on);
      r.run(snoozed_at + 9 * MIN - clock_ms - 3000);
      assert(!r.player.playing);
      r.run(8000);
      assert(r.player.playing && is_own_light(r) && r.controller.snooze_minutes() == 9);
      const uint32_t left = r.controller.off_in_ms(), due = 30 * MIN - (clock_ms - snoozed_at) - MIN;
      assert(left > due - 3000 && left < due + 3000);   // its own end, where it was
      r.run(3000);
      assert(!valid_schedule_note(schedule_note) || schedule_note.snooze_set == 0);
      // An update while it is snoozed again: the note goes through flash, the memory comes up empty.
      r.tap("touch"); snoozed_at = clock_ms; r.run(MIN);
      wall_base = 1800000000000ULL; r.run(2000);
      r.tap("touch");                                   // (a tap while snoozed changes nothing)
      r.run(2000);
    }
    {
      // Snoozed before the wall clock was known: the wait is counted from the note.
      Rig probe; probe.run(6200); assert(!probe.player.playing);
      probe.controller.on_shutdown();
    }
    forget_notes();
    {
      Rig r(true);
      r.run(6200);
      assert(!r.player.playing);
      r.run(snoozed_at + 9 * MIN - clock_ms + 10000);
      assert(r.player.playing && r.controller.snooze_minutes() == 9);
      // Snoozed with the wall clock known, and a restart that takes two minutes: back when it was due by that clock.
      r.tap("touch"); r.run(MIN);
      assert(valid_schedule_note(schedule_note) && schedule_note_snooze_wall(schedule_note) != 0);
      r.controller.on_shutdown();
    }
    forget_notes();
    wall_base += 2 * MIN;
    {
      Rig r(true);
      r.run(6200); assert(!r.player.playing);
      r.run(6 * MIN - 6200 - 5000); assert(!r.player.playing);   // 1 + 2 + 6 minutes: nine by the wall clock
      r.run(10000); assert(r.player.playing);
    }
    wall_base = 0;
    std::printf("snooze across a restart: ok\n");
  }
  {  // The night-light button in the middle of a sunrise covers, and gives back, the schedule's own light.
    fresh(100000);
    {
      Rig r; schedule(r, 60);
      assert(r.controller.set_schedule_fades(0, 10, 0) && r.controller.set_schedule_sunrise(0, true));
      r.run(7000); r.tick(2, 6, 0, 100); r.run(4 * MIN);
      assert(!is_own_light(r));
      r.tap("night"); r.run(2000);
      assert(r.light.remote_values.white == 1.0f && r.light.remote_values.color_brightness == 0.0f);
      r.run(MIN);
      r.tap("night"); r.run(2000);
      assert(is_own_light(r));                          // not the orange it was passing through
      r.run(8 * MIN); assert(is_own_light(r));
    }
    fresh(110000);
    {  // A brightness button: the schedule's own colour, at the brightness the sunrise had reached, moved by the button.
      Rig r; schedule(r, 60);
      assert(r.controller.set_schedule_fades(0, 10, 0) && r.controller.set_schedule_sunrise(0, true));
      r.run(7000); r.tick(2, 6, 0, 100); r.run(4 * MIN);
      const float reached = r.light.remote_values.brightness;
      assert(!is_own_light(r) && reached < fav().brightness);
      r.tap("brightness_up");
      const auto &v = r.light.remote_values;
      assert(v.on && v.red == fav().red && v.green == fav().green && v.blue == fav().blue && v.color_brightness == fav().color_brightness);
      assert(near(v.brightness, reached + 0.01f, 0.011f) && v.brightness > reached);
      const float set = v.brightness;
      r.run(8 * MIN);
      assert(r.light.remote_values.brightness == set && r.light.remote_values.green == fav().green);   // the sunrise is over: it stays as it was put
    }
    std::printf("buttons in a sunrise: ok\n");
  }
  {  // Options changed by an earlier build after a roll-back count after the next update.
    fresh(120000);
    {
      Rig r; schedule(r, 30);
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      ring::When w; w.days = 127; w.hour = 7; w.minute = 0; w.minutes = 20;
      assert(ring::schedule_put(st, -1, fav("hatch-library:///second.wav"), w) == ring::Result::OK);
      assert(r.controller.replace_stores(st.favorites, st.schedules));
      assert(r.controller.set_schedule_options(0, 4, false) && r.controller.set_schedule_skip(0, 2) && r.controller.set_schedule_sunrise(0, true));
      assert(r.controller.set_schedule_sunrise(1, true));
    }
    {  // Nothing happened in between: as it was.
      Rig r; const auto &x = r.controller.schedule_extras();
      assert(x.sound_in[0] == 4 && x.skip[0] == 2 && x.sunrise[0] == 1 && x.sunrise[1] == 1);
    }
    {
      // The earlier build, on the same flash: it reads and writes its own record (which this build keeps current),
      // changes "skip" on the first schedule, and gives the second another time. It has nothing of the second's to
      // take off in its record, and knows nothing of the sunrise.
      LegacyScheduleExtras theirs;
      std::memcpy(&theirs, preferences.disk.at(LEGACY_EXTRAS_STORAGE_KEY).data(), sizeof(theirs));
      assert(valid_legacy_schedule_extras(theirs) && theirs.sound_in[0] == 4 && theirs.skip[0] == 2);
      theirs.skip[0] = 5;
      const auto *bytes = reinterpret_cast<const uint8_t *>(&theirs);
      preferences.disk[LEGACY_EXTRAS_STORAGE_KEY].assign(bytes, bytes + sizeof(theirs));
      ScheduleStore schedules;
      std::memcpy(&schedules, preferences.disk.at(SCHEDULE_STORAGE_KEY).data(), sizeof(schedules));
      assert(schedules.entries[1].used && schedules.entries[1].hour == 7);
      schedules.entries[1].hour = 19;
      bytes = reinterpret_cast<const uint8_t *>(&schedules);
      preferences.disk[SCHEDULE_STORAGE_KEY].assign(bytes, bytes + sizeof(schedules));
    }
    {
      Rig r; const auto &x = r.controller.schedule_extras();
      assert(x.skip[0] == 5 && x.sound_in[0] == 4);      // what the earlier build set is what counts
      assert(x.sunrise[0] == 1);                         // still the same schedule: its sunrise stays
      assert(x.sunrise[1] == 0);                         // another schedule now: the sunrise was not given for it
    }
    {
      Rig r; const auto &x = r.controller.schedule_extras();   // and that is stored
      assert(x.skip[0] == 5 && x.sunrise[0] == 1 && x.sunrise[1] == 0);
      LegacyScheduleExtras mirror;
      std::memcpy(&mirror, preferences.disk.at(LEGACY_EXTRAS_STORAGE_KEY).data(), sizeof(mirror));
      assert(mirror.skip[0] == 5);
    }
    // A Hatch that ran a build which wrote only the new record: its old record is from before, and must not win.
    fresh(130000);
    {
      ScheduleExtras newer{}; newer.skip[0] = 1; newer.sunrise[0] = 1;
      LegacyScheduleExtras stale{}; stale.skip[0] = 3; stale.once[2] = 1;
      // (Options are kept for the entries that hold a schedule: here the first and the third.)
      ScheduleStore two{};
      for (int i : {0, 2}) { auto &e = two.entries[i]; e.used = 1; e.days = 127; e.hour = 6 + i; e.slot = 9 - i; }
      const auto *a = reinterpret_cast<const uint8_t *>(&newer); const auto *b = reinterpret_cast<const uint8_t *>(&stale);
      const auto *c = reinterpret_cast<const uint8_t *>(&two);
      preferences.disk[EXTRAS_STORAGE_KEY].assign(a, a + sizeof(newer));
      preferences.disk[LEGACY_EXTRAS_STORAGE_KEY].assign(b, b + sizeof(stale));
      preferences.disk[SCHEDULE_STORAGE_KEY].assign(c, c + sizeof(two));
      preferences.exists = true;
      Rig r; const auto &x = r.controller.schedule_extras();
      assert(x.skip[0] == 1 && x.sunrise[0] == 1 && x.once[2] == 0);
      LegacyScheduleExtras mirror;
      std::memcpy(&mirror, preferences.disk.at(LEGACY_EXTRAS_STORAGE_KEY).data(), sizeof(mirror));
      assert(mirror.skip[0] == 1 && mirror.once[2] == 0 && preferences.disk.count(EXTRAS_STAMP_KEY) == 1);   // brought in step at once
    }
    std::printf("options after a roll-back: ok\n");
  }
  {  // The selection's own record: an earlier record's selection is taken over, and a tap no longer writes the favourites.
    fresh(140000);
    {
      auto old = std::make_unique<FavoriteStore>();
      old->favorites[0] = fav(); old->favorites[1] = fav("hatch-library:///two.wav"); old->favorites[2] = fav("hatch-library:///three.wav");
      old->selected = 1;
      const auto *bytes = reinterpret_cast<const uint8_t *>(old.get());
      preferences.disk[STORAGE_KEY].assign(bytes, bytes + sizeof(FavoriteStore)); preferences.exists = true;
    }
    const auto favourites_on_disk = preferences.disk.at(STORAGE_KEY);
    {
      Rig r;
      assert(r.controller.current_favorite() == 1 && preferences.disk.count(SELECTION_STORAGE_KEY) == 0);
      assert(r.controller.play(2)); r.run(6000);
      assert(preferences.disk.at(STORAGE_KEY) == favourites_on_disk);   // the 5 KB record was not written for it
      SelectionRecord stored;
      std::memcpy(&stored, preferences.disk.at(SELECTION_STORAGE_KEY).data(), sizeof(stored));
      assert(stored.version == SELECTION_VERSION && stored.selected == 2);
    }
    { Rig r; assert(r.controller.current_favorite() == 2); }
    {
      // An earlier build (after a roll-back) erased the favourite this record names: the favourites record's own
      // selection stands.
      auto changed = std::make_unique<FavoriteStore>();
      std::memcpy(changed.get(), favourites_on_disk.data(), sizeof(FavoriteStore));
      changed->favorites[2] = Favorite{}; changed->selected = 0;
      const auto *bytes = reinterpret_cast<const uint8_t *>(changed.get());
      preferences.disk[STORAGE_KEY].assign(bytes, bytes + sizeof(FavoriteStore));
      Rig r; assert(r.controller.current_favorite() == 0);
      // A whole-record save (a favourite erased) carries the selection in both.
      assert(r.controller.play(1)); r.run(6000);
      assert(r.controller.erase(1) && r.controller.current_favorite() == -1);
    }
    { Rig r; assert(r.controller.current_favorite() == -1); }
    std::printf("selection record: ok\n");
  }
  {  // With a schedule's sound playing, the player is asked what plays a few times a second, not on every pass.
    fresh(150000);
    Rig r; schedule(r, 60);
    r.run(7000); r.tick(2, 6, 0, 100); r.run(10000);
    assert(r.player.playing);
    const int reads = uri_reads, effect_reads = r.effects.reads;
    r.run(10000);                                       // 500 passes
    assert(uri_reads - reads <= 60);                    // four a second, and the note once a second
    assert(r.effects.reads - effect_reads <= 20);       // the light's effect: for the note, once a second
    {  // Nor is the light read on every pass while a wind-down takes it down or a sunrise brings it up: a few times a second.
      assert(r.controller.set_schedule_fades(0, 10, 20));
      r.controller.stop(); r.run(4000);
      r.tick(3, 6, 0, 101); r.run(43 * 60000);
      assert(r.controller.scheduler().winding_down());
      const int in_wind_down = r.effects.reads;
      r.run(10000);
      assert(r.effects.reads - in_wind_down <= 60);
      r.controller.stop(); r.run(4000);
      assert(r.controller.set_schedule_sunrise(0, true));
      r.tick(4, 6, 0, 102); r.run(3 * 60000);
      const int in_sunrise = r.effects.reads, calls = r.light.calls;
      r.run(10000);
      assert(r.effects.reads - in_sunrise <= 100 && r.light.calls > calls);     // and its points are still sent
      r.controller.stop(); r.run(4000);
      assert(r.controller.set_schedule_fades(0, 0, 0) && r.controller.set_schedule_sunrise(0, false));
      r.tick(5, 6, 0, 103); r.run(10000);
      assert(r.player.playing);
    }
    // Music from elsewhere over it is still noticed, and the schedule's own sound still comes back after it.
    r.player.uri = "sendspin://group"; r.run(1000);
    r.player.playing = false; r.player.state = media_player::MEDIA_PLAYER_STATE_IDLE; r.player.uri.clear();
    r.run(5000);
    assert(r.player.playing && r.player.uri == "hatch-library:///wake.wav");
    std::printf("loop cost: ok\n");
  }
  {  // A favourite saved as a preset, tapped while a schedule's sound is on its slow way up: that way is over.
    fresh(160000);
    Rig r; schedule(r, 60);
    assert(r.controller.set_schedule_options(0, 10, false));
    r.run(7000); r.tick(2, 6, 0, 100); r.run(2 * MIN);
    const float on_its_way = r.player.volume;
    assert(r.player.playing && on_its_way > 0.05f && on_its_way < 0.3f);
    // A preset at the very volume the sound has reached (so the volume itself gives nothing away).
    r.stock.state = "Rain"; r.text.state = "x";
    assert(r.controller.store_preset(5, "Rain"));
    assert(r.controller.apply_preset(5)); r.run(5000);
    assert(near(r.player.volume, on_its_way, 0.006f));
    r.run(3 * MIN);
    assert(near(r.player.volume, on_its_way, 0.006f));   // it stays where the preset has it
    std::printf("preset over a slow sound: ok\n");
  }
  {  // A wake-up alarm on a schedule that is only a light: the top snoozes it (everything off for the minutes of
     // the snooze, then its light back), and no tone stands in for a sound it never had. A schedule kept as a
     // named preset cannot hold a plan and is refused.
    fresh(170000);
    Rig r;
    {
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      ring::When w; w.days = 127; w.hour = 6; w.minute = 0; w.minutes = 30;
      assert(ring::schedule_put(st, -1, fav(""), w) == ring::Result::OK);
      assert(r.controller.replace_stores(st.favorites, st.schedules));
    }
    assert(r.controller.set_schedule_alarm(0, true, 5));
    r.run(7000); r.tick(2, 6, 0, 100); r.run(20000);
    assert(is_own_light(r) && !r.player.playing && r.controller.snooze_minutes() == 5 && r.controller.snoozed_minutes() == 0);
    r.tap("touch"); r.run(3000);
    assert(!r.light.remote_values.on && !r.player.playing && r.controller.snooze_minutes() == 0 && r.controller.snoozed_minutes() == 5);
    r.run(2 * MIN);
    assert(r.controller.snoozed_minutes() == 3 && !r.light.remote_values.on);
    r.run(3 * MIN + 2000);
    assert(is_own_light(r) && !r.player.playing && r.controller.snooze_minutes() == 5 && r.controller.snoozed_minutes() == 0);
    r.run(30000);
    assert(!r.player.playing && r.player.uri.empty());   // no tone
    r.controller.stop(); r.run(3000);
    // A built-in sound as the page and the app store it (its file on the card) is a card sound like any other.
    {
      ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
      ring::When w; w.days = 127; w.hour = 7; w.minute = 0; w.minutes = 30;
      assert(ring::schedule_put(st, -1, fav("hatch-library:///Rest_Sounds/wav/011_brahms16.wav"), w) == ring::Result::OK);
      assert(r.controller.replace_stores(st.favorites, st.schedules));
    }
    assert(r.controller.set_schedule_alarm(1, true, 9));
    // The same schedule kept as a named preset (a snapshot of the built-in sound select): refused, nothing changed.
    r.stock.state = "Rain"; r.text.state = "x";
    const int slot = r.controller.schedule_store().entries[1].slot;
    assert(r.controller.store_preset(slot, "Rain") && r.controller.favorite_store().favorites[slot].snapshot);
    assert(!r.controller.set_schedule_alarm(1, true, 9));
    std::printf("alarm on a light-only schedule: ok\n");
  }
  {  // The end of a run that a restart interrupted is told: after a crash (the memory) and after an update (flash),
     // "ended" at its own end and "stopped" when it is turned off; a run that did not come back is "stopped". With
     // no line kept (this rig keeps none), a run that comes back is told again with count 0: never a new start.
    const auto said = [](Rig &r) { std::vector<std::string> out; std::string line; while (r.controller.next_schedule_decision(line)) out.push_back(line.substr(line.find(' ') + 1)); return out; };
    const auto told = [](Rig &r) { std::vector<std::string> out; std::string line; while (r.controller.next_schedule_decision(line)) out.push_back(line); return out; };
    fresh(180000);
    {
      Rig r; schedule(r, 30);
      r.run(7000); r.tick(2, 6, 0, 2026 * 512 + 68); r.run(10 * MIN);
      assert(said(r) == std::vector<std::string>{"0 2026-03-09 06:00 started"} && valid_run_note(run_note));
    }
    {
      Rig r;                                            // a crash
      r.run(8000);
      assert(r.player.playing && told(r) == std::vector<std::string>{"0 0 2026-03-09 06:00 started"});
      r.run(MIN);
      r.controller.on_shutdown();                       // an update: the notes go through flash, the memory comes up empty
    }
    forget_notes();
    {
      Rig r(true);
      r.run(8000);
      assert(r.player.playing && valid_run_note(run_note) && told(r) == std::vector<std::string>{"0 0 2026-03-09 06:00 started"});
      r.run(20 * MIN);
      assert(!r.player.playing && told(r) == std::vector<std::string>{"1 0 2026-03-09 06:00 ended"} && !valid_run_note(run_note));
    }
    fresh(190000);
    {
      Rig r; schedule(r, 0);
      r.run(7000); r.tick(2, 6, 0, 2026 * 512 + 68); r.run(MIN);
      said(r);
    }
    {
      Rig r;
      r.run(8000);
      assert(r.player.playing && said(r) == std::vector<std::string>{"0 2026-03-09 06:00 started"});
      r.controller.stop(); r.run(3000);
      assert(said(r) == std::vector<std::string>{"0 2026-03-09 06:00 stopped"});
    }
    fresh(200000);
    {
      Rig r; schedule(r, 0);
      r.run(7000); r.tick(2, 6, 0, 2026 * 512 + 68); r.run(MIN);
      said(r);
    }
    {
      Rig r;
      r.tap("night");                                   // someone was quicker than the restart: nothing comes back
      r.run(8000);
      assert(!r.player.playing && said(r) == std::vector<std::string>{"0 2026-03-09 06:00 stopped"});
    }
    std::printf("the end of a run across a restart: ok\n");
  }
  std::printf("continuity: ok\n");
  return 0;
}
