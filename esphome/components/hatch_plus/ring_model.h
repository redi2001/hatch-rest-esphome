#pragma once
// The touch ring and the schedules as lists that can be edited: add, change, remove and reorder, on a copy of the
// two stored records (the favourites, and the book of schedules). Plain data in, plain data out (no hardware), so the
// web page's editing is tested on a computer.
//
// The layout is the one the Home Assistant app uses: slots 0 .. ring-1 are the touch ring; each schedule has a slot
// of its own above the ring, taken from the top (9, 8, ...), and an entry that says when it runs.
#include "favorites.h"
#include "schedules.h"

namespace esphome::hatch_plus::ring {
struct Stores {
  FavoriteStore favorites{};
  ScheduleBook schedules{};
};
enum class Result : uint8_t { OK, FULL, BAD_INDEX, INVALID };

inline bool slot_scheduled(const ScheduleBook &s, int slot) {
  for (const auto &e : s.entries) if (e.used && e.slot == slot) return true;
  return false;
}
// How many slots are the touch ring: the stored count, or, where none is stored (0 = "every used slot"), up to the
// last used slot that no schedule plays.
inline int ring_size(const Stores &st) {
  if (st.schedules.ring_count > 0) return st.schedules.ring_count;
  int n = 0;
  for (int i = 0; i < static_cast<int>(FAVORITE_COUNT); i++)
    if (st.favorites.favorites[i].used && !slot_scheduled(st.schedules, i)) n = i + 1;
  return n;
}
// The highest slot above the ring (and above `floor`) that nothing uses, or -1.
inline int free_slot_above(const Stores &st, int floor) {
  for (int i = static_cast<int>(FAVORITE_COUNT) - 1; i >= floor; i--)
    if (!st.favorites.favorites[i].used && !slot_scheduled(st.schedules, i)) return i;
  return -1;
}
inline int free_entry(const ScheduleBook &s) {
  for (int i = 0; i < static_cast<int>(SCHEDULE_COUNT); i++) if (!s.entries[i].used) return i;
  return -1;
}
// How many more items the ring can take: slots not held by a schedule, less the ring itself.
inline int ring_room(const Stores &st) {
  int held = 0;
  const int r = ring_size(st);
  for (int i = r; i < static_cast<int>(FAVORITE_COUNT); i++)
    if (st.favorites.favorites[i].used || slot_scheduled(st.schedules, i)) held++;
  return static_cast<int>(FAVORITE_COUNT) - r - held;
}

// Puts `f` on the ring: at `index` == the ring's size it is added at the end, below that it replaces an item. A
// schedule's favourite that sits where the ring grows moves to a free slot higher up, and its schedule with it.
inline Result ring_put(Stores &st, int index, const Favorite &f) {
  if (!f.used || !valid_favorite(f)) return Result::INVALID;
  const int r = ring_size(st);
  if (index < 0 || index > r) return Result::BAD_INDEX;
  auto &favs = st.favorites.favorites;
  if (index == r) {
    if (r >= static_cast<int>(FAVORITE_COUNT)) return Result::FULL;
    if (favs[r].used || slot_scheduled(st.schedules, r)) {
      const int to = free_slot_above(st, r + 1);
      if (to < 0) return Result::FULL;
      favs[to] = favs[r];
      for (auto &e : st.schedules.entries) if (e.used && e.slot == r) e.slot = static_cast<uint8_t>(to);
      if (st.favorites.selected == r) st.favorites.selected = to;
    }
    st.schedules.ring_count = r + 1;
  }
  favs[index] = f;
  return Result::OK;
}
// Takes item `index` off the ring; the later ones move up a place.
inline Result ring_remove(Stores &st, int index) {
  const int r = ring_size(st);
  if (index < 0 || index >= r) return Result::BAD_INDEX;
  auto &favs = st.favorites.favorites;
  for (int i = index; i < r - 1; i++) favs[i] = favs[i + 1];
  favs[r - 1] = Favorite{};
  auto &sel = st.favorites.selected;
  if (sel == index) sel = -1;
  else if (sel > index && sel < r) sel--;
  st.schedules.ring_count = r - 1;
  return Result::OK;
}
// Moves item `from` to place `to`; the ones in between shift by one.
inline Result ring_move(Stores &st, int from, int to) {
  const int r = ring_size(st);
  if (from < 0 || from >= r || to < 0 || to >= r) return Result::BAD_INDEX;
  if (from == to) return Result::OK;
  auto &favs = st.favorites.favorites;
  const Favorite moved = favs[from];
  const int step = from < to ? 1 : -1;
  for (int i = from; i != to; i += step) favs[i] = favs[i + step];
  favs[to] = moved;
  auto &sel = st.favorites.selected;
  if (sel == from) sel = to;
  else if (step > 0 && sel > from && sel <= to) sel--;
  else if (step < 0 && sel >= to && sel < from) sel++;
  // A ring that was "every used slot" has a size from now on, or an empty place would end it early.
  st.schedules.ring_count = r;
  return Result::OK;
}

struct When {
  int days{0}, hour{0}, minute{0}, minutes{0};
  bool paused{false};
};
inline bool valid_when(const When &w) {
  return w.days >= 1 && w.days <= 127 && w.hour >= 0 && w.hour <= 23 && w.minute >= 0 && w.minute <= 59 &&
         w.minutes >= 0 && w.minutes <= SCHEDULE_MAX_MINUTES;
}
// A schedule: `entry` -1 makes a new one (its favourite goes into the highest free slot above the ring), otherwise
// that entry is changed and keeps its slot. `entry_out`: where it is. The entry keeps its options (Schedule: the
// slow light and sound, the starts to leave out, "only once") while its days and time stay; at other days or
// another time it is another schedule, and has none until the caller gives it some.
inline Result schedule_put(Stores &st, int entry, const Favorite &f, const When &w, int *entry_out = nullptr) {
  if (!f.used || !valid_favorite(f) || !valid_when(w)) return Result::INVALID;
  int slot;
  if (entry < 0) {
    entry = free_entry(st.schedules);
    const int r = ring_size(st);
    slot = free_slot_above(st, r);
    if (entry < 0 || slot < 0) return Result::FULL;
    // The ring has a size from now on: without one the Hatch would step into the schedule's slot on a tap.
    if (st.schedules.ring_count == 0 && r > 0) st.schedules.ring_count = r;
  } else {
    if (!valid_schedule_index(entry) || !st.schedules.entries[entry].used) return Result::BAD_INDEX;
    slot = st.schedules.entries[entry].slot;
  }
  st.favorites.favorites[slot] = f;
  Schedule e{};
  if (st.schedules.entries[entry].used && st.schedules.entries[entry].days == w.days &&
      st.schedules.entries[entry].hour == w.hour && st.schedules.entries[entry].minute == w.minute)
    e = st.schedules.entries[entry];
  e.used = 1;
  e.days = static_cast<uint8_t>(w.days);
  e.hour = static_cast<uint8_t>(w.hour);
  e.minute = static_cast<uint8_t>(w.minute);
  e.slot = static_cast<uint8_t>(slot);
  e.paused = w.paused;
  e.minutes = static_cast<uint16_t>(w.minutes);
  st.schedules.entries[entry] = e;
  if (entry_out != nullptr) *entry_out = entry;
  return Result::OK;
}
// Removes a schedule, and its favourite if that sits above the ring and no other schedule plays it.
inline Result schedule_remove(Stores &st, int entry) {
  if (!valid_schedule_index(entry) || !st.schedules.entries[entry].used) return Result::BAD_INDEX;
  // The ring's size first: where none is stored it is worked out from which slots schedules use.
  const int slot = st.schedules.entries[entry].slot, r = ring_size(st);
  st.schedules.entries[entry] = Schedule{};
  if (slot >= r && !slot_scheduled(st.schedules, slot)) {
    st.favorites.favorites[slot] = Favorite{};
    if (st.favorites.selected == slot) st.favorites.selected = -1;
  }
  return Result::OK;
}
inline bool valid(const Stores &st) { return valid_store(st.favorites) && valid_schedule_book(st.schedules); }
}  // namespace esphome::hatch_plus::ring
