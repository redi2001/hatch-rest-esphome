#pragma once

#include "esphome/core/defines.h"
#include "audio_level.h"

#ifdef USE_ESP32

#include "esphome/components/audio/audio.h"
#include "esphome/components/media_source/media_source.h"
#include "esphome/components/media_player/media_player.h"
#include "esphome/components/speaker/speaker.h"

#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"

#include <array>
#include <atomic>
#include <memory>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

namespace esphome::speaker_source {

// THREADING MODEL:
// This component coordinates media sources that run their own decode tasks with speakers
// that have their own playback callback tasks. Three thread contexts exist:
//
// - Main loop task: setup(), loop(), dump_config(), handle_media_state_changed_(),
//   handle_volume_request_(), handle_mute_request_(), handle_play_uri_request_(),
//   set_volume_(), set_mute_state_(), control(), get_source_state_(),
//   find_source_for_uri_(), try_execute_play_uri_(), save_volume_restore_state_(),
//   process_control_queue_(), discard_pending_playback_(), handle_player_command_(), queue_command_(), queue_play_current_()
//
// - Media source task(s): handle_media_output_() via SourceBinding::write_audio().
//   Called from each source's decode task thread when streaming audio data.
//   Reads ps.active_source (atomic), writes ps.pending_frames (atomic), and calls
//   ps.speaker methods (speaker pointer is immutable after setup).
//
// - Speaker callback task: handle_speaker_playback_callback_() via speaker's
//   add_audio_output_callback(). Called when the speaker finishes writing frames to the DAC.
//   Reads ps.active_source (atomic), writes ps.pending_frames (atomic), and calls
//   active_source->notify_audio_played().
//
// control() is only called from the main loop (HA/automation commands).
// Source tasks use defer() for all requests (volume, mute, play_uri).
//
// Thread-safe communication:
// - FreeRTOS queue (media_control_command_queue_): control() -> loop() for play/command dispatch
// - defer(): SourceBinding::request_volume/request_mute/request_play_uri -> main loop
// - Atomic fields (active_source, pending_frames): shared between all three thread contexts
//
// Non-atomic pipeline fields (last_source, stopping_source, pending_source, playlist,
// playlist_index, repeat_mode) are only accessed from the main loop thread.

enum Pipeline : uint8_t {
  MEDIA_PIPELINE = 0,
  ANNOUNCEMENT_PIPELINE = 1,
};

enum RepeatMode : uint8_t {
  REPEAT_OFF = 0,
  REPEAT_ONE = 1,
  REPEAT_ALL = 2,
};

// Forward declaration
class SpeakerSourceMediaPlayer;

/// @brief Per-source listener binding that captures the source pointer at registration time.
/// Each binding implements MediaSourceListener and forwards callbacks to the player with the source identified.
/// Defined before PipelineContext so pipelines can own their bindings directly.
struct SourceBinding : public media_source::MediaSourceListener {
  SourceBinding(SpeakerSourceMediaPlayer *player, media_source::MediaSource *source, uint8_t pipeline)
      : player(player), source(source), pipeline(pipeline) {}
  SpeakerSourceMediaPlayer *player;
  media_source::MediaSource *source;
  uint8_t pipeline;

  // Implementations are in the .cpp file because SpeakerSourceMediaPlayer is only forward-declared here
  size_t write_audio(const uint8_t *data, size_t length, uint32_t timeout_ms,
                     const audio::AudioStreamInfo &stream_info) override;
  void report_state(media_source::MediaSourceState state) override;
  void request_volume(float volume) override;
  void request_mute(bool is_muted) override;
  void request_play_uri(const std::string &uri) override;
};

/// @brief Timeout IDs for playlist delay, indexed by Pipeline enum
static constexpr uint32_t PIPELINE_TIMEOUT_IDS[] = {1, 2};
/// @brief Hatch: timeout IDs for "the source that was asked to stop has not stopped", indexed by Pipeline enum
static constexpr uint32_t STOP_TIMEOUT_IDS[] = {11, 12};
/// @brief Hatch: how long a source may take to report IDLE after STOP before the pipeline is taken from it
static constexpr uint32_t SOURCE_STOP_TIMEOUT_MS = 2000;

struct PipelineContext {
  speaker::Speaker *speaker{nullptr};
  optional<media_player::MediaPlayerSupportedFormat> format;

