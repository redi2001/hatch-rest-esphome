// Who may ask the Hatch's page for what (esphome/components/hatch_web/access.h): the two networks, the bottom
// button's window, the Host line, the page's tag, which password is asked for. Driven by tests/test_hatch_web.py.
#include "access.h"
#include <cassert>
#include <cstdio>

using namespace esphome::hatch_web::access;

// A window that was opened at `opened`, asked something at each of `asked`, looked at at `now`.
constexpr bool open_at(uint32_t opened, uint32_t asked, uint32_t now) {
  Window w;
  w.open(opened);
  w.request(asked);
  return w.is_open(now);
}

int main() {
  constexpr uint32_t MIN = 60000;
  // ---- the gate ----
  constexpr Where home{false, false, true, false}, fresh_ap{false, true, false, false}, owned_ap{false, true, true, false},
                  owned_open{false, true, true, true}, first_ap{true, true, true, false}, first_home{true, false, true, false};
  // An older firmware: for Home Assistant's own connection or a page signed in with a page password, at home;
  // never over the Hatch's own network, whoever asks there. THE UPDATE PASSWORD: for Home Assistant's own
  // connection alone; no page is told it, signed in or not (whoever is on the home network can be the one who
  // sets a page's first password).
  {
    constexpr Where anyone{false, false, true, false, false}, signed_in{false, false, true, false, true},
                    signed_in_ap{false, true, true, true, true}, anyone_ap{false, true, false, false, false};
    static_assert(!tells_update_password(anyone) && !may_install_older(anyone) && !tells_update_password(home));
    static_assert(!tells_update_password(signed_in) && may_install_older(signed_in));
    // Every page there can be: no combination of what a request is marked with is told it.
    for (int bits = 0; bits < 32; bits++) {
      const Where page{(bits & 1) != 0, (bits & 2) != 0, (bits & 4) != 0, (bits & 8) != 0, (bits & 16) != 0};
      assert(!tells_update_password(page));
    }
    static_assert(!tells_update_password(Where{false, true, true, true, true, true}));   // nor Home Assistant's mark over the Hatch's own network
    static_assert(!tells_update_password(signed_in_ap) && !may_install_older(signed_in_ap) && !tells_update_password(anyone_ap));
    static_assert(tells_update_password(from_home_assistant(true)) && tells_update_password(from_home_assistant(false)));
    static_assert(may_install_older(from_home_assistant(true)) && !from_home_assistant(true).on_ap);
  }
  // At home everything but what only the Hatch's own network takes.
  static_assert(gate(0, home) == Gate::OPEN && gate(HOME_ONLY, home) == Gate::OPEN && gate(OWNER, home) == Gate::OPEN);
  static_assert(gate(AP_ONLY, home) == Gate::JOIN_AP);
  // A Hatch nobody has set up: its own network is how it is set up. No button. Not its firmware's updates.
  static_assert(gate(0, fresh_ap) == Gate::OPEN && gate(AP_ONLY, fresh_ap) == Gate::OPEN && gate(OWNER, fresh_ap) == Gate::OPEN);
  static_assert(gate(HOME_ONLY, fresh_ap) == Gate::HOME_NETWORK);
  // A Hatch that has a home Wi-Fi: nothing without the button, and some things not even with it.
  static_assert(gate(0, owned_ap) == Gate::PRESS_BUTTON && gate(AP_ONLY, owned_ap) == Gate::PRESS_BUTTON);
  static_assert(gate(0, owned_open) == Gate::OPEN && gate(AP_ONLY, owned_open) == Gate::OPEN);
  static_assert(gate(OWNER, owned_ap) == Gate::HOME_NETWORK && gate(OWNER, owned_open) == Gate::HOME_NETWORK);
  static_assert(gate(HOME_ONLY, owned_ap) == Gate::HOME_NETWORK && gate(HOME_ONLY, owned_open) == Gate::HOME_NETWORK);
  // Before the page's first password is chosen: only the set-up screen's own requests, and those without a button
  // (such a build may have a network of its builder's inside it, so "has a home Wi-Fi" says nothing there).
  static_assert(gate(0, first_ap) == Gate::PASSWORD_FIRST && gate(0, first_home) == Gate::PASSWORD_FIRST);
  static_assert(gate(EARLY | AP_ONLY, first_ap) == Gate::OPEN && gate(EARLY | OWNER, first_ap) == Gate::OPEN);
  static_assert(gate(EARLY | AP_ONLY, first_home) == Gate::JOIN_AP);
  static_assert(owned(home) && !owned(fresh_ap) && !owned(first_ap));

  // ---- the button's window ----
  static_assert(!Window{}.is_open(0) && !Window{}.is_open(123456));
  static_assert(open_at(1000, 1000, 1000) && open_at(1000, 1000, 1000 + WINDOW_MS - 1) && !open_at(1000, 1000, 1000 + WINDOW_MS));
  // Each request keeps it open five minutes more...
  static_assert(open_at(0, 4 * MIN, 8 * MIN) && !open_at(0, 4 * MIN, 9 * MIN));
  // ...a request after it has shut does not open it again...
  static_assert(!open_at(0, 6 * MIN, 7 * MIN));
  {
    // ...and however much is asked, it shuts half an hour after the press: someone near cannot hold it open.
    Window w;
    w.open(5000);
    for (uint32_t t = 5000; t < 5000 + 40 * MIN; t += 20000) {
      w.request(t);
      assert(w.is_open(t) == (t - 5000 < WINDOW_MAX_MS));
    }
    w.open(50 * MIN);   // another press
    assert(w.is_open(50 * MIN + 1));
    w.close();
    assert(!w.is_open(50 * MIN + 2));
    // The clock's wrap (49 days) does not shut or open anything.
    Window late;
    late.open(0xFFFFFF00u);
    assert(late.is_open(0x00000100u) && !late.is_open(0x00000100u + WINDOW_MS));
  }

  // ---- the Host line ----
  constexpr std::string_view NAME = "hatch-a1b2c3";
  static_assert(host_allowed("192.168.1.50", NAME) && host_allowed("192.168.4.1", NAME) && host_allowed("192.168.4.1:80", NAME));
  static_assert(host_allowed("hatch-a1b2c3.local", NAME) && host_allowed("HATCH-A1B2C3.Local", NAME) && host_allowed("hatch-a1b2c3.local.", NAME));
  static_assert(host_allowed("hatch-a1b2c3", NAME) && host_allowed("hatch-a1b2c3:80", NAME) && host_allowed("hatch-a1b2c3.local:8080", NAME));
  static_assert(host_allowed("[fe80::1]", NAME) && host_allowed("[fe80::1]:80", NAME) && host_allowed("[::ffff:192.168.4.1]", NAME));
  static_assert(host_allowed("", NAME));   // not a browser
  // A name of someone else's that points here.
  static_assert(!host_allowed("evil.example", NAME) && !host_allowed("hatch-a1b2c3.evil.example", NAME) && !host_allowed("hatch-a1b2c3.local.evil.example", NAME));
  static_assert(!host_allowed("192.168.4.1.evil.example", NAME) && !host_allowed("192.168.4.evil", NAME) && !host_allowed("192.168.4", NAME));
  static_assert(!host_allowed("1.2.3.4.5", NAME) && !host_allowed("256.1.1.1", NAME) && !host_allowed("3232243359", NAME) && !host_allowed("0x7f.0.0.1", NAME));
  static_assert(!host_allowed("xhatch-a1b2c3.local", NAME) && !host_allowed("hatch-a1b2c3.localx", NAME));
  // The name a home router gives it: the Hatch's own name with an ending that exists only inside a private network.
  static_assert(host_allowed("hatch-a1b2c3.lan", NAME) && host_allowed("hatch-a1b2c3.home", NAME) && host_allowed("Hatch-A1B2C3.LAN:80", NAME));
  static_assert(host_allowed("hatch-a1b2c3.localdomain", NAME) && host_allowed("hatch-a1b2c3.internal", NAME) && host_allowed("hatch-a1b2c3.home.arpa.", NAME));
  // Never the name with anything else after it: such a name can be had on the internet by anyone who knows the
  // Hatch's name, and pointed at the Hatch's address.
  static_assert(!host_allowed("hatch-a1b2c3.com", NAME) && !host_allowed("hatch-a1b2c3.example", NAME) && !host_allowed("hatch-a1b2c3.lan.evil.example", NAME));
  static_assert(!host_allowed("hatch-a1b2c3.home.evil.example", NAME) && !host_allowed("hatch-a1b2c3.arpa", NAME) && !host_allowed("hatch-a1b2c3.lanx", NAME));
  static_assert(!host_allowed("hatch-a1b2c3lan", NAME) && !host_allowed("hatch-a1b2c3-lan", NAME) && !host_allowed("hatch-a1b2c3.", "hatch-a1b2c3.") && !host_allowed("other.lan", NAME));
  static_assert(!host_allowed(".lan", "") && !host_allowed("evil.lan", "") && !host_allowed("hatch-a1b2c3.lan:x", NAME));
  static_assert(!host_allowed("captive.apple.com", NAME) && !host_allowed("connectivitycheck.gstatic.com", NAME));
  static_assert(!host_allowed("[evil]", NAME) && !host_allowed("[fe80::1", NAME) && !host_allowed("[fe80::1]x", NAME) && !host_allowed("192.168.4.1:x", NAME));
  static_assert(!host_allowed(".local", "") && !host_allowed("evil.example", "") && host_allowed("10.0.0.7", ""));

  // ---- the page's tag ----
  static_assert(etag_matches("\"abc123\"", "abc123") && etag_matches("W/\"abc123\"", "abc123") && etag_matches("*", "abc123"));
  static_assert(etag_matches("\"old\", \"abc123\"", "abc123") && etag_matches(" \"old\" ,W/\"abc123\"", "abc123"));
  static_assert(!etag_matches("", "abc123") && !etag_matches("\"old\"", "abc123") && !etag_matches("abc123", "abc123") && !etag_matches("\"abc123", "abc123"));
  static_assert(!etag_matches("\"abc1234\"", "abc123") && !etag_matches("\"abc12\"", "abc123"));

  // ---- which password ----
  // One chosen on the page is asked for everywhere.
  static_assert(sign_in(true, false, false, false) == SignIn::SAVED && sign_in(true, true, false, true) == SignIn::SAVED && sign_in(true, false, true, true) == SignIn::SAVED);
  // A build that wants one chosen first: nothing anywhere but its own set-up Wi-Fi, and no sign-in there.
  static_assert(sign_in(false, true, false, false) == SignIn::SET_UP_NETWORK_FIRST && sign_in(false, true, false, true) == SignIn::NONE);
  // A build with a password of its own; a build whose page needs none until one is chosen.
  static_assert(sign_in(false, false, true, false) == SignIn::BUILT && sign_in(false, false, true, true) == SignIn::BUILT);
  static_assert(sign_in(false, false, false, false) == SignIn::NONE && sign_in(false, false, false, true) == SignIn::NONE);

  // ---- a network's name and password; an update address; two names of one file ----
  static_assert(wifi_problem("Home", "example-only") == nullptr && wifi_problem("Open network", "") == nullptr);
  static_assert(wifi_problem("", "example-only") != nullptr && wifi_problem("123456789012345678901234567890123", "example-only") != nullptr);
  static_assert(wifi_problem("Home", "short") != nullptr && wifi_problem(std::string_view("Ho\0me", 5), "example-only") != nullptr);
  static_assert(wifi_problem("Home", "1234567890123456789012345678901234567890123456789012345678901234") != nullptr);
  static_assert(update_address_ok("") && update_address_ok("https://example.org/manifest.json"));
  static_assert(!update_address_ok("http://example.org/manifest.json") && !update_address_ok("ftp://example.org/m") && !update_address_ok("https://"));
  static_assert(!update_address_ok("https://example.org/a b") && !update_address_ok("HTTPS://example.org/m") && !update_address_ok(" https://example.org/m"));
  static_assert(same_file("hatch-library:///Recordings/Good night.mp3", "hatch-library:///RECORDINGS/good Night.MP3"));
  static_assert(!same_file("/Recordings/a.mp3", "/Recordings/b.mp3") && !same_file("/Recordings/a.mp3", "/Recordings/a.mp"));
  // Home Assistant, over its own connection: a signed-in page at home, whether or not a home Wi-Fi is kept and
  // whether or not the page still wants its first password; never what only the Hatch's own network may ask.
  for (const bool has_wifi : {false, true}) {
    const Where ha = from_home_assistant(has_wifi);
    assert(!ha.first_login && !ha.on_ap && !ha.window && ha.has_wifi == has_wifi);
    assert(gate(0, ha) == Gate::OPEN && gate(HOME_ONLY, ha) == Gate::OPEN && gate(OWNER, ha) == Gate::OPEN && gate(EARLY | OWNER, ha) == Gate::OPEN);
    assert(gate(AP_ONLY, ha) == Gate::JOIN_AP && gate(EARLY | AP_ONLY, ha) == Gate::JOIN_AP);
  }
  std::printf("access ok\n");
  return 0;
}
