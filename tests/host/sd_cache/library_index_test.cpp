// Listing a folder of the card from what was read once (library_index.h) gives, page for page, what reading the
// card for every page gives (library::page(), the way it was done before and still is when a folder cannot be
// kept). Driven by tests/test_sd_cache_library.py.
#include "library_index.h"
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <unistd.h>

using namespace esphome::sd_cache;

static bool same(const LibraryPage &a, const LibraryPage &b) {
  if (a.error != b.error || a.next_offset != b.next_offset || a.has_more != b.has_more || a.entries.size() != b.entries.size())
    return false;
  for (size_t i = 0; i < a.entries.size(); i++) {
    const auto &x = a.entries[i], &y = b.entries[i];
    if (x.name != y.name || x.uri != y.uri || x.is_directory != y.is_directory || x.size_bytes != y.size_bytes)
      return false;
  }
  return true;
}

// Counts what is asked of the card.
class CountingReader final : public library::DirReader {
 public:
  uint32_t opens = 0, records = 0, stats = 0;
  bool break_after_enabled = false;
  uint32_t break_after = 0;
  bool open(const std::string &base, const std::string &directory) override {
    this->opens++;
    this->seen_ = 0;
    this->broken_ = false;
    return this->real_.open(base, directory);
  }
  const char *next() override {
    if (this->break_after_enabled && this->seen_ >= this->break_after) {
      this->broken_ = true;
      return nullptr;
    }
    const char *name = this->real_.next();
    if (name != nullptr) {
      this->records++;
      this->seen_++;
    }
    return name;
  }
  bool stat(bool &d, bool &f, uint64_t &size) override {
    this->stats++;
    return this->real_.stat(d, f, size);
  }
  bool failed() const override { return this->broken_ || this->real_.failed(); }
  void close() override { this->real_.close(); }

 protected:
  library::PosixDirReader real_;
  uint32_t seen_ = 0;
  bool broken_ = false;
};

static int allocations = 0;
static bool refuse_memory = false;
static void *counted_alloc(size_t size) {
  if (refuse_memory) return nullptr;
  allocations++;
  return std::malloc(size);
}
static void counted_free(void *block) {
  if (block != nullptr) allocations--;
  std::free(block);
}

static void write(const std::string &path, size_t bytes) { std::ofstream(path, std::ios::binary) << std::string(bytes, 'a'); }

// Every folder, every cursor and every page length: the page from what is kept is the page read from the card.
static void every_page(library::DirIndex &index, CountingReader &reader, const std::string &base, const char *directory, uint32_t records) {
  for (int32_t limit : {1, 2, 7, 32, 48, 64}) {
    for (uint32_t offset = 0; offset <= records + 3; offset += (offset < 140 || offset + 140 > records ? 1 : 37)) {
      const auto kept = index.page(reader, base, directory, int32_t(offset), limit);
      const auto read = library::page(base, directory, int32_t(offset), limit);
      if (!same(kept, read)) {
        std::fprintf(stderr, "%s offset %u limit %d differs\n", directory, unsigned(offset), int(limit));
        assert(false);
      }
    }
  }
}

