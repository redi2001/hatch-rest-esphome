#pragma once

// A recording that comes in pieces through Home Assistant (the actions recording_begin, recording_piece,
// recording_finish and recording_cancel), for a home network where the Hatch may not open a connection to Home
// Assistant but Home Assistant reaches the Hatch. The file itself is taken exactly as the page's upload is
// (recordings.h: the name, the kinds of file, the size, the ".part" file and its name at the end); what is here is
// only what pieces add: each one is base64 text, they come in order, and the one who sends them may ask again.
//
// How large a piece is. A call of an action reaches the Hatch as one message, which ESPHome reads whole into one
// block of memory before anything sees it, and refuses above 32768 bytes (api_frame_helper.h: MAX_MESSAGE_SIZE).
// PIECE_BYTES is 6144: 8192 letters of base64, so a message of some 8.3 KB, a quarter of that limit, and no
// larger than the 8 KB blocks the card's writes already use. While a recording comes in this way the Hatch holds
// that message for a moment, one buffer of PIECE_BYTES for the decoded piece, and the upload's own 8 KB. Twice the
// size would halve the calls and ask for a 16 KB block in one piece on every call.
//
// Standard calls only, so the tests run this on a computer as it runs on the Hatch. Who writes to the card is behind
// Writer: on the Hatch a task of its own (library_service.cpp), so the main loop never waits for the card.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace esphome::sd_cache {
namespace recordings {
namespace pieces {

inline constexpr size_t PIECE_BYTES = 6144;                  // of the file, in one call
inline constexpr size_t PIECE_TEXT = PIECE_BYTES / 3 * 4;    // ... as base64
// Nothing asked about a transfer for this long: whoever sent it is gone, and it is given up.
inline constexpr uint32_t QUIET_MS = 120000;
inline constexpr const char *NONE = "No recording is being added";
inline constexpr const char *OTHER = "Another recording is being added";

// Standard base64 with its padding, and nothing else: no spaces, no line ends, no other alphabet. Never writes
// more than `room` bytes; false when the text is not base64 or holds more than that.
inline int base64_value(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}
inline bool base64_decode(const char *text, size_t length, uint8_t *out, size_t room, size_t &size) {
  size = 0;
  if (length == 0) return true;
  if (text == nullptr || length % 4 != 0) return false;
  size_t pad = 0;
  if (text[length - 1] == '=') pad++;
  if (text[length - 2] == '=') pad++;
  const size_t whole = length / 4 * 3 - pad;
  if (whole > room) return false;
  for (size_t at = 0; at < length; at += 4) {
    const bool last = at + 4 == length;
    uint32_t bits = 0;
    for (size_t i = 0; i < 4; i++) {
      const int v = last && i >= 4 - pad ? 0 : base64_value(text[at + i]);
      if (v < 0) return false;
      bits = bits << 6 | static_cast<uint32_t>(v);
    }
    const size_t give = last ? 3 - pad : 3;
    // (Bits that belong to no byte must be zero: one text for one run of bytes.)
    if (give < 3 && (bits & (give == 2 ? 0xFFu : 0xFFFFu)) != 0) return false;
    for (size_t i = 0; i < give; i++) out[size++] = static_cast<uint8_t>(bits >> (16 - 8 * i));
  }
  return true;
}

// CRC-32 as zip and PNG have it. Start with 0, hand each run of bytes over in order.
inline constexpr std::array<uint32_t, 256> CRC_TABLE = [] {
  std::array<uint32_t, 256> table{};
  for (uint32_t n = 0; n < 256; n++) {
    uint32_t c = n;
    for (int k = 0; k < 8; k++) c = (c & 1u) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    table[n] = c;
  }
  return table;
}();
inline uint32_t crc32(uint32_t crc, const uint8_t *data, size_t size) {
  crc = ~crc;
  for (size_t i = 0; i < size; i++) crc = CRC_TABLE[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
  return ~crc;
}
// The file's checksum as the one who sends it gives it: eight hex digits, or nothing at all (then none is
// compared). False for anything else.
inline bool read_crc(std::string_view text, bool &given, uint32_t &crc) {
  given = false;
  crc = 0;
  if (text.empty()) return true;
  if (text.size() != 8) return false;
  for (const char c : text) {
    const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (v < 0) return false;
    crc = crc << 4 | static_cast<uint32_t>(v);
  }
  given = true;
  return true;
}

// Who puts the pieces on the card, one at a time.
struct Writer {
  virtual ~Writer() = default;
  virtual bool busy() const = 0;             // the piece handed over last is still being written
  virtual std::string failed() const = 0;    // why the card took no more ("" while all is well)
  virtual uint8_t *room() = 0;               // PIECE_BYTES to decode the next piece into; only while not busy
  virtual void write(size_t size) = 0;       // what is in room() now goes to the card
};

// What a call is answered with. `error`: said to the person; the transfer of that id is over unless the error is
// OTHER. `next`: where in the file the Hatch is; the next piece starts there. `wait`: nothing was taken because the
// card is still writing; ask again in a moment.
struct Answer {
  std::string error;
  uint32_t next{0};
  bool wait{false};
};

// One transfer's bookkeeping. Main loop only.
class Transfer {
 public:
  bool active() const { return this->id_ != 0; }
  uint32_t id() const { return this->id_; }
  uint32_t next() const { return this->next_; }
  void open(uint32_t id, uint32_t total, bool crc_given, uint32_t crc, uint32_t now) {
    this->id_ = id;
    this->total_ = total;
    this->crc_given_ = crc_given;
    this->crc_want_ = crc;
    this->crc_ = 0;
    this->next_ = 0;
    this->touched_ = now;
  }
  void close() { this->id_ = 0; }
  bool quiet(uint32_t now) const { return this->active() && static_cast<uint32_t>(now - this->touched_) > QUIET_MS; }

  // One piece: `length` letters of base64 that belong at `offset` of the file. A piece that does not start where
  // the Hatch is takes nothing and is answered with where that is: one sent twice, or one whose answer was lost,
  // is put right by sending from `next`.
  Answer piece(Writer &writer, int64_t id, int64_t offset, const char *text, size_t length, uint32_t now) {
    Answer answer;
    if (!this->ask_(writer, id, now, answer) || answer.wait) return answer;
    if (offset != static_cast<int64_t>(this->next_) || length == 0) return answer;
    if (length > PIECE_TEXT) return this->end_("That piece is too large");
    size_t size = 0;
    uint8_t *room = writer.room();
    if (room == nullptr || !base64_decode(text, length, room, PIECE_BYTES, size)) return this->end_("That piece could not be read");
    if (size > this->total_ - this->next_) return this->end_("More arrived than the file was said to hold");
    this->crc_ = crc32(this->crc_, room, size);
    this->next_ += static_cast<uint32_t>(size);
    writer.write(size);
    answer.next = this->next_;
    return answer;
  }
  // The end: every byte has come and is on its way to the card or on it, and the checksum is the one given. With
  // no error and no wait the file may be closed and given its name; the transfer stays open until close().
  Answer finish(Writer &writer, int64_t id, uint32_t now) {
    Answer answer;
    if (!this->ask_(writer, id, now, answer) || answer.wait) return answer;
    if (this->next_ != this->total_) return this->end_("The upload ended early");
    if (this->crc_given_ && this->crc_ != this->crc_want_) return this->end_("The file did not arrive whole");
    return answer;
  }

 protected:
  // What every call starts with. False: answered already.
  bool ask_(Writer &writer, int64_t id, uint32_t now, Answer &answer) {
    if (!this->active()) {
      answer.error = NONE;
      return false;
    }
    if (id != static_cast<int64_t>(this->id_)) {
      answer.error = OTHER;
      return false;
    }
    this->touched_ = now;
    answer.next = this->next_;
    std::string failed = writer.failed();
    if (!failed.empty()) {
      answer = this->end_(failed.c_str());
      return false;
    }
    answer.wait = writer.busy();
    return true;
  }
  Answer end_(const char *why) {
    Answer answer;
    answer.error = why;
    answer.next = this->next_;
    this->close();
    return answer;
  }
  uint32_t id_{0}, total_{0}, next_{0}, crc_{0}, crc_want_{0}, touched_{0};
  bool crc_given_{false};
};

}  // namespace pieces
}  // namespace recordings
}  // namespace esphome::sd_cache
