// A look around for Wi-Fi networks that does not make the main loop wait (esphome/components/hatch_web/scan.h),
// alone and together with travel mode's looks for home (travel.h). Driven by tests/test_hatch_web.py.
#include "scan.h"
#include "travel.h"
#include <cassert>
#include <cstdio>

using namespace esphome::hatch_web;
using scan::Scan;
using scan::Step;

int main() {
  {  // Nothing wanted: nothing happens, whatever the radio says.
    Scan look;
    assert(look.idle() && look.tick(0, false) == Step::NOTHING && look.tick(100000, true) == Step::NOTHING);
    assert(look.started(true, 5) == Step::NOTHING && look.idle());
  }
  {  // Wanted from a moment on: asked for then, not before; running until the radio says it is over.
    Scan look;
    look.want(1000);
    assert(look.wanted() && look.tick(999, false) == Step::NOTHING && look.tick(1000, false) == Step::START);
    assert(look.tick(1001, false) == Step::START);                    // until it is answered
    assert(look.started(true, 1002) == Step::NOTHING && look.running());
    for (uint32_t now = 1002; now < 2400; now += 16) assert(look.tick(now, false) == Step::NOTHING);   // the loop goes round meanwhile
    assert(look.tick(2400, true) == Step::RESULT && look.idle());
    assert(look.tick(2401, true) == Step::NOTHING);                   // collected once
  }
  {  // The radio never says it is over: given up after the limit, not before.
    Scan look;
    look.want(0);
    assert(look.tick(0, false) == Step::START && look.started(true, 10) == Step::NOTHING);
    assert(look.tick(10 + scan::TIMEOUT_MS - 1, false) == Step::NOTHING);
    assert(look.tick(10 + scan::TIMEOUT_MS, false) == Step::GAVE_UP && look.idle());
  }
  {  // THE RADIO REFUSES (a network is being joined): asked again later, a set number of times, then given up.
    Scan look(3);
    look.want(100);
    assert(look.tick(100, false) == Step::START && look.started(false, 100) == Step::NOTHING && look.wanted());
    assert(look.tick(100 + scan::RETRY_MS - 1, false) == Step::NOTHING && look.tick(100 + scan::RETRY_MS, false) == Step::START);
    assert(look.started(false, 2100) == Step::NOTHING);
    assert(look.tick(2100 + scan::RETRY_MS, false) == Step::START && look.started(false, 4100) == Step::GAVE_UP && look.idle());
    // One that is taken on the second try runs as any other.
    Scan again(3);
    again.want(0);
    assert(again.tick(0, false) == Step::START && again.started(false, 0) == Step::NOTHING);
    assert(again.tick(scan::RETRY_MS, false) == Step::START && again.started(true, scan::RETRY_MS) == Step::NOTHING && again.running());
    assert(again.tick(scan::RETRY_MS + 900, true) == Step::RESULT);
    // With one try there is no second.
    Scan once;
    once.want(0);
    assert(once.tick(0, false) == Step::START && once.started(false, 0) == Step::GAVE_UP && once.idle());
  }
  {  // Asked for again while one runs: the one running is it. Cancelled: whatever comes of it is not wanted.
    Scan look;
    look.want(0);
    assert(look.tick(0, false) == Step::START && look.started(true, 0) == Step::NOTHING);
    look.want(500);
    assert(look.running() && look.tick(600, true) == Step::RESULT);
    look.want(700);
    assert(look.tick(700, false) == Step::START && look.started(true, 700) == Step::NOTHING);
    look.cancel();
    assert(look.idle() && look.tick(800, true) == Step::NOTHING);
    // Wanted, cancelled before it began.
    look.want(900);
    look.cancel();
    assert(look.tick(900, false) == Step::NOTHING);
  }
  {  // The count of milliseconds starting again does not lose a look.
    Scan look;
    look.want(4294967000u);
    assert(look.tick(4294966999u, false) == Step::NOTHING && look.tick(4294967000u, false) == Step::START);
    assert(look.started(true, 4294967200u) == Step::NOTHING && look.tick(100, false) == Step::NOTHING);
    assert(look.tick(4294967200u + scan::TIMEOUT_MS, false) == Step::GAVE_UP);
  }
  {  // ---- with travel mode: a look for home that takes a while ----
    using travel::Act;
    using travel::Travel;
    const auto has = [](const travel::Acts &acts, Act act) { for (auto a : acts) if (a == act) return true; return false; };
    Travel t;
    t.begin(true, true, true, 0);                        // on, armed, away
    Scan look;
    uint32_t now = 0;
    // On external power the first look is due after LOOK_FIRST_MS.
    travel::Acts acts;
    for (; now <= travel::LOOK_FIRST_MS + 100 && !has(acts, Act::LOOK); now += 16) acts = t.tick(now, true, true);
    assert(has(acts, Act::LOOK));
    look.want(now + 300);
    // While the look is on its way the loop goes round and travel mode asks for no second one.
    int looks = 0;
    for (uint32_t end = now + 1500; now < end; now += 16) {
      if (has(t.tick(now, true, true), Act::LOOK)) looks++;
      const Step step = look.tick(now, false);
      if (step == Step::START) look.started(true, now);
    }
    assert(looks == 0 && look.running());
    // Home is seen: travel mode ends by itself.
    assert(look.tick(now, true) == Step::RESULT);
    acts = t.looked(true, now);
    assert(!t.on() && has(acts, Act::RADIO_ON) && has(acts, Act::SAVE));

    // The page's own network is opened while a look is on its way: the look's answer changes nothing.
    Travel away;
    away.begin(true, true, true, 0);
    Scan second;
    second.want(100);
    assert(second.tick(100, false) == Step::START && second.started(true, 100) == Step::NOTHING);
    assert(has(away.open_page(200), Act::PAGE_OPEN) && away.radio() == travel::Radio::PAGE);
    second.cancel();                                       // (what the Hatch does when the radio is taken)
    assert(second.tick(900, true) == Step::NOTHING);
    assert(away.looked(true, 900).empty() && away.on() && away.radio() == travel::Radio::PAGE);   // and a late answer is ignored
    // A look that gives up counts as "not seen": an unarmed Hatch is armed after ARM_MISSES of them, no sooner.
    Travel fresh;
    fresh.begin(true, false, true, 0);
    for (uint8_t i = 0; i + 1 < travel::ARM_MISSES; i++) assert(fresh.looked(false, 1000u * i).empty() && !fresh.armed());
    assert(has(fresh.looked(false, 9000), Act::SAVE) && fresh.armed());
  }
  std::printf("scan ok\n");
  return 0;
}
