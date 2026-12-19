#pragma once
// Everything the Hatch keeps in flash about its favourites and schedules, and how it gets there: the favourites
// (with the record of an earlier build, migrated), which one is selected (a small record of its own), the plans,
// the night-light button's light, the schedule book with the records earlier builds read (schedule_records.h), and
// the number that says "what is kept has changed". Storage and validation only: no light, no sound, no clock, no
// log. When a write happens is the owner's to decide; what is written, and in which order, is decided here.
#include "favorites.h"
#include "routine.h"
#include "schedule_records.h"
#include "schedules.h"
#include "esphome/core/preferences.h"

namespace esphome::hatch_plus {
class Stores {
 public:
  // Reads everything. `night_default`: the brightness of the night-light button's light (white) until one is kept.
  void load(float night_default);
  // Where the schedule book came from at this start, and whether the start left a write undone (for the log).
  BookFrom book_from() const { return book_from_; }

  // ---- The favourites and the selection ----
  const FavoriteStore &favorites() const { return favorites_; }
  // In use at once; write_favorites() stores it. The caller has checked `index` and what it puts there.
  void set_favorite(int index, const Favorite &favorite) { favorites_.favorites[index] = favorite; }
  void set_selected(int index) { favorites_.selected = index; }
  // The favourites record, and the selection's own record where it says something else. Also when the write
  // fails what is in use has changed: the revision moves, and the write is owed (favorites_behind()).
  bool write_favorites();
  bool favorites_behind() const { return favorites_behind_; }
  // Favourites kept on the earlier brightness scale were converted at load(): true once, for the owner to write
  // them back and convert the light's own remembered brightness.
  bool take_rescaled() { const bool was = rescaled_; rescaled_ = false; return was; }
  // Makes a favourite the selected one, in use. True when flash does not say so yet: the owner picks the moment
  // for write_selection() (or write_favorites() when that is owed too).
  bool select(int index);
  bool selection_waiting() const { return selection_waiting_; }
  bool write_selection();

  // ---- The plans (routine.h) ----
  bool load_plan(const Favorite &favorite, RoutinePlan &plan);
  bool write_plan(int record, const RoutinePlan &plan);

  // ---- The schedule book ----
  const ScheduleBook &book() const { return records_.book(); }
  const OlderScheduleRecords &older() const { return records_.older(); }
  uint32_t book_generation() const { return records_.generation(); }
  // A change of the book in two steps, so that the owner can act on what is about to change between them:
  // write_book() has the record written (false, and nothing changed, when it cannot be); adopt_book() makes it the
  // book in use and writes the copies for earlier builds.
  bool write_book(const ScheduleBook &next);
  void adopt_book(const ScheduleBook &next);
  // The same for the favourites and the book together, in one write.
  bool write_both(const FavoriteStore &favorites, const ScheduleBook &book);
  void adopt_both(const FavoriteStore &favorites, const ScheduleBook &book);
  // The copies for earlier builds that a write left behind (tried again by the owner now and then).
  bool copies_in_step() const { return records_.copies_in_step(); }
  bool write_copies() { return records_.write_copies(); }

  // ---- The night-light button's light ----
  const NightLightStore &night_light() const { return night_; }
  void set_night_light(const NightLightStore &light) { night_ = light; }
  bool write_night_light();

  // ---- The revision (schedules.h: RevisionSeed) ----
  // Changes with every write of the favourites or the book, and is never 0. The first call after a start is what
  // counts that start (one small write); before it nothing is counted.
  uint32_t revision();

 protected:
  ESPPreferenceObject &plan_preference_(int record);
  ESPPreferenceObject &events_preference_(int record);
  bool stage_selection_();
  void changed_() {
    if (revision_ != 0 && ++revision_ == 0) revision_ = 1;
  }
  ESPPreferenceObject favorites_preference_, selection_preference_, night_preference_;
  FavoriteStore favorites_{};
  // `selection_saved_`: what the selection's record holds, where that is known.
  bool selection_saved_known_{false}, selection_waiting_{false}, favorites_behind_{false}, rescaled_{false};
  int32_t selection_saved_{-1};
  NightLightStore night_{};
  ScheduleRecords records_;
  BookFrom book_from_{BookFrom::NOTHING};
  // One preference object for each plan record, made when first needed (ESPHome allocates one on every
  // make_preference() and never frees it; a plan is read on every play and every listing).
  ESPPreferenceObject plan_preferences_[ROUTINE_RECORDS];
  bool plan_preference_made_[ROUTINE_RECORDS]{};
  // The same for the records of the steps' events (routine.h: StepEvents).
  ESPPreferenceObject events_preferences_[ROUTINE_RECORDS];
  bool events_preference_made_[ROUTINE_RECORDS]{};
  uint32_t revision_{0};
};
}  // namespace esphome::hatch_plus
