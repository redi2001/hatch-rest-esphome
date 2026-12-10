#pragma once
// Reading what a web server sends: the manifest into memory, the image into the spare slot. The network, the flash
// and the hash are behind three small interfaces, so that everything that can go wrong on the way (a reply that
// stops, one that never ends, one that is longer than it may be, an image that is not the signed one) is tried on a
// host with pretend ones (tests/host/hatch_update/transfer_test.cpp). hatch_update.cpp has the real ones.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>
#include "signed_manifest.h"

namespace esphome::hatch_update {

// A reply's body as it arrives.
struct Stream {
  virtual ~Stream() = default;
  // Up to `max` bytes into `buffer`: how many came, 0 for none right now, below 0 when the connection failed.
  virtual int read(uint8_t *buffer, size_t max) = 0;
  // The server has sent all there is.
  virtual bool complete() = 0;
};
// Time, and what a long loop owes the rest of the Hatch.
struct Pace {
  virtual ~Pace() = default;
  virtual uint32_t now_ms() = 0;
  virtual void breathe() = 0;   // after every read
  virtual void wait() = 0;      // nothing came: a moment before the next try
  virtual bool cancelled() { return false; }   // whoever started the download wants it to stop
};
// A pause of `ms` between two tries, in the waits of `pace`; cut short when the download is to stop.
inline void rest(Pace &pace, uint32_t ms) {
  const uint32_t from = pace.now_ms();
  while (pace.now_ms() - from < ms && !pace.cancelled()) pace.wait();
}
struct Hasher {
  virtual ~Hasher() = default;
  virtual bool start() = 0;
  virtual bool add(const uint8_t *data, size_t length) = 0;
  virtual bool finish(uint8_t *digest32) = 0;
};
// Where an image goes. commit() is what makes it the firmware to start; nothing before it does.
struct Slot {
  virtual ~Slot() = default;
  virtual bool begin(size_t size) = 0;
  virtual bool write(const uint8_t *data, size_t length) = 0;
  virtual bool commit() = 0;
  virtual void abort() = 0;
  virtual void progress(size_t, size_t) {}
};

// A whole small reply into `out`, whether the server said how long it is (`announced`) or sends it in pieces of its
// own choosing (`announced` 0). Never more than `max` bytes are kept or read; a longer reply is refused, as is one
// that stops for `timeout_ms`, ends before the length it announced, or is empty.
inline bool read_bounded(Stream &stream, Pace &pace, uint32_t timeout_ms, size_t announced, size_t max, std::vector<uint8_t> &out) {
  out.clear();
  if (announced > max) return false;
  uint8_t buffer[256];
  uint32_t last_data = pace.now_ms();
  while (true) {
    // One byte past the limit is asked for, to tell "exactly as long as allowed" from "longer".
    const size_t room = max + 1 - out.size();
    const int got = stream.read(buffer, room < sizeof(buffer) ? room : sizeof(buffer));
    pace.breathe();
    if (got < 0 || static_cast<size_t>(got) > sizeof(buffer)) { out.clear(); return false; }
    if (got == 0) {
      if (stream.complete()) break;
      if (pace.now_ms() - last_data >= timeout_ms) { out.clear(); return false; }
      pace.wait();
      continue;
    }
    last_data = pace.now_ms();
    out.insert(out.end(), buffer, buffer + got);
    if (out.size() > max) { out.clear(); return false; }
    if (announced != 0 && out.size() >= announced) break;
  }
  if (out.empty() || (announced != 0 && out.size() != announced)) { out.clear(); return false; }
  return true;
}

enum class Received : uint8_t {
  OK,           // all of it is in the slot, it is the signed image, and the slot is the one to start from
  WRONG_SIZE,   // the server announces another length than the statement's, or sends more
  NO_SLOT,      // the spare slot could not be opened, written or made the one to start
  STOPPED,      // the download failed, stalled or ended early
  NOT_SIGNED,   // what arrived is not the image the statement names
};

// Why a download did not bring the image, kept so that the log, the page and "Recent" can say it.
enum class Failed : uint8_t {
  NONE,
  NO_ANSWER,    // no reply at all: no network, no name, no connection, or no secure connection (`text` says which)
  STATUS,       // the server answered with another status than the one asked for (`code`)
  RANGE,        // asked for the rest of the image, the server answered with another part of it
  STALLED,      // nothing came for `quiet_s` seconds
  CLOSED,       // the connection was closed before the end
  READ_ERROR,   // reading failed (`code`: what the network layer said)
  LONGER,       // more came than the signed size
  SIZE,         // the server announced another length (`code`: the bytes it announced)
  DIGEST,       // all of it came and it is not the signed image
  SLOT,         // the spare slot could not be opened, written or made the one to start
};
struct Failure {
  Failed what{Failed::NONE};
  long code{0};
  size_t at{0}, of{0};   // the bytes of the image in the slot when it happened, and the signed size
  uint32_t quiet_s{0};
  const char *text{""};  // NO_ANSWER: which part of the way failed
};
// A few words for it, short enough for a line of "Recent" after a word or two ("" for NONE).
inline std::string failure_text(const Failure &f) {
  char out[64];
  const unsigned at = static_cast<unsigned>(f.at / 1024), of = static_cast<unsigned>(f.of / 1024);
  switch (f.what) {
    case Failed::NONE: return "";
    case Failed::NO_ANSWER: return f.text[0] != '\0' ? f.text : "no answer";
    case Failed::STATUS: snprintf(out, sizeof(out), "HTTP %ld", f.code); break;
    case Failed::RANGE: snprintf(out, sizeof(out), "resumed at %u KB: wrong part sent", at); break;
    case Failed::STALLED: snprintf(out, sizeof(out), "stopped at %u of %u KB, %u s quiet", at, of, static_cast<unsigned>(f.quiet_s)); break;
    case Failed::CLOSED: snprintf(out, sizeof(out), "closed at %u of %u KB", at, of); break;
    case Failed::READ_ERROR: snprintf(out, sizeof(out), "read error %ld at %u of %u KB", f.code, at, of); break;
    case Failed::LONGER: snprintf(out, sizeof(out), "longer than the signed %u KB", of); break;
    case Failed::SIZE: snprintf(out, sizeof(out), "size %ld, signed %u", f.code, static_cast<unsigned>(f.of)); break;
    case Failed::DIGEST: return "not the signed image (SHA-256)";
    case Failed::SLOT: return "the spare slot failed";
  }
  return out;
}

// "bytes <first>-<last>/<total>" of a Content-Range header; `total` 0 for "*".
struct ContentRange {
  size_t first{0}, last{0}, total{0};
};
inline bool parse_content_range(std::string_view text, ContentRange &out) {
  const auto number = [&](size_t &pos, size_t &value) {
    const size_t begin = pos;
    value = 0;
    while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
      if (value > (SIZE_MAX - 9) / 10) return false;
      value = value * 10 + static_cast<size_t>(text[pos++] - '0');
    }
    return pos > begin;
  };
  size_t pos = 0;
  while (pos < text.size() && text[pos] == ' ') pos++;
  if (text.substr(pos, 6) != "bytes ") return false;
  pos += 6;
  while (pos < text.size() && text[pos] == ' ') pos++;
  ContentRange r;
  if (!number(pos, r.first) || pos >= text.size() || text[pos++] != '-' || !number(pos, r.last) || pos >= text.size() ||
      text[pos++] != '/')
    return false;
  if (pos < text.size() && text[pos] == '*') {
    pos++;
    r.total = 0;
  } else if (!number(pos, r.total) || r.total == 0 || r.last >= r.total) {
    return false;
  }
  while (pos < text.size() && text[pos] == ' ') pos++;
  if (pos != text.size() || r.last < r.first) return false;
  out = r;
  return true;
}

