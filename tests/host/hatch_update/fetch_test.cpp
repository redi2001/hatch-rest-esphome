// Fetching the image over a link that drops (esphome/components/hatch_update/updater.h: fetch_image, and
// transfer.h: the Content-Range reading, the decision on a reply, the reason text): tries again after pauses that
// grow, goes on from where the slot ends when the server sends ranges, reads past what is in the slot when it does
// not, never writes past the signed size, and commits only the signed image. Driven by tests/test_hatch_update.py.
#include "updater.h"
#include <cassert>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

using namespace esphome::hatch_update;

static std::string image_of(size_t size) {
  std::string image(size, 0);
  for (size_t i = 0; i < size; i++) image[i] = static_cast<char>(i * 13 + i / 97);
  return image;
}
// A pretend SHA-256: enough to tell one image from another.
struct Sum : Hasher {
  uint8_t state[32]{};
  size_t n{0};
  int starts{0};
  bool start() override { std::memset(state, 0, sizeof(state)); n = 0; starts++; return true; }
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
  size_t size{0};
  int begins{0};
  bool committed{false}, aborted{false}, past_end{false};
  bool begin(size_t s) override { size = s; begins++; return true; }
  bool write(const uint8_t *data, size_t length) override {
    if (written.size() + length > size) past_end = true;
    written.append(reinterpret_cast<const char *>(data), length);
    return true;
  }
  bool commit() override { committed = true; return true; }
  void abort() override { aborted = true; }
};
struct Clock : Pace {
  uint32_t now{4294900000u};   // close to where the count of milliseconds starts again
  bool stop{false};
  uint32_t now_ms() override { return now; }
  void breathe() override {}
  void wait() override { now += 10; }
  bool cancelled() override { return stop; }
};

// One request's answer. `cut_at`: the connection breaks when the reply gets to this byte of the image; `stall_at`:
// there nothing more comes, and the reply never ends (a link that went quiet).
struct Plan {
  bool answers{true};
  int status{0};                 // 0: what the server does (200, or 206 for a range when it does ranges)
  size_t cut_at{SIZE_MAX}, stall_at{SIZE_MAX};
  std::string range_header;      // instead of the correct one
};
static Plan cut(size_t at) { Plan p; p.cut_at = at; return p; }
static Plan quiet_at(size_t at) { Plan p; p.stall_at = at; return p; }
static Plan status(int code) { Plan p; p.status = code; return p; }
static Plan no_answer() { Plan p; p.answers = false; return p; }
static Plan range(const char *header) { Plan p; p.range_header = header; return p; }
struct Server : Web {
  std::string image;
  bool ranges{true};
  std::vector<Plan> plans;       // one per request, in order; after them every request is answered in full
  std::vector<size_t> asked_from;
  const char *why{"no answer: name not found (DNS)"};
  struct Answer : Reply {
    const std::string &image;
    size_t pos, end;
    bool stalls;
    int code;
    std::string range;
    size_t length;
    Answer(const std::string &img, size_t from, size_t stop, bool quiet, int status, std::string content_range)
        : image(img), pos(from), end(stop), stalls(quiet), code(status), range(std::move(content_range)), length(img.size() - from) {}
    int read(uint8_t *buffer, size_t max) override {
      if (pos >= image.size()) return 0;
      if (pos >= end) return stalls ? 0 : -1;
      const size_t n = std::min<size_t>({max, 700, image.size() - pos, end - pos});
      std::memcpy(buffer, image.data() + pos, n);
      pos += n;
      return static_cast<int>(n);
    }
    bool complete() override { return pos >= image.size(); }
    int status() override { return code; }
    size_t announced() override { return length; }
    std::string content_range() override { return range; }
  };
  std::unique_ptr<Reply> answer(size_t from) {
    const size_t n = asked_from.size();
    asked_from.push_back(from);
    const Plan plan = n < plans.size() ? plans[n] : Plan{};
    if (!plan.answers) return nullptr;
    const bool partial = from != 0 && ranges;
    const int status = plan.status != 0 ? plan.status : partial ? 206 : 200;
    const size_t start = partial ? from : 0;
    std::string range = partial ? "bytes " + std::to_string(from) + "-" + std::to_string(image.size() - 1) + "/" + std::to_string(image.size()) : "";
    if (!plan.range_header.empty()) range = plan.range_header;
    const bool quiet = plan.stall_at != SIZE_MAX;
    return std::make_unique<Answer>(image, start, quiet ? plan.stall_at : plan.cut_at, quiet, status, range);
  }
  std::unique_ptr<Reply> get(const std::string &) override { return answer(0); }
  std::unique_ptr<Reply> get_from(const std::string &, size_t from) override { return answer(from); }
  const char *no_answer() override { return why; }
};

