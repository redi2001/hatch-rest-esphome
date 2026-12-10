#pragma once

// Putting a sound file onto the card from a web address in the house. The card's own folders hold what the factory
// put there; "/Downloaded" holds what the original firmware fetched for a routine, and differs from Hatch to Hatch.
// With this a Hatch can be given the files another one has (from the copies kept on the house's file server), so
// every Hatch holds the same sounds. Nothing outside "/Downloaded" and "/Recordings" (a person's own recordings,
// recordings.h: Home Assistant's app hands one over this way) can be written, and nothing is ever deleted except a
// file that is being replaced on request and what a download of our own that was cut short left behind.
//
// The copying itself (download()) uses only standard file calls and a Source that brings the bytes, so it runs on a
// computer in the tests exactly as it does on the Hatch.

#include "audio_ext.h"
#include "recordings.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace esphome::sd_cache {
namespace fetch {

inline constexpr const char *FOLDER = "/Downloaded";
inline constexpr uint64_t MAX_BYTES = 300ull * 1024 * 1024;  // the largest file a routine has is 88 MB
inline constexpr uint64_t SPARE_BYTES = 16ull * 1024 * 1024;  // left free on the card
inline constexpr size_t PIECE = 8192;

enum class State : uint8_t { IDLE, RUNNING, DONE, FAILED };
inline const char *state_name(State state) {
  switch (state) {
    case State::RUNNING: return "running";
    case State::DONE: return "done";
    case State::FAILED: return "failed";
    default: return "idle";
  }
}
struct Status {
  State state{State::IDLE};
  uint32_t received{0}, total{0};
  std::string path, error;
};

// "/Downloaded/<name>.mp3" or ".wav": one name, letters, digits, dot, dash and underscore only. Or a recording's
// place, "/Recordings/<name>", with a name as recordings.h gives them.
inline bool allowed_target(const std::string &path) {
  if (recordings::allowed_path(path)) return true;
  const std::string prefix = std::string(FOLDER) + "/";
  if (path.size() <= prefix.size() + 4 || path.size() > prefix.size() + 100 || path.compare(0, prefix.size(), prefix) != 0)
    return false;
  const std::string name = path.substr(prefix.size());
  if (name[0] == '.') return false;
  for (const char c : name) {
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
    if (!ok) return false;
  }
  return audio_ext::storable(audio_ext::kind_of(name));
}
// Plain http only (there is no certificate store for anything else here), and nothing that needs escaping. Long
// enough for an address Home Assistant has signed (its signature alone is some 250 characters).
inline bool allowed_url(const std::string &url) {
  if (url.size() < 12 || url.size() > 700 || url.compare(0, 7, "http://") != 0) return false;
  for (const char c : url)
    if (c <= ' ' || c >= 127 || c == '"' || c == '\\' || c == '<' || c == '>') return false;
  return true;
}

// A finished ".part" takes its name. The card's file system does not rename over a file, so one that is being
// replaced steps aside first ("<file>.old") and is removed only when the new one is in place; if the new one cannot
// be put there, the old one gets its name back. Never is neither of the two on the card. `move`: rename(), for tests.
inline constexpr const char *PART_SUFFIX = ".part";
inline constexpr const char *OLD_SUFFIX = ".old";
using Move = int (*)(const char *from, const char *to);
inline bool put_in_place(const std::string &part, const std::string &final_path, bool replacing, Move move = ::rename) {
  if (!replacing) return move(part.c_str(), final_path.c_str()) == 0;
  const std::string old = final_path + OLD_SUFFIX;
  ::unlink(old.c_str());  // a leftover from long ago would be in the way
  if (move(final_path.c_str(), old.c_str()) != 0) return false;
  if (move(part.c_str(), final_path.c_str()) != 0) {
    move(old.c_str(), final_path.c_str());
    return false;
  }
  ::unlink(old.c_str());
  return true;
}

// What brings the bytes. open() gives the file's length (an error text and a value <= 0 if it cannot), read() the
// next piece (0 at the end, below 0 when it breaks off).
struct Source {
  virtual ~Source() = default;
  virtual int64_t open(std::string &error) = 0;
  virtual int read(uint8_t *buffer, size_t size) = 0;
  virtual void close() = 0;
};

// Source -> "<base><path>.part" -> "<base><path>". Returns "" when the file is in place, else what went wrong; then
// nothing of the attempt is left on the card and a file that was there before is untouched.
inline std::string download(Source &source, const std::string &base, const std::string &path, bool replace,
                            uint64_t free_bytes, std::atomic<uint32_t> &received, std::atomic<uint32_t> &total,
                            const std::atomic<bool> &cancel) {
  if (!allowed_target(path)) return "A download can only go to /Downloaded/<name>.mp3 or .wav";
  const std::string final_path = base + path, part = final_path + PART_SUFFIX;
  struct stat st {};
  const bool exists = stat(final_path.c_str(), &st) == 0;
  if (exists && !replace) return "That file is already on the card";
  // The folder: there already on every card seen (Downloaded), or made with the first recording.
  ::mkdir((base + (recordings::allowed_path(path) ? recordings::FOLDER : FOLDER)).c_str(), 0775);
  std::string error;
  const int64_t length = source.open(error);
  if (length <= 0) {
    source.close();
    return error.empty() ? "The address gave no file" : error;
  }
  if (static_cast<uint64_t>(length) > MAX_BYTES) {
    source.close();
    return "The file is larger than a sound may be here";
  }
  if (static_cast<uint64_t>(length) + SPARE_BYTES > free_bytes) {
    source.close();
    return "Not enough room on the card";
  }
  total.store(static_cast<uint32_t>(length));
  received.store(0);
  const int fd = ::open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0664);
  if (fd < 0) {
    source.close();
    return "The card would not take a new file";
  }
  std::vector<uint8_t> buffer(PIECE);
  uint64_t got = 0;
  while (error.empty()) {
    if (cancel.load()) {
      error = "Stopped";
      break;
    }
    const int n = source.read(buffer.data(), buffer.size());
    if (n < 0) {
      error = "The download broke off";
      break;
    }
    if (n == 0) break;
    size_t written = 0;
    while (written < static_cast<size_t>(n)) {
      const auto w = ::write(fd, buffer.data() + written, static_cast<size_t>(n) - written);
      if (w <= 0) {
        error = "The card stopped taking the file";
        break;
      }
      written += static_cast<size_t>(w);
    }
    got += written;
    received.store(static_cast<uint32_t>(got));
    if (got > static_cast<uint64_t>(length)) error = "More arrived than the address said";
  }
  const bool closed = ::close(fd) == 0;
  source.close();
  if (error.empty() && !closed) error = "The card did not finish writing the file";
  if (error.empty() && got != static_cast<uint64_t>(length))
    error = "The download ended early (" + std::to_string(got) + " of " + std::to_string(length) + " bytes)";
  if (error.empty() && (stat(part.c_str(), &st) != 0 || static_cast<uint64_t>(st.st_size) != got))
    error = "The file on the card is not the size that arrived";
  if (!error.empty()) {
    ::unlink(part.c_str());
    return error;
  }
  if (!put_in_place(part, final_path, exists)) {
    ::unlink(part.c_str());
    return "The file could not be put in place";
  }
  return "";
}

