#pragma once
// Which timezone the Hatch's clock runs on, and who said so. Nothing of ESPHome or the device here: the rules only.
//
// Four may say, and the first of these that has spoken is used:
//   1. its people, on the page (kept in Saved::zone, as every build before kept the page's timezone);
//   2. Home Assistant, which reports its own timezone with the time. Taken by itself and kept (ZoneKept), so that it
//      holds through restarts and while Home Assistant is away;
//   3. the phone or computer the Hatch was set up from, by itself (kept in ZoneKept);
//   4. the timezone the firmware was built with.
// A timezone from the page comes as one of the page's list (Zone: a name and a "w-th d-day of month m" rule). Home
// Assistant's comes as ESPHome hands it on: the offsets and the two rules of a POSIX TZ text already taken apart,
// with no name (Tz below holds exactly that, so any timezone Home Assistant has can be kept and used).
//
// Telling a report from Home Assistant: ESPHome writes the reported timezone straight into the clock, each time
// Home Assistant gives the time, and tells nobody. So the timezone this code puts into the clock carries a mark in a
// field the clock never reads for that kind of rule (marked()); a clock found without the mark was written by
// someone else, which is a report (see HatchWeb::zone_watch()).
#include "api_types.h"
#include <cstdint>
#include <cstdio>
#include <string>

