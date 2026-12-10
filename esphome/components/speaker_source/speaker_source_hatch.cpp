#include "speaker_source_media_player.h"

#ifdef USE_ESP32

// The Hatch's additions to the player that are whole member functions, kept out of speaker_source_media_player.cpp
// so that file stays close to ESPHome's own and can be merged with a newer one. What is declared for them in the
// header is marked "Hatch:" there. The places where the player's own functions call into these, or were changed in
// the middle, are marked "Hatch:" in speaker_source_media_player.cpp.
//
// Tasks: everything here runs on the main loop except note_audio_level_(), which the source's decoding task calls
// from handle_media_output_(); it shares only atomics with update_audio_level_(). No locks.

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace esphome::speaker_source {

static const char *const TAG = "speaker_source_media_player";

// ---------------------------------------------------------------- A source that does not stop when asked; a replacement that must not wait behind an older play

// THREAD CONTEXT: Called from main loop
// Hatch: a source that has been asked to stop normally reports IDLE within moments. One that does not (Sendspin
// ignores STOP while it has a start pending, and "leave the group" does nothing for a group that is not playing)
// would hold the pipeline for good: no other sound could start, and the player would report PLAYING forever.
// After SOURCE_STOP_TIMEOUT_MS the pipeline is taken from it instead. It stays non-IDLE on its own account
// (abandoned_source) and gets the pipeline back when it next has something to play.
void SpeakerSourceMediaPlayer::expect_stop_(uint8_t pipeline, media_source::MediaSource *source) {
  this->pipelines_[pipeline].stop_expected_source = source;
  this->set_timeout(STOP_TIMEOUT_IDS[pipeline], SOURCE_STOP_TIMEOUT_MS,
                    [this, pipeline, source]() { this->handle_stop_timeout_(pipeline, source); });
}

// THREAD CONTEXT: Called from main loop (timeout callback)
void SpeakerSourceMediaPlayer::handle_stop_timeout_(uint8_t pipeline, media_source::MediaSource *source) {
  PipelineContext &ps = this->pipelines_[pipeline];
  if (ps.stop_expected_source != source) {
    return;  // It stopped, or a later stop request superseded this one
  }
  ps.stop_expected_source = nullptr;
  if (source == nullptr || source->get_state() == media_source::MediaSourceState::IDLE) {
    return;
  }
  if (!source->has_internal_playlist()) {
    return;  // A simple source always stops, if slowly; keep waiting for it as before
  }
  ESP_LOGW(TAG, "Pipeline %u: source did not stop when asked; taking the speaker from it", pipeline);
  if (ps.stopping_source == source) {
    ps.stopping_source = nullptr;
  }
  if (ps.pending_source == source) {
    ps.pending_source = nullptr;
  }
  if (ps.active_source == source) {
    ps.active_source = nullptr;
    ps.last_source = nullptr;
    ps.speaker->finish();
  }
  ps.abandoned_source = source;
}

// A replacement URI must not wait behind an older play that is waiting for a source to release.
// Keep transport/repeat commands and commands for the other pipeline in their original order.
void SpeakerSourceMediaPlayer::discard_pending_playback_(uint8_t pipeline) {
  std::vector<MediaPlayerControlCommand> retained;
  MediaPlayerControlCommand command{};
  while (xQueueReceive(this->media_control_command_queue_, &command, 0) == pdTRUE) {
    if (command.pipeline == pipeline && command.type != MediaPlayerControlCommand::SEND_COMMAND) {
      if (command.type == MediaPlayerControlCommand::PLAY_URI ||
          command.type == MediaPlayerControlCommand::ENQUEUE_URI)
        delete command.data.uri;
    } else {
      retained.push_back(command);
    }
  }
  for (const auto &pending : retained)
    xQueueSend(this->media_control_command_queue_, &pending, 0);
}

// ---------------------------------------------------------------- Repeat one handed to sources that can loop by themselves

// THREAD CONTEXT: Called from main loop (handle_player_command_)
// Hatch: with repeat one, a simple source that can loop its file without stopping (sd_cache) does so itself, so the
// speaker keeps running instead of draining and restarting between plays. Sources that ignore the command (as simple
// sources should) still go IDLE at the end, and PLAYLIST_ADVANCE replays them as before.
void SpeakerSourceMediaPlayer::send_repeat_to_sources_(uint8_t pipeline) {
  PipelineContext &ps = this->pipelines_[pipeline];
  auto command = ps.repeat_mode == REPEAT_ONE ? media_source::MediaSourceCommand::REPEAT_ONE
                                              : media_source::MediaSourceCommand::REPEAT_OFF;
  for (auto &binding : ps.sources) {
    if (!binding->source->has_internal_playlist()) {
      binding->source->handle_command(command);
    }
  }
}

// ---------------------------------------------------------------- Audio level, for light effects that follow the sound

// THREAD CONTEXT: Called from the media source decode task (handle_media_output_)
// Hatch: notes how strong each 20 ms of 16-bit audio handed to the speaker is, with the time it will actually be
// heard: the speaker still holds pending_frames of earlier audio, so this audio plays that much later.
// Strength is the energy of the block (RMS) plus three times the energy below about 180 Hz. Energy moves with a
// beat or a syllable far more than the loudest sample does, and the bass is where the beat is.
void SpeakerSourceMediaPlayer::note_audio_level_(const uint8_t *data, size_t bytes,
                                                 const audio::AudioStreamInfo &stream_info, uint32_t pending_frames) {
  const uint32_t rate = stream_info.get_sample_rate();
  const size_t channels = stream_info.get_channels() ? stream_info.get_channels() : 1;
  if (stream_info.get_bits_per_sample() != 16 || rate == 0) {
    return;
  }
  const size_t frames = bytes / (2 * channels);
  const size_t block = std::max<size_t>(1, rate / 50);
  const float alpha = std::min(1.0f, 6.2832f * 180.0f / rate);
  const uint32_t now = millis();
  float low = this->level_low_pass_;
  for (size_t start = 0, blocks = 0; start < frames && blocks < 16; start += block, ++blocks) {
    const size_t end = std::min(frames, start + block);
    float energy = 0.0f, bass = 0.0f;
    for (size_t i = start; i < end; ++i) {
      int16_t sample;
      std::memcpy(&sample, data + i * 2 * channels, sizeof(sample));
      const float x = sample;
      low += alpha * (x - low);
      energy += x * x;
      bass += low * low;
    }
    const float count = static_cast<float>(end - start);
    const float strength = std::sqrt(energy / count) + 3.0f * std::sqrt(bass / count);
    const uint16_t value = static_cast<uint16_t>(std::min(65535.0f, strength));
    const uint32_t wait_ms = static_cast<uint32_t>((static_cast<uint64_t>(pending_frames) + start) * 1000U / rate);
    const uint32_t head = this->level_head_.load(std::memory_order_relaxed);
    this->level_due_[head % LEVEL_SLOTS].store(now + std::min<uint32_t>(wait_ms, 3000U), std::memory_order_relaxed);
    this->level_peak_[head % LEVEL_SLOTS].store(value, std::memory_order_relaxed);
    this->level_head_.store(head + 1, std::memory_order_release);
  }
  this->level_low_pass_ = low;
}

// THREAD CONTEXT: Called from main loop
// Hatch: turns the noted strengths into a level for light effects. A fast envelope (instant attack, 70 ms release)
// is compared with its own average over a second or two, so speech and music both swing the level whatever their
// loudness: steady sound sits a little below the middle, a beat or an accent reaches 1, the gap after it falls to 0.
void SpeakerSourceMediaPlayer::update_audio_level_() {
  const uint32_t now = millis();
  const uint32_t head = this->level_head_.load(std::memory_order_acquire);
  if (head - this->level_tail_ > LEVEL_SLOTS) {
    this->level_tail_ = head - LEVEL_SLOTS;
  }
  float heard = -1.0f;
  while (this->level_tail_ != head) {
    const uint32_t due = this->level_due_[this->level_tail_ % LEVEL_SLOTS].load(std::memory_order_relaxed);
    if (static_cast<int32_t>(now - due) < 0) {
      break;  // Not out of the speaker yet
    }
    heard = std::max(heard, this->level_peak_[this->level_tail_ % LEVEL_SLOTS].load(std::memory_order_relaxed) / 32767.0f);
    ++this->level_tail_;
  }
  if (heard >= 0.0f) {
    this->level_heard_ = heard;
    this->level_heard_ms_ = now;
    this->audio_flowing_ = true;
  } else if (now - this->level_heard_ms_ > 150U) {
    this->level_heard_ = 0.0f;  // Nothing has reached the speaker for a moment: silence
    if (now - this->level_heard_ms_ > AUDIO_FLOWING_GAP_MS) {
      this->audio_flowing_ = false;  // Updated on every pass, so the counter wrapping round cannot bring it back
    }
  }
  const uint32_t elapsed = std::min<uint32_t>(now - this->level_updated_ms_, 1000U);
  if (elapsed == 0) {
    return;
  }
  this->level_updated_ms_ = now;
  if (this->level_heard_ >= this->level_fast_) {
    this->level_fast_ = this->level_heard_;
  } else {
    this->level_fast_ += (this->level_heard_ - this->level_fast_) * std::min(1.0f, elapsed / 70.0f);
  }
  this->level_slow_ += (this->level_fast_ - this->level_slow_) * std::min(1.0f, elapsed / 1500.0f);
  const float level = (this->level_fast_ / std::max(this->level_slow_, 0.02f) - 0.7f) / 0.7f;
  this->audio_level_ = this->level_fast_ < 0.004f ? 0.0f : std::clamp(level, 0.0f, 1.0f);
}

// ---------------------------------------------------------------- The volume law, the four quieter files and the volume limit

// THREAD CONTEXT: Called from main loop (try_execute_play_uri_)
// Hatch: the original firmware plays four of its own files below the level of everything else (pink noise at half,
// for one), so that the same volume setting sounds about as loud for each. Here the file's name also says whether it
// is a WAV, which the volume law needs (see speaker_volume_()).
void SpeakerSourceMediaPlayer::apply_trim_for_uri_(const std::string &uri) {
  static const struct { const char *file; float trim; } TRIMS[] = {
      {"003_pinknoise16.wav", 0.50f},
      {"001_heartbeat.wav", 0.55f},
      {"004_dryerclothes16.wav", 0.70f},
      {"Thunderstorm_20210412.wav", 0.70f},
  };
  float trim = 1.0f;
  for (const auto &entry : TRIMS) {
    const size_t length = std::strlen(entry.file);
    if (uri.size() >= length && uri.compare(uri.size() - length, length, entry.file) == 0) {
      trim = entry.trim;
      break;
    }
  }
  const size_t n = uri.size();
  const bool wav = n >= 4 && uri[n - 4] == '.' && (uri[n - 3] | 0x20) == 'w' && (uri[n - 2] | 0x20) == 'a' && (uri[n - 1] | 0x20) == 'v';
  // A new sound: how many channels it has is known again when the first of it leaves (loop()).
  this->stream_channels_.store(0, std::memory_order_relaxed);
  if (trim != this->file_trim_ || wav != this->file_is_wav_ || this->applied_channels_ != 0) {
    if (trim != this->file_trim_)
      ESP_LOGD(TAG, "This file is played at %.0f %% of its level", trim * 100.0f);
    this->file_trim_ = trim;
    this->file_is_wav_ = wav;
    this->applied_channels_ = 0;
    // Only the speaker's level changes: the volume shown, the stored volume and a mute stay as they are.
    for (auto &ps : this->pipelines_) {
      if (ps.is_configured()) {
        ps.speaker->set_volume(this->speaker_volume_(this->volume));
      }
    }
  }
}

// Hatch: what the speaker gets for a volume setting, as the original firmware does it (read out of its image by the
// owner): every sample is multiplied by the volume squared and by a share that depends on the file: 0.50 for mono
// files and for stereo MP3s, 0.64 for stereo WAVs, and less again for four of its own files (apply_trim_for_uri_()).
// So full volume is 6 dB below full scale, half volume 18 dB, a tenth 46 dB. The speaker maps what it is given in a
// straight line onto 49 dB (1 is full scale), so the gain is handed to it as 1 + dB / 49; a gain below that range
// is as quiet as the speaker gets, not off. A volume of 0 is off.
float SpeakerSourceMediaPlayer::speaker_volume_(float volume) const {
  const float bounded_volume = remap<float, float>(volume, 0.0f, 1.0f, this->volume_min_, this->volume_max_);
  if (!(bounded_volume > 0.0f))
    return 0.0f;
  const float share = (this->file_is_wav_ && this->applied_channels_ == 2 ? 0.64f : 0.50f) * this->file_trim_;
  const float decibels = 20.0f * std::log10(bounded_volume * bounded_volume * share);
  return std::clamp(1.0f + decibels / 49.0f, 0.001f, 1.0f);
}

// Hatch: the loudest setting, changed (see the header). A volume above the new limit comes down to it at once.
void SpeakerSourceMediaPlayer::set_volume_limit(float limit) {
  if (!(limit >= VOLUME_LIMIT_LOWEST)) limit = VOLUME_LIMIT_LOWEST;
  if (limit > 1.0f) limit = 1.0f;
  if (limit == this->volume_limit_) return;
  this->volume_limit_ = limit;
  if (this->volume_limit_pref_.save(&limit)) global_preferences->sync();
  if (this->volume > limit) {
    this->set_volume_(this->volume);
    this->publish_state();
  }
}

}  // namespace esphome::speaker_source

#endif  // USE_ESP32
