#pragma once

// The card itself: its power, the mount and the tries after a mount that failed, the count of read and write
// errors, and its free room. Owns "mounted".
//
// Who calls: loop(), unmount(), restart(), hold() and retry_now() on the main loop only. The mount runs in a task
// of its own (one at a time, started by loop()); it writes only the atomics here and tells the owner through
// Owner::card_fresh()/card_ready(). note_error(), note_ok(), refresh_free(), spend() and give_back() are called
// from any task (the play task and its card writer, the download task, the web server's task): atomics, no lock.
// Whether the card may be unmounted is not decided here: loop() is handed the answer (card_use.h).

#include "card_use.h"
#include "resilience.h"

#include "esphome/core/defines.h"

#ifdef USE_ESP32

#include "esphome/core/hal.h"

#include <sd_protocol_types.h>

#include <atomic>
#include <cmath>
#include <functional>

namespace esphome::sd_cache {

class CardMount {
 public:
  // What the card needs of the component that has it.
  class Owner {
   public:
    // A named timer on the main loop, and its cancelling. Main loop.
    virtual void card_timer(const char *name, uint32_t ms, std::function<void()> &&f) = 0;
    virtual void card_timer_cancel(const char *name) = 0;
    // The card is wanted at all (for the sounds on it, or the cache). Main loop.
    virtual bool card_wanted() const = 0;
    // Have loop() run again: card_loop() from the main loop, card_wake() from any task.
    virtual void card_loop() = 0;
    virtual void card_wake() = 0;
    // The file system is there but nothing else may use it yet: what a power cut left is cleared away and the
    // cache is counted. Mount task.
    virtual void card_fresh() = 0;
    // The card now counts as mounted. Mount task.
    virtual void card_ready() = 0;
    // The card is about to be unmounted: nothing may stay open on it. Main loop.
    virtual void card_before_unmount() = 0;
  };

  void set_owner(Owner *owner) { this->owner_ = owner; }
  void set_power_pin(GPIOPin *pin) { this->power_pin_ = pin; }
  GPIOPin *power_pin() const { return this->power_pin_; }
  void setup();

  // Powers and mounts a card that is wanted, puts away one that is not (when `use` says no task has a file open on
  // it), starts one afresh that fails, and sets the next try after a mount that failed. Main loop.
  void loop(bool wanted, const CardUse &use);
  // Nothing left for loop() to do until something changes.
  bool quiet(bool wanted) const;
  // The card is wanted again: a mount that failed earlier is forgotten. Main loop.
  void want() { this->mount_failed_ = false; }
  // Somebody wants a sound from a card that is not mounted: do not wait for the next timed try. Main loop.
  void retry_now();
  void unmount();
  // The card mounted and now fails: see resilience.h. Only while nothing uses the card. Main loop.
  void restart();
  // After an unmount for a power-off: the card's power is taken away and it is left alone for `ms`. Main loop.
  void hold(uint32_t ms);

  bool is_mounted() const { return this->mounted_.load(); }
  bool mounting() const { return this->mounting_.load(); }
  bool held() const { return this->hold_mount_; }
  void fill(CardUse &use) const {
    use.mounted = this->mounted_.load();
    use.held = this->hold_mount_;
    use.mounting = this->mounting_.load();
  }
  sdmmc_card_t *card() const { return this->card_; }

  // The card is wanted and did not mount, or it mounted and now fails (resilience.h).
  bool problem(bool wanted) const {
    return card_in_trouble(wanted, this->mounted_.load(), this->mount_failures_.load(), this->card_error_run_.load());
  }
  // Read and write errors on the card since the start (a file that is not there is not one).
  uint32_t errors() const { return this->card_errors_.load(); }
  uint8_t error_run() const { return this->card_error_run_.load(); }
  void note_error(const char *what);
  void note_ok() { this->card_error_run_ = 0; }

  // The card's free room: refresh_free() is the one place that asks the card, and keeps the answer. False (and 0)
  // when the card does not say. Called after everything that adds or removes a file. The first answer after a
  // mount can take seconds (a FAT scan); the card's file system keeps count from then on. The cache's writer takes
  // off what it writes as it goes (spend) and puts back what it deletes (give_back).
  bool refresh_free();
  uint64_t free_bytes() const { return this->free_bytes_.load(); }
  void spend(uint64_t bytes) { this->free_bytes_ -= bytes; }
  void give_back(uint64_t bytes) { this->free_bytes_ += bytes; }
  // In MB; NAN while not mounted.
  float free_mb() const { return this->mounted_.load() ? float(this->free_bytes_.load() >> 20) : NAN; }

 protected:
  static void mount_task_(void *arg);
  void mount_();
  void retry_();

  Owner *owner_{nullptr};
  GPIOPin *power_pin_{nullptr};
  bool powered_{false};
  bool hold_mount_{false};
  sdmmc_card_t *card_{nullptr};
  std::atomic<bool> mounted_{false};
  std::atomic<bool> mounting_{false};
  // Set by the mount task on failure; cleared when the card is wanted again, and by each further try.
  std::atomic<bool> mount_failed_{false};
  // Mounts that failed in a row (0 once it is mounted). A try follows each, see mount_retry_ms().
  std::atomic<uint8_t> mount_failures_{0};
  std::atomic<uint32_t> card_errors_{0};
  std::atomic<uint8_t> card_error_run_{0};
  std::atomic<uint64_t> free_bytes_{0};
};

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
