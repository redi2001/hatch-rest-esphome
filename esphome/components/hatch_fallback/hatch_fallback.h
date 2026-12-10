#pragma once
#include <cstdint>
#include <string>
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"
#include "trial.h"

namespace esphome::hatch_fallback {

// Kept in flash (ESPHome's preferences). "good" is the address of the firmware slot that last proved itself; a
// firmware running from anywhere else is on trial. Only a slot this component itself has recorded as good is ever
// gone back to: on a Hatch moved from the original firmware the other slot still holds the original.
struct FallbackStore {
  uint32_t version{1};
  uint32_t good{0};         // slot address of the proven firmware, 0 none yet
  uint32_t trial{0};        // slot address of the firmware on trial, 0 none
  uint32_t tries{0};        // starts of the firmware on trial
  char trial_name[32]{};    // what the firmware on trial calls itself
  char rejected[32]{};      // the firmware last given up on (an automatic update leaves it alone)
} __attribute__((packed));
constexpr uint32_t FALLBACK_STORAGE_KEY = 0x48464231;  // HFB1
// Which firmware the proven one is: the digest at the end of its image, with the slot it was in when it proved
// itself (see trial.h: at_start). A record of its own, so that FallbackStore reads as it always has.
struct ProvenImage {
  uint32_t version{1};
  uint32_t slot{0};         // 0: no digest is kept
  uint8_t digest[32]{};
} __attribute__((packed));
constexpr uint32_t PROVEN_IMAGE_KEY = 0x48465031;  // HFP1
// An install on its way, written by the firmware that makes it (see trial.h: install_at_start), and the whole name
// of the firmware given up on, as a number: FallbackStore keeps names cut to 31 characters. A record of its own,
// so that the other two read as they always have.
struct InstallNote {
  uint32_t version{1};
  uint32_t state{INSTALL_NONE};
  uint32_t from{0};             // the slot that was running when the install was made
  uint64_t installed_hash{0};   // name_hash of the installed firmware's whole name
  uint64_t rejected_hash{0};    // name_hash of the whole name in FallbackStore::rejected (0: only its start is known)
  char installed_name[32]{};    // the start of the installed firmware's name
} __attribute__((packed));
constexpr uint32_t INSTALL_NOTE_KEY = 0x48464E31;  // HFN1
// All are read back by size: a record of another size reads as "nothing kept".
static_assert(sizeof(FallbackStore) == 80 && sizeof(ProvenImage) == 40);
static_assert(sizeof(InstallNote) == 60);

class HatchFallback : public Component {
 public:
  void set_limits(uint32_t starts, uint32_t good_after_ms, uint32_t give_up_after_ms, bool never_good) {
    starts_ = starts; good_after_ms_ = good_after_ms; give_up_after_ms_ = give_up_after_ms; never_good_ = never_good;
  }
  void early_check();
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::LATE; }
  bool proven() const { return proven_; }
  // The network is off on purpose (travel mode): a firmware on trial waits (see trial.h).
  void set_network_held(bool held) { held_ = held; }
  // Something went through the whole firmware and back since this start: the Hatch's page answered a request, or
  // its update address answered a look (Home Assistant's API is looked at here). A firmware on trial needs one of
  // the three to prove itself (trial.h: reached).
  void note_page_answered() { this->note_reached_(this->page_, "its page"); }
  void note_update_answered() { this->note_reached_(this->updater_, "its update address"); }
  // The firmware this Hatch gave up on and went back from ("" if none).
  std::string rejected() const { return store_.rejected; }
  // Whether the Hatch may install `latest` over `current` without being asked (see trial.h).
  bool may_install_by_itself(const std::string &latest, const std::string &current) const {
    return install_by_itself(proven_, latest, current, store_.rejected, note_.rejected_hash);
  }
  // For whoever installs an update. An image called `name` is in the spare slot and the Hatch is about to be told
  // to start from it; it has been told; it was not after all.
  void install_written(const std::string &name);
  void install_switched();
  void install_dropped();
  // "proven", "on trial (start 2 of 5)", and what was given up on, for the page and Home Assistant.
  std::string text() const;

 protected:
  void save_();
  void go_back_(const char *why);
  bool read_digest_(uint8_t *out) const;
  void keep_digest_(bool known, const uint8_t *digest);
  void save_note_();
  void note_reached_(bool &seen, const char *by);
  ESPPreferenceObject pref_, image_pref_, note_pref_;
  FallbackStore store_{};
  InstallNote note_{};
  uint32_t running_{0};
  uint32_t starts_{5}, good_after_ms_{180000}, give_up_after_ms_{600000};
  bool never_good_{false}, proven_{false}, checked_{false};
  bool held_{false}, forgiven_{false};
  bool page_{false}, api_{false}, updater_{false};
  uint32_t held_ms_{0}, last_loop_{0};
};

}  // namespace esphome::hatch_fallback
