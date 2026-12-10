#pragma once
// Who may ask the Hatch's page for what, decided from plain facts. Nothing of the Hatch is touched here (tested on a
// host: tests/host/hatch_web/access_test.cpp).
//
// The Hatch can be reached two ways: over the home Wi-Fi, and over a network of its own (the set-up Wi-Fi, which a
// Hatch also opens when it cannot find its home Wi-Fi, and travel mode's page network). The network of its own has no
// password, so anyone near can join it. What that lets them do depends on the Hatch:
//
//   - A Hatch with no home Wi-Fi kept (new, or started over) is set up there: everything the set-up needs is open.
//   - A Hatch that has a home Wi-Fi shows what is on, and takes requests only inside a window that a press of its
//     bottom button opens (WINDOW_MS from the last request, never past WINDOW_MAX_MS from the press). Whoever
//     presses the button could as well unplug the Hatch; whoever only joins its network cannot change it.
//   - Its firmware's updates are never to be had over its own network, and a Hatch that has a home Wi-Fi does not
//     start over, change its page password or take files there either.
//   - A page password, where one is set, is asked for on both networks before any of this.
//   - Installing a firmware older than the one running is for someone the Hatch has reason to take for its owner,
//     and only at home: Home Assistant's own connection (the holder of its key), or a page that signed in with a
//     page password. A page nobody set a password for is anyone on the home network.
//   - This unit's update password (whoever holds it can put any firmware on the Hatch over the network) is told
//     to Home Assistant's own connection and to nobody else: never to the page, signed in or not. Anyone on the
//     home network can be the one who sets a page's first password, so a sign-in proves too little for this.
#include "web_limits.h"
#include <cstdint>
#include <string_view>

namespace esphome::hatch_web::access {

// What a request is marked with (web_api.h: Op; the table of requests is in api.cpp).
enum Flag : uint8_t {
  EARLY = 1,      // answered before the page's first password is chosen: the set-up screen's own requests
  AP_ONLY = 2,    // only over the Hatch's own network
  HOME_ONLY = 4,  // never over the Hatch's own network
  OWNER = 8,      // over the Hatch's own network only while the Hatch has no home Wi-Fi
};

struct Where {
  bool first_login{false};  // the build wants a page password chosen first, and none has been
  bool on_ap{false};        // the request came over the Hatch's own network
  bool has_wifi{true};      // a home Wi-Fi is kept on the Hatch
  bool window{false};       // the bottom button's window is open
  bool trusted{false};      // Home Assistant's own connection, or signed in with a page password
  bool home_assistant{false};  // Home Assistant's own connection: not a page at all
};
// A Hatch somebody has set up: what is on it is theirs.
constexpr bool owned(const Where &w) { return w.has_wifi && !w.first_login; }
// A request that Home Assistant makes over its own connection to the Hatch (the actions hatch_request and
// hatch_items). That connection is on the home network and whoever holds it already switches the Hatch's light and
// sound and can make it forget the page's password: it is taken as a signed-in page at home. What only the Hatch's
// own network may ask (AP_ONLY) stays refused.
constexpr Where from_home_assistant(bool has_wifi) { return Where{false, false, has_wifi, false, true, true}; }
// Whether a firmware older than the running one may be asked for.
constexpr bool owner_at_home(const Where &w) { return w.trusted && !w.on_ap; }
constexpr bool may_install_older(const Where &w) { return owner_at_home(w); }
// Whether this unit's update password is told: to no page, whatever it signed in with.
constexpr bool tells_update_password(const Where &w) { return w.home_assistant && w.trusted && !w.on_ap; }

enum class Gate : uint8_t { OPEN, PASSWORD_FIRST, JOIN_AP, HOME_NETWORK, PRESS_BUTTON };

constexpr Gate gate(uint8_t flags, const Where &w) {
  if (w.first_login && !(flags & EARLY)) return Gate::PASSWORD_FIRST;
  if ((flags & AP_ONLY) && !w.on_ap) return Gate::JOIN_AP;
  if (!w.on_ap) return Gate::OPEN;
  if (flags & HOME_ONLY) return Gate::HOME_NETWORK;
  if (!owned(w)) return Gate::OPEN;
  if (flags & OWNER) return Gate::HOME_NETWORK;
  return w.window ? Gate::OPEN : Gate::PRESS_BUTTON;
}

// The bottom button's window. Fed from the main loop only.
constexpr uint32_t WINDOW_MS = 5 * 60 * 1000, WINDOW_MAX_MS = 30 * 60 * 1000;
class Window {
 public:
  // The button was pressed.
  constexpr void open(uint32_t now) { open_ = true; opened_at_ = last_at_ = now; }
  constexpr void close() { open_ = false; }
  // A request came over the Hatch's own network: an open window stays open WINDOW_MS from here.
  constexpr void request(uint32_t now) { if (is_open(now)) last_at_ = now; }
  constexpr bool is_open(uint32_t now) const {
    return open_ && now - last_at_ < WINDOW_MS && now - opened_at_ < WINDOW_MAX_MS;
  }

