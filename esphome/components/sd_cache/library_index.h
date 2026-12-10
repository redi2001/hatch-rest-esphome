#pragma once

// A folder of the card's library, read once and kept, so that listing it page by page does not read the folder
// from its start for every page, nor look every file up a second time for its size.
//
// What is kept is every record of the folder in the card's own order: for a record that is listed, its name and
// size; for one that is not (a file that is no sound, a folder that is not offered), only that it is there, because
// the cursor of page() counts records. A page cut from this is the page library::page() would have read from the
// card: same entries, same order, same cursor. When a folder cannot be kept (no memory, too many records, the
// reader failed) the page is read from the card as before.
//
// Who calls: page() on the main loop only. invalidate() from any task (the download task calls it when its file
// is in place): it only sets a flag, and what is kept is thrown away by the next page(). No lock.
// Whoever adds, removes or renames a file in a listed folder, or puts the card away, must call invalidate().
//
// Memory: one block per folder from `Memory` (PSRAM on the unit), at most MAX_FOLDER_BYTES each and
// MAX_TOTAL_BYTES together; the folder longest unused goes first. A card holds some 620 sounds in a handful of
// folders: about 30 KB in all.
//
// Plain C++ so that it is tested on a computer (tests/host/sd_cache/library_index_test.cpp).

#include "local_library.h"

#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>

namespace esphome::sd_cache::library {

// Reads a folder record by record, in the card's own order.
class DirReader {
 public:
  virtual ~DirReader() = default;
  virtual bool open(const std::string &base, const std::string &directory) = 0;
  // The next record's name; nullptr at the end, and when reading failed (then failed() says so).
  virtual const char *next() = 0;
  // What the record just read is. False: it cannot be told (it is then not listed).
  virtual bool stat(bool &is_directory, bool &is_file, uint64_t &size) = 0;
  virtual bool failed() const = 0;
  virtual void close() = 0;
};

// The way library::page() itself reads a folder: readdir(), and stat() for each record that could be listed.
class PosixDirReader final : public DirReader {
 public:
  ~PosixDirReader() override { this->close(); }
  bool open(const std::string &base, const std::string &directory) override {
    this->close();
    this->folder_ = base + (directory == "/" ? "" : directory) + "/";
    this->failed_ = false;
    this->dir_ = opendir((base + directory).c_str());
    return this->dir_ != nullptr;
  }
  const char *next() override {
    errno = 0;
    this->entry_ = readdir(this->dir_);
    if (this->entry_ == nullptr) {
      this->failed_ = errno != 0;
      return nullptr;
    }
    return this->entry_->d_name;
  }
  bool stat(bool &is_directory, bool &is_file, uint64_t &size) override {
    struct stat st;
    if (::stat((this->folder_ + this->entry_->d_name).c_str(), &st) != 0)
      return false;
    is_directory = S_ISDIR(st.st_mode);
    is_file = S_ISREG(st.st_mode);
    size = uint64_t(st.st_size);
    return true;
  }
  bool failed() const override { return this->failed_; }
  void close() override {
    if (this->dir_ != nullptr)
      closedir(this->dir_);
    this->dir_ = nullptr;
  }

 protected:
  DIR *dir_{nullptr};
  struct dirent *entry_{nullptr};
  std::string folder_;
  bool failed_{false};
};

class DirIndex {
 public:
  struct Memory {
    void *(*alloc)(size_t);
    void (*release)(void *);
  };
  static constexpr size_t MAX_FOLDER_BYTES = 64 * 1024;
  static constexpr size_t MAX_TOTAL_BYTES = 160 * 1024;
  static constexpr size_t MAX_FOLDERS = 8;
  // page() takes a cursor up to 8192 and looks at 128 records and one more from there: a folder with more records
  // than that is not kept.
  static constexpr uint32_t MAX_RECORDS = 8192 + 128 + 1;

  DirIndex() : DirIndex(Memory{std::malloc, std::free}) {}
  explicit DirIndex(Memory memory) : memory_(memory) {}
  ~DirIndex() { this->drop_all_(); }
  DirIndex(const DirIndex &) = delete;
  DirIndex &operator=(const DirIndex &) = delete;

  void invalidate() { this->stale_.store(true); }

  // What library::page(base, directory, offset, limit) answers, from what is kept where that is possible.
  LibraryPage page(DirReader &reader, const std::string &base, const std::string &directory, int32_t offset,
                   int32_t limit) {
    if (this->stale_.exchange(false))
      this->drop_all_();
    // The card's top folder is a handful of records, and other parts of the firmware make folders in it: read
    // every time. A request that is refused is refused by the one place that words the refusal.
    if (directory == "/" || !allowed_directory(directory) || offset < 0 || offset > 8192 || limit < 1 || limit > 64)
      return library::page(base, directory, offset, limit);
    const Folder *folder = this->folder_(reader, base, directory);
    if (folder == nullptr)
      return library::page(base, directory, offset, limit);
    LibraryPage result;
    result.next_offset = uint32_t(offset);
    const std::string prefix = directory + "/";
    const uint8_t *at = folder->records, *const end = folder->records + folder->bytes;
    for (uint32_t skipped = 0; skipped < uint32_t(offset) && at < end; skipped++)
      at = after_(at);
    uint32_t examined = 0;
    while (examined < 128 && result.entries.size() < size_t(limit) && at < end) {
      examined++;
      result.next_offset++;
      const uint8_t kind = at[0];
      if (kind != SKIPPED) {
        const std::string name(reinterpret_cast<const char *>(at + 2), at[1]);
        if (kind == DIRECTORY) {
          result.entries.push_back({name, prefix + name, true, 0});
        } else {
          uint64_t size;
          std::memcpy(&size, at + 2 + at[1], sizeof(size));
          result.entries.push_back({name, std::string(SCHEME) + prefix + name, false, size});
        }
      }
      at = after_(at);
    }
    result.has_more = at < end;
    return result;
  }