// What a reply is good for, with `from` bytes of the image in the slot already, to a request that asked for the
// rest ("Range: bytes=<from>-"; `ranged`) or for all of it. `skip`: the bytes at its start that are in the slot
// already (all of it sent again).
enum class ReplyUse : uint8_t { USE, WRONG_SIZE, BAD_RANGE, BAD_STATUS };
inline ReplyUse judge_reply(int status, std::string_view content_range, size_t announced, size_t from, size_t size, size_t &skip,
                            bool ranged = true) {
  skip = 0;
  if (status == 200) {
    // The whole image (a server that does not do ranges sends it all again): the part in the slot is read past.
    if (announced != 0 && announced != size) return ReplyUse::WRONG_SIZE;
    skip = from;
    return ReplyUse::USE;
  }
  if (status != 206 || from == 0 || !ranged) return ReplyUse::BAD_STATUS;
  ContentRange r;
  if (!parse_content_range(content_range, r)) return ReplyUse::BAD_RANGE;
  if (r.total != 0 && r.total != size) return ReplyUse::WRONG_SIZE;
  // Exactly the rest: from where the slot ends to the image's last byte.
  if (r.first != from || r.last != size - 1) return ReplyUse::BAD_RANGE;
  if (announced != 0 && announced != size - from) return ReplyUse::BAD_RANGE;
  return ReplyUse::USE;
}