 protected:
  bool open_{false};
  uint32_t opened_at_{0}, last_at_{0};
};

namespace detail {
constexpr char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
constexpr bool same(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); i++)
    if (lower(a[i]) != lower(b[i])) return false;
  return true;
}
constexpr bool digits(std::string_view s) {
  if (s.empty()) return false;
  for (const char c : s)
    if (c < '0' || c > '9') return false;
  return true;
}
// Four numbers of 0 to 255 with dots between, and nothing else.
constexpr bool ip4(std::string_view s) {
  int parts = 0;
  while (true) {
    const size_t dot = s.find('.');
    const std::string_view part = s.substr(0, dot);
    if (!digits(part) || part.size() > 3) return false;
    int value = 0;
    for (const char c : part) value = value * 10 + (c - '0');
    if (value > 255) return false;
    parts++;
    if (dot == std::string_view::npos) break;
    s.remove_prefix(dot + 1);
  }
  return parts == 4;
}
constexpr bool ip6(std::string_view s) {
  if (s.size() < 2 || s.find(':') == std::string_view::npos) return false;
  for (const char c : s) {
    const char l = lower(c);
    if (!((l >= '0' && l <= '9') || (l >= 'a' && l <= 'f') || l == ':' || l == '.')) return false;
  }
  return true;
}
}  // namespace detail

// Two names of one file on the card: its file system does not tell capitals from small letters.
constexpr bool same_file(std::string_view a, std::string_view b) { return detail::same(a, b); }

// Whether a request's Host line names the Hatch itself: its address in numbers, its own name, or that name with
// ".local" or with one of the endings a home router gives the names on its network (HOME_SUFFIXES). A page on some
// other site can point a name of its own at the Hatch's address and so become "the same site" to a browser; the
// browser then still sends that other name here, and such a request is refused.
// (No Host at all: not a browser, which always sends one.)
//
// Only these endings, never "the Hatch's name and anything after it": the name is no secret (it is the end of the
// unit's hardware address, and is announced on the network), and anyone can register a name that begins with it,
// under a domain of their own or as a domain itself. The endings below are not given out on the internet (reserved
// for private networks, or never delegated), so only a network's own name server can make such a name resolve.
constexpr std::string_view HOME_SUFFIXES[] = {".local", ".lan", ".home", ".internal", ".localdomain", ".home.arpa"};
constexpr bool host_allowed(std::string_view host, std::string_view name) {
  if (host.empty()) return true;
  if (host.front() == '[') {
    const size_t end = host.find(']');
    if (end == std::string_view::npos) return false;
    const std::string_view port = host.substr(end + 1);
    if (!port.empty() && (port.front() != ':' || !detail::digits(port.substr(1)))) return false;
    return detail::ip6(host.substr(1, end - 1));
  }
  if (const size_t colon = host.rfind(':'); colon != std::string_view::npos) {
    if (!detail::digits(host.substr(colon + 1))) return false;
    host = host.substr(0, colon);
  }
  if (!host.empty() && host.back() == '.') host.remove_suffix(1);
  if (detail::ip4(host)) return true;
  if (name.empty()) return false;
  if (detail::same(host, name)) return true;
  if (host.size() <= name.size() || !detail::same(host.substr(0, name.size()), name)) return false;
  for (const std::string_view suffix : HOME_SUFFIXES)
    if (detail::same(host.substr(name.size()), suffix)) return true;
  return false;
}

// Whether a browser's If-None-Match line names the page it already has (`tag` without its quotes).
constexpr bool etag_matches(std::string_view line, std::string_view tag) {
  while (!line.empty()) {
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t' || line.front() == ',')) line.remove_prefix(1);
    if (line.empty()) break;
    if (line.front() == '*') return true;
    if (line.substr(0, 2) == "W/") line.remove_prefix(2);
    if (line.empty() || line.front() != '"') return false;
    const size_t end = line.find('"', 1);
    if (end == std::string_view::npos) return false;
    if (line.substr(1, end - 1) == tag) return true;
    line.remove_prefix(end + 1);
  }
  return false;
}

// Which password a request is asked for, before anything is answered.
//   saved: one chosen on the page is kept.  first: the build has a first-login password (and wants one chosen).
//   built: the build has a password of its own.
enum class SignIn : uint8_t { NONE, SAVED, BUILT, SET_UP_NETWORK_FIRST };
constexpr SignIn sign_in(bool saved, bool first, bool built, bool on_ap) {
  if (saved) return SignIn::SAVED;
  // A new Hatch asks for no sign-in on its own set-up Wi-Fi (there is no password yet, and the first screen sets
  // one), and answers nowhere else until one is set.
  if (first) return on_ap ? SignIn::NONE : SignIn::SET_UP_NETWORK_FIRST;
  return built ? SignIn::BUILT : SignIn::NONE;
}

}  // namespace esphome::hatch_web::access