// What a power cut in the middle of a download, or of put_in_place(), left in a folder: "<file>.part" is removed;
// "<file>.old" goes back to its name when nothing has that name, and is removed when the new file is in place.
// Only names a download could have made are touched. With the card just mounted and nothing else using it.
inline void recover_folder(const std::string &base, const char *folder) {
  const std::string dir_path = base + folder;
  // One at a time, looking again after each: a folder is not changed while it is being read.
  for (int guard = 0; guard < 16; guard++) {
    DIR *dir = opendir(dir_path.c_str());
    if (dir == nullptr) return;
    std::string found;
    while (auto *entry = readdir(dir)) {
      const std::string_view name(entry->d_name);
      for (const char *suffix : {PART_SUFFIX, OLD_SUFFIX}) {
        const size_t n = std::char_traits<char>::length(suffix);
        if (name.size() > n && audio_ext::ends_with_text(name, suffix) &&
            allowed_target(std::string(folder) + "/" + std::string(name.substr(0, name.size() - n))))
          found = std::string(name);
      }
      if (!found.empty()) break;
    }
    closedir(dir);
    if (found.empty()) return;
    const std::string left = dir_path + "/" + found;
    struct stat st {};
    if (audio_ext::ends_with_text(found, OLD_SUFFIX)) {
      const std::string name = left.substr(0, left.size() - std::char_traits<char>::length(OLD_SUFFIX));
      if (stat(name.c_str(), &st) != 0) {  // the only copy there is: back to its name, or left as it is
        if (::rename(left.c_str(), name.c_str()) != 0) return;
        continue;
      }
    }
    if (::unlink(left.c_str()) != 0) return;
  }
}
inline void recover(const std::string &base) {
  recover_folder(base, FOLDER);
  recover_folder(base, recordings::FOLDER);
}

}  // namespace fetch
}  // namespace esphome::sd_cache
