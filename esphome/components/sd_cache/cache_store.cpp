#include "cache_store.h"
// Who calls what, and on which task: cache_store.h.

#ifdef USE_ESP32

#include "card_paths.h"
#include "file_types.h"

#include "esphome/core/log.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cinttypes>
#include <cstdio>

namespace esphome::sd_cache {

static const char *const TAG = "sd_cache";

void CacheStore::setup() { this->dir_path_ = std::string(BASE_PATH) + "/" + this->directory_; }

void CacheStore::dump_config(bool enabled, bool mounted) const {
  ESP_LOGCONFIG(TAG,
                "SD Cache Media Source:\n"
                "  Directory: %s\n"
                "  Max size: %" PRIu32 " MB, keep free: %" PRIu32 " MB, max file: %" PRIu32 " MB\n"
                "  Enabled: %s, mounted: %s",
                this->dir_path_.c_str(), uint32_t(this->max_size_ >> 20), uint32_t(this->min_free_ >> 20),
                uint32_t(this->max_file_ >> 20), YESNO(enabled), YESNO(mounted));
  LOG_PIN("  Power pin: ", this->card_.power_pin());
  for (const auto &e : this->excludes_)
    ESP_LOGCONFIG(TAG, "  Never cached: URLs containing '%s'", e.c_str());
}

bool CacheStore::excluded(const std::string &url) const {
  for (const auto &e : this->excludes_) {
    if (url.find(e) != std::string::npos)
      return true;
  }
  return false;
}

std::string CacheStore::key(const std::string &url) const {
  // Drop ignored query parameters, then FNV-1a 64 of what is left.
  std::string norm = url;
  size_t q = url.find('?');
  if (q != std::string::npos) {
    norm = url.substr(0, q);
    std::string kept;
    size_t pos = q + 1;
    while (pos <= url.size()) {
      size_t amp = url.find('&', pos);
      if (amp == std::string::npos)
        amp = url.size();
      std::string param = url.substr(pos, amp - pos);
      std::string name = param.substr(0, param.find('='));
      bool ignore = param.empty();
      for (const auto &p : this->ignore_params_)
        ignore |= name == p;
      if (!ignore)
        kept += (kept.empty() ? "?" : "&") + param;
      pos = amp + 1;
    }
    norm += kept;
  }
  uint64_t h = 0xcbf29ce484222325ull;
  for (unsigned char c : norm) {
    h ^= c;
    h *= 0x100000001b3ull;
  }
  char buf[17];
  snprintf(buf, sizeof(buf), "%016" PRIx64, h);
  return buf;
}

std::string CacheStore::find(const std::string &key, audio::AudioFileType &type) const {
  for (const auto &ft : FILE_TYPES) {
    std::string p = this->dir_path_ + "/" + key + "." + ft.ext;
    struct stat st;
    if (stat(p.c_str(), &st) == 0) {
      type = ft.type;
      return p;
    }
  }
  return "";
}

bool CacheStore::ready_dir() const {
  struct stat cache_dir_stat;
  return (stat(this->dir_path_.c_str(), &cache_dir_stat) == 0 && S_ISDIR(cache_dir_stat.st_mode)) ||
         mkdir(this->dir_path_.c_str(), 0775) == 0;
}

void CacheStore::scan() {
  uint64_t bytes = 0;
  uint32_t files = 0;
  DIR *dir = opendir(this->dir_path_.c_str());
  if (dir == nullptr)
    return;
  while (struct dirent *e = readdir(dir)) {
    if (e->d_type == DT_DIR)
      continue;
    // Scanning is read-only, including interrupted downloads. Clear cache can remove those explicitly.
    if (ends_with(e->d_name, PART_SUFFIX))
      continue;
    std::string path = this->dir_path_ + "/" + e->d_name;
    struct stat st;
    if (stat(path.c_str(), &st) == 0) {
      bytes += st.st_size;
      files++;
    }
  }
  closedir(dir);
  this->cache_bytes_ = bytes;
  this->cache_files_ = files;
}

bool CacheStore::make_room(uint64_t need, const std::string &keep) {
  while (this->cache_bytes_.load() > this->max_size_ || this->card_.free_bytes() < this->min_free_ + need) {
    // Evict the least recently played file (mtime is bumped on every hit).
    std::string oldest;
    time_t oldest_time = 0;
    off_t oldest_size = 0;
    DIR *dir = opendir(this->dir_path_.c_str());
    if (dir == nullptr)
      return false;
    while (struct dirent *e = readdir(dir)) {
      if (e->d_type == DT_DIR || ends_with(e->d_name, PART_SUFFIX))
        continue;
      std::string path = this->dir_path_ + "/" + e->d_name;
      if (path == keep)
        continue;
      struct stat st;
      if (stat(path.c_str(), &st) == 0 && (oldest.empty() || st.st_mtime < oldest_time)) {
        oldest = path;
        oldest_time = st.st_mtime;
        oldest_size = st.st_size;
      }
    }
    closedir(dir);
    if (oldest.empty() || unlink(oldest.c_str()) != 0)
      return false;
    this->cache_bytes_ -= oldest_size;
    this->cache_files_--;
    this->card_.give_back(uint64_t(oldest_size));
    ESP_LOGI(TAG, "Evicted %s (%" PRIu32 " KB)", oldest.c_str() + this->dir_path_.size() + 1,
             uint32_t(oldest_size / 1024));
  }
  return true;
}

void CacheStore::clear() {
  DIR *dir = opendir(this->dir_path_.c_str());
  if (dir == nullptr)
    return;
  uint32_t removed = 0;
  while (struct dirent *e = readdir(dir)) {
    if (e->d_type == DT_DIR)
      continue;
    std::string path = this->dir_path_ + "/" + e->d_name;
    if (unlink(path.c_str()) == 0)
      removed++;
  }
  closedir(dir);
  this->card_.refresh_free();
  this->cache_bytes_ = 0;
  this->cache_files_ = 0;
  ESP_LOGI(TAG, "Cache cleared: %" PRIu32 " files removed", removed);
}

std::string CacheStore::step_name(const std::string &last, int step) const {
  std::vector<std::string> names;
  DIR *dir = opendir(this->dir_path_.c_str());
  if (dir == nullptr)
    return "";
  while (struct dirent *e = readdir(dir)) {
    if (e->d_type != DT_DIR && type_for(e->d_name) != audio::AudioFileType::NONE)
      names.emplace_back(e->d_name);
  }
  closedir(dir);
  if (names.empty())
    return "";
  std::sort(names.begin(), names.end());
  // Step from the file playing now (or last played); if that isn't cached, start at the first (or last) file.
  const int n = int(names.size());
  int cur = -1;
  for (int i = 0; i < n && !last.empty(); i++) {
    if (names[i].starts_with(last)) {
      cur = i;
      break;
    }
  }
  const int next = cur < 0 ? (step >= 0 ? 0 : n - 1) : ((cur + step) % n + n) % n;
  return names[next];
}

}  // namespace esphome::sd_cache

#endif  // USE_ESP32
