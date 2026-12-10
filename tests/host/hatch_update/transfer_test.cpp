// Reading the manifest and the image from a web server (esphome/components/hatch_update/transfer.h), with a
// pretend server, clock, hash and firmware slot. Driven by tests/test_hatch_update.py.
#include "transfer.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

using namespace esphome::hatch_update;

// A server that sends `body` in pieces of at most `piece` bytes; before each piece it has nothing `pauses` times.
// `stall_at`: from this many bytes on it has nothing and never ends. `fail_at`: the connection breaks there.
// `ends`: it says when it has sent everything (false: a reply cut off, which just stops).
struct Server : Stream {
  std::string body;
  size_t piece{100}, sent{0}, stall_at{SIZE_MAX}, fail_at{SIZE_MAX};
  int pauses{0}, paused{0}, reads{0};
  bool ends{true};
  size_t largest_asked{0};
  int read(uint8_t *buffer, size_t max) override {
    reads++;
    if (max > largest_asked) largest_asked = max;
    if (sent >= fail_at) return -1;
    if (sent >= stall_at || sent >= body.size()) return 0;
    if (paused < pauses) { paused++; return 0; }
    paused = 0;
    size_t n = body.size() - sent;
    if (n > piece) n = piece;
    if (n > max) n = max;
    if (stall_at != SIZE_MAX && sent + n > stall_at) n = stall_at - sent;
    std::memcpy(buffer, body.data() + sent, n);
    sent += n;
    return static_cast<int>(n);
  }
  bool complete() override { return ends && sent >= body.size() && sent < stall_at; }
};
// Time passes only while waiting.
struct Clock : Pace {
  uint32_t now{4294960000u};   // close to where the count of milliseconds starts again
  int breaths{0};
  uint32_t now_ms() override { return now; }
  void breathe() override { breaths++; }
  void wait() override { now += 10; }
};
// A pretend SHA-256: enough to tell one image from another.
struct Sum : Hasher {
  uint8_t state[32]{};
  size_t n{0};
  bool broken{false};
  bool start() override { std::memset(state, 0, sizeof(state)); n = 0; return !broken; }
  bool add(const uint8_t *data, size_t length) override {
    for (size_t i = 0; i < length; i++, n++) state[n % 32] = static_cast<uint8_t>(state[n % 32] * 31 + data[i] + n);
    return true;
  }
  bool finish(uint8_t *digest32) override { std::memcpy(digest32, state, 32); return true; }
};
static std::string digest_of(const std::string &image) {
  Sum sum;
  sum.start();
  sum.add(reinterpret_cast<const uint8_t *>(image.data()), image.size());
  static const char *hex = "0123456789abcdef";
  std::string out;
  for (const uint8_t b : sum.state) { out.push_back(hex[b >> 4]); out.push_back(hex[b & 15]); }
  return out;
}
struct Flash : Slot {
  std::string written;
  bool begun{false}, committed{false}, aborted{false}, opens{true}, commits{true};
  size_t fails_at{SIZE_MAX}, shown{0};
  bool begin(size_t) override { begun = true; return opens; }
  bool write(const uint8_t *data, size_t length) override {
    if (written.size() + length > fails_at) return false;
    written.append(reinterpret_cast<const char *>(data), length);
    return true;
  }
  bool commit() override { committed = commits; return commits; }
  void abort() override { aborted = true; }
  void progress(size_t done, size_t) override { shown = done; }
};
static std::string image_of(size_t size) {
  std::string image(size, 0);
  for (size_t i = 0; i < size; i++) image[i] = static_cast<char>(i * 7 + i / 251);
  return image;
}

