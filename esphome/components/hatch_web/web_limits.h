#pragma once
// How long and of what the things a person types may be: the page's password, a Wi-Fi's name and password, the
// names they give, an update address, a request. The one place for these numbers and for what is said when
// something does not fit; the page is told them (GET /api/about: "limits") and keeps no copy of its own.
// Plain functions, tested on a host (tests/host/hatch_web/access_test.cpp, api_test.cpp).
#include <cstddef>
#include <string_view>

namespace esphome::hatch_web {
namespace limits {
// The page's password: letters, digits and these marks (all of them go into a web address as they are).
inline constexpr size_t PASSWORD_MIN = 8, PASSWORD_MAX = 63;
inline constexpr std::string_view PASSWORD_MARKS = "._~-";
inline constexpr const char *PASSWORD_RULE = "Use 8 to 63 letters, numbers or . _ ~ -";
inline constexpr const char *PASSWORD_RULE_SETUP = "Use 8 to 63 letters, numbers or . _ ~ - for the page's password";
// A Wi-Fi network, as the radio takes it.
inline constexpr size_t WIFI_NAME_MAX = 32, WIFI_PASSWORD_MIN = 8, WIFI_PASSWORD_MAX = 63;
// The Hatch's own name, and the name of a touch-ring item or a schedule.
inline constexpr size_t LABEL_MAX = 32;
inline constexpr const char *LABEL_TOO_LONG = "That name is too long";
// A recording's place on the card, and the title it is given.
inline constexpr size_t RECORDING_NAME_MAX = 200;
inline constexpr size_t UPDATE_ADDRESS_MAX = 200;
// The body of a request to change something (POST /api/do).
inline constexpr size_t BODY_MAX = 4096;
}  // namespace limits

namespace internal {
inline bool valid_browser_password(std::string_view password) {
  if (password.size() < limits::PASSWORD_MIN || password.size() > limits::PASSWORD_MAX) return false;
  for (const char c : password) {
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
          limits::PASSWORD_MARKS.find(c) != std::string_view::npos)) return false;
  }
  return true;
}
}  // namespace internal

namespace access {
// A Wi-Fi network's name and password as a person may give them. nullptr when they will do, else what to say.
constexpr const char *wifi_problem(std::string_view ssid, std::string_view password) {
  if (ssid.empty() || ssid.size() > limits::WIFI_NAME_MAX || ssid.find('\0') != std::string_view::npos)
    return "The Wi-Fi name must be 1 to 32 characters";
  if ((!password.empty() && (password.size() < limits::WIFI_PASSWORD_MIN || password.size() > limits::WIFI_PASSWORD_MAX)) ||
      password.find('\0') != std::string_view::npos)
    return "A Wi-Fi password has 8 to 63 characters";
  return nullptr;
}

// An update address set by hand: nothing (the firmware's own), or a secure web address without spaces.
constexpr bool update_address_ok(std::string_view url) {
  if (url.empty()) return true;
  constexpr std::string_view secure = "https://";
  return url.size() > secure.size() && url.size() <= limits::UPDATE_ADDRESS_MAX && url.substr(0, secure.size()) == secure &&
         url.find(' ') == std::string_view::npos;
}
}  // namespace access
}  // namespace esphome::hatch_web
