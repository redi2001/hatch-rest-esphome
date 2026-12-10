// The touch ring and the schedules as editable lists (ring_model.h), and a favourite written from values
// (favorites.h). No hardware. Driven by tests/test_hatch_plus_ring_model.py.
#include "ring_model.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>

using namespace esphome::hatch_plus;
using namespace esphome::hatch_plus::ring;

static Favorite fav(const char *name, uint8_t r = 255, uint8_t g = 0, uint8_t b = 0, uint8_t w = 0) {
  FavoriteSpec s;
  s.light_on = true; s.rgbw[0] = r; s.rgbw[1] = g; s.rgbw[2] = b; s.rgbw[3] = w;
  s.brightness = 0.04f; s.volume = 0.16f; s.name = name;
  s.uri = "hatch-library:///Sleep_Sounds/a.mp3";
  Favorite f{};
  assert(favorite_from_spec(s, f));
  return f;
}
static std::string name_of(const Stores &st, int slot) { return st.favorites.favorites[slot].name; }
// What must hold after every change, whatever it was.
static void check(const Stores &st) {
  assert(valid(st));
  const int r = ring_size(st);
  assert(r >= 0 && r <= static_cast<int>(FAVORITE_COUNT));
  for (const auto &e : st.schedules.entries) {
    if (!e.used) continue;
    assert(st.favorites.favorites[e.slot].used);   // a schedule always has something to play
  }
  assert(st.favorites.selected == -1 || st.favorites.favorites[st.favorites.selected].used);
}

