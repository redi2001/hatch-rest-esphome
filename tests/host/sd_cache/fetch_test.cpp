// A sound file onto the card (library_fetch.h): the same copying code as on the Hatch, against a folder on this
// computer and a pretend web address.
#include "library_fetch.h"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
using namespace esphome::sd_cache;

struct Pretend : fetch::Source {
  std::vector<uint8_t> data;
  int64_t says{-2};      // the length open() reports (-2: the true one)
  int break_at{-1};      // read() fails once this many bytes went out
  size_t sent{0};
  int opened{0}, closed{0};
  std::string open_error;
  int64_t open(std::string &error) override { opened++; if (!open_error.empty()) { error = open_error; return -1; } return says == -2 ? int64_t(data.size()) : says; }
  int read(uint8_t *buffer, size_t size) override {
    if (break_at >= 0 && sent >= size_t(break_at)) return -1;
    size_t n = std::min(size, data.size() - sent);
    if (break_at >= 0) n = std::min(n, size_t(break_at) - sent);
    std::memcpy(buffer, data.data() + sent, n); sent += n; return int(n);
  }
  void close() override { closed++; }
};
static std::vector<uint8_t> bytes(size_t n, uint8_t seed) { std::vector<uint8_t> v(n); for (size_t i = 0; i < n; i++) v[i] = uint8_t(seed + i * 31 + (i >> 8)); return v; }
static std::vector<uint8_t> slurp(const std::string &p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static bool there(const std::string &p) { struct stat st; return stat(p.c_str(), &st) == 0; }

int main(int argc, char **argv) {
  assert(argc == 2);
  const std::string base = argv[1];
  std::atomic<uint32_t> received{0}, total{0};
  std::atomic<bool> cancel{false};
  const uint64_t ROOM = 1ull << 30;

  // Where a download may go, and from where.
  for (const char *ok : {"/Downloaded/BeRIOTYukiTTR_20220608.mp3", "/Downloaded/noSound.wav", "/Downloaded/a-b_c.1.MP3"}) assert(fetch::allowed_target(ok));
  for (const char *bad : {"/Sleep_Sounds/x.wav", "/Downloaded/../Sleep_Sounds/x.wav", "/Downloaded/sub/x.wav", "/Downloaded/.hidden.wav", "/Downloaded/x.txt",
                          "/Downloaded/x y.wav", "/Downloaded/.wav", "Downloaded/x.wav", "/Downloaded/x.wav/", "/downloaded/x.wav", "/Downloaded/x.wav.part", ""})
    assert(!fetch::allowed_target(bad));
  assert(!fetch::allowed_target("/Downloaded/" + std::string(100, 'a') + ".wav"));
  assert(fetch::allowed_url("http://192.168.1.20:8080/hatch/BeRIOTYukiTTR_20220608.mp3"));
  for (const char *bad : {"https://example.com/a.mp3", "http://a b/c.mp3", "ftp://x/y.mp3", "http://x", "http://x/\"y\".mp3", ""}) assert(!fetch::allowed_url(bad));

  { // A file arrives whole: it is on the card under its name, byte for byte, and nothing else is left.
    Pretend web; web.data = bytes(100000, 7);
    assert(fetch::download(web, base, "/Downloaded/one.mp3", false, ROOM, received, total, cancel).empty());
    assert(slurp(base + "/Downloaded/one.mp3") == web.data && !there(base + "/Downloaded/one.mp3.part"));
    assert(received.load() == 100000 && total.load() == 100000 && web.opened == 1 && web.closed == 1);
  }
  { // It is there already: left alone unless a replacement was asked for.
    Pretend web; web.data = bytes(5000, 99);
    assert(fetch::download(web, base, "/Downloaded/one.mp3", false, ROOM, received, total, cancel) == "That file is already on the card");
    assert(slurp(base + "/Downloaded/one.mp3") == bytes(100000, 7) && web.opened == 0);
    assert(fetch::download(web, base, "/Downloaded/one.mp3", true, ROOM, received, total, cancel).empty());
    assert(slurp(base + "/Downloaded/one.mp3") == web.data);
  }
  { // The download breaks off, ends early, or brings more than announced: nothing of it stays, and what was there before stays.
    for (int kind = 0; kind < 3; kind++) {
      Pretend web; web.data = bytes(50000, 3);
      if (kind == 0) web.break_at = 20000;
      if (kind == 1) web.says = 60000;
      if (kind == 2) web.says = 40000;
      const std::string e = fetch::download(web, base, "/Downloaded/two.wav", false, ROOM, received, total, cancel);
      assert(!e.empty() && !there(base + "/Downloaded/two.wav") && !there(base + "/Downloaded/two.wav.part") && web.closed == 1);
      Pretend again; again.data = bytes(50000, 4); again.break_at = 100;
      assert(!fetch::download(again, base, "/Downloaded/one.mp3", true, ROOM, received, total, cancel).empty());
      assert(slurp(base + "/Downloaded/one.mp3") == bytes(5000, 99));   // the earlier file is untouched by a failed replacement
    }
  }
  { // No answer, no length, too large, no room, a place that is not allowed, a stop request.
    Pretend web; web.open_error = "The address did not answer";
    assert(fetch::download(web, base, "/Downloaded/three.wav", false, ROOM, received, total, cancel) == "The address did not answer" && web.closed == 1);
    Pretend empty; empty.says = 0;
    assert(fetch::download(empty, base, "/Downloaded/three.wav", false, ROOM, received, total, cancel) == "The address gave no file");
    Pretend huge; huge.says = int64_t(fetch::MAX_BYTES) + 1;
    assert(fetch::download(huge, base, "/Downloaded/three.wav", false, ROOM, received, total, cancel) == "The file is larger than a sound may be here");
    Pretend tight; tight.data = bytes(4096, 1);
    assert(fetch::download(tight, base, "/Downloaded/three.wav", false, fetch::SPARE_BYTES + 4095, received, total, cancel) == "Not enough room on the card");
    Pretend out; out.data = bytes(100, 1);
    assert(!fetch::download(out, base, "/Sleep_Sounds/three.wav", false, ROOM, received, total, cancel).empty() && out.opened == 0);
    std::atomic<bool> stop{true}; Pretend s; s.data = bytes(30000, 1);
    assert(fetch::download(s, base, "/Downloaded/three.wav", false, ROOM, received, total, stop) == "Stopped");
    assert(!there(base + "/Downloaded/three.wav") && !there(base + "/Downloaded/three.wav.part"));
  }
  { // Replacing a file: the old one steps aside and goes only when the new one is in place. If the new one cannot
    // be put there, the old one is back under its name: never are both gone.
    const std::string name = base + "/Downloaded/swap.mp3", part = name + ".part", old = name + ".old";
    const auto put = [](const std::string &p, const std::vector<uint8_t> &d) { std::ofstream f(p, std::ios::binary); f.write(reinterpret_cast<const char *>(d.data()), std::streamsize(d.size())); };
    put(name, bytes(300, 1)); put(part, bytes(400, 2));
    static int calls; calls = 0;
    const fetch::Move second_fails = [](const char *from, const char *to) { return ++calls == 2 ? -1 : ::rename(from, to); };
    assert(!fetch::put_in_place(part, name, true, second_fails));
    assert(slurp(name) == bytes(300, 1) && !there(old) && calls == 3);
    const fetch::Move first_fails = [](const char *, const char *) { return -1; };
    assert(!fetch::put_in_place(part, name, true, first_fails) && slurp(name) == bytes(300, 1));
    put(old, bytes(10, 9));   // a leftover of long ago is not in the way
    assert(fetch::put_in_place(part, name, true) && slurp(name) == bytes(400, 2) && !there(old) && !there(part));
    put(part, bytes(50, 3));
    assert(!fetch::put_in_place(part, base + "/Downloaded/none/x.mp3", false) && there(part));
    ::unlink(part.c_str());
    // Through download(): a replacement whose last step fails leaves the earlier file.
    Pretend web; web.data = bytes(700, 5);
    assert(fetch::download(web, base, "/Downloaded/swap.mp3", true, ROOM, received, total, cancel).empty() && slurp(name) == web.data && !there(old));
  }
  { // What a power cut left behind is cleared away when the card is mounted: half downloads and half uploads go,
    // a file that had stepped aside comes back when its place is empty and goes when it is taken. Nothing else.
    const std::string card = base + "/cut"; assert(mkdir(card.c_str(), 0775) == 0 && mkdir((card + "/Downloaded").c_str(), 0775) == 0 && mkdir((card + "/Recordings").c_str(), 0775) == 0);
    assert(mkdir((card + "/Downloaded/backup").c_str(), 0775) == 0);
    const auto put = [&](const std::string &p, size_t n) { std::ofstream f(card + p, std::ios::binary); f << std::string(n, 'x'); };
    put("/Downloaded/half.mp3.part", 10); put("/Downloaded/HALF2.WAV.PART", 10);
    put("/Downloaded/kept.mp3", 20);
    put("/Downloaded/lost.wav.old", 30);                                     // its new file never got its name
    put("/Downloaded/done.mp3", 40); put("/Downloaded/done.mp3.old", 50);    // the new one is in place
    put("/Downloaded/notes.txt.part", 5); put("/Downloaded/firmware.old", 5); put("/Downloaded/backup/x.mp3.part", 5);   // not ours
    put("/Recordings/My story.mp3.part", 10); put("/Recordings/My story.mp3", 20);
    fetch::recover(card);
    for (const char *gone : {"/Downloaded/half.mp3.part", "/Downloaded/HALF2.WAV.PART", "/Downloaded/lost.wav.old", "/Downloaded/done.mp3.old", "/Recordings/My story.mp3.part"})
      assert(!there(card + gone));
    for (const char *stays : {"/Downloaded/kept.mp3", "/Downloaded/lost.wav", "/Downloaded/done.mp3", "/Downloaded/notes.txt.part", "/Downloaded/firmware.old", "/Downloaded/backup/x.mp3.part", "/Recordings/My story.mp3"})
      assert(there(card + stays));
    assert(slurp(card + "/Downloaded/lost.wav").size() == 30 && slurp(card + "/Downloaded/done.mp3").size() == 40);
    fetch::recover(card + "/nothing-here");   // a card without the folders
  }
  { // A card without the folder gets it.
    const std::string bare = base + "/bare"; assert(mkdir(bare.c_str(), 0775) == 0);
    Pretend web; web.data = bytes(9000, 5);
    assert(fetch::download(web, bare, "/Downloaded/four.wav", false, ROOM, received, total, cancel).empty() && slurp(bare + "/Downloaded/four.wav") == web.data);
  }
  return 0;
}
