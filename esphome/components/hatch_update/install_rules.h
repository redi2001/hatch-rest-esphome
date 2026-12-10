#pragma once
// Whether an install may begin at all, and when the address a Hatch looks at may change. Nothing of the Hatch is
// touched here (tested on a host: tests/host/hatch_update/rules_test.cpp).
#include <cstdint>
#include <string>
#include <string_view>
#include "esphome/components/hatch_fallback/trial.h"

namespace esphome::hatch_update {

enum class Install : uint8_t {
  GO,
  NOTHING,    // no version is offered, or it is the one running (however its numbers are written)
  ON_TRIAL,   // the running firmware has not proven itself: an install would overwrite the one to go back to
  OLDER,      // the offered version is not newer than the one running, and nobody asked for an older one
};
// Every install passes here, whoever asked (the page, Home Assistant's entity, the Hatch itself at night).
// `allow_older` is a person's explicit choice to go back; no manifest and no address can make it.
constexpr Install may_install(std::string_view offered, std::string_view running, bool proven, bool allow_older) {
  if (offered.empty() || hatch_fallback::same_version(offered, running)) return Install::NOTHING;
  if (!proven) return Install::ON_TRIAL;
  if (!allow_older && !hatch_fallback::newer(offered, running)) return Install::OLDER;
  return Install::GO;
}
// What is offered is not an update but a way back (shown as such, with a button of its own).
constexpr bool is_older(std::string_view offered, std::string_view running) {
  return !offered.empty() && hatch_fallback::compare_versions(offered, running) < 0;
}

// The Hatch's own install in the night: one look in the hour it is allowed, then one install of what that look
// shows. An install that ended with a download that did not match (MISMATCH_TEXT) is tried again: another look ten
// minutes later and the install after it, three times a night at most. Nothing here knows the build as one the
// Hatch gave up on: that is hatch_fallback's, and only for a firmware that was started and went back.
class NightInstall {
 public:
  enum class Step : uint8_t { NOTHING, LOOK, INSTALL };
  static constexpr uint32_t RETRY_MS = 10u * 60u * 1000u;
  static constexpr uint8_t RETRIES = 3;
  // Every half minute of the night's hour. `day`: a number for the day; `busy`: a look or an install is running;
  // `ready`: an update is shown that the Hatch may install by itself.
  Step tick(int day, int minute, uint32_t now_ms, bool busy, bool ready) {
    if (day != day_) {
      day_ = day;
      looked_ = installed_ = waiting_ = false;
      retries_ = 0;
    }
    if (busy) return Step::NOTHING;
    if (waiting_) {
      if (now_ms - mismatched_at_ < RETRY_MS) return Step::NOTHING;
      waiting_ = installed_ = false;
      return Step::LOOK;
    }
    if (!looked_) {
      looked_ = true;
      return Step::LOOK;
    }
    if (!ready || minute < 2 || installed_) return Step::NOTHING;
    installed_ = mine_ = true;
    return Step::INSTALL;
  }
  // An install has ended without a restart. `mismatched`: for that reason. Only the install begun here counts.
  void install_ended(bool mismatched, uint32_t now_ms) {
    const bool mine = mine_;
    mine_ = false;
    if (!mine || !mismatched || retries_ >= RETRIES) return;
    retries_++;
    waiting_ = true;
    mismatched_at_ = now_ms;
  }
  uint8_t retries() const { return retries_; }

 protected:
  int day_{-1};
  bool looked_{false}, installed_{false}, waiting_{false}, mine_{false};
  uint8_t retries_{0};
  uint32_t mismatched_at_{0};
};

// The address the manifest is read from and the channel a statement there must be signed for. The look for a newer
// firmware runs on a task of its own and reads the address while it runs, so a change waits until no look is
// running: the text a look reads is never freed or replaced under it, and one look reads one address throughout.
class SourceAddress {
 public:
  // Asks for another address. True when it is the address from now on; false when a look is running (poll() makes
  // the change once it has ended) or nothing changed.
  bool set(std::string_view url, std::string_view channel, bool looking) {
    if (!looking) {
      waiting_ = false;
      if (url == url_ && channel == channel_) return false;
      url_ = url;
      channel_ = channel;
      return true;
    }
    waiting_ = url != url_ || channel != channel_;
    if (waiting_) { wanted_url_ = url; wanted_channel_ = channel; }
    return false;
  }
  // True when a change that was waiting has just been made: what was found at the old address is to be looked for again.
  bool poll(bool looking) {
    if (!waiting_ || looking) return false;
    waiting_ = false;
    url_.swap(wanted_url_);
    channel_.swap(wanted_channel_);
    wanted_url_.clear();
    wanted_channel_.clear();
    return true;
  }
  bool waiting() const { return waiting_; }
  const std::string &url() const { return url_; }
  const std::string &channel() const { return channel_; }

 protected:
  std::string url_, channel_, wanted_url_, wanted_channel_;
  bool waiting_{false};
};

}  // namespace esphome::hatch_update
