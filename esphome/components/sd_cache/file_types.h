#pragma once

// Which kinds of sound file this build can decode, and the ending each goes by on the card.
// Plain tables and lookups: any task.

#include "audio_ext.h"

#include "esphome/components/audio/audio.h"

#include <cstring>

namespace esphome::sd_cache {

struct FileTypeExt {
  audio::AudioFileType type;
  const char *ext;
};

inline constexpr FileTypeExt FILE_TYPES[] = {
#ifdef USE_AUDIO_MP3_SUPPORT
    {audio::AudioFileType::MP3, "mp3"},
#endif
#ifdef USE_AUDIO_FLAC_SUPPORT
    {audio::AudioFileType::FLAC, "flac"},
#endif
#ifdef USE_AUDIO_WAV_SUPPORT
    {audio::AudioFileType::WAV, "wav"},
#endif
};

// The type of a cached file, from its extension; NONE if it isn't one.
inline audio::AudioFileType type_for(const char *name) {
  const char *ending = audio_ext::ending(audio_ext::kind_of(name));  // capitals do not matter (audio_ext.h)
  if (ending != nullptr) {
    for (const auto &ft : FILE_TYPES) {
      if (strcmp(ending, ft.ext) == 0)
        return ft.type;
    }
  }
  return audio::AudioFileType::NONE;
}

inline const char *ext_for(audio::AudioFileType type) {
  for (const auto &ft : FILE_TYPES) {
    if (ft.type == type)
      return ft.ext;
  }
  return nullptr;
}

inline bool ends_with(const char *s, const char *suffix) {
  size_t n = strlen(s), m = strlen(suffix);
  return n >= m && strcmp(s + n - m, suffix) == 0;
}

}  // namespace esphome::sd_cache
