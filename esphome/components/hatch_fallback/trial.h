#pragma once
// What becomes of a firmware on trial, decided from how long it has run, whether its network is up and whether it
// has been reached over it. Nothing of the Hatch is touched here (tested on a host:
// tests/host/hatch_fallback/trial_test.cpp).
//
// "Reached": since this start something has gone through the whole firmware and back: its own page answered a
// request (the web server's task, the main loop and the network stack), Home Assistant's API connected, or the
// Hatch's own look for updates got an answer from its update address. Being joined to the network at one instant
// shows none of that. A Hatch that keeps no network (one not set up yet, on its own set-up Wi-Fi) has nobody who
// would reach it: it proves itself as before, by running, since going back to an older firmware because nobody set
// it up within ten minutes would be worse than keeping one that runs.
//
// "Held": the network is off on purpose (travel mode). A trial then waits: the firmware is neither proven without
// ever having shown that it reaches its network, nor given up on for a network nobody let it use. The time it is
// held does not count towards either limit, so the trial goes on from where it was once the network may be used
// again: proven after good_after_ms with the network up, left after give_up_after_ms without it.
//
// Also here, for the same reason: what a start makes of the slots kept in flash (at_start), what it makes of an
// install that was on its way (install_at_start), and whether a newer firmware may be installed by the Hatch
// itself (newer, install_by_itself).
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace esphome::hatch_fallback {

enum class Verdict : uint8_t { WAIT, PROVEN, GO_BACK };

struct TrialLimits {
  uint32_t good_after_ms{180000}, give_up_after_ms{600000};
  bool never_good{false};
};

// Whether this start counts as reached (see above). kept_network: a network is kept to join. page, api, updater:
// what has happened since this start.
constexpr bool reached(bool kept_network, bool page, bool api, bool updater) {
  return !kept_network || page || api || updater;
}

// up_ms: since the start. held_ms: how much of that the network was held off. network: joined, or no network kept
// at all. has_previous: there is a proven firmware to go back to. was_reached: reached() of this start.
// Proven needs good_after_ms counted with the network up at that instant AND reached; a start that is never
// reached is left by the same rule as one without a network (give_up_after_ms, or its starts running out).
constexpr Verdict judge(const TrialLimits &limits, uint32_t up_ms, uint32_t held_ms, bool held, bool network, bool has_previous,
                        bool was_reached) {
  if (held) return Verdict::WAIT;
  const uint32_t counted = up_ms - (held_ms < up_ms ? held_ms : up_ms);
  if (!limits.never_good && counted >= limits.good_after_ms && network && was_reached) return Verdict::PROVEN;
  if (counted >= limits.give_up_after_ms && has_previous) return Verdict::GO_BACK;
  return Verdict::WAIT;
}

// A start that stays up for good_after_ms while held has shown what it can show: it is not one of the starts
// "that did not last". (Without this, a Hatch switched on and off five times on a trip would go back to the
// firmware before.) A firmware that falls over is still counted: it does not get this far.
constexpr bool start_forgiven(const TrialLimits &limits, uint32_t up_ms, bool held) { return held && up_ms >= limits.good_after_ms; }


// ---- at a start: is the running firmware the proven one, or on trial? ----
// The slot a firmware runs from does not say which firmware it is: an update installed while another one is on
// trial is written over the proven one, into the proven slot. So the proven firmware is known by its slot and by
// the digest at the end of its image, and a slot whose image is another one now holds nothing proven.
struct StartFacts {
  uint32_t running{0};      // the slot this firmware runs from (0: not known)
  uint32_t good{0};         // the slot kept as proven (0: none)
  uint32_t trial{0};        // the slot kept as on trial (0: none)
  uint32_t tries{0};        // starts counted for the firmware on trial
  bool same_name{false};    // the firmware on trial calls itself what this one does
  bool digest_read{false};  // the running image's digest could be read
  bool digest_kept{false};  // a digest is kept for the proven slot (none on a Hatch proven before digests were kept)
  bool digest_same{false};  // both, and they are the same
};
struct StartPlan {
  bool proven{false};
  bool keep_digest{false};   // keep the running image's digest as the proven one's
  bool forget_good{false};   // the proven slot holds another image now: there is nothing to go back to
  bool reject_trial{false};  // the firmware that was on trial was left: remember it as given up on
  bool close_trial{false};   // no firmware is on trial any more
  bool new_trial{false};     // this firmware's trial begins (its starts are counted from nothing)
  bool count{false};         // one more start of the firmware on trial
};
constexpr StartPlan at_start(const StartFacts &f) {
  StartPlan plan;
  if (f.running == 0) { plan.proven = true; return plan; }
  const bool replaced = f.good == f.running && f.digest_read && f.digest_kept && !f.digest_same;
  if (f.good == f.running && !replaced) {
    plan.proven = true;
    plan.keep_digest = f.digest_read && !f.digest_kept;
    if (f.trial != 0 || f.tries != 0) {
      // Back on the proven firmware with another one's trial still open: the bootloader left that one (it does so
      // by itself when a new firmware restarts within its first minute), or this component did.
      plan.reject_trial = f.tries != 0 && !f.same_name;
      plan.close_trial = true;
    }
    return plan;
  }
  plan.forget_good = replaced;
  plan.new_trial = f.trial != f.running || !f.same_name;
  plan.count = true;
  return plan;
}

// ---- names ----
// A firmware's name is kept in flash in a field of `room` bytes, cut to fit. Whether the name kept is `name`'s.
constexpr bool kept_name_is(std::string_view kept, std::string_view name, size_t room) {
  return room != 0 && kept == name.substr(0, room - 1);
}
// A name of any length as one number (FNV-1a), never 0: 0 is "no name is kept".
constexpr uint64_t name_hash(std::string_view name) {
  uint64_t hash = 0xcbf29ce484222325ull;
  for (const char c : name) hash = (hash ^ static_cast<uint8_t>(c)) * 0x100000001b3ull;
  return hash != 0 ? hash : 1;
}

// ---- an install on its way ----
// A new firmware can fall over before any of its own code counts a start; the bootloader then goes back to the old
// one by itself, and nothing of the new one's trial was ever written. So the firmware that installs an update
// writes down which one, before the Hatch is told to start from it, and reads that back at its own next start:
// "I am the proven firmware, on the slot the install was started from, and the Hatch had been told to start the
// other one" means the new firmware was left without proving itself.
enum InstallState : uint32_t {
  INSTALL_NONE = 0,
  INSTALL_WRITTEN = 1,    // the image is in the spare slot; the Hatch has not been told to start from it
  INSTALL_SWITCHED = 2,   // it has
};
struct InstallFacts {
  uint32_t state{INSTALL_NONE};
  uint32_t from{0};        // the slot that was running when the install was made
  uint32_t running{0};     // the slot running now (0: not known)
  bool proven{false};      // this start is the proven firmware's (at_start)
  bool same_build{false};  // what was installed calls itself what this firmware does
};
struct InstallPlan {
  bool reject{false};   // remember the installed firmware as given up on
  bool forget{false};   // nothing is on its way any more
};
constexpr InstallPlan install_at_start(const InstallFacts &f) {
  InstallPlan plan;
  if (f.state == INSTALL_NONE || f.running == 0) return plan;
  // On another slot than the install was made from: this is the installed firmware (its trial decides), unless it
  // is the proven one, and then the note is from an install long settled.
  if (f.from != f.running) { plan.forget = f.proven; return plan; }
  // Back where the install was made. Only an install the Hatch was told to start has been tried at all, and a
  // firmware installed over itself is not one to avoid.
  plan.forget = true;
  plan.reject = f.state == INSTALL_SWITCHED && f.proven && !f.same_build;
  return plan;
}

// ---- installing by itself ----
// How two firmware names stand to each other: below 0 when `a` is the older, 0 when they are the same version,
// above 0 when `a` is the newer.
//   - Dotted numbers compare as numbers: 2026.12.7 is 2026.12.07, and 2026.12.10 is newer than 2026.12.9.
//   - What follows the first "-" marks a pre-release: it is OLDER than the same numbers without it
//     (2026.12.08-rc1 comes before 2026.12.08).
//   - Two pre-releases of the same numbers compare by what follows the "-", numbers in it as numbers
//     (2026.12.05-rc9 is older than 2026.12.05-rc10).
// scripts/sign_manifest.py (compare_versions) is the same rule for the publisher's side.
namespace version_detail {
// Piece by piece, runs of digits as numbers; of two names that agree as far as the shorter goes, the longer is ahead.
constexpr int pieces(std::string_view a, std::string_view b) {
  const auto digit = [](char c) { return c >= '0' && c <= '9'; };
  size_t i = 0, j = 0;
  while (i < a.size() && j < b.size()) {
    if (digit(a[i]) && digit(b[j])) {
      uint64_t x = 0, y = 0;
      while (i < a.size() && digit(a[i])) x = x * 10 + static_cast<uint64_t>(a[i++] - '0');
      while (j < b.size() && digit(b[j])) y = y * 10 + static_cast<uint64_t>(b[j++] - '0');
      if (x != y) return x > y ? 1 : -1;
    } else {
      if (a[i] != b[j]) return a[i] > b[j] ? 1 : -1;
      i++;
      j++;
    }
  }
  const size_t left_a = a.size() - i, left_b = b.size() - j;
  return left_a == left_b ? 0 : left_a > left_b ? 1 : -1;
}
}  // namespace version_detail
constexpr int compare_versions(std::string_view a, std::string_view b) {
  const size_t dash_a = a.find('-'), dash_b = b.find('-');
  const bool pre_a = dash_a != std::string_view::npos, pre_b = dash_b != std::string_view::npos;
  if (const int numbers = version_detail::pieces(a.substr(0, dash_a), b.substr(0, dash_b)); numbers != 0) return numbers;
  if (pre_a != pre_b) return pre_a ? -1 : 1;
  if (!pre_a) return 0;
  return version_detail::pieces(a.substr(dash_a + 1), b.substr(dash_b + 1));
}
constexpr bool newer(std::string_view a, std::string_view b) { return compare_versions(a, b) > 0; }
// The same version, however its numbers are written.
constexpr bool same_version(std::string_view a, std::string_view b) { return compare_versions(a, b) == 0; }
// Whether `latest` is the firmware given up on. `rejected` is the start of its name as kept (at most 31 characters),
// `rejected_hash` its whole name's hash where that is known (0: only the kept start is).
constexpr bool is_rejected(std::string_view latest, std::string_view rejected, uint64_t rejected_hash) {
  if (rejected.empty()) return false;
  if (rejected_hash != 0) return name_hash(latest) == rejected_hash;
  return kept_name_is(rejected, latest, 32);
}
// By itself the Hatch only moves forward (going back to an older firmware is for a person to choose), never to a
// firmware it has already gone back from, and never while the running one is still on trial: the update would be
// written over the proven firmware, the only one there is to go back to.
constexpr bool install_by_itself(bool proven, std::string_view latest, std::string_view current, std::string_view rejected,
                                 uint64_t rejected_hash = 0) {
  return proven && !latest.empty() && newer(latest, current) && !is_rejected(latest, rejected, rejected_hash);
}

}  // namespace esphome::hatch_fallback
