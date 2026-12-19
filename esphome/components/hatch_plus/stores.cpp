#include "stores.h"
#include <memory>

namespace esphome::hatch_plus {
void Stores::load(float night_default) {
  favorites_preference_ = global_preferences->make_preference<FavoriteStore>(STORAGE_KEY);
  auto loaded = std::make_unique<FavoriteStore>();
  if (favorites_preference_.load(loaded.get()) && valid_store(*loaded)) {
    favorites_ = *loaded;
  } else {
    auto legacy = std::make_unique<LegacyFavoriteStore>();
    auto legacy_preference = global_preferences->make_preference<LegacyFavoriteStore>(LEGACY_STORAGE_KEY);
    if (legacy_preference.load(legacy.get()) && valid_legacy_store(*legacy)) {
      migrate_legacy_store(*legacy, favorites_);
      favorites_behind_ = true;
    }
  }
  // Favourites saved before the night light took the original firmware's brightness scale: each gets the brightness
  // that gives the light it had, once (the flag is stored with it).
  for (auto &f : favorites_.favorites) {
    if (!f.used || (f.flags & FLAG_STOCK_SCALE)) continue;
    f.brightness = to_stock_brightness(f.brightness, stock_floor(f.color_brightness * f.red, f.color_brightness * f.green,
                                                               f.color_brightness * f.blue, f.white));
    f.flags |= FLAG_STOCK_SCALE;
    favorites_behind_ = rescaled_ = true;
  }
  // The selection has a record of its own (see SelectionRecord). Where there is none yet, or it names a favourite
  // that is gone, the one in the favourites record stands.
  selection_preference_ = global_preferences->make_preference<SelectionRecord>(SELECTION_STORAGE_KEY);
  SelectionRecord selection;
  if (selection_preference_.load(&selection) && valid_selection(selection, favorites_)) {
    favorites_.selected = selection.selected;
    selection_saved_ = selection.selected;
    selection_saved_known_ = true;
  }
  night_preference_ = global_preferences->make_preference<NightLightStore>(NIGHT_LIGHT_STORAGE_KEY);
  auto night = std::make_unique<NightLightStore>();
  if (night_preference_.load(night.get()) && valid_night_light(*night)) night_ = *night;
  else if (night_default > 0.0f && night_default <= 1.0f) night_.brightness = night_default;
  book_from_ = records_.load();
}
bool Stores::write_favorites() {
  // The selection's own record goes with it where it says something else.
  bool ok = favorites_preference_.save(&favorites_);
  if (ok && (!selection_saved_known_ || selection_saved_ != favorites_.selected)) stage_selection_();
  ok = ok && global_preferences->sync();
  if (!ok) selection_saved_known_ = false;
  favorites_behind_ = !ok;
  changed_();
  selection_waiting_ = false;  // Saved, or (on failure) retried when the next favourite is applied.
  return ok;
}
// Handed to the preferences, not yet written out (the caller does that).
bool Stores::stage_selection_() {
  SelectionRecord record{};
  record.selected = favorites_.selected;
  if (!selection_preference_.save(&record)) return false;
  selection_saved_ = record.selected;
  selection_saved_known_ = true;
  return true;
}
bool Stores::select(int index) {
  if (favorites_.selected == index && !favorites_behind_ && selection_saved_known_ && selection_saved_ == index) return false;
  favorites_.selected = index;
  selection_waiting_ = true;
  return true;
}
// The selection alone: its small record, not the favourites.
bool Stores::write_selection() {
  selection_waiting_ = false;  // Saved, or (on failure) written with the next change.
  if (selection_saved_known_ && selection_saved_ == favorites_.selected) return true;
  const bool ok = stage_selection_() && global_preferences->sync();
  if (!ok) selection_saved_known_ = false;
  return ok;
}
ESPPreferenceObject &Stores::plan_preference_(int record) {
  if (!plan_preference_made_[record]) {
    plan_preferences_[record] = global_preferences->make_preference<PlanRecord>(ROUTINE_STORAGE_KEY + record);
    plan_preference_made_[record] = true;
  }
  return plan_preferences_[record];
}
ESPPreferenceObject &Stores::events_preference_(int record) {
  if (!events_preference_made_[record]) {
    events_preferences_[record] = global_preferences->make_preference<StepEvents>(STEP_EVENTS_STORAGE_KEY + record);
    events_preference_made_[record] = true;
  }
  return events_preferences_[record];
}
// The plan, and the steps' events where they were written with this very plan (routine.h: StepEvents); else none.
bool Stores::load_plan(const Favorite &favorite, RoutinePlan &plan) {
  const int record = routine_reference(favorite);
  if (record < 0) return false;
  if (!plan_preference_(record).load(static_cast<PlanRecord *>(&plan))) return false;
  if (!events_preference_(record).load(&plan.events) || !valid_step_events(plan.events) ||
      plan.events.plan_hash != plan_record_hash(plan))
    plan.events = StepEvents{};
  return valid_routine_plan(plan, favorite);
}
// The events first, then the plan they go with, in one write.
bool Stores::write_plan(int record, const RoutinePlan &plan) {
  if (record < 0 || record >= ROUTINE_RECORDS) return false;
  StepEvents events = plan.events;
  events.plan_hash = plan_record_hash(plan);
  return events_preference_(record).save(&events) && plan_preference_(record).save(static_cast<const PlanRecord *>(&plan)) &&
         global_preferences->sync();
}
// The book first, alone; then the copies for earlier builds (schedule_records.h says why in two writes).
bool Stores::write_book(const ScheduleBook &next) {
  if (records_.ready() && records_.stage(next) && global_preferences->sync()) return true;
  records_.put_back();
  global_preferences->sync();
  return false;
}
void Stores::adopt_book(const ScheduleBook &next) {
  records_.adopt(next);
  records_.write_copies();
  changed_();
}
bool Stores::write_both(const FavoriteStore &favorites, const ScheduleBook &book) {
  const bool book_changes = !same_book(book, records_.book());
  if ((!book_changes || (records_.ready() && records_.stage(book))) && favorites_preference_.save(&favorites) && global_preferences->sync())
    return true;
  // Preferences can fail after accepting one write. Put back the records that are still in use.
  favorites_preference_.save(&favorites_);
  if (book_changes) records_.put_back();
  global_preferences->sync();
  return false;
}
void Stores::adopt_both(const FavoriteStore &favorites, const ScheduleBook &book) {
  const bool book_changes = !same_book(book, records_.book());
  favorites_ = favorites;
  if (book_changes) {
    records_.adopt(book);
    records_.write_copies();
  }
  changed_();
  favorites_behind_ = selection_waiting_ = false;
  // The selection's own record goes with the favourites.
  if (!selection_saved_known_ || selection_saved_ != favorites_.selected) {
    if (stage_selection_() && !global_preferences->sync()) selection_saved_known_ = false;
  }
}
bool Stores::write_night_light() { return night_preference_.save(&night_) && global_preferences->sync(); }
uint32_t Stores::revision() {
  if (revision_ != 0) return revision_;
  auto preference = global_preferences->make_preference<RevisionSeed>(REVISION_SEED_KEY);
  RevisionSeed seed{};
  const uint32_t starts = preference.load(&seed) && seed.magic == REVISION_SEED_MAGIC ? seed.starts + 1 : 1;
  seed.magic = REVISION_SEED_MAGIC;
  seed.starts = starts;
  if (preference.save(&seed)) global_preferences->sync();   // not kept: the next start may give this start's numbers again
  revision_ = first_revision(starts);
  if (revision_ == 0) revision_ = 1;
  return revision_;
}
}  // namespace esphome::hatch_plus
