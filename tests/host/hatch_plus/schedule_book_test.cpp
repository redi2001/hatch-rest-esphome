// One record for a schedule (schedules.h): put_schedule and the setters from before it; the book made from the
// records of earlier builds, byte for byte as those builds wrote them; what an earlier build changed after a roll-back;
// records that are damaged; a power cut in the middle of a write.
#include "hatch_plus.h"
#include "ring_model.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace esphome;
using namespace esphome::hatch_plus;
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
  void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 20) { clock_ms += 20; if (!player.queue.empty()) { player.tick(); if (player.stopping) player.finish_stop(); } controller.loop(); } }
  const Schedule &at(int i) const { return controller.schedule_store().entries[i]; }
};

// ---- The earlier builds' records, as bytes -------------------------------------------------------
static void u32(Bytes &b, size_t at, uint32_t v) { for (int i = 0; i < 4; i++) b[at + i] = static_cast<uint8_t>(v >> (8 * i)); }
// "HPS1": version 1, the ring's size, eight entries of eight bytes (used, days, hour, minute, slot, paused, minutes).
static Bytes store_bytes(int ring_count) { Bytes b(72, 0); u32(b, 0, 1); u32(b, 4, static_cast<uint32_t>(ring_count)); return b; }
static void entry(Bytes &b, int i, uint8_t days, uint8_t hour, uint8_t minute, uint8_t slot, uint8_t paused, uint16_t minutes) {
  const uint8_t e[8] = {1, days, hour, minute, slot, paused, static_cast<uint8_t>(minutes & 0xFF), static_cast<uint8_t>(minutes >> 8)};
  std::copy(e, e + 8, b.begin() + 8 + 8 * i);
}
// "HPF1": version 1, in[8], out[8].
static Bytes fade_bytes() { Bytes b(20, 0); u32(b, 0, 1); return b; }
// "HPX1": version 1, sound_in[8], skip[8], once[8].  "HPX2": version 2, the same and sunrise[8].
static Bytes legacy_extras_bytes() { Bytes b(28, 0); u32(b, 0, 1); return b; }
static Bytes extras_bytes() { Bytes b(36, 0); u32(b, 0, 2); return b; }
// "HPXS": version 1, the hash of HPX1 as the build wrote it, which schedule each entry held.
static Bytes stamp_bytes(const Bytes &legacy, const Bytes &store) {
  LegacyScheduleExtras x; std::memcpy(&x, legacy.data(), sizeof(x));
  ScheduleStore s; std::memcpy(&s, store.data(), sizeof(s));
  Bytes b(40, 0); u32(b, 0, 1); u32(b, 4, legacy_schedule_extras_hash(x));
  for (size_t i = 0; i < SCHEDULE_COUNT; i++) u32(b, 8 + 4 * i, schedule_identity(s.entries[i]));
  return b;
}
static void fresh() { preferences = Preferences{}; clock_ms += 100000; }
static void on_disk(uint32_t key, const Bytes &b) { preferences.disk[key] = b; preferences.exists = true; }
// From here: what the next start writes.
static void count() { preferences.saves = preferences.syncs = 0; }
static bool has(uint32_t key) { return preferences.disk.count(key) == 1; }
template<typename T> static T read(uint32_t key) {
  T value; const auto &b = preferences.disk.at(key);
  assert(b.size() == sizeof(T)); std::memcpy(&value, b.data(), sizeof(T)); return value;
}
static const uint32_t OLD_KEYS[] = {SCHEDULE_STORAGE_KEY, FADE_STORAGE_KEY, LEGACY_EXTRAS_STORAGE_KEY, EXTRAS_STORAGE_KEY, EXTRAS_STAMP_KEY};

