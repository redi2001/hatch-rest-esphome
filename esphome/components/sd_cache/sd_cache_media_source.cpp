#include "sd_cache_media_source.h"
// The coordinator. Everything here runs on the main loop, except play_task_() and play_() (the play task), and
// card_fresh() and card_ready() (the mount task). The tasks report through atomics that loop() picks up; no lock.

#ifdef USE_ESP32

#include "card_paths.h"
#include "memory_sounds.h"

#include "esphome/core/log.h"

#include <cinttypes>
#include <cstring>

namespace esphome::sd_cache {

static const char *const TAG = "sd_cache";

void SdCacheMediaSource::setup() {
  this->cache_.setup();
  this->card_.setup();
}

void SdCacheMediaSource::dump_config() { this->cache_.dump_config(this->enabled_, this->card_.is_mounted()); }

// ---------------------------------------------------------------- the card: what it is wanted for, who uses it

void SdCacheMediaSource::set_enabled(bool enabled) {
  if (enabled == this->enabled_)
    return;
  this->enabled_ = enabled;
  ESP_LOGI(TAG, "Caching %s", enabled ? "enabled" : "disabled");
  if (enabled)
    this->card_.want();
  this->enable_loop();  // loop() mounts or unmounts the card to match
}

void SdCacheMediaSource::set_library_enabled(bool enabled) {
  this->library_enabled_ = enabled;
  if (enabled)
    this->card_.want();
  this->enable_loop();
}

CardUse SdCacheMediaSource::card_use_() const {
  CardUse use;
  this->card_.fill(use);
  use.library = this->library_enabled_;
  use.playing = this->play_running_.load();
  use.caching = use.playing && this->play_caching_;
  this->library_.fill(use);
  return use;
}

// The file system is there, and nothing else can reach it yet (mount task). What a power cut left of a download or
// an upload goes before anything can list or play it (library_fetch.h); then the cache is counted.
void SdCacheMediaSource::card_fresh() {
  fetch::recover(BASE_PATH);
  this->library_.forget_folders();
  this->cache_.scan();
}

void SdCacheMediaSource::card_ready() {
  ESP_LOGI(TAG, "Card mounted: cache %" PRIu32 " files, %.1f MB; card free %" PRIu32 " MB", this->cache_.files(),
           this->cache_.used_mb(), uint32_t(this->card_.free_bytes() >> 20));
}

// Nothing stays open on a card that is put away: a recording that is coming in is given up. What was read of its
// folders is forgotten.
void SdCacheMediaSource::card_before_unmount() {
  this->library_.recording_abort();
  this->library_.forget_folders();
}

void SdCacheMediaSource::loop() {
  // A playback task finished: report it, once the task is really gone (end_report() in resilience.h; until then
  // this is looked at again on every pass). ERROR first if it failed, then IDLE on the next pass.
  if (this->reported_playing_ && !this->play_running_.load()) {
    switch (end_report(true, false, this->play_task_mem_.destroy(), this->control_.failed.load())) {
      case EndReport::ERROR_THEN_IDLE:
        this->reported_playing_ = false;
        this->set_state_(media_source::MediaSourceState::ERROR);
        this->error_pending_ = true;
        return;
      case EndReport::IDLE:
        this->reported_playing_ = false;
        this->set_state_(media_source::MediaSourceState::IDLE);
        break;
      default:
        break;
    }
  }
  if (this->error_pending_) {
    this->error_pending_ = false;
    this->set_state_(media_source::MediaSourceState::IDLE);
  }

  this->watch_tasks_();

  // Cache and library share exactly one card mount.
  const bool need_card = this->enabled_ || this->library_enabled_;
  const CardUse use = this->card_use_();
  // Nothing may be added to a card that is being put away: a download is told to end. A sound plays on to its
  // end.
  if (use.mounted && !need_card && use.must_stop_fetching())
    this->library_.fetch_cancel();
  this->card_.loop(need_card, use);
  this->library_.pieces_loop();

  // Nothing left to do until the toggle changes or a playback starts; a playback is watched until its end has been
  // told.
  // ... and a recording that comes in pieces until it is over or given up.
  if (this->card_.quiet(need_card) && !this->play_running_.load() && !this->reported_playing_ && !this->error_pending_ &&
      !this->library_.pieces_active())
    this->disable_loop();
}

// Before the unit switches itself off (hatch_plus_power's on_before_power_off). The original flushes its card at
// this point; here the card, which is mounted for writing, is unmounted and its power taken away. If the unit stays
// on after all (a source came back, or the power chip did not take the command) the card is mounted again after
// POWER_OFF_HOLD_MS. A second call while the card is away does nothing.
void SdCacheMediaSource::prepare_power_off() {
  if (!this->card_.is_mounted() || this->card_.held()) return;
  if (!this->put_card_away_()) {
    ESP_LOGW(TAG, "The card could not be put away before the power-off: a task still uses it");
    return;
  }
  this->card_.hold(POWER_OFF_HOLD_MS);
}

// Everything that has a file open on the card is asked to end (a sound, a download) and given a second to do so;
// then the card is unmounted. When a task still has it after that (a download waiting on its server can take longer
// to notice), the card stays mounted: unmounting under a task that writes is worse than a file left half-written,
// which the next mount clears away (fetch::recover). An upload is given up by the unmount itself.
bool SdCacheMediaSource::put_card_away_() {
  CardUse use = this->card_use_();
  if (use.must_stop_playing())
    this->control_.stop_requested = true;
  if (use.must_stop_fetching())
    this->library_.fetch_cancel();
  for (int i = 0; i < 50 && !use.may_unmount() && !use.mounting; i++) {
    vTaskDelay(pdMS_TO_TICKS(20));
    use = this->card_use_();
  }
  if (!use.may_unmount())
    return false;
  this->card_.unmount();
  return true;
}

// Tasks that do not end (resilience.h). Main loop; it runs for as long as a play or a mount is under way.
void SdCacheMediaSource::watch_tasks_() {
  const uint32_t now = millis();
  const bool playing = this->play_running_.load(), stopping = playing && this->control_.stop_requested.load();
  const bool mounting = this->card_.mounting();
  if (stopping && !this->stop_seen_) this->stop_since_ms_ = now;
  this->stop_seen_ = stopping;
  if (mounting && !this->mount_seen_) this->mount_since_ms_ = now;
  this->mount_seen_ = mounting;
  // (The member of the same name hides the rule in resilience.h: named in full.)
  const Stuck stuck = sd_cache::task_stuck(playing, now, this->control_.beat_ms.load(), stopping, this->stop_since_ms_, mounting,
                                 this->mount_since_ms_);
  if (stuck == this->stuck_.load()) return;
  if (stuck != Stuck::NO)
    ESP_LOGE(TAG, "Stuck: %s. Sounds are refused until the unit restarts", stuck_text(stuck));
  else
    ESP_LOGW(TAG, "No longer stuck");
  this->stuck_ = stuck;
}

void SdCacheMediaSource::on_shutdown() {
  this->recording_abort();
  this->put_card_away_();
}

// ---------------------------------------------------------------- the cache

void SdCacheMediaSource::clear_cache() {
  if (this->card_use_().may_start(CardUse::Kind::CLEAR_CACHE) != nullptr) {
    ESP_LOGW(TAG, "Clear cache: card not mounted or a playback is running");
    return;
  }
  this->cache_.clear();
}

std::string SdCacheMediaSource::cached_uri(int step) {
  if (!this->card_.is_mounted())
    return "";
  const std::string name = this->cache_.step_name(this->last_played_, step);
  return name.empty() ? "" : std::string(LOCAL_SCHEME) + name;
}

// ---------------------------------------------------------------- MediaSource

bool SdCacheMediaSource::can_handle(const std::string &uri) const {
  // Every web URL: with caching off (or no card) this source still streams, so mono gets sent as stereo.
  return is_memory_sound(uri) || uri.starts_with("http://") || uri.starts_with("https://") || uri.starts_with(LOCAL_SCHEME) ||
         !library::uri_path(uri).empty();
}

bool SdCacheMediaSource::play_uri(const std::string &uri) {
  if (!this->can_handle(uri) || !this->has_listener())
    return false;
  if (this->get_state() != media_source::MediaSourceState::IDLE || this->play_running_.load()) {
    ESP_LOGE(TAG, "Cannot play '%s': source is busy", uri.c_str());
    return false;
  }
  const bool tone = is_memory_sound(uri);
  const bool local = !tone && (uri.starts_with(LOCAL_SCHEME) || !library::uri_path(uri).empty());
  if (local && !this->card_.is_mounted()) {
    ESP_LOGE(TAG, "Cannot play '%s': card not mounted", uri.c_str());
    // Somebody wants a sound from it now: do not wait for the next timed try.
    this->card_.retry_now();
    return false;
  }
  this->last_played_ = tone || !library::uri_path(uri).empty()
                           ? ""
                           : (local ? uri.substr(strlen(LOCAL_SCHEME)) : this->cache_.key(uri));
  this->play_url_ = uri;
  this->play_caching_ = !tone && this->enabled_ && this->card_.is_mounted();
  this->control_.seek_requested = false;
  this->control_.seekable = false;
  this->control_.duration_ms = 0;
  this->control_.base_ms = 0;
  this->control_.out_frames = 0;
  this->control_.stop_requested = false;
  this->control_.paused = false;
  this->control_.failed = false;
  if (!this->play_task_mem_.destroy()) {  // the previous playback's task hasn't been swapped out yet
    ESP_LOGW(TAG, "Previous playback still winding down");
    return false;
  }
  this->control_.beat_ms = millis();
  this->play_running_ = true;
  if (!this->play_task_mem_.create(SdCacheMediaSource::play_task_, "sd_cache", PLAY_TASK_STACK, this, PLAY_TASK_PRIORITY,
                                   true)) {
    ESP_LOGE(TAG, "Could not start the playback task");
    this->play_running_ = false;
    return false;
  }
  this->reported_playing_ = true;
  this->set_state_(media_source::MediaSourceState::PLAYING);
  this->enable_loop();
  return true;
}

int32_t SdCacheMediaSource::position_ms() const {
  if (!this->play_running_.load())
    return -1;
  const uint32_t rate = this->control_.out_rate.load();
  const uint64_t played_ms = rate != 0 ? this->control_.out_frames.load() * 1000 / rate : 0;
  return int32_t(std::min<uint64_t>(this->control_.base_ms.load() + played_ms, INT32_MAX));
}

const std::string &SdCacheMediaSource::current_uri() const {
  static const std::string none;
  return this->play_running_.load() ? this->play_url_ : none;
}

bool SdCacheMediaSource::seek(uint32_t position_ms, uint32_t duration_hint_ms) {
  if (!this->play_running_.load() || this->control_.stop_requested.load() || !this->control_.seekable.load())
    return false;
  if (this->control_.duration_ms.load() == 0 && duration_hint_ms == 0)
    return false;
  this->control_.seek_ms = position_ms;
  this->control_.seek_hint_ms = duration_hint_ms;
  this->control_.seek_requested = true;
  return true;
}

void SdCacheMediaSource::handle_command(media_source::MediaSourceCommand command) {
  switch (command) {
    case media_source::MediaSourceCommand::STOP:
      this->control_.stop_requested = true;
      break;
    case media_source::MediaSourceCommand::PAUSE:
      if (this->get_state() != media_source::MediaSourceState::PLAYING)
        break;
      this->set_state_(media_source::MediaSourceState::PAUSED);
      this->control_.paused = true;
      break;
    case media_source::MediaSourceCommand::PLAY:
      if (this->get_state() != media_source::MediaSourceState::PAUSED)
        break;
      this->set_state_(media_source::MediaSourceState::PLAYING);
      this->control_.paused = false;
      break;
    // From the player (speaker_source patch). Also applies to a playback already running.
    case media_source::MediaSourceCommand::REPEAT_ONE:
      this->control_.repeat = true;
      break;
    case media_source::MediaSourceCommand::REPEAT_OFF:
    case media_source::MediaSourceCommand::REPEAT_ALL:
      this->control_.repeat = false;
      break;
    default:
      break;
  }
}

// ---------------------------------------------------------------- playback

// Park a finished StaticTask; its owner deletes it with destroy().
static void park() {
  while (true)
    vTaskSuspend(nullptr);
}

void SdCacheMediaSource::play_task_(void *arg) {
  auto *self = static_cast<SdCacheMediaSource *>(arg);
  self->play_();
  self->play_running_ = false;
  self->enable_loop_soon_any_context();
  park();
}

// With repeat one, start the file again as soon as a pass ends. The source stays PLAYING throughout, so the player
// never finishes the speaker, and the decoded audio still queued in the speaker covers the next pass's start-up.
// After a miss, the writer has usually finished by the end of the pass, so later passes play from the card.
void SdCacheMediaSource::play_() {
  bool again = false;
  PlayCarry carry;
  while (true) {
    // Another pass after a seek (the carry says from where) and at the end of a file on repeat; never after a pass
    // that failed, also not when what fed it gave up part-way (pass_end() in resilience.h).
    PlaySession session(this, this->card_, this->cache_, this->control_, carry, this->tasks_, this->play_url_,
                        this->play_caching_);
    const PassEnd end = session.run(again);
    if (this->control_.stop_requested.load() || !pass_again(end, this->control_.repeat.load()))
      break;
    again = true;
  }
}

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
