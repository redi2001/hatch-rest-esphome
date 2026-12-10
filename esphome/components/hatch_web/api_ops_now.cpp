// The Hatch's page, its requests about what is on now: the light, the sound, the clock, the lock, the timer
// (web_api.h; who may make them: find_op_() in api.cpp).
#include "web_api.h"

namespace esphome::hatch_web {
Reply Api::op_light_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  LightWant w;
  if (!doc["on"].isNull()) { w.has_on = true; w.on = doc["on"] | false; }
  if (!doc["rgbw"].isNull()) {
    if (!color(doc["rgbw"], w.rgbw) || (w.rgbw[0] | w.rgbw[1] | w.rgbw[2] | w.rgbw[3]) == 0) return fail("That is not a colour");
    w.has_color = true;
  }
  if (!doc["b"].isNull()) {
    if (!whole(doc["b"], 1, 100, n)) return fail("The brightness is 1 to 100");
    w.has_brightness = true;
    w.brightness = n / 100.0f;
  }
  if (!effect_from(doc["effect"], doc["rainbow"], w.has_effect, w.effect)) return fail("That is not a light effect");
  dev_.set_light(w);
  return ok();
}
Reply Api::op_sound_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  const std::string uri = doc["uri"] | "";
  float volume = dev_.sound().volume;
  if (!doc["vol"].isNull()) {
    if (!whole(doc["vol"], 0, 100, n)) return fail("The volume is 0 to 100");
    volume = n / 100.0f;
  }
  if (!dev_.play_sound(uri, volume, doc["loop"] | true)) return fail("That sound cannot be played");
  return ok();
}
Reply Api::op_stop_(const Ask &) { dev_.stop_sound(); return internal::ok(); }
Reply Api::op_pause_(const Ask &) { dev_.pause(true); return internal::ok(); }
Reply Api::op_resume_(const Ask &) { dev_.pause(false); return internal::ok(); }
Reply Api::op_vol_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  if (!whole(doc["v"], 0, 100, n)) return fail("The volume is 0 to 100");
  dev_.set_volume(n / 100.0f);
  return ok();
}
Reply Api::op_mute_(const Ask &ask) { dev_.set_muted(ask.doc["on"] | false); return internal::ok(); }
Reply Api::op_loop_(const Ask &ask) { dev_.set_loop(ask.doc["on"] | false); return internal::ok(); }
Reply Api::op_seek_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  const double pos = doc["pos"] | -1.0, dur = doc["dur"] | 0.0;
  if (!(pos >= 0) || pos > 86400 || !(dur >= 0) || dur > 86400) return fail("That is not a place in the track");
  return dev_.seek(static_cast<float>(pos), static_cast<float>(dur)) ? ok() : fail("This sound cannot be moved", 409);
}
Reply Api::op_off_(const Ask &) { dev_.all_off(); return internal::ok(); }
Reply Api::op_next_step_(const Ask &) { return dev_.next_routine_step() ? internal::ok() : internal::fail("There is no routine running", 409); }
Reply Api::op_snooze_(const Ask &) { return dev_.snooze_schedule() ? internal::ok() : internal::fail("There is no alarm to snooze", 409); }
Reply Api::op_timer_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  if (!whole(doc["minutes"], 0, 1440, n)) return fail("A timer is up to 24 hours");
  dev_.off_after(static_cast<uint32_t>(n));
  return ok();
}
Reply Api::op_play_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  const auto st = copy_stores_();
  if (!st) return fail("The Hatch is busy", 503);
  if (!whole(doc["i"], 0, ring::ring_size(*st) - 1, n) || !dev_.play_favorite(static_cast<int>(n)))
    return fail("That one is not there any more", 404);
  return ok();
}
Reply Api::op_play_sched_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  const auto st = copy_stores_();
  if (!st) return fail("The Hatch is busy", 503);
  if (!whole(doc["i"], 0, hatch_plus::SCHEDULE_COUNT - 1, n) || !st->schedules.entries[n].used ||
      !dev_.play_favorite(st->schedules.entries[n].slot)) return fail("That one is not there any more", 404);
  return ok();
}
Reply Api::op_lock_(const Ask &ask) { dev_.set_locked(ask.doc["on"] | false); return internal::ok(); }
Reply Api::op_clock_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long n;
  ClockWant w;
  if (!doc["show"].isNull()) { w.has_show = true; w.show = doc["show"] | false; }
  if (!doc["follow"].isNull()) { w.has_follow = true; w.follow = doc["follow"] | false; }
  if (!doc["b"].isNull()) {
    if (!whole(doc["b"], 1, 100, n)) return fail("The clock level is 1 to 100");
    w.has_brightness = true;
    w.brightness = n / 100.0f;
  }
  if (!doc["text"].isNull()) {
    if (!doc["text"].is<const char *>()) return fail("The text is not text");
    w.text = doc["text"].as<const char *>();
    if (w.text.size() > CLOCK_TEXT_MAX) return fail("The text is up to 128 characters");
    w.has_text = true;
  }
  dev_.set_clock(w);
  return ok();
}
Reply Api::op_night_(const Ask &) { return dev_.capture_night_light() ? internal::ok() : internal::fail("Turn the light on first, the way the button should have it", 409); }
}  // namespace esphome::hatch_web
