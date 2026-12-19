// Stores (stores.h) by itself, with pretend preferences and nothing else of the Hatch: built from stores.cpp and
// schedule_records.cpp alone, so it cannot reach a light, a player or a clock.
#include "stores.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <memory>
using namespace esphome;
using namespace esphome::hatch_plus;

static void fresh() { preferences = Preferences{}; }
template<typename T> static void on_disk(uint32_t key, const T &value) {
  const auto *b = reinterpret_cast<const uint8_t *>(&value);
  preferences.disk[key].assign(b, b + sizeof(T));
  preferences.exists = true;
}
template<typename T> static std::unique_ptr<T> read(uint32_t key) {
  auto value = std::make_unique<T>();
  const auto &b = preferences.disk.at(key);
  assert(b.size() == sizeof(T));
  std::memcpy(value.get(), b.data(), sizeof(T));
  return value;
}
static Favorite favourite(const char *uri, float volume = 0.3f) {
  Favorite f{};
  f.used = 1; f.volume = volume; f.flags = FLAG_STOCK_SCALE;
  std::memcpy(f.uri, uri, std::strlen(uri));
  assert(valid_favorite(f));
  return f;
}
static Schedule at(uint8_t hour, uint8_t slot) {
  Schedule s{}; s.used = 1; s.days = 127; s.hour = hour; s.slot = slot; s.minutes = 30; return s;
}

