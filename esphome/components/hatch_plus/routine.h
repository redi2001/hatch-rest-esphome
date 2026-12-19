#pragma once

#include "favorites.h"

namespace esphome::hatch_plus {

constexpr uint8_t FLAG_ROUTINE = 0x04;
constexpr size_t ROUTINE_STEPS = 3;
// Each favourite can hold a plan, with one spare record available for copy-on-write.
constexpr int ROUTINE_RECORDS = FAVORITE_COUNT + 1;
constexpr uint32_t ROUTINE_STORAGE_KEY = 0x48524300;
constexpr uint32_t ROUTINE_VERSION = 1;
constexpr uint32_t ROUTINE_MAX_SECONDS = 86400;

enum class StepEnd : uint8_t { HOLD, TIMER, TRACK };
enum class StepTap : uint8_t { FAVORITE, NEXT, SNOOZE, IGNORE };

struct StepTiming {
  uint32_t seconds{0};
  StepEnd end{StepEnd::HOLD};
  StepTap tap{StepTap::FAVORITE};
  uint16_t light_fade_seconds{1};
};

struct RoutineStep {
  StepTiming timing{};
  uint8_t rgbw[4]{}, brightness{30}, volume{30}, clock{0};
  uint8_t light_on{0};
  // The step's effect (EFFECT_...). The byte held the rainbow's yes/no (0 or 1) when the rainbow was the only one,
  // and was named for that: both names are the same byte.
  union {
    uint8_t effect{0};
    uint8_t rainbow;
  };
  uint8_t repeat{0};
  char uri[URI_SIZE]{};
};

// A plan as it is kept in flash, one record for each favourite that has one. Its layout is the one earlier builds
// read: what a plan has besides (its steps' events) is kept in a record of its own (StepEvents).
struct PlanRecord {
  uint32_t version{ROUTINE_VERSION};
  StepTiming first{};
  uint8_t extra_count{0};
  uint8_t child_lock{0};
  uint8_t wait_if_playing{0};
  uint8_t wake_alarm{0};
  uint8_t snooze_minutes{0};
  RoutineStep extra[ROUTINE_STEPS - 1]{};
};

// Every step that begins sends an event to Home Assistant (the on_routine_step trigger: esphome.hatch_routine_step
// in the shipped configs). A step can give it a name of its own, which automations match as they would a trigger id.
// The names are kept next to the plan's record (STEP_EVENTS_STORAGE_KEY + the same record), with the hash of the plan
// record they were written with: a build without them that later writes another plan to that record leaves names that
// do not match it, and they are not taken. An earlier build reads the plan alone.
constexpr uint32_t STEP_EVENTS_STORAGE_KEY = 0x48524500;  // HRE + record
constexpr uint32_t STEP_EVENTS_MAGIC = 0x48524532;        // HRE2
constexpr size_t STEP_EVENT_NAME_SIZE = 33;                // Includes the trailing NUL.
struct StepEvents {
  uint32_t magic{STEP_EVENTS_MAGIC};
  uint32_t plan_hash{0};
  char name[ROUTINE_STEPS][STEP_EVENT_NAME_SIZE]{};
  uint8_t reserved[1]{};  // no padding of the compiler's in a stored record
};

struct RoutinePlan : PlanRecord {
  StepEvents events{};
};

inline uint32_t plan_record_hash(const PlanRecord &plan) {
  const auto *bytes = reinterpret_cast<const uint8_t *>(&plan);
  uint32_t hash = 2166136261u;
  for (size_t i = 0; i < sizeof(PlanRecord); i++) hash = (hash ^ bytes[i]) * 16777619u;
  return hash;
}
// A name is any text up to STEP_EVENT_NAME_SIZE - 1 bytes without control characters; "" is none.
inline bool valid_step_event_name(const char *name, size_t size) {
  if (std::memchr(name, 0, size) == nullptr) return false;
  for (const char *c = name; *c; c++)
    if (static_cast<unsigned char>(*c) < 0x20 || *c == 0x7f) return false;
  return true;
}
inline bool any_step_event(const RoutinePlan &plan) {
  for (size_t i = 0; i <= plan.extra_count && i < ROUTINE_STEPS; i++)
    if (plan.events.name[i][0]) return true;
  return false;
}
// The name of `step`'s event (0 = the first): "" where it has none, or the plan has no such step.
inline const char *step_event(const RoutinePlan &plan, int step) {
  if (step < 0 || step > plan.extra_count || step >= static_cast<int>(ROUTINE_STEPS)) return "";
  return plan.events.name[step];
}
// Names the event of `step` (nullptr or "" for none). False for a name that cannot be kept, and the step has none.
inline bool set_step_event(RoutinePlan &plan, int step, const char *name) {
  if (step < 0 || step >= static_cast<int>(ROUTINE_STEPS)) return false;
  std::memset(plan.events.name[step], 0, STEP_EVENT_NAME_SIZE);
  if (name == nullptr) return true;
  const size_t length = std::strlen(name);
  if (length >= STEP_EVENT_NAME_SIZE) return false;
  std::memcpy(plan.events.name[step], name, length);
  if (!valid_step_event_name(plan.events.name[step], STEP_EVENT_NAME_SIZE)) {
    std::memset(plan.events.name[step], 0, STEP_EVENT_NAME_SIZE);
    return false;
  }
  return true;
}
inline bool valid_step_events(const StepEvents &events) {
  if (events.magic != STEP_EVENTS_MAGIC) return false;
  for (size_t i = 0; i < ROUTINE_STEPS; i++)
    if (!valid_step_event_name(events.name[i], STEP_EVENT_NAME_SIZE)) return false;
  return true;
}

// What a step that begins tells Home Assistant (the on_routine_step trigger's `x`): its event's name, where it is
// (filled in by the Hatch: `routine`, `schedule`), and what it sets, on the scales of the web page's requests.
inline constexpr const char *const STEP_END_KEYS[] = {"hold", "timer", "track"};
inline constexpr const char *const STEP_TAP_KEYS[] = {"next_item", "next_step", "snooze", "ignore"};
struct RoutineStepEvent {
  std::string event, routine;
  int step{1}, steps{1};  // 1 = the first
  bool schedule{false};   // a schedule began the run (else it was started by hand)
  bool light_on{false};
  uint8_t rgbw[4]{};
  int brightness{0}, volume{0}, clock{0};  // 0-100; clock 0: the clock is left to the Hatch
  std::string effect{"none"}, sound;        // sound: its address, "" for none
  bool repeat{true};
  std::string end{"hold"}, tap{"next_item"};
  uint32_t seconds{0};
  int fade_seconds{1};
};
inline int step_event_pct(float unit) { return static_cast<int>(std::lround((unit < 0 ? 0 : unit > 1 ? 1 : unit) * 100.0f)); }
inline RoutineStepEvent step_event_of(const Favorite &f, const StepTiming &timing) {
  const FavoriteSpec s = spec_of_favorite(f);
  RoutineStepEvent e;
  e.light_on = s.light_on;
  std::memcpy(e.rgbw, s.rgbw, sizeof(e.rgbw));
  e.brightness = step_event_pct(s.brightness);
  e.volume = step_event_pct(s.volume);
  e.clock = step_event_pct(s.clock);
  e.effect = LIGHT_EFFECT_KEYS[s.effect < LIGHT_EFFECT_COUNT ? s.effect : 0];
  e.sound = s.uri;
  e.repeat = s.repeat;
  e.end = STEP_END_KEYS[static_cast<uint8_t>(timing.end) < 3 ? static_cast<uint8_t>(timing.end) : 0];
  e.tap = STEP_TAP_KEYS[static_cast<uint8_t>(timing.tap) < 4 ? static_cast<uint8_t>(timing.tap) : 0];
  e.seconds = timing.seconds;
  e.fade_seconds = timing.light_fade_seconds;
  return e;
}

inline bool needs_routine_record(const RoutinePlan &plan) {
  return plan.extra_count != 0 || plan.child_lock != 0 || plan.first.end != StepEnd::HOLD ||
         plan.first.tap != StepTap::FAVORITE || plan.first.light_fade_seconds != 1 ||
         plan.wait_if_playing != 0 || plan.wake_alarm != 0 || any_step_event(plan);
}

inline int routine_reference(const Favorite &f) {
  return f.used && !f.snapshot && (f.flags & FLAG_ROUTINE) && f.text[0] >= 'A' &&
                 f.text[0] < 'A' + ROUTINE_RECORDS && f.text[1] == 0
             ? f.text[0] - 'A' : -1;
}

inline void set_routine_reference(Favorite &f, int index) {
  if (f.snapshot) return;
  std::memset(f.text, 0, sizeof(f.text));
  f.flags &= ~FLAG_ROUTINE;
  if (index >= 0 && index < ROUTINE_RECORDS) {
    f.flags |= FLAG_ROUTINE;
    f.text[0] = static_cast<char>('A' + index);
  }
}

inline int spare_routine_record(const FavoriteStore &store) {
  bool used[ROUTINE_RECORDS]{};
  for (const auto &f : store.favorites) {
    const int index = routine_reference(f);
    if (index >= 0) used[index] = true;
  }
  for (int i = 0; i < ROUTINE_RECORDS; i++) if (!used[i]) return i;
  return -1;
}

inline bool valid_step_timing(const StepTiming &step, bool playable_once, bool final, bool can_snooze) {
  if (step.tap > StepTap::IGNORE || (step.tap == StepTap::SNOOZE && !can_snooze) ||
      step.light_fade_seconds > 600) return false;
  switch (step.end) {
    case StepEnd::HOLD: return final && step.seconds == 0;
    case StepEnd::TIMER: return step.seconds > 0 && step.seconds <= ROUTINE_MAX_SECONDS;
    case StepEnd::TRACK: return playable_once && step.seconds == 0;
    default: return false;
  }
}

// What a tap on the top does while a plan runs follows its snooze: with snooze minutes set a tap snoozes in the
// steps where it snoozed or did the usual, without them it does the usual there. A step whose tap goes on to the
// next step, or does nothing, was given that on purpose and keeps it. The one rule for every way a plan's alarm is
// set: the schedule_alarm action (HatchPlus::set_schedule_alarm) and a schedule saved whole (the page's sched_save).
inline void follow_snooze(RoutinePlan &plan) {
  const StepTap tap = plan.snooze_minutes != 0 ? StepTap::SNOOZE : StepTap::FAVORITE;
  const auto set_tap = [tap](StepTiming &timing) {
    if (timing.tap == StepTap::FAVORITE || timing.tap == StepTap::SNOOZE) timing.tap = tap;
  };
  set_tap(plan.first);
  for (size_t i = 0; i < plan.extra_count && i < ROUTINE_STEPS - 1; i++) set_tap(plan.extra[i].timing);
}

inline bool make_routine_favorite(const RoutineStep &step, Favorite &f) {
  if (step.light_on > 1 || step.effect >= LIGHT_EFFECT_COUNT || step.repeat > 1 ||
      step.brightness < 1 || step.brightness > 100 || step.volume > 100 || step.clock > 100 ||
      std::memchr(step.uri, 0, sizeof(step.uri)) == nullptr ||
      (!step.light_on && step.uri[0] == 0)) return false;
  FavoriteSpec s;
  s.light_on = step.light_on;
  s.effect = step.effect;
  s.rainbow = step.effect == EFFECT_RAINBOW;
  s.repeat = step.repeat;
  std::memcpy(s.rgbw, step.rgbw, sizeof(s.rgbw));
  s.brightness = step.brightness / 100.0f;
  s.volume = step.volume / 100.0f;
  s.clock = step.clock / 100.0f;
  s.uri = step.uri;
  return favorite_from_spec(s, f);
}

inline bool valid_routine_plan(const RoutinePlan &plan, const Favorite &first) {
  if (plan.version != ROUTINE_VERSION || plan.child_lock > 1 || plan.extra_count >= ROUTINE_STEPS ||
      plan.wait_if_playing > 1 || plan.wake_alarm > 1 || plan.snooze_minutes > 60 ||
      (!plan.wake_alarm && plan.snooze_minutes != 0) ||
      !valid_step_events(plan.events) || !first.used || first.snapshot || !valid_favorite(first) ||
      !valid_step_timing(plan.first, first.uri[0] != 0 && !first.repeat, plan.extra_count == 0,
                         plan.snooze_minutes != 0))
    return false;
  for (size_t i = 0; i < plan.extra_count; i++) {
    const auto &step = plan.extra[i];
    Favorite f{};
    if (!make_routine_favorite(step, f) ||
        !valid_step_timing(step.timing, f.uri[0] != 0 && !f.repeat, i + 1 == plan.extra_count,
                           plan.snooze_minutes != 0)) return false;
  }
  return true;
}

// A tone the player makes itself, from memory: the fallback of a wake alarm whose own sound does not play.
constexpr const char *FALLBACK_TONE_URI = "hatch-tone://alarm";
// How long a wake alarm may be silent (at its start, or after its sound stopped) before the tone takes over.
constexpr uint32_t ALARM_SILENT_MS = 15000;  // a web sound can take a while to start
constexpr float FALLBACK_TONE_MIN_VOLUME = 0.3f;
// How long the sound must have played without a break before the alarm counts as sounding.
constexpr uint32_t ALARM_HEARD_MS = 3000;
// How long the player must be quiet after music from elsewhere before a routine's own sound comes back.
constexpr uint32_t HANDBACK_QUIET_MS = 3000;
// What happened lately, kept on the unit for its page ("Recent"), where there is no Home Assistant to keep a
// logbook: in memory only (a restart starts it afresh), the newest RECENT_COUNT.
constexpr size_t RECENT_COUNT = 32;
struct RecentEvent {
  uint32_t wall_s{0};  // seconds since 1970 when the clock was set; 0 when it was not
  uint32_t up_s{0};    // seconds since the start
  char what[56]{};
  char who[20]{};
};
// How long a step that ends with its track waits for the track to be heard at all.
constexpr uint32_t TRACK_START_MS = 20000;
// Time always uses millis(), so a network clock correction cannot skip any steps.
struct RoutineProgress {
  uint32_t started{0};
  bool heard_track{false};
  // When this step began on this start of the Hatch. `started` is put back after a restart to where the step was;
  // the wait for a track to be heard is counted from here, or a step picked up minutes in would be given up at once.
  uint32_t wait_from{0};