namespace esphome::hatch_web::zones {

enum RuleType : uint8_t { RULE_NONE = 0, RULE_MONTH_WEEK_DAY = 1, RULE_JULIAN = 2, RULE_DAY_OF_YEAR = 3 };
// One change of the clock in the year, as ESPHome's time component has it.
struct Rule {
  int32_t time_s{0};  // seconds after local midnight
  uint16_t day{0};    // of the year (RULE_JULIAN 1-365, RULE_DAY_OF_YEAR 0-365)
  uint8_t type{RULE_NONE};
  uint8_t month{0}, week{0}, dow{0};  // RULE_MONTH_WEEK_DAY: month 1-12, week 1-5 (5: the last), day 0-6 (0: Sunday)
};
// A timezone: seconds west of UTC in standard and in summer time, and when summer time starts and ends.
struct Tz {
  int32_t std_s{0}, dst_s{0};
  Rule start{}, end{};
};
inline bool same_rule(const Rule &a, const Rule &b) {
  return a.time_s == b.time_s && a.day == b.day && a.type == b.type && a.month == b.month && a.week == b.week && a.dow == b.dow;
}
// With everything the clock does not read for its kind of rule at zero: two that tell the same time are then equal.
inline Rule plain(Rule r) {
  if (r.type == RULE_MONTH_WEEK_DAY) r.day = 0;
  else if (r.type == RULE_JULIAN || r.type == RULE_DAY_OF_YEAR) r.month = r.week = r.dow = 0;
  else r = Rule{};
  return r;
}
inline Tz plain(Tz tz) {
  tz.start = plain(tz.start);
  tz.end = plain(tz.end);
  if (tz.start.type == RULE_NONE) {
    tz.dst_s = tz.std_s;
    tz.end = Rule{};
  }
  return tz;
}
inline bool same(const Tz &a, const Tz &b) {
  const Tz x = plain(a), y = plain(b);
  return x.std_s == y.std_s && x.dst_s == y.dst_s && same_rule(x.start, y.start) && same_rule(x.end, y.end);
}
inline bool valid_rule(const Rule &r) {
  if (r.time_s < -167 * 3600 || r.time_s > 167 * 3600) return false;
  if (r.type == RULE_MONTH_WEEK_DAY) return r.month >= 1 && r.month <= 12 && r.week >= 1 && r.week <= 5 && r.dow <= 6;
  if (r.type == RULE_JULIAN) return r.day >= 1 && r.day <= 365;
  return r.type == RULE_DAY_OF_YEAR && r.day <= 365;
}
inline bool valid(const Tz &tz) {
  const int32_t far = 25 * 3600;
  if (tz.std_s < -far || tz.std_s > far) return false;
  if (tz.start.type == RULE_NONE) return true;
  return tz.dst_s >= -far && tz.dst_s <= far && valid_rule(tz.start) && valid_rule(tz.end);
}
// The mark (see the top): in the first rule's day of the year, which the clock reads only for the two day-of-year
// kinds of rule; for those, in its week, which it reads only for the month-week-day kind.
constexpr uint16_t MARK_DAY = 0xA5A5;
constexpr uint8_t MARK_WEEK = 0xA5;
inline Tz marked(const Tz &tz) {
  Tz out = plain(tz);
  if (out.start.type == RULE_JULIAN || out.start.type == RULE_DAY_OF_YEAR) out.start.week = MARK_WEEK;
  else out.start.day = MARK_DAY;
  return out;
}
inline bool is_marked(const Tz &tz) {
  return tz.start.type == RULE_JULIAN || tz.start.type == RULE_DAY_OF_YEAR ? tz.start.week == MARK_WEEK : tz.start.day == MARK_DAY;
}
// One of the page's list as the clock needs it.
inline Tz of_zone(const Zone &z) {
  Tz tz{};
  tz.std_s = tz.dst_s = z.std_s;
  if (z.start[0] == 0) return tz;
  tz.dst_s = z.dst_s;
  const auto rule = [](const int32_t *r) {
    Rule out{};
    out.type = RULE_MONTH_WEEK_DAY;
    out.month = static_cast<uint8_t>(r[0]);
    out.week = static_cast<uint8_t>(r[1]);
    out.dow = static_cast<uint8_t>(r[2]);
    out.time_s = r[3];
    return out;
  };
  tz.start = rule(z.start);
  tz.end = rule(z.end);
  return tz;
}
// A timezone as a POSIX TZ text with numbers for names: "<-06>6<-05>5,M3.2.0,M11.1.0" (US Central), "<+0530>-5:30"
// (India). What is shown of a timezone that has no name here; the page writes its list the same way (zones.js,
// zoneRule) and finds the name by it.
inline std::string posix(const Tz &given) {
  const Tz tz = plain(given);
  char buf[32];
  const auto clock = [&buf](int32_t s) {  // h[:mm[:ss]], signed
    const char *sign = s < 0 ? "-" : "";
    const int32_t a = s < 0 ? -s : s;
    if (a % 60 != 0) snprintf(buf, sizeof(buf), "%s%d:%02d:%02d", sign, static_cast<int>(a / 3600), static_cast<int>(a / 60 % 60), static_cast<int>(a % 60));
    else if (a % 3600 != 0) snprintf(buf, sizeof(buf), "%s%d:%02d", sign, static_cast<int>(a / 3600), static_cast<int>(a / 60 % 60));
    else snprintf(buf, sizeof(buf), "%s%d", sign, static_cast<int>(a / 3600));
    return std::string(buf);
  };
  const auto name = [&buf](int32_t west) {  // "<+01>", "<-0330>": east of UTC is plus
    const int32_t a = west < 0 ? -west : west;
    if (a / 60 % 60 != 0) snprintf(buf, sizeof(buf), "<%c%02d%02d>", west > 0 ? '-' : '+', static_cast<int>(a / 3600), static_cast<int>(a / 60 % 60));
    else snprintf(buf, sizeof(buf), "<%c%02d>", west > 0 ? '-' : '+', static_cast<int>(a / 3600));
    return std::string(buf);
  };
  const auto rule = [&](const Rule &r) {
    if (r.type == RULE_MONTH_WEEK_DAY) snprintf(buf, sizeof(buf), "M%u.%u.%u", static_cast<unsigned>(r.month), static_cast<unsigned>(r.week), static_cast<unsigned>(r.dow));
    else snprintf(buf, sizeof(buf), r.type == RULE_JULIAN ? "J%u" : "%u", static_cast<unsigned>(r.day));
    std::string out = buf;
    if (r.time_s != 7200) out += "/" + clock(r.time_s);
    return out;
  };
  std::string out = name(tz.std_s) + clock(tz.std_s);
  if (tz.start.type == RULE_NONE) return out;
  return out + name(tz.dst_s) + clock(tz.dst_s) + "," + rule(tz.start) + "," + rule(tz.end);
}

// What is kept besides the page's own choice (Saved::zone). Its size and meaning stay as they are.
constexpr uint32_t ZONE_KEPT_KEY = 0x48575A31;  // HWZ1
struct ZoneKept {
  uint32_t version{1};
  Tz ha{};          // what Home Assistant reported last
  uint8_t ha_set{0};
  uint8_t spare[3]{};
  Zone browser{};   // from the phone or computer it was set up with
};
inline bool valid_kept(const ZoneKept &k) {
  return k.version == 1 && k.ha_set <= 1 && (k.ha_set == 0 || valid(k.ha)) && (!k.browser.set || valid_zone(k.browser));
}

enum class Source : uint8_t { BUILT = 0, BROWSER = 1, HOME_ASSISTANT = 2, CHOSEN = 3 };
inline const char *source_key(Source s) {
  return s == Source::CHOSEN ? "page" : s == Source::HOME_ASSISTANT ? "ha" : s == Source::BROWSER ? "browser" : "built";
}
// What a change asks of the device.
enum Todo : unsigned {
  TODO_NONE = 0,
  TODO_APPLY = 1,        // put the timezone in use into the clock (again)
  TODO_KEEP = 2,         // write ZoneKept
  TODO_SAVE_CHOICE = 4,  // write the page's choice (Saved::zone)
};

class Book {
 public:
  // At the start: the timezone the firmware was built with, and what was kept (each as it was read; one that did
  // not read, or reads wrong, is given empty).
  void begin(const Tz &built, const Zone &chosen, const ZoneKept &kept) {
    built_ = plain(built);
    chosen_ = chosen.set && valid_zone(chosen) ? chosen : Zone{};
    kept_ = valid_kept(kept) ? kept : ZoneKept{};
  }
  Source source() const {
    return chosen_.set ? Source::CHOSEN : kept_.ha_set ? Source::HOME_ASSISTANT : kept_.browser.set ? Source::BROWSER : Source::BUILT;
  }
  // The timezone in use.
  Tz tz() const {
    switch (source()) {
      case Source::CHOSEN: return of_zone(chosen_);
      case Source::HOME_ASSISTANT: return plain(kept_.ha);
      case Source::BROWSER: return of_zone(kept_.browser);
      default: return built_;
    }
  }
  // Its name, where it came with one (the page's list); "" otherwise.
  const char *name() const { return chosen_.set ? chosen_.label : source() == Source::BROWSER ? kept_.browser.label : ""; }
  bool ha_known() const { return kept_.ha_set != 0; }
  const Tz &ha() const { return kept_.ha; }
  const Zone &chosen() const { return chosen_; }
  const ZoneKept &kept() const { return kept_; }

