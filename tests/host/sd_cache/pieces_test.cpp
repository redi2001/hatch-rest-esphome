// A recording in pieces (recording_pieces.h): base64 with a bound, the checksum, and a transfer from its first
// piece to the file in place through the very upload the page uses (recordings.h), against a folder on this
// computer. The writer here writes at once, or holds a piece back when a test says the card is busy.
#include "recording_pieces.h"
#include "recordings.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <vector>
using namespace esphome::sd_cache;
using namespace esphome::sd_cache::recordings::pieces;
using recordings::Upload;

static std::vector<uint8_t> sound(size_t n, uint8_t seed, bool wav = false) {
  std::vector<uint8_t> v(n);
  for (size_t i = 0; i < n; i++) v[i] = uint8_t(seed + i * 31 + (i >> 8));
  if (wav) { std::memcpy(v.data(), "RIFF", 4); std::memcpy(v.data() + 8, "WAVE", 4); }
  else { v[0] = 'I'; v[1] = 'D'; v[2] = '3'; }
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
static std::string b64(const uint8_t *data, size_t size) {
  static const char *const A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  for (size_t i = 0; i < size; i += 3) {
    const uint32_t n = uint32_t(data[i]) << 16 | (i + 1 < size ? uint32_t(data[i + 1]) << 8 : 0) | (i + 2 < size ? data[i + 2] : 0);
    out += A[n >> 18]; out += A[(n >> 12) & 63];
    out += i + 1 < size ? A[(n >> 6) & 63] : '=';
    out += i + 2 < size ? A[n & 63] : '=';
  }
  return out;
}

// The card's side: the page's own Upload behind the Writer.
struct CardWriter final : Writer {
  Upload &up;
  std::vector<uint8_t> buffer = std::vector<uint8_t>(PIECE_BYTES);
  size_t held{0};
  bool slow{false};
  std::string error;
  explicit CardWriter(Upload &u) : up(u) {}
  bool busy() const override { return this->held != 0; }
  std::string failed() const override { return this->error; }
  uint8_t *room() override { return this->buffer.data(); }
  void write(size_t size) override { this->held = size; if (!this->slow) this->drain(); }
  void drain() { if (this->held != 0) this->error = this->up.write(this->buffer.data(), this->held); this->held = 0; }
};
// Sends the file from `from`, a piece at a time, as the app does: always from where the Hatch says it is.
static Answer send(Transfer &t, CardWriter &w, uint32_t id, const std::vector<uint8_t> &data, size_t piece = PIECE_BYTES, size_t upto = SIZE_MAX) {
  Answer a;
  a.next = t.next();
  while (a.next < data.size() && a.next < upto) {
    const size_t n = std::min(piece, data.size() - a.next);
    const std::string text = b64(data.data() + a.next, n);
    a = t.piece(w, id, a.next, text.data(), text.size(), 0);
    if (!a.error.empty()) break;
  }
  return a;
}

int main(int argc, char **argv) {
  assert(argc == 2);
  const std::string base = argv[1], folder = base + "/Recordings";
  const uint64_t ROOM = 1ull << 30;

  // ---- base64, bounded ----
  {
    uint8_t out[16];
    size_t n = 99;
    assert(base64_decode("", 0, out, sizeof(out), n) && n == 0);
    assert(base64_decode(nullptr, 0, out, sizeof(out), n) && n == 0);
    assert(base64_decode("TWFu", 4, out, sizeof(out), n) && n == 3 && std::memcmp(out, "Man", 3) == 0);
    assert(base64_decode("TWE=", 4, out, sizeof(out), n) && n == 2 && std::memcmp(out, "Ma", 2) == 0);
    assert(base64_decode("TQ==", 4, out, sizeof(out), n) && n == 1 && out[0] == 'M');
    assert(base64_decode("+/+/", 4, out, sizeof(out), n) && n == 3 && out[0] == 0xfb && out[1] == 0xff && out[2] == 0xbf);
    // Not base64: a length that is no multiple of four, padding anywhere but the end, three of it, other letters,
    // a line end, the other alphabet, and bits that belong to no byte.
    for (const char *bad : {"TWF", "TWFuT", "T=Fu", "=WFu", "TW=u", "T===", "====", "TWFu\n", "TW-_", "TW F", "TWF=", "TR==", "TWFuTW=u", "TQ==TWFu"})
      assert(!base64_decode(bad, std::strlen(bad), out, sizeof(out), n));
    // Never past the room it was given: one byte too many is refused, and nothing beyond the room is touched.
    std::vector<uint8_t> all(256);
    for (size_t i = 0; i < all.size(); i++) all[i] = uint8_t(i);
    for (size_t len = 1; len <= 40; len++) {
      const std::string text = b64(all.data(), len);
      std::vector<uint8_t> room(len + 8, 0xEE);
      assert(base64_decode(text.data(), text.size(), room.data(), len, n) && n == len && std::memcmp(room.data(), all.data(), len) == 0);
      for (size_t i = len; i < room.size(); i++) assert(room[i] == 0xEE);
      std::vector<uint8_t> tight(len + 8, 0xEE);
      assert(!base64_decode(text.data(), text.size(), tight.data(), len - 1, n));
      for (size_t i = len - 1; i < tight.size(); i++) assert(tight[i] == 0xEE);
    }
    // The largest piece is exactly PIECE_TEXT letters and fills the buffer; four letters more do not fit.
    const auto big = sound(PIECE_BYTES + 3, 5);
    std::vector<uint8_t> room(PIECE_BYTES);
    std::string text = b64(big.data(), PIECE_BYTES);
    assert(text.size() == PIECE_TEXT && PIECE_TEXT == 8192);
    assert(base64_decode(text.data(), text.size(), room.data(), room.size(), n) && n == PIECE_BYTES && std::memcmp(room.data(), big.data(), n) == 0);
    text = b64(big.data(), PIECE_BYTES + 3);
    assert(!base64_decode(text.data(), text.size(), room.data(), room.size(), n));
  }

  // ---- the checksum ----
  {
    assert(crc32(0, reinterpret_cast<const uint8_t *>("123456789"), 9) == 0xCBF43926u);
    assert(crc32(0, nullptr, 0) == 0);
    const auto data = sound(20000, 3);
    uint32_t run = 0;
    for (size_t at = 0; at < data.size(); at += 777) run = crc32(run, data.data() + at, std::min<size_t>(777, data.size() - at));
    assert(run == crc32(0, data.data(), data.size()));
    bool given = true;
    uint32_t crc = 1;
    assert(read_crc("", given, crc) && !given);
    assert(read_crc("cbf43926", given, crc) && given && crc == 0xCBF43926u);
    assert(read_crc("CBF43926", given, crc) && given && crc == 0xCBF43926u);
    assert(read_crc("00000000", given, crc) && given && crc == 0);
    for (const char *bad : {"cbf4392", "cbf439260", "cbf4392g", "0xcbf439", " bf43926", "-1"}) assert(!read_crc(bad, given, crc) && !given);
  }

  // ---- a transfer, whole: the pieces in order, then the file under its name ----
  {
    Upload up;
    CardWriter w(up);
    Transfer t;
    const auto data = sound(50000, 1);
    assert(!t.active());
    assert(up.begin(base, "Story.mp3", data.size(), ROOM).empty());
    t.open(7, data.size(), true, crc32(0, data.data(), data.size()), 0);
    assert(t.active() && t.id() == 7 && t.next() == 0);
    const Answer sent = send(t, w, 7, data);
    assert(sent.error.empty() && sent.next == data.size() && !sent.wait);
    // Until the end nothing but the part-file is there, and nothing lists that.
    assert(!there(folder + "/Story.mp3") && there(folder + "/Story.mp3.part"));
    const Answer end = t.finish(w, 7, 0);
    assert(end.error.empty() && !end.wait && end.next == data.size() && t.active());
    assert(up.finish().empty());
    t.close();
    assert(slurp(folder + "/Story.mp3") == data && files_in(folder) == 1 && !t.active());
    // The same name again gets the next free one, as on the page (the card says which).
    assert(up.begin(base, "Story.mp3", data.size(), ROOM).empty() && up.path() == "/Recordings/Story 2.mp3");
    up.abort();
  }

  // ---- asked again: a piece sent twice, one from the wrong place, one whose answer was lost ----
  {
    Upload up;
    CardWriter w(up);
    Transfer t;
    const auto data = sound(20000, 2, true);
    assert(up.begin(base, "Twice.wav", data.size(), ROOM).empty());
    t.open(9, data.size(), true, crc32(0, data.data(), data.size()), 0);
    const std::string first = b64(data.data(), 6000), second = b64(data.data() + 6000, 6000);
    assert(t.piece(w, 9, 0, first.data(), first.size(), 0).next == 6000);
    // The same piece once more (its answer never arrived): nothing is taken, and the answer says where to go on.
    Answer a = t.piece(w, 9, 0, first.data(), first.size(), 0);
    assert(a.error.empty() && a.next == 6000 && !a.wait);
    // One from further on: nothing either.
    a = t.piece(w, 9, 12000, second.data(), second.size(), 0);
    assert(a.error.empty() && a.next == 6000);
    // An empty one only asks.
    a = t.piece(w, 9, 6000, nullptr, 0, 0);
    assert(a.error.empty() && a.next == 6000);
    // Someone else's number changes nothing of this transfer.
    a = t.piece(w, 8, 6000, second.data(), second.size(), 0);
    assert(a.error == OTHER && t.active() && t.next() == 6000);
    assert(t.finish(w, 8, 0).error == OTHER && t.active());
    assert(send(t, w, 9, data, 6000).next == data.size());
    assert(t.finish(w, 9, 0).error.empty() && up.finish().empty());
    assert(slurp(folder + "/Twice.wav") == data);
  }

  // ---- the card is still writing: nothing is taken, and the same piece goes in afterwards ----
  {
    Upload up;
    CardWriter w(up);
    Transfer t;
    const auto data = sound(15000, 4);
    assert(up.begin(base, "Slow.mp3", data.size(), ROOM).empty());
    t.open(3, data.size(), false, 0, 0);
    w.slow = true;
    const std::string first = b64(data.data(), PIECE_BYTES), second = b64(data.data() + PIECE_BYTES, PIECE_BYTES);
    assert(t.piece(w, 3, 0, first.data(), first.size(), 0).next == PIECE_BYTES);
    Answer a = t.piece(w, 3, PIECE_BYTES, second.data(), second.size(), 0);
    assert(a.wait && a.error.empty() && a.next == PIECE_BYTES);
    assert(std::memcmp(w.buffer.data(), data.data(), PIECE_BYTES) == 0);   // the piece being written was not written over
    a = t.finish(w, 3, 0);
    assert(a.wait && a.error.empty() && t.active());
    w.drain();
    a = t.piece(w, 3, PIECE_BYTES, second.data(), second.size(), 0);
    assert(!a.wait && a.next == 2 * PIECE_BYTES);
    w.drain();
    w.slow = false;
    assert(send(t, w, 3, data).next == data.size());
    assert(t.finish(w, 3, 0).error.empty() && up.finish().empty());   // no checksum was given: none is compared
    assert(slurp(folder + "/Slow.mp3") == data);
  }

  // ---- what ends a transfer; each leaves nothing behind once the upload is given up ----
  const int kept = files_in(folder);
  const auto begin = [&](Upload &up, Transfer &t, const std::vector<uint8_t> &data, const char *name, uint32_t crc) {
    assert(up.begin(base, name, data.size(), ROOM).empty());
    t.open(5, data.size(), true, crc, 0);
  };
  {
    // The checksum is another one.
    Upload up; CardWriter w(up); Transfer t;
    const auto data = sound(9000, 6);
    begin(up, t, data, "Sum.mp3", crc32(0, data.data(), data.size()) ^ 1u);
    assert(send(t, w, 5, data).next == data.size());
    const Answer a = t.finish(w, 5, 0);
    assert(a.error == "The file did not arrive whole" && !t.active());
    up.abort();
    assert(files_in(folder) == kept);
    assert(t.piece(w, 5, 0, "TWFu", 4, 0).error == NONE && t.finish(w, 5, 0).error == NONE);
  }
  {
    // Finished before all of it came.
    Upload up; CardWriter w(up); Transfer t;
    const auto data = sound(9000, 7);
    begin(up, t, data, "Short.mp3", crc32(0, data.data(), data.size()));
    assert(send(t, w, 5, data, 3000, 6000).next == 6000);
    assert(t.finish(w, 5, 0).error == "The upload ended early" && !t.active());
    up.abort();
    assert(files_in(folder) == kept);
  }
  {
    // More than was said, text that is not base64, a piece larger than one may be.
    for (int kind = 0; kind < 3; kind++) {
      Upload up; CardWriter w(up); Transfer t;
      const auto data = sound(9000, 8), more = sound(PIECE_BYTES + 3, 9);
      begin(up, t, data, "Bad.mp3", 0);
      assert(send(t, w, 5, data, 3000, 6000).next == 6000);
      const std::string over = b64(more.data(), 3003), large = b64(more.data(), PIECE_BYTES + 3), junk = "TWFu!!!!";
      const std::string &text = kind == 0 ? over : kind == 1 ? junk : large;
      const Answer a = t.piece(w, 5, 6000, text.data(), text.size(), 0);
      assert(a.error == (kind == 0 ? "More arrived than the file was said to hold" : kind == 1 ? "That piece could not be read" : "That piece is too large"));
      assert(!t.active() && a.next == 6000);
      up.abort();
      assert(files_in(folder) == kept);
    }
  }
  {
    // Not a sound by what is in it, whatever it is called: the upload's own rule, told with the next call.
    Upload up; CardWriter w(up); Transfer t;
    auto data = sound(20000, 10);
    data[0] = 0;
    begin(up, t, data, "Memo.mp3", crc32(0, data.data(), data.size()));
    const Answer a = send(t, w, 5, data);
    assert(a.error == recordings::FORMATS && !t.active() && !up.active());
    assert(files_in(folder) == kept);
  }
  {
    // The card took no more.
    Upload up; CardWriter w(up); Transfer t;
    const auto data = sound(20000, 11);
    begin(up, t, data, "Card.mp3", 0);
    assert(send(t, w, 5, data, 3000, 6000).next == 6000);
    w.error = "The card stopped taking the file";
    assert(t.finish(w, 5, 0).error == "The card stopped taking the file" && !t.active());
    up.abort();
    assert(files_in(folder) == kept);
  }

  // ---- left alone: given up after QUIET_MS without a call, and any call of its own keeps it ----
  {
    Upload up; CardWriter w(up); Transfer t;
    const auto data = sound(9000, 12);
    assert(!t.quiet(1u << 30));   // none is under way
    assert(up.begin(base, "Quiet.mp3", data.size(), ROOM).empty());
    const uint32_t start = 0xFFFFF000u;   // the clock wraps on the way
    t.open(5, data.size(), false, 0, start);
    assert(!t.quiet(start) && !t.quiet(start + QUIET_MS) && t.quiet(start + QUIET_MS + 1));
    const std::string text = b64(data.data(), 3000);
    assert(t.piece(w, 5, 0, text.data(), text.size(), start + 60000).next == 3000);
    assert(!t.quiet(start + QUIET_MS + 1) && t.quiet(start + 60000 + QUIET_MS + 1));
    assert(t.piece(w, 4, 0, text.data(), text.size(), start + 100000).error == OTHER);   // someone else's call does not
    assert(t.quiet(start + 60000 + QUIET_MS + 1));
    // Given up: the part-file goes, and a power cut's leftover is swept by the next begin.
    up.abort();
    t.close();
    assert(files_in(folder) == kept && !t.quiet(start + 10 * QUIET_MS));
    { std::ofstream f(folder + "/Cut.mp3.part"); f << "half"; }
    assert(up.begin(base, "After.mp3", data.size(), ROOM).empty() && !there(folder + "/Cut.mp3.part"));
    up.abort();
    assert(files_in(folder) == kept);
  }
  return 0;
}
