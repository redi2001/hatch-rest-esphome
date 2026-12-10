#pragma once
// One schedule, one record: when it runs, what it starts, for how long, whether it is paused, and its options (a slow
// light at either end, the colours of a sunrise, a slow sound, starts to leave out, "only once"). All of the Hatch's
// schedules, with the size of the touch ring, are one stored record (ScheduleBook), written in one go.
//
// What is NOT here: whether a schedule is a wake-up alarm, and its snooze. Those are part of the plan of the favourite
// the schedule starts (RoutinePlan, routine.h): the plan says, step by step, what a tap on the top does, a snoozed
// alarm comes back at a step of that plan, and a favourite on the touch ring can have no alarm at all. Two schedules
// that start the same favourite are two times for the same alarm.
//
// How the book is kept (StoredBook, book_at_start):
// - The book is the one record that counts. It is stored with a number that goes up with every write (its
//   generation), with the book it replaced, and with a checksum; one record is written whole or not at all.
// - Earlier builds kept a schedule in up to five records (ScheduleStore, ScheduleFades, the two ScheduleExtras and
//   ExtrasStamp). They are still written, as copies of the book, AFTER the book: a Hatch put back to an earlier
//   build finds its schedules as they were last stored here, less what that build cannot hold.
// - At a start the copies are compared with the book as a set. All as the book has them: nothing to do. Each one
//   either as the book has it or as the book before it had it: a write of the copies was not finished, the book
//   stands and they are written again. Any other content: another build wrote them, and its records are taken over
//   as a whole, the way that build reads them (book_from_older). Records of different writes are never merged
//   field by field.
// - The build of 2026.12.18 kept the book alone (the same key, another size). It does not read this record and
//   writes its own over it: finding that one says that build ran last, and its book is taken.
//
// Plain data and plain functions (no hardware): tests/host/hatch_plus/schedule_book_test.cpp.
#include "favorites.h"
#include <cstddef>