// One reply's part of the image, written to the slot after the `total` bytes already there; `skip` bytes at its
// start are read past. True when the slot holds all `size` bytes; otherwise `why` says what happened.
inline bool receive_part(Stream &stream, Pace &pace, Hasher &hasher, Slot &slot, uint32_t timeout_ms, size_t announced,
                         size_t size, size_t &total, size_t skip, Failure &why) {
  uint8_t buffer[256];
  uint32_t last_data = pace.now_ms();
  why = Failure{};
  why.of = size;
  while (total < size) {
    size_t want = skip != 0 ? (skip < sizeof(buffer) ? skip : sizeof(buffer)) : (size - total < sizeof(buffer) ? size - total : sizeof(buffer));
    const int got = stream.read(buffer, want);
    pace.breathe();
    why.at = total;
    if (got < 0 || static_cast<size_t>(got) > want) {
      why.what = got == -1 ? Failed::CLOSED : Failed::READ_ERROR;
      why.code = got;
      return false;
    }
    if (got == 0) {
      if (stream.complete()) { why.what = Failed::CLOSED; return false; }
      if (pace.now_ms() - last_data >= timeout_ms) {
        why.what = Failed::STALLED;
        why.quiet_s = (pace.now_ms() - last_data) / 1000;
        return false;
      }
      pace.wait();
      continue;
    }
    last_data = pace.now_ms();
    const size_t length = static_cast<size_t>(got);
    if (skip != 0) {
      skip -= length;
      continue;
    }
    if (!hasher.add(buffer, length)) { why.what = Failed::READ_ERROR; return false; }
    if (!slot.write(buffer, length)) { why.what = Failed::SLOT; return false; }
    total += length;
    slot.progress(total, size);
  }
  why.at = total;
  // A server that did not say how long its reply is: nothing may follow the image.
  if (announced == 0 && !stream.complete()) {
    uint8_t extra = 0;
    const int got = stream.read(&extra, 1);
    pace.breathe();
    if (got > 0) { why.what = Failed::LONGER; return false; }
  }
  return true;
}

// The image's end: all of it is there, its SHA-256 is the statement's, and the slot is made the one to start.
inline Received finish_image(Hasher &hasher, Slot &slot, const Statement &statement, Failure &why) {
  uint8_t digest[32]{};
  if (!hasher.finish(digest)) { why.what = Failed::READ_ERROR; return Received::STOPPED; }
  if (!same_digest(statement.sha256, digest)) { why.what = Failed::DIGEST; return Received::NOT_SIGNED; }
  if (!slot.commit()) { why.what = Failed::SLOT; return Received::NO_SLOT; }
  return Received::OK;
}
constexpr Received received_for(Failed what) {
  return what == Failed::LONGER || what == Failed::SIZE ? Received::WRONG_SIZE
         : what == Failed::DIGEST                       ? Received::NOT_SIGNED
         : what == Failed::SLOT                         ? Received::NO_SLOT
                                                        : Received::STOPPED;
}

// The image into the slot from one reply. The slot is committed only when exactly `statement.size` bytes arrived
// and their SHA-256 is the statement's; in every other case it is aborted and the running firmware stays the one to
// start.
inline Received receive_image(Stream &stream, Pace &pace, Hasher &hasher, Slot &slot, uint32_t timeout_ms, size_t announced,
                              const Statement &statement, Failure *failure = nullptr) {
  Failure ignored;
  Failure &why = failure != nullptr ? *failure : ignored;
  why = Failure{};
  const size_t size = statement.size;
  why.of = size;
  if (size == 0 || size > MAX_IMAGE || (announced != 0 && announced != size)) {
    why.what = Failed::SIZE;
    why.code = static_cast<long>(announced);
    return Received::WRONG_SIZE;
  }
  if (!slot.begin(size)) { why.what = Failed::SLOT; return Received::NO_SLOT; }
  size_t total = 0;
  Received result = Received::OK;
  if (!hasher.start()) { why.what = Failed::READ_ERROR; result = Received::STOPPED; }
  else if (!receive_part(stream, pace, hasher, slot, timeout_ms, announced, size, total, 0, why)) result = received_for(why.what);
  else result = finish_image(hasher, slot, statement, why);
  if (result != Received::OK) slot.abort();
  return result;
}

}  // namespace esphome::hatch_update
