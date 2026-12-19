// RoutineRunner (routine_runner.h) with a pretend Hatch: built from routine_runner.cpp alone. A plan's steps by a
// timer, a track's end and a tap; an alarm back from a snooze; the tone for a wake alarm whose sound does not play;
// a last step that went dark and quiet; a restart in the middle of a step.
#include "routine_runner.h"
#include <cstring>
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>
using namespace esphome::hatch_plus;

struct Host : RoutineHost {
  uint32_t now{1000};
  bool playing{false}, idle{true}, fade_idle{true}, fading_out{false}, knows{true}, light{false};
  std::string plays;
  struct Sound { float volume; std::string uri; bool repeat, opening; };
  std::vector<Sound> sounds;
  std::vector<std::string> shown;       // each step's sound address, as its light was shown
  std::vector<uint32_t> fades;
  int changed{0}, ended{0}, tones{0}, own_ends{0}, run_overs{0}, offs{0}, snoozes{0}, seeks{0};
  uint32_t sought{0};
  bool seek_ok{true};
  uint32_t routine_now_ms() const override { return now; }
  bool routine_sound_playing() const override { return playing; }
  bool routine_player_idle() const override { return idle; }
  bool routine_fade_idle() const override { return fade_idle; }
  bool routine_fading_out() const override { return fading_out; }
  bool routine_knows_playing() const override { return knows; }
  const std::string &routine_playing_uri() override { return plays; }
  bool routine_light_on() const override { return light; }
  void routine_show_step(const Favorite &step, bool, uint32_t fade_ms) override { shown.push_back(step.uri); fades.push_back(fade_ms); light = step.light_on; }
  void routine_start_sound(float volume, const std::string &uri, bool repeat, bool opening) override { sounds.push_back({volume, uri, repeat, opening}); }
  void routine_changed(bool is_end) override { ++changed; if (is_end) ++ended; }
  bool routine_seek(uint32_t position_ms) override { ++seeks; sought = position_ms; return seek_ok; }
  void routine_tone_instead() override { ++tones; }
  void routine_own_end() override { ++own_ends; }
  void routine_run_over() override { ++run_overs; }
  void routine_everything_off() override { ++offs; }
  bool routine_snooze() override { ++snoozes; return true; }
  std::vector<RoutineStepEvent> events;
  void routine_step_event(const RoutineStepEvent &event) override { events.push_back(event); }
  // The player as it follows what was asked: the last sound plays, or nothing does.
  void follow() {
    const auto &last = sounds.back();
    playing = !last.uri.empty(); idle = !playing; plays = last.uri;
  }
  void track_ends() { playing = false; idle = true; plays.clear(); }
};
static Favorite favourite(const char *uri, bool light_on, bool repeat = false) {
  FavoriteSpec s;
  s.light_on = light_on; s.rgbw[3] = 255; s.uri = uri; s.repeat = repeat; s.volume = 0.4f;
  Favorite f{};
  assert(favorite_from_spec(s, f));
  return f;
}
static RoutineStep step(const char *uri, bool light_on, StepEnd end, uint32_t seconds = 0, StepTap tap = StepTap::FAVORITE) {
  RoutineStep s{};
  s.light_on = light_on; s.rgbw[3] = 255; s.volume = 20; s.timing.end = end; s.timing.seconds = seconds; s.timing.tap = tap; s.timing.light_fade_seconds = 5;
  std::memcpy(s.uri, uri, std::strlen(uri));
  return s;
}
// A plan with nothing set. (Made on the heap and copied: assigning a temporary plan trips the host compiler.)
static void blank(RoutinePlan &plan) { const auto none = std::make_unique<RoutinePlan>(); plan = *none; }
static void pass(Host &h, RoutineRunner &r, uint32_t ms) { for (uint32_t t = 0; t < ms; t += 20) { h.now += 20; r.loop(); } }

