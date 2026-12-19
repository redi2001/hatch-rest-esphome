// The Hatch's page, its requests about what is kept: the touch ring, the schedules, and a person's own recordings
// (web_api.h; who may make them: find_op_() in api.cpp).
#include "web_api.h"

namespace esphome::hatch_web {
// Older editors discard unknown timing fields. Refuse a lossy save before changing either store.
// A current editor acknowledges the full list, including intentionally removed or reordered steps.
Reply Api::check_step_events_(const Favorite &before, const hatch_plus::RoutinePlan &after, JsonVariantConst plan) {
  using namespace internal;
  if (hatch_plus::routine_reference(before) < 0 || (plan["step_events"] | false)) return ok();
  auto prior = scratch_<hatch_plus::RoutinePlan>();
  if (!prior || !dev_.routine(before, *prior)) return busy();
  for (int i = 0; i <= prior->extra_count; ++i) {
    if (!hatch_plus::step_event(*prior, i)[0] || hatch_plus::step_event(after, i)[0]) continue;
    // An explicit empty string clears a name. Omission may be an old card editing only brightness.
    const auto timing = i == 0 ? plan["timing"] : plan["extra"][i - 1]["timing"];
    if (!timing["event"].is<const char *>())
      return fail("Update the Hatch card or use the Hatch page to edit steps with event names", 409);
  }
  return ok();
}

Reply Api::op_ring_save_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  Favorite f{};
  const char *error = "";
  const std::string name = doc["name"] | "";
  if (name.empty()) return fail("Give it a name");
  if (!step_from(doc["step"], name, f, error)) return fail(error);
  hatch_plus::RoutinePlan plan{};
  if (!routine_from(doc["plan"], f, plan)) return fail("Check the routine steps and how each one ends");
  if (plan.wake_alarm || plan.wait_if_playing) return fail("Alarm options are for scheduled routines");
  const bool fresh = doc["i"].isNull();
  if (!fresh && !whole(doc["i"], 0, 9, n)) return fail("That one is not there any more", 404);
  int slot = -1;
  return edit_([&](ring::Stores &st) {
    const int r = ring::ring_size(st);
    if (!fresh && n >= r) return fail("That one is not there any more", 404);
    slot = fresh ? r : static_cast<int>(n);
    if (!fresh) {
      const Reply check = check_step_events_(st.favorites.favorites[slot], plan, doc["plan"]);
      if (check.status != 200) return check;
    }
    return of(ring::ring_put(st, slot, f));
  }, &plan, &slot);
}
Reply Api::op_ring_delete_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  if (!whole(doc["i"], 0, 9, n)) return fail("That one is not there any more", 404);
  return edit_([&](ring::Stores &st) { return of(ring::ring_remove(st, static_cast<int>(n))); });
}
Reply Api::op_ring_move_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  long to;
  if (!whole(doc["i"], 0, 9, n) || !whole(doc["to"], 0, 9, to)) return fail("That one is not there any more", 404);
  return edit_([&](ring::Stores &st) { return of(ring::ring_move(st, static_cast<int>(n), static_cast<int>(to))); });
}
Reply Api::op_sched_save_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  Favorite f{};
  const char *error = "";
  const std::string name = doc["name"] | "";
  if (name.empty()) return fail("Give it a name");
  if (!step_from(doc["step"], name, f, error)) return fail(error);
  hatch_plus::RoutinePlan plan{};
  if (!routine_from(doc["plan"], f, plan)) return fail("Check the routine steps and how each one ends");
  ring::When w;
  long h, m, days, minutes;
  if (!whole(doc["h"], 0, 23, h) || !whole(doc["m"], 0, 59, m)) return fail("That is not a time of day");
  if (!whole(doc["days"], 1, 127, days)) return fail("Pick at least one day");
  if (!whole(doc["minutes"], 0, hatch_plus::SCHEDULE_MAX_MINUTES, minutes)) return fail("A schedule lasts up to 24 hours");
  w.hour = static_cast<int>(h); w.minute = static_cast<int>(m); w.days = static_cast<int>(days); w.minutes = static_cast<int>(minutes);
  w.paused = !(doc["enabled"] | true);
  const bool fresh = doc["i"].isNull();
  if (!fresh && !whole(doc["i"], 0, hatch_plus::SCHEDULE_COUNT - 1, n)) return fail("That one is not there any more", 404);
  long a = 0, b = 0, c = 0;
  if ((!doc["fade_in"].isNull() && !whole(doc["fade_in"], 0, 60, a)) || (!doc["fade_out"].isNull() && !whole(doc["fade_out"], 0, 60, b)) ||
      (!doc["sound_in"].isNull() && !whole(doc["sound_in"], 0, 60, c)) || (!doc["once"].isNull() && !doc["once"].is<bool>()) ||
      (!doc["sunrise"].isNull() && !doc["sunrise"].is<bool>()))
    return fail("Check the slow light, the slow sound and \"only once\"");
  const bool once = doc["once"] | false, sunrise = doc["sunrise"] | false;
  int slot = -1;
  // The schedule is one record: its options are stored with it, in the same write. (The starts to leave out are
  // not part of a save: they stay while the days and the time do, see ring::schedule_put.)
  return edit_([&](ring::Stores &st) {
    int entry;
    if (!fresh && st.schedules.entries[n].used) {
      const int old_slot = st.schedules.entries[n].slot;
      if (!hatch_plus::valid_index(old_slot)) return fail("That one is not there any more", 404);
      const Reply check = check_step_events_(st.favorites.favorites[old_slot], plan, doc["plan"]);
      if (check.status != 200) return check;
    }
    const auto result = ring::schedule_put(st, fresh ? -1 : static_cast<int>(n), f, w, &entry);
    if (result == ring::Result::OK) {
      auto &e = st.schedules.entries[entry];
      slot = e.slot;
      e.fade_in = static_cast<uint8_t>(a);
      e.fade_out = static_cast<uint8_t>(b);
      e.sound_in = static_cast<uint8_t>(c);
      e.once = once ? 1 : 0;
      e.sunrise = sunrise ? 1 : 0;
    }
    return of(result);
  }, &plan, &slot);
}
Reply Api::op_sched_skip_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  long times;
  if (!whole(doc["i"], 0, hatch_plus::SCHEDULE_COUNT - 1, n) || !whole(doc["times"], 0, 60, times)) return fail("That one is not there any more", 404);
  return dev_.set_sched_skip(static_cast<int>(n), static_cast<int>(times)) ? ok() : fail("The Hatch could not save that", 500);
}
Reply Api::op_sched_on_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  if (!whole(doc["i"], 0, hatch_plus::SCHEDULE_COUNT - 1, n)) return fail("That one is not there any more", 404);
  const bool on = doc["on"] | true;
  return edit_([&](ring::Stores &st) {
    auto &e = st.schedules.entries[n];
    if (!e.used) return fail("That one is not there any more", 404);
    e.paused = !on;
    return ok();
  });
}
Reply Api::op_sched_delete_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  if (!whole(doc["i"], 0, hatch_plus::SCHEDULE_COUNT - 1, n)) return fail("That one is not there any more", 404);
  return edit_([&](ring::Stores &st) { return of(ring::schedule_remove(st, static_cast<int>(n))); });
}
// A recording coming in. The name is the one the phone gave the file; the card gets a clean one (and the reply
// says which), so nothing from outside ever names a place on the card.
Reply Api::upload_(const Request &req) {
  using namespace internal;
  if (req.upload == UploadStep::BEGIN) {
    const std::string error = dev_.recording_begin(query_value(req.query, "name"), req.upload_bytes);
    return error.empty() ? ok() : fail(error.c_str(), 409);
  }
  if (req.upload == UploadStep::FINISH) {
    std::string path;
    const std::string error = dev_.recording_finish(path);
    return error.empty() ? recording_reply_(path) : fail(error.c_str(), 500);
  }
  if (req.upload == UploadStep::GIVE_UP) {
    dev_.recording_abort();
    return ok();
  }
  return fail("Send the file itself");
}
Reply Api::recording_reply_(const std::string &path) {
  JsonDocument doc;
  doc["ok"] = true;
  doc["path"] = path;
  doc["uri"] = "hatch-library://" + path;
  return internal::json(doc);
}
// A recording's file name is its title, so another title is another address: neither is done to a recording
// that the touch ring or a schedule plays (it would go silent), nor to the one playing now.
Reply Api::op_recording_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  const std::string path = doc["path"] | "";
  if (path.empty() || path.size() > limits::RECORDING_NAME_MAX) return fail("That is not a recording");
  if (in_use_("hatch-library://" + path)) return fail("The touch ring or a schedule uses it. Take it out there first.", 409);
  if (ask.op == "rec_delete") {
    const std::string error = dev_.recording_delete(path);
    return error.empty() ? ok() : fail(error.c_str(), 409);
  }
  const std::string title = doc["name"] | "";
  if (title.size() > limits::RECORDING_NAME_MAX) return fail(limits::LABEL_TOO_LONG);
  std::string now;
  const std::string error = dev_.recording_rename(path, title, now);
  return error.empty() ? recording_reply_(now) : fail(error.c_str(), 409);
}
}  // namespace esphome::hatch_web
