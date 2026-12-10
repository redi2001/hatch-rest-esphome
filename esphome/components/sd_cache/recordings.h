#pragma once

// "My recordings": sound files a person puts on the card themselves (a story read aloud, a goodnight message), kept
// in "/Recordings" and played like any other sound on the card (hatch-library:///Recordings/<name>).
//
// A recording's title is its file name without the ending, so it reads the same on the Hatch's own page, in Home
// Assistant and on the card in a computer, and nothing else has to be stored. Only MP3 and WAV are taken: the
// player has no decoder for anything else (a phone's voice memo, m4a/AAC, would sit on the card and never play).
//
// Everything here uses standard file calls only, so it runs on a computer in the tests exactly as on the Hatch. The
// bytes of an upload arrive in small pieces (from the web server) and go to "<name>.part" through one 8 KB buffer;
// the file gets its name when the last byte is in, and a try that ends any other way leaves nothing behind.

#include "audio_ext.h"
#include "card_use.h"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace esphome::sd_cache {
namespace recordings {

inline constexpr const char *FOLDER = "/Recordings";
// A 50 MB MP3 is some six hours of speech; at the card's speed (about 650 KB/s at best) it is more than a minute
// of writing, and a phone's upload over Wi-Fi is slower than that.
inline constexpr uint64_t MAX_BYTES = 50ull * 1024 * 1024;
inline constexpr uint64_t SPARE_BYTES = 16ull * 1024 * 1024;  // left free on the card (as for a download)
inline constexpr size_t STEM_MAX = 48;                        // letters of a title
inline constexpr size_t PIECE = 8192;                         // written to the card at a time
inline constexpr const char *FORMATS = "Use an MP3 or WAV file";

inline bool name_char(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_';
}
inline std::string lower(std::string text) { return audio_ext::lower(std::move(text)); }
// A title as the card can hold it: ASCII letters, digits, space, dash and underscore; a dot becomes a space,
// anything else is left out; no space at either end and never two in a row. "" when nothing is left.
inline std::string clean_stem(std::string_view given) {
  std::string out;
  for (const char c : given) {
    const char use = c == '.' ? ' ' : c;
    if (!name_char(use)) continue;
    if (use == ' ' && (out.empty() || out.back() == ' ')) continue;
    out.push_back(use);
  }
  if (out.size() > STEM_MAX) out.resize(STEM_MAX);
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}
// "mp3" or "wav" from a file name's ending, "" for anything else.
inline std::string ending(std::string_view name) {
  const audio_ext::Kind kind = audio_ext::kind_of(name);
  return audio_ext::storable(kind) ? audio_ext::ending(kind) : "";
}
// The file name a recording gets from the name a phone gave it: no folders, a clean title, one dot, the ending in
// small letters. "" when it is not an MP3 or WAV by name.
inline std::string clean_name(std::string_view given) {
  const auto slash = given.find_last_of("/\\");
  if (slash != std::string_view::npos) given = given.substr(slash + 1);
  const std::string ext = ending(given);
  if (ext.empty()) return "";
  std::string stem = clean_stem(given.substr(0, given.rfind('.')));
  if (stem.empty()) stem = "Recording";
  return stem + "." + ext;
}
inline bool allowed_name(const std::string &name) { return !name.empty() && clean_name(name) == name; }
// "/Recordings/<name>" with a name clean_name() would give.
inline bool allowed_path(const std::string &path) {
  const std::string prefix = std::string(FOLDER) + "/";
  return path.size() > prefix.size() && path.compare(0, prefix.size(), prefix) == 0 && allowed_name(path.substr(prefix.size()));
}
inline bool exists(const std::string &full) {
  struct stat st {};
  return stat(full.c_str(), &st) == 0;
}
// A name nothing on the card has yet: the name itself, else "<title> 2", "<title> 3"... up to NAME_TRIES names in
// all; "" when all of those are taken. (Every name tried is a question to the card, on the main loop.)
inline constexpr int NAME_TRIES = 50;
inline constexpr const char *NAME_TAKEN = "Rename the file and try again";
inline std::string free_name(const std::string &base, const std::string &name) {
  const std::string folder = base + FOLDER + "/";
  if (!exists(folder + name)) return name;
  const auto dot = name.rfind('.');
  const std::string stem = name.substr(0, dot), ext = name.substr(dot);
  for (int n = 2; n <= NAME_TRIES; n++) {
    const std::string tail = " " + std::to_string(n);
    std::string s = stem.substr(0, STEM_MAX - tail.size());
    while (!s.empty() && s.back() == ' ') s.pop_back();
    const std::string candidate = s + tail + ext;
    if (!exists(folder + candidate)) return candidate;
  }
  return "";
}
// The first bytes of a file say what it is, whatever it is called: a voice memo renamed to .mp3 is still not one.
inline bool looks_like(const uint8_t *data, size_t size, bool wav) {
  if (wav) return size >= 12 && std::memcmp(data, "RIFF", 4) == 0 && std::memcmp(data + 8, "WAVE", 4) == 0;
  if (size >= 3 && std::memcmp(data, "ID3", 3) == 0) return true;
  return size >= 2 && data[0] == 0xFF && (data[1] & 0xE0) == 0xE0;
}

// What else the card is doing. A recording is taken only while the card has nothing else to do: it has room for few
// open files, and a sound that is playing reads from it all the time, so the sound wins and the upload waits. A sound
// started while an upload is under way is played all the same (a schedule must never be refused for an upload).
struct Card {
  bool mounted{false}, library{false}, fetching{false}, copying{false}, playing{false};
};
inline const char *refusal(const Card &card) {
  // The rule itself is the card's (card_use.h): this is the same question, asked with what an upload knows.
  CardUse use;
  use.mounted = card.mounted;
  use.library = card.library;
  use.fetching = card.fetching;
  use.copying = card.copying;
  use.playing = card.playing;
  return use.may_start(CardUse::Kind::UPLOAD);
}

// Left behind by an upload that a power cut ended: "<name>.part" files, which nothing lists and nothing plays.
inline void sweep_parts(const std::string &base) {
  const std::string folder = base + FOLDER;
  DIR *dir = opendir(folder.c_str());
  if (dir == nullptr) return;
  std::string found;
  // One at a time, looking again after each: a folder is not changed while it is being read.
  for (int guard = 0; guard < 16; guard++) {
    found.clear();
    rewinddir(dir);
    while (auto *entry = readdir(dir)) {
      const std::string_view name(entry->d_name);
      if (name.size() > 5 && lower(std::string(name.substr(name.size() - 5))) == ".part") {
        found = std::string(name);
        break;
      }
    }
    if (found.empty()) break;
    if (::unlink((folder + "/" + found).c_str()) != 0) break;
  }
  closedir(dir);
}

// One recording on its way onto the card. begin() ... write() ... finish(), or abort() at any point. Every call
// answers "" when it went well, else what to tell the person; after an error nothing of the try is on the card.
class Upload {
 public:
  ~Upload() { this->abort(); }
  bool active() const { return this->fd_ >= 0; }
  const std::string &path() const { return this->path_; }  // "/Recordings/<name>", as it will be listed
  uint64_t received() const { return this->received_; }
  uint64_t total() const { return this->total_; }

