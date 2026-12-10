#pragma once
// The timezone book (zone_book.h) and the clock: the book's Tz to and from the clock's own form (ESPHome's time
// component), and the Keeper, which keeps the clock on the timezone the book says and notices Home Assistant's
// reports. On a build whose clock has no timezone there is nothing to read, write or watch.
#include "esphome/core/defines.h"
#include "zone_book.h"
#include <ctime>
#ifdef USE_TIME_TIMEZONE
#include "esphome/components/time/posix_tz.h"
#endif

namespace esphome::hatch_web::zones {

#ifdef USE_TIME_TIMEZONE
inline time::ParsedTimezone to_clock(const Tz &tz) {
  time::ParsedTimezone out{};
  out.std_offset_seconds = tz.std_s;
  out.dst_offset_seconds = tz.dst_s;
  const auto rule = [](const Rule &r) {
    time::DSTRule d{};
    d.time_seconds = r.time_s;
    d.day = r.day;
    d.type = static_cast<time::DSTRuleType>(r.type);
    d.month = r.month;
    d.week = r.week;
    d.day_of_week = r.dow;
    return d;
  };
  out.dst_start = rule(tz.start);
  out.dst_end = rule(tz.end);
  return out;
}
inline Tz of_clock(const time::ParsedTimezone &tz) {
  Tz out{};
  out.std_s = tz.std_offset_seconds;
  out.dst_s = tz.dst_offset_seconds;
  const auto rule = [](const time::DSTRule &d) {
    Rule r{};
    r.time_s = d.time_seconds;
    r.day = d.day;
    r.type = static_cast<uint8_t>(d.type);
    r.month = d.month;
    r.week = d.week;
    r.dow = d.day_of_week;
    return r;
  };
  out.start = rule(tz.dst_start);
  out.end = rule(tz.dst_end);
  return out;
}
// The local clock reads this moment differently in the two (the same rules from another season on do not count).
inline bool reads_differ(const Tz &a, const Tz &b, time_t epoch) {
  struct tm x {}, y {};
  time::epoch_to_local_tm(epoch, to_clock(a), &x);
  time::epoch_to_local_tm(epoch, to_clock(b), &y);
  return x.tm_min != y.tm_min || x.tm_hour != y.tm_hour || x.tm_mday != y.tm_mday;
}
// The timezone in the clock as it stands, and ours put there (with the mark: see zone_book.h).
inline Tz clock_zone() { return of_clock(time::get_global_tz()); }
inline void set_clock_zone(const Tz &tz) { time::set_global_tz(to_clock(marked(tz))); }
#else
inline bool reads_differ(const Tz &, const Tz &, time_t) { return false; }
inline Tz clock_zone() { return marked(Tz{}); }
inline void set_clock_zone(const Tz &) {}
#endif

// What the Keeper needs of the device.
class KeeperPort {
 public:
  virtual ~KeeperPort() = default;
  virtual bool keep_zone(const ZoneKept &kept) = 0;   // written where a restart finds it
  virtual bool keep_choice(const Zone &chosen) = 0;   // the page's own choice (Saved::zone); not set: none
  virtual void zone_moved_clock() = 0;                // the local clock now reads another time than a moment ago
  virtual time_t zone_epoch() = 0;                    // now
};

class Keeper {
 public:
  explicit Keeper(KeeperPort &port) : port_(port) {}
  // At the start, before anything reads the clock. The timezone the firmware was built with is in the clock at this
  // point (the generated set-up code put it there before any component started): it is read from there, and the
  // clock gets the timezone in use.
  void begin(const Zone &chosen, const ZoneKept &kept) {
    book_.begin(clock_zone(), chosen, kept);
    applied_ = book_.tz();
    set_clock_zone(applied_);
    begun_ = true;
  }
  // The clock's timezone is looked at: written by anyone else since it was last put there, that was Home
  // Assistant's report (ESPHome writes it into the clock with every time Home Assistant gives, and tells nobody).
  // It is kept, and the clock gets the timezone in use again. Cheap: to be called before every reading of the local
  // clock that matters, and in every pass of the main loop.
  void watch() {
    if (!begun_) return;
    const Tz in_clock = clock_zone();
    if (!is_marked(in_clock)) settle_(book_.reported(in_clock));
  }
  // False when it could not be saved (the clock has it all the same).
  bool choose(const Zone &z) { return settle_(book_.choose(z)); }
  bool browser(const Zone &z) { return settle_(book_.browser(z)); }
  bool automatic() { return settle_(book_.automatic()); }
  const Book &book() const { return book_; }
  bool begun() const { return begun_; }

 private:
  bool settle_(unsigned todo) {
    if (todo == TODO_NONE || !begun_) return true;
    bool saved = true;
    const Tz before = applied_, now = book_.tz();
    applied_ = now;
    set_clock_zone(now);
    if (todo & TODO_KEEP) saved = port_.keep_zone(book_.kept()) && saved;
    if (todo & TODO_SAVE_CHOICE) saved = port_.keep_choice(book_.chosen()) && saved;
    if (!same(before, now) && reads_differ(before, now, port_.zone_epoch())) port_.zone_moved_clock();
    return saved;
  }
  KeeperPort &port_;
  Book book_;
  Tz applied_{};
  bool begun_{false};
};

}  // namespace esphome::hatch_web::zones