  bool advance(const StepTiming &timing, uint32_t now, bool playing, bool idle, bool settled) {
    heard_track = heard_track || playing;
    if (timing.end == StepEnd::TIMER) return now - started >= timing.seconds * 1000u;
    if (timing.end != StepEnd::TRACK) return false;
    // A track that never starts (the card not there, the file gone, a web sound without Wi-Fi) would hold the
    // routine at this step for good, and the wake light after it would never come: it is given up after a while.
    if (!heard_track) return settled && now - wait_from >= TRACK_START_MS;
    return idle && settled;
  }
};

// Kept in RTC memory alongside ResumeRecord. It is usable only with the exact
// light and sound note it was written for.
struct RoutineResume {
  uint32_t check, base_check, elapsed_ms, position_ms;
  int8_t record, step, schedule;
};

inline uint32_t routine_resume_check(const RoutineResume &note) {
  uint32_t hash = 0x48525231u;
  const uint32_t fields[] = {note.base_check, note.elapsed_ms, note.position_ms,
                             static_cast<uint8_t>(note.record), static_cast<uint8_t>(note.step),
                             static_cast<uint8_t>(note.schedule)};
  for (uint32_t value : fields) hash = (hash ^ value) * 16777619u;
  return hash;
}

// Both notes live in memory that the program lays out: a new program (an update) may look for them in another
// place and find nothing. That is what happened on an update between two builds that kept them 20 bytes apart: the
// light came back (ESPHome keeps the light in flash) and the sound did not. Just before an orderly restart both
// notes are therefore also written to flash, and the next start goes by those. Used once: every start erases it, so
// a later power cut never finds an old one.
constexpr uint32_t CARRY_STORAGE_KEY = 0x48504331;  // HPC1
constexpr uint32_t CARRY_MAGIC = 0x48504331;
struct ResumeCarry {
  uint32_t magic;
  ResumeRecord resume;
  RoutineResume routine;
};

// When the note of what was on (ResumeRecord, RoutineResume) was last written, by the wall clock, and the one thing
// that note has no room for: a schedule's wind-down. Both notes count
// their times from that moment ("so long left", "so far in"), and the next start counts them again from its own
// moment: everything the restart took was lost in between. An update holds the Hatch for half a minute to three
// minutes before it restarts, so a bedtime's end came that much late. With this, once the
// wall clock is known after the start, the end and a step's time are put back where they were. It belongs to the
// one note it was written with (`base_check`), and is kept like the minute mark: in memory a restart keeps, and in
// a record of its own in flash across an orderly restart.
constexpr uint32_t NOTE_TIME_MAGIC = 0x48505431;  // HPT1
constexpr uint32_t NOTE_TIME_CARRY_KEY = 0x48505431;
// The wall clock (milliseconds since 1970) counts as known from this on: a clock that has never been set reads 1970.
constexpr uint64_t WALL_CLOCK_VALID_MS = 1700000000000ULL;
// A restart that took longer than this, by the clocks, is not believed: the times are left as they came back.
constexpr uint32_t RESTART_GAP_MAX_MS = 30u * 60000u;
struct NoteTime {
  uint32_t magic;
  uint32_t base_check;    // the ResumeRecord check of the note it belongs to
  uint32_t wall_lo, wall_hi;  // the wall clock at the note; 0 when it was not known
  uint32_t wind_down_ms;  // the schedule's wind-down (the light going down before its end): how long; 0 for none
  uint32_t check;
};
inline uint32_t note_time_check(const NoteTime &t) {
  uint32_t hash = 0x48505431u;
  const uint32_t fields[] = {t.base_check, t.wall_lo, t.wall_hi, t.wind_down_ms};
  for (uint32_t value : fields) hash = (hash ^ value) * 16777619u;
  return ~hash;
}
inline uint64_t note_time_wall(const NoteTime &t) { return (static_cast<uint64_t>(t.wall_hi) << 32) | t.wall_lo; }
inline void set_note_time(NoteTime &t, uint32_t base_check, uint64_t wall_ms, uint32_t wind_down_ms) {
  t.magic = NOTE_TIME_MAGIC;
  t.base_check = base_check;
  if (wall_ms < WALL_CLOCK_VALID_MS) wall_ms = 0;
  t.wall_lo = static_cast<uint32_t>(wall_ms);
  t.wall_hi = static_cast<uint32_t>(wall_ms >> 32);
  t.wind_down_ms = wind_down_ms;
  t.check = note_time_check(t);
}
// Whole, and written with that note.
inline bool valid_note_time(const NoteTime &t, uint32_t base_check) {
  return t.magic == NOTE_TIME_MAGIC && t.base_check == base_check && t.check == note_time_check(t) &&
         t.wind_down_ms <= 24u * 3600000u;
}
// Two more things a restart has to carry, kept the same way (memory a restart keeps; a record of its own in flash
// across an orderly one), in a record of their own so the notes above keep their size:
// - The slow start of a schedule's light (ScheduleFades::in, with or without the colours of a sunrise), while it is
//   under way: how long it takes in all and how much of it has passed. The note of the light (ResumeRecord) holds
//   where the light is going; with this the next start puts it where it had got to and takes it on from there. It
//   belongs to the one note it was written with (`base_check`).
// - A wake alarm that is snoozed: everything is off then, so the note above says "nothing on" and the alarm would
//   not come back. Which schedule and plan, the step it was at, how long until it comes back (and when by the wall
//   clock, where that was known), and where its own end lies from that moment.
// Every field is four bytes: the record has no padding, and its check covers all of it.
constexpr uint32_t SCHEDULE_NOTE_MAGIC = 0x48504B31;  // HPK1
constexpr uint32_t SCHEDULE_NOTE_CARRY_KEY = 0x48504B31;
constexpr uint32_t SLOW_LIGHT_MAX_MS = 60u * 60000u;  // FADE_MAX_MINUTES
constexpr uint32_t SNOOZE_MAX_MS = 60u * 60000u;
struct ScheduleNote {
  uint32_t magic;
  uint32_t check;            // over everything after it
  uint32_t base_check;       // the ResumeRecord check of the note the slow start belongs to
  uint32_t light_ms;         // the slow start's whole length; 0: none under way
  uint32_t light_gone_ms;    // how much of it had passed at the note
  uint32_t light_sunrise;    // 1: with the colours of a sunrise
  uint32_t snooze_set;       // 1: an alarm is snoozed
  uint32_t snooze_left_ms;   // until it comes back, from the note
  uint32_t snooze_wall_lo, snooze_wall_hi;  // when that is by the wall clock (ms since 1970); 0: not known
  uint32_t snooze_end_set;   // 1: the alarm has an end of its own
  int32_t snooze_end_after_ms;  // that end, counted from the moment it comes back (negative: it will have passed)
  int32_t snooze_schedule, snooze_record, snooze_step;
};
inline uint32_t schedule_note_check(const ScheduleNote &n) {
  const auto *bytes = reinterpret_cast<const uint8_t *>(&n);
  uint32_t hash = 0x48504B31u;
  for (size_t i = offsetof(ScheduleNote, base_check); i < sizeof(ScheduleNote); i++) hash = (hash ^ bytes[i]) * 16777619u;
  return ~hash;
}
inline bool valid_schedule_note(const ScheduleNote &n) {
  if (n.magic != SCHEDULE_NOTE_MAGIC || n.check != schedule_note_check(n)) return false;
  if (n.light_ms > SLOW_LIGHT_MAX_MS || n.light_gone_ms > n.light_ms || n.light_sunrise > 1 || n.snooze_set > 1 ||
      n.snooze_end_set > 1) return false;
  if (n.snooze_set == 0) return n.light_ms != 0;
  return n.snooze_left_ms <= SNOOZE_MAX_MS && valid_schedule_index(n.snooze_schedule) && n.snooze_record >= 0 &&
         n.snooze_record < ROUTINE_RECORDS && n.snooze_step >= 0 && n.snooze_step < static_cast<int32_t>(ROUTINE_STEPS);
}
inline uint64_t schedule_note_snooze_wall(const ScheduleNote &n) {
  return (static_cast<uint64_t>(n.snooze_wall_hi) << 32) | n.snooze_wall_lo;
}
// Without a note time: how long the restart took, from the last minute whose schedules were looked at before it
// (MinuteMark) to the first one after it. Coarse: the note was written somewhere in that last minute, and it is taken
// as written at its end, so that the end comes at most a minute late and never early. Used where the note has no
// time of its own (the first start of this build after an update from one without it), or the wall clock is still
// not known at the first minute after the start.
constexpr uint32_t MARK_GUESS_INTO_MINUTE_MS = 60000;

// How much of the time between the note and now the restored times did not count: from the note to now by the wall
// clock, less what the millisecond clock has counted since they were restored. 0 when it cannot be told.
inline uint32_t restart_gap_ms(uint64_t noted_wall, uint64_t now_wall, uint32_t counted_since_restore) {
  if (noted_wall < WALL_CLOCK_VALID_MS || now_wall < noted_wall) return 0;
  const uint64_t passed = now_wall - noted_wall;
  if (passed <= counted_since_restore) return 0;
  const uint64_t gap = passed - counted_since_restore;
  return gap <= RESTART_GAP_MAX_MS ? static_cast<uint32_t>(gap) : 0;
}

// The last minute of the wall clock whose schedules were looked at. A minute's schedules are looked at in its first
// second. A restart that covers that second lost the minute, and with it a wake light or a bedtime: an update
// holds the main loop for half a minute and then restarts, a crash restarts when it likes. So the mark is kept
// where a restart keeps it (and in flash across an orderly one, like the notes above; in a record of its own, so
// that theirs keeps its size), and the next look also takes every minute between the mark and now, each schedule
// started for the time it has left. The same covers the hour that never comes on the night summer time begins.
constexpr uint32_t MINUTE_MARK_MAGIC = 0x48504D31;  // HPM1
constexpr uint32_t MINUTE_CARRY_KEY = 0x48504D31;
constexpr int MISSED_MINUTES_MAX = 15;      // a schedule that stays on (no length) is started at most this late
constexpr int LATE_START_MINUTES_MAX = 30;  // a schedule with a length is started at most this late (and inside its length)
constexpr int LATE_ALARM_MINUTES_MAX = 10;  // a wake alarm at most this late
constexpr int REPLAY_MINUTES_MAX = 1439;    // minutes that were not looked at are gone through for a day back, no further
constexpr int CLOCK_JUMP_MINUTES_MAX = 65;  // the clock itself moved ahead while the Hatch ran (summer time: an hour)
// `reserved` holds how far the wall clock was from UTC at the mark (utc_offset_code(); 0: not known, as every build
// before this one wrote it). It is not part of the check, and those builds do not read it. With it, the minutes
// between the mark and now can be told from the minutes the clock itself was put forward or back in between (the
// night summer time begins or ends): see clock_shift_minutes().
struct MinuteMark {
  uint32_t magic;
  uint32_t local_date;  // year * 512 + day of the year, as minute_tick() is given it
  uint16_t minute;      // of the day, 0-1439
  uint8_t day_of_week;  // 1 Sunday ... 7 Saturday
  uint8_t reserved;
  uint32_t check;
};
// The local clock's distance from UTC, in quarter hours, plus 64 (so 0 can mean "not known"): from the wall clock
// (milliseconds since 1970; not known below WALL_CLOCK_VALID_MS) and the local minute of the day at that moment.
inline uint8_t utc_offset_code(uint64_t wall_ms, int local_minute_of_day) {
  if (wall_ms < WALL_CLOCK_VALID_MS || local_minute_of_day < 0 || local_minute_of_day >= 1440) return 0;
  const int utc = static_cast<int>((wall_ms / 60000u) % 1440u);
  int ahead = (local_minute_of_day - utc + 1440) % 1440;  // 0 .. 1439 minutes ahead of UTC
  if (ahead > 14 * 60 + 7) ahead -= 1440;                 // further than +14 h is behind UTC
  const int quarters = (ahead + (ahead >= 0 ? 7 : -7)) / 15;
  return static_cast<uint8_t>(quarters + 64);
}
// How far into its minute the local clock is, in milliseconds: from the wall clock and the local minute of the day
// that is being looked at. 0 when the wall clock is not known, or is not in that minute (every local clock is a
// whole number of quarter hours from UTC, so the two agree on the minute within the quarter hour): a start is then
// counted from now, as it is without a clock.
inline uint32_t ms_into_minute(uint64_t wall_ms, int local_minute_of_day) {
  if (wall_ms < WALL_CLOCK_VALID_MS || local_minute_of_day < 0 || local_minute_of_day >= 1440) return 0;
  if ((wall_ms / 60000u) % 15u != static_cast<uint64_t>(local_minute_of_day % 15)) return 0;
  return static_cast<uint32_t>(wall_ms % 60000u);
}
// By how many minutes the local clock was put forward (positive) or back (negative) between two such readings: 60
// the night summer time begins, -60 the night it ends (30 where the change is half an hour). 0 when either reading
// is not known, and for any other difference (another timezone was set: that is no hour the clock skipped).
inline int clock_shift_minutes(uint8_t code_then, uint8_t code_now) {
  if (code_then == 0 || code_now == 0) return 0;
  const int shift = (static_cast<int>(code_now) - static_cast<int>(code_then)) * 15;
  return shift == 60 || shift == -60 || shift == 30 || shift == -30 ? shift : 0;
}
inline uint32_t minute_mark_check(const MinuteMark &m) {
  return ~((m.local_date * 2654435761u) ^ (static_cast<uint32_t>(m.minute) << 8) ^ m.day_of_week);
}
inline bool valid_minute_mark(const MinuteMark &m) {
  return m.magic == MINUTE_MARK_MAGIC && m.local_date != 0 && m.minute < 1440 && m.day_of_week >= 1 &&
         m.day_of_week <= 7 && m.check == minute_mark_check(m);
}
inline void set_minute_mark(MinuteMark &m, uint32_t local_date, int minute_of_day, int day_of_week, uint8_t utc_offset = 0) {
  m.magic = MINUTE_MARK_MAGIC;
  m.local_date = local_date;
  m.minute = static_cast<uint16_t>(minute_of_day);
  m.day_of_week = static_cast<uint8_t>(day_of_week);
  m.reserved = utc_offset;
  m.check = minute_mark_check(m);
}
// Minutes of the wall clock from the mark to this minute, on the same day or on the day after it. -1: before the
// mark (the clock was put back), or more than a day on.
inline int minutes_since_mark(const MinuteMark &m, uint32_t local_date, int minute_of_day) {
  if (local_date == m.local_date) return minute_of_day >= static_cast<int>(m.minute) ? minute_of_day - static_cast<int>(m.minute) : -1;
  const uint32_t year = local_date / 512, day = local_date % 512, mark_year = m.local_date / 512, mark_day = m.local_date % 512;
  const bool day_after = (year == mark_year && day == mark_day + 1) || (year == mark_year + 1 && day == 1 && mark_day >= 365);
  return day_after ? 1440 - static_cast<int>(m.minute) + minute_of_day : -1;
}
// How many minutes before this one were never looked at and still are to be: 0 when the mark is this minute or the
// one before, or is no use. `clock_jumped`: the Hatch was running all the while, so the gap is the clock's doing,
// and one of more than an hour and a bit is a clock that was set anew (nothing is looked at then). Otherwise the
// Hatch was not looking (a restart, a time without a clock), and every minute since the mark counts, as far back as
// minutes_since_mark() reaches, and never further than a day (REPLAY_MINUTES_MAX): what each schedule in them comes
// to is the Scheduler's to say (started late within its bounds, or told as missed).
inline int missed_minutes(const MinuteMark &m, uint32_t local_date, int minute_of_day, bool clock_jumped) {
  if (local_date == 0 || !valid_minute_mark(m)) return 0;
  const int since = minutes_since_mark(m, local_date, minute_of_day);
  const int missed = since - 1;
  if (missed < 1 || (clock_jumped && missed > CLOCK_JUMP_MINUTES_MAX)) return 0;
  return missed < REPLAY_MINUTES_MAX ? missed : REPLAY_MINUTES_MAX;
}
// The clock reads a time well before the mark's: it was not corrected by a little (the seconds a time source takes
// off, the hour summer time gives back: the minutes that come again then start nothing a second time), it was set
// anew, by more than CLOCK_JUMP_MINUTES_MAX.
inline bool set_back_from_mark(const MinuteMark &m, uint32_t local_date, int minute_of_day) {
  if (!valid_minute_mark(m) || local_date == 0 || minute_of_day < 0 || minute_of_day >= 1440) return false;
  if (local_date > m.local_date || (local_date == m.local_date && minute_of_day >= static_cast<int>(m.minute))) return false;
  MinuteMark now{};
  set_minute_mark(now, local_date, minute_of_day, 1);
  const int back = minutes_since_mark(now, m.local_date, m.minute);  // -1: more than a day
  return back < 0 || back > CLOCK_JUMP_MINUTES_MAX;
}
// How late a minute that was not looked at really is. `late`: by the clock's own numbers, from that minute to now.
// With a change of the clock in between (`shift`, see clock_shift_minutes(); the night summer time begins or ends)
// the numbers are off by the change for the minutes before it, and only for those. `code_at(minutes_ago)` says how
// far the local clock was from UTC so many minutes ago (utc_offset_code(); 0: not known). A minute whose number
// never came (the hour summer time skips) is 0 late: its schedule is started now, as on its minute. A number that
// came twice (the hour that repeats) is taken as its later coming.
template<typename CodeAt> inline int true_lateness(int late, int shift, uint8_t code_then, uint8_t code_now, CodeAt &&code_at) {
  if (shift == 0) return late;
  const int before = late - shift;  // if the minute was numbered by the clock as it stood at the mark
  const uint8_t after_code = code_at(late);
  if (after_code == 0) return before > 0 ? before : 0;  // not known: every minute taken as from before the change
  if (after_code == code_now) return late;
  return before > 0 && code_at(before) == code_then ? before : 0;
}

}  // namespace esphome::hatch_plus
