#include "hatch_fallback.h"
#include <cstdio>
#include <cstring>
#include "esp_image_format.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esphome/components/wifi/wifi_component.h"
#ifdef USE_API
#include "esphome/components/api/api_server.h"
#endif
#include "esphome/core/defines.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::hatch_fallback {

static const char *const TAG = "hatch_fallback";
#ifdef ESPHOME_PROJECT_VERSION
static const char *const OWN_NAME = ESPHOME_PROJECT_VERSION;
#else
static const char *const OWN_NAME = "unnamed";
#endif

void HatchFallback::save_() {
  this->pref_.save(&this->store_);
  global_preferences->sync();
}
void HatchFallback::save_note_() {
  this->note_pref_.save(&this->note_);
  global_preferences->sync();
}
void HatchFallback::install_written(const std::string &name) {
  if (!this->checked_ || this->running_ == 0) return;
  this->note_.state = INSTALL_WRITTEN;
  this->note_.from = this->running_;
  this->note_.installed_hash = name_hash(name);
  memset(this->note_.installed_name, 0, sizeof(this->note_.installed_name));
  strncpy(this->note_.installed_name, name.c_str(), sizeof(this->note_.installed_name) - 1);
  this->save_note_();
}
void HatchFallback::install_switched() {
  if (this->note_.state != INSTALL_WRITTEN) return;
  this->note_.state = INSTALL_SWITCHED;
  this->save_note_();
}
void HatchFallback::install_dropped() {
  if (this->note_.state == INSTALL_NONE) return;
  const uint64_t rejected = this->note_.rejected_hash;
  this->note_ = InstallNote{};
  this->note_.rejected_hash = rejected;
  this->save_note_();
}

// The digest at the end of the running image (esptool puts one there). Read from the image's own headers: nothing
// is hashed here.
bool HatchFallback::read_digest_(uint8_t *out) const {
  const esp_partition_t *run = esp_ota_get_running_partition();
  if (run == nullptr) return false;
  const esp_partition_pos_t where{run->address, run->size};
  esp_image_metadata_t data{};
  if (esp_image_get_metadata(&where, &data) != ESP_OK || !data.image.hash_appended) return false;
  memcpy(out, data.image_digest, sizeof(data.image_digest));
  return true;
}
// The proven firmware is the running one: keep what it is known by (or that it cannot be known by a digest).
void HatchFallback::keep_digest_(bool known, const uint8_t *digest) {
  ProvenImage image{};
  if (known) {
    image.slot = this->running_;
    memcpy(image.digest, digest, sizeof(image.digest));
  }
  this->image_pref_.save(&image);
}