  std::atomic<media_source::MediaSource *> active_source{nullptr};
  media_source::MediaSource *last_source{nullptr};
  media_source::MediaSource *stopping_source{nullptr};  // Source we've asked to stop, awaiting IDLE
  media_source::MediaSource *pending_source{nullptr};   // Source we've asked to play, awaiting PLAYING
  // Hatch: a source that was asked to stop and is expected to report IDLE soon, and one that never did and was
  // released from the pipeline while still not IDLE (see handle_stop_timeout_()).
  media_source::MediaSource *stop_expected_source{nullptr};
  media_source::MediaSource *abandoned_source{nullptr};

  // Each SourceBinding pairs a MediaSource* with its listener implementation.
  // Uses unique_ptr so binding addresses are stable and set_listener() can be called in add_media_source().
  // Uses std::vector because the count varies across instances (multiple speaker_source media players may exist).
  std::vector<std::unique_ptr<SourceBinding>> sources;

  // Dynamic allocation is unavoidable here: URIs from Home Assistant are arbitrary-length strings
  // (media URLs with tokens can easily exceed 500 bytes), and playlist size is unbounded.
  // Pre-allocating fixed buffers would waste significant RAM when idle without covering worst cases.
  std::vector<std::string> playlist;
  size_t playlist_index{0};
  RepeatMode repeat_mode{REPEAT_OFF};
  uint32_t playlist_delay_ms{0};
  // Hatch: whether the item playing now has handed any audio to the speaker. With repeat one, an item that ends
  // having played nothing (a card file that is not there, a stream that cannot be reached) used to be started again at
  // once, and again: about twelve times a second, without end. It is tried again every few
  // seconds instead (NO_SOUND_RETRY_MS), which still picks up a stream that comes back.
  std::atomic<bool> item_heard{false};
  // Hatch: the item's source reported ERROR before it went idle (it broke off: a card that stopped answering, a
  // download that was given up). With repeat one it is then tried again after the same pause as an item that played
  // nothing, not started over at once as if it had been heard out. Main loop only.
  bool item_failed{false};

  // When non-empty, playlist_index indexes into these vectors
  // which contain the actual playlist indices in shuffled order
  std::vector<size_t> shuffle_indices;

  // Track frames sent to speaker to correlate with playback callbacks.
  // Atomic because it is written from the main loop/source tasks and read/decremented from the speaker playback
  // callback.
  std::atomic<uint32_t> pending_frames{0};

  /// @brief Check if this pipeline is configured (has a speaker assigned)
  bool is_configured() const { return this->speaker != nullptr; }
};

struct MediaPlayerControlCommand {
  enum Type : uint8_t {
    PLAY_URI,          // Clear playlist, reset index, add URI, queue PLAY_CURRENT
    ENQUEUE_URI,       // Add URI to playlist, queue PLAY_CURRENT if idle
    PLAYLIST_ADVANCE,  // Advance index (or wrap for repeat_all), queue PLAY_CURRENT if more items
    PLAY_CURRENT,      // Play item at current playlist index (can retry if speaker not ready)
    SEND_COMMAND,      // Send command to active source
  };
  Type type;
  uint8_t pipeline;  // MEDIA_PIPELINE or ANNOUNCEMENT_PIPELINE

  union {
    std::string *uri;  // Owned pointer, must delete after xQueueReceive (for PLAY_URI and ENQUEUE_URI)
    media_player::MediaPlayerCommand command;
  } data;
};

// Hatch: a limit below this would be a Hatch that cannot be heard.
static constexpr float VOLUME_LIMIT_LOWEST = 0.1f;
struct VolumeRestoreState {
  float volume;
  bool is_muted;
};

class SpeakerSourceMediaPlayer final : public Component, public media_player::MediaPlayer {
  friend struct SourceBinding;

 public:
  float get_setup_priority() const override { return esphome::setup_priority::PROCESSOR; }
  void setup() override;
  void loop() override;
  void dump_config() override;