  // For the tests: how often a folder was read from the card, and what is kept.
  uint32_t builds() const { return this->builds_; }
  size_t bytes() const {
    size_t total = 0;
    for (const auto &folder : this->folders_)
      total += folder.bytes;
    return total;
  }
  size_t folders() const {
    size_t count = 0;
    for (const auto &folder : this->folders_)
      count += folder.records != nullptr;
    return count;
  }

 protected:
  // A record: its kind; for one that is listed the length of its name and the name; for a file its size after that.
  enum : uint8_t { SKIPPED = 0, DIRECTORY = 1, FILE_ = 2 };
  struct Folder {
    std::string directory;
    uint8_t *records{nullptr};
    size_t bytes{0};
    uint32_t used{0};
  };

  static const uint8_t *after_(const uint8_t *at) {
    if (at[0] == SKIPPED)
      return at + 1;
    return at + 2 + at[1] + (at[0] == FILE_ ? sizeof(uint64_t) : 0);
  }

  const Folder *folder_(DirReader &reader, const std::string &base, const std::string &directory) {
    for (auto &folder : this->folders_) {
      if (folder.records != nullptr && folder.directory == directory) {
        folder.used = ++this->clock_;
        return &folder;
      }
    }
    // Read into a block of the most a folder may take, then keep a copy of the size it came to.
    auto *scratch = static_cast<uint8_t *>(this->memory_.alloc(MAX_FOLDER_BYTES));
    if (scratch == nullptr)
      return nullptr;
    size_t bytes = 0;
    bool whole = reader.open(base, directory);
    if (whole) {
      this->builds_++;
      uint32_t records = 0;
      while (const char *name = reader.next()) {
        uint8_t kind = SKIPPED;
        uint64_t size = 0;
        const size_t length = std::strlen(name);
        const std::string path = directory + "/" + name;
        bool is_directory = false, is_file = false;
        if (length <= 255 && clean_path(path) && reader.stat(is_directory, is_file, size)) {
          if (is_directory && allowed_directory(path))
            kind = DIRECTORY;
          else if (is_file && size > 44 && allowed_file(path))
            kind = FILE_;
        }
        const size_t need = kind == SKIPPED ? 1 : 2 + length + (kind == FILE_ ? sizeof(uint64_t) : 0);
        if (++records > MAX_RECORDS || bytes + need > MAX_FOLDER_BYTES) {
          whole = false;
          break;
        }
        scratch[bytes] = kind;
        if (kind != SKIPPED) {
          scratch[bytes + 1] = uint8_t(length);
          std::memcpy(scratch + bytes + 2, name, length);
          if (kind == FILE_)
            std::memcpy(scratch + bytes + 2 + length, &size, sizeof(size));
        }
        bytes += need;
      }
      whole = whole && !reader.failed();
      reader.close();
    }
    Folder *kept = whole ? this->room_(bytes) : nullptr;
    if (kept != nullptr) {
      // (A folder with nothing in it still gets a block, so that "kept" and "not kept" stay apart.)
      kept->records = static_cast<uint8_t *>(this->memory_.alloc(bytes > 0 ? bytes : 1));
      if (kept->records != nullptr) {
        std::memcpy(kept->records, scratch, bytes);
        kept->bytes = bytes;
        kept->directory = directory;
        kept->used = ++this->clock_;
      } else {
        kept = nullptr;
      }
    }
    this->memory_.release(scratch);
    return kept;
  }

  // A free place for a folder of `bytes`, made by letting go of the folders longest unused.
  Folder *room_(size_t bytes) {
    for (;;) {
      Folder *free = nullptr, *oldest = nullptr;
      for (auto &folder : this->folders_) {
        if (folder.records == nullptr)
          free = &folder;
        else if (oldest == nullptr || folder.used < oldest->used)
          oldest = &folder;
      }
      if (free != nullptr && this->bytes() + bytes <= MAX_TOTAL_BYTES)
        return free;
      if (oldest == nullptr)
        return nullptr;
      this->drop_(*oldest);
    }
  }

  void drop_(Folder &folder) {
    if (folder.records != nullptr)
      this->memory_.release(folder.records);
    folder = Folder{};
  }
  void drop_all_() {
    for (auto &folder : this->folders_)
      this->drop_(folder);
  }

  Memory memory_;
  Folder folders_[MAX_FOLDERS];
  uint32_t clock_{0};
  uint32_t builds_{0};
  std::atomic<bool> stale_{false};
};

}  // namespace esphome::sd_cache::library
