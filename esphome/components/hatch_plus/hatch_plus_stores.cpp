// The controller's side of what is kept in flash (stores.h has the storage itself): the edits to a favourite, the
// alarm of a schedule's plan, both stores put back by an editor, the labels, and the moment of the writes that
// wait. Must not start a sound or change the light (store_preset() reads them; the label of a save is shown).
#include "hatch_plus.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"
#include <cmath>
#include <cstring>
#include <memory>

namespace esphome::hatch_plus {
static const char *const TAG = "hatch_plus";
// ---- Schedules --------------------------------------------------------------------------------
void HatchPlus::adopt_schedules_(const ScheduleBook &next) {
  for (size_t i = 0; i < SCHEDULE_COUNT; i++) {
    if (same_schedule_time(schedules_.entries[i], next.entries[i])) continue;
    scheduler_.entry_changing(i);
  }
}
bool HatchPlus::commit_schedules_(const ScheduleBook &next) {
  if (!valid_schedule_book(next)) return false;
  if (same_book(next, schedules_)) return true;
  if (!stores_.write_book(next)) {
    ESP_LOGW(TAG, "Schedule save failed");
    return false;
  }
  adopt_schedules_(next);
  stores_.adopt_book(next);
  if (!stores_.copies_in_step()) ESP_LOGW(TAG, "The schedule records for earlier builds are not written yet");
  return true;
}
bool HatchPlus::set_schedule_alarm(int index, bool wake_alarm, int snooze_minutes) {
  if (!valid_schedule_index(index) || snooze_minutes < 0 || snooze_minutes > 60) return false;
  const auto &e = schedules_.entries[index];
  if (!e.used || !valid_index(e.slot) || !store_.favorites[e.slot].used) return false;
  const int slot = e.slot;
  const auto &f = store_.favorites[slot];
  // The plan as it is (one made on the Hatch's own page can have further steps, a Child Lock, "wait while something
  // plays"); a favourite without one has, in effect, the plan of a single step that stays on.
  auto before = std::make_unique<RoutinePlan>();
  if (!load_routine(f, *before)) *before = RoutinePlan{};
  auto plan = std::make_unique<RoutinePlan>(*before);
  plan->wake_alarm = wake_alarm ? 1 : 0;
  plan->snooze_minutes = wake_alarm ? static_cast<uint8_t>(snooze_minutes) : 0;
  follow_snooze(*plan);  // what a tap does goes with the snooze (routine.h)
  // Sent with every save of the schedule: as it is already, nothing is written (and an alarm that is on stays on).
  // (`plan` is a copy of `before` with those fields set, so the bytes between the fields are the same in both.)
  if (std::memcmp(plan.get(), before.get(), sizeof(RoutinePlan)) == 0) return true;
  if (!valid_routine_plan(*plan, f)) return false;
  auto favorites = std::make_unique<FavoriteStore>(store_);
  return replace_routine(*favorites, schedules_, slot, *plan);
}
bool HatchPlus::set_ring_count(int count) {
  if (count < 0 || count > static_cast<int>(FAVORITE_COUNT)) return false;
  ScheduleBook next = schedules_;
  next.ring_count = count;
  return commit_schedules_(next);
}
int HatchPlus::schedule_count() const {
  int n = 0;
  for (const auto &e : schedules_.entries) n += e.used;
  return n;
}
bool HatchPlus::replace_stores(const FavoriteStore &favorites, const ScheduleBook &schedules) {
  if (!valid_store(favorites) || !valid_schedule_book(schedules)) return false;
  if (!stores_.write_both(favorites, schedules)) {
    ESP_LOGW(TAG, "The favorite and schedule edit could not be saved");
    return false;
  }
  if (runner_.slot() >= 0) {
    const int record = routine_reference(store_.favorites[runner_.slot()]);
    int moved_to = -1;
    for (size_t i = 0; i < FAVORITE_COUNT; i++) {
      if (record >= 0 && routine_reference(favorites.favorites[i]) == record) {
        moved_to = static_cast<int>(i);
        break;
      }
    }
    // The schedule that is on, stored again in its own slot (an edit: its plan goes to another record, or it has
    // none any more): the run goes on by the plan it started with, to its end. What the edit changes in its light,
    // its sound or its steps counts from its next start; its time, days and options were never the run's.
    const int on = scheduler_.active_schedule();
    const bool edited_in_place = moved_to < 0 && on >= 0 && schedules_.entries[on].used && schedules_.entries[on].slot == runner_.slot() &&
                                 schedules.entries[on].used && schedules.entries[on].slot == runner_.slot() &&
                                 favorites.favorites[runner_.slot()].used;
    if (moved_to >= 0) runner_.moved_to(moved_to);
    else if (!edited_in_place) cancel_routine_();
  }
  scheduler_.stores_replacing(favorites, schedules);
  adopt_schedules_(schedules);
  stores_.adopt_both(favorites, schedules);
  if (!stores_.copies_in_step()) ESP_LOGW(TAG, "The schedule records for earlier builds are not written yet");
  return true;
}
bool HatchPlus::load_routine(const Favorite &favorite, RoutinePlan &plan) { return stores_.load_plan(favorite, plan); }
bool HatchPlus::replace_routine(FavoriteStore &favorites, const ScheduleBook &schedules, int slot,
                                const RoutinePlan &plan) {
  if (!valid_index(slot) || !valid_store(favorites) || !valid_schedule_book(schedules)) return false;
  auto &first = favorites.favorites[slot];
  if (!valid_routine_plan(plan, first)) return false;
  const bool needed = needs_routine_record(plan);
  const int record = needed ? spare_routine_record(store_) : -1;
  if (needed) {
    if (record < 0) return false;
    // Write the plan first. The previous version remains readable until its reference is replaced.
    if (!stores_.write_plan(record, plan)) return false;
  }
  set_routine_reference(first, record);
  return replace_stores(favorites, schedules);
}
bool HatchPlus::persist_() {
  const bool ok = stores_.write_favorites();
  if (!ok) ESP_LOGW(TAG, "Favorite preference save failed");
  return ok;
}
// Makes a favourite the selected one. The flash write happens in loop(), a couple of seconds after the last change
// and once any fade is over: it blocks for a moment, and a tap must show its number and start its transition first.
// Stepping quickly through several favourites writes once, and ending on the one that is stored writes nothing. A
// failed earlier save is retried the same way.
void HatchPlus::select_(int index) {
  if (stores_.select(index)) selection_changed_at_ = millis();
}
bool HatchPlus::configure_favorite(int index, const std::string &uri, bool repeat) {
  if (!valid_index(index) || !valid_uri(uri)) return false;
  Favorite f = store_.favorites[index];
  if (runner_.slot() == index) cancel_routine_();
  set_routine_reference(f, -1);
  std::memset(f.uri, 0, sizeof(f.uri));
  std::memcpy(f.uri, uri.data(), uri.size());
  // A new sound makes it a new favourite: what an editor said about the one before (its name, its own length) does
  // not pass to it. The editor says both again after saving it.
  std::memset(f.name, 0, sizeof(f.name));
  f.timer_code = 0;
  f.snapshot = 0;
  f.repeat = repeat;
  f.used = 1;
  f.flags |= FLAG_STOCK_SCALE;  // A record made by this build: nothing in it is on the old brightness scale.
  stores_.set_favorite(index, f);
  return persist_();
}
bool HatchPlus::capture(int index) {
  if (!valid_index(index)) return false;
  light_sound_.finish_fade();  // Record the volume a running fade is heading to, not a level it is passing through.
  if (store_.favorites[index].snapshot) return store_preset(index, store_.favorites[index].name);
  auto f = store_.favorites[index];
  snapshot_light_(f);
  f.used = 1;
  if (!valid_favorite(f)) return false;
  stores_.set_favorite(index, f);
  stores_.set_selected(index);
  return persist_();
}
bool HatchPlus::store_preset(int index, const std::string &name) {
#ifndef USE_HATCH_PLUS_PRESETS
  (void) index; (void) name;
  return false;
#else
  if (!valid_index(index) || !presets_ready_() || !valid_preset_string(name, PRESET_NAME_SIZE) ||
      !valid_preset_string(text_->state, PRESET_TEXT_SIZE) || !stock_sound_->has_state()) return false;
  light_sound_.finish_fade();  // Record the volume and sound a running fade is heading to.
  const std::string sound = stock_sound_->current_option().str();
  if (sound.empty() || !valid_preset_string(sound, STOCK_SOUND_SIZE)) return false;
  Favorite f{};
  snapshot_light_(f);
  f.used = f.snapshot = 1;
  f.repeat = loop_switch_->state;
  f.clock_on = clock_switch_->state;
  f.clock_light_on = clock_light_->remote_values.is_on();
  f.clock_brightness = clock_light_->remote_values.get_brightness();
  const std::string saved_name = name.find_first_not_of(" \t\r\n") == std::string::npos ? "" : name;
  std::memcpy(f.name, saved_name.data(), saved_name.size());
  std::memcpy(f.text, text_->state.data(), text_->state.size());
  std::memcpy(f.stock_sound, sound.data(), sound.size());
  if (!valid_favorite(f)) return false;
  if (runner_.slot() == index) cancel_routine_();
  stores_.set_favorite(index, f);
  stores_.set_selected(index);
  if (!persist_()) return false;
  show_scene_feedback_("SAV" + std::to_string(index));
  return true;
#endif
}
bool HatchPlus::erase(int index) {
  if (!valid_index(index)) return false;
  if (runner_.slot() == index) cancel_routine_();
  stores_.set_favorite(index, Favorite{});
  if (store_.selected == index) stores_.set_selected(-1);
  return persist_();
}
bool HatchPlus::set_favorite_name(int index, const std::string &name) {
  if (!valid_index(index) || !store_.favorites[index].used || !valid_preset_string(name, PRESET_NAME_SIZE)) return false;
  for (const char c : name) if (static_cast<uint8_t>(c) < 0x20) return false;
  Favorite f = store_.favorites[index];
  if (name == f.name) return true;
  std::memset(f.name, 0, sizeof(f.name));
  std::memcpy(f.name, name.data(), name.size());
  stores_.set_favorite(index, f);
  return persist_();
}
bool HatchPlus::set_favorite_timer(int index, int minutes) {
  if (!valid_index(index) || minutes < 0 || minutes > SCHEDULE_MAX_MINUTES) return false;
  Favorite f = store_.favorites[index];
  // A favourite with a plan (made on the Hatch's own page) ends as its plan says.
  if (!f.used || routine_reference(f) >= 0) return false;
  const uint8_t code = length_code(minutes);
  if (f.timer_code == code) return true;
  f.timer_code = code;
  stores_.set_favorite(index, f);
  return persist_();
}
bool HatchPlus::set_favorite_clock(int index, float brightness) {
  if (!valid_index(index) || !store_.favorites[index].used) return false;
  Favorite f = store_.favorites[index];
  const uint8_t flags_before = f.flags;
  const float level_before = f.clock_brightness;
  if (std::isfinite(brightness) && brightness > 0.0f) {
    f.flags = static_cast<uint8_t>(f.flags | FLAG_CLOCK);
    f.clock_brightness = brightness < 1.0f ? brightness : 1.0f;
  } else {
    f.flags = static_cast<uint8_t>(f.flags & ~FLAG_CLOCK);
  }
  // Unchanged (the app sends it with every save of a favourite): nothing to write, as for the name and the length.
  if (f.flags == flags_before && f.clock_brightness == level_before) return true;
  stores_.set_favorite(index, f);
  return persist_();
}
// A favourite as a person would name it: its name, else its place on the ring.
std::string HatchPlus::favorite_label_for_(int index) const {
  if (!valid_index(index)) return "a favourite";
  const auto &f = store_.favorites[index];
  if (f.name[0] != 0) return std::string("\u201c") + f.name + "\u201d";
  return "favourite " + std::to_string(index + 1);
}
// What the clock shows for a favourite: a named preset's name, else its place on the touch ring (1, 2, 3 ...); with
// stock interaction and a ring whose size an editor has set, always the place for a slot on that ring. The
// original shows the number with its units in the third place and its tens in the second ("  3 ", " 12 "); with
// stock interaction a place on the ring, or a name that is only a number, is shown that way.
std::string HatchPlus::favorite_label_(int index) const {
  const auto &f = store_.favorites[index];
  const auto number = [](int n) {
    std::string text = "    ";
    if (n >= 10) text[1] = static_cast<char>('0' + (n / 10) % 10);
    text[2] = static_cast<char>('0' + n % 10);
    return text;
  };
  if (f.snapshot) {
    // Where an editor keeps the ring (it has told the Hatch how many slots the ring is), the name is the editor's
    // label for the item, and a tap shows the place, as it does for every other favourite on the ring.
    if (stock_ && schedules_.ring_count > 0 && index < schedules_.ring_count) return number(index + 1);
    const size_t length = std::strlen(f.name);
    const bool digits = length >= 1 && length <= 2 && f.name[0] >= '0' && f.name[0] <= '9' && (length == 1 || (f.name[1] >= '0' && f.name[1] <= '9'));
    if (stock_ && digits) return number(std::atoi(f.name));
    return f.name[0] ? f.name : "FAV" + std::to_string(index);
  }
  return stock_ ? number(index + 1) : std::to_string(index + 1);
}
// The flash writes that wait for a quiet moment: the selection and the night-light button's brightness.
void HatchPlus::save_loop_() {
  if (!stores_.copies_in_step() && light_sound_.fade_idle() && static_cast<uint32_t>(millis() - copies_tried_at_) >= COPIES_RETRY_MS) {
    copies_tried_at_ = millis();
    stores_.write_copies();
  }
  if (cut_note_dirty_ && light_sound_.fade_idle()) write_cut_note_();
  if (stores_.selection_waiting() && light_sound_.fade_idle() &&
      static_cast<uint32_t>(millis() - selection_changed_at_) >= SELECTION_SAVE_DELAY_MS) {
    // The selection has its own small record; the whole favourites record only where an earlier save of it failed.
    if (stores_.favorites_behind()) persist_();
    else if (!stores_.write_selection()) ESP_LOGW(TAG, "Selection not saved");
  }
  if (night_dirty_ && static_cast<uint32_t>(millis() - night_changed_at_) >= SELECTION_SAVE_DELAY_MS) {
    night_dirty_ = false;
    if (!stores_.write_night_light()) ESP_LOGW(TAG, "Night light setting not saved");
  }
}
}  // namespace esphome::hatch_plus
