// Travel mode's decisions (esphome/components/hatch_web/travel.h): the bottom button's hold, the page's five minutes,
// looking for the home network, and what is kept. Driven by tests/test_hatch_web.py.
#include "travel.h"
#include <cassert>
#include <cstdio>

using namespace esphome::hatch_web::travel;

// The bottom button held for `ms`, with the power button held along or not; what letting go gives.
static Acts hold(Travel &t, uint32_t &now, uint32_t ms, bool power = false) {
  assert(t.button(true, now).empty());
  if (power) t.power_button();
  now += ms;
  return t.button(false, now);
}
// The main loop for `ms`, a pass every 50 ms; everything it asked for.
static Acts run(Travel &t, uint32_t &now, uint32_t ms, bool external = false, bool home_known = true) {
  Acts all;
  for (uint32_t end = now + ms; static_cast<int32_t>(end - now) > 0; now += 50)
    for (auto a : t.tick(now, external, home_known)) all.push_back(a);
  return all;
}

int main() {
  {  // The hold: three to six seconds, let go; nothing with the power button.
    static_assert(classify(0, false) == Press::SHORT && classify(999, false) == Press::SHORT);
    static_assert(classify(1000, false) == Press::NOTHING && classify(2999, false) == Press::NOTHING);
    static_assert(classify(3000, false) == Press::HOLD && classify(6000, false) == Press::HOLD);
    static_assert(classify(6001, false) == Press::NOTHING && classify(60000, false) == Press::NOTHING);
    static_assert(classify(500, true) == Press::NOTHING && classify(4000, true) == Press::NOTHING);
    std::printf("hold timing: ok\n");
  }
  {  // On by the button: said and shown at once, kept, and the radio off a moment later. Off the same way.
    Travel t;
    uint32_t now = 100000;
    assert(t.begin(false, false, true, now).empty() && !t.on() && t.radio() == Radio::HOME);
    assert(run(t, now, QUIET_MS).empty());              // past the start's quiet time (its own test below)
    assert(hold(t, now, 500).empty());                 // a press does nothing at home
    assert(hold(t, now, 2000).empty() && !t.on());     // too short
    assert(hold(t, now, 7000).empty() && !t.on());     // held on and on
    assert(hold(t, now, 4000, true).empty() && !t.on());   // with the power button: that is starting over
    {  // A start-over hold given up: the power button is reported only from its second second on (and on external
       // power nothing is shown for it), and it is let go before the bottom button. Still not the travel hold.
      assert(t.button(true, now).empty());
      now += 1800;
      t.power_button();
      now += 1500;                                       // the power button let go here: nothing more is told
      now += 700;
      assert(t.button(false, now).empty() && !t.on());   // four seconds of the bottom button in all
      // The power button held and let go before the bottom button went down says nothing about the next hold.
      t.power_button();
      Acts alone = hold(t, now, 3200);
      assert(alone == (Acts{Act::SAVE, Act::SHOW_ON, Act::SAY_ON}) && t.on());
      assert(hold(t, now, 3200) == (Acts{Act::SAVE, Act::SHOW_OFF, Act::SAY_OFF}) && !t.on());
      run(t, now, 5000);
    }
    Acts on = hold(t, now, 3200);
    assert(on == (Acts{Act::SAVE, Act::SHOW_ON, Act::SAY_ON}) && t.on() && t.radio() == Radio::HOME);
    assert(t.tick(now + SETTLE_MS - 1, false, true).empty());
    assert(t.tick(now + SETTLE_MS, false, true) == Acts{Act::RADIO_OFF} && t.radio() == Radio::OFF);
    now += SETTLE_MS + 50;
    assert(run(t, now, 30 * 60 * 1000).empty());       // on battery: nothing more, however long
    Acts off = hold(t, now, 3000);
    assert(off == (Acts{Act::SAVE, Act::SHOW_OFF, Act::SAY_OFF}) && !t.on());
    assert(run(t, now, 5000) == Acts{Act::RADIO_ON} && t.radio() == Radio::HOME);
    // The button still down when the hold has been taken cannot switch again: nothing happens until it is let go.
    Travel u;
    u.begin(false, false, true, now);
    assert(run(u, now, QUIET_MS).empty());
    assert(u.button(true, now).empty() && u.button(true, now + 100).empty());
    assert(run(u, now, 20000).empty() && !u.on() && u.button(false, now).empty());
    // On and off again inside the moment the radio waits: it never went off.
    assert(!hold(u, now, 3000).empty() && u.on());
    assert(u.set(false, By::REQUEST, now) == (Acts{Act::SAVE, Act::SHOW_OFF, Act::SAY_OFF}));
    assert(run(u, now, 5000).empty() && u.radio() == Radio::HOME);
    std::printf("on and off: ok\n");
  }
  {  // A Hatch Rest has no travel mode: no hold, no request, and one kept by mistake is taken off again.
    Travel t;
    uint32_t now = 5000;
    assert(t.begin(false, false, false, now).empty() && !t.capable());
    assert(hold(t, now, 3500).empty() && hold(t, now, 300).empty() && !t.on());
    assert(t.set(true, By::REQUEST, now).empty() && !t.on());
    assert(run(t, now, 300000, true).empty());
    Travel kept;
    assert(kept.begin(true, true, false, now) == (Acts{Act::SAVE, Act::RADIO_ON}) && !kept.on() && kept.radio() == Radio::HOME);
    std::printf("rest: ok\n");
  }
  {  // Kept through a restart: on at the start, the clock says so, the radio stays off.
    Travel t;
    uint32_t now = 800;
    assert(t.begin(true, false, true, now) == Acts{Act::SHOW_ON} && t.on() && !t.armed() && t.radio() == Radio::OFF);
    assert(run(t, now, 600000).empty());
    Travel armed;
    assert(armed.begin(true, true, true, now) == Acts{Act::SHOW_ON} && armed.armed());
    armed.forget();                                     // start over
    assert(!armed.on() && !armed.armed());
    std::printf("kept: ok\n");
  }
  {  // The page: one short press opens the Hatch's own network; five minutes after the last request it closes.
    Travel t;
    uint32_t now = 1000;
    t.begin(true, false, true, now);
    assert(t.page_left_ms(now) == 0);
    assert(hold(t, now, 200) == (Acts{Act::PAGE_OPEN, Act::SHOW_PAGE}) && t.radio() == Radio::PAGE);
    assert(t.page_left_ms(now) == PAGE_MS);
    assert(run(t, now, PAGE_MS - 1000).empty() && t.radio() == Radio::PAGE);
    assert(hold(t, now, 200) == Acts{Act::SHOW_PAGE});   // a press while it is open: five minutes again
    assert(run(t, now, PAGE_MS - 1000).empty());
    t.request(now);                                      // and so does every request of a phone on it
    assert(run(t, now, PAGE_MS - 1000).empty() && t.page_left_ms(now) > 0 && t.page_left_ms(now) <= 1000 - 200 + 200);
    assert(run(t, now, 2000) == Acts{Act::PAGE_CLOSE} && t.radio() == Radio::OFF && t.page_left_ms(now) == 0);
    t.request(now);                                      // a request when it is shut opens nothing
    assert(run(t, now, 60000).empty() && t.radio() == Radio::OFF);
    // Off from the page while its network is open: answered first, then the Wi-Fi comes back.
    assert(hold(t, now, 200) == (Acts{Act::PAGE_OPEN, Act::SHOW_PAGE}));
    assert(t.set(false, By::REQUEST, now) == (Acts{Act::SAVE, Act::SHOW_OFF, Act::SAY_OFF}));
    assert(t.tick(now + 100, true, true).empty());
    now += SETTLE_MS;
    assert(t.tick(now, true, true) == Acts{Act::RADIO_ON} && t.radio() == Radio::HOME && !t.on());
    // A press right after switching on, before the radio has gone off, is left alone.
    assert(t.set(true, By::REQUEST, now) == (Acts{Act::SAVE, Act::SHOW_ON, Act::SAY_ON}));
    assert(hold(t, now, 200).empty());
    std::printf("page: ok\n");
  }
  {  // Looking for home: only on external power, only with a home network kept, ten seconds after the power comes
     // and every two minutes after; never while the page's network is open.
    Travel t;
    uint32_t now = 1000;
    t.begin(true, false, true, now);
    assert(run(t, now, 20 * 60 * 1000, false).empty());            // battery
    assert(run(t, now, 20 * 60 * 1000, true, false).empty());      // no home network kept
    assert(run(t, now, 1000, false).empty());
    const uint32_t plugged = now;
    Acts first = run(t, now, LOOK_FIRST_MS + 100, true);
    assert(first == Acts{Act::LOOK} && now - plugged >= LOOK_FIRST_MS);
    assert(t.looked(false, now).empty());                          // 1 of 3
    assert(run(t, now, LOOK_EVERY_MS - 1000, true).empty());
    assert(run(t, now, 2000, true) == Acts{Act::LOOK});
    // Seen before it was ever away: it was switched on at home, and stays in travel mode.
    assert(t.looked(true, now).empty() && t.on() && !t.armed());
    for (int i = 0; i < ARM_MISSES; i++) {
      assert(!t.armed());
      assert(run(t, now, LOOK_EVERY_MS + 100, true) == Acts{Act::LOOK});
      const Acts got = t.looked(false, now);
      assert(got == (i == ARM_MISSES - 1 ? Acts{Act::SAVE} : Acts{}));
    }
    assert(t.armed());
    // The page open: no looking; afterwards the two minutes start again.
    assert(hold(t, now, 300) == (Acts{Act::PAGE_OPEN, Act::SHOW_PAGE}));
    Acts while_open = run(t, now, PAGE_MS + 100, true);
    assert(while_open == Acts{Act::PAGE_CLOSE});
    assert(run(t, now, LOOK_EVERY_MS - 1000, true).empty());
    assert(run(t, now, 2000, true) == Acts{Act::LOOK});
    assert(t.looked(false, now).empty());                          // still away
    // Unplugged: nothing. Plugged in again: ten seconds, then a look; home is there: travel mode ends, unspoken.
    assert(run(t, now, 10 * 60 * 1000, false).empty());
    assert(run(t, now, LOOK_FIRST_MS + 100, true) == Acts{Act::LOOK});
    assert(t.looked(true, now) == (Acts{Act::SAVE, Act::SHOW_OFF, Act::RADIO_ON}) && !t.on() && !t.armed() && t.radio() == Radio::HOME);
    assert(run(t, now, 10 * 60 * 1000, true).empty());
    // Switched on again: not armed any more.
    assert(t.set(true, By::REQUEST, now).size() == 3 && !t.armed());
    assert(run(t, now, SETTLE_MS + 100, true) == Acts{Act::RADIO_OFF});
    assert(run(t, now, LOOK_FIRST_MS + 100, true) == Acts{Act::LOOK});
    assert(t.looked(true, now).empty() && t.on());
    std::printf("looking for home: ok\n");
  }
  {  // The start's quiet time: the original firmware's pairing hold (the way this firmware was installed) does
     // nothing for QUIET_MS after any start, whatever was kept; a hold begun in it is nothing even let go after it.
     // The page and Home Assistant still switch at once, and a short press still opens the page when travel mode is on.
    Travel t;
    uint32_t now = 700;
    assert(t.begin(false, false, true, now).empty());
    for (uint32_t ms : {3000u, 4500u, 6000u}) assert(hold(t, now, ms).empty() && !t.on());
    assert(run(t, now, 60000).empty() && !t.on() && t.radio() == Radio::HOME);   // no change follows later either
    now = 700 + QUIET_MS - 2000;
    assert(t.button(true, now).empty());
    now += 4000;                                         // let go 2 s after the quiet time
    assert(t.button(false, now).empty() && !t.on());
    assert(hold(t, now, 3500) == (Acts{Act::SAVE, Act::SHOW_ON, Act::SAY_ON}) && t.on());   // begun after it: taken
    // Kept on through a restart: the hold does not switch it off in the quiet time; a press opens the page; the
    // page or Home Assistant switch it off.
    Travel k;
    now = 1200;
    assert(k.begin(true, true, true, now) == Acts{Act::SHOW_ON});
    assert(hold(k, now, 3200).empty() && k.on() && k.armed() && k.radio() == Radio::OFF);
    assert(hold(k, now, 300) == (Acts{Act::PAGE_OPEN, Act::SHOW_PAGE}));
    assert(k.set(false, By::REQUEST, now) == (Acts{Act::SAVE, Act::SHOW_OFF, Act::SAY_OFF}) && !k.on());
    Travel r;
    now = 50;
    r.begin(false, false, true, now);
    assert(r.set(true, By::REQUEST, now) == (Acts{Act::SAVE, Act::SHOW_ON, Act::SAY_ON}));
    // Once over it stays over: a start counted from just before the millisecond count wraps.
    Travel w;
    now = 0xFFFFFFF0u;
    w.begin(false, false, true, now);
    assert(run(w, now, QUIET_MS + 100).empty());
    now = 0xFFFFFFF0u + 1000;                             // the count back near the start's own value
    assert(hold(w, now, 3000) == (Acts{Act::SAVE, Act::SHOW_ON, Act::SAY_ON}));
    std::printf("quiet after a start: ok\n");
  }
  {  // The clock that counts milliseconds wraps after 49 days: the page's five minutes and the hold do not mind.
    Travel t;
    uint32_t now = 0xFFFFFF00u;
    t.begin(true, false, true, now);
    assert(hold(t, now, 400) == (Acts{Act::PAGE_OPEN, Act::SHOW_PAGE}));
    assert(run(t, now, PAGE_MS - 500).empty());
    assert(run(t, now, 1000) == Acts{Act::PAGE_CLOSE});
    now = 0xFFFFF000u;
    assert(hold(t, now, 5000) == (Acts{Act::SAVE, Act::SHOW_OFF, Act::SAY_OFF}));
    std::printf("wrap: ok\n");
  }
  std::printf("travel ok\n");
  return 0;
}