int main() {
  // ---- a favourite from values, and back ----
  {
    FavoriteSpec s;
    s.light_on = true; s.rgbw[0] = 255; s.rgbw[1] = 0; s.rgbw[2] = 0; s.rgbw[3] = 0; s.brightness = 0.04f; s.volume = 0.16f;
    s.uri = "hatch-library:///Rest_Sounds/wav/011_brahms16.wav"; s.name = "Bedtime"; s.repeat = true;
    Favorite f{};
    assert(favorite_from_spec(s, f));
    assert(f.used == 1 && f.light_on == 1 && f.snapshot == 0 && f.repeat == 1);
    assert(f.red == 1.0f && f.green == 0.0f && f.blue == 0.0f && f.white == 0.0f && f.color_brightness == 1.0f);
    assert(std::fabs(f.brightness - 0.04f) < 1e-6f && std::fabs(f.volume - 0.16f) < 1e-6f);
    assert((f.flags & FLAG_STOCK_SCALE) && !(f.flags & FLAG_RAINBOW) && !(f.flags & FLAG_CLOCK));
    assert(std::string(f.uri) == s.uri && std::string(f.name) == "Bedtime");
    const auto back = spec_of_favorite(f);
    assert(back.light_on && back.rgbw[0] == 255 && back.rgbw[1] == 0 && back.rgbw[2] == 0 && back.rgbw[3] == 0);
    assert(back.uri == s.uri && back.name == "Bedtime" && back.stock.empty() && back.clock == 0.0f && back.repeat);
    // white alone: the colours at strength 0, as the light holds it
    s.rgbw[0] = 0; s.rgbw[3] = 255;
    assert(favorite_from_spec(s, f) && f.color_brightness == 0.0f && f.white == 1.0f && f.red == 1.0f && f.green == 1.0f);
    auto w = spec_of_favorite(f);
    assert(w.rgbw[0] == 0 && w.rgbw[1] == 0 && w.rgbw[2] == 0 && w.rgbw[3] == 255);
    // a mixed colour keeps its four numbers through the record
    static const uint8_t mixed[4][4] = {{238, 170, 0, 85}, {0, 204, 255, 0}, {1, 2, 3, 4}, {170, 0, 255, 17}};
    for (const auto &c : mixed) {
      for (int i = 0; i < 4; i++) s.rgbw[i] = c[i];
      assert(favorite_from_spec(s, f));
      const auto m = spec_of_favorite(f);
      for (int i = 0; i < 4; i++) assert(m.rgbw[i] == c[i]);
    }
    // rainbow and a clock level of its own
    s.rainbow = true; s.clock = 0.8f;
    assert(favorite_from_spec(s, f) && (f.flags & FLAG_RAINBOW) && (f.flags & FLAG_CLOCK) && std::fabs(f.clock_brightness - 0.8f) < 1e-6f);
    assert(spec_of_favorite(f).rainbow && std::fabs(spec_of_favorite(f).clock - 0.8f) < 1e-6f);
    // no rainbow without a light
    s.light_on = false;
    assert(favorite_from_spec(s, f) && !(f.flags & FLAG_RAINBOW));
    // brightness and volume are kept inside what the Hatch takes
    s.light_on = true; s.rainbow = false; s.clock = 0; s.brightness = 0.0f; s.volume = 7.0f;
    assert(favorite_from_spec(s, f) && std::fabs(f.brightness - 0.01f) < 1e-6f && f.volume == 1.0f);
    // light only, and sound only
    s.uri = "";
    assert(favorite_from_spec(s, f) && f.uri[0] == 0);
    // what cannot be a favourite leaves the record alone
    Favorite keep = f;
    FavoriteSpec bad = s;
    bad.rgbw[0] = bad.rgbw[1] = bad.rgbw[2] = bad.rgbw[3] = 0;
    assert(!favorite_from_spec(bad, f));                      // a light with no colour
    bad = s; bad.uri = "file:///etc/passwd";
    assert(!favorite_from_spec(bad, f));
    bad = s; bad.uri = "hatch-library:///a\nb.mp3";
    assert(!favorite_from_spec(bad, f));
    bad = s; bad.name = std::string(33, 'x');
    assert(!favorite_from_spec(bad, f));
    bad = s; bad.name = std::string("a\0b", 3);
    assert(!favorite_from_spec(bad, f));
    bad = s; bad.brightness = NAN;
    assert(!favorite_from_spec(bad, f));
    bad = s; bad.volume = INFINITY;
    assert(!favorite_from_spec(bad, f));
    assert(std::memcmp(&keep, &f, sizeof(f)) == 0);
    s.name = std::string(32, 'x');
    assert(favorite_from_spec(s, f) && std::strlen(f.name) == 32);
    // a favourite saved as a preset elsewhere (Home Assistant) reads back with its stock sound
    Favorite preset{};
    preset.used = preset.snapshot = 1; preset.light_on = 1; preset.red = 1; preset.color_brightness = 1; preset.brightness = 0.4f;
    std::strcpy(preset.stock_sound, "Ocean"); std::strcpy(preset.name, "2");
    assert(valid_favorite(preset));
    const auto ps = spec_of_favorite(preset);
    assert(ps.stock == "Ocean" && ps.uri.empty() && ps.name == "2");
  }

  // ---- the ring ----
  Stores st;
  check(st);
  assert(ring_size(st) == 0 && ring_room(st) == 10);
  assert(ring_put(st, 0, fav("A")) == Result::OK && ring_size(st) == 1 && st.schedules.ring_count == 1);
  assert(ring_put(st, 1, fav("B")) == Result::OK && ring_put(st, 2, fav("C")) == Result::OK && ring_size(st) == 3);
  assert(ring_put(st, 4, fav("X")) == Result::BAD_INDEX && ring_put(st, -1, fav("X")) == Result::BAD_INDEX);
  assert(ring_put(st, 1, Favorite{}) == Result::INVALID);
  assert(ring_put(st, 1, fav("B2")) == Result::OK && ring_size(st) == 3 && name_of(st, 1) == "B2");
  check(st);
  // schedules take slots from the top
  int entry = -1;
  When w; w.days = 62; w.hour = 6; w.minute = 0; w.minutes = 60;
  assert(schedule_put(st, -1, fav("Wake"), w, &entry) == Result::OK && entry == 0);
  assert(st.schedules.entries[0].slot == 9 && name_of(st, 9) == "Wake" && st.schedules.entries[0].minutes == 60);
  When b; b.days = 127; b.hour = 18; b.minute = 40; b.minutes = 95;
  assert(schedule_put(st, -1, fav("Bed"), b, &entry) == Result::OK && entry == 1 && st.schedules.entries[1].slot == 8);
  assert(ring_size(st) == 3 && ring_room(st) == 5);
  check(st);
  assert(schedule_due(st.schedules.entries[0], 2, 6, 0) && !schedule_due(st.schedules.entries[0], 1, 6, 0));
  // changing a schedule keeps its slot; pausing keeps it but it does not run
  w.hour = 7; w.paused = true;
  assert(schedule_put(st, 0, fav("Wake up"), w, &entry) == Result::OK && entry == 0 && st.schedules.entries[0].slot == 9);
  assert(name_of(st, 9) == "Wake up" && st.schedules.entries[0].hour == 7 && st.schedules.entries[0].paused == 1);
  assert(!schedule_due(st.schedules.entries[0], 2, 7, 0));
  w.paused = false;
  assert(schedule_put(st, 0, fav("Wake up"), w) == Result::OK && schedule_due(st.schedules.entries[0], 2, 7, 0));
  assert(schedule_put(st, 5, fav("X"), w) == Result::BAD_INDEX && schedule_put(st, 8, fav("X"), w) == Result::BAD_INDEX);
  When wrong = w; wrong.days = 0;
  assert(schedule_put(st, -1, fav("X"), wrong) == Result::INVALID);
  wrong = w; wrong.hour = 24;
  assert(schedule_put(st, -1, fav("X"), wrong) == Result::INVALID);
  wrong = w; wrong.minutes = 1441;
  assert(schedule_put(st, -1, fav("X"), wrong) == Result::INVALID);
  check(st);
  // moving and removing ring items; the selection follows the item it was on
  st.favorites.selected = 2;   // "C"
  assert(ring_move(st, 0, 2) == Result::OK);
  assert(name_of(st, 0) == "B2" && name_of(st, 1) == "C" && name_of(st, 2) == "A" && st.favorites.selected == 1);
  assert(ring_move(st, 2, 0) == Result::OK);
  assert(name_of(st, 0) == "A" && name_of(st, 1) == "B2" && name_of(st, 2) == "C" && st.favorites.selected == 2);
  assert(ring_move(st, 1, 1) == Result::OK && ring_move(st, 3, 0) == Result::BAD_INDEX && ring_move(st, 0, -1) == Result::BAD_INDEX);
  assert(ring_remove(st, 0) == Result::OK && ring_size(st) == 2 && name_of(st, 0) == "B2" && name_of(st, 1) == "C" && !st.favorites.favorites[2].used);
  assert(st.favorites.selected == 1);
  assert(ring_remove(st, 1) == Result::OK && st.favorites.selected == -1 && ring_size(st) == 1);
  assert(ring_remove(st, 1) == Result::BAD_INDEX && ring_remove(st, -1) == Result::BAD_INDEX);
  assert(name_of(st, 9) == "Wake up" && name_of(st, 8) == "Bed");   // the schedules were not touched
  check(st);
  // the ring grows up to the schedules' slots and no further
  for (int i = 1; i < 8; i++) assert(ring_put(st, i, fav(("R" + std::to_string(i)).c_str())) == Result::OK);
  assert(ring_size(st) == 8 && ring_room(st) == 0);
  assert(ring_put(st, 8, fav("too many")) == Result::FULL && ring_size(st) == 8 && name_of(st, 8) == "Bed");
  assert(schedule_put(st, -1, fav("no room"), b) == Result::FULL);
  check(st);
  // removing a schedule frees its slot, and the ring can then use it
  assert(schedule_remove(st, 1) == Result::OK && !st.favorites.favorites[8].used && !st.schedules.entries[1].used);
  assert(schedule_remove(st, 1) == Result::BAD_INDEX && schedule_remove(st, 9) == Result::BAD_INDEX);
  assert(ring_put(st, 8, fav("R8")) == Result::OK && ring_size(st) == 9 && name_of(st, 9) == "Wake up");
  check(st);

  // ---- a ring that grows into a schedule's slot moves that schedule out of the way ----
  {
    Stores s2;
    assert(ring_put(s2, 0, fav("A")) == Result::OK);
    When t; t.days = 127; t.hour = 19; t.minute = 0;
    // a schedule whose favourite sits right above the ring (as another editor may have left it)
    s2.favorites.favorites[1] = fav("Sched");
    s2.schedules.entries[0].used = 1; s2.schedules.entries[0].days = 127; s2.schedules.entries[0].hour = 19; s2.schedules.entries[0].slot = 1;
    s2.favorites.selected = 1;
    check(s2);
    assert(ring_size(s2) == 1);
    assert(ring_put(s2, 1, fav("B")) == Result::OK);
    assert(name_of(s2, 1) == "B" && name_of(s2, 9) == "Sched" && s2.schedules.entries[0].slot == 9 && s2.favorites.selected == 9);
    assert(ring_size(s2) == 2);
    check(s2);
  }
  // ---- no stored ring size (a Hatch set up before schedules existed): it is worked out, then stored ----
  {
    Stores s3;
    s3.favorites.favorites[0] = fav("A"); s3.favorites.favorites[1] = fav("B"); s3.favorites.favorites[2] = fav("C");
    assert(s3.schedules.ring_count == 0 && ring_size(s3) == 3);
    When t; t.days = 1; t.hour = 8; t.minute = 30;
    assert(schedule_put(s3, -1, fav("S"), t) == Result::OK);
    assert(s3.schedules.ring_count == 3 && ring_size(s3) == 3 && s3.schedules.entries[0].slot == 9);   // or a tap would step into slot 9
    assert(ring_move(s3, 0, 1) == Result::OK && s3.schedules.ring_count == 3);
    check(s3);
    Stores s4;
    When t2; t2.days = 1; t2.hour = 8; t2.minute = 30;
    assert(schedule_put(s4, -1, fav("only"), t2) == Result::OK && ring_size(s4) == 0);
    assert(ring_put(s4, 0, fav("first")) == Result::OK && ring_size(s4) == 1 && s4.schedules.entries[0].slot == 9);
    check(s4);
  }
  // ---- a schedule that plays a ring item (made elsewhere) leaves the item when it is removed ----
  {
    Stores s5;
    assert(ring_put(s5, 0, fav("A")) == Result::OK && ring_put(s5, 1, fav("B")) == Result::OK);
    s5.schedules.entries[2].used = 1; s5.schedules.entries[2].days = 127; s5.schedules.entries[2].slot = 1;
    check(s5);
    assert(schedule_remove(s5, 2) == Result::OK && s5.favorites.favorites[1].used && name_of(s5, 1) == "B");
    check(s5);
  }
  // ---- any run of changes leaves two valid records ----
  {
    Stores r; uint32_t seed = 12345; int done = 0;
    auto next = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
    for (int i = 0; i < 20000; i++) {
      const int op = next() % 6, a = static_cast<int>(next() % 12) - 1, c = static_cast<int>(next() % 12) - 1;
      When t; t.days = static_cast<int>(next() % 130); t.hour = static_cast<int>(next() % 25); t.minute = static_cast<int>(next() % 61); t.minutes = static_cast<int>(next() % 1500); t.paused = next() % 2;
      Result res = Result::OK;
      if (op == 0) res = ring_put(r, a, fav("p"));
      else if (op == 1) res = ring_remove(r, a);
      else if (op == 2) res = ring_move(r, a, c);
      else if (op == 3) res = schedule_put(r, a > 8 ? -1 : a, fav("s"), t);
      else if (op == 4) res = schedule_remove(r, a);
      else if (r.favorites.favorites[(a + 12) % 10].used) r.favorites.selected = (a + 12) % 10;
      if (res == Result::OK) done++;
      check(r);
    }
    assert(done > 4000);
  }
  std::puts("ring model ok");
  return 0;
}
