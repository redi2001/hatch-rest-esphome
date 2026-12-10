#pragma once

// The cache of web sounds on the card: one folder, files named by a key made from the address, the least recently
// played deleted when room is needed.
//
// Who calls: scan() on the mount task, before the card counts as mounted. find(), ready_dir(), make_room() and
// kept() on the play task and its card writer, which never touch the folder at the same moment (the writer starts
// after the play task has made room, and finishes before the next pass looks anything up). clear() and step_name()
// on the main loop, the first only while nothing plays. The counters are atomics; there is no lock.

#include "card_mount.h"

#ifdef USE_ESP32

#include "esphome/components/audio/audio.h"

#include <atomic>
#include <string>
#include <vector>

namespace esphome::sd_cache {

class CacheStore {
 public:
  explicit CacheStore(CardMount &card) : card_(card) {}

  void set_directory(const std::string &dir) { this->directory_ = dir; }
  void set_max_size(uint64_t bytes) { this->max_size_ = bytes; }
  void set_min_free(uint64_t bytes) { this->min_free_ = bytes; }
  void set_max_file(uint64_t bytes) { this->max_file_ = bytes; }
  void add_exclude(const std::string &pattern) { this->excludes_.push_back(pattern); }
  void add_ignore_query_param(const std::string &param) { this->ignore_params_.push_back(param); }
  void setup();
  void dump_config(bool enabled, bool mounted) const;

  const std::string &dir_path() const { return this->dir_path_; }  // "/sdcard/<directory>"
  uint64_t min_free() const { return this->min_free_; }
  uint64_t max_file() const { return this->max_file_; }
  uint32_t files() const { return this->cache_files_.load(); }
  float used_mb() const { return float(this->cache_bytes_.load()) / (1 << 20); }

  // The name a web address is kept under (without its ending), and whether it is never kept.
  std::string key(const std::string &url) const;
  bool excluded(const std::string &url) const;
  // The cached file for `key`, of any type this build decodes; "" when there is none.
  std::string find(const std::string &key, audio::AudioFileType &type) const;
  // The cache's folder is there (made if need be).
  bool ready_dir() const;
  // Count what is in the folder.
  void scan();
  // Delete least recently played files until the cache fits its size and the card has `need` bytes on top of the
  // room to be kept free. `keep` is never deleted. False if that can't be reached.
  bool make_room(uint64_t need, const std::string &keep);
  // A file of `bytes` was added.
  void kept(uint64_t bytes) {
    this->cache_bytes_ += bytes;
    this->cache_files_++;
  }
  // Delete every cached file.
  void clear();
  // The name of the cached file `step` places after (negative: before) the one whose name starts with `last`,
  // wrapping around, in file-name order; "" when the cache is empty.
  std::string step_name(const std::string &last, int step) const;

 protected:
  CardMount &card_;
  std::string directory_;
  std::string dir_path_;
  uint64_t max_size_{400ull << 20};
  uint64_t min_free_{50ull << 20};
  uint64_t max_file_{100ull << 20};
  std::vector<std::string> excludes_;
  std::vector<std::string> ignore_params_;
  std::atomic<uint64_t> cache_bytes_{0};
  std::atomic<uint32_t> cache_files_{0};
};

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