int main() {
  constexpr uint32_t TIMEOUT = 5000;
  {  // ---- the manifest ----
    const std::string text = image_of(700);
    std::vector<uint8_t> out;
    const auto same = [&]() { return std::string(out.begin(), out.end()) == text; };
    {  // The server says how long it is.
      Server server; server.body = text; Clock clock;
      assert(read_bounded(server, clock, TIMEOUT, text.size(), 8192, out) && same() && clock.breaths == server.reads);
    }
    {  // IT DOES NOT (a reply sent in pieces of the server's choosing): read to its end all the same.
      Server server; server.body = text; server.piece = 33; server.pauses = 2; Clock clock;
      assert(read_bounded(server, clock, TIMEOUT, 0, 8192, out) && same());
    }
    {  // Exactly as long as allowed, either way.
      Server server; server.body = text; Clock clock;
      assert(read_bounded(server, clock, TIMEOUT, 0, text.size(), out) && same());
      Server again; again.body = text; Clock clock2;
      assert(read_bounded(again, clock2, TIMEOUT, text.size(), text.size(), out) && same());
    }
    {  // One byte longer than allowed: refused, and never more than one byte past the limit was asked for or kept.
      Server server; server.body = text; server.piece = 4096; Clock clock;
      assert(!read_bounded(server, clock, TIMEOUT, 0, text.size() - 1, out) && out.empty() && server.sent <= text.size());
      Server announced; announced.body = text; Clock clock2;
      assert(!read_bounded(announced, clock2, TIMEOUT, text.size(), text.size() - 1, out) && announced.reads == 0);
      // A reply that never ends is read no further than the limit.
      Server endless; endless.body = std::string(1 << 20, 'x'); endless.piece = 4096; Clock clock3;
      assert(!read_bounded(endless, clock3, TIMEOUT, 0, 8192, out) && out.empty() && endless.sent <= 8193 && endless.largest_asked <= 256);
    }
    {  // It stops: given up after the timeout, not before.
      Server server; server.body = text; server.stall_at = 300; Clock clock;
      const uint32_t began = clock.now;
      assert(!read_bounded(server, clock, TIMEOUT, 0, 8192, out) && out.empty() && clock.now - began >= TIMEOUT && clock.now - began < TIMEOUT + 100);
      // A slow one that keeps sending is not a stopped one.
      Server slow; slow.body = text; slow.piece = 10; slow.pauses = 400; Clock clock2;
      assert(read_bounded(slow, clock2, TIMEOUT, 0, 8192, out) && same());
    }
    {  // Shorter than it said; the connection breaking; nothing at all.
      Server cut; cut.body = text.substr(0, 400); Clock clock;
      assert(!read_bounded(cut, clock, TIMEOUT, text.size(), 8192, out) && out.empty());
      Server broken; broken.body = text; broken.fail_at = 200; Clock clock2;
      assert(!read_bounded(broken, clock2, TIMEOUT, 0, 8192, out) && out.empty());
      Server empty; Clock clock3;
      assert(!read_bounded(empty, clock3, TIMEOUT, 0, 8192, out) && out.empty());
    }
    std::printf("manifest fetch: ok\n");
  }
  {  // ---- the image ----
    const std::string image = image_of(70001);
    Statement statement;
    statement.version = "2026.12.14";
    statement.size = static_cast<uint32_t>(image.size());
    statement.sha256 = digest_of(image);
    {  // All of it, the signed one: written, then made the one to start. In that order.
      Server server; server.body = image; server.piece = 1460; server.pauses = 1; Clock clock; Sum sum; Flash flash;
      assert(receive_image(server, clock, sum, flash, TIMEOUT, image.size(), statement) == Received::OK);
      assert(flash.written == image && flash.committed && !flash.aborted && flash.shown == image.size());
    }
    {  // The same from a server that does not say how long it is.
      Server server; server.body = image; server.piece = 777; Clock clock; Sum sum; Flash flash;
      assert(receive_image(server, clock, sum, flash, TIMEOUT, 0, statement) == Received::OK && flash.written == image && flash.committed);
    }
    // In every case below the slot is NOT made the one to start, and is given up.
    const auto left_alone = [](const Flash &flash) { return !flash.committed && flash.aborted; };
    {  // ONE BIT of the image is another: all of it arrives, and the Hatch stays on the firmware it runs.
      std::string other = image;
      other[35000] ^= 1;
      Server server; server.body = other; Clock clock; Sum sum; Flash flash;
      assert(receive_image(server, clock, sum, flash, TIMEOUT, other.size(), statement) == Received::NOT_SIGNED && left_alone(flash));
    }
    {  // A short read: the reply ends before the image does (said, and not said).
      Server server; server.body = image.substr(0, 40000); Clock clock; Sum sum; Flash flash;
      assert(receive_image(server, clock, sum, flash, TIMEOUT, 0, statement) == Received::STOPPED && left_alone(flash));
      Server cut; cut.body = image.substr(0, 40000); cut.ends = false; Clock clock2; Sum sum2; Flash flash2;
      const uint32_t began = clock2.now;
      assert(receive_image(cut, clock2, sum2, flash2, TIMEOUT, image.size(), statement) == Received::STOPPED && left_alone(flash2));
      assert(clock2.now - began >= TIMEOUT);
    }
    {  // It stalls: given up after the timeout; the connection breaks: at once.
      Server server; server.body = image; server.stall_at = 50000; Clock clock; Sum sum; Flash flash;
      const uint32_t began = clock.now;
      assert(receive_image(server, clock, sum, flash, TIMEOUT, image.size(), statement) == Received::STOPPED && left_alone(flash));
      assert(clock.now - began >= TIMEOUT && clock.now - began < TIMEOUT + 100 && flash.written.size() == 50000);
      Server broken; broken.body = image; broken.fail_at = 1000; Clock clock2; Sum sum2; Flash flash2;
      assert(receive_image(broken, clock2, sum2, flash2, TIMEOUT, image.size(), statement) == Received::STOPPED && left_alone(flash2));
    }
    {  // MORE THAN THE STATEMENT'S SIZE: a server that announces another length is not read at all (the slot is not
       // even opened); one that does not say and sends more is refused although the first bytes are the image.
      Server server; server.body = image + "x"; Clock clock; Sum sum; Flash flash;
      assert(receive_image(server, clock, sum, flash, TIMEOUT, image.size() + 1, statement) == Received::WRONG_SIZE);
      assert(!flash.begun && !flash.committed && server.reads == 0);
      Server more; more.body = image + "x"; Clock clock2; Sum sum2; Flash flash2;
      assert(receive_image(more, clock2, sum2, flash2, TIMEOUT, 0, statement) == Received::WRONG_SIZE && left_alone(flash2));
      assert(flash2.written.size() == image.size());                    // never written past the size signed for
      Server less; less.body = image; Clock clock3; Sum sum3; Flash flash3;
      assert(receive_image(less, clock3, sum3, flash3, TIMEOUT, image.size() - 1, statement) == Received::WRONG_SIZE && !flash3.begun);
    }
    {  // The slot: cannot be opened, cannot be written, cannot be made the one to start.
      Server server; server.body = image; Clock clock; Sum sum; Flash flash; flash.opens = false;
      assert(receive_image(server, clock, sum, flash, TIMEOUT, image.size(), statement) == Received::NO_SLOT && !flash.committed && server.reads == 0);
      Server second; second.body = image; Clock clock2; Sum sum2; Flash flash2; flash2.fails_at = 30000;
      assert(receive_image(second, clock2, sum2, flash2, TIMEOUT, image.size(), statement) == Received::NO_SLOT && left_alone(flash2));
      Server third; third.body = image; Clock clock3; Sum sum3; Flash flash3; flash3.commits = false;
      assert(receive_image(third, clock3, sum3, flash3, TIMEOUT, image.size(), statement) == Received::NO_SLOT && left_alone(flash3));
    }
    {  // A statement that names no size, or more than a slot holds; a digest that is none; a hash that will not start.
      Statement none = statement; none.size = 0;
      Statement huge = statement; huge.size = MAX_IMAGE + 1;
      Statement undigested = statement; undigested.sha256 = "";
      Server server; server.body = image; Clock clock; Sum sum; Flash flash;
      assert(receive_image(server, clock, sum, flash, TIMEOUT, 0, none) == Received::WRONG_SIZE && !flash.begun);
      assert(receive_image(server, clock, sum, flash, TIMEOUT, 0, huge) == Received::WRONG_SIZE && !flash.begun);
      assert(receive_image(server, clock, sum, flash, TIMEOUT, image.size(), undigested) == Received::NOT_SIGNED && left_alone(flash));
      Server again; again.body = image; Clock clock2; Sum broken; broken.broken = true; Flash flash2;
      assert(receive_image(again, clock2, broken, flash2, TIMEOUT, image.size(), statement) == Received::STOPPED && left_alone(flash2));
    }
    std::printf("image: ok\n");
  }
  std::printf("transfer ok\n");
  return 0;
}