int main() {
  {  // Three steps: a story that ends with its track, a light for ten minutes, a light that stays.
    Host h; RoutineRunner r(h);
    assert(!r.on() && r.slot() == -1 && r.step() == -1 && !r.next_step() && !r.tap());
    r.loop(); r.cancel();
    assert(h.changed == 0 && h.sounds.empty());
    const Favorite first = favourite("hatch-library:///story.mp3", true);
    RoutinePlan &plan = r.plan_buffer();
    blank(plan);
    plan.first.end = StepEnd::TRACK; plan.first.light_fade_seconds = 2;
    plan.extra_count = 2;
    plan.extra[0] = step("", true, StepEnd::TIMER, 600, StepTap::NEXT);
    plan.extra[1] = step("hatch-library:///rain.mp3", true, StepEnd::HOLD);
    plan.extra[1].repeat = 1;
    assert(valid_routine_plan(plan, first));
    r.begin(4, 0, first);
    assert(r.on() && r.slot() == 4 && r.step() == 0 && r.uri() == "hatch-library:///story.mp3" && r.has_light() && r.step_started() == h.now);
    assert(h.shown.size() == 1 && h.fades[0] == 2000 && h.changed == 1 && h.ended == 0);
    assert(h.sounds.size() == 1 && h.sounds[0].opening && h.sounds[0].uri == r.uri() && !h.sounds[0].repeat && h.sounds[0].volume == first.volume);
    // The track has to be heard before its end counts; another sound playing is not this step's.
    pass(h, r, 2000); assert(r.step() == 0);
    h.playing = true; h.idle = false; h.plays = "sendspin://group";
    pass(h, r, 2000);
    h.track_ends();
    pass(h, r, 2000); assert(r.step() == 0);
    h.follow(); pass(h, r, 60000); assert(r.step() == 0);
    h.fade_idle = false; h.track_ends(); pass(h, r, 500); assert(r.step() == 0);     // a sound change is under way: not yet
    h.fade_idle = true; pass(h, r, 40);
    assert(r.step() == 1 && h.own_ends == 1 && h.shown.size() == 2 && h.fades[1] == 5000 && h.changed == 2);
    assert(h.sounds.size() == 2 && h.sounds[1].uri.empty() && !h.sounds[1].opening && r.uri().empty());
    // The timer: not before its time; a tap goes on at once where the step says so.
    const uint32_t began = r.step_started();
    pass(h, r, 599000); assert(r.step() == 1);
    r.shift_start(500);                                   // the step began half a second earlier than thought
    assert(r.step_started() == began - 500);
    pass(h, r, 600); assert(r.step() == 2 && h.own_ends == 2);
    assert(h.sounds.back().uri == "hatch-library:///rain.mp3" && h.sounds.back().repeat && !h.sounds.back().opening);
    // The last step stays: for hours, with its light and sound on.
    h.follow(); pass(h, r, 3600000); assert(r.step() == 2 && h.offs == 0);
    assert(!r.tap());                                     // a tap there is the usual one: not the plan's
    // After the last step there is nothing: everything off.
    assert(r.next_step() && h.offs == 1);
    r.cancel();
    assert(!r.on() && r.step() == -1 && r.uri().empty() && h.ended == 1);
    r.cancel(); assert(h.ended == 1);
    std::printf("steps: ok\n");
  }
  {  // A tap: on to the next step, a snooze, or nothing on purpose.
    Host h; RoutineRunner r(h);
    const Favorite first = favourite("hatch-library:///wake.wav", true, true);
    RoutinePlan &plan = r.plan_buffer();
    blank(plan);
    plan.wake_alarm = 1; plan.snooze_minutes = 9;
    plan.first.end = StepEnd::TIMER; plan.first.seconds = 60; plan.first.tap = StepTap::SNOOZE;
    plan.extra_count = 2;
    plan.extra[0] = step("hatch-library:///wake.wav", true, StepEnd::TIMER, 60, StepTap::NEXT);
    plan.extra[1] = step("hatch-library:///day.mp3", true, StepEnd::HOLD, 0, StepTap::IGNORE);
    r.begin(2, 0, first);
    assert(r.tap() && h.snoozes == 1 && r.step() == 0);
    assert(r.tap() && h.snoozes == 2);
    r.next_step();
    assert(r.step() == 1 && r.tap() && r.step() == 2 && h.snoozes == 2);
    assert(r.tap() && r.step() == 2 && h.offs == 0);
    // Back from a snooze at the step it was at; a step the plan does not have is its first.
    r.cancel(); r.begin(2, 1, first);
    assert(r.step() == 1 && !h.sounds.back().opening && h.sounds.back().volume == 0.2f);
    r.cancel(); r.begin(2, 3, first);
    assert(r.step() == 0 && h.sounds.back().opening);
    r.cancel(); r.begin(2, -1, first);
    assert(r.step() == 0);
    std::printf("taps: ok\n");
  }
  {  // What a tap does follows the snooze (follow_snooze): a plan given a snooze with its taps left as the usual
     // one snoozes at a tap; steps whose tap goes on or does nothing keep theirs; without a snooze, back to the usual.
    Host h; RoutineRunner r(h);
    const Favorite first = favourite("hatch-library:///wake.wav", true, true);
    RoutinePlan &plan = r.plan_buffer();
    blank(plan);
    plan.wake_alarm = 1; plan.snooze_minutes = 9;
    plan.first.end = StepEnd::TIMER; plan.first.seconds = 60; plan.first.tap = StepTap::FAVORITE;
    plan.extra_count = 2;
    plan.extra[0] = step("hatch-library:///wake.wav", true, StepEnd::TIMER, 60, StepTap::NEXT);
    plan.extra[1] = step("hatch-library:///day.mp3", true, StepEnd::HOLD, 0, StepTap::FAVORITE);
    r.begin(2, 0, first);
    assert(!r.tap() && h.snoozes == 0);                    // as it was sent: the usual tap, no snooze
    r.cancel();
    follow_snooze(plan);
    assert(plan.first.tap == StepTap::SNOOZE && plan.extra[0].timing.tap == StepTap::NEXT && plan.extra[1].timing.tap == StepTap::SNOOZE);
    r.begin(2, 0, first);
    assert(r.tap() && h.snoozes == 1 && r.step() == 0);
    r.cancel(); r.begin(2, 2, first);
    assert(r.step() == 2 && r.tap() && h.snoozes == 2);
    r.cancel();
    const RoutinePlan with = plan;
    follow_snooze(plan);
    assert(std::memcmp(&with, &plan, sizeof(plan)) == 0);  // said again, nothing changes
    plan.wake_alarm = 0; plan.snooze_minutes = 0; plan.extra[0].timing.tap = StepTap::IGNORE;
    follow_snooze(plan);
    assert(plan.first.tap == StepTap::FAVORITE && plan.extra[0].timing.tap == StepTap::IGNORE && plan.extra[1].timing.tap == StepTap::FAVORITE);
    r.begin(2, 0, first);
    assert(!r.tap() && h.snoozes == 2);
    r.cancel();
    std::printf("taps follow the snooze: ok\n");
  }
  {  // A wake alarm whose sound does not play: after a quarter of a minute of silence the tone, once, at no less
     // than its least volume, on repeat for a step that does not end with its track.
    Host h; RoutineRunner r(h);
    Favorite first = favourite("https://radio.example/stream", false, true);
    first.volume = 0.1f;
    RoutinePlan &plan = r.plan_buffer();
    blank(plan);
    plan.wake_alarm = 1;
    r.begin(0, 0, first);
    pass(h, r, ALARM_SILENT_MS - 1000); assert(h.tones == 0 && !r.tone_instead());
    // "Playing" for a moment at each try is not sound: the silence is counted through it.
    h.playing = true; pass(h, r, 500); h.playing = false; pass(h, r, 200);
    assert(h.tones == 0);
    pass(h, r, 400);
    assert(h.tones == 1 && r.tone_instead() && r.uri() == FALLBACK_TONE_URI);
    assert(h.sounds.back().uri == FALLBACK_TONE_URI && h.sounds.back().volume == FALLBACK_TONE_MIN_VOLUME && h.sounds.back().repeat && !h.sounds.back().opening);
    h.follow(); pass(h, r, 60000); assert(h.tones == 1 && r.on());
    // One that plays is left alone, also through a pause shorter than that; and one being faded out is not silent.
    Host g; RoutineRunner q(g);
    q.plan_buffer() = plan;
    q.begin(0, 0, first);
    g.follow(); pass(g, q, 10000);
    g.playing = false; pass(g, q, ALARM_SILENT_MS - 2000); g.playing = true; pass(g, q, 5000);
    g.playing = false; g.fading_out = true; pass(g, q, 60000);
    assert(g.tones == 0 && !q.tone_instead());
    // Not an alarm: no tone, however long it is silent.
    Host n; RoutineRunner p(n);
    blank(p.plan_buffer());
    p.plan_buffer().first.tap = StepTap::IGNORE;
    p.begin(0, 0, favourite("https://radio.example/stream", true, true));
    pass(n, p, 120000); assert(n.tones == 0 && p.on());
    std::printf("tone: ok\n");
  }
  {  // A last step with neither light nor sound any more: over after a few seconds (not in its first twenty). With
     // a light of its own it was a hand that turned it off; with only a sound it ended by itself.
    for (bool with_light : {true, false}) {
      Host h; RoutineRunner r(h);
      blank(r.plan_buffer());
      r.plan_buffer().child_lock = 1;
      r.begin(1, 0, favourite("hatch-library:///rain.mp3", with_light, true));
      h.follow();
      pass(h, r, 60000); assert(r.on());
      h.light = false; h.track_ends();
      pass(h, r, 2000); assert(r.on());
      h.playing = true; pass(h, r, 100); h.playing = false;          // something again: the count starts anew
      pass(h, r, 2900); assert(r.on());
      pass(h, r, 300);
      assert(!r.on() && h.run_overs == 1 && h.ended == 1 && h.own_ends == (with_light ? 0 : 1) && h.offs == 0);
    }
    Host h; RoutineRunner r(h);
    blank(r.plan_buffer());
    r.begin(1, 0, favourite("https://radio.example/slow", false, true));
    pass(h, r, TRACK_START_MS - 1000); assert(r.on());                 // a web sound may still be starting
    pass(h, r, 5000); assert(!r.on() && h.own_ends == 1);
    std::printf("quiet end: ok\n");
  }
  {  // After a restart: the step goes on where it was, nothing is started, and the sound is taken to its place once
     // it plays (or left where it is after a while).
    Host h; RoutineRunner r(h);
    blank(r.plan_buffer());
    r.plan_buffer().first.end = StepEnd::TIMER; r.plan_buffer().first.seconds = 100;
    r.plan_buffer().extra_count = 1;
    r.plan_buffer().extra[0] = step("", true, StepEnd::HOLD);
    r.restore(6, 0, "hatch-library:///story.mp3", 90000);
    assert(r.on() && r.slot() == 6 && r.step() == 0 && r.step_started() == h.now - 90000 && h.sounds.empty() && h.shown.empty() && h.changed == 0);
    r.seek_when_playing(42000, h.now + 5000);
    pass(h, r, 1000); assert(h.seeks == 0);
    h.playing = true; h.plays = "hatch-library:///other.mp3"; pass(h, r, 1000); assert(h.seeks == 0);
    h.plays = "hatch-library:///story.mp3"; h.seek_ok = false; pass(h, r, 100); assert(h.seeks > 0 && h.sought == 42000);
    const int tried = h.seeks;
    h.seek_ok = true; pass(h, r, 20); assert(h.seeks == tried + 1);
    pass(h, r, 1000); assert(h.seeks == tried + 1 && r.step() == 0);
    // While the seek is waited for the step does not move on; afterwards its time counts from where it was.
    pass(h, r, 8000); assert(r.step() == 1);
    r.moved_to(3); assert(r.slot() == 3);
    Host g; RoutineRunner q(g);
    q.plan_buffer() = r.plan();
    q.restore(6, 0, "hatch-library:///story.mp3", 99000);
    q.seek_when_playing(42000, g.now + 5000);
    pass(g, q, 4900); assert(q.step() == 0 && g.seeks == 0);          // its time is up, and the seek is still waited for
    pass(g, q, 200); assert(q.step() == 1);
    std::printf("restart: ok\n");
  }
  {  // Steps' events: sent as each step begins (by its timer, a tap, an alarm back from a snooze), with its name and
     // what it sets; not for a step taken up again after a restart.
    Host h; RoutineRunner r(h);
    RoutinePlan &plan = r.plan_buffer();
    blank(plan);
    const Favorite first = favourite("hatch-library:///rain.mp3", true, true);
    plan.first.end = StepEnd::TIMER; plan.first.seconds = 60;
    plan.extra_count = 2;
    plan.extra[0] = step("", true, StepEnd::TIMER, 60, StepTap::NEXT);
    plan.extra[1] = step("hatch-library:///ocean.mp3", false, StepEnd::HOLD);
    plan.extra[1].volume = 45;
    assert(set_step_event(plan, 0, "bedtime") && valid_routine_plan(plan, first));
    const auto said = [](const RoutineStepEvent &e) { return e.event + ":" + std::to_string(e.step) + "/" + std::to_string(e.steps); };
    r.begin(7, 0, first);
    assert(h.events.size() == 1 && said(h.events[0]) == "bedtime:1/3");
    assert(h.events[0].sound == "hatch-library:///rain.mp3" && h.events[0].light_on && h.events[0].repeat &&
           h.events[0].end == "timer" && h.events[0].seconds == 60 && h.events[0].tap == "next_item");
    pass(h, r, 60100);
    assert(r.step() == 1 && h.events.size() == 2 && said(h.events[1]) == ":2/3");   // a step without a name sends one too
    assert(h.events[1].sound.empty() && h.events[1].tap == "next_step" && h.events[1].effect == "none");
    assert(r.tap() && r.step() == 2 && h.events.size() == 3 && said(h.events[2]) == ":3/3");
    assert(!h.events[2].light_on && h.events[2].volume == 45 && h.events[2].sound == "hatch-library:///ocean.mp3" &&
           h.events[2].end == "hold");
    r.cancel();
    r.begin(7, 2, first);                                          // back from a snooze at the last step
    assert(r.step() == 2 && h.events.size() == 4 && h.events[3].step == 3);
    Host g; RoutineRunner q(g);
    q.plan_buffer() = r.plan();
    q.restore(7, 0, "hatch-library:///rain.mp3", 1000);
    pass(g, q, 1000);
    assert(q.step() == 0 && g.events.empty());
    pass(g, q, 60000);
    assert(q.step() == 1 && g.events.size() == 1 && g.events[0].step == 2);
    std::printf("step events: ok\n");
  }
  std::printf("routine runner: ok\n");
  return 0;
}
