#include "esphome/core/defines.h"
#include "memory_sounds.h"
// memory_sound() on the play task, is_memory_sound() anywhere: memory_sounds.h.

#ifdef USE_ESP32

#include "esphome/core/defines.h"
#ifdef USE_HATCH_VOICE
#include "voice_clips.h"
#endif

#include <esp_heap_caps.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace esphome::sd_cache {


// The tone (TONE_URI) as a WAV file in memory, made the first time it is asked for: three short beeps of 1 kHz and
// a pause, 1.6 s, 16 kHz mono 16-bit (51 KB, in PSRAM). Played on repeat it is a plain alarm clock's beeping.
static const uint8_t *tone_wav(size_t &size) {
  static uint8_t *wav = nullptr;
  static size_t wav_size = 0;
  if (wav == nullptr) {
    constexpr uint32_t RATE = 16000, SAMPLES = RATE * 16 / 10;
    const size_t bytes = 44 + SAMPLES * 2;
    auto *buf = static_cast<uint8_t *>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM));
    if (buf == nullptr)
      return nullptr;
    const auto put32 = [&](size_t at, uint32_t v) { for (int i = 0; i < 4; i++) buf[at + i] = uint8_t(v >> (8 * i)); };
    const auto put16 = [&](size_t at, uint16_t v) { buf[at] = uint8_t(v); buf[at + 1] = uint8_t(v >> 8); };
    std::memcpy(buf, "RIFF", 4); put32(4, uint32_t(bytes - 8)); std::memcpy(buf + 8, "WAVEfmt ", 8);
    put32(16, 16); put16(20, 1); put16(22, 1); put32(24, RATE); put32(28, RATE * 2); put16(32, 2); put16(34, 16);
    std::memcpy(buf + 36, "data", 4); put32(40, SAMPLES * 2);
    for (uint32_t i = 0; i < SAMPLES; i++) {
      // Beeps of 120 ms from 0, 200 and 400 ms; a 5 ms ramp at each edge so that they do not click.
      float v = 0.0f;
      const uint32_t ms = i * 1000 / RATE;
      for (uint32_t at : {0u, 200u, 400u}) {
        if (ms >= at && ms < at + 120) {
          const float t = float(i - at * RATE / 1000) / RATE, edge = std::min(t, 0.120f - t) / 0.005f;
          v = std::sin(2.0f * 3.14159265f * 1000.0f * t) * std::min(1.0f, edge) * 0.6f;
        }
      }
      put16(44 + i * 2, uint16_t(int16_t(v * 32767.0f)));
    }
    wav = buf;
    wav_size = bytes;
  }
  size = wav_size;
  return wav;
}

bool memory_sound(const std::string &uri, const uint8_t *&data, size_t &size, audio::AudioFileType &type) {
  if (uri == TONE_URI) {
    data = tone_wav(size);
    type = audio::AudioFileType::WAV;
    return true;
  }
#if defined(USE_HATCH_VOICE) && defined(USE_AUDIO_MP3_SUPPORT)
  if (uri.starts_with(VOICE_SCHEME)) {
    const std::string name = uri.substr(strlen(VOICE_SCHEME));
    for (const auto &clip : VOICE_CLIPS) {
      if (name != clip.name) continue;
      data = clip.data;
      size = clip.size;
      type = audio::AudioFileType::MP3;
      return true;
    }
  }
#endif
  return false;
}
bool is_memory_sound(const std::string &uri) {
  return uri == TONE_URI
#if defined(USE_HATCH_VOICE) && defined(USE_AUDIO_MP3_SUPPORT)
         || uri.starts_with(VOICE_SCHEME)
#endif
      ;
}

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
