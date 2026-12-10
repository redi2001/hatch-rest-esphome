#pragma once

// Sounds that are played from memory, needing neither the card nor the network: the alarm tone and, where the
// build has them, the spoken prompts.
// memory_sound() is called on the play task (the tone is made the first time it is asked for, and only one play
// task lives at a time); is_memory_sound() only looks at the name: any task.

#include "esphome/components/audio/audio.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace esphome::sd_cache {

// A tone made here, from memory: what a wake alarm falls back to when its own sound does not play (the card failed,
// the stream cannot be reached).
inline constexpr const char *TONE_URI = "hatch-tone://alarm";
// Spoken prompts kept in the firmware (hatch-voice://<name>), where the build has them: MP3 files in flash.
inline constexpr const char *VOICE_SCHEME = "hatch-voice://";

// A sound that is played from memory: its bytes and what kind of file they are.
bool memory_sound(const std::string &uri, const uint8_t *&data, size_t &size, audio::AudioFileType &type);
bool is_memory_sound(const std::string &uri);

}  // namespace esphome::sd_cache