  std::string begin(const std::string &base, std::string_view given, uint64_t total, uint64_t free_bytes) {
    if (this->active()) return "Another recording is being added";
    const std::string name = clean_name(given);
    if (name.empty()) return FORMATS;
    if (total <= 44) return "That file is empty";
    if (total > MAX_BYTES) return "That file is larger than 50 MB";
    if (total + SPARE_BYTES > free_bytes) return "Not enough room on the card";
    ::mkdir((base + FOLDER).c_str(), 0775);
    sweep_parts(base);
    const std::string free = free_name(base, name);
    if (free.empty()) return NAME_TAKEN;
    this->buffer_.reset(new (std::nothrow) uint8_t[PIECE]);
    if (!this->buffer_) return "The Hatch is busy";
    this->path_ = std::string(FOLDER) + "/" + free;
    this->final_ = base + this->path_;
    this->part_ = this->final_ + ".part";
    this->fd_ = ::open(this->part_.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0664);
    if (this->fd_ < 0) {
      this->buffer_.reset();
      return "The card would not take a new file";
    }
    this->wav_ = ending(free) == "wav";
    this->total_ = total;
    this->received_ = 0;
    this->held_ = 0;
    this->checked_ = false;
    return "";
  }
  std::string write(const uint8_t *data, size_t size) {
    if (!this->active()) return "No recording is being added";
    if (this->received_ + size > this->total_) return this->fail_("More arrived than the file was said to hold");
    this->received_ += size;
    while (size > 0) {
      const size_t take = size < PIECE - this->held_ ? size : PIECE - this->held_;
      std::memcpy(this->buffer_.get() + this->held_, data, take);
      this->held_ += take;
      data += take;
      size -= take;
      if (this->held_ == PIECE) {
        const std::string error = this->flush_();
        if (!error.empty()) return error;
      }
    }
    return "";
  }
  std::string finish() {
    if (!this->active()) return "No recording is being added";
    if (this->received_ != this->total_) return this->fail_("The upload ended early");
    std::string error = this->flush_();
    if (!error.empty()) return error;
    const bool closed = ::close(this->fd_) == 0;
    this->fd_ = -1;
    this->buffer_.reset();
    struct stat st {};
    if (!closed || stat(this->part_.c_str(), &st) != 0 || static_cast<uint64_t>(st.st_size) != this->total_) {
      ::unlink(this->part_.c_str());
      return "The card did not finish writing the file";
    }
    if (::rename(this->part_.c_str(), this->final_.c_str()) != 0) {
      ::unlink(this->part_.c_str());
      return "The file could not be put in place";
    }
    return "";
  }
  void abort() {
    if (!this->active()) return;
    ::close(this->fd_);
    this->fd_ = -1;
    this->buffer_.reset();
    ::unlink(this->part_.c_str());
  }

