#pragma once

#include "audio_ext.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace esphome::sd_cache {

struct LibraryEntry {
  std::string name;
  std::string uri;  // File: playable URI. Directory: absolute library path for library_page().
  bool is_directory;
  uint64_t size_bytes;
};
struct LibraryPage {
  std::vector<LibraryEntry> entries;
  uint32_t next_offset{0};
  bool has_more{false};
  std::string error;
};
// One piece of a library file, for copying a sound off the card.
struct LibraryChunk {
  std::vector<uint8_t> data;  // Empty with no error: the offset is at or past the end.
  uint64_t size_bytes{0};     // The whole file's size.
  std::string error;
};

namespace library {
inline constexpr const char *SCHEME = "hatch-library://";
inline constexpr const char *ROOTS[] = {
    "/Rest_Sounds/wav", "/Restore_Sounds", "/RestMini_Sounds", "/Sleep_Sounds", "/Downloaded", "/Alarm_Sounds",
    "/Recordings"};  // the last: what people put there themselves (recordings.h)

// Literal paths only: no escaping/normalization and no URI query or fragment syntax.
inline bool clean_path(const std::string &path) {
  if (path.empty() || path.size() > 240 || path[0] != '/' || path.back() == '/')
    return false;
  size_t start = 1;
  for (size_t i = 1; i <= path.size(); i++) {
    if (i == path.size() || path[i] == '/') {
      const auto part = path.substr(start, i - start);
      if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ')
        return false;
      start = i + 1;
    } else {
      const auto c = static_cast<unsigned char>(path[i]);
      if (c < 32 || c >= 127 || c == '\\' || c == '%' || c == '?' || c == '#' || c == ':')
        return false;
    }
  }
  return true;
}
inline bool allowed_directory(const std::string &path) {
  if (path == "/")
    return true;
  if (!clean_path(path))
    return false;
  for (const auto *root : ROOTS) {
    const std::string r(root);
    if (path == r || r.starts_with(path + "/"))
      return true;
    // Downloaded only exposes direct audio files, never its backup or other subdirectories; Recordings likewise.
    if (r != "/Downloaded" && r != "/Recordings" && path.starts_with(r + "/"))
      return true;
  }
  return false;
}
inline bool allowed_file(const std::string &path) {
  if (!clean_path(path))
    return false;
  const auto slash = path.rfind('/');
  const auto parent = path.substr(0, slash);
  if (parent == "/" || !allowed_directory(parent))
    return false;
  bool under_root = false;
  for (const auto *root : ROOTS)
    under_root |= path.starts_with(std::string(root) + "/");
  if (!under_root)
    return false;
  // Only what this firmware has a decoder for: a file it cannot play is not offered.
  return audio_ext::playable_name(path);
}
inline std::string uri_path(const std::string &uri) {
  if (!uri.starts_with(SCHEME))
    return "";
  auto path = uri.substr(std::string(SCHEME).size());
  return allowed_file(path) ? path : "";
}

// Uses only read operations. FAT has no symbolic links; base is the existing SD FAT mount.
// Cursor counts physical records. At most 8192 skipped + 128 examined + one lookahead per call.
inline LibraryPage page(const std::string &base, const std::string &directory, int32_t offset, int32_t limit) {
  LibraryPage result;
  if (!allowed_directory(directory) || offset < 0 || offset > 8192 || limit < 1 || limit > 64) {
    result.error = "Invalid directory, offset (0..8192), or limit (1..64)";
    return result;
  }
  result.next_offset = uint32_t(offset);
  DIR *dir = opendir((base + directory).c_str());
  if (dir == nullptr) {
    // A card nobody has put a recording on has no such folder yet: that is an empty list, not a fault.
    if (directory != "/Recordings") result.error = "Directory unavailable";
    return result;
  }
  uint32_t skipped = 0;
  while (skipped < uint32_t(offset) && readdir(dir) != nullptr)
    skipped++;
  uint32_t examined = 0;
  while (examined < 128 && result.entries.size() < size_t(limit)) {
    auto *entry = readdir(dir);
    if (entry == nullptr)
      break;
    examined++;
    result.next_offset++;
    const std::string name(entry->d_name);
    const std::string path = (directory == "/" ? "" : directory) + "/" + name;
    if (!clean_path(path))
      continue;
    struct stat st;
    if (stat((base + path).c_str(), &st) != 0)
      continue;
    if (S_ISDIR(st.st_mode) && allowed_directory(path)) {
      result.entries.push_back({name, path, true, 0});
    } else if (S_ISREG(st.st_mode) && st.st_size > 44 && allowed_file(path)) {
      result.entries.push_back({name, std::string(SCHEME) + path, false, uint64_t(st.st_size)});
    }
  }
  result.has_more = readdir(dir) != nullptr;
  closedir(dir);
  return result;
}

// The favourites the original firmware kept for Hatch's own app: one JSON file on the card, about 11 KB (a copy of
// it is in the card's backup folder). Read-only and whole, so they can be offered for this firmware's touch ring.
inline constexpr const char *STOCK_ROUTINES[] = {"/RDL_data.ini", "/Downloaded/sound machine backup/RDL_data.ini"};
inline constexpr size_t STOCK_ROUTINES_MAX = 96 * 1024;
// "" and the text, or why not.
inline std::string read_stock_routines(const std::string &base, std::string &out) {
  for (const char *path : STOCK_ROUTINES) {
    const std::string full = base + path;
    struct stat st;
    if (stat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) continue;
    if (size_t(st.st_size) > STOCK_ROUTINES_MAX) return "The saved favourites are too big to read";
    const int fd = open(full.c_str(), O_RDONLY);
    if (fd < 0) continue;
    out.resize(size_t(st.st_size));
    size_t got = 0;
    while (got < out.size()) {
      const auto n = ::read(fd, out.data() + got, out.size() - got);
      if (n <= 0) break;
      got += size_t(n);
    }
    close(fd);
    if (got != out.size()) {
      out.clear();
      return "The saved favourites could not be read";
    }
    // (A Hatch that was never given any keeps a file of a byte or two: then the backup copy is tried.)
    if (out.size() >= 16) return "";
    out.clear();
  }
  return "This Hatch has no favourites saved by the Hatch app";
}

// The most one read() hands over. ESPHome cuts the JSON of an action's reply at 5120 bytes (json_util.cpp,
// "safety limit"), and base64 makes the data 4/3 as big: 3600 bytes become 4800, which leaves room for the rest of
// the reply. Asked for more, Home Assistant would get half a reply ("Invalid JSON response").
inline constexpr int32_t READ_MAX = 3600;

// Read-only: one piece of a file that page() would list, so a sound that exists only on the card can be copied off
// it. The file is opened, read and closed within the call: nothing stays open between calls, so an unmount, a restart
// or an update never meets an open file. Offsets stop at 2 GB (int32), far above any sound on the card.
inline LibraryChunk read(const std::string &base, const std::string &path, int32_t offset, int32_t length) {
  LibraryChunk result;
  if (!allowed_file(path) || offset < 0 || length < 1 || length > READ_MAX) {
    result.error = "Invalid file, offset, or length (1..3600)";
    return result;
  }
  const std::string full = base + path;
  struct stat st;
  if (stat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
    result.error = "File unavailable";
    return result;
  }
  result.size_bytes = uint64_t(st.st_size);
  if (uint64_t(offset) >= result.size_bytes)
    return result;
  const int fd = open(full.c_str(), O_RDONLY);
  if (fd < 0) {
    result.error = "File unavailable";
    return result;
  }
  result.data.resize(size_t(std::min<uint64_t>(uint64_t(length), result.size_bytes - uint64_t(offset))));
  size_t got = 0;
  if (lseek(fd, off_t(offset), SEEK_SET) == off_t(offset)) {
    while (got < result.data.size()) {
      const auto n = ::read(fd, result.data.data() + got, result.data.size() - got);
      if (n <= 0)
        break;
      got += size_t(n);
    }
  }
  close(fd);
  if (got != result.data.size()) {
    // A short read is never handed over as if it were the file: the copy would be silently wrong.
    result.data.clear();
    result.error = "Read failed";
  }
  return result;
}
}  // namespace library
}  // namespace esphome::sd_cache
