// "My recordings" (recordings.h): the names, the upload from its first piece to the file in place, and deleting and
// renaming, against a folder on this computer. The same code as on the Hatch.
#include "library_fetch.h"
#include "local_library.h"
#include "recordings.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <vector>
using namespace esphome::sd_cache;
using recordings::Upload;

static std::vector<uint8_t> mp3(size_t n, uint8_t seed) {
  std::vector<uint8_t> v(n);
  for (size_t i = 0; i < n; i++) v[i] = uint8_t(seed + i * 31 + (i >> 8));
  v[0] = 'I'; v[1] = 'D'; v[2] = '3';
  return v;
}
static std::vector<uint8_t> slurp(const std::string &p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static bool there(const std::string &p) { struct stat st; return stat(p.c_str(), &st) == 0; }
static int files_in(const std::string &dir) {
  int n = 0;
  DIR *d = opendir(dir.c_str());
  if (d == nullptr) return -1;
  while (auto *e = readdir(d)) if (e->d_name[0] != '.') n++;
  closedir(d);
  return n;
}
// The whole of it in pieces the size the web server hands over.
static std::string send(Upload &up, const std::vector<uint8_t> &data, size_t upto = SIZE_MAX) {
  for (size_t at = 0; at < data.size() && at < upto;) {
    const size_t n = std::min<size_t>(1460, std::min(data.size(), upto) - at);
    const std::string e = up.write(data.data() + at, n);
    if (!e.empty()) return e;
    at += n;
  }
  return "";
}

int main(int argc, char **argv) {
  assert(argc == 2);
  const std::string base = argv[1], folder = base + "/Recordings";
  const uint64_t ROOM = 1ull << 30;

  // Names: no folders, plain letters only, one dot, the ending in small letters; only MP3 and WAV.
  assert(recordings::clean_name("Goodnight.mp3") == "Goodnight.mp3");
  assert(recordings::clean_name("C:\\Users\\me\\My  Story (final).v2.MP3") == "My Story final v2.mp3");
  assert(recordings::clean_name("../../etc/passwd.wav") == "passwd.wav");
  assert(recordings::clean_name("/Sleep_Sounds/../x.wav") == "x.wav");
  assert(recordings::clean_name("caf\xc3\xa9 \xf0\x9f\x8c\x99.wav") == "caf.wav");
  assert(recordings::clean_name("  -- the_one --  .Wav") == "-- the_one --.wav");
  assert(recordings::clean_name("\xe6\x97\xa5\xe6\x9c\xac.mp3") == "Recording.mp3");
  assert(recordings::clean_name(".mp3") == "Recording.mp3");
  assert(recordings::clean_name(std::string(200, 'a') + ".mp3") == std::string(48, 'a') + ".mp3");
  for (const char *bad : {"memo.m4a", "memo.aac", "memo.mp3.m4a", "memo", "memo.", "memo.flac", "memo.mp3.part", "mp3", ""})
    assert(recordings::clean_name(bad).empty());
  for (const char *ok : {"/Recordings/Goodnight.mp3", "/Recordings/My Story 2.wav", "/Recordings/a-b_c.mp3"})
    assert(recordings::allowed_path(ok) && fetch::allowed_target(ok) && library::allowed_file(ok));
  for (const char *bad : {"/Recordings/x.MP3", "/Recordings/sub/x.mp3", "/Recordings/../Sleep_Sounds/x.wav", "/Recordings/x.m4a", "/Recordings/ x.mp3",
                          "/Recordings/x .mp3", "/Recordings/a  b.mp3", "/Recordings/x.mp3.part", "/Recordings/.mp3", "/Downloaded/x.mp3", "/Recordings/", "/Recordings", "Recordings/x.mp3",
                          "/Recordings/x%20y.mp3", "/Recordings/a.b.mp3", ""})
    assert(!recordings::allowed_path(bad));
  assert(!fetch::allowed_target("/Recordings/x.m4a") && !fetch::allowed_target("/Recordings/sub/x.mp3"));

  // What a file is, from its first bytes.
  const uint8_t wav[] = {'R', 'I', 'F', 'F', 1, 2, 3, 4, 'W', 'A', 'V', 'E'}, m4a[] = {0, 0, 0, 0x20, 'f', 't', 'y', 'p', 'M', '4', 'A', ' '}, frame[] = {0xFF, 0xFB, 0x90, 0x00};
  assert(recordings::looks_like(wav, 12, true) && !recordings::looks_like(wav, 12, false) && !recordings::looks_like(wav, 11, true));
  assert(recordings::looks_like(frame, 4, false) && recordings::looks_like(reinterpret_cast<const uint8_t *>("ID3"), 3, false));
  assert(!recordings::looks_like(m4a, 12, false) && !recordings::looks_like(m4a, 12, true));

  // What the card is doing decides whether a recording is taken at all.
  assert(recordings::refusal({true, true, false, false, false}) == nullptr);
  assert(std::string(recordings::refusal({false, true, false, false, false})) == "Card not mounted");
  assert(recordings::refusal({true, false, false, false, false}) != nullptr);
  assert(std::string(recordings::refusal({true, true, true, false, false})).find("download") != std::string::npos);
  assert(std::string(recordings::refusal({true, true, false, true, false})).find("copied") != std::string::npos);
  assert(std::string(recordings::refusal({true, true, false, false, true})).find("playing") != std::string::npos);

  // A card without the folder lists no recordings (and no fault); other folders that are missing are a fault.
  assert(library::page(base, "/Recordings", 0, 64).error.empty() && library::page(base, "/Recordings", 0, 64).entries.empty());
  assert(!library::page(base, "/Sleep_Sounds", 0, 64).error.empty());

  { // A recording arrives whole: under its cleaned name, byte for byte, nothing else left, and it is listed.
    Upload up;
    const auto data = mp3(100000, 7);
    assert(up.begin(base, "My Story!.MP3", data.size(), ROOM).empty() && up.active() && up.path() == "/Recordings/My Story.mp3");
    assert(there(folder + "/My Story.mp3.part") && !there(folder + "/My Story.mp3"));
    assert(send(up, data).empty() && up.received() == 100000);
    assert(up.finish().empty() && !up.active());
    assert(slurp(folder + "/My Story.mp3") == data && files_in(folder) == 1);
    const auto page = library::page(base, "/Recordings", 0, 64);
    assert(page.entries.size() == 1 && page.entries[0].name == "My Story.mp3" && page.entries[0].uri == "hatch-library:///Recordings/My Story.mp3");
    assert(library::uri_path(page.entries[0].uri) == "/Recordings/My Story.mp3");
  }
  { // The same name again: " 2", then " 3"; the first one is untouched.
    for (const char *want : {"/Recordings/My Story 2.mp3", "/Recordings/My Story 3.mp3"}) {
      Upload up;
      const auto data = mp3(3000, 9);
      assert(up.begin(base, "My Story.mp3", data.size(), ROOM).empty() && up.path() == want);
      assert(send(up, data).empty() && up.finish().empty());
    }
    assert(slurp(folder + "/My Story.mp3") == mp3(100000, 7) && files_in(folder) == 3);
    assert(recordings::free_name(base, std::string(48, 'a') + ".mp3") == std::string(48, 'a') + ".mp3");
    std::ofstream(folder + "/" + std::string(48, 'b') + ".wav") << "x";
    assert(recordings::free_name(base, std::string(48, 'b') + ".wav") == std::string(46, 'b') + " 2.wav");
    ::unlink((folder + "/" + std::string(48, 'b') + ".wav").c_str());
  }
  { // A NAME TAKEN MANY TIMES OVER: a set number of names is tried (each is a question to the card), then the file
    // is refused with what to do about it, and nothing is written. No name past the last one tried is ever used.
    const int before = files_in(folder);
    std::ofstream(folder + "/Busy.mp3") << "x";
    for (int n = 2; n <= recordings::NAME_TRIES; n++) std::ofstream(folder + "/Busy " + std::to_string(n) + ".mp3") << "x";
    assert(recordings::free_name(base, "Busy.mp3").empty());            // (" 51" is free, and is not looked for)
    Upload up;
    const auto data = mp3(3000, 9);
    assert(up.begin(base, "Busy.mp3", data.size(), ROOM) == "Rename the file and try again" && !up.active());
    assert(files_in(folder) == before + recordings::NAME_TRIES);
    // The last name tried is still a name.
    const std::string last = "Busy " + std::to_string(recordings::NAME_TRIES) + ".mp3";
    ::unlink((folder + "/" + last).c_str());
    assert(recordings::free_name(base, "Busy.mp3") == last);
    ::unlink((folder + "/Busy.mp3").c_str());
    for (int n = 2; n < recordings::NAME_TRIES; n++) ::unlink((folder + "/Busy " + std::to_string(n) + ".mp3").c_str());
    assert(files_in(folder) == before);
  }
  { // Refused before anything is written: a kind that will not play, nothing in it, too large, no room.
    Upload up;
    assert(up.begin(base, "memo.m4a", 5000, ROOM) == "Use an MP3 or WAV file");
    assert(up.begin(base, "a.mp3", 0, ROOM) == "That file is empty" && up.begin(base, "a.mp3", 44, ROOM) == "That file is empty");
    assert(up.begin(base, "a.mp3", recordings::MAX_BYTES + 1, ROOM) == "That file is larger than 50 MB");
    assert(up.begin(base, "a.mp3", 1 << 20, (1 << 20) + recordings::SPARE_BYTES - 1) == "Not enough room on the card");
    assert(!up.active() && files_in(folder) == 3);
    assert(up.begin(base, "a.mp3", 1 << 20, (1 << 20) + recordings::SPARE_BYTES).empty());
    up.abort();
    assert(up.begin(base, "a.mp3", recordings::MAX_BYTES, ROOM).empty());
    up.abort();
    assert(files_in(folder) == 3);
  }
  { // One at a time: a second is refused while one runs, and does not disturb it.
    Upload up;
    const auto data = mp3(20000, 1);
    assert(up.begin(base, "first.mp3", data.size(), ROOM).empty());
    assert(send(up, data, 10000).empty());
    assert(up.begin(base, "second.mp3", 5000, ROOM) == "Another recording is being added");
    assert(up.path() == "/Recordings/first.mp3" && !there(folder + "/second.mp3.part"));
    assert(send(up, std::vector<uint8_t>(data.begin() + 10000, data.end())).empty() && up.finish().empty());
    assert(slurp(folder + "/first.mp3") == data);
    assert(recordings::remove(base, "/Recordings/first.mp3").empty());
  }
  { // The phone goes away part-way (abort), or the end comes early (finish): no file, no part of one.
    for (int kind = 0; kind < 2; kind++) {
      Upload up;
      const auto data = mp3(50000, 3);
      assert(up.begin(base, "gone.wav", data.size(), ROOM).empty());
      std::vector<uint8_t> head = data;
      std::memcpy(head.data(), "RIFF....WAVE", 12);
      assert(send(up, head, 30000).empty() && there(folder + "/gone.wav.part"));
      if (kind == 0) up.abort(); else assert(up.finish() == "The upload ended early");
      assert(!up.active() && !there(folder + "/gone.wav") && !there(folder + "/gone.wav.part") && files_in(folder) == 3);
      assert(up.write(head.data(), 10) == "No recording is being added" && up.finish() == "No recording is being added");
    }
    { Upload dropped; assert(dropped.begin(base, "dropped.mp3", 9000, ROOM).empty()); }   // given up without a word
    assert(files_in(folder) == 3);
  }
  { // More than was announced, and a file that is not what its name says: gone, with the reason.
    Upload up;
    const auto data = mp3(5000, 3);
    assert(up.begin(base, "long.mp3", 4000, ROOM).empty());
    assert(send(up, data) == "More arrived than the file was said to hold" && !up.active() && files_in(folder) == 3);
    std::vector<uint8_t> memo(20000, 0);
    std::memcpy(memo.data() + 4, "ftypM4A ", 8);
    assert(up.begin(base, "memo.mp3", memo.size(), ROOM).empty());
    assert(send(up, memo) == "Use an MP3 or WAV file" && !up.active());
    assert(up.begin(base, "short.wav", 100, ROOM).empty());   // (shorter than one piece: looked at when it ends)
    assert(send(up, std::vector<uint8_t>(100, 'x')).empty() && up.finish() == "Use an MP3 or WAV file");
    assert(files_in(folder) == 3);
  }
  { // What a power cut left behind goes with the next upload.
    std::ofstream(folder + "/old.mp3.part") << "half";
    std::ofstream(folder + "/older.wav.PART") << "half";
    Upload up;
    assert(up.begin(base, "new.mp3", 9000, ROOM).empty());
    assert(!there(folder + "/old.mp3.part") && !there(folder + "/older.wav.PART") && there(folder + "/new.mp3.part"));
    up.abort();
    assert(files_in(folder) == 3);
  }
  { // Another title: the file's name changes, its ending stays; never onto another recording, never out of the folder.
    std::string now;
    assert(recordings::rename(base, "/Recordings/My Story 2.mp3", "Goodnight, little one.", now).empty() && now == "/Recordings/Goodnight little one.mp3");
    assert(there(folder + "/Goodnight little one.mp3") && !there(folder + "/My Story 2.mp3"));
    assert(recordings::rename(base, now, "My Story", now) == "There is already a recording with that name" && there(folder + "/Goodnight little one.mp3"));
    assert(recordings::rename(base, "/Recordings/Goodnight little one.mp3", "Goodnight little one", now).empty());   // the name it has
    assert(recordings::rename(base, "/Recordings/Goodnight little one.mp3", "../../x", now).empty() && now == "/Recordings/x.mp3" && there(folder + "/x.mp3"));
    assert(recordings::rename(base, "/Recordings/x.mp3", "\xc3\xa9", now) == "Use letters and numbers for the name");
    assert(recordings::rename(base, "/Recordings/none.mp3", "y", now) == "That recording is not there any more");
    assert(recordings::rename(base, "/Sleep_Sounds/x.mp3", "y", now) == "That is not a recording");
  }
  { // Deleting: recordings only.
    assert(recordings::remove(base, "/Recordings/x.mp3").empty() && !there(folder + "/x.mp3"));
    assert(recordings::remove(base, "/Recordings/x.mp3") == "That recording is not there any more");
    assert(recordings::remove(base, "/Recordings/../Recordings/My Story.mp3") == "That is not a recording");
    assert(recordings::remove(base, "/Downloaded/one.mp3") == "That is not a recording");
    assert(files_in(folder) == 2 && slurp(folder + "/My Story.mp3") == mp3(100000, 7));
  }
  { // Home Assistant's app hands a recording over as a download: into the same folder, under the same names.
    struct Web : fetch::Source {
      std::vector<uint8_t> data; size_t sent{0};
      int64_t open(std::string &) override { return int64_t(data.size()); }
      int read(uint8_t *b, size_t n) override { n = std::min(n, data.size() - sent); std::memcpy(b, data.data() + sent, n); sent += n; return int(n); }
      void close() override {}
    } web;
    web.data = mp3(30000, 5);
    std::atomic<uint32_t> received{0}, total{0};
    std::atomic<bool> cancel{false};
    assert(fetch::download(web, base, "/Recordings/From the app.mp3", false, ROOM, received, total, cancel).empty());
    assert(slurp(folder + "/From the app.mp3") == web.data && !there(folder + "/From the app.mp3.part"));
    assert(fetch::allowed_url("http://192.168.1.20:8123/media/local/x.mp3?authSig=" + std::string(600, 'a')) && !fetch::allowed_url("http://x/" + std::string(700, 'a')));
  }
  return 0;
}