int main() {
  {  // Nothing stored: nothing in use, the night light at the brightness it is given, and nothing written.
    fresh();
    Stores s; s.load(0.55f);
    assert(s.favorites().selected == -1 && !s.favorites().favorites[0].used && s.night_light().brightness == 0.55f);
    assert(s.book_from() == BookFrom::NOTHING && s.copies_in_step() && !s.selection_waiting() && !s.favorites_behind() && !s.take_rescaled());
    assert(preferences.saves == 0);
    Stores other; other.load(7.0f);                       // not a brightness: the record's own default stays
    assert(other.night_light().brightness == NightLightStore{}.brightness);
    std::printf("empty: ok\n");
  }
  {  // A favourite: in use at once, kept by write_favorites(), there after a restart with the selection.
    fresh();
    Stores s; s.load(0.5f);
    s.set_favorite(3, favourite("hatch-library:///rain.mp3"));
    s.set_selected(3);
    assert(s.favorites().favorites[3].used && preferences.saves == 0);
    assert(s.write_favorites() && preferences.saves == 2 && preferences.syncs == 1);     // with the selection's own record
    Stores again; again.load(0.5f);
    assert(again.favorites().selected == 3 && std::string(again.favorites().favorites[3].uri) == "hatch-library:///rain.mp3");
    // The selection alone: its small record, written when the owner says so, and nothing when it is as stored.
    assert(!again.select(3) && !again.selection_waiting());
    again.set_favorite(5, favourite("hatch-library:///ocean.mp3"));
    assert(again.write_favorites());
    const int saves = preferences.saves;
    assert(again.select(5) && again.selection_waiting() && again.favorites().selected == 5 && preferences.saves == saves);
    assert(again.select(3) && again.write_selection() && preferences.saves == saves && !again.selection_waiting());   // back where flash is
    assert(again.select(5) && again.write_selection() && preferences.saves == saves + 1);
    assert(read<FavoriteStore>(STORAGE_KEY)->selected == 3 && read<SelectionRecord>(SELECTION_STORAGE_KEY)->selected == 5);
    Stores third; third.load(0.5f);
    assert(third.favorites().selected == 5);
    // A selection record that names a favourite that is gone: the favourites record's own stands.
    SelectionRecord gone{}; gone.selected = 8;
    on_disk(SELECTION_STORAGE_KEY, gone);
    Stores fourth; fourth.load(0.5f);
    assert(fourth.favorites().selected == 3);
    std::printf("favourites and selection: ok\n");
  }
  {  // Writes that fail: what is in use has changed all the same, the write is owed, and the next one pays it.
    fresh();
    Stores s; s.load(0.5f);
    s.set_favorite(0, favourite("hatch-library:///a.mp3"));
    preferences.sync_ok = false;
    assert(!s.write_favorites() && s.favorites_behind() && s.favorites().favorites[0].used && preferences.disk.count(STORAGE_KEY) == 0);
    assert(s.select(0) && s.selection_waiting());
    assert(!s.write_selection() && !s.selection_waiting());
    preferences.sync_ok = true;
    assert(s.select(0));                                    // still owed: flash does not say so
    assert(s.write_favorites() && !s.favorites_behind() && read<SelectionRecord>(SELECTION_STORAGE_KEY)->selected == 0);
    preferences.save_ok = false;
    s.set_favorite(1, favourite("hatch-library:///b.mp3"));
    assert(!s.write_favorites() && s.favorites_behind() && !s.write_night_light() && !s.write_plan(0, RoutinePlan{}));
    preferences.save_ok = true;
    assert(s.write_favorites() && read<FavoriteStore>(STORAGE_KEY)->favorites[1].used);
    std::printf("failed writes: ok\n");
  }
  {  // The record of an earlier build (eight favourites, the earlier brightness scale): migrated, converted once,
     // and owed to flash until the owner writes it.
    fresh();
    auto legacy = std::make_unique<LegacyFavoriteStore>();
    legacy->selected = 2;
    legacy->favorites[2].used = 1; legacy->favorites[2].light_on = 1; legacy->favorites[2].white = 1.0f; legacy->favorites[2].brightness = 0.25f;
    assert(valid_legacy_store(*legacy));
    on_disk(LEGACY_STORAGE_KEY, *legacy);
    Stores s; s.load(0.5f);
    assert(s.favorites().selected == 2 && s.favorites().favorites[2].used && (s.favorites().favorites[2].flags & FLAG_STOCK_SCALE));
    assert(s.favorites().favorites[2].brightness != 0.25f && s.favorites_behind() && preferences.saves == 0);
    assert(s.take_rescaled() && !s.take_rescaled());
    assert(s.write_favorites() && !s.favorites_behind());
    Stores again; again.load(0.5f);
    assert(!again.take_rescaled() && !again.favorites_behind() && again.favorites().favorites[2].brightness == s.favorites().favorites[2].brightness);
    std::printf("earlier record: ok\n");
  }
  {  // Plans: kept under the record a favourite names, read back only for a favourite that names one and fits it.
    fresh();
    Stores s; s.load(0.5f);
    Favorite f = favourite("hatch-library:///wake.wav");
    RoutinePlan plan{};
    plan.wake_alarm = 1; plan.snooze_minutes = 9; plan.first.tap = StepTap::SNOOZE;
    assert(valid_routine_plan(plan, f) && needs_routine_record(plan));
    RoutinePlan back{};
    assert(!s.load_plan(f, back));                          // it names none
    const int record = spare_routine_record(s.favorites());
    assert(record == 0 && s.write_plan(record, plan) && !s.write_plan(-1, plan) && !s.write_plan(ROUTINE_RECORDS, plan));
    set_routine_reference(f, record);
    assert(s.load_plan(f, back) && back.wake_alarm == 1 && back.snooze_minutes == 9);
    const int made = preferences.made;
    for (int i = 0; i < 20; i++) assert(s.load_plan(f, back));
    assert(preferences.made == made);                        // one preference object for a record, however often it is read
    s.set_favorite(4, f);
    assert(s.write_favorites() && spare_routine_record(s.favorites()) == 1);
    Stores again; again.load(0.5f);
    assert(again.load_plan(again.favorites().favorites[4], back) && back.snooze_minutes == 9);
    Favorite other = f; set_routine_reference(other, 5);
    assert(!again.load_plan(other, back));                  // nothing was ever kept there
    std::printf("plans: ok\n");
  }
  {  // Steps' events: kept beside the plan, taken back only with the plan they were written with.
    fresh();
    Stores s; s.load(0.5f);
    Favorite f = favourite("hatch-library:///rain.wav");
    auto plan = std::make_unique<RoutinePlan>();
    assert(!needs_routine_record(*plan) && step_event(*plan, 0)[0] == 0);
    assert(set_step_event(*plan, 0, "lights_out") && needs_routine_record(*plan) && valid_routine_plan(*plan, f));
    set_routine_reference(f, 0);
    assert(s.write_plan(0, *plan));
    assert(read<PlanRecord>(ROUTINE_STORAGE_KEY)->version == ROUTINE_VERSION);  // the plan's record as earlier builds read it
    auto back = std::make_unique<RoutinePlan>();
    assert(s.load_plan(f, *back) && std::strcmp(step_event(*back, 0), "lights_out") == 0 && step_event(*back, 1)[0] == 0);
    // An earlier build writes another plan to that record, the plan alone: the events kept there are not its own.
    auto older = std::make_unique<PlanRecord>();
    older->child_lock = 1;
    on_disk(ROUTINE_STORAGE_KEY, *older);
    Stores again; again.load(0.5f);
    assert(again.load_plan(f, *back) && back->child_lock == 1 && !any_step_event(*back));
    // A plan from before there were events, with no record of them at all, reads as it did.
    preferences.disk.erase(STEP_EVENTS_STORAGE_KEY);
    Stores before; before.load(0.5f);
    assert(before.load_plan(f, *back) && back->child_lock == 1 && !any_step_event(*back));
    // Names written with a plan are what that plan reads back.
    assert(set_step_event(*back, 0, "nap") && before.write_plan(0, *back));
    Stores after; after.load(0.5f);
    assert(after.load_plan(f, *back) && std::strcmp(step_event(*back, 0), "nap") == 0 && back->child_lock == 1);
    std::printf("step events: ok\n");
  }
  {  // Step event names: up to 32 bytes of text without control characters; "" (or nullptr) is none.
    auto plan = std::make_unique<RoutinePlan>();
    const std::string longest(STEP_EVENT_NAME_SIZE - 1, 'x');
    assert(set_step_event(*plan, 0, longest.c_str()) && longest == step_event(*plan, 0));
    assert(!set_step_event(*plan, 0, (longest + "x").c_str()) && step_event(*plan, 0)[0] == 0);
    assert(!set_step_event(*plan, 0, "two\nlines") && step_event(*plan, 0)[0] == 0);
    assert(set_step_event(*plan, 0, "Nuit \xc3\xa0 3") && set_step_event(*plan, 0, nullptr) && step_event(*plan, 0)[0] == 0);
    assert(set_step_event(*plan, 0, "x") && set_step_event(*plan, 0, "") && !any_step_event(*plan));
    assert(!set_step_event(*plan, -1, "x") && !set_step_event(*plan, ROUTINE_STEPS, "x"));
    // A step the plan does not have has no name, whatever is set for it.
    assert(set_step_event(*plan, 2, "later") && step_event(*plan, 2)[0] == 0 && !any_step_event(*plan));
    std::memset(plan->events.name[1], 'x', STEP_EVENT_NAME_SIZE);
    assert(!valid_step_events(plan->events));
    std::printf("step event names: ok\n");
  }
  {  // The book in two steps, the favourites and the book in one write, and the revision.
    fresh();
    Stores s; s.load(0.5f);
    assert(preferences.saves == 0);
    const uint32_t first = s.revision();
    assert(first == first_revision(1) && s.revision() == first && read<RevisionSeed>(REVISION_SEED_KEY)->starts == 1);
    ScheduleBook book{};
    book.entries[0] = at(6, 9);
    assert(s.write_book(book) && !same_book(s.book(), book));          // written, not yet in use
    s.adopt_book(book);
    assert(same_book(s.book(), book) && s.copies_in_step() && s.book_generation() == 1 && s.revision() == first + 1);
    assert(s.older().store.entries[0].hour == 6);
    auto favorites = std::make_unique<FavoriteStore>(s.favorites());
    favorites->favorites[9] = favourite("hatch-library:///wake.wav");
    favorites->selected = 9;
    book.entries[1] = at(19, 9);
    assert(s.write_both(*favorites, book) && !s.favorites().favorites[9].used && !s.book().entries[1].used);
    s.adopt_both(*favorites, book);
    assert(s.favorites().favorites[9].used && s.favorites().selected == 9 && s.book().entries[1].used && s.revision() == first + 2 && s.book_generation() == 2);
    assert(read<SelectionRecord>(SELECTION_STORAGE_KEY)->selected == 9);
    // The favourites alone, with the book as it is: the book's record is not written again.
    favorites->favorites[8] = favourite("hatch-library:///b.mp3");
    const int writes = preferences.writes;
    assert(s.write_both(*favorites, book)); s.adopt_both(*favorites, book);
    assert(preferences.writes == writes + 1 && s.book_generation() == 2 && s.revision() == first + 3);
    // Neither can be written: both stay as they are, in use and in flash.
    preferences.sync_ok = false;
    favorites->favorites[7] = favourite("hatch-library:///c.mp3");
    book.entries[2] = at(7, 7);
    assert(!s.write_both(*favorites, book) && !s.write_book(book) && !s.favorites().favorites[7].used && !s.book().entries[2].used);
    preferences.sync_ok = true;
    Stores again; again.load(0.5f);
    assert(!again.favorites().favorites[7].used && again.favorites().favorites[8].used && !again.book().entries[2].used && again.book().entries[1].used);
    assert(again.book_from() == BookFrom::BOOK && again.copies_in_step());
    // A restart never gives a number again that was given before it.
    assert(again.revision() == first_revision(2) && again.revision() > first + 3);
    std::printf("book and revision: ok\n");
  }
  {  // The night-light button's light.
    fresh();
    Stores s; s.load(0.5f);
    NightLightStore light = s.night_light();
    light.brightness = 0.2f;
    s.set_night_light(light);
    assert(s.night_light().brightness == 0.2f && preferences.saves == 0 && s.write_night_light());
    Stores again; again.load(0.9f);
    assert(again.night_light().brightness == 0.2f);
    std::printf("night light: ok\n");
  }
  std::printf("stores: ok\n");
  return 0;
}