static Statement statement_for(const std::string &image) {
  Statement s;
  s.version = "2026.12.31";
  s.size = static_cast<uint32_t>(image.size());
  s.sha256 = digest_of(image);
  return s;
}
static constexpr uint32_t QUIET = 30000;
static const char *const URL = "https://updates.example/hatch-rest-2026.12.31.ota.bin";

int main() {
  {  // ---- Content-Range ----
    ContentRange r;
    assert(parse_content_range("bytes 100-1999/2000", r) && r.first == 100 && r.last == 1999 && r.total == 2000);
    assert(parse_content_range("bytes 0-0/1", r) && r.first == 0 && r.last == 0 && r.total == 1);
    assert(parse_content_range("bytes 5-9/*", r) && r.total == 0);
    assert(parse_content_range(" bytes  5-9/10 ", r));
    for (const char *bad : {"", "bytes", "bytes 5-9", "bytes 9-5/10", "bytes 5-10/10", "bytes */10", "items 0-1/2", "bytes 1-2/0",
                            "bytes 1-2/3x", "bytes -1-2/3", "bytes 99999999999999999999999-1/2"})
      assert(!parse_content_range(bad, r));
    std::printf("content range: ok\n");
  }
  {  // ---- what a reply is good for ----
    size_t skip = 99;
    assert(judge_reply(200, "", 2000, 0, 2000, skip) == ReplyUse::USE && skip == 0);
    assert(judge_reply(200, "", 0, 0, 2000, skip) == ReplyUse::USE && skip == 0);        // in pieces
    assert(judge_reply(200, "", 1999, 0, 2000, skip) == ReplyUse::WRONG_SIZE);           // another image
    // Asked for the rest, sent the rest.
    assert(judge_reply(206, "bytes 700-1999/2000", 1300, 700, 2000, skip) == ReplyUse::USE && skip == 0);
    assert(judge_reply(206, "bytes 700-1999/*", 0, 700, 2000, skip) == ReplyUse::USE);
    // Asked for the rest, sent all of it again: what is in the slot is read past.
    assert(judge_reply(200, "", 2000, 700, 2000, skip) == ReplyUse::USE && skip == 700);
    // Another part, another length, another image, a range not asked for, another status.
    assert(judge_reply(206, "bytes 600-1999/2000", 1400, 700, 2000, skip) == ReplyUse::BAD_RANGE);
    assert(judge_reply(206, "bytes 700-1500/2000", 801, 700, 2000, skip) == ReplyUse::BAD_RANGE);
    assert(judge_reply(206, "bytes 700-1999/2000", 1000, 700, 2000, skip) == ReplyUse::BAD_RANGE);
    assert(judge_reply(206, "", 1300, 700, 2000, skip) == ReplyUse::BAD_RANGE);
    assert(judge_reply(206, "bytes 700-2099/2100", 1400, 700, 2000, skip) == ReplyUse::WRONG_SIZE);
    assert(judge_reply(206, "bytes 0-1999/2000", 2000, 0, 2000, skip) == ReplyUse::BAD_STATUS);
    // All of it asked for again (the server sent another part before): read past what is in the slot; a part not
    // asked for is no answer to that.
    assert(judge_reply(200, "", 2000, 700, 2000, skip, false) == ReplyUse::USE && skip == 700);
    assert(judge_reply(206, "bytes 700-1999/2000", 1300, 700, 2000, skip, false) == ReplyUse::BAD_STATUS);
    for (int status : {404, 416, 500, 503, 302})
      assert(judge_reply(status, "", 0, 700, 2000, skip) == ReplyUse::BAD_STATUS);
    std::printf("reply decision: ok\n");
  }
  {  // ---- the pauses between tries, and the words for what went wrong ----
    assert(FetchTries::pause_ms(1) == 2000 && FetchTries::pause_ms(2) == 5000 && FetchTries::pause_ms(3) == 10000 &&
           FetchTries::pause_ms(4) == 20000 && FetchTries::pause_ms(5) == 30000 && FetchTries::pause_ms(9) == 30000);
    Failure f;
    assert(failure_text(f).empty());
    f.what = Failed::STATUS; f.code = 404;
    assert(failure_text(f) == "HTTP 404");
    f = Failure{}; f.what = Failed::STALLED; f.at = 812 * 1024 + 5; f.of = 1934 * 1024; f.quiet_s = 30;
    assert(failure_text(f) == "stopped at 812 of 1934 KB, 30 s quiet");
    f.what = Failed::CLOSED;
    assert(failure_text(f) == "closed at 812 of 1934 KB");
    f.what = Failed::READ_ERROR; f.code = -28673;
    assert(failure_text(f) == "read error -28673 at 812 of 1934 KB");
    f = Failure{}; f.what = Failed::NO_ANSWER; f.text = "no answer: connect or TLS failed";
    assert(failure_text(f) == "no answer: connect or TLS failed");
    f = Failure{}; f.what = Failed::NO_ANSWER;
    assert(failure_text(f) == "no answer");
    f = Failure{}; f.what = Failed::SIZE; f.code = 1999; f.of = 2000;
    assert(failure_text(f) == "size 1999, signed 2000");
    f = Failure{}; f.what = Failed::DIGEST;
    assert(failure_text(f) == "not the signed image (SHA-256)");
    // Each fits a line of "Recent" (55 characters) after the word put before it: "Not fetched: " for a download
    // that failed, "Download did not match: " for one that brought another image.
    f = Failure{}; f.what = Failed::READ_ERROR; f.code = -2147483647; f.at = 2900 * 1024; f.of = 2900 * 1024;
    assert(failure_text(f).size() + 13 <= 55);
    f.what = Failed::STALLED; f.quiet_s = 999;
    assert(failure_text(f).size() + 13 <= 55);
    f = Failure{}; f.what = Failed::SIZE; f.code = 2147483647; f.of = 3000000;
    assert(failure_text(f).size() + 24 <= 55);
    f = Failure{}; f.what = Failed::LONGER; f.of = 3000000;
    assert(failure_text(f).size() + 24 <= 55);
    std::printf("reasons: ok\n");
  }
  const std::string image = image_of(100000);
  const Statement statement = statement_for(image);
  const auto run = [&](Server &server, Clock &clock, Flash &flash, Failure &why, uint8_t *tries = nullptr) {
    Sum sum;
    server.image = image;
    return fetch_image(server, clock, sum, flash, QUIET, URL, statement, why, tries);
  };
  {  // ---- a link that drops ----
    {  // All at once: one request, committed.
      Server server; Clock clock; Flash flash; Failure why; uint8_t tries = 0;
      assert(run(server, clock, flash, why, &tries) == Received::OK && flash.committed && flash.written == image && tries == 1);
      assert(why.what == Failed::NONE && server.asked_from == std::vector<size_t>{0});
    }
    {  // Broken three times on the way: each try goes on from where the slot ends, with a range, and nothing is
       // fetched twice or written past the end. A try that brought something does not count towards giving up.
      Server server; Clock clock; Flash flash; Failure why;
      server.plans = {cut(21000), cut(50000), cut(50001), cut(99999)};
      const uint32_t began = clock.now;
      assert(run(server, clock, flash, why) == Received::OK && flash.committed && flash.written == image && !flash.past_end);
      assert((server.asked_from == std::vector<size_t>{0, 21000, 50000, 50001, 99999}) && flash.begins == 1);
      assert(clock.now - began == 4 * 2000);   // each pause the first after a try that brought something
    }
    {  // A server that does not do ranges sends all of it again: the part in the slot is read past, not written twice.
      Server server; server.ranges = false; Clock clock; Flash flash; Failure why;
      server.plans = {cut(30000), cut(60000)};
      assert(run(server, clock, flash, why) == Received::OK && flash.written == image && !flash.past_end);
      assert((server.asked_from == std::vector<size_t>{0, 30000, 60000}));   // asked from there; answered in full
    }
    {  // One that answers a range with another part: all of it is asked for from then on, and read past.
      Server server; Clock clock; Flash flash; Failure why;
      server.plans = {cut(30000), range("bytes 0-99999/100000")};
      assert(run(server, clock, flash, why) == Received::OK && flash.written == image && !flash.past_end);
      assert(server.asked_from.size() == 3 && server.asked_from[2] == 0);
    }
    {  // No answer twice (a moment after a release, a weak link), then the image.
      Server server; Clock clock; Flash flash; Failure why;
      server.plans = {no_answer(), no_answer()};
      const uint32_t began = clock.now;
      assert(run(server, clock, flash, why) == Received::OK && flash.committed);
      assert(clock.now - began == 2000 + 5000);
    }
    {  // The image not there yet (HTTP 404) at first: asked again, then found. Nothing was written before.
      Server server; Clock clock; Flash flash; Failure why;
      server.plans = {status(404), status(404), status(404)};
      assert(run(server, clock, flash, why) == Received::OK && flash.committed && flash.begins == 1);
    }
  }
  {  // ---- given up, and why ----
    {  // Never there: five tries, the slot never opened, "HTTP 404".
      Server server; Clock clock; Flash flash; Failure why; uint8_t tries = 0;
      server.plans = std::vector<Plan>(10, status(404));
      const uint32_t began = clock.now;
      assert(run(server, clock, flash, why, &tries) == Received::STOPPED && flash.begins == 0 && !flash.committed);
      assert(tries == FetchTries::FRUITLESS_MAX && why.what == Failed::STATUS && failure_text(why) == "HTTP 404");
      assert(clock.now - began == 2000 + 5000 + 10000 + 20000);
    }
    {  // No answer at all: the network's own words.
      Server server; Clock clock; Flash flash; Failure why;
      server.plans = std::vector<Plan>(10, no_answer());
      assert(run(server, clock, flash, why) == Received::STOPPED && failure_text(why) == "no answer: name not found (DNS)");
    }
    {  // Quiet at the same place every time: given up after five tries that brought nothing, with where and how long.
      Server server; Clock clock; Flash flash; Failure why;
      server.plans = std::vector<Plan>(10, quiet_at(40000));
      assert(run(server, clock, flash, why) == Received::STOPPED && !flash.committed && flash.aborted);
      assert(why.what == Failed::STALLED && why.at == 40000 && why.of == 100000 && why.quiet_s == QUIET / 1000);
      assert(flash.written == image.substr(0, 40000));
      assert(failure_text(why) == "stopped at 39 of 97 KB, 30 s quiet");
    }
    {  // The connection closed at the same place every time.
      Server server; Clock clock; Flash flash; Failure why;
      server.plans = std::vector<Plan>(10, cut(70000));
      assert(run(server, clock, flash, why) == Received::STOPPED && why.what == Failed::CLOSED && why.at == 70000);
    }
    {  // A link that brings a little each time is followed, up to a limit of requests for one install.
      Server server; Clock clock; Flash flash; Failure why; uint8_t tries = 0;
      std::vector<Plan> plans;
      for (size_t at = 1000; at < 100000; at += 1000) plans.push_back(cut(at));
      server.plans = plans;
      assert(run(server, clock, flash, why, &tries) == Received::STOPPED && tries == FetchTries::ALL_MAX && flash.aborted);
      assert(flash.written.size() == FetchTries::ALL_MAX * 1000u && why.what == Failed::CLOSED);
    }
    {  // Stopped by whoever started it (another update began): no more tries.
      Server server; Clock clock; Flash flash; Failure why; uint8_t tries = 0;
      server.plans = std::vector<Plan>(10, status(503));
      clock.stop = true;
      assert(run(server, clock, flash, why, &tries) == Received::STOPPED && tries == 0);
    }
  }
  {  // ---- never anything but the signed image ----
    {  // A resumed part from another image (the release changed between two tries): all of it came, it is not the
       // signed one, the slot is aborted.
      Server server; Clock clock; Flash flash; Failure why;
      server.plans = {cut(50000)};
      Sum sum;
      server.image = image;
      struct Swap : Web {
        Server &inner;
        std::string other;
        explicit Swap(Server &s) : inner(s) {}
        std::unique_ptr<Reply> get(const std::string &u) override { return inner.get(u); }
        std::unique_ptr<Reply> get_from(const std::string &u, size_t from) override {
          inner.image = other;
          return inner.get_from(u, from);
        }
      } swap(server);
      swap.other = image;
      swap.other[77777] ^= 1;
      assert(fetch_image(swap, clock, sum, flash, QUIET, URL, statement, why) == Received::NOT_SIGNED && !flash.committed && flash.aborted);
      assert(why.what == Failed::DIGEST);
    }
    {  // Another length announced for the whole image (the release before, at the same name): not asked again.
      Server server; Clock clock; Flash flash; Failure why; uint8_t tries = 0;
      Sum sum;
      server.image = image.substr(0, 99000);
      assert(fetch_image(server, clock, sum, flash, QUIET, URL, statement, why, &tries) == Received::WRONG_SIZE && tries == 1);
      assert(why.what == Failed::SIZE && why.code == 99000 && failure_text(why) == "size 99000, signed 100000");
    }
    {  // A range whose total is another image's: the same.
      Server server; Clock clock; Flash flash; Failure why;
      server.plans = {cut(50000), range("bytes 50000-100000/100001")};
      assert(run(server, clock, flash, why) == Received::WRONG_SIZE && flash.aborted && !flash.committed);
    }
  }
  std::printf("fetch: ok\n");
  return 0;
}
