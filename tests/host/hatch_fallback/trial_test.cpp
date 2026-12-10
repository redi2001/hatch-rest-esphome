// A firmware on trial (esphome/components/hatch_fallback/trial.h): proven, left, or waiting while travel mode keeps
// the network off. Driven by tests/test_hatch_web.py.
#include "trial.h"
#include <cassert>
#include <cstdio>

using namespace esphome::hatch_fallback;

int main() {
  constexpr TrialLimits limits{};
  constexpr uint32_t MIN = 60000;
  // As before travel mode existed: proven after three minutes with the network, left after ten without.
  static_assert(judge(limits, 3 * MIN - 1, 0, false, true, true, true) == Verdict::WAIT);
  static_assert(judge(limits, 3 * MIN, 0, false, true, true, true) == Verdict::PROVEN);
  static_assert(judge(limits, 9 * MIN, 0, false, false, true, true) == Verdict::WAIT);
  static_assert(judge(limits, 10 * MIN, 0, false, false, true, true) == Verdict::GO_BACK);
  static_assert(judge(limits, 10 * MIN, 0, false, false, false, true) == Verdict::WAIT);      // nothing to go back to
  static_assert(judge(limits, 10 * MIN, 0, false, true, true, true) == Verdict::PROVEN);
  static_assert(judge(TrialLimits{3 * MIN, 10 * MIN, true}, 5 * MIN, 0, false, true, true, true) == Verdict::WAIT);
  static_assert(judge(TrialLimits{3 * MIN, 10 * MIN, true}, 10 * MIN, 0, false, true, true, true) == Verdict::GO_BACK);
  // Travel mode: neither, however long, and whatever the network side reads meanwhile.
  static_assert(judge(limits, 3 * MIN, 3 * MIN, true, true, true, true) == Verdict::WAIT);
  static_assert(judge(limits, 600 * MIN, 600 * MIN, true, false, true, true) == Verdict::WAIT);
  static_assert(judge(limits, 600 * MIN, 600 * MIN, true, true, true, true) == Verdict::WAIT);
  // Travel mode ends after ten hours: the trial goes on from there. Three minutes with the network prove it...
  static_assert(judge(limits, 600 * MIN + 1 * MIN, 600 * MIN, false, true, true, true) == Verdict::WAIT);
  static_assert(judge(limits, 600 * MIN + 3 * MIN, 600 * MIN, false, true, true, true) == Verdict::PROVEN);
  // ...and ten minutes without it send the Hatch back: it is not kept on an unproven firmware for good.
  static_assert(judge(limits, 600 * MIN + 9 * MIN, 600 * MIN, false, false, true, true) == Verdict::WAIT);
  static_assert(judge(limits, 600 * MIN + 10 * MIN, 600 * MIN, false, false, true, true) == Verdict::GO_BACK);
  // Switched to travel mode two minutes into a trial, back after an hour: one more minute is not yet enough...
  static_assert(judge(limits, 62 * MIN + 30000, 60 * MIN, false, true, true, true) == Verdict::WAIT);
  static_assert(judge(limits, 63 * MIN, 60 * MIN, false, true, true, true) == Verdict::PROVEN);
  static_assert(judge(limits, 5 * MIN, 9 * MIN, false, true, true, true) == Verdict::WAIT);   // (never more held than run)
  // Proven needs the start to have been reached as well: its page answered, Home Assistant connected, or its update
  // address answered. Each one alone is enough; none of them is not, however long the network is up.
  static_assert(reached(true, true, false, false) && reached(true, false, true, false) && reached(true, false, false, true));
  static_assert(reached(true, true, true, true) && !reached(true, false, false, false));
  // A Hatch that keeps no network (on its own set-up Wi-Fi, not set up yet) has nobody to reach it: as before.
  static_assert(reached(false, false, false, false) && reached(false, true, true, true));
  for (unsigned bits = 0; bits < 16; bits++) {
    const bool kept = bits & 1, page = bits & 2, api = bits & 4, updater = bits & 8;
    const bool r = reached(kept, page, api, updater);
    assert(r == (!kept || page || api || updater));
    // Every combination of network and reached at three minutes, with something to go back to.
    for (const bool network : {false, true}) {
      const Verdict at3 = judge(limits, 3 * MIN, 0, false, network, true, r);
      assert(at3 == (network && r ? Verdict::PROVEN : Verdict::WAIT));
      // Ten minutes: proven if both, otherwise left for the firmware before (the existing rule, unchanged).
      const Verdict at10 = judge(limits, 10 * MIN, 0, false, network, true, r);
      assert(at10 == (network && r ? Verdict::PROVEN : Verdict::GO_BACK));
      // Nothing to go back to: it waits on trial (its starts are still counted at each start).
      assert(judge(limits, 10 * MIN, 0, false, network, false, r) == (network && r ? Verdict::PROVEN : Verdict::WAIT));
      // Travel mode: waits whatever else is true.
      assert(judge(limits, 600 * MIN, 600 * MIN, true, network, true, r) == Verdict::WAIT);
    }
  }
  // Joined from the start and never reached: on trial at three minutes, still at nine, left at ten.
  static_assert(judge(limits, 3 * MIN, 0, false, true, true, false) == Verdict::WAIT);
  static_assert(judge(limits, 9 * MIN, 0, false, true, true, false) == Verdict::WAIT);
  static_assert(judge(limits, 10 * MIN, 0, false, true, true, false) == Verdict::GO_BACK);
  // Reached at eight minutes (someone opened its page): proven then, not left.
  static_assert(judge(limits, 8 * MIN, 0, false, true, true, true) == Verdict::PROVEN);
  // Reached in the first seconds, the network up at three minutes: proven at three, as the house's Hatches are.
  static_assert(judge(limits, 3 * MIN, 0, false, true, true, reached(true, false, true, false)) == Verdict::PROVEN);
  // Reached, but the network down at the three-minute look: waits until it is up again.
  static_assert(judge(limits, 3 * MIN, 0, false, false, true, true) == Verdict::WAIT);
  static_assert(judge(limits, 4 * MIN, 0, false, true, true, true) == Verdict::PROVEN);
  // A test build that never counts as proven stays so when reached.
  static_assert(judge(TrialLimits{3 * MIN, 10 * MIN, true}, 5 * MIN, 0, false, true, true, true) == Verdict::WAIT);
  // After travel mode the time held does not count, whether it was reached before or not.
  static_assert(judge(limits, 600 * MIN + 2 * MIN, 600 * MIN, false, true, true, true) == Verdict::WAIT);
  static_assert(judge(limits, 600 * MIN + 10 * MIN, 600 * MIN, false, true, true, false) == Verdict::GO_BACK);
  // A start in travel mode that lasts is not counted against the firmware; one that does not last is.
  static_assert(!start_forgiven(limits, 3 * MIN - 1, true) && start_forgiven(limits, 3 * MIN, true));
  static_assert(!start_forgiven(limits, 30 * MIN, false));

  // ---- at a start ----
  constexpr uint32_t A = 0x200000, B = 0x500000;
  constexpr auto same = [](const StartPlan &x, const StartPlan &y) {
    return x.proven == y.proven && x.keep_digest == y.keep_digest && x.forget_good == y.forget_good && x.reject_trial == y.reject_trial &&
           x.close_trial == y.close_trial && x.new_trial == y.new_trial && x.count == y.count;
  };
  // StartFacts: running, good, trial, tries, same_name, digest_read, digest_kept, digest_same.
  // StartPlan: proven, keep_digest, forget_good, reject_trial, close_trial, new_trial, count.
  // The proven firmware, started again: nothing to do.
  static_assert(same(at_start({A, A, 0, 0, false, true, true, true}), {true, false, false, false, false, false, false}));
  // A firmware just installed into the other slot: its trial begins; started again: one more start of the same trial.
  static_assert(same(at_start({B, A, 0, 0, false, true, true, false}), {false, false, false, false, false, true, true}));
  static_assert(same(at_start({B, A, B, 2, true, true, true, false}), {false, false, false, false, false, false, true}));
  // Another build into the slot of the one on trial: a trial of its own.
  static_assert(same(at_start({B, A, B, 2, false, true, true, false}), {false, false, false, false, false, true, true}));
  // The bootloader went back from the firmware on trial to the proven one: remembered as given up on.
  static_assert(same(at_start({A, A, B, 1, false, true, true, true}), {true, false, false, true, true, false, false}));
  // (The same build installed over itself and left: nothing to remember.)
  static_assert(same(at_start({A, A, B, 1, true, true, true, true}), {true, false, false, false, true, false, false}));
  // AN UPDATE INSTALLED WHILE ANOTHER WAS ON TRIAL lands in the proven slot. It is not the proven firmware: it is on
  // trial, the slot is no longer something to go back to, and the firmware it replaced on trial is not "given up on".
  static_assert(same(at_start({A, A, B, 1, false, true, true, false}), {false, false, true, false, false, true, true}));
  static_assert(same(at_start({A, A, 0, 0, false, true, true, false}), {false, false, true, false, false, true, true}));
  // A Hatch proven by a firmware from before digests were kept: its slot is believed once, and the digest kept.
  static_assert(same(at_start({A, A, 0, 0, false, true, false, false}), {true, true, false, false, false, false, false}));
  static_assert(same(at_start({A, A, B, 1, false, true, false, false}), {true, true, false, true, true, false, false}));
  // An image without a digest: decided by the slot alone.
  static_assert(same(at_start({A, A, 0, 0, false, false, true, false}), {true, false, false, false, false, false, false}));
  static_assert(same(at_start({A, A, 0, 0, false, false, false, false}), {true, false, false, false, false, false, false}));
  // The first firmware of ours on a Hatch (nothing proven yet): on trial, with nothing to go back to.
  static_assert(same(at_start({A, 0, 0, 0, false, true, false, false}), {false, false, false, false, false, true, true}));
  // The running slot is not known: nothing is tried.
  static_assert(same(at_start({0, A, B, 3, false, false, false, false}), {true, false, false, false, false, false, false}));

  // ---- which firmware is newer ----
  static_assert(newer("2026.12.08", "2026.12.07") && !newer("2026.12.07", "2026.12.08") && !newer("2026.12.07", "2026.12.07"));
  static_assert(newer("2026.12.05-rc10", "2026.12.05-rc9") && !newer("2026.12.05-rc9", "2026.12.05-rc10"));   // numbers as numbers
  static_assert(newer("2027.1.1", "2026.12.31") && newer("2026.12.10", "2026.12.9") && newer("2026.12.07.1", "2026.12.07"));
  static_assert(!newer("2026.12.07", "2026.12.07.1") && !newer("", "2026.12.07") && newer("2026.12.07", "") && !newer("", ""));
  static_assert(newer("2026.12.007", "2026.12.6") && !newer("2026.12.007", "2026.12.7"));   // (leading zeros: the same number)
  static_assert(newer("2026.12.05-rc2", "2026.12.05-b9") && newer("dev", "2026.12.07") && !newer("2026.12.07", "dev"));   // (a build without a date takes none by itself)
  // Dotted numbers are numbers: written otherwise, the same version (neither is the newer).
  static_assert(same_version("2026.12.7", "2026.12.07") && !newer("2026.12.7", "2026.12.07") && !newer("2026.12.07", "2026.12.7"));
  static_assert(compare_versions("2026.12.7", "2026.12.07") == 0 && compare_versions("2026.012.07", "2026.12.7") == 0 && same_version("", ""));
  static_assert(!same_version("2026.12.07", "2026.12.08") && !same_version("2026.12.07", "2026.12.07.0") && !same_version("2026.12.07", ""));
  // A PRE-RELEASE IS OLDER THAN ITS RELEASE: what follows the "-" comes before the same numbers without it...
  static_assert(newer("2026.12.08", "2026.12.08-rc1") && !newer("2026.12.08-rc1", "2026.12.08") && !same_version("2026.12.08", "2026.12.08-rc1"));
  static_assert(compare_versions("2026.12.08-rc1", "2026.12.08") < 0 && compare_versions("2026.12.8-rc1", "2026.12.08") < 0);
  // ...and is still newer than the release before, and older than the one after.
  static_assert(newer("2026.12.08-rc1", "2026.12.07") && newer("2026.12.09", "2026.12.08-rc1") && newer("2026.12.08-rc1", "2026.12.07-rc9"));
  // Two pre-releases of the same numbers: by their suffix, numbers in it as numbers.
  static_assert(newer("2026.12.08-rc10", "2026.12.08-rc9") && newer("2026.12.08-rc2", "2026.12.08-rc1") && newer("2026.12.08-rc1", "2026.12.08-beta3"));
  static_assert(same_version("2026.12.08-rc01", "2026.12.8-rc1") && compare_versions("2026.12.08-rc1.1", "2026.12.08-rc1") > 0);
  // The comparison is one order: turned round it says the opposite.
  for (const char *a : {"2026.12.08", "2026.12.08-rc1", "2026.12.8", "2026.12.07.1", "dev", "", "2026.12.08-rc10", "0.0.0-ci"})
    for (const char *b : {"2026.12.08", "2026.12.08-rc1", "2026.12.8", "2026.12.07.1", "dev", "", "2026.12.08-rc10", "0.0.0-ci"})
      assert(compare_versions(a, b) == -compare_versions(b, a));
  static_assert(install_by_itself(true, "2026.12.08", "2026.12.08-rc1", "") && !install_by_itself(true, "2026.12.08-rc1", "2026.12.08", ""));
  static_assert(!install_by_itself(true, "2026.12.7", "2026.12.07", ""));
  // ---- installing by itself ----
  static_assert(install_by_itself(true, "2026.12.08", "2026.12.07", ""));
  static_assert(!install_by_itself(false, "2026.12.08", "2026.12.07", ""));          // the running one is still on trial
  static_assert(!install_by_itself(true, "2026.12.08", "2026.12.07", "2026.12.08")); // it went back from that one
  static_assert(install_by_itself(true, "2026.12.09", "2026.12.07", "2026.12.08"));
  static_assert(!install_by_itself(true, "2026.12.06", "2026.12.07", "") && !install_by_itself(true, "2026.12.07", "2026.12.07", ""));
  static_assert(!install_by_itself(true, "", "2026.12.07", ""));                      // nothing has been looked up

  // ---- names longer than the 31 characters kept ----
  constexpr std::string_view LONG_A = "2026.12.14-rc1+0123456789abcdef-a", LONG_B = "2026.12.14-rc1+0123456789abcdef-b";
  static_assert(LONG_A.size() == 33 && LONG_A.substr(0, 31) == LONG_B.substr(0, 31));
  // The name kept is the start of the firmware's own, however long that is; a short one is kept whole.
  static_assert(kept_name_is(LONG_A.substr(0, 31), LONG_A, 32) && !kept_name_is("2026.12.13", LONG_A, 32));
  static_assert(kept_name_is("2026.12.14", "2026.12.14", 32) && !kept_name_is("2026.12.1", "2026.12.14", 32) && !kept_name_is("", "2026.12.14", 32));
  static_assert(name_hash(LONG_A) != name_hash(LONG_B) && name_hash("") != 0 && name_hash("2026.12.14") == name_hash("2026.12.14"));
  // Given up on, by its whole name where that is known...
  static_assert(is_rejected(LONG_A, LONG_A.substr(0, 31), name_hash(LONG_A)));
  static_assert(!is_rejected(LONG_B, LONG_A.substr(0, 31), name_hash(LONG_A)));
  static_assert(!install_by_itself(true, LONG_A, "2026.12.07", LONG_A.substr(0, 31), name_hash(LONG_A)));
  static_assert(install_by_itself(true, LONG_B, "2026.12.07", LONG_A.substr(0, 31), name_hash(LONG_A)));
  // ...and by the start that was kept where it is not (a record written before whole names were): a long name is
  // then still recognised, which it was not while the whole name was compared with the 31 characters kept.
  static_assert(is_rejected(LONG_A, LONG_A.substr(0, 31), 0) && is_rejected("2026.12.08", "2026.12.08", 0) && !is_rejected("2026.12.09", "2026.12.08", 0));
  static_assert(!install_by_itself(true, LONG_A, "2026.12.07", LONG_A.substr(0, 31)));
  // Nothing given up on: a number left over means nothing.
  static_assert(!is_rejected("2026.12.08", "", name_hash("2026.12.08")));

  // ---- an install on its way ----
  // InstallFacts: state, from, running, proven, same_build. InstallPlan: reject, forget.
  constexpr auto plan_is = [](const InstallPlan &p, bool reject, bool forget) { return p.reject == reject && p.forget == forget; };
  // Nothing on its way; or the slot is not known.
  static_assert(plan_is(install_at_start({INSTALL_NONE, 0, A, true, false}), false, false));
  static_assert(plan_is(install_at_start({INSTALL_SWITCHED, A, 0, true, false}), false, false));
  // THE NEW FIRMWARE FELL OVER BEFORE IT COUNTED A START: the bootloader went back, no trial was ever written
  // (at_start sees nothing: trial 0, tries 0), and the firmware that made the install is running again.
  static_assert(same(at_start({A, A, 0, 0, false, true, true, true}), {true, false, false, false, false, false, false}));
  static_assert(plan_is(install_at_start({INSTALL_SWITCHED, A, A, true, false}), true, true));
  // The image was written and the Hatch never told to start from it (the power went, or it could not be): it was
  // never tried, so it is not given up on.
  static_assert(plan_is(install_at_start({INSTALL_WRITTEN, A, A, true, false}), false, true));
  // The same build installed over itself and left.
  static_assert(plan_is(install_at_start({INSTALL_SWITCHED, A, A, true, true}), false, true));
  // The installed firmware itself, started from the other slot: its trial decides, the note stays for the way back.
  static_assert(plan_is(install_at_start({INSTALL_SWITCHED, A, B, false, true}), false, false));
  static_assert(plan_is(install_at_start({INSTALL_SWITCHED, A, B, false, false}), false, false));
  // A note left from an install long settled, read by the proven firmware in the other slot: forgotten.
  static_assert(plan_is(install_at_start({INSTALL_SWITCHED, A, B, true, false}), false, true));
  // Back where the install was made, but this is not the proven firmware (another was put here since): nothing is
  // known about what was installed.
  static_assert(plan_is(install_at_start({INSTALL_SWITCHED, A, A, false, false}), false, true));
  std::printf("trial ok\n");
  return 0;
}
