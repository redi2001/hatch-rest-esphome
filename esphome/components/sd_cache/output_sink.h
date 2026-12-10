#pragma once

// Decoded audio on its way from the decoder to the player.
// Called by the decoder on the play task only; `paused`, `stop`, `frames` and `rate` are atomics the main loop
// writes or reads. No lock.

#include "esphome/components/audio/audio.h"
#include "esphome/components/audio/audio_decoder.h"
#include "esphome/components/media_source/media_source.h"

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <atomic>
#include <cstring>

namespace esphome::sd_cache {

inline constexpr uint32_t PAUSE_POLL_MS = 20;

// Decoded audio goes to the orchestrator; held back while paused, dropped once a stop is requested. Mono is sent
// as stereo (each sample in both channels): 16-bit mono at 44.1 kHz plays at half speed on this I2S speaker, and the
// resampler that would avoid it can't keep up while Wi-Fi is busy.
class OutputSink : public audio::AudioSinkCallback {
 public:
  OutputSink(media_source::MediaSource *source, audio::AudioDecoder *decoder, std::atomic<bool> *paused,
             std::atomic<bool> *stop, std::atomic<uint64_t> *frames, std::atomic<uint32_t> *rate)
      : source_(source), decoder_(decoder), paused_(paused), stop_(stop), frames_(frames), rate_(rate) {}
  ~OutputSink() { heap_caps_free(this->stereo_); }

  size_t audio_sink_write(uint8_t *data, size_t length, TickType_t ticks_to_wait) override {
    if (this->stop_->load())
      return length;
    if (this->paused_->load()) {
      vTaskDelay(pdMS_TO_TICKS(PAUSE_POLL_MS));
      return 0;
    }
    const auto &info = this->decoder_->get_audio_stream_info();
    if (!info.has_value())
      return 0;
    this->rate_->store(info->get_sample_rate());
    if (info->get_channels() != 1) {
      const size_t written = this->source_->write_output(data, length, pdTICKS_TO_MS(ticks_to_wait), info.value());
      this->frames_->fetch_add(info->bytes_to_frames(written));
      return written;
    }

    // Mono: duplicate into a stereo buffer and hand all of it over, so the input consumed is whole samples.
    if (this->stereo_ == nullptr) {
      this->stereo_ = static_cast<uint8_t *>(heap_caps_malloc(2 * STEREO_CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
      if (this->stereo_ == nullptr)
        return 0;
    }
    const size_t bps = info->get_bits_per_sample() / 8;
    const size_t in = std::min(length, STEREO_CHUNK) / bps * bps;
    for (size_t i = 0; i < in; i += bps) {
      memcpy(this->stereo_ + 2 * i, data + i, bps);
      memcpy(this->stereo_ + 2 * i + bps, data + i, bps);
    }
    const audio::AudioStreamInfo stereo(info->get_bits_per_sample(), 2, info->get_sample_rate());
    size_t off = 0;
    while (off < 2 * in && !this->stop_->load())
      off += this->source_->write_output(this->stereo_ + off, 2 * in - off, pdTICKS_TO_MS(ticks_to_wait), stereo);
    this->frames_->fetch_add(in / bps);
    return in;
  }

 protected:
  static constexpr size_t STEREO_CHUNK = 2048;  // input bytes per pass
  media_source::MediaSource *source_;
  audio::AudioDecoder *decoder_;
  std::atomic<bool> *paused_;
  std::atomic<bool> *stop_;
  std::atomic<uint64_t> *frames_;
  std::atomic<uint32_t> *rate_;
  uint8_t *stereo_{nullptr};
};

}  // namespace esphome::sd_cache
