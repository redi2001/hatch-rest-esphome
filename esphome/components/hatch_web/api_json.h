#pragma once
// Reading a request and writing a reply: numbers and colours out of JSON, a step and its timing to and from JSON,
// the replies every request ends in. Used by the Api's parts (web_api.h) and nothing else.
#include "api_types.h"
#include "web_limits.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

namespace esphome::hatch_web {
namespace internal {
// What a request to change something must call its body: "application/json", alone or with a parameter after it.
// A page on some other site can make a browser send a body here without asking the Hatch first only under a few
// plain content types, and those can carry any parameter ("text/plain;x=application/json"), so the type is read
// from its start and not looked for anywhere in the line.
inline bool json_content_type(const std::string &value) {
  size_t at = 0;
  while (at < value.size() && (value[at] == ' ' || value[at] == '\t')) at++;
  static constexpr char WANT[] = "application/json";
  constexpr size_t N = sizeof(WANT) - 1;
  if (value.size() < at + N) return false;
  for (size_t i = 0; i < N; i++) {
    const char c = value[at + i];
    if ((c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c) != WANT[i]) return false;
  }
  at += N;
  while (at < value.size() && (value[at] == ' ' || value[at] == '\t')) at++;
  return at == value.size() || value[at] == ';';
}
inline void write_local_rule(JsonObject out, const hatch_plus::LocalRule &rule) {
  out["mode"] = static_cast<int>(rule.mode);
  out["days"] = rule.days;
  out["start"] = rule.start;
  out["end"] = rule.end;
}
inline int pct(float unit) { return static_cast<int>(std::lround((unit < 0 ? 0 : unit > 1 ? 1 : unit) * 100.0f)); }
inline bool whole(JsonVariantConst v, long low, long high, long &out) {
  if (!v.is<long>() && !v.is<double>()) return false;
  const double d = v.as<double>();
  if (!std::isfinite(d) || d < low || d > high) return false;
  out = std::lround(d);
  return true;
}
inline bool color(JsonVariantConst v, uint8_t rgbw[4]) {
  JsonArrayConst a = v.as<JsonArrayConst>();
  if (a.isNull() || a.size() != 4) return false;
  for (int i = 0; i < 4; i++) {
    long c;
    if (!whole(a[i], 0, 255, c)) return false;
    rgbw[i] = static_cast<uint8_t>(c);
  }
  return true;
}
// A value of a query string ("dir=/Sleep_Sounds&offset=64"), percent-decoded.
inline std::string query_value(const std::string &query, const char *key) {
  const std::string want = std::string(key) + "=";
  size_t at = 0;
  while (at <= query.size()) {
    size_t end = query.find('&', at);
    if (end == std::string::npos) end = query.size();
    if (query.compare(at, want.size(), want) == 0) {
      std::string out;
      for (size_t i = at + want.size(); i < end; i++) {
        const char c = query[i];
        const auto hex = [](char h) { return h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : -1; };
        if (c == '%' && i + 2 < end && hex(query[i + 1]) >= 0 && hex(query[i + 2]) >= 0) {
          out += static_cast<char>(hex(query[i + 1]) * 16 + hex(query[i + 2]));
          i += 2;
        } else {
          out += c == '+' ? ' ' : c;
        }
      }
      return out;
    }
    at = end + 1;
  }
  return "";
}
inline void step_json(JsonObject o, const Favorite &f) {
  const FavoriteSpec s = hatch_plus::spec_of_favorite(f);
  o["name"] = s.name;
  o["on"] = s.light_on;
  auto c = o["rgbw"].to<JsonArray>();
  for (int i = 0; i < 4; i++) c.add(s.rgbw[i]);
  o["b"] = pct(s.brightness);
  o["rainbow"] = s.rainbow;
  o["effect"] = hatch_plus::LIGHT_EFFECT_KEYS[s.effect < hatch_plus::LIGHT_EFFECT_COUNT ? s.effect : 0];
  o["uri"] = s.uri;
  o["vol"] = pct(s.volume);
  o["clock"] = pct(s.clock);
  o["loop"] = s.repeat;
}
// The step of a request, as a favourite. `error` says what is wrong with it.
inline bool step_from(JsonVariantConst v, const std::string &name, Favorite &f, const char *&error) {
  JsonObjectConst o = v.as<JsonObjectConst>();
  if (o.isNull()) { error = "What should it play?"; return false; }
  FavoriteSpec s;
  long n;
  s.light_on = o["on"] | false;
  bool effect_given = false;
  if (!effect_from(o["effect"], o["rainbow"], effect_given, s.effect)) { error = "That is not a light effect"; return false; }
  s.rainbow = s.effect == hatch_plus::EFFECT_RAINBOW;
  s.repeat = o["loop"] | true;
  // The colour and the brightness are the step's own whether its light is on or not: a step saved with the light
  // off gives them back, so an editor that turns the light on starts from them. Only a lit step must have them;
  // an unlit one that sends none, or ones that could not be a light, keeps the plain ones.
  uint8_t rgbw[4];
  const bool has_color = color(o["rgbw"], rgbw);
  if (s.light_on && !has_color) { error = "That light has no color"; return false; }
  if (has_color && (s.light_on || rgbw[0] || rgbw[1] || rgbw[2] || rgbw[3])) std::memcpy(s.rgbw, rgbw, sizeof(rgbw));
  if (whole(o["b"], 1, 100, n)) {
    s.brightness = n / 100.0f;
  } else if (s.light_on) {
    error = "The brightness is 1 to 100";
    return false;
  }
  if (!whole(o["vol"], 0, 100, n)) { error = "The volume is 0 to 100"; return false; }
  s.volume = n / 100.0f;
  if (!o["clock"].isNull()) {
    if (!whole(o["clock"], 0, 100, n)) { error = "The clock level is 0 to 100"; return false; }
    s.clock = n / 100.0f;
  }
  s.uri = o["uri"] | "";
  s.name = name;
  if (!s.light_on && s.uri.empty()) { error = "Choose a light, a sound, or both"; return false; }
  if (name.size() > limits::LABEL_MAX) { error = limits::LABEL_TOO_LONG; return false; }
  if (!hatch_plus::favorite_from_spec(s, f)) { error = "That sound or light cannot be saved"; return false; }
  return true;
}
// `event`: the name of the event the step sends to Home Assistant as it begins; left out where it has none.
inline void timing_json(JsonObject o, const hatch_plus::StepTiming &timing, const char *event = nullptr) {
  o["end"] = static_cast<int>(timing.end);
  o["seconds"] = timing.seconds;
  o["tap"] = static_cast<int>(timing.tap);
  o["fade_seconds"] = timing.light_fade_seconds;
  if (event != nullptr && event[0]) o["event"] = event;
}
// A step's "event" in its timing: the name of its event, kept as sent; absent, null or "" for none.
inline bool step_event_from(JsonVariantConst timing, hatch_plus::RoutinePlan &plan, int step) {
  const auto event = timing["event"];
  if (event.isNull()) return hatch_plus::set_step_event(plan, step, nullptr);
  return event.is<const char *>() && hatch_plus::set_step_event(plan, step, event.as<const char *>());
}
inline bool timing_from(JsonVariantConst input, hatch_plus::StepTiming &timing) {
  long end, seconds;
  if (!whole(input["end"], 0, 2, end) ||
      !whole(input["seconds"], 0, hatch_plus::ROUTINE_MAX_SECONDS, seconds)) return false;
  timing.end = static_cast<hatch_plus::StepEnd>(end);
  timing.seconds = static_cast<uint32_t>(seconds);
  long tap = 0, fade = 1;
  if ((!input["tap"].isNull() && !whole(input["tap"], 0, 3, tap)) ||
      (!input["fade_seconds"].isNull() && !whole(input["fade_seconds"], 0, 600, fade))) return false;
  timing.tap = static_cast<hatch_plus::StepTap>(tap);
  timing.light_fade_seconds = static_cast<uint16_t>(fade);
  return true;
}
inline bool routine_from(JsonVariantConst in, const Favorite &first, hatch_plus::RoutinePlan &plan) {
  if (in.isNull()) return true;  // A single, open-ended step from an older client.
  const auto extra = in["extra"].as<JsonArrayConst>();
  if (extra.isNull() || extra.size() >= hatch_plus::ROUTINE_STEPS ||
      !in["child_lock"].is<bool>() || !timing_from(in["timing"], plan.first) || !step_event_from(in["timing"], plan, 0))
    return false;
  plan.child_lock = in["child_lock"].as<bool>();
  if (!in["wake_alarm"].isNull() || !in["wait_if_playing"].isNull() || !in["snooze_minutes"].isNull()) {
    long minutes;
    if (!in["wake_alarm"].is<bool>() || !in["wait_if_playing"].is<bool>() ||
        !whole(in["snooze_minutes"], 0, 60, minutes)) return false;
    plan.wake_alarm = in["wake_alarm"].as<bool>();
    plan.wait_if_playing = in["wait_if_playing"].as<bool>();
    plan.snooze_minutes = static_cast<uint8_t>(minutes);
  }
  for (auto entry : extra) {
    auto &step = plan.extra[plan.extra_count++];
    Favorite f{};
    const char *error = "";
    if (!step_from(entry, "", f, error) || !timing_from(entry["timing"], step.timing) ||
        !step_event_from(entry["timing"], plan, plan.extra_count)) return false;
    const auto s = hatch_plus::spec_of_favorite(f);
    std::memcpy(step.rgbw, s.rgbw, sizeof(step.rgbw));
    step.brightness = pct(s.brightness);
    step.volume = pct(s.volume);
    step.clock = pct(s.clock);
    step.light_on = s.light_on;
    step.rainbow = s.effect;
    step.repeat = s.repeat;
    std::memcpy(step.uri, f.uri, sizeof(step.uri));
  }
  // A snooze that was asked for is one a tap gives, whatever the steps' taps were sent as (the same rule as the
  // schedule_alarm action's: routine.h).
  hatch_plus::follow_snooze(plan);
  return hatch_plus::valid_routine_plan(plan, first);
}
inline Reply busy() { return Reply{503, R"({"ok":false,"error":"The Hatch is busy"})"}; }
inline Reply json(JsonDocument &doc, int status = 200) {
  // A partial document can look like a valid reply with missing settings or favorites.
  if (doc.overflowed()) return busy();
  Reply r;
  r.status = status;
  serializeJson(doc, r.body);
  return r;
}
// Large lists need one contiguous output buffer. Check the size before allocating it and
// keep 4 KiB spare for the server, as for the sound list during startup.
inline Reply list_json(JsonDocument &doc, uint32_t block) {
  if (doc.overflowed()) return busy();
  const size_t bytes = measureJson(doc);
  if (block < 4096 || bytes > block - 4096) return busy();
  Reply r;
  r.body.resize(bytes);
  if (serializeJson(doc, r.body.data(), bytes) != bytes) return busy();
  return r;
}
inline Reply ok() { return Reply{200, "{\"ok\":true}"}; }
inline Reply fail(const char *why, int status = 400) {
  JsonDocument doc;
  doc["ok"] = false;
  doc["error"] = why;
  return json(doc, status);
}
// ArduinoJson can write to a sink. Count the whole list, but keep only the requested range and
// one byte of lookahead to see whether its last UTF-8 character continues into the next piece.
class PieceWriter {
 public:
  PieceWriter(long offset, size_t limit) : from_(offset < 0 ? SIZE_MAX : static_cast<size_t>(offset)), limit_(limit) {}
  size_t write(uint8_t c) {
    if (total++ >= from_ && limit_ && data.size() <= std::max<size_t>(4, limit_))
      data.push_back(static_cast<char>(c));
    return 1;
  }
  size_t write(const uint8_t *bytes, size_t count) {
    const size_t skip = total < from_ ? std::min(count, from_ - total) : 0;
    total += count;
    // Even a one-byte request takes at least one whole character, up to four bytes.
    const size_t max = std::max<size_t>(4, limit_);
    if (limit_ && data.size() <= max && count > skip) {
      const size_t n = std::min(count - skip, max - data.size());
      data.append(reinterpret_cast<const char *>(bytes + skip), n + (count - skip > n));
    }
    return count;
  }
  void finish() {
    if (data.size() <= limit_) return;
    size_t end = limit_;
    const auto inside = [&](size_t at) { return at < data.size() && (static_cast<uint8_t>(data[at]) & 0xC0) == 0x80; };
    while (end > 0 && inside(end)) --end;
    if (end == 0) {
      end = 1;
      while (inside(end)) ++end;
    }
    data.resize(end);
    if (from_ + end < total) next = static_cast<long>(from_ + end);
  }
  std::string data;
  size_t total{0};
  long next{-1};

 protected:
  size_t from_, limit_;
};
inline Reply of(ring::Result r) {
  switch (r) {
    case ring::Result::OK: return ok();
    case ring::Result::FULL: return fail("There is no room for another one", 409);
    case ring::Result::BAD_INDEX: return fail("That one is not there any more", 404);
    default: return fail("That cannot be saved");
  }
}
}  // namespace internal
}  // namespace esphome::hatch_web
