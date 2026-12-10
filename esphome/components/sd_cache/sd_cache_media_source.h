#pragma once

#include "esphome/core/defines.h"
#include "audio_ext.h"
#include "cache_store.h"
#include "card_mount.h"
#include "card_use.h"
#include "library_service.h"
#include "local_library.h"
#include "library_fetch.h"
#include "play_session.h"
#include "player_tuning.h"
#include "recordings.h"
#include "seek_math.h"
#include "resilience.h"

#ifdef USE_ESP32

#include "esphome/components/audio/audio.h"
#include "esphome/components/media_source/media_source.h"
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/core/static_task.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <cmath>
#include <string>
#include <vector>

namespace esphome::sd_cache {

// Media source for http(s) URLs with an optional cache on the SD card. A cache hit is read from the card; a miss is
// streamed from the web and copied to the card while it plays, then kept only if the download completed. With
// caching off (or no card) it just streams. Either way mono is sent as stereo and slow downloads are pre-buffered.
//
// This class is the coordinator: it decides what the card is wanted for, starts and ends a playback, and reports
// its state. The work is in its parts: the card (card_mount.h), the cache on it (cache_store.h), one pass through
// a sound (play_session.h) and the library of sounds on the card (library_service.h).
//
// Threading: the public API, play_uri(), handle_command() and loop() run on the main loop. The card is mounted and
// each playback runs in its own task; they report back through atomics that loop() picks up.
class SdCacheMediaSource final : public Component,
                                 public media_source::MediaSource,
                                 public CardMount::Owner,
                                 public LibraryService::Owner {
 public:
  SdCacheMediaSource() {
    this->card_.set_owner(this);
    this->library_.set_owner(this);
  }
  void setup() override;
  void loop() override;
  void dump_config() override;
  // Unmount before an OTA/restart, so no file is left open.
  void on_shutdown() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_power_pin(GPIOPin *pin) { this->card_.set_power_pin(pin); }
  void set_directory(const std::string &dir) { this->cache_.set_directory(dir); }
  void set_max_size_mb(uint32_t mb) { this->cache_.set_max_size(uint64_t(mb) << 20); }
  void set_min_free_mb(uint32_t mb) { this->cache_.set_min_free(uint64_t(mb) << 20); }
  void set_max_file_mb(uint32_t mb) { this->cache_.set_max_file(uint64_t(mb) << 20); }
  void add_exclude(const std::string &pattern) { this->cache_.add_exclude(pattern); }
  void add_ignore_query_param(const std::string &param) { this->cache_.add_ignore_query_param(param); }

  // The toggle. Enabling powers and mounts the card; disabling stops taking URLs, then unmounts and powers the card
  // off once nothing is playing from it. Main loop only.
  void set_enabled(bool enabled);
  bool is_enabled() const { return this->enabled_; }
  // Library access keeps the same SD mount alive, even when web caching is off. Main loop only.
  void set_library_enabled(bool enabled);
  bool is_library_enabled() const { return this->library_enabled_; }
  // The library of sounds on the card (library_service.h). Main loop, except recording_write(): the web server's
  // task, between a begin and a finish it has itself waited for.
  LibraryPage library_page(const std::string &directory = "/", int32_t offset = 0, int32_t limit = 32) {
    return this->library_.page(directory, offset, limit);
  }
  LibraryChunk library_read(const std::string &path, int32_t offset, int32_t length) {
    return this->library_.read(path, offset, length);
  }
  std::string stock_routines(std::string &out) { return this->library_.stock_routines(out); }
  std::string library_fetch(const std::string &url, const std::string &path, bool replace) {
    return this->library_.fetch(url, path, replace);
  }
  fetch::Status library_fetch_status() { return this->library_.fetch_status(); }
  void library_fetch_cancel() { this->library_.fetch_cancel(); }
  std::string recording_begin(const std::string &name, uint64_t bytes) { return this->library_.recording_begin(name, bytes); }
  std::string recording_write(const uint8_t *data, size_t size) { return this->library_.recording_write(data, size); }
  std::string recording_finish(std::string &path) { return this->library_.recording_finish(path); }
  void recording_abort() { this->library_.recording_abort(); }
  void recording_abort_page() { this->library_.recording_abort_page(); }
  // The same recording in pieces, through Home Assistant's actions (recording_pieces.h).
  using PiecesReply = LibraryService::PiecesReply;
  PiecesReply recording_pieces_begin(const std::string &name, int32_t size, const std::string &crc) {
    return this->library_.pieces_begin(name, size, crc);
  }
  PiecesReply recording_pieces_put(int32_t transfer, int32_t offset, const char *text, size_t length) {
    return this->library_.pieces_put(transfer, offset, text, length);
  }
  PiecesReply recording_pieces_finish(int32_t transfer) { return this->library_.pieces_finish(transfer); }
  PiecesReply recording_pieces_cancel(int32_t transfer) { return this->library_.pieces_cancel(transfer); }
  bool recording_active() const { return this->library_.recording_active(); }
  uint32_t recording_idle_ms() const { return this->library_.recording_idle_ms(); }
  std::string recording_delete(const std::string &path) { return this->library_.recording_delete(path); }
  std::string recording_rename(const std::string &path, const std::string &title, std::string &new_path) {
    return this->library_.recording_rename(path, title, new_path);
  }

  bool is_mounted() const { return this->card_.is_mounted(); }
  // Delete every cached file (only while idle). Main loop only.
  void clear_cache();
  uint32_t cache_files() const { return this->cache_.files(); }
  float cache_used_mb() const { return this->cache_.used_mb(); }
  /// The card is wanted (for the sounds on it, or the cache) and did not mount, or it mounted and now fails: two
  /// read or write errors in a row (resilience.h). For a "problem" sensor.
  bool card_problem() const { return this->card_.problem(this->enabled_ || this->library_enabled_); }
  /// Read and write errors on the card since the start (a file that is not there is not one).
  uint32_t card_errors() const { return this->card_.errors(); }
  /// Free space on the card in MB (asked of the card at the mount and after every file that was added or removed,
  /// less what the cache has written since); NAN while not mounted.
  float card_free_mb() const { return this->card_.free_mb(); }
  /// The task that plays, or the one that mounts the card, has not ended when it should have (resilience.h). While
  /// that lasts every new sound is refused; only a restart ends it.
  bool task_stuck() const { return this->stuck_.load() != Stuck::NO; }
  // A stream broke off and the rest is being asked for on a new connection (for up to two minutes). The player
  // stays "playing" meanwhile, so that what started it does not take it as ended; the room may be silent once the
  // buffer has run out. This says so.
  bool reconnecting() const { return PlaySession::reconnecting(); }
  /// Before the unit switches itself off: playing is ended, the card unmounted and its power taken away, so that
  /// nothing is open on it when the power goes. Safe to call again. Main loop only.
  void prepare_power_off();
  uint32_t hits() const { return this->control_.hits.load(); }
  uint32_t misses() const { return this->control_.misses.load(); }
  // URI of the cached file `step` places after (negative: before) the one playing or last played, wrapping around,
  // in file-name order; "" if the card isn't mounted or the cache is empty. Play it through the media player. Main
  // loop only.
  std::string cached_uri(int step);

  // Where the playback is, in ms from the start of the file; -1 when nothing is playing here. It is the position of
  // the audio handed to the player, which the speaker plays a fraction of a second later. Main loop.
  int32_t position_ms() const;
  // The file's length in ms when the file says (WAV; an MP3 whose first frame was read), else 0. Main loop.
  uint32_t duration_ms() const { return this->play_running_.load() ? this->control_.duration_ms.load() : 0; }
  // Playing and not paused. Main loop.
  bool is_moving() const { return this->play_running_.load() && !this->control_.paused.load(); }
  // What is playing: the URI as it was given to play_uri(), "" when idle. Main loop.
  const std::string &current_uri() const;
  // Continue from `position_ms` instead of where the playback is. `duration_hint_ms`: the track's length if the
  // caller knows it, for files that do not say. The playback stays PLAYING (or PAUSED); the file is read again from
  // the new place. False when nothing is playing here or the file cannot be searched (FLAC, a WAV from the web, a
  // download of unknown size, an MP3 of unknown length with no hint). Main loop.
  bool seek(uint32_t position_ms, uint32_t duration_hint_ms = 0);

  // MediaSource
  bool play_uri(const std::string &uri) override;
  void handle_command(media_source::MediaSourceCommand command) override;
  bool can_handle(const std::string &uri) const override;

  // What the card asks of its owner (card_mount.h).
  void card_timer(const char *name, uint32_t ms, std::function<void()> &&f) override { this->set_timeout(name, ms, std::move(f)); }
  void card_timer_cancel(const char *name) override { this->cancel_timeout(name); }
  bool card_wanted() const override { return this->enabled_ || this->library_enabled_; }
  void card_loop() override { this->enable_loop(); }
  void card_wake() override { this->enable_loop_soon_any_context(); }
  void card_fresh() override;
  void card_ready() override;
  void card_before_unmount() override;
  // What the library asks of its owner (library_service.h).
  CardUse card_use() const override { return this->card_use_(); }
  const std::string &library_playing_uri() const override { return this->play_url_; }
  void library_wake() override { this->enable_loop_soon_any_context(); }

 protected:
  static void play_task_(void *arg);
  // Pass after pass until the sound is over (resilience.h says when another follows). Play task.
  void play_();

  // Who is using the card (card_use.h): every "may this begin" and "may the card be put away" asks this. Main loop.
  CardUse card_use_() const;
  // Before the card is unmounted for a power-off or a restart: playing and a download are asked to end and given a
  // moment. False when a task still has the card after that; it is then left mounted.
  bool put_card_away_();
  // Tasks that do not end: see resilience.h.
  void watch_tasks_();

  CardMount card_;
  CacheStore cache_{card_};
  LibraryService library_{card_};

  bool enabled_{false};
  bool library_enabled_{false};
  std::atomic<Stuck> stuck_{Stuck::NO};
  bool stop_seen_{false}, mount_seen_{false};
  uint32_t stop_since_ms_{0}, mount_since_ms_{0};

  // Cache key or file name of the last playback, the starting point for cached_uri(). Main loop only.
  std::string last_played_;
  // Current playback, owned by the play task while play_running_ is set.
  std::string play_url_;
  bool play_caching_{false};  // caching on and card mounted when this playback started
  std::atomic<bool> play_running_{false};
  // What the main loop and the play task tell each other (play_session.h).
  PlayControl control_;
  // The play task's stack lives in PSRAM, like its helpers' (play_session.h). A finished task parks itself; its
  // owner deletes it.
  StaticTask play_task_mem_;
  PlayTasks tasks_;
  bool reported_playing_{false};
  bool error_pending_{false};  // ERROR was reported; report IDLE on the next loop
};

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