void HatchFallback::early_check() {
  this->checked_ = true;
#ifdef HATCH_FALLBACK_NEVER_GOOD
  // A build made for trying the safety nets out says so in its image: scripts/sign_manifest.py looks for these
  // words and does not sign such a build with the key that Hatches in use trust.
  ESP_LOGW(TAG, "hatch-test-build: this build never counts as proven");
#endif
  const esp_partition_t *run = esp_ota_get_running_partition();
  this->running_ = run != nullptr ? run->address : 0;
  this->pref_ = global_preferences->make_preference<FallbackStore>(FALLBACK_STORAGE_KEY, true);
  this->image_pref_ = global_preferences->make_preference<ProvenImage>(PROVEN_IMAGE_KEY, true);
  this->note_pref_ = global_preferences->make_preference<InstallNote>(INSTALL_NOTE_KEY, true);
  FallbackStore had{};
  if (this->pref_.load(&had) && had.version == 1) this->store_ = had;
  this->store_.trial_name[sizeof(this->store_.trial_name) - 1] = 0;
  this->store_.rejected[sizeof(this->store_.rejected) - 1] = 0;
  InstallNote note{};
  if (this->note_pref_.load(&note) && note.version == 1) this->note_ = note;
  this->note_.installed_name[sizeof(this->note_.installed_name) - 1] = 0;
  ProvenImage image{};
  const bool kept = this->image_pref_.load(&image) && image.version == 1 && image.slot != 0 && image.slot == this->store_.good;
  uint8_t digest[32]{};
  StartFacts facts;
  facts.running = this->running_;
  facts.good = this->store_.good;
  facts.trial = this->store_.trial;
  facts.tries = this->store_.tries;
  facts.same_name = kept_name_is(this->store_.trial_name, OWN_NAME, sizeof(this->store_.trial_name));
  facts.digest_read = this->running_ != 0 && this->read_digest_(digest);
  facts.digest_kept = kept;
  facts.digest_same = kept && facts.digest_read && memcmp(image.digest, digest, sizeof(digest)) == 0;
  const StartPlan plan = at_start(facts);
  this->proven_ = plan.proven;
  if (plan.keep_digest) this->keep_digest_(true, digest);
  if (plan.forget_good) {
    ESP_LOGW(TAG, "Another firmware was installed over the proven one: this one is on trial with nothing to go back to");
    this->store_.good = 0;
    this->keep_digest_(false, nullptr);
  }
  // The firmware that was on trial is remembered so that an automatic update does not bring it straight back.
  const InstallNote noted = this->note_;
  if (plan.reject_trial) {
    strncpy(this->store_.rejected, this->store_.trial_name, sizeof(this->store_.rejected) - 1);
    this->note_.rejected_hash = 0;   // known by the start of its name only
  }
  // An update this firmware installed, which the Hatch was told to start and did not stay on: it may have fallen
  // over before it could count a start of its own. Its whole name is known here.
  InstallFacts on_its_way;
  on_its_way.state = this->note_.state;
  on_its_way.from = this->note_.from;
  on_its_way.running = this->running_;
  on_its_way.proven = plan.proven;
  on_its_way.same_build = this->note_.installed_hash == name_hash(OWN_NAME);
  const InstallPlan install = install_at_start(on_its_way);
  if (install.reject) {
    ESP_LOGW(TAG, "The update to %s did not stay: it is left alone from now on", this->note_.installed_name);
    memset(this->store_.rejected, 0, sizeof(this->store_.rejected));
    strncpy(this->store_.rejected, this->note_.installed_name, sizeof(this->store_.rejected) - 1);
    this->note_.rejected_hash = this->note_.installed_hash;
  }
  if (install.forget) {
    this->note_.state = INSTALL_NONE;
    this->note_.from = 0;
    this->note_.installed_hash = 0;
    memset(this->note_.installed_name, 0, sizeof(this->note_.installed_name));
  }
  if (plan.close_trial) {
    this->store_.trial = 0;
    this->store_.tries = 0;
  }
  if (plan.new_trial) {
    this->store_.trial = this->running_;
    this->store_.tries = 0;
    memset(this->store_.trial_name, 0, sizeof(this->store_.trial_name));
    strncpy(this->store_.trial_name, OWN_NAME, sizeof(this->store_.trial_name) - 1);
  }
  if (plan.count) this->store_.tries++;
  if (memcmp(&noted, &this->note_, sizeof(noted)) != 0) this->note_pref_.save(&this->note_);
  if (plan.keep_digest || plan.forget_good || plan.close_trial || plan.new_trial || plan.count || install.reject) this->save_();
  else if (memcmp(&noted, &this->note_, sizeof(noted)) != 0) global_preferences->sync();
  if (!plan.proven && this->store_.good != 0 && this->store_.tries > this->starts_) this->go_back_("it kept starting without proving itself");
}

