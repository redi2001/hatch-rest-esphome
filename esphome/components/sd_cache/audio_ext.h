#pragma once

// What a file is, by its name: the one place that reads an ending. Capitals do not matter anywhere (the card's file
// system does not tell "A.MP3" from "a.mp3"), so every comparison of names here ignores them.
//
// Which kinds can be played is decided by the decoders the firmware was built with; on a computer (the tests) all
// of them count.

#if __has_include("esphome/core/defines.h")
#include "esphome/core/defines.h"
#endif

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace esphome::sd_cache {
namespace audio_ext {

enum class Kind : uint8_t { NONE, MP3, WAV, FLAC };

inline constexpr char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; }
inline std::string lower(std::string text) {
  for (auto &c : text) c = lower(c);
  return text;
}
// The same text but for capitals.
inline bool same_text(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); i++)
    if (lower(a[i]) != lower(b[i])) return false;
  return true;
}
inline bool ends_with_text(std::string_view text, std::string_view ending) {
  return text.size() >= ending.size() && same_text(text.substr(text.size() - ending.size()), ending);
}

// Without the dot, in small letters; nullptr for NONE.
inline constexpr const char *ending(Kind kind) {
  switch (kind) {
    case Kind::MP3: return "mp3";
    case Kind::WAV: return "wav";
    case Kind::FLAC: return "flac";
    default: return nullptr;
  }
}
// From what follows the last dot of a name or path. A dot that belongs to a folder ("/a.b/c") names nothing.
inline Kind kind_of(std::string_view name) {
  const auto dot = name.rfind('.');
  if (dot == std::string_view::npos) return Kind::NONE;
  const std::string_view tail = name.substr(dot + 1);
  if (tail.find('/') != std::string_view::npos) return Kind::NONE;
  for (const Kind kind : {Kind::MP3, Kind::WAV, Kind::FLAC})
    if (same_text(tail, ending(kind))) return kind;
  return Kind::NONE;
}
// There is a decoder for it in this firmware.
inline constexpr bool playable(Kind kind) {
#if defined(USE_ESP32)
  switch (kind) {
#ifdef USE_AUDIO_MP3_SUPPORT
    case Kind::MP3: return true;
#endif
#ifdef USE_AUDIO_WAV_SUPPORT
    case Kind::WAV: return true;
#endif
#ifdef USE_AUDIO_FLAC_SUPPORT
    case Kind::FLAC: return true;
#endif
    default: return false;
  }
#else
  return kind != Kind::NONE;
#endif
}
inline bool playable_name(std::string_view name) { return playable(kind_of(name)); }
// What may be put onto the card (a download, a person's recording): MP3 and WAV, the two every build plays.
inline constexpr bool storable(Kind kind) { return kind == Kind::MP3 || kind == Kind::WAV; }

}  // namespace audio_ext

// Two paths (or two "hatch-library://" addresses) that name the same file on the card. For "is this the one that
// is playing" and "is that name taken": a comparison letter for letter would miss "Story.mp3" against "story.MP3".
inline bool same_file(std::string_view a, std::string_view b) { return audio_ext::same_text(a, b); }

}  // namespace esphome::sd_cache