  // MediaPlayer implementations
  media_player::MediaPlayerTraits get_traits() override;
  bool is_muted() const override { return this->is_muted_; }

  // Percentage to increase or decrease the volume for volume up or volume down commands
  void set_volume_increment(float volume_increment) { this->volume_increment_ = volume_increment; }

  // Volume used initially on first boot when no volume had been previously saved
  void set_volume_initial(float volume_initial) { this->volume_initial_ = volume_initial; }

  void set_volume_max(float volume_max) { this->volume_max_ = volume_max; }
  // Hatch: the loudest the volume may be set (0.1 to 1; 1 is no limit), kept on the device. Whatever asks for more
  // (a button, an app, a favourite, a schedule, a phone's volume through Spotify) gets this much: the volume is
  // held here, where every one of them passes. Unlike volume_max it does not rescale the levels below it.
  void set_volume_limit(float limit);
  float volume_limit() const { return this->volume_limit_; }

  /// @brief Hatch: how loud the audio now leaving the speaker is, relative to the last second or two, 0..1.
  /// Measured before the volume setting, so it does not depend on it. For light effects that follow the sound.
  float get_audio_level() const { return this->audio_level_; }
  /// @brief Hatch: whether audio is reaching the speaker's output now (silence inside a track counts; nothing for
  /// AUDIO_FLOWING_GAP_MS does not). Main loop only.
  bool audio_flowing() const { return this->audio_flowing_; }
  void set_volume_min(float volume_min) { this->volume_min_ = volume_min; }

  /// @brief Adds a media source to a pipeline and registers this player as its listener
  void add_media_source(uint8_t pipeline, media_source::MediaSource *media_source);

  void set_speaker(uint8_t pipeline, speaker::Speaker *speaker) { this->pipelines_[pipeline].speaker = speaker; }
  void set_format(uint8_t pipeline, const media_player::MediaPlayerSupportedFormat &format) {
    this->pipelines_[pipeline].format = format;
  }

  Trigger<> *get_mute_trigger() { return &this->mute_trigger_; }
  Trigger<> *get_unmute_trigger() { return &this->unmute_trigger_; }
  Trigger<float> *get_volume_trigger() { return &this->volume_trigger_; }

  void set_playlist_delay_ms(uint8_t pipeline, uint32_t delay_ms);

 protected:
  // Callbacks from source bindings (pipeline index is captured at binding creation time)
  size_t handle_media_output_(uint8_t pipeline, media_source::MediaSource *source, const uint8_t *data, size_t length,
                              uint32_t timeout_ms, const audio::AudioStreamInfo &stream_info);
  void handle_media_state_changed_(uint8_t pipeline, media_source::MediaSource *source,
                                   media_source::MediaSourceState state);
  void handle_volume_request_(float volume);
  void handle_mute_request_(bool is_muted);
  void handle_play_uri_request_(uint8_t pipeline, const std::string &uri, media_source::MediaSource *source = nullptr);
  // Hatch: the original firmware's volume law (see speaker_volume_()) and its four quieter files
  // (see apply_trim_for_uri_()).
  void apply_trim_for_uri_(const std::string &uri);
  float speaker_volume_(float volume) const;
  float file_trim_{1.0f};      // the share of its level a file is played at: 1, or less for those four
  bool file_is_wav_{false};
  // How many channels the sound now leaving has: noted by the output path (the decoding task), used by the main
  // loop. 0 until the first of it has left.
  std::atomic<uint8_t> stream_channels_{0};
  uint8_t applied_channels_{0};
  // Hatch: audio level (see note_audio_level_()). Written by the decoding task, read by the main loop.
  void note_audio_level_(const uint8_t *data, size_t bytes, const audio::AudioStreamInfo &stream_info,
                         uint32_t pending_frames);
  void update_audio_level_();
  // Readings wait until their sound is out of the speaker: at most LEVEL_WAIT_MAX_MS, 50 a second, so the store
  // holds that long and a little more.
  static constexpr uint32_t LEVEL_WAIT_MAX_MS = 3000;
  static constexpr size_t LEVEL_SLOTS = 192;
  std::array<std::atomic<uint32_t>, LEVEL_SLOTS> level_due_{};
  std::array<std::atomic<uint16_t>, LEVEL_SLOTS> level_peak_{};
  std::atomic<uint32_t> level_head_{0};
  uint32_t level_tail_{0}, level_updated_ms_{0}, level_heard_ms_{0};
  float level_heard_{0.0f}, audio_level_{0.0f};
  level::Meter level_meter_;
  float level_low_pass_{0.0f};  // decode task only: state of the bass filter
  float level_block_energy_{0.0f}, level_block_bass_{0.0f};  // decode task only: the 20 ms block being measured
  size_t level_block_count_{0};
  bool audio_flowing_{false};
  static constexpr uint32_t AUDIO_FLOWING_GAP_MS = 300;
  void expect_stop_(uint8_t pipeline, media_source::MediaSource *source);
  void handle_stop_timeout_(uint8_t pipeline, media_source::MediaSource *source);