  // Its people chose one on the page: used from now on, whatever anyone else says.
  unsigned choose(const Zone &z) {
    if (!z.set || !valid_zone(z)) return TODO_NONE;
    chosen_ = z;
    return TODO_SAVE_CHOICE | TODO_APPLY;
  }
  // "Automatic": the choice is taken off, and the next that has spoken is used.
  unsigned automatic() {
    if (!chosen_.set) return TODO_NONE;
    chosen_ = Zone{};
    return TODO_SAVE_CHOICE | TODO_APPLY;
  }
  // The phone's or computer's own, sent by the page by itself. It never replaces a choice on the page. It is sent
  // only while no Home Assistant has connected since the start (the caller refuses it otherwise), so it replaces
  // a remembered Home Assistant zone: that one may have come from any program that connected once (an ESPHome
  // client sends its own computer's zone). Home Assistant's is taken back the next time it sets the clock.
  // Another phone's replaces an earlier phone's.
  unsigned browser(const Zone &z) {
    if (!z.set || !valid_zone(z) || chosen_.set) return TODO_NONE;
    if (!kept_.ha_set && kept_.browser.set && same(of_zone(kept_.browser), of_zone(z))) return TODO_NONE;
    kept_.ha_set = 0;
    kept_.browser = z;
    return TODO_KEEP | TODO_APPLY;
  }
  // Home Assistant reported one (the clock was found written by someone else): kept when it is new, and the clock
  // is written again either way (with the timezone in use, which is this one unless its people chose another).
  unsigned reported(const Tz &tz) {
    if (!valid(tz)) return TODO_APPLY;
    if (kept_.ha_set && same(kept_.ha, tz)) return TODO_APPLY;
    kept_.ha = plain(tz);
    kept_.ha_set = 1;
    return TODO_KEEP | TODO_APPLY;
  }

 private:
  Tz built_{};
  Zone chosen_{};
  ZoneKept kept_{};
};

// For the page (ZoneNow), and in one line for Home Assistant's "Time Zone": "Central (Chicago), chosen on the page".
inline ZoneNow now_of(const Book &book) {
  ZoneNow now;
  now.name = book.name();
  now.rule = posix(book.tz());
  now.from = source_key(book.source());
  if (book.ha_known()) now.ha = posix(book.ha());
  return now;
}
inline std::string told(const Book &book) {
  const Source source = book.source();
  std::string text = *book.name() != 0 ? std::string(book.name()) : posix(book.tz());
  text += source == Source::CHOSEN ? ", chosen on the page" : source == Source::HOME_ASSISTANT ? ", from Home Assistant"
          : source == Source::BROWSER ? ", from the phone it was set up with" : ", built in";
  return text;
}

}  // namespace esphome::hatch_web::zones
