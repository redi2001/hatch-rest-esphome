#pragma once
// Which schedule starts next and when, for the two things Home Assistant is told as times: "Next Schedule" and
// "Turns Off". Nothing here knows the scheduler or ESPHome: it is tried by itself (tests/host/hatch_plus/next_start_test.cpp).
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string>

namespace esphome::hatch_plus {
inline constexpr int WEEK_MINUTES = 7 * 1440;

// One schedule as the question needs it. `runs`: it is there, not paused, its favourite is there, and it is not a
// wake-up alarm while alarms are off. `leave_out`: so many of its coming starts will not be made (its skip; a start
// made ahead of its time counts as one).
struct ComingEntry {
  bool runs{false};
  uint8_t days{0};  // bit 0 = Sunday ... bit 6 = Saturday
  uint8_t hour{0}, minute{0};
  uint8_t leave_out{0};
};
struct NextStart {
  int index{-1};          // the entry; -1: none
  int minutes{0};         // from the minute the clock shows now (1 or more)
  int minute_of_day{0};   // its own time
  int leave_out{0};       // what was passed over to get to it
};

// Minutes from `now` (minute of the week, Sunday 00:00 = 0) to the start of these days and this time that comes
// after `leave_out` others. 0: it has no day. The minute that is now is not a coming one: it is being had.
inline int coming_start_minutes(uint8_t days, int hour, int minute, int now, int leave_out) {
  int until[7], count = 0;
  for (int day = 0; day < 7; day++) {
    if (!(days & (1 << day))) continue;
    int u = ((day * 1440 + hour * 60 + minute - now) % WEEK_MINUTES + WEEK_MINUTES) % WEEK_MINUTES;
    if (u == 0) u = WEEK_MINUTES;
    int at = count++;
    for (; at > 0 && until[at - 1] > u; at--) until[at] = until[at - 1];
    until[at] = u;
  }
  if (count == 0 || leave_out < 0) return 0;
  return until[leave_out % count] + (leave_out / count) * WEEK_MINUTES;
}

// The soonest of them; of two in one minute the lower entry, as the scheduler starts it. `day_of_week`: 1 = Sunday
// ... 7; anything else (the time is not known): none.
inline NextStart next_start(const ComingEntry *entries, size_t count, int day_of_week, int minute_of_day) {
  NextStart next;
  if (day_of_week < 1 || day_of_week > 7 || minute_of_day < 0 || minute_of_day >= 1440) return next;
  const int now = (day_of_week - 1) * 1440 + minute_of_day;
  for (size_t i = 0; i < count; i++) {
    const ComingEntry &e = entries[i];
    if (!e.runs || e.hour > 23 || e.minute > 59) continue;
    const int minutes = coming_start_minutes(e.days, e.hour, e.minute, now, e.leave_out);
    if (minutes > 0 && (next.index < 0 || minutes < next.minutes))
      next = NextStart{static_cast<int>(i), minutes, e.hour * 60 + e.minute, e.leave_out};
  }
  return next;
}

// The moment of a start `minutes` after the minute the wall clock (ms since 1970) is in. `local_minute_there`: the
// local minute of the day at that moment, or -1 when it cannot be said: where it is not the start's own
// (`minute_of_day`), the clock changes in between (summer time) and the moment is moved by the difference.
inline uint64_t start_moment_ms(uint64_t wall_ms, int minutes) { return wall_ms - wall_ms % 60000u + static_cast<uint64_t>(minutes) * 60000u; }
inline uint64_t settle_moment_ms(uint64_t moment_ms, int minute_of_day, int local_minute_there) {
  if (local_minute_there < 0) return moment_ms;
  int off = local_minute_there - minute_of_day;
  if (off > 720) off -= 1440;
  if (off < -720) off += 1440;
  return moment_ms - static_cast<int64_t>(off) * 60000;
}

// A moment as Home Assistant reads a timestamp: "2026-12-11T12:00:00+00:00".
inline std::string moment_text(uint64_t seconds) {
  const time_t t = static_cast<time_t>(seconds);
  struct tm parts {};
  if (gmtime_r(&t, &parts) == nullptr) return "";
  char text[32];
  if (strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%S+00:00", &parts) == 0) return "";
  return text;
}
}  // namespace esphome::hatch_plus
