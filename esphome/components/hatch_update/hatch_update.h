#pragma once
#include <string>
#include "esphome/components/http_request/http_request.h"
#include "esphome/components/http_request/ota/ota_http_request.h"
#include "esphome/components/ota/ota_backend.h"
#include "esphome/components/update/update_entity.h"
#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "updater.h"

namespace esphome::hatch_fallback {
class HatchFallback;
}

namespace esphome::hatch_update {

struct Job;

// The Firmware entity of a Hatch, and the whole of its updater: it reads the manifest at the Hatch's update address
// itself (at the start, every `interval`, and when asked), believes only what this firmware's publisher signed in
// it, shows that, and installs it (updater.h decides; this file does). Whoever asks, nothing is installed over a
// firmware still on trial, and nothing older than the firmware running unless a person chose that
// (install_rules.h).
//
// Looking and installing run on a task of their own, so the main loop goes on: the sound that is playing, the
// buttons and the page are served while an image comes in. The task touches only its Job; what it found is taken
// over in loop(), and the one step that makes another firmware the one to start is made there too.
//
// A build without a public key takes ESPHome's manifest as it is and hands the install to ESPHome's own (`ota`).
class HatchUpdate : public update::UpdateEntity,
                    public Component
#ifdef USE_OTA_STATE_LISTENER
    ,
                    public ota::OTAGlobalStateListener
#endif
{
 public:
  void set_request_parent(http_request::HttpRequestComponent *request) { request_ = request; }
  // ESPHome's install from a web address: only a build without a key uses it.
  void set_ota_parent(http_request::OtaHttpRequestComponent *ota) { ota_ = ota; }
  // How often the Hatch looks by itself.
  void set_interval_ms(uint32_t interval) { interval_ms_ = interval; }
  // ESPHome sets a component's `update_interval` through this name when the option is in its config.
  void set_update_interval(uint32_t interval) { interval_ms_ = interval; }
  // A key whose signed statements this build installs: the one in use, and a spare (MAX_KEYS in all).
  void add_public_key(const uint8_t *key) { if (key != nullptr && key_count_ < MAX_KEYS) keys_[key_count_++] = key; }
  void set_public_key(const uint8_t *key) { this->add_public_key(key); }
  // Whether the running firmware has proven itself, and where an install is written down (none: always proven).
  void set_fallback(hatch_fallback::HatchFallback *fallback) { fallback_ = fallback; }
  // Where the manifest is, and the channel a statement there must be signed for: "stable" or "early" for the
  // firmware's own addresses, "" for an address set by hand. A change is looked at as soon as nothing else runs;
  // a look that was reading the address before is not shown (install_rules.h: SourceAddress).
  void set_source_url(const std::string &url, const std::string &channel = "");

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

  // `force`: the person asking has chosen to install the offered version although it is older than the one
  // running. Home Assistant's entity and the Hatch itself never say so (they ask with false).
  void perform(bool force) override;
  void check() override;
  // The Hatch's own update in the night, called every half minute of the hour it is allowed (with a clock that is
  // set): looks once, installs what is shown if the Hatch may by itself (never an older build, never one it went
  // back from, never over a firmware on trial), and looks again later when the download did not match
  // (install_rules.h: NightInstall). `day`: a number for the day.
  void night(int day, int minute);

  // Whether this build checks signatures at all.
  bool checked() const { return key_count_ != 0; }
  // What is offered is older than the firmware running: a way back, not an update.
  bool offered_older() const;
  // Why the manifest offers nothing, or why the last install did not happen ("" otherwise).
  const std::string &refused() const { return refused_; }
  // The same once, for the Hatch's "Recent" list ("" when there is nothing new).
  std::string take_note() { std::string note; note.swap(note_); return note; }

#ifdef USE_OTA_STATE_LISTENER
  // Another update has begun to write the spare slot (ESPHome's own, from a computer): this one gives way.
  void on_ota_global_state(ota::OTAState state, float progress, uint8_t error, ota::OTAComponent *component) override;
#endif

 protected:
  bool start_(bool install, bool allow_older);
  void serve_();
  void finish_(Job *job);
  bool commit_(Job *job);
  void show_(const Offer &offer);
  void look_again_later_(bool answered);
  void refuse_(const char *text, const std::string &detail = "");
  bool proven_() const;
  Install may_(const std::string &version, bool allow_older) const;
  static void task_(void *arg);

  http_request::HttpRequestComponent *request_{nullptr};
  http_request::OtaHttpRequestComponent *ota_{nullptr};
  hatch_fallback::HatchFallback *fallback_{nullptr};
  const uint8_t *keys_[MAX_KEYS]{};
  size_t key_count_{0};
  SourceAddress address_;
  NightInstall night_;
  // What the last look that got an answer found: what is shown, and what is shown again after an install that
  // did not happen.
  Offer offer_;
  std::string refused_, note_;
  Job *job_{nullptr};
  uint32_t interval_ms_{12u * 60u * 60u * 1000u};
  uint32_t shown_progress_at_{0};
  int shown_percent_{-1};
  bool look_wanted_{true};
  uint8_t retries_{0};
};

}  // namespace esphome::hatch_update