namespace esphome::hatch_plus {
constexpr uint32_t BOOK_STORAGE_KEY = 0x48505332;  // HPS2
constexpr uint32_t BOOK_VERSION = 1;          // of the book's content (ScheduleBook)
constexpr uint32_t STORED_BOOK_VERSION = 2;   // of the record that holds it (StoredBook)

// The first eight bytes are a ScheduleEntry, as every build has stored it.
struct Schedule : ScheduleEntry {
  uint8_t fade_in{0};    // minutes the light takes to come up at the start (0-60; 0: as any favourite)
  uint8_t fade_out{0};   // minutes before the end over which the light goes down to nothing (0-60)
  uint8_t sound_in{0};   // minutes the sound takes to come up, from a tenth of its volume (0-60)
  uint8_t skip{0};       // so many of the coming starts are left out (0-60); each one left out takes one off
  uint8_t once{0};       // 1: it runs one time, then pauses itself
  uint8_t sunrise{0};    // 1: while the light comes up over fade_in its colour goes the way of a sunrise (sunrise.h)
  uint8_t reserved[2]{};
};
struct ScheduleBook {
  uint32_t version{BOOK_VERSION};
  // Slots 0 .. ring_count-1 are the touch ring; 0 = no limit (see ScheduleStore).
  int32_t ring_count{0};
  Schedule entries[SCHEDULE_COUNT]{};
};
static_assert(sizeof(Schedule) == 16 && sizeof(ScheduleBook) == 8 + 16 * SCHEDULE_COUNT, "the stored schedule record has no padding");

// An entry that is not used holds nothing at all: two books that mean the same are the same bytes.
inline bool valid_schedule(const Schedule &s) {
  if (!valid_schedule_entry(s)) return false;
  if (!s.used) {
    const Schedule none{};
    return std::memcmp(&s, &none, sizeof(s)) == 0;
  }
  return s.fade_in <= FADE_MAX_MINUTES && s.fade_out <= FADE_MAX_MINUTES && s.sound_in <= SOUND_IN_MAX_MINUTES &&
         s.skip <= SKIP_MAX && s.once <= 1 && s.sunrise <= 1;
}
inline bool valid_schedule_book(const ScheduleBook &b) {
  if (b.version != BOOK_VERSION || b.ring_count < 0 || b.ring_count > static_cast<int>(FAVORITE_COUNT)) return false;
  for (const auto &s : b.entries) if (!valid_schedule(s)) return false;
  return true;
}
inline bool same_book(const ScheduleBook &a, const ScheduleBook &b) { return std::memcmp(&a, &b, sizeof(a)) == 0; }
// The same days and time: the same schedule ("another time is another schedule"; see schedule_identity).
inline bool same_schedule_time(const ScheduleEntry &a, const ScheduleEntry &b) { return schedule_identity(a) == schedule_identity(b); }
// An entry of an earlier build's record as a schedule without options.
inline Schedule schedule_of_entry(const ScheduleEntry &e) {
  Schedule s{};
  if (e.used) static_cast<ScheduleEntry &>(s) = e;
  return s;
}
// The book with `schedule` in entry `index`. False, and `book` as it was, when that cannot be stored: an index that
// is not there, an entry that is not used (taking one out is clear_schedule_in), a value out of range.
inline bool put_schedule_in(ScheduleBook &book, int index, const Schedule &schedule) {
  if (!valid_schedule_index(index) || !schedule.used || !valid_schedule(schedule)) return false;
  book.entries[index] = schedule;
  book.entries[index].reserved[0] = book.entries[index].reserved[1] = 0;
  return true;
}
inline bool clear_schedule_in(ScheduleBook &book, int index) {
  if (!valid_schedule_index(index)) return false;
  book.entries[index] = Schedule{};
  return true;
}

// ---- The stored record ---------------------------------------------------------------------------
// What is written under BOOK_STORAGE_KEY. `previous`: the book this one replaced (the same book where there was
// none), which is what the earlier builds' records still hold until they have been written after it.
struct StoredBook {
  uint32_t version{STORED_BOOK_VERSION};
  uint32_t generation{0};  // 1 for the first, one more with every write; never 0
  ScheduleBook book{};
  ScheduleBook previous{};
  uint32_t check{0};       // stored_book_check() of everything before it
};
static_assert(sizeof(StoredBook) == 12 + 2 * sizeof(ScheduleBook), "the stored book has no padding");
inline uint32_t stored_book_check(const StoredBook &s) {
  uint32_t hash = 2166136261u;
  const auto *bytes = reinterpret_cast<const uint8_t *>(&s);
  for (size_t i = 0; i < sizeof(StoredBook) - sizeof(uint32_t); i++) hash = (hash ^ bytes[i]) * 16777619u;
  return hash;
}
inline uint32_t next_generation(uint32_t generation) { return generation + 1u != 0 ? generation + 1u : 1u; }
inline StoredBook stored_book_of(uint32_t generation, const ScheduleBook &book, const ScheduleBook &previous) {
  StoredBook s{};
  s.generation = generation;
  s.book = book;
  s.previous = previous;
  s.check = stored_book_check(s);
  return s;
}
inline bool valid_stored_book(const StoredBook &s) {
  return s.version == STORED_BOOK_VERSION && s.generation != 0 && s.check == stored_book_check(s) &&
         valid_schedule_book(s.book) && valid_schedule_book(s.previous);
}

// ---- The records of earlier builds ---------------------------------------------------------------
struct OlderScheduleRecords {
  ScheduleStore store{};
  ScheduleFades fades{};
  LegacyScheduleExtras legacy_extras{};
  ScheduleExtras extras{};
  ExtrasStamp stamp{};
};
static_assert(sizeof(ScheduleStore) == 72 && sizeof(ScheduleFades) == 20 && sizeof(LegacyScheduleExtras) == 28 &&
              sizeof(ScheduleExtras) == 36 && sizeof(ExtrasStamp) == 8 + 4 * SCHEDULE_COUNT, "earlier builds' records keep their size");
// The book as earlier builds keep it. This is what is written beside the book, and what a start compares with.
inline OlderScheduleRecords older_records_of(const ScheduleBook &book) {
  OlderScheduleRecords r{};
  r.store.ring_count = book.ring_count;
  for (size_t i = 0; i < SCHEDULE_COUNT; i++) {
    const auto &s = book.entries[i];
    r.store.entries[i] = s;
    r.fades.in[i] = s.fade_in;
    r.fades.out[i] = s.fade_out;
    r.extras.sound_in[i] = s.sound_in;
    r.extras.skip[i] = s.skip;
    r.extras.once[i] = s.once;
    r.extras.sunrise[i] = s.sunrise;
  }
  r.legacy_extras = legacy_of_schedule_extras(r.extras);
  r.stamp = extras_stamp(r.extras, r.store);
  return r;
}
// The records one by one, in the order they are written.
constexpr size_t OLDER_RECORD_COUNT = 5;
inline bool same_older_record(size_t which, const OlderScheduleRecords &a, const OlderScheduleRecords &b) {
  switch (which) {
    case 0: return std::memcmp(&a.store, &b.store, sizeof(a.store)) == 0;
    case 1: return std::memcmp(&a.fades, &b.fades, sizeof(a.fades)) == 0;
    case 2: return std::memcmp(&a.legacy_extras, &b.legacy_extras, sizeof(a.legacy_extras)) == 0;
    case 3: return std::memcmp(&a.extras, &b.extras, sizeof(a.extras)) == 0;
    default: return same_extras_stamp(a.stamp, b.stamp);
  }
}
inline bool same_older_records(const OlderScheduleRecords &a, const OlderScheduleRecords &b) {
  for (size_t i = 0; i < OLDER_RECORD_COUNT; i++) if (!same_older_record(i, a, b)) return false;
  return true;
}
// What a start found in flash: each record that was there, whole and valid.
struct OlderRecordsFound {
  OlderScheduleRecords records{};
  bool store{false}, fades{false}, legacy_extras{false}, extras{false}, stamp{false};
  bool any() const { return store || fades || legacy_extras || extras || stamp; }
  bool whole() const { return store && fades && legacy_extras && extras && stamp; }
};
// The schedules as the builds before the book read their records, each record that is there. A record
// that is missing or damaged gives nothing (no schedules, no fades, no options) and leaves the others as they are.
// The options are read as the build before read them: its own record, put right by the stamp for what a still
// earlier build changed since; without that record, the earlier one (which has no sunrise).
inline ScheduleBook book_from_older(const OlderRecordsFound &f) {
  ScheduleBook book{};
  if (f.store) {
    book.ring_count = f.records.store.ring_count;
    for (size_t i = 0; i < SCHEDULE_COUNT; i++) book.entries[i] = schedule_of_entry(f.records.store.entries[i]);
  }
  ScheduleExtras x{};
  if (f.extras) {
    x = f.records.extras;
    const ScheduleStore none{};
    if (f.stamp) extras_after_older_build(x, f.legacy_extras ? &f.records.legacy_extras : nullptr, f.records.stamp, f.store ? f.records.store : none);
  } else if (f.legacy_extras) {
    migrate_legacy_schedule_extras(f.records.legacy_extras, x);
  }
  for (size_t i = 0; i < SCHEDULE_COUNT; i++) {
    auto &s = book.entries[i];
    if (!s.used) continue;
    if (f.fades) {
      s.fade_in = f.records.fades.in[i];
      s.fade_out = f.records.fades.out[i];
    }
    s.sound_in = x.sound_in[i];
    s.skip = x.skip[i];
    s.once = x.once[i];
    s.sunrise = x.sunrise[i];
  }
  return book;
}
// ---- A start -------------------------------------------------------------------------------------
enum class BookFrom : uint8_t {
  NOTHING,          // nothing is stored
  BOOK,             // the stored book, with its copies in step
  BOOK_ALONE,       // the stored book; its copies are missing, damaged or from the book before it
  OLDER_BUILD,      // the earlier builds' records, written by another build since the book was
  EARLIER_BOOK,     // the book as 2026.12.18 kept it
  EARLIER_RECORDS,  // the earlier builds' records, where there is no book that can be read
};
struct BookStart {
  ScheduleBook book{}, previous{};
  uint32_t generation{0};
  BookFrom from{BookFrom::NOTHING};
  bool write_book{false};      // the stored record is to be written
  bool copies_in_step{false};  // flash holds exactly older_records_of(book)
};
// What a start makes of what it found. `stored`: this build's record, read and valid (else null). `earlier`: the
// book of 2026.12.18 under the same key, read and valid (else null). `found`: the earlier builds' records.
//
// With a stored book the copies are told apart record by record: one that is neither what the book gives nor what
// the book before it gave was written by another build. An edit on a build from before 2026.12.18 that leaves
// every record exactly as either of the two is not seen (it would have to undo the last save made here, to the
// byte); 2026.12.18 itself always leaves its own book, so nothing it changes is missed.
inline BookStart book_at_start(const StoredBook *stored, const ScheduleBook *earlier, const OlderRecordsFound &found) {
  BookStart out;
  const auto take_records = [&out, &found]() {
    out.book = book_from_older(found);
    out.previous = out.book;
    out.write_book = true;
  };
  if (stored != nullptr) {
    out.book = stored->book;
    out.previous = stored->previous;
    out.generation = stored->generation;
    out.from = BookFrom::BOOK_ALONE;
    if (found.whole()) {
      const OlderScheduleRecords now = older_records_of(stored->book), before = older_records_of(stored->previous);
      bool in_step = true, ours = true;
      for (size_t i = 0; i < OLDER_RECORD_COUNT; i++) {
        const bool current = same_older_record(i, found.records, now);
        in_step = in_step && current;
        ours = ours && (current || same_older_record(i, found.records, before));
      }
      if (in_step) {
        out.from = BookFrom::BOOK;
      } else if (!ours) {
        take_records();
        out.generation = next_generation(stored->generation);
        out.from = BookFrom::OLDER_BUILD;
      }
    }
  } else if (earlier != nullptr) {
    out.generation = 1;
    if (found.whole() && !same_older_records(found.records, older_records_of(*earlier))) {
      take_records();
      out.from = BookFrom::OLDER_BUILD;
    } else {
      out.book = out.previous = *earlier;
      out.write_book = true;
      out.from = BookFrom::EARLIER_BOOK;
    }
  } else if (found.any()) {
    out.generation = 1;
    take_records();
    out.from = BookFrom::EARLIER_RECORDS;
  }
  out.copies_in_step = found.whole() && same_older_records(found.records, older_records_of(out.book));
  return out;
}

// ---- The revision of what is kept ------------------------------------------------------------------
// One number for "the touch ring, the schedules and their options", for whoever shows or edits them (the Hatch's
// page, Home Assistant): it changes with every write of the favourites or the book, whoever made it, so a reader
// knows to read again and a writer can say which state its change was made for. It is not kept itself; what is kept
// is how often the Hatch has started (one small write a start), and the number begins at that count times 65536:
// a value seen before a restart is not given again after it for other contents.
constexpr uint32_t REVISION_SEED_KEY = 0x48505256;  // HPRV
constexpr uint32_t REVISION_SEED_MAGIC = 0x48505256;
struct RevisionSeed {
  uint32_t magic;
  uint32_t starts;
};
inline uint32_t first_revision(uint32_t starts) { return starts * 65536u + 1u; }

// ---- The clock's tick ----------------------------------------------------------------------------
// The local time as the Hatch's clock gives it. `local_date`: a number that is another one each day (the year and
// the day of the year); `day_of_week`: 1 = Sunday ... 7 = Saturday.
struct ClockReading {
  bool valid{false};
  int day_of_week{0}, hour{0}, minute{0};
  uint32_t local_date{0};
};
// Asked once a second: whether the schedules are to look at this minute now. `usable`: the clock is valid and has
// been set since the start; `ready`: the controller takes ticks (see HatchPlus::ticks_ready); `ticked_minute`: the
// minute of the day last looked at, -1 for none. A minute that is not the one last looked at is looked at, whether
// the clock went on, jumped ahead or went back: what a minute skipped or seen twice means is the controller's to say.
inline bool minute_tick_due(bool usable, bool ready, const ClockReading &now, int ticked_minute) {
  return usable && ready && now.hour * 60 + now.minute != ticked_minute;
}
}  // namespace esphome::hatch_plus