  void handle_speaker_playback_callback_(uint32_t frames, int64_t timestamp, uint8_t pipeline);

  // Receives commands from HA or from the voice assistant component
  // Sends commands to the media_control_command_queue_
  void control(const media_player::MediaPlayerCall &call) override;

  /// @brief Updates this->volume and saves volume/mute state to flash for restoration if publish is true.
  void set_volume_(float volume, bool publish = true);

  /// @brief Sets the mute state.
  /// @param mute_state If true, audio will be muted. If false, audio will be unmuted
  /// @param publish If true, saves volume/mute state to flash for restoration
  void set_mute_state_(bool mute_state, bool publish = true);

  /// @brief Saves the current volume and mute state to the flash for restoration.
  void save_volume_restore_state_();

  /// @brief Determine media player state from a pipeline's active source
  /// @param media_source Active source (may be nullptr)
  /// @param playlist_active Whether the pipeline's playlist is in progress
  /// @param old_state Previous media player state (used for transition smoothing)
  /// @return The appropriate MediaPlayerState
  media_player::MediaPlayerState get_source_state_(media_source::MediaSource *media_source, bool playlist_active,
                                                   media_player::MediaPlayerState old_state) const;

  void process_control_queue_();
  void discard_pending_playback_(uint8_t pipeline);
  void handle_player_command_(media_player::MediaPlayerCommand player_command, uint8_t pipeline);
  bool try_execute_play_uri_(const std::string &uri, uint8_t pipeline);
  media_source::MediaSource *find_source_for_uri_(const std::string &uri, uint8_t pipeline);
  void queue_command_(MediaPlayerControlCommand::Type type, uint8_t pipeline);
  void queue_play_current_(uint8_t pipeline, uint32_t delay_ms = 0);
  // Hatch: tell the pipeline's simple sources whether one track repeats (see the .cpp).
  void send_repeat_to_sources_(uint8_t pipeline);

  /// @brief Maps playlist_index through shuffle indices if shuffle is active
  size_t get_playlist_position_(uint8_t pipeline) const;

  /// @brief Generates shuffled indices for the playlist, keeping current track at current position
  void shuffle_playlist_(uint8_t pipeline);

  /// @brief Clears shuffle indices and adjusts playlist_index to maintain current track
  void unshuffle_playlist_(uint8_t pipeline);

  QueueHandle_t media_control_command_queue_;

  // Pipeline context for media (index 0) and announcement (index 1) pipelines.
  // See THREADING MODEL at top of namespace for access rules.
  std::array<PipelineContext, 2> pipelines_;

  // Used to save volume/mute state for restoration on reboot
  ESPPreferenceObject pref_;

  Trigger<> mute_trigger_;
  Trigger<> unmute_trigger_;
  Trigger<float> volume_trigger_;

  // The amount to change the volume on volume up/down commands
  float volume_increment_;

  // The initial volume used by Setup when no previous volume was saved
  float volume_initial_;

  float volume_max_;
  // Hatch: see set_volume_limit().
  float volume_limit_{1.0f};
  ESPPreferenceObject volume_limit_pref_;
  float volume_min_;

  bool is_muted_{false};
};

}  // namespace esphome::speaker_source

#endif  // USE_ESP32