// Three schedules as a build of 2026.12.13 or earlier left them: entry 0 plain; entry 1 paused; entry 3 with every
// option that build has.
struct Field {
  Bytes store = store_bytes(4), fades = fade_bytes(), legacy = legacy_extras_bytes();
  Field() {
    entry(store, 0, 62, 6, 30, 9, 0, 45);
    entry(store, 1, 127, 19, 0, 8, 1, 120);
    entry(store, 3, 65, 7, 15, 7, 0, 1440);
    fades[4 + 0] = 20;                        // entry 0: a slow start
    fades[4 + 3] = 15; fades[12 + 3] = 10;    // entry 3: in and out
    legacy[4 + 3] = 7; legacy[12 + 3] = 3; legacy[20 + 3] = 1;   // entry 3: slow sound, three to skip, once
    legacy[12 + 1] = 60;                      // entry 1 (paused): the most that can be skipped
  }
  void write() const { on_disk(SCHEDULE_STORAGE_KEY, store); on_disk(FADE_STORAGE_KEY, fades); on_disk(LEGACY_EXTRAS_STORAGE_KEY, legacy); }
};
static void check_field(const Rig &r, bool sunrise3 = false) {
  const auto &b = r.controller.schedule_store();
  assert(valid_schedule_book(b) && b.ring_count == 4 && r.controller.schedule_count() == 3);
  const auto &a = r.at(0);
  assert(a.used && a.days == 62 && a.hour == 6 && a.minute == 30 && a.slot == 9 && !a.paused && a.minutes == 45);
  assert(a.fade_in == 20 && a.fade_out == 0 && a.sound_in == 0 && a.skip == 0 && !a.once && !a.sunrise);
  const auto &p = r.at(1);
  assert(p.used && p.days == 127 && p.hour == 19 && p.minute == 0 && p.slot == 8 && p.paused == 1 && p.minutes == 120 && p.skip == 60);
  const auto &x = r.at(3);
  assert(x.used && x.days == 65 && x.hour == 7 && x.minute == 15 && x.slot == 7 && !x.paused && x.minutes == 1440);
  assert(x.fade_in == 15 && x.fade_out == 10 && x.sound_in == 7 && x.skip == 3 && x.once == 1 && x.sunrise == (sunrise3 ? 1 : 0));
  const Schedule none{};
  for (int i : {2, 4, 5, 6, 7}) assert(std::memcmp(&r.at(i), &none, sizeof(none)) == 0);
}
static Schedule every_option() {
  Schedule s{};
  s.used = 1; s.days = 0b0101010; s.hour = 23; s.minute = 59; s.slot = 5; s.paused = 1; s.minutes = 1440;
  s.fade_in = 60; s.fade_out = 59; s.sound_in = 58; s.skip = 57; s.once = 1; s.sunrise = 1;
  return s;
}

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  {  // The record itself, and what can be put into it.
    static_assert(sizeof(Schedule) == 16 && sizeof(ScheduleBook) == 136, "the stored record's size");
    assert(BOOK_STORAGE_KEY == 0x48505332 && BOOK_VERSION == 1 && STORED_BOOK_VERSION == 2 && sizeof(StoredBook) == 284);
    ScheduleBook book{};
    assert(valid_schedule_book(book));
    const Schedule good = every_option();
    assert(put_schedule_in(book, 7, good) && std::memcmp(&book.entries[7], &good, sizeof(good)) == 0 && valid_schedule_book(book));
    const ScheduleBook before = book;
    const auto refused = [&](Schedule s, int index = 0) { const bool ok = put_schedule_in(book, index, s); assert(same_book(book, before)); return !ok; };
    assert(refused(good, 8) && refused(good, -1));
    Schedule s = good; s.used = 0; assert(refused(s));                 // taking one out is clear_schedule_in
    s = good; s.used = 2; assert(refused(s));
    s = good; s.days = 0; assert(refused(s)); s.days = 128; assert(refused(s));
    s = good; s.hour = 24; assert(refused(s));
    s = good; s.minute = 60; assert(refused(s));
    s = good; s.slot = 10; assert(refused(s));
    s = good; s.paused = 2; assert(refused(s));
    s = good; s.minutes = 1441; assert(refused(s));
    s = good; s.fade_in = 61; assert(refused(s));
    s = good; s.fade_out = 61; assert(refused(s));
    s = good; s.sound_in = 61; assert(refused(s));
    s = good; s.skip = 61; assert(refused(s));
    s = good; s.once = 2; assert(refused(s));
    s = good; s.sunrise = 2; assert(refused(s));
    assert(!clear_schedule_in(book, 8) && clear_schedule_in(book, 7) && same_book(book, ScheduleBook{}));
    // An entry that is not used holds nothing: options without a schedule are not a valid book.
    book.entries[2].skip = 1; assert(!valid_schedule_book(book)); book.entries[2].skip = 0;
    book.version = 2; assert(!valid_schedule_book(book)); book.version = BOOK_VERSION;
    book.ring_count = 11; assert(!valid_schedule_book(book));
    std::printf("record: ok\n");
  }
  {  // put_schedule: every field there and back, through a restart; the book in one write, then the earlier records.
    fresh();
    {
      Rig r;
      assert(preferences.saves == 0 && !has(BOOK_STORAGE_KEY));      // a Hatch without schedules has no records
      const Schedule s = every_option();
      const int syncs = preferences.syncs;
      assert(r.controller.put_schedule(2, s) && preferences.syncs == syncs + 2);
      assert(std::memcmp(&r.at(2), &s, sizeof(s)) == 0);
      for (uint32_t key : OLD_KEYS) assert(has(key));
      assert(has(BOOK_STORAGE_KEY) && preferences.disk.at(BOOK_STORAGE_KEY).size() == 284);
      const int saves = preferences.saves;
      assert(r.controller.put_schedule(2, s) && preferences.saves == saves && preferences.syncs == syncs + 2);   // as it is: nothing written
      Schedule bad = s; bad.fade_in = 61;
      assert(!r.controller.put_schedule(2, bad) && !r.controller.put_schedule(8, s) && !r.controller.put_schedule(-1, s));
      bad = s; bad.used = 0;
      assert(!r.controller.put_schedule(2, bad) && preferences.saves == saves && std::memcmp(&r.at(2), &s, sizeof(s)) == 0);
      // One field at a time: only the records that hold it are handed over.
      Schedule t = s; t.fade_out = 3;
      assert(r.controller.put_schedule(2, t) && preferences.saves == saves + 2 && preferences.syncs == syncs + 4);   // the book and HPF1
      assert(read<ScheduleFades>(FADE_STORAGE_KEY).out[2] == 3);
    }
    {
      Rig r;
      Schedule t = every_option(); t.fade_out = 3;
      assert(std::memcmp(&r.at(2), &t, sizeof(t)) == 0 && r.controller.schedule_count() == 1);
    }
    std::printf("put_schedule: ok\n");
  }
  {  // The setters from before: each changes its own fields, writes once (the book, then its copies), and needs a
     // schedule to be there.
    fresh();
    Rig r;
    auto &c = r.controller;
    assert(!c.set_schedule_fades(0, 5, 5) && !c.set_schedule_options(0, 5, true) && !c.set_schedule_skip(0, 1) &&
           !c.set_schedule_sunrise(0, true) && !c.set_schedule_paused(0, true) && preferences.saves == 0);
    int syncs = preferences.syncs;
    const auto once_more = [&]() { const bool one = preferences.syncs == syncs + 2; syncs = preferences.syncs; return one; };
    assert(c.set_schedule(0, 62, 6, 30, 9, 45) && once_more());
    assert(r.at(0).used && r.at(0).days == 62 && r.at(0).hour == 6 && r.at(0).minute == 30 && r.at(0).slot == 9 && r.at(0).minutes == 45 && !r.at(0).paused);
    assert(c.set_schedule_fades(0, 15, 10) && once_more() && r.at(0).fade_in == 15 && r.at(0).fade_out == 10);
    assert(c.set_schedule_options(0, 7, true) && once_more() && r.at(0).sound_in == 7 && r.at(0).once == 1);
    assert(c.set_schedule_skip(0, 3) && once_more() && r.at(0).skip == 3);
    assert(c.set_schedule_sunrise(0, true) && once_more() && r.at(0).sunrise == 1);
    assert(c.set_schedule_paused(0, true) && once_more() && r.at(0).paused == 1);
    assert(r.at(0).fade_in == 15 && r.at(0).fade_out == 10 && r.at(0).sound_in == 7 && r.at(0).once == 1 && r.at(0).skip == 3 && r.at(0).sunrise == 1);
    assert(!c.set_schedule_fades(0, 61, 0) && !c.set_schedule_fades(0, 0, -1) && !c.set_schedule_options(0, 61, false) &&
           !c.set_schedule_skip(0, 61) && !c.set_schedule_skip(0, -1) && !c.set_schedule(0, 0, 6, 30, 9, 45) && !c.set_schedule(8, 62, 6, 30, 9, 45));
    assert(preferences.syncs == syncs);
    // Paused stays paused through every one of them: only set_schedule_paused takes it off.
    assert(c.set_schedule(0, 62, 6, 30, 4, 50) && r.at(0).paused == 1 && r.at(0).slot == 4 && r.at(0).minutes == 50 && r.at(0).fade_in == 15 && r.at(0).skip == 3);
    assert(c.set_schedule_fades(0, 1, 2) && c.set_schedule_options(0, 3, false) && c.set_schedule_skip(0, 4) && c.set_schedule_sunrise(0, false) && r.at(0).paused == 1);
    assert(c.set_schedule_paused(0, false) && r.at(0).paused == 0 && r.at(0).fade_in == 1 && r.at(0).fade_out == 2 && r.at(0).sound_in == 3 && r.at(0).skip == 4);
    assert(c.set_schedule_fades(0, 2, 2) && c.set_schedule(0, 62, 6, 30, 4, 50) && r.at(0).paused == 0);     // and not put on by any of them
    // Other days or another time through the older setter: what it does not name stays (above all the pause), until
    // the setter of each says otherwise.
    assert(c.set_schedule_paused(0, true) && c.set_schedule_sunrise(0, true) && c.set_schedule_options(0, 3, true));
    assert(c.set_schedule(0, 62, 6, 31, 4, 50));
    const auto &n = r.at(0);
    assert(n.minute == 31 && n.paused == 1 && n.fade_in == 2 && n.fade_out == 2 && n.sound_in == 3 && n.skip == 4 && n.once == 1 && n.sunrise == 1);
    assert(c.set_schedule_paused(0, false) && c.set_schedule_fades(0, 0, 0) && c.set_schedule_options(0, 0, false) && c.set_schedule_skip(0, 0) &&
           c.set_schedule_sunrise(0, false));
    assert(!n.paused && !n.fade_in && !n.fade_out && !n.sound_in && !n.skip && !n.once && !n.sunrise);
    // Taking it out takes all of it out, in one write, in every record.
    assert(c.set_schedule_fades(0, 9, 9) && c.set_schedule_options(0, 9, true) && c.set_schedule_skip(0, 9) && c.set_schedule_sunrise(0, true));
    syncs = preferences.syncs;
    assert(c.clear_schedule(0) && once_more());
    const Schedule none{};
    assert(std::memcmp(&r.at(0), &none, sizeof(none)) == 0 && c.schedule_count() == 0);
    assert(read<ScheduleStore>(SCHEDULE_STORAGE_KEY).entries[0].used == 0 && read<ScheduleFades>(FADE_STORAGE_KEY).in[0] == 0 &&
           read<LegacyScheduleExtras>(LEGACY_EXTRAS_STORAGE_KEY).skip[0] == 0 && read<ScheduleExtras>(EXTRAS_STORAGE_KEY).sunrise[0] == 0);
    assert(c.clear_schedule(0) && preferences.syncs == syncs && !c.clear_schedule(8));
    { Rig again; assert(again.controller.schedule_count() == 0); }
    std::printf("setters: ok\n");
  }
  {  // A write that fails changes nothing, and the next one puts flash right.
    fresh();
    Rig r;
    assert(r.controller.set_schedule(0, 127, 6, 0, 9, 10));
    preferences.sync_ok = false;
    assert(!r.controller.set_schedule_fades(0, 5, 5) && r.at(0).fade_in == 0);
    preferences.sync_ok = true; preferences.save_ok = false;
    assert(!r.controller.set_schedule_skip(0, 2) && r.at(0).skip == 0);
    preferences.save_ok = true;
    assert(r.controller.set_schedule_skip(0, 2));
    Rig again;
    assert(again.at(0).skip == 2 && again.at(0).fade_in == 0 && read<LegacyScheduleExtras>(LEGACY_EXTRAS_STORAGE_KEY).skip[0] == 2 &&
           read<ScheduleFades>(FADE_STORAGE_KEY).in[0] == 0);
    std::printf("failed write: ok\n");
  }
  {  // (a) A Hatch on 2026.12.13 or earlier: HPS1, HPF1, HPX1. Nothing is lost, the old records stay, and a second
     // start changes nothing.
    fresh();
    const Field field;
    field.write();
    {
      Rig r;
      check_field(r);
      assert(has(BOOK_STORAGE_KEY) && preferences.syncs == 2);
      // The earlier build's own records, byte for byte as it left them.
      assert(preferences.disk.at(SCHEDULE_STORAGE_KEY) == field.store && preferences.disk.at(FADE_STORAGE_KEY) == field.fades &&
             preferences.disk.at(LEGACY_EXTRAS_STORAGE_KEY) == field.legacy);
    }
    const auto after = preferences.disk;
    {
      count();
      Rig r;
      check_field(r);
      assert(preferences.saves == 0 && preferences.disk == after);   // in step: not written again
    }
    std::printf("from 2026.12.13: ok\n");
  }
  {  // (b) A development build: HPX2 with a sunrise, its copy HPX1 and the stamp, all in step.
    fresh();
    const Field field;
    field.write();
    Bytes extras = extras_bytes();
    std::copy(field.legacy.begin() + 4, field.legacy.end(), extras.begin() + 4);
    extras[28 + 3] = 1;                                              // entry 3: the sunrise
    on_disk(EXTRAS_STORAGE_KEY, extras);
    on_disk(EXTRAS_STAMP_KEY, stamp_bytes(field.legacy, field.store));
    { Rig r; check_field(r, true); }
    assert(preferences.disk.at(EXTRAS_STORAGE_KEY) == extras && preferences.disk.at(LEGACY_EXTRAS_STORAGE_KEY) == field.legacy &&
           preferences.disk.at(EXTRAS_STAMP_KEY) == stamp_bytes(field.legacy, field.store) && preferences.disk.at(SCHEDULE_STORAGE_KEY) == field.store);
    { count(); Rig r; check_field(r, true); assert(preferences.saves == 0); }
    // The same, where a still earlier build ran after the development build last wrote: it took one skip off entry
    // 3 and gave entry 3 another time (it cannot take the sunrise off; the stamp says the schedule is another one).
    fresh();
    field.write();
    on_disk(EXTRAS_STORAGE_KEY, extras);
    on_disk(EXTRAS_STAMP_KEY, stamp_bytes(field.legacy, field.store));
    Bytes theirs = field.legacy, moved = field.store;
    theirs[12 + 3] = 2;
    entry(moved, 3, 65, 7, 45, 7, 0, 1440);
    on_disk(LEGACY_EXTRAS_STORAGE_KEY, theirs);
    on_disk(SCHEDULE_STORAGE_KEY, moved);
    {
      Rig r;
      assert(r.at(3).minute == 45 && r.at(3).skip == 2 && r.at(3).sound_in == 7 && r.at(3).once == 1 && r.at(3).sunrise == 0 && r.at(3).fade_in == 15);
      assert(r.at(0).fade_in == 20 && r.at(1).paused == 1 && r.at(1).skip == 60);
    }
    // HPX2 without a stamp, HPX1 from before it: nothing says the earlier record is the newer one.
    fresh();
    field.write();
    on_disk(EXTRAS_STORAGE_KEY, extras);
    on_disk(LEGACY_EXTRAS_STORAGE_KEY, legacy_extras_bytes());
    { Rig r; check_field(r, true); }
    std::printf("from a development build: ok\n");
  }
  {  // Nothing stored, and records that hold nothing.
    fresh();
    { Rig r; assert(r.controller.schedule_count() == 0 && r.controller.ring_count() == 0 && preferences.saves == 0 && preferences.disk.empty()); }
    fresh();
    on_disk(SCHEDULE_STORAGE_KEY, store_bytes(0)); on_disk(FADE_STORAGE_KEY, fade_bytes()); on_disk(LEGACY_EXTRAS_STORAGE_KEY, legacy_extras_bytes());
    {
      Rig r;
      assert(r.controller.schedule_count() == 0 && same_book(r.controller.schedule_store(), ScheduleBook{}) && has(BOOK_STORAGE_KEY));
      assert(preferences.disk.at(SCHEDULE_STORAGE_KEY) == store_bytes(0));
    }
    // The ring's size alone is a record too.
    fresh();
    on_disk(SCHEDULE_STORAGE_KEY, store_bytes(6));
    { Rig r; assert(r.controller.ring_count() == 6 && r.controller.schedule_count() == 0); }
    { count(); Rig r; assert(r.controller.ring_count() == 6 && preferences.saves == 0); }
    std::printf("empty: ok\n");
  }
  {  // A record that is damaged gives nothing; the others count as they are.
    const Field field;
    {  // the fades cut short
      fresh(); field.write();
      on_disk(FADE_STORAGE_KEY, Bytes(field.fades.begin(), field.fades.end() - 1));
      Rig r;
      assert(r.controller.schedule_count() == 3 && r.at(0).fade_in == 0 && r.at(3).fade_in == 0 && r.at(3).fade_out == 0);
      assert(r.at(3).sound_in == 7 && r.at(3).skip == 3 && r.at(3).once == 1 && r.at(1).paused == 1 && r.at(1).skip == 60);
    }
    {  // the fades with a value no build writes
      fresh(); field.write();
      Bytes bad = field.fades; bad[4] = 61;
      on_disk(FADE_STORAGE_KEY, bad);
      Rig r;
      assert(r.controller.schedule_count() == 3 && r.at(3).fade_in == 0 && r.at(3).skip == 3);
    }
    {  // the options of another version
      fresh(); field.write();
      Bytes bad = field.legacy; bad[0] = 9;
      on_disk(LEGACY_EXTRAS_STORAGE_KEY, bad);
      Rig r;
      assert(r.controller.schedule_count() == 3 && r.at(3).fade_in == 15 && r.at(3).fade_out == 10 && r.at(3).skip == 0 && r.at(3).once == 0 && r.at(0).fade_in == 20);
    }
    {  // the schedules themselves: none, then (and the Hatch starts and takes new ones)
      fresh(); field.write();
      Bytes bad = field.store; bad[8 + 2] = 24;
      on_disk(SCHEDULE_STORAGE_KEY, bad);
      Rig r;
      assert(r.controller.schedule_count() == 0 && valid_schedule_book(r.controller.schedule_store()));
      assert(r.controller.set_schedule(0, 127, 6, 0, 9, 10) && r.at(0).fade_in == 0);
    }
    {  // the book itself, cut short or not valid: made again from the earlier records, which were kept current
      fresh(); field.write();
      { Rig r; assert(r.controller.set_schedule_sunrise(3, true) && r.controller.set_schedule_paused(0, true)); }
      auto &book = preferences.disk.at(BOOK_STORAGE_KEY);
      book.pop_back();
      { Rig r; assert(r.at(3).sunrise == 1 && r.at(0).paused == 1 && r.at(3).skip == 3 && r.at(0).fade_in == 20 && r.controller.ring_count() == 4); }
      assert(preferences.disk.at(BOOK_STORAGE_KEY).size() == 284);
      preferences.disk.at(BOOK_STORAGE_KEY)[16 + 2] = 24;            // entry 0: an hour that is none (and the checksum is off)
      { Rig r; assert(r.at(3).sunrise == 1 && r.at(0).paused == 1 && r.at(0).hour == 6 && r.controller.schedule_count() == 3); }
    }
    std::printf("damaged records: ok\n");
  }
  {  // A power cut in the middle (every point of every write: schedule_storage_test.cpp).
    const Field field;
    {
      // The first start of this build: the book was written, and the power went before the earlier records were
      // brought in step with it (the two that build never had are still missing). The book stands: the next start
      // reads it, finds the same schedules, and finishes.
      fresh(); field.write();
      { Rig r; check_field(r); }
      const auto book = preferences.disk.at(BOOK_STORAGE_KEY);
      preferences.disk.erase(EXTRAS_STORAGE_KEY); preferences.disk.erase(EXTRAS_STAMP_KEY);
      { count(); Rig r; check_field(r); assert(preferences.syncs == 1 && has(EXTRAS_STORAGE_KEY) && has(EXTRAS_STAMP_KEY)); }
      assert(preferences.disk.at(BOOK_STORAGE_KEY) == book && preferences.disk.at(SCHEDULE_STORAGE_KEY) == field.store);
      { count(); Rig r; check_field(r); assert(preferences.saves == 0); }
    }
    {
      // The power went before the book was written at all: the earlier records are untouched, and it is made again.
      fresh(); field.write();
      { Rig r; check_field(r); }
      preferences.disk.erase(BOOK_STORAGE_KEY); preferences.disk.erase(EXTRAS_STORAGE_KEY); preferences.disk.erase(EXTRAS_STAMP_KEY);
      { Rig r; check_field(r); assert(has(BOOK_STORAGE_KEY)); }
    }
    {
      // A later write: the book goes first, the earlier records after it. Cut after the book, the change is kept
      // (entry 0 paused) and the records that still hold the book before it are written again, whole.
      fresh(); field.write();
      { Rig r; check_field(r); assert(r.controller.set_schedule_sunrise(0, true)); }
      { Rig r; preferences.cut_after = 1; assert(r.controller.set_schedule_paused(0, true)); preferences.cut_after = -1; }
      assert(read<ScheduleStore>(SCHEDULE_STORAGE_KEY).entries[0].paused == 0);
      { Rig r; assert(r.at(0).paused == 1 && r.at(0).fade_in == 20 && r.at(0).sunrise == 1 && r.at(3).skip == 3); }
      assert(read<StoredBook>(BOOK_STORAGE_KEY).book.entries[0].paused == 1 && read<ScheduleStore>(SCHEDULE_STORAGE_KEY).entries[0].paused == 1);
      { count(); Rig r; assert(r.at(0).paused == 1 && preferences.saves == 0); }
    }
    std::printf("power cut: ok\n");
  }
  {  // Back to an earlier build, and forward again.
    fresh();
    const Field field;
    field.write();
    {
      Rig r;
      Schedule s = r.at(0); s.sunrise = 1; s.sound_in = 12; s.paused = 1; s.fade_out = 4;
      assert(r.controller.put_schedule(0, s) && r.controller.set_schedule_sunrise(3, true));
      assert(r.controller.set_schedule(5, 1, 12, 0, 6, 0) && r.controller.set_schedule_sunrise(5, true) && r.controller.set_schedule_skip(3, 1));
    }
    {
      // What the earlier build reads: its own three records, whole, valid, and as the schedules are now (it has no
      // sunrise).
      const auto store = read<ScheduleStore>(SCHEDULE_STORAGE_KEY);
      const auto fades = read<ScheduleFades>(FADE_STORAGE_KEY);
      const auto extras = read<LegacyScheduleExtras>(LEGACY_EXTRAS_STORAGE_KEY);
      assert(valid_schedule_store(store) && valid_schedule_fades(fades) && valid_legacy_schedule_extras(extras));
      assert(store.ring_count == 4 && store.entries[0].paused == 1 && store.entries[0].hour == 6 && store.entries[1].paused == 1 &&
             store.entries[5].used && store.entries[5].hour == 12 && store.entries[5].slot == 6 && store.entries[3].minutes == 1440);
      assert(fades.in[0] == 20 && fades.out[0] == 4 && fades.in[3] == 15 && fades.out[3] == 10);
      assert(extras.sound_in[0] == 12 && extras.skip[3] == 1 && extras.once[3] == 1 && extras.skip[1] == 60);
      // And a development build its own two.
      const auto newer = read<ScheduleExtras>(EXTRAS_STORAGE_KEY);
      const auto stamp = read<ExtrasStamp>(EXTRAS_STAMP_KEY);
      assert(valid_schedule_extras(newer) && newer.sunrise[0] == 1 && newer.sunrise[3] == 1 && newer.sunrise[5] == 1 && newer.sound_in[0] == 12);
      assert(same_extras_stamp(stamp, extras_stamp(newer, store)));
    }
    {
      // The earlier build at work: it switches entry 0 on again, runs entry 3 (its last skip and its "once" used up,
      // the entry paused), gives entry 5 another time and a slow light, and takes entry 1 out.
      auto store = read<ScheduleStore>(SCHEDULE_STORAGE_KEY);
      auto fades = read<ScheduleFades>(FADE_STORAGE_KEY);
      auto extras = read<LegacyScheduleExtras>(LEGACY_EXTRAS_STORAGE_KEY);
      store.entries[0].paused = 0;
      store.entries[3].paused = 1; extras.once[3] = 0; extras.skip[3] = 0;
      store.entries[5].hour = 13; fades.in[5] = 30;
      store.entries[1] = ScheduleEntry{}; extras.skip[1] = 0;
      const auto put = [](uint32_t key, const void *data, size_t size) { const auto *b = static_cast<const uint8_t *>(data); preferences.disk[key].assign(b, b + size); };
      put(SCHEDULE_STORAGE_KEY, &store, sizeof(store)); put(FADE_STORAGE_KEY, &fades, sizeof(fades)); put(LEGACY_EXTRAS_STORAGE_KEY, &extras, sizeof(extras));
    }
    for (int start = 0; start < 2; start++) {
      count();
      Rig r;
      assert(r.controller.schedule_count() == 3 && !r.at(1).used && r.at(1).skip == 0);
      assert(r.at(0).paused == 0 && r.at(0).sound_in == 12 && r.at(0).fade_in == 20 && r.at(0).fade_out == 4 && r.at(0).sunrise == 1);   // the same schedule: its sunrise stays
      assert(r.at(3).paused == 1 && r.at(3).once == 0 && r.at(3).skip == 0 && r.at(3).sound_in == 7 && r.at(3).sunrise == 1);
      assert(r.at(5).hour == 13 && r.at(5).fade_in == 30 && r.at(5).sunrise == 0);     // another schedule: the sunrise was not given for it
      if (start == 1) assert(preferences.saves == 0);
      else assert(read<StoredBook>(BOOK_STORAGE_KEY).book.entries[5].hour == 13 && read<ScheduleExtras>(EXTRAS_STORAGE_KEY).skip[3] == 0);
    }
    {
      // Back to a build that has the sunrise (and writes the stamp with its options): it gives entry 0 another time
      // and keeps its sunrise. The stamp says the options are for the schedule the entry holds now: kept. The same
      // records with the stamp of the schedule that was there before (a build without the sunrise moved it): lost.
      for (bool stamped : {true, false}) {
        fresh();
        field.write();
        { Rig r; assert(r.controller.set_schedule_sunrise(0, true)); }
        auto store = read<ScheduleStore>(SCHEDULE_STORAGE_KEY);
        const auto extras = read<ScheduleExtras>(EXTRAS_STORAGE_KEY);
        assert(extras.sunrise[0] == 1);
        store.entries[0].minute = 45;
        const auto put = [](uint32_t key, const void *data, size_t size) { const auto *b = static_cast<const uint8_t *>(data); preferences.disk[key].assign(b, b + size); };
        put(SCHEDULE_STORAGE_KEY, &store, sizeof(store));
        if (stamped) { const ExtrasStamp stamp = extras_stamp(extras, store); put(EXTRAS_STAMP_KEY, &stamp, sizeof(stamp)); }
        Rig r;
        assert(r.at(0).minute == 45 && r.at(0).sunrise == (stamped ? 1 : 0) && r.at(0).fade_in == 20);
      }
    }
    std::printf("roll-back: ok\n");
  }
  {  // The page's editor: the options are part of what it stores, in the one write; "once" pauses by itself.
    fresh();
    Rig r;
    FavoriteSpec spec; spec.light_on = true; spec.rgbw[0] = 255; spec.uri = "hatch-library:///wake.wav"; spec.name = "Wake";
    Favorite f{}; assert(favorite_from_spec(spec, f));
    ring::Stores st{r.controller.favorite_store(), r.controller.schedule_store()};
    ring::When w; w.days = 127; w.hour = 6; w.minute = 0; w.minutes = 10;
    int at = -1;
    assert(ring::schedule_put(st, -1, f, w, &at) == ring::Result::OK && at == 0);
    st.schedules.entries[0].fade_in = 10; st.schedules.entries[0].once = 1; st.schedules.entries[0].skip = 2;
    assert(r.controller.replace_stores(st.favorites, st.schedules));
    assert(r.at(0).fade_in == 10 && r.at(0).once == 1 && r.at(0).skip == 2);
    // Stored again at the same time it keeps what it has; at another time it is another schedule.
    st = ring::Stores{r.controller.favorite_store(), r.controller.schedule_store()};
    assert(ring::schedule_put(st, 0, f, w) == ring::Result::OK && st.schedules.entries[0].skip == 2 && st.schedules.entries[0].fade_in == 10);
    w.hour = 7;
    assert(ring::schedule_put(st, 0, f, w) == ring::Result::OK && st.schedules.entries[0].skip == 0 && st.schedules.entries[0].fade_in == 0);
    st.schedules.entries[0].sunrise = 1;
    assert(ring::schedule_remove(st, 0) == ring::Result::OK && ring::valid(st) && !st.schedules.entries[0].used && !st.schedules.entries[0].sunrise);
    // A book that is not valid is refused whole.
    st = ring::Stores{r.controller.favorite_store(), r.controller.schedule_store()};
    st.schedules.entries[0].fade_out = 61;
    assert(!r.controller.replace_stores(st.favorites, st.schedules) && r.at(0).fade_out == 0);
    // The two skips, then the one run: each is one write, and the schedule is paused by the run alone.
    r.run(7000);
    r.controller.minute_tick(2, 6, 0, 2026u * 512 + 10); r.run(500); assert(!r.player.playing && r.at(0).skip == 1);
    r.controller.minute_tick(3, 6, 0, 2026u * 512 + 11); r.run(500); assert(!r.player.playing && r.at(0).skip == 0 && r.at(0).paused == 0);
    const int before = preferences.syncs;
    r.controller.minute_tick(4, 6, 0, 2026u * 512 + 12);
    assert(r.at(0).paused == 1 && r.at(0).once == 0 && preferences.syncs == before + 2);
    r.run(3000); assert(r.player.playing);
    assert(read<ScheduleStore>(SCHEDULE_STORAGE_KEY).entries[0].paused == 1 && read<LegacyScheduleExtras>(LEGACY_EXTRAS_STORAGE_KEY).once[0] == 0);
    std::printf("editor and runs: ok\n");
  }
  std::printf("schedule book: ok\n");
  return 0;
}
