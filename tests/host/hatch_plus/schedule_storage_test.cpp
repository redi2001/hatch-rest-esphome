// How the schedule book is kept (schedules.h, schedule_records.h): the stored record with its generation and
// checksum; the records of 2026.12.18 byte for byte as that build wrote them; a power cut at every point of a write
// and of a start; an earlier build's edits after a roll-back, each kind, taken over as a whole; writes that fail;
// damaged records; what an earlier build finds; how many records a save writes.
#include "hatch_plus.h"
#include "fixtures_2026_12_18.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace esphome;
using namespace esphome::hatch_plus;
namespace fx = fixtures_2026_12_18;
using Bytes = std::vector<uint8_t>;

struct Rig {
  light::LightState light, clock;
  media_player::MediaPlayer player;
  select::Select stock;
  switch_::Switch repeat, show_clock;
  text::Text text;
  hatch_display::HatchDisplay display;
  HatchPlus controller;
  Rig() {
    controller.set_light(&light); controller.set_media_player(&player);
    controller.set_stock_sound(&stock); controller.set_loop_switch(&repeat);
    controller.set_clock_switch(&show_clock); controller.set_clock_light(&clock);
    controller.set_text(&text); controller.set_display(&display);
    controller.set_stock_interaction(true);
    controller.setup();
  }
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 20) { clock_ms += 20; controller.loop(); } }
  const ScheduleBook &book() const { return controller.schedule_store(); }
};
static const uint32_t COPY_KEYS[] = {SCHEDULE_STORAGE_KEY, FADE_STORAGE_KEY, LEGACY_EXTRAS_STORAGE_KEY, EXTRAS_STORAGE_KEY, EXTRAS_STAMP_KEY};
static void fresh() { preferences = Preferences{}; clock_ms += 100000; }
static void on_disk(uint32_t key, const Bytes &b) { preferences.disk[key] = b; preferences.exists = true; }
template<typename T> static void put(uint32_t key, const T &value) {
  const auto *b = reinterpret_cast<const uint8_t *>(&value);
  on_disk(key, Bytes(b, b + sizeof(T)));
}
template<typename T> static T read(uint32_t key) {
  T value; const auto &b = preferences.disk.at(key);
  assert(b.size() == sizeof(T)); std::memcpy(&value, b.data(), sizeof(T)); return value;
}
template<typename T> static T of(const Bytes &b) { T value; assert(b.size() == sizeof(T)); std::memcpy(&value, b.data(), sizeof(T)); return value; }
static void count() { preferences.saves = preferences.syncs = preferences.writes = 0; }
static StoredBook stored() { return read<StoredBook>(BOOK_STORAGE_KEY); }
// The six records of one of the fixture sets.
struct Set { const Bytes &book, &store, &fades, &legacy, &extras, &stamp; };
static const Set BEFORE{fx::BEFORE_BOOK, fx::BEFORE_STORE, fx::BEFORE_FADES, fx::BEFORE_LEGACY_EXTRAS, fx::BEFORE_EXTRAS, fx::BEFORE_STAMP};
static const Set AFTER{fx::AFTER_BOOK, fx::AFTER_STORE, fx::AFTER_FADES, fx::AFTER_LEGACY_EXTRAS, fx::AFTER_EXTRAS, fx::AFTER_STAMP};
static const Set RING{fx::RING_BOOK, fx::RING_STORE, fx::RING_FADES, fx::RING_LEGACY_EXTRAS, fx::RING_EXTRAS, fx::RING_STAMP};
static const Bytes &copy_of(const Set &s, int which) { return which == 0 ? s.store : which == 1 ? s.fades : which == 2 ? s.legacy : which == 3 ? s.extras : s.stamp; }
static void write(const Set &s, bool with_book = true) {
  if (with_book) on_disk(BOOK_STORAGE_KEY, s.book);
  for (int i = 0; i < 5; i++) on_disk(COPY_KEYS[i], copy_of(s, i));
}
// What flash holds for earlier builds, read the way they read it (each record at its own size, checked).
static OlderRecordsFound found_on_disk() {
  OlderRecordsFound f;
  const auto get = [](uint32_t key, void *to, size_t size) {
    const auto it = preferences.disk.find(key);
    if (it == preferences.disk.end() || it->second.size() != size) return false;
    std::memcpy(to, it->second.data(), size); return true;
  };
  f.store = get(SCHEDULE_STORAGE_KEY, &f.records.store, sizeof(ScheduleStore)) && valid_schedule_store(f.records.store);
  f.fades = get(FADE_STORAGE_KEY, &f.records.fades, sizeof(ScheduleFades)) && valid_schedule_fades(f.records.fades);
  f.legacy_extras = get(LEGACY_EXTRAS_STORAGE_KEY, &f.records.legacy_extras, sizeof(LegacyScheduleExtras)) && valid_legacy_schedule_extras(f.records.legacy_extras);
  f.extras = get(EXTRAS_STORAGE_KEY, &f.records.extras, sizeof(ScheduleExtras)) && valid_schedule_extras(f.records.extras);
  f.stamp = get(EXTRAS_STAMP_KEY, &f.records.stamp, sizeof(ExtrasStamp)) && f.records.stamp.version == EXTRAS_STAMP_VERSION;
  return f;
}
// Flash is whole: the stored record is valid, holds `book`, and every copy is what the book gives.
static bool in_step_with(const ScheduleBook &book) {
  const auto it = preferences.disk.find(BOOK_STORAGE_KEY);
  if (it == preferences.disk.end() || it->second.size() != sizeof(StoredBook)) return false;
  const StoredBook s = stored();
  const OlderRecordsFound f = found_on_disk();
  return valid_stored_book(s) && same_book(s.book, book) && f.whole() && same_older_records(f.records, older_records_of(book));
}
// The build of 2026.12.18 at a start: its book under the key at 136 bytes if it is there, else (as here, after this
// build) the book it makes from the five records.
static ScheduleBook as_2026_12_18_reads() {
  const auto &b = preferences.disk.at(BOOK_STORAGE_KEY);
  if (b.size() == sizeof(ScheduleBook)) return of<ScheduleBook>(b);
  return book_from_older(found_on_disk());
}
static Schedule sched(uint8_t days, uint8_t hour, uint8_t minute, uint8_t slot, uint16_t minutes) {
  Schedule s{}; s.used = 1; s.days = days; s.hour = hour; s.minute = minute; s.slot = slot; s.minutes = minutes; return s;
}
// A book with every kind of schedule, stored by this build.
static ScheduleBook sample() {
  ScheduleBook b{};
  b.ring_count = 4;
  b.entries[0] = sched(62, 6, 30, 9, 45); b.entries[0].fade_in = 20; b.entries[0].sunrise = 1; b.entries[0].sound_in = 12;
  b.entries[1] = sched(127, 19, 0, 8, 120); b.entries[1].paused = 1; b.entries[1].skip = 60;
  b.entries[3] = sched(65, 7, 15, 7, 1440); b.entries[3].fade_in = 15; b.entries[3].fade_out = 10; b.entries[3].sound_in = 7; b.entries[3].skip = 3; b.entries[3].once = 1; b.entries[3].sunrise = 1;
  b.entries[5] = sched(1, 12, 0, 6, 0); b.entries[5].fade_in = 10; b.entries[5].sunrise = 1;
  assert(valid_schedule_book(b));
  return b;
}
static ScheduleBook other() {   // differs from sample() in every one of the five copies
  ScheduleBook b = sample();
  b.entries[5].hour = 13; b.entries[5].fade_out = 5; b.entries[5].skip = 2; b.entries[0].sunrise = 0; b.entries[1].paused = 0;
  return b;
}
static void store_sample() { fresh(); Rig r; assert(r.controller.replace_stores(r.controller.favorite_store(), sample()) && in_step_with(sample())); }

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  {  // The stored record: its size, its checksum, its number.
    static_assert(sizeof(StoredBook) == 284, "the stored book's size");
    const StoredBook s = stored_book_of(7, sample(), other());
    assert(valid_stored_book(s) && s.version == 2 && s.generation == 7);
    auto bytes = Bytes(reinterpret_cast<const uint8_t *>(&s), reinterpret_cast<const uint8_t *>(&s) + sizeof(s));
    for (size_t i = 0; i < bytes.size(); i++) {   // any one byte changed: not valid
      Bytes bad = bytes; bad[i] ^= 0x10;
      assert(!valid_stored_book(of<StoredBook>(bad)));
    }
    StoredBook zero = stored_book_of(0, sample(), sample()); assert(!valid_stored_book(zero));
    assert(next_generation(1) == 2 && next_generation(0xFFFFFFFFu) == 1);
    // The copies give the book back, whatever it holds: what an earlier build reads is what was stored.
    for (const ScheduleBook &b : {sample(), other(), ScheduleBook{}}) {
      OlderRecordsFound f; f.records = older_records_of(b); f.store = f.fades = f.legacy_extras = f.extras = f.stamp = true;
      assert(same_book(book_from_older(f), b));
    }
    std::printf("record: ok\n");
  }
  {  // book_at_start, case by case.
    const ScheduleBook a = sample(), b = other();
    const StoredBook s = stored_book_of(5, b, a);
    OlderRecordsFound f; f.store = f.fades = f.legacy_extras = f.extras = f.stamp = true;
    f.records = older_records_of(b);
    BookStart st = book_at_start(&s, nullptr, f);
    assert(st.from == BookFrom::BOOK && same_book(st.book, b) && st.generation == 5 && !st.write_book && st.copies_in_step);
    // Every mix of "as the book" and "as the book before it": the book stands.
    for (int mix = 0; mix < 31; mix++) {
      const OlderScheduleRecords now = older_records_of(b), before = older_records_of(a);
      f.records = now;
      if (mix & 1) f.records.store = before.store;
      if (mix & 2) f.records.fades = before.fades;
      if (mix & 4) f.records.legacy_extras = before.legacy_extras;
      if (mix & 8) f.records.extras = before.extras;
      if (mix & 16) f.records.stamp = before.stamp;
      st = book_at_start(&s, nullptr, f);
      assert(same_book(st.book, b) && st.generation == 5 && !st.write_book);
      assert(st.from == (mix == 0 ? BookFrom::BOOK : BookFrom::BOOK_ALONE) && st.copies_in_step == (mix == 0));
    }
    // A copy that is missing: the book stands, whatever the others hold.
    f.records = older_records_of(a); f.records.store.entries[0].hour = 9; f.fades = false;
    st = book_at_start(&s, nullptr, f);
    assert(st.from == BookFrom::BOOK_ALONE && same_book(st.book, b) && !st.write_book && !st.copies_in_step);
    f.fades = true;
    // One record that is neither: another build wrote, and its records are the schedules, whole.
    f.records = older_records_of(b); f.records.store.entries[1].paused = 1;
    st = book_at_start(&s, nullptr, f);
    assert(st.from == BookFrom::OLDER_BUILD && st.write_book && st.generation == 6 && st.book.entries[1].paused == 1 && same_book(st.book, book_from_older(f)) && same_book(st.previous, st.book));
    // The book of 2026.12.18.
    f.records = older_records_of(a);
    st = book_at_start(nullptr, &a, f);
    assert(st.from == BookFrom::EARLIER_BOOK && same_book(st.book, a) && st.generation == 1 && st.write_book && st.copies_in_step);
    f.records.fades.in[0] = 33;
    st = book_at_start(nullptr, &a, f);
    assert(st.from == BookFrom::OLDER_BUILD && st.book.entries[0].fade_in == 33 && st.generation == 1 && st.write_book);
    f.stamp = false;
    st = book_at_start(nullptr, &a, f);
    assert(st.from == BookFrom::EARLIER_BOOK && same_book(st.book, a) && !st.copies_in_step);
    // No book.
    f.stamp = true;
    st = book_at_start(nullptr, nullptr, f);
    assert(st.from == BookFrom::EARLIER_RECORDS && st.book.entries[0].fade_in == 33 && st.generation == 1 && st.write_book);
    st = book_at_start(nullptr, nullptr, OlderRecordsFound{});
    assert(st.from == BookFrom::NOTHING && !st.write_book && st.generation == 0);
    std::printf("start rule: ok\n");
  }
  {  // A Hatch on 2026.12.18, byte for byte: the update writes one record (the book), keeps every schedule, and leaves
     // the five records beside it as they are.
    for (const Set *set : {&BEFORE, &AFTER, &RING}) {
      fresh(); write(*set);
      const ScheduleBook was = of<ScheduleBook>(set->book);
      assert(valid_schedule_book(was));
      { count(); Rig r; assert(same_book(r.book(), was) && preferences.writes == 1 && in_step_with(was)); }
      assert(stored().generation == 1 && same_book(stored().previous, was));
      for (int i = 0; i < 5; i++) assert(preferences.disk.at(COPY_KEYS[i]) == copy_of(*set, i));
      { count(); Rig r; assert(same_book(r.book(), was) && preferences.saves == 0); }
    }
    {
      fresh(); write(BEFORE);
      Rig r;
      const auto &b = r.book();
      assert(b.ring_count == 4 && r.controller.schedule_count() == 4);
      assert(b.entries[0].paused == 1 && b.entries[0].fade_in == 20 && b.entries[0].fade_out == 4 && b.entries[0].sound_in == 12 && b.entries[0].sunrise == 1);
      assert(b.entries[1].paused == 1 && b.entries[1].skip == 60 && b.entries[1].minutes == 120);
      assert(b.entries[3].fade_in == 15 && b.entries[3].fade_out == 10 && b.entries[3].sound_in == 7 && b.entries[3].skip == 1 && b.entries[3].once == 1 && b.entries[3].sunrise == 1);
      assert(b.entries[5].days == 1 && b.entries[5].hour == 12 && b.entries[5].slot == 6 && b.entries[5].fade_in == 10 && b.entries[5].sunrise == 1);
    }
    {
      fresh(); write(RING);
      Rig r;
      assert(r.controller.ring_count() == 6 && r.controller.schedule_count() == 0);
    }
    // That build's own unfinished write (it wrote its five records first and its book last): the first `k` records
    // are of the save that was under way, the rest and the book of the one before. Its records count, as a set, the
    // way that build reads them; with all five written it is the save itself.
    for (int k = 1; k <= 5; k++) {
      fresh(); write(BEFORE);
      for (int i = 0; i < k; i++) on_disk(COPY_KEYS[i], copy_of(AFTER, i));
      const ScheduleBook expected = book_from_older(found_on_disk());
      assert(valid_schedule_book(expected));
      if (k == 5) assert(same_book(expected, of<ScheduleBook>(AFTER.book)));
      { Rig r; assert(same_book(r.book(), expected) && in_step_with(expected)); }
      { count(); Rig r; assert(same_book(r.book(), expected) && preferences.saves == 0); }
    }
    // Its book damaged, or not there: from its five records, which it kept current.
    for (int damage = 0; damage < 3; damage++) {
      fresh(); write(AFTER, damage != 0);
      if (damage == 1) preferences.disk.at(BOOK_STORAGE_KEY).pop_back();
      if (damage == 2) preferences.disk.at(BOOK_STORAGE_KEY)[8 + 2] = 24;
      Rig r;
      assert(same_book(r.book(), of<ScheduleBook>(AFTER.book)) && in_step_with(r.book()));
    }
    // A record beside it damaged or gone: its book stands, and the record is written again.
    for (int which = 0; which < 5; which++) {
      for (int damage = 0; damage < 2; damage++) {
        fresh(); write(BEFORE);
        if (damage == 0) preferences.disk.erase(COPY_KEYS[which]);
        else preferences.disk.at(COPY_KEYS[which])[0] = 9;   // a version no build writes
        Rig r;
        assert(same_book(r.book(), of<ScheduleBook>(BEFORE.book)) && in_step_with(r.book()) && preferences.disk.at(COPY_KEYS[which]) == copy_of(BEFORE, which));
      }
    }
    std::printf("from 2026.12.18: ok\n");
  }
  {  // What an earlier build finds after this one stored: valid records of its own, and in them the schedules as
     // they are (2026.12.18 with the sunrise, a build before the sunrise without it).
    store_sample();
    const auto store = read<ScheduleStore>(SCHEDULE_STORAGE_KEY);
    const auto fades = read<ScheduleFades>(FADE_STORAGE_KEY);
    const auto legacy = read<LegacyScheduleExtras>(LEGACY_EXTRAS_STORAGE_KEY);
    assert(valid_schedule_store(store) && valid_schedule_fades(fades) && valid_legacy_schedule_extras(legacy));
    assert(store.ring_count == 4 && store.entries[3].minutes == 1440 && store.entries[1].paused == 1 && fades.in[0] == 20 && fades.out[3] == 10 &&
           legacy.sound_in[0] == 12 && legacy.skip[1] == 60 && legacy.once[3] == 1);
    assert(preferences.disk.at(BOOK_STORAGE_KEY).size() != sizeof(ScheduleBook));   // 2026.12.18 does not take this record for its book
    assert(same_book(as_2026_12_18_reads(), sample()));
    // The records are the same bytes that 2026.12.18 itself writes for these schedules.
    fresh(); write(BEFORE);
    { Rig r; assert(r.controller.replace_stores(r.controller.favorite_store(), of<ScheduleBook>(AFTER.book))); }
    for (int i = 0; i < 5; i++) assert(preferences.disk.at(COPY_KEYS[i]) == copy_of(AFTER, i));
    std::printf("what an earlier build finds: ok\n");
  }
  {  // The power goes at every point of a save that changes all six records: the next start has the schedules of
     // before the save (the book was not written) or of the save (it was), never a mix, and leaves flash whole.
    for (int cut = 0; cut <= 6; cut++) {
      store_sample();
      const uint32_t generation = stored().generation;
      {
        Rig r;
        preferences.cut_after = cut;
        r.controller.replace_stores(r.controller.favorite_store(), other());
        preferences.cut_after = -1;
      }
      const ScheduleBook expected = cut == 0 ? sample() : other();
      { Rig r; assert(same_book(r.book(), expected) && in_step_with(expected)); }
      assert(stored().generation == (cut == 0 ? generation : generation + 1));
      { count(); Rig r; assert(same_book(r.book(), expected) && preferences.saves == 0); }
      // And an earlier build started right after that start reads the same.
      assert(same_book(as_2026_12_18_reads(), expected));
    }
    // The same for each single setter.
    for (int kind = 0; kind < 6; kind++) {
      for (int cut = 0; cut <= 4; cut++) {
        store_sample();
        ScheduleBook expected = sample();
        {
          Rig r;
          auto &c = r.controller;
          preferences.cut_after = cut;
          if (kind == 0) c.set_schedule(0, 62, 6, 45, 9, 45);
          if (kind == 1) c.set_schedule_fades(0, 5, 6);
          if (kind == 2) c.set_schedule_options(0, 3, true);
          if (kind == 3) c.set_schedule_skip(0, 9);
          if (kind == 4) c.set_schedule_sunrise(0, false);
          if (kind == 5) c.clear_schedule(3);
          preferences.cut_after = -1;
          if (cut != 0) { expected = r.book(); assert(!same_book(expected, sample())); }
        }
        { Rig r; assert(same_book(r.book(), expected) && in_step_with(expected)); }
      }
    }
    std::printf("power cut in a save: ok\n");
  }
  {  // After a roll-back: what a build from before the book changes in its own three records (it does not know the
     // others) is taken over at the next start here, each kind of change, and nothing else moves. The sunrise, which
     // that build cannot hold, stays with a schedule that keeps its days and time and goes from one that does not.
    struct Edit { const char *name; void (*apply)(ScheduleStore &, ScheduleFades &, LegacyScheduleExtras &); void (*expect)(ScheduleBook &); };
    const Edit edits[] = {
      {"time", [](ScheduleStore &s, ScheduleFades &, LegacyScheduleExtras &) { s.entries[0].minute = 45; }, [](ScheduleBook &b) { b.entries[0].minute = 45; b.entries[0].sunrise = 0; }},
      {"days", [](ScheduleStore &s, ScheduleFades &, LegacyScheduleExtras &) { s.entries[3].days = 127; }, [](ScheduleBook &b) { b.entries[3].days = 127; b.entries[3].sunrise = 0; }},
      {"minutes", [](ScheduleStore &s, ScheduleFades &, LegacyScheduleExtras &) { s.entries[0].minutes = 90; }, [](ScheduleBook &b) { b.entries[0].minutes = 90; }},
      {"favourite", [](ScheduleStore &s, ScheduleFades &, LegacyScheduleExtras &) { s.entries[0].slot = 2; }, [](ScheduleBook &b) { b.entries[0].slot = 2; }},
      {"pause", [](ScheduleStore &s, ScheduleFades &, LegacyScheduleExtras &) { s.entries[0].paused = 1; s.entries[1].paused = 0; }, [](ScheduleBook &b) { b.entries[0].paused = 1; b.entries[1].paused = 0; }},
      {"fade", [](ScheduleStore &, ScheduleFades &f, LegacyScheduleExtras &) { f.in[0] = 0; f.out[5] = 30; }, [](ScheduleBook &b) { b.entries[0].fade_in = 0; b.entries[5].fade_out = 30; }},
      {"slow sound", [](ScheduleStore &, ScheduleFades &, LegacyScheduleExtras &x) { x.sound_in[0] = 0; x.sound_in[5] = 60; }, [](ScheduleBook &b) { b.entries[0].sound_in = 0; b.entries[5].sound_in = 60; }},
      {"skip", [](ScheduleStore &, ScheduleFades &, LegacyScheduleExtras &x) { x.skip[1] = 59; x.skip[3] = 0; }, [](ScheduleBook &b) { b.entries[1].skip = 59; b.entries[3].skip = 0; }},
      {"once", [](ScheduleStore &, ScheduleFades &, LegacyScheduleExtras &x) { x.once[3] = 0; x.once[5] = 1; }, [](ScheduleBook &b) { b.entries[3].once = 0; b.entries[5].once = 1; }},
      {"once, run", [](ScheduleStore &s, ScheduleFades &, LegacyScheduleExtras &x) { s.entries[3].paused = 1; x.once[3] = 0; x.skip[3] = 0; }, [](ScheduleBook &b) { b.entries[3].paused = 1; b.entries[3].once = 0; b.entries[3].skip = 0; }},
      {"clear", [](ScheduleStore &s, ScheduleFades &f, LegacyScheduleExtras &x) { s.entries[3] = ScheduleEntry{}; f.in[3] = f.out[3] = 0; x.sound_in[3] = x.skip[3] = x.once[3] = 0; }, [](ScheduleBook &b) { b.entries[3] = Schedule{}; }},
      {"clear, options left", [](ScheduleStore &s, ScheduleFades &, LegacyScheduleExtras &) { s.entries[3] = ScheduleEntry{}; }, [](ScheduleBook &b) { b.entries[3] = Schedule{}; }},
      {"new", [](ScheduleStore &s, ScheduleFades &f, LegacyScheduleExtras &x) { s.entries[2] = sched(3, 21, 5, 1, 30); f.out[2] = 8; x.skip[2] = 1; },
              [](ScheduleBook &b) { b.entries[2] = sched(3, 21, 5, 1, 30); b.entries[2].fade_out = 8; b.entries[2].skip = 1; }},
      {"another in its place", [](ScheduleStore &s, ScheduleFades &f, LegacyScheduleExtras &x) { s.entries[5] = sched(64, 5, 0, 0, 10); f.in[5] = 0; x.once[5] = 1; },
              [](ScheduleBook &b) { b.entries[5] = sched(64, 5, 0, 0, 10); b.entries[5].once = 1; }},
      {"ring", [](ScheduleStore &s, ScheduleFades &, LegacyScheduleExtras &) { s.ring_count = 7; }, [](ScheduleBook &b) { b.ring_count = 7; }},
      {"everything", [](ScheduleStore &s, ScheduleFades &f, LegacyScheduleExtras &x) { s.entries[0].hour = 5; s.entries[1] = ScheduleEntry{}; x.skip[1] = 0; f.in[3] = 1; x.sound_in[5] = 2; },
              [](ScheduleBook &b) { b.entries[0].hour = 5; b.entries[0].sunrise = 0; b.entries[1] = Schedule{}; b.entries[3].fade_in = 1; b.entries[5].sound_in = 2; }},
    };
    for (const auto &edit : edits) {
      // The start that takes the edit over is cut at every point too: the start after it ends with the same book.
      for (int cut = -1; cut <= 6; cut++) {
        store_sample();
        const uint32_t generation = stored().generation;
        auto store = read<ScheduleStore>(SCHEDULE_STORAGE_KEY);
        auto fades = read<ScheduleFades>(FADE_STORAGE_KEY);
        auto legacy = read<LegacyScheduleExtras>(LEGACY_EXTRAS_STORAGE_KEY);
        edit.apply(store, fades, legacy);
        assert(valid_schedule_store(store) && valid_schedule_fades(fades) && valid_legacy_schedule_extras(legacy));
        put(SCHEDULE_STORAGE_KEY, store); put(FADE_STORAGE_KEY, fades); put(LEGACY_EXTRAS_STORAGE_KEY, legacy);
        ScheduleBook expected = sample();
        edit.expect(expected);
        assert(valid_schedule_book(expected));
        if (cut >= 0) { preferences.cut_after = cut; { Rig r; } preferences.cut_after = -1; }
        { Rig r; if (!same_book(r.book(), expected)) { std::printf("roll-back edit '%s' (cut %d) is not taken over as it was made\n", edit.name, cut); return 1; } assert(in_step_with(expected)); }
        assert(stored().generation > generation);
        { count(); Rig r; assert(same_book(r.book(), expected) && preferences.saves == 0); }
      }
    }
    std::printf("roll-back to a build before the book: ok\n");
  }
  {  // A build that has the sunrise but not the book (it writes its options with the stamp of the schedule they are
     // for): another time with the sunrise kept, the sunrise taken off, the sunrise given.
    for (int kind = 0; kind < 3; kind++) {
      store_sample();
      auto store = read<ScheduleStore>(SCHEDULE_STORAGE_KEY);
      auto extras = read<ScheduleExtras>(EXTRAS_STORAGE_KEY);
      ScheduleBook expected = sample();
      if (kind == 0) { store.entries[0].minute = 45; expected.entries[0].minute = 45; }
      if (kind == 1) { extras.sunrise[3] = 0; expected.entries[3].sunrise = 0; }
      if (kind == 2) { extras.sunrise[1] = 1; expected.entries[1].sunrise = 1; }
      put(SCHEDULE_STORAGE_KEY, store); put(EXTRAS_STORAGE_KEY, extras);
      put(LEGACY_EXTRAS_STORAGE_KEY, legacy_of_schedule_extras(extras)); put(EXTRAS_STAMP_KEY, extras_stamp(extras, store));
      { Rig r; assert(same_book(r.book(), expected) && in_step_with(expected)); }
      { count(); Rig r; assert(same_book(r.book(), expected) && preferences.saves == 0); }
    }
    std::printf("roll-back to a build with the sunrise: ok\n");
  }
  {  // Back on 2026.12.18. At its start it finds no book of its own, makes one from the five records and writes it
     // over this build's record; whatever it then stores is in that book. The next start here takes its book.
    store_sample();
    put(BOOK_STORAGE_KEY, as_2026_12_18_reads());                    // its start
    { Rig r; assert(same_book(r.book(), sample()) && in_step_with(sample()) && stored().generation == 1); }   // nothing was changed there
    store_sample();
    ScheduleBook theirs = as_2026_12_18_reads();
    theirs.entries[0].hour = 5;                                      // another time, and it keeps the sunrise (it has it)
    theirs.entries[3] = Schedule{};
    theirs.entries[2] = sched(3, 21, 5, 1, 30); theirs.entries[2].sunrise = 1; theirs.entries[2].fade_in = 30;
    theirs.entries[1].skip = 0; theirs.entries[1].paused = 0;
    assert(valid_schedule_book(theirs));
    const OlderScheduleRecords copies = older_records_of(theirs);    // it writes these five, then its book
    put(SCHEDULE_STORAGE_KEY, copies.store); put(FADE_STORAGE_KEY, copies.fades); put(LEGACY_EXTRAS_STORAGE_KEY, copies.legacy_extras);
    put(EXTRAS_STORAGE_KEY, copies.extras); put(EXTRAS_STAMP_KEY, copies.stamp); put(BOOK_STORAGE_KEY, theirs);
    { count(); Rig r; assert(same_book(r.book(), theirs) && in_step_with(theirs) && preferences.writes == 1); }
    { count(); Rig r; assert(same_book(r.book(), theirs) && preferences.saves == 0); }
    std::printf("roll-back to 2026.12.18: ok\n");
  }
  {  // The stored book damaged with good copies: made again from them. Good book with damaged copies: the book.
    for (int damage = 0; damage < 4; damage++) {
      store_sample();
      auto &b = preferences.disk.at(BOOK_STORAGE_KEY);
      if (damage == 0) b.pop_back();
      if (damage == 1) b[20] ^= 1;                 // one bit in the book: the checksum says so
      if (damage == 2) b[283] ^= 0x80;             // one bit in the checksum
      if (damage == 3) preferences.disk.erase(BOOK_STORAGE_KEY);
      { Rig r; assert(same_book(r.book(), sample()) && in_step_with(sample())); }
      { count(); Rig r; assert(same_book(r.book(), sample()) && preferences.saves == 0); }
    }
    for (int which = 0; which < 5; which++) {
      for (int damage = 0; damage < 3; damage++) {
        store_sample();
        auto &b = preferences.disk.at(COPY_KEYS[which]);
        if (damage == 0) b.pop_back();
        if (damage == 1) b[0] = 9;
        if (damage == 2) preferences.disk.erase(COPY_KEYS[which]);
        { count(); Rig r; assert(same_book(r.book(), sample()) && in_step_with(sample()) && preferences.writes == 1); }
        assert(stored().generation == 1);
      }
    }
    std::printf("damaged records: ok\n");
  }
  {  // Writes that fail.
    {  // Nothing can be written, twice running, then it can: nothing changed in between, and flash was never mixed.
      store_sample();
      Rig r;
      preferences.sync_ok = false;
      assert(!r.controller.replace_stores(r.controller.favorite_store(), other()) && same_book(r.book(), sample()));
      assert(!r.controller.set_schedule_skip(0, 4) && same_book(r.book(), sample()) && in_step_with(sample()));
      preferences.sync_ok = true;
      assert(r.controller.replace_stores(r.controller.favorite_store(), other()) && in_step_with(other()));
    }
    {  // The book record cannot be written: the save fails, and no copy is touched.
      store_sample();
      Rig r;
      preferences.fail_key = BOOK_STORAGE_KEY;
      count();
      assert(!r.controller.replace_stores(r.controller.favorite_store(), other()) && same_book(r.book(), sample()) && preferences.writes == 0);
      assert(in_step_with(sample()));
      preferences.fail_key = 0;
      { Rig again; assert(same_book(again.book(), sample())); }
    }
    for (int which = 0; which < 5; which++) {
      // One copy cannot be written: the save itself is kept (the book is in flash), the other copies are written, and
      // a start then would let the book stand. The copy is tried again a minute later, and before the next save.
      for (int then = 0; then < 3; then++) {
        store_sample();
        Rig r;
        preferences.fail_key = COPY_KEYS[which];
        assert(r.controller.replace_stores(r.controller.favorite_store(), other()) && same_book(r.book(), other()));
        assert(!in_step_with(other()) && same_book(stored().book, other()) && same_book(stored().previous, sample()));
        if (then == 0) {            // a restart
          preferences.fail_key = 0;
          Rig again; assert(same_book(again.book(), other()) && in_step_with(other()));
        } else if (then == 1) {     // a minute
          r.run(30000); assert(!in_step_with(other()));
          preferences.fail_key = 0;
          r.run(61000); assert(in_step_with(other()));
        } else {                    // another save while it still fails: refused, the book is not written again
          assert(!r.controller.set_schedule_skip(0, 4) && same_book(stored().book, other()));
          preferences.fail_key = 0;
          assert(r.controller.set_schedule_skip(0, 4) && in_step_with(r.book()) && r.book().entries[0].skip == 4);
          Rig again; assert(again.book().entries[0].skip == 4 && same_book(again.book(), r.book()));
        }
      }
    }
    std::printf("failed writes: ok\n");
  }
  {  // How many records a save writes: the book and the copies that hold what changed. (The build before wrote the
     // same records, the copies first.)
    store_sample();
    Rig r;
    auto &c = r.controller;
    const auto writes = [&](bool ok) { const int n = ok ? preferences.writes : -1; count(); return n; };
    count();
    assert(writes(c.set_schedule(0, 62, 6, 45, 9, 45)) == 3);        // the book, HPS1, the stamp
    assert(writes(c.set_schedule(0, 62, 6, 45, 9, 50)) == 2);        // the book, HPS1
    assert(writes(c.set_schedule_paused(0, true)) == 2);             // the book, HPS1
    assert(writes(c.set_schedule_fades(0, 5, 6)) == 2);              // the book, HPF1
    assert(writes(c.set_schedule_options(0, 3, true)) == 4);         // the book, HPX1, HPX2, the stamp
    assert(writes(c.set_schedule_skip(0, 9)) == 4);                  // the book, HPX1, HPX2, the stamp
    assert(writes(c.set_schedule_sunrise(0, false)) == 2);           // the book, HPX2
    assert(writes(c.set_ring_count(5)) == 2);                        // the book, HPS1
    assert(writes(c.clear_schedule(3)) == 6);                        // all of them
    assert(writes(c.set_schedule_skip(0, 9)) == 0);                  // as it is: nothing
    assert(stored().generation == 10);                               // one more with every write of the book
    // The first schedule a Hatch ever stores: the book and all five copies, also those that hold nothing yet (an
    // earlier build reads each of them), and the next start has nothing to put right.
    fresh();
    { Rig first; count(); assert(first.controller.set_schedule(0, 127, 6, 0, 9, 10) && preferences.writes == 6 && in_step_with(first.book())); }
    { count(); Rig again; assert(again.controller.schedule_count() == 1 && preferences.saves == 0); }
    fresh();
    { Rig first; count(); assert(first.controller.set_ring_count(3) && preferences.writes == 6 && in_step_with(first.book())); }
    std::printf("writes for a save: ok\n");
  }
  std::printf("schedule storage: ok\n");
  return 0;
}
