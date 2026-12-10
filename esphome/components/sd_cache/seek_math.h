#pragma once

// Where a time is inside an audio file, and when a playback position is worth reporting. Nothing here touches the
// card or the ESP32, so it is tested on the host (tests/host/sd_cache/seek_test.cpp).

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace esphome::sd_cache {

struct MediaLayout {
  uint64_t audio_start{0};  // first byte of audio in the file
  uint64_t audio_bytes{0};  // bytes of audio from there
  uint32_t byte_rate{0};    // WAV: bytes per second (a time is an exact byte). 0: MP3, a time is a share of the file.
  uint32_t block_align{1};  // WAV: bytes per audio frame
  uint32_t duration_ms{0};  // 0: the file does not say
  bool exact{false};        // duration_ms is the file's own count, not an estimate from one frame's bit rate
  bool valid{false};        // the audio was found, so the file can be searched
};

namespace seek {
inline uint32_t le32(const uint8_t *p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
inline uint32_t be32(const uint8_t *p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | uint32_t(p[3]); }
}  // namespace seek

// Size of the ID3v2 tag a file starts with (0: none). MP3 audio begins after it.
inline uint64_t id3v2_size(const uint8_t *b, size_t n) {
  if (n < 10 || memcmp(b, "ID3", 3) != 0 || b[3] == 0xFF || b[4] == 0xFF || ((b[6] | b[7] | b[8] | b[9]) & 0x80) != 0)
    return 0;
  const uint64_t body = uint64_t(b[6]) << 21 | uint64_t(b[7]) << 14 | uint64_t(b[8]) << 7 | uint64_t(b[9]);
  return 10 + body + ((b[5] & 0x10) != 0 ? 10 : 0);  // + footer
}

// A WAV file from its first bytes: the fmt chunk gives the byte rate, the data chunk says where the audio is. The
// Hatch's own recordings carry other chunks (JUNK, bext) before those. Not valid if the data chunk starts beyond `n`.
inline MediaLayout wav_layout(const uint8_t *b, size_t n, uint64_t file_size) {
  MediaLayout l;
  if (n < 12 || memcmp(b, "RIFF", 4) != 0 || memcmp(b + 8, "WAVE", 4) != 0)
    return l;
  uint32_t rate = 0, align = 0;
  for (uint64_t pos = 12; pos + 8 <= n;) {
    const uint32_t size = seek::le32(b + pos + 4);
    if (memcmp(b + pos, "fmt ", 4) == 0 && pos + 8 + 14 <= n) {
      rate = seek::le32(b + pos + 16);                          // nAvgBytesPerSec
      align = uint32_t(b[pos + 20]) | uint32_t(b[pos + 21]) << 8;  // nBlockAlign
    } else if (memcmp(b + pos, "data", 4) == 0) {
      if (rate == 0 || align == 0 || file_size <= pos + 8)
        return l;
      l.audio_start = pos + 8;
      const uint64_t rest = file_size - l.audio_start;
      // A recorder that could not go back to fill in the size leaves 0 or all ones; trust the file then.
      l.audio_bytes = (size == 0 || size == 0xFFFFFFFFu || size > rest) ? rest : size;
      l.audio_bytes -= l.audio_bytes % align;
      l.byte_rate = rate;
      l.block_align = align;
      l.duration_ms = uint32_t(l.audio_bytes * 1000 / rate);
      l.exact = true;
      l.valid = l.audio_bytes > 0;
      return l;
    }
    pos += 8 + uint64_t(size) + (size & 1);
  }
  return l;
}

// An MP3 file from the bytes at `audio_start` (after any ID3v2 tag). The first frame gives the bit rate; a Xing/Info
// header in it, when there is one, gives the true frame count (the only right answer for variable bit rate).
inline MediaLayout mp3_layout(const uint8_t *b, size_t n, uint64_t file_size, uint64_t audio_start) {
  MediaLayout l;
  if (file_size <= audio_start)
    return l;
  l.audio_start = audio_start;
  l.audio_bytes = file_size - audio_start;
  l.valid = true;  // even with no readable frame: a time can still be found as a share of a length the caller knows
  static const uint16_t KBPS_V1[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
  static const uint16_t KBPS_V2[] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
  static const uint32_t RATES[] = {44100, 48000, 32000};
  for (size_t i = 0; i + 4 <= n; i++) {
    if (b[i] != 0xFF || (b[i + 1] & 0xE0) != 0xE0)
      continue;
    const unsigned version = (b[i + 1] >> 3) & 3, layer = (b[i + 1] >> 1) & 3;
    const unsigned bitrate_index = b[i + 2] >> 4, rate_index = (b[i + 2] >> 2) & 3, padding = (b[i + 2] >> 1) & 1;
    if (version == 1 || layer != 1 || bitrate_index == 0 || bitrate_index == 15 || rate_index == 3)
      continue;  // not a layer III frame header
    const bool v1 = version == 3, mono = (b[i + 3] >> 6) == 3, crc = (b[i + 1] & 1) == 0;
    const uint32_t kbps = v1 ? KBPS_V1[bitrate_index] : KBPS_V2[bitrate_index];
    const uint32_t rate = RATES[rate_index] >> (version == 3 ? 0 : version == 2 ? 1 : 2);
    const uint32_t samples = v1 ? 1152 : 576;
    const size_t frame = size_t((v1 ? 144000u : 72000u) * kbps / rate + padding);
    // The same two bytes turn up inside audio data; a real header is followed by another one a frame later.
    if (i + frame + 2 <= n && (b[i + frame] != 0xFF || (b[i + frame + 1] & 0xE0) != 0xE0))
      continue;
    const size_t tag = i + 4 + (crc ? 2 : 0) + (v1 ? (mono ? 17 : 32) : (mono ? 9 : 17));
    if (tag + 12 <= n && (memcmp(b + tag, "Xing", 4) == 0 || memcmp(b + tag, "Info", 4) == 0) && (b[tag + 7] & 1) != 0) {
      const uint32_t frames = seek::be32(b + tag + 8);
      if (frames > 0) {
        l.duration_ms = uint32_t(uint64_t(frames) * samples * 1000 / rate);
        l.exact = true;
        return l;
      }
    }
    l.duration_ms = uint32_t(l.audio_bytes * 8 / kbps);  // bytes * 8 / (kbit/s * 1000) seconds
    return l;
  }
  return l;
}

// A download of known length is watched for `sample_ms` before it is played, to see whether the link keeps up with
// the audio. It need not wait that long once it holds the usual pre-buffer plus all that playback can use in that
// time (with the planning margin of 85 %): only a link faster than the audio delivers that inside the window, and
// with not one byte more the buffer would still hold the pre-buffer when the window ends. 0: no early start (the
// rate is not known yet, or that much does not fit the buffer).
inline size_t early_start_bytes(uint32_t byte_rate, uint32_t sample_ms, size_t prebuffer, size_t buffer_size) {
  if (byte_rate == 0)
    return 0;
  const uint64_t need = uint64_t(prebuffer) + uint64_t(byte_rate) * sample_ms / 850;
  return need + 16 * 1024 <= buffer_size ? size_t(need) : 0;
}

// The bit rate (kbit/s) the MPEG layer III frames in these bytes share. 0 when fewer than three whole frames follow
// one another, or when they differ (a variable-rate file: one frame says nothing about the rest).
inline uint32_t mp3_constant_kbps(const uint8_t *b, size_t n) {
  static const uint16_t KBPS_V1[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
  static const uint16_t KBPS_V2[] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
  static const uint32_t RATES[] = {44100, 48000, 32000};
  // One frame header at `at`: its bit rate and its length in bytes; false if these four bytes are not one.
  auto frame = [&](size_t at, uint32_t &kbps, size_t &length) {
    if (at + 4 > n || b[at] != 0xFF || (b[at + 1] & 0xE0) != 0xE0)
      return false;
    const unsigned version = (b[at + 1] >> 3) & 3, layer = (b[at + 1] >> 1) & 3;
    const unsigned bitrate_index = b[at + 2] >> 4, rate_index = (b[at + 2] >> 2) & 3, padding = (b[at + 2] >> 1) & 1;
    if (version == 1 || layer != 1 || bitrate_index == 0 || bitrate_index == 15 || rate_index == 3)
      return false;
    const bool v1 = version == 3;
    kbps = v1 ? KBPS_V1[bitrate_index] : KBPS_V2[bitrate_index];
    const uint32_t rate = RATES[rate_index] >> (version == 3 ? 0 : version == 2 ? 1 : 2);
    length = size_t((v1 ? 144000u : 72000u) * kbps / rate + padding);
    return length >= 4;
  };
  for (size_t start = 0; start + 4 <= n; start++) {
    uint32_t first = 0, kbps = 0;
    size_t length = 0, at = start;
    unsigned count = 0;
    while (frame(at, kbps, length)) {
      if (count == 0)
        first = kbps;
      else if (kbps != first)
        return 0;
      count++;
      at += length;
    }
    // The same two bytes turn up inside audio data: only a run of frames counts. A run that stops because the
    // bytes ran out is whole; one that stops on something else was not a run of frames.
    if (count >= 3 && at + 4 > n)
      return first;
  }
  return 0;
}

// Bytes per second an MP3 needs to play without a gap, 0 when its first bytes do not say. A file that counts its own
// frames (a Xing or Info header): its audio over its length, with an eighth on top because a variable-rate file has
// stretches above its average. Otherwise the rate its first frames share, if they share one.
inline uint32_t mp3_byte_rate(const MediaLayout &l, const uint8_t *b, size_t n) {
  if (l.exact && l.duration_ms != 0 && l.audio_bytes != 0) {
    const uint64_t average = l.audio_bytes * 1000 / l.duration_ms;
    return uint32_t(std::min<uint64_t>(average + average / 8, 320000 / 8));
  }
  return mp3_constant_kbps(b, n) * 125;
}

// The byte, counted from audio_start, where `target_ms` is. `hint_ms`: the length the caller believes the track has,
// used when the file's own figure is missing or only an estimate. `actual_ms`: where that byte really is. False when
// there is no way to place the time.
inline bool seek_offset(const MediaLayout &l, uint32_t target_ms, uint32_t hint_ms, uint64_t &offset,
                        uint32_t &actual_ms) {
  if (!l.valid || l.audio_bytes == 0)
    return false;
  if (l.byte_rate != 0) {
    offset = uint64_t(target_ms) * l.byte_rate / 1000;
    offset -= offset % l.block_align;
    offset = std::min(offset, l.audio_bytes);
    actual_ms = uint32_t(offset * 1000 / l.byte_rate);
    return true;
  }
  const uint32_t length = l.exact ? l.duration_ms : (hint_ms != 0 ? hint_ms : l.duration_ms);
  if (length == 0)
    return false;
  const uint32_t at = std::min(target_ms, length);
  offset = l.audio_bytes * at / length;
  actual_ms = at;
  return true;
}

// Decides when a position is worth sending: at once when it is not where steady playback would have put it (a new
// sound, a seek, a repeat, a pause or resume, the end), otherwise every `every_ms`. `position_ms` < 0: nothing playing.
class PositionReporter {
 public:
  explicit PositionReporter(uint32_t every_ms = 10000, uint32_t slack_ms = 1500) : every_ms_(every_ms), slack_ms_(slack_ms) {}

  bool due(uint32_t now_ms, int32_t position_ms, bool moving) {
    bool send = !this->sent_;
    if (!send && (position_ms < 0) != (this->position_ms_ < 0)) {
      send = true;
    } else if (!send && position_ms >= 0) {
      const uint32_t since = now_ms - this->at_ms_;
      const int64_t expected = int64_t(this->position_ms_) + (this->moving_ ? since : 0);
      send = moving != this->moving_ || std::llabs(int64_t(position_ms) - expected) > int64_t(this->slack_ms_) ||
             (moving && since >= this->every_ms_);
    }
    if (send) {
      this->sent_ = true;
      this->position_ms_ = position_ms;
      this->at_ms_ = now_ms;
      this->moving_ = moving;
    }
    return send;
  }

 protected:
  uint32_t every_ms_, slack_ms_;
  bool sent_{false};
  bool moving_{false};
  int32_t position_ms_{-1};
  uint32_t at_ms_{0};
};

}  // namespace esphome::sd_cache
