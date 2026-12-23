// The Hatch's page, its requests about the Hatch itself: the page's password, the Wi-Fi and the first set-up, its
// name, time and place, its own controls, the firmware's updates, travel mode, starting over
// (web_api.h; who may make them: find_op_() in api.cpp).
#include "web_api.h"

namespace esphome::hatch_web {
Reply Api::op_browser_password_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  if (!dev_.browser_password_enabled()) return fail("Browser sign-in is not enabled for this build", 403);
  const auto value = doc["password"].as<JsonString>();
  if (value.isNull() || !valid_browser_password(std::string_view(value.c_str(), value.size())))
    return fail(limits::PASSWORD_RULE);
  return dev_.set_browser_password(std::string(value.c_str(), value.size())) ? ok() :
      fail("The Hatch could not save that password", 500);
}
// The whole first set-up in one request (a new Hatch, on its own Wi-Fi): its name, the page's password and the
// home Wi-Fi are checked together and saved together, then the Hatch restarts onto the home Wi-Fi. One request,
// so a reply lost on the way cannot leave a Hatch half set up (2026-12-05: a lost reply left a password nobody had).
Reply Api::op_first_setup_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  // The page's password is asked for only where the build needs one (first_login); elsewhere it is optional.
  const auto value = doc["browser_password"].as<JsonString>();
  const bool with_password = !value.isNull() && value.size() != 0;
  // (A Hatch that has a home Wi-Fi gets another network here, never another page password.)
  if (with_password && access::owned(ask.where)) return refusal_(access::Gate::HOME_NETWORK, nullptr);
  if ((ask.where.first_login || with_password) && (value.isNull() || !valid_browser_password(std::string_view(value.c_str(), value.size()))))
    return fail(limits::PASSWORD_RULE_SETUP);
  const auto network = doc["ssid"].as<JsonString>(), key = doc["password"].as<JsonString>();
  if (network.isNull() || key.isNull()) return fail("Enter your Wi-Fi name and password");
  const std::string ssid(network.c_str(), network.size()), password(key.c_str(), key.size());
  if (const char *problem = access::wifi_problem(ssid, password)) return fail(problem);
  const std::string label = doc["label"] | "";
  if (label.size() > limits::LABEL_MAX) return fail(limits::LABEL_TOO_LONG);
  if (with_password && !dev_.set_browser_password(std::string(value.c_str(), value.size())))
    return fail("The Hatch could not save that password", 500);
  if (!label.empty()) dev_.set_label(label);
  if (!dev_.set_wifi(ssid, password)) return fail("The Hatch is already switching networks", 409);
  own_revision_++;
  return ok();
}
Reply Api::op_wifi_scan_(const Ask &) {
  using namespace internal;
  dev_.wifi_scan();
  return ok();
}
Reply Api::op_browser_password_clear_(const Ask &) {
  using namespace internal;
  return dev_.clear_browser_password() ? ok() : fail("This Hatch keeps its page password", 403);
}
Reply Api::op_wifi_setup_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  const auto network = doc["ssid"].as<JsonString>(), key = doc["password"].as<JsonString>();
  if (network.isNull() || key.isNull()) return fail("Enter your Wi-Fi name and password");
  const std::string ssid(network.c_str(), network.size()), password(key.c_str(), key.size());
  if (const char *problem = access::wifi_problem(ssid, password)) return fail(problem);
  return dev_.set_wifi(ssid, password) ? ok() : fail("The Hatch is already switching networks", 409);
}
// Only the local page after a physical double press. The setup network keeps its separate button gate.
Reply Api::op_wifi_change_(const Ask &ask) {
  using namespace internal;
  if (ask.where.home_assistant || !ask.where.has_wifi) return fail("Use the Hatch's page on your home Wi-Fi", 403);
  const auto ssid = ask.doc["ssid"].as<JsonString>(), key = ask.doc["password"].as<JsonString>();
  if (ssid.isNull() || key.isNull()) return fail("Enter your Wi-Fi name and password");
  const std::string name(ssid.c_str(), ssid.size()), password(key.c_str(), key.size());
  if (const char *problem = access::wifi_problem(name, password)) return fail(problem);
  if (!dev_.wifi_change_ready()) return fail("Press the two-arrows button underneath twice, then tap Connect within a minute.", 403);
  return dev_.change_wifi(name, password) ? ok() : fail("Wait for the Hatch to finish updating or reconnect to Wi-Fi.", 409);
}
Reply Api::op_label_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  const std::string text = doc["text"] | "";
  if (text.size() > limits::LABEL_MAX) return fail(limits::LABEL_TOO_LONG);
  if (!dev_.set_label(text)) return fail("The Hatch could not save that", 500);
  own_revision_++;
  return ok();
}
Reply Api::op_zone_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  Zone z;
  const std::string label = doc["label"] | "";
  if (label.empty() || label.size() >= sizeof(z.label)) return fail("That timezone has no name");
  std::memcpy(z.label, label.data(), label.size());
  long v;
  if (!whole(doc["std"], -14 * 3600, 12 * 3600, v)) return fail("That is not a timezone");
  z.std_s = z.dst_s = static_cast<int32_t>(v);
  JsonArrayConst start = doc["start"].as<JsonArrayConst>(), end = doc["end"].as<JsonArrayConst>();
  if (!start.isNull() || !end.isNull()) {
    if (start.size() != 4 || end.size() != 4 || !whole(doc["dst"], -15 * 3600, 12 * 3600, v)) return fail("That is not a timezone");
    z.dst_s = static_cast<int32_t>(v);
    for (int i = 0; i < 4; i++) {
      long a, b;
      if (!whole(start[i], -86400, 2 * 86400, a) || !whole(end[i], -86400, 2 * 86400, b)) return fail("That is not a timezone");
      z.start[i] = static_cast<int32_t>(a);
      z.end[i] = static_cast<int32_t>(b);
    }
  }
  z.set = true;
  if (!valid_zone(z)) return fail("That is not a timezone");
  // A choice is taken at any time. The phone's own, sent by the page by itself, is not taken where a Home Assistant
  // is connected: its timezone comes with its time.
  const bool by_browser = std::string(doc["by"] | "") == "browser";
  if (by_browser && dev_.home_assistant()) return fail("This Hatch takes its timezone from Home Assistant.", 409);
  if (!dev_.set_zone(z, by_browser)) return fail("The Hatch could not save that", 500);
  own_revision_++;
  return ok();
}
Reply Api::op_zone_auto_(const Ask &) {
  using namespace internal;
  if (!dev_.zone_automatic()) return fail("The Hatch could not save that", 500);
  own_revision_++;
  return ok();
}
Reply Api::op_set_time_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  if (!doc["epoch"].is<uint32_t>() || doc["epoch"].as<uint32_t>() < 1704067200u ||
      doc["epoch"].as<uint32_t>() >= 4102444800u)
    return fail("Check this phone's date and time");
  if (dev_.time().valid) return fail("The Hatch already has the time", 409);
  return dev_.set_time(doc["epoch"].as<uint32_t>()) ? ok() : fail("The Hatch could not set the time", 500);
}
Reply Api::op_local_controls_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  auto settings = dev_.local_settings();
  const auto parse_rule = [](JsonObjectConst in, hatch_plus::LocalRule &rule) {
    long mode, days, start, end;
    return whole(in["mode"], 0, 3, mode) && whole(in["days"], 1, 127, days) &&
           whole(in["start"], 0, 1439, start) && whole(in["end"], 0, 1439, end) &&
           hatch_plus::assign_local_rule(rule, mode, days, start, end);
  };
  if (!doc["clock_24h"].is<bool>() ||
      !parse_rule(doc["clock"].as<JsonObjectConst>(), settings.clock) ||
      !parse_rule(doc["child_lock"].as<JsonObjectConst>(), settings.lock) ||
      settings.lock.mode == hatch_plus::LocalMode::IDLE)
    return fail("Choose a valid schedule with at least one day and different start and end times");
  settings.clock_24h = doc["clock_24h"].as<bool>();
  return dev_.set_local_settings(settings) ? ok() : fail("The Hatch could not save those settings", 500);
}
Reply Api::op_alarms_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  if (!doc["on"].is<bool>()) return fail("Choose whether to enable wake-up alarms");
  auto settings = dev_.local_settings();
  settings.alarms_enabled = doc["on"].as<bool>();
  return dev_.set_local_settings(settings) ? ok() : fail("The Hatch could not save the alarm setting", 500);
}
Reply Api::op_spoken_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  if (dev_.spoken() < 0) return fail("This Hatch has no spoken messages", 403);
  if (!doc["on"].is<bool>()) return fail("Choose whether the Hatch speaks");
  dev_.set_spoken(doc["on"].as<bool>());
  return ok();
}
// What a button is set to: {"op":"button","name":"touch","act":false} and / or "tell":true. `act`: the button
// changes the Hatch; `tell`: its taps and holds are sent on. "volume" and "brightness" name both buttons of the pair.
Reply Api::op_button_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  uint32_t offered = 0;
  dev_.button_jobs(&offered);
  if (offered == 0) return fail("This Hatch has no choice for its buttons", 403);
  const bool act = doc["act"].is<bool>(), tell = doc["tell"].is<bool>();
  if (!doc["name"].is<const char *>() || (!act && !tell) || (!act && !doc["act"].isNull()) || (!tell && !doc["tell"].isNull()))
    return fail("Choose a button and what it does");
  const std::string name = doc["name"].as<const char *>();
  uint32_t buttons = 0;
  for (int i = 0; i < hatch_plus::BUTTON_JOB_COUNT; i++) {
    const std::string button = hatch_plus::BUTTON_JOB_NAMES[i];
    if (name == button || name + "_up" == button || name + "_down" == button) buttons |= 1u << i;
  }
  if ((buttons & offered) == 0) return fail("This Hatch has no such button");
  return dev_.set_button_jobs(buttons & offered, act ? doc["act"].as<bool>() : -1, tell ? doc["tell"].as<bool>() : -1)
             ? ok() : fail("The Hatch could not save that", 500);
}
Reply Api::op_loudest_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long v;
  if (!whole(doc["v"], 10, 100, v)) return fail("The loudest volume is 10 to 100");
  return dev_.set_loudest(static_cast<int>(v)) ? ok() : fail("The Hatch could not save that", 500);
}
Reply Api::op_light_depth_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  long v;
  if (!whole(doc["v"], 0, 100, v)) return fail("The strength is 0 to 100");
  return dev_.set_sound_depth(static_cast<int>(v)) ? ok() : fail("The Hatch could not save that", 500);
}
Reply Api::op_address_(const Ask &) { dev_.show_address(); return internal::ok(); }
Reply Api::op_restart_(const Ask &) { dev_.restart(); return internal::ok(); }
Reply Api::op_about_(const Ask &ask) { return about_(ask.where); }
Reply Api::op_update_check_(const Ask &) {
  using namespace internal;
  if (!dev_.update_now().supported) return fail("This Hatch has no updates of its own", 403);
  dev_.update_check();
  return ok();
}
Reply Api::op_update_address_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  if (!dev_.update_now().has_address) return fail("This Hatch's update address cannot be changed", 403);
  // The address must be given: an empty one is what puts the built-in address back, and a request that names the
  // field wrongly must not do that.
  if (!doc["url"].is<const char *>()) return fail("An address is needed");
  const std::string url = doc["url"].as<const char *>();
  if (!access::update_address_ok(url)) return fail("Not an https:// address");
  dev_.update_address(url);
  return ok();
}
Reply Api::op_update_auto_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  if (dev_.update_now().automatic < 0) return fail("This Hatch does not update by itself", 403);
  dev_.update_automatic(doc["on"] | false);
  return ok();
}
Reply Api::op_update_early_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  if (dev_.update_now().early < 0) return fail("This Hatch has one update channel", 403);
  dev_.update_early(doc["on"] | false);
  return ok();
}
Reply Api::op_update_install_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  const auto up = dev_.update_now();
  // Over a firmware still on trial nothing is installed: its update would overwrite the proven one it can go back to.
  if (up.trial) return fail("This version is still being checked", 409);
  // Going back to an older firmware is asked for in so many words, and only by Home Assistant's own connection or
  // a page signed in with a page password (access.h: may_install_older).
  const bool older = doc["older"] | false;
  if (older && !access::may_install_older(ask.where)) return fail("Set a page password to install an older version", 403);
  if (older && doc["version"].is<const char *>() && (!up.older || up.latest != doc["version"].as<const char *>()))
    return fail("The offered version changed", 409);
  if (up.older && !older) return fail("That version is older than the one running", 409);
  return dev_.update_install(older && up.older) ? ok() : fail("There is no newer firmware to install", 409);
}
Reply Api::op_travel_(const Ask &ask) {
  using namespace internal;
  JsonDocument &doc = ask.doc;
  if (!dev_.travel_now().supported) return fail("This Hatch has no travel mode", 403);
  if (!doc["on"].is<bool>()) return fail("Travel mode is on or off");
  return dev_.set_travel(doc["on"].as<bool>()) ? ok() : fail("The Hatch could not change that", 500);
}
Reply Api::op_start_over_(const Ask &) { return dev_.start_over_now() ? internal::ok() : internal::fail("This Hatch cannot start over from here", 403); }
}  // namespace esphome::hatch_web