 protected:
  std::string fail_(const char *why) {
    this->abort();
    return why;
  }
  std::string flush_() {
    if (!this->checked_) {
      this->checked_ = true;
      if (!looks_like(this->buffer_.get(), this->held_, this->wav_)) return this->fail_(FORMATS);
    }
    size_t written = 0;
    while (written < this->held_) {
      const auto n = ::write(this->fd_, this->buffer_.get() + written, this->held_ - written);
      if (n <= 0) return this->fail_("The card stopped taking the file");
      written += static_cast<size_t>(n);
    }
    this->held_ = 0;
    return "";
  }
  int fd_{-1};
  std::unique_ptr<uint8_t[]> buffer_;
  size_t held_{0};
  uint64_t total_{0}, received_{0};
  bool wav_{false}, checked_{false};
  std::string path_, final_, part_;
};

// Takes a recording off the card.
inline std::string remove(const std::string &base, const std::string &path) {
  if (!allowed_path(path)) return "That is not a recording";
  if (::unlink((base + path).c_str()) == 0) return "";
  return errno == ENOENT ? "That recording is not there any more" : "The card would not delete it";
}
// Gives a recording another title (its file another name). `new_path`: where it is afterwards.
inline std::string rename(const std::string &base, const std::string path, std::string_view title, std::string &new_path) {
  if (!allowed_path(path)) return "That is not a recording";
  const std::string stem = clean_stem(title);
  if (stem.empty()) return "Use letters and numbers for the name";
  const std::string name = stem + "." + ending(path);
  new_path = std::string(FOLDER) + "/" + name;
  if (new_path == path) return "";
  if (!exists(base + path)) return "That recording is not there any more";
  // (The card's file system takes names that differ only in capitals as the same file.)
  if (!same_file(new_path, path) && exists(base + new_path)) return "There is already a recording with that name";
  return ::rename((base + path).c_str(), (base + new_path).c_str()) == 0 ? "" : "The card would not rename it";
}

}  // namespace recordings
}  // namespace esphome::sd_cache
