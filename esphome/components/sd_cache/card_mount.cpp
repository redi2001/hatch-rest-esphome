#include "card_mount.h"
// Who calls what, and on which task: card_mount.h.

#ifdef USE_ESP32

#include "card_paths.h"
#include "player_tuning.h"

#include "esphome/core/log.h"

#include <driver/sdmmc_host.h>
#include <esp_vfs_fat.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sdmmc_cmd.h>

#include <algorithm>
#include <cinttypes>

namespace esphome::sd_cache {

static const char *const TAG = "sd_cache";

// The stock firmware waits 1 s after switching the card on (hatch_sd_init 0x4010e6a4).
static constexpr uint32_t POWER_SETTLE_MS = 1000;
static constexpr uint32_t MOUNT_TASK_STACK = 6144;

void CardMount::setup() {
  this->power_pin_->setup();
  this->power_pin_->digital_write(false);
}

void CardMount::loop(bool wanted, const CardUse &use) {
  if (wanted && !this->mounted_.load() && !this->mounting_.load() && !this->mount_failed_ && !this->powered_ &&
      !this->hold_mount_) {
    this->powered_ = true;
    this->power_pin_->digital_write(true);
    this->mounting_ = true;
    this->owner_->card_timer("mount", POWER_SETTLE_MS, [this]() {
      if (xTaskCreate(CardMount::mount_task_, "sd_mount", MOUNT_TASK_STACK, this, PLAY_TASK_PRIORITY, nullptr) !=
          pdPASS) {
        ESP_LOGE(TAG, "Could not start the mount task");
        this->mounting_ = false;
        this->mount_failed_ = true;
      }
    });
  }
  if (this->mounted_.load()) {
    if (!wanted) {
      if (use.may_unmount())
        this->unmount();
    } else if (card_needs_restart(wanted, true, this->card_error_run_.load(), use.idle())) {
      this->restart();
    }
  }
  if (this->powered_ && !this->mounted_.load() && !this->mounting_.load() && (!wanted || this->mount_failed_)) {
    this->powered_ = false;
    this->power_pin_->digital_write(false);
    // A card that did not mount is tried again (its power has just been taken away, so each try starts it afresh):
    // left unmounted until the next restart, every sound on the card would be refused till then.
    if (wanted && this->mount_failed_.load()) {
      const uint32_t failures = std::min<uint32_t>(this->mount_failures_.load() + 1, 250);
      this->mount_failures_ = uint8_t(failures);
      const uint32_t wait = mount_retry_ms(failures);
      ESP_LOGW(TAG, "The card did not mount (%" PRIu32 " in a row); trying again in %" PRIu32 " s", failures, wait / 1000);
      this->owner_->card_timer("mount-retry", wait, [this]() { this->retry_(); });
    }
  }
}

bool CardMount::quiet(bool wanted) const {
  // Nothing left to do until the toggle changes or a playback starts.
  const bool settled = (wanted && this->mounted_.load() && this->powered_) ||
                       (!wanted && !this->mounted_.load() && !this->powered_) ||
                       (this->mount_failed_.load() && !this->powered_) || this->hold_mount_;
  // A card that is failing is watched until it has been started afresh.
  const bool failing = wanted && this->mounted_.load() && this->card_error_run_.load() >= CARD_ERROR_RUN;
  return settled && !this->mounting_.load() && !failing;
}

void CardMount::mount_task_(void *arg) {
  auto *self = static_cast<CardMount *>(arg);
  self->mount_();
  self->mounting_ = false;
  self->owner_->card_wake();
  vTaskDelete(nullptr);
}

void CardMount::mount_() {
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  host.flags = SDMMC_HOST_FLAG_1BIT;  // 20 MHz default; the probe read ~650 KB/s like this
  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.width = 1;
  slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
  esp_vfs_fat_sdmmc_mount_config_t cfg = {};
  cfg.format_if_mount_failed = false;  // never format the stock card
  cfg.max_files = 3;
  cfg.allocation_unit_size = 0;
  esp_err_t err = esp_vfs_fat_sdmmc_mount(BASE_PATH, &host, &slot, &cfg, &this->card_);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Mount failed: %s", esp_err_to_name(err));
    this->card_ = nullptr;
    this->mount_failed_ = true;
    return;
  }
  this->mount_failures_ = 0;
  this->card_error_run_ = 0;
  this->owner_->card_fresh();
  this->refresh_free();
  this->mounted_ = true;
  this->owner_->card_ready();
}

// The card is wanted and its last mount failed: try again now (loop() powers it up and mounts it).
void CardMount::retry_() {
  if (!this->mount_failed_.load() || this->mounted_.load() || this->mounting_.load() || !this->owner_->card_wanted())
    return;
  this->mount_failed_ = false;
  this->owner_->card_loop();
}

void CardMount::retry_now() {
  this->owner_->card_timer_cancel("mount-retry");
  this->retry_();
}

void CardMount::unmount() {
  if (!this->mounted_.load())
    return;
  this->owner_->card_before_unmount();  // nothing stays open on a card that is put away
  esp_vfs_fat_sdcard_unmount(BASE_PATH, this->card_);
  this->card_ = nullptr;
  this->mounted_ = false;
  ESP_LOGI(TAG, "Card unmounted");
}

// The card is unmounted with its power left on and the mount marked as failed: loop() then takes its power away
// and tries the mount again after the usual waits, as for a card that did not mount in the first place.
void CardMount::restart() {
  ESP_LOGW(TAG, "The card stopped answering (%u errors in a row): starting it afresh", unsigned(this->card_error_run_.load()));
  this->unmount();
  this->card_error_run_ = 0;
  this->mount_failed_ = true;
}

// If the unit stays on after all (a source came back, or the power chip did not take the command) the card is
// mounted again once the hold is over.
void CardMount::hold(uint32_t ms) {
  this->powered_ = false;
  this->power_pin_->digital_write(false);
  this->hold_mount_ = true;
  this->owner_->card_timer("power-off-hold", ms, [this]() {
    this->hold_mount_ = false;
    this->owner_->card_loop();
  });
}

void CardMount::note_error(const char *what) {
  this->card_errors_++;
  if (this->card_error_run_.load() < 250) this->card_error_run_++;
  ESP_LOGW(TAG, "Card %s error (%" PRIu32 " since the start, %u in a row)", what, this->card_errors_.load(),
           unsigned(this->card_error_run_.load()));
  this->owner_->card_wake();  // loop() decides whether the card has to be started afresh
}

bool CardMount::refresh_free() {
  uint64_t total = 0, free = 0;
  const bool said = esp_vfs_fat_info(BASE_PATH, &total, &free) == ESP_OK;
  this->free_bytes_ = said ? free : 0;
  return said;
}

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
