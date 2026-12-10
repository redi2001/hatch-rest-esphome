// Whether an install may begin, and when the address a Hatch looks at may change
// (esphome/components/hatch_update/install_rules.h). Driven by tests/test_hatch_update.py.
#include "install_rules.h"
#include <cassert>
#include <cstdio>

using namespace esphome::hatch_update;

int main() {
  // ---- every install: the page, Home Assistant's entity, the Hatch at night ----
  // A newer version over a proven firmware.
  static_assert(may_install("2026.12.15", "2026.12.14", true, false) == Install::GO);
  static_assert(may_install("2026.12.14-rc10", "2026.12.14-rc9", true, false) == Install::GO);    // numbers as numbers
  // The same version: nothing to install, whoever asks and however.
  static_assert(may_install("2026.12.14", "2026.12.14", true, false) == Install::NOTHING);
  static_assert(may_install("2026.12.14", "2026.12.14", true, true) == Install::NOTHING);
  static_assert(may_install("", "2026.12.14", true, true) == Install::NOTHING);                   // nothing has been found
  static_assert(may_install("2026.12.7", "2026.12.07", true, false) == Install::NOTHING);         // the same numbers, written otherwise
  static_assert(may_install("2026.12.07", "2026.12.7", true, true) == Install::NOTHING && !is_older("2026.12.7", "2026.12.07"));
  // A pre-release is older than its release: the release is an update for a Hatch on the pre-release, never the other way.
  static_assert(may_install("2026.12.14", "2026.12.14-rc3", true, false) == Install::GO);
  static_assert(may_install("2026.12.14-rc3", "2026.12.14", true, false) == Install::OLDER && is_older("2026.12.14-rc3", "2026.12.14"));
  static_assert(may_install("2026.12.14-rc3", "2026.12.14", true, true) == Install::GO);
  // AN OLDER VERSION: a signed manifest stays signed for ever, so an old one put back at the address is refused...
  static_assert(may_install("2026.12.07", "2026.12.14", true, false) == Install::OLDER);
  static_assert(may_install("2026.12.14-rc9", "2026.12.14-rc10", true, false) == Install::OLDER);
  static_assert(may_install("2026.9.30", "2026.12.14", true, false) == Install::OLDER);
  // ...as is a name that is neither newer nor the same (a build of one's own, a test build)...
  static_assert(may_install("dev", "2026.12.14", true, false) == Install::GO);                    // letters sort after digits
  static_assert(may_install("2026.12.14", "dev", true, false) == Install::OLDER);
  static_assert(may_install("2026.12.014", "2026.12.14", true, false) == Install::NOTHING);       // (the same numbers)
  // ...unless a person chose to go back.
  static_assert(may_install("2026.12.07", "2026.12.14", true, true) == Install::GO);
  // OVER A FIRMWARE ON TRIAL nothing is installed, newer or older, chosen or not: it would overwrite the proven one.
  static_assert(may_install("2026.12.15", "2026.12.14", false, false) == Install::ON_TRIAL);
  static_assert(may_install("2026.12.15", "2026.12.14", false, true) == Install::ON_TRIAL);
  static_assert(may_install("2026.12.07", "2026.12.14", false, true) == Install::ON_TRIAL);
  // What the page shows as a way back.
  static_assert(is_older("2026.12.07", "2026.12.14") && !is_older("2026.12.15", "2026.12.14") && !is_older("2026.12.14", "2026.12.14") && !is_older("", "2026.12.14"));

  // ---- the address, while a look is running ----
  SourceAddress address;
  assert(address.set("https://a.example/manifest.json", "stable", false) && address.url() == "https://a.example/manifest.json" && address.channel() == "stable");
  assert(!address.set("https://a.example/manifest.json", "stable", false) && !address.waiting());           // nothing changed
  // A look is running: it goes on reading the very text it was given, and one address throughout.
  const char *reading = address.url().c_str();
  assert(!address.set("https://a.example/manifest-early.json", "early", true) && address.waiting());
  assert(address.url().c_str() == reading && address.url() == "https://a.example/manifest.json" && address.channel() == "stable");
  assert(!address.poll(true) && address.url().c_str() == reading);
  // Changed again before the look ended: the last one asked for counts.
  assert(!address.set("https://custom.example/m.json", "", true) && address.url().c_str() == reading);
  // The look has ended: the change is made, once.
  assert(address.poll(false) && address.url() == "https://custom.example/m.json" && address.channel().empty() && !address.waiting());
  assert(!address.poll(false));
  // Asked for and taken back while a look runs: nothing to do afterwards.
  assert(!address.set("https://a.example/manifest.json", "stable", true) && address.waiting());
  assert(!address.set("https://custom.example/m.json", "", true) && !address.waiting() && !address.poll(false));
  // A change asked for with no look running replaces one that was waiting.
  assert(!address.set("https://a.example/manifest.json", "stable", true) && address.waiting());
  assert(address.set("https://b.example/manifest.json", "early", false) && !address.waiting() && !address.poll(false));
  assert(address.url() == "https://b.example/manifest.json" && address.channel() == "early");
  // The channel alone changing is a change.
  assert(address.set("https://b.example/manifest.json", "stable", false) && address.channel() == "stable");
  // ---- the Hatch's own install in the night ----
  {
    using Step = NightInstall::Step;
    const uint32_t HALF = 30000;
    NightInstall night;
    uint32_t now = 0xFFFF0000u;                    // the millisecond clock wraps in this night
    // One look, then nothing until an update is shown and the second minute has come, then one install.
    assert(night.tick(100, 0, now, false, false) == Step::LOOK);
    assert(night.tick(100, 0, now += HALF, true, false) == Step::NOTHING);            // the look is running
    assert(night.tick(100, 1, now += HALF, false, true) == Step::NOTHING);            // before the second minute
    assert(night.tick(100, 2, now += HALF, false, false) == Step::NOTHING);           // nothing it may install
    assert(night.tick(100, 2, now += HALF, false, true) == Step::INSTALL);
    assert(night.tick(100, 3, now += HALF, true, true) == Step::NOTHING);             // it is running
    // It ended for another reason than the download (the manifest changed, it could not be fetched): not again tonight.
    night.install_ended(false, now);
    for (int i = 0; i < 100; i++) assert(night.tick(100, 4 + i / 2, now += HALF, false, true) == Step::NOTHING);
    assert(night.retries() == 0);
    // The next night: a download that does not match is looked at again ten minutes later and installed after
    // that look, three times, and then no more.
    assert(night.tick(101, 0, now += HALF, false, true) == Step::LOOK);
    assert(night.tick(101, 2, now += HALF, false, true) == Step::INSTALL);
    for (int retry = 1; retry <= 3; retry++) {
      night.install_ended(true, now);
      const uint32_t at = now;
      assert(night.retries() == retry);
      while (now + HALF - at < NightInstall::RETRY_MS) assert(night.tick(101, 5, now += HALF, false, true) == Step::NOTHING);
      assert(night.tick(101, 15, now += HALF, false, true) == Step::LOOK);
      assert(night.tick(101, 15, now += HALF, true, true) == Step::NOTHING);
      assert(night.tick(101, 15, now += HALF, false, true) == Step::INSTALL);
    }
    night.install_ended(true, now);
    for (int i = 0; i < 100; i++) assert(night.tick(101, 40, now += HALF, false, true) == Step::NOTHING);
    assert(night.retries() == 3);
    // After a look that shows nothing to install any more (the release was taken back) the retry ends there.
    assert(night.tick(102, 0, now += HALF, false, true) == Step::LOOK && night.tick(102, 2, now += HALF, false, true) == Step::INSTALL);
    night.install_ended(true, now);
    now += NightInstall::RETRY_MS;
    assert(night.tick(102, 13, now, false, true) == Step::LOOK);
    for (int i = 0; i < 10; i++) assert(night.tick(102, 14, now += HALF, false, false) == Step::NOTHING);
    // An install somebody else began (the page, Home Assistant) that did not match is theirs to try again.
    NightInstall other;
    assert(other.tick(7, 0, 0, false, true) == Step::LOOK);
    other.install_ended(true, 1000);
    assert(other.retries() == 0 && other.tick(7, 2, 30000, false, true) == Step::INSTALL);
  }
  std::printf("rules ok\n");
  return 0;
}