void HatchFallback::go_back_(const char *why) {
  const esp_partition_t *back = nullptr;
  for (auto it = esp_partition_find(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, nullptr); it != nullptr; it = esp_partition_next(it)) {
    const esp_partition_t *p = esp_partition_get(it);
    if (p->address == this->store_.good && p->address != this->running_ && p->subtype >= ESP_PARTITION_SUBTYPE_APP_OTA_MIN &&
        p->subtype < ESP_PARTITION_SUBTYPE_APP_OTA_MAX) {
      back = p;
    }
  }
  if (back == nullptr || esp_ota_set_boot_partition(back) != ESP_OK) {
    ESP_LOGE(TAG, "The previous firmware cannot be started again: staying on this one");
    this->store_.good = 0;   // nothing to go back to any more: do not try at every start
    this->keep_digest_(false, nullptr);
    this->save_();
    return;
  }
  ESP_LOGE(TAG, "Going back to the previous firmware: %s (%s)", why, this->store_.trial_name);
  memset(this->store_.rejected, 0, sizeof(this->store_.rejected));
  strncpy(this->store_.rejected, this->store_.trial_name, sizeof(this->store_.rejected) - 1);
  // (The firmware on trial is this one: its whole name is its own.)
  this->note_ = InstallNote{};
  this->note_.rejected_hash = name_hash(OWN_NAME);
  this->note_pref_.save(&this->note_);
  this->store_.trial = 0;
  this->store_.tries = 0;
  this->save_();
  esp_restart();
}

void HatchFallback::note_reached_(bool &seen, const char *by) {
  if (seen) return;
  seen = true;
  if (!this->proven_) ESP_LOGI(TAG, "On trial: %s answered", by);
}

void HatchFallback::loop() {
  if (this->proven_ || !this->checked_) return;
  const uint32_t up = millis();
  if (this->held_) this->held_ms_ += up - this->last_loop_;
  this->last_loop_ = up;
  auto *wifi = wifi::global_wifi_component;
  // A Hatch nobody has given a network yet has nothing to prove on that side.
  const bool kept_network = wifi != nullptr && wifi->has_sta();
  const bool network = !kept_network || wifi->is_connected();
#ifdef USE_API
  if (!this->api_ && api::global_api_server != nullptr && api::global_api_server->is_connected()) {
    this->api_ = true;
    ESP_LOGI(TAG, "On trial: Home Assistant connected");
  }
#endif
  const TrialLimits limits{this->good_after_ms_, this->give_up_after_ms_, this->never_good_};
  if (!this->forgiven_ && start_forgiven(limits, up, this->held_)) {
    this->forgiven_ = true;
    if (this->store_.tries > 0) this->store_.tries--;
    this->save_();
    ESP_LOGI(TAG, "On trial with the network held off (travel mode): this start is not counted");
  }
  switch (judge(limits, up, this->held_ms_, this->held_, network, this->store_.good != 0,
                reached(kept_network, this->page_, this->api_, this->updater_))) {
    case Verdict::PROVEN:
      this->proven_ = true;
      this->store_.good = this->running_;
      {
        uint8_t digest[32]{};
        this->keep_digest_(this->read_digest_(digest), digest);
      }
      this->store_.trial = 0;
      this->store_.tries = 0;
      this->store_.rejected[0] = 0;
      this->note_ = InstallNote{};
      this->note_pref_.save(&this->note_);
      this->save_();
      ESP_LOGI(TAG, "This firmware has proven itself (%s)", OWN_NAME);
      break;
    case Verdict::GO_BACK:
      this->go_back_(network ? "nothing reached it over its network after an update" : "no network after an update");
      break;
    case Verdict::WAIT:
      break;
  }
}

std::string HatchFallback::text() const {
  char out[96];
  if (this->proven_) snprintf(out, sizeof(out), "proven");
  else snprintf(out, sizeof(out), "on trial (start %u of %u)%s", static_cast<unsigned>(this->store_.tries), static_cast<unsigned>(this->starts_),
                this->held_ ? ", waiting for travel mode to end"
                : !(this->page_ || this->api_ || this->updater_) ? ", not reached yet" : "");
  std::string text = out;
  if (this->store_.rejected[0] != 0) text += std::string("; went back from ") + this->store_.rejected;
  return text;
}

void HatchFallback::dump_config() {
  ESP_LOGCONFIG(TAG, "Firmware fallback: %s; running from %06x, proven slot %06x", this->text().c_str(),
                static_cast<unsigned>(this->running_), static_cast<unsigned>(this->store_.good));
}

}  // namespace esphome::hatch_fallback