int main(int argc, char **argv) {
  assert(argc == 2);
  const std::string base = std::string(argv[1]) + "/card";
  for (const char *folder : {"/Rest_Sounds/wav", "/Rest_Sounds/bin", "/Sleep_Sounds", "/Downloaded/sound machine backup",
                             "/Alarm_Sounds", "/esphome_cache", "/Restore_Sounds/sub/deeper"})
    std::filesystem::create_directories(base + folder);
  // A card as it is: some 620 sounds in a handful of folders, with what else lies about in them.
  for (int i = 0; i < 400; i++) {
    char name[80];
    std::snprintf(name, sizeof(name), "/Sleep_Sounds/RIOT_Story Number %03d_SMA_%d.%s", i, i * 7919 % 1000, i % 5 == 0 ? "wav" : "MP3");
    write(base + name, 45 + size_t(i) * 13);
  }
  for (int i = 0; i < 30; i++) write(base + "/Sleep_Sounds/notes_" + std::to_string(i) + ".txt", 100);
  write(base + "/Sleep_Sounds/short.wav", 44);                    // a header and nothing else: not listed
  write(base + "/Sleep_Sounds/half.mp3.part", 5000);              // a download that is not finished
  write(base + "/Sleep_Sounds/bad%name.mp3", 5000);               // a name that is not offered
  std::filesystem::create_directories(base + "/Sleep_Sounds/folder.mp3");
  std::filesystem::create_directories(base + "/Sleep_Sounds/More");
  for (int i = 0; i < 200; i++) write(base + "/Rest_Sounds/wav/" + std::to_string(i) + "_sound16.wav", 1000 + size_t(i));
  for (int i = 0; i < 20; i++) write(base + "/Downloaded/Fetched " + std::to_string(i) + ".mp3", 70000);
  write(base + "/Downloaded/sound machine backup/copy.wav", 100);
  write(base + "/Restore_Sounds/sub/deeper/far.wav", 100);
  write(base + "/esphome_cache/0123456789abcdef.mp3", 100);

  CountingReader reader;
  {
    library::DirIndex index({counted_alloc, counted_free});
    const struct {
      const char *directory;
      uint32_t records;
    } folders[] = {{"/Sleep_Sounds", 437}, {"/Rest_Sounds/wav", 202}, {"/Downloaded", 23}, {"/Alarm_Sounds", 2},
                   {"/Restore_Sounds", 3}, {"/Restore_Sounds/sub", 3}, {"/Restore_Sounds/sub/deeper", 3}, {"/Rest_Sounds", 4}};
    for (const auto &folder : folders)
      every_page(index, reader, base, folder.directory, folder.records);
    // Each folder was read from the card once, however many pages were asked for (about 2400 each above), and
    // each record looked up once.
    assert(index.builds() == 8 && reader.opens == 8 && index.folders() == 8);
    assert(reader.records < 700 && reader.stats <= reader.records);
    assert(index.bytes() < 40 * 1024);  // names and sizes of 620 sounds
    // The top folder, a folder that is not there, and requests that are refused: answered as before, nothing kept.
    for (const char *directory : {"/", "/Recordings", "/RestMini_Sounds", "/esphome_cache", "/Downloaded/sound machine backup", "/Sleep_Sounds/../x", ""}) {
      for (int32_t offset : {0, 1, 5})
        assert(same(index.page(reader, base, directory, offset, 32), library::page(base, directory, offset, 32)));
    }
    assert(index.page(reader, base, "/Recordings", 0, 32).error.empty());
    assert(!index.page(reader, base, "/RestMini_Sounds", 0, 32).error.empty());
    for (const auto &bad : {std::pair<int32_t, int32_t>{-1, 32}, {8193, 32}, {0, 0}, {0, 65}, {2147483647, 32}})
      assert(same(index.page(reader, base, "/Sleep_Sounds", bad.first, bad.second), library::page(base, "/Sleep_Sounds", bad.first, bad.second)));
    assert(index.folders() == 8);

    // What is kept is what is served: a file that went without a word is still listed, and gone once told.
    const uint32_t opens = reader.opens;
    std::filesystem::remove(base + "/Downloaded/Fetched 3.mp3");
    std::set<std::string> names;
    for (const auto &entry : index.page(reader, base, "/Downloaded", 0, 64).entries) names.insert(entry.name);
    assert(names.count("Fetched 3.mp3") == 1 && reader.opens == opens);
    index.invalidate();
    every_page(index, reader, base, "/Downloaded", 22);
    names.clear();
    for (const auto &entry : index.page(reader, base, "/Downloaded", 0, 64).entries) names.insert(entry.name);
    assert(names.count("Fetched 3.mp3") == 0 && names.size() == 19 && reader.opens == opens + 1 && index.folders() == 1);
    // A file that came, one that got another name, a folder that came.
    write(base + "/Downloaded/New One.wav", 9000);
    std::filesystem::rename(base + "/Downloaded/Fetched 4.mp3", base + "/Downloaded/Renamed.mp3");
    std::filesystem::create_directories(base + "/Recordings");
    write(base + "/Recordings/My Song.mp3", 12345);
    index.invalidate();
    every_page(index, reader, base, "/Downloaded", 23);
    every_page(index, reader, base, "/Recordings", 3);
    const auto recordings = index.page(reader, base, "/Recordings", 0, 32);
    assert(recordings.entries.size() == 1 && recordings.entries[0].size_bytes == 12345 &&
           recordings.entries[0].uri == "hatch-library:///Recordings/My Song.mp3");

    // No memory, or reading the folder fails part-way: the page is read from the card as before, nothing is kept.
    index.invalidate();
    refuse_memory = true;
    every_page(index, reader, base, "/Rest_Sounds/wav", 202);
    assert(index.folders() == 0 && index.bytes() == 0);
    refuse_memory = false;
    reader.break_after_enabled = true;
    reader.break_after = 50;
    every_page(index, reader, base, "/Rest_Sounds/wav", 202);
    assert(index.folders() == 0);
    reader.break_after_enabled = false;
    every_page(index, reader, base, "/Rest_Sounds/wav", 202);
    assert(index.folders() == 1);

    // A folder too big to keep is read from the card as before; what is kept stays within its bound.
    std::filesystem::create_directories(base + "/Alarm_Sounds/big");
    const std::string long_name(180, 'n');
    for (int i = 0; i < 400; i++) write(base + "/Alarm_Sounds/big/" + long_name + std::to_string(i) + ".mp3", 50);
    assert(same(index.page(reader, base, "/Alarm_Sounds/big", 0, 64), library::page(base, "/Alarm_Sounds/big", 0, 64)));
    assert(same(index.page(reader, base, "/Alarm_Sounds/big", 390, 64), library::page(base, "/Alarm_Sounds/big", 390, 64)));
    assert(index.folders() == 1 && index.bytes() <= library::DirIndex::MAX_TOTAL_BYTES);
    // More folders than there are places, and more bytes than the bound: the ones longest unused go.
    for (int f = 0; f < 12; f++) {
      const std::string folder = "/Restore_Sounds/f" + std::to_string(f);
      std::filesystem::create_directories(base + folder);
      for (int i = 0; i < 150; i++) write(base + folder + "/" + long_name + std::to_string(i) + ".mp3", 50);
      assert(same(index.page(reader, base, folder, 100, 64), library::page(base, folder, 100, 64)));
      assert(index.folders() <= library::DirIndex::MAX_FOLDERS && index.bytes() <= library::DirIndex::MAX_TOTAL_BYTES);
    }
    assert(index.folders() >= 4);
  }
  assert(allocations == 0);  // everything that was kept was given back
  std::puts("library index ok");
  return 0;
}
