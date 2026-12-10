// Host test for finding a time inside WAV and MP3 files and for the position reporter; driven by
// tests/test_sd_cache_seek.py.
#include "seek_math.h"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace esphome::sd_cache;

static void put32le(std::vector<uint8_t> &v, uint32_t x) { for (int i = 0; i < 4; i++) v.push_back(uint8_t(x >> (8 * i))); }
static void put16le(std::vector<uint8_t> &v, uint16_t x) { v.push_back(uint8_t(x)); v.push_back(uint8_t(x >> 8)); }
static void tag(std::vector<uint8_t> &v, const char *t) { for (int i = 0; i < 4; i++) v.push_back(uint8_t(t[i])); }

// A WAV header like the Hatch's sleep sounds: a JUNK chunk of odd length before fmt, then data.
static std::vector<uint8_t> wav_header(uint32_t rate, uint16_t channels, uint16_t bits, uint32_t data_size, uint32_t junk) {
  std::vector<uint8_t> v;
  tag(v, "RIFF"); put32le(v, 0); tag(v, "WAVE");
  if (junk != 0) {
    tag(v, "JUNK"); put32le(v, junk);
    v.insert(v.end(), junk + (junk & 1), 0);
  }
  tag(v, "fmt "); put32le(v, 16);
  put16le(v, 1); put16le(v, channels); put32le(v, rate); put32le(v, rate * channels * bits / 8);
  put16le(v, uint16_t(channels * bits / 8)); put16le(v, bits);
  tag(v, "data"); put32le(v, data_size);
  return v;
}

// One MPEG-1 layer III frame header (and room for the next one), 44.1 kHz.
static std::vector<uint8_t> mp3_frames(unsigned bitrate_index, bool mono, bool crc, const char *vbr_tag, uint32_t frames) {
  static const unsigned KBPS[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
  const size_t len = 144000u * KBPS[bitrate_index] / 44100;
  std::vector<uint8_t> v(2 * len + 8, 0);
  for (size_t at : {size_t(0), len}) {
    v[at] = 0xFF; v[at + 1] = uint8_t(0xFA | (crc ? 0 : 1)); v[at + 2] = uint8_t(bitrate_index << 4); v[at + 3] = uint8_t(mono ? 0xC0 : 0x00);
  }
  if (vbr_tag != nullptr) {
    const size_t t = 4 + (crc ? 2 : 0) + (mono ? 17 : 32);
    memcpy(&v[t], vbr_tag, 4);
    v[t + 7] = 1;  // frames field present
    v[t + 8] = uint8_t(frames >> 24); v[t + 9] = uint8_t(frames >> 16); v[t + 10] = uint8_t(frames >> 8); v[t + 11] = uint8_t(frames);
  }
  return v;
}

int main() {
  uint64_t off = 0;
  uint32_t at = 0;

  // ---- WAV ----
  {
    // 44.1 kHz stereo 16-bit, ten minutes of audio, a 701-byte JUNK chunk first.
    const uint32_t data = 44100u * 4 * 600;
    auto h = wav_header(44100, 2, 16, data, 701);
    const uint64_t size = h.size() + data;
    auto l = wav_layout(h.data(), h.size(), size);
    assert(l.valid && l.exact);
    assert(l.audio_start == h.size());
    assert(l.audio_bytes == data && l.byte_rate == 176400 && l.block_align == 4);
    assert(l.duration_ms == 600000);
    // A time is an exact byte, on a frame boundary.
    assert(seek_offset(l, 90000, 0, off, at) && off == 90u * 176400 && at == 90000);
    assert(seek_offset(l, 1001, 0, off, at) && off % 4 == 0 && at <= 1001 && at >= 1000);
    // Beyond the end: the end. The length the caller believes is ignored for WAV.
    assert(seek_offset(l, 999999999, 5000, off, at) && off == data && at == 600000);
    assert(seek_offset(l, 0, 0, off, at) && off == 0 && at == 0);

    // The size field left at zero or all ones by a recorder: use what the file holds.
    for (uint32_t bad : {0u, 0xFFFFFFFFu}) {
      auto h2 = wav_header(16000, 1, 16, bad, 0);
      auto l2 = wav_layout(h2.data(), h2.size(), h2.size() + 32000 * 30 + 1);
      assert(l2.valid && l2.audio_bytes == 32000u * 30 && l2.duration_ms == 30000 && l2.block_align == 2);
    }
    // More chunks after the audio do not count as audio.
    auto h3 = wav_header(8000, 1, 8, 8000, 0);
    assert(wav_layout(h3.data(), h3.size(), h3.size() + 8000 + 500).audio_bytes == 8000);
    // Not a WAV, a header cut off before the data chunk, a data chunk with no fmt before it, an empty file.
    assert(!wav_layout(reinterpret_cast<const uint8_t *>("RIFFxxxxAVI LIST"), 16, 1000).valid);
    assert(!wav_layout(h.data(), h.size() - 9, size).valid);
    std::vector<uint8_t> nofmt;
    tag(nofmt, "RIFF"); put32le(nofmt, 0); tag(nofmt, "WAVE"); tag(nofmt, "data"); put32le(nofmt, 100);
    assert(!wav_layout(nofmt.data(), nofmt.size(), 200).valid);
    assert(!wav_layout(h3.data(), h3.size(), h3.size()).valid);
    // A chunk size that would run past any buffer must not loop or read outside it.
    std::vector<uint8_t> huge;
    tag(huge, "RIFF"); put32le(huge, 0); tag(huge, "WAVE"); tag(huge, "LIST"); put32le(huge, 0xFFFFFFF0u);
    huge.insert(huge.end(), 64, 0);
    assert(!wav_layout(huge.data(), huge.size(), 1u << 30).valid);
  }

  // ---- ID3v2 ----
  {
    const uint8_t id3[] = {'I', 'D', '3', 4, 0, 0, 0, 0, 0x02, 0x01};  // sync-safe 0x101 = 257
    assert(id3v2_size(id3, sizeof(id3)) == 267);
    const uint8_t footer[] = {'I', 'D', '3', 4, 0, 0x10, 0, 0, 0, 5};
    assert(id3v2_size(footer, sizeof(footer)) == 25);
    const uint8_t notsafe[] = {'I', 'D', '3', 4, 0, 0, 0, 0, 0x80, 0};
    assert(id3v2_size(notsafe, sizeof(notsafe)) == 0);
    assert(id3v2_size(reinterpret_cast<const uint8_t *>("\xFF\xFB\x90\x00junkjunk"), 12) == 0);
    assert(id3v2_size(id3, 9) == 0);
  }

  // ---- MP3 ----
  {
    // Constant 128 kbit/s: the length follows from the size. 16,000 bytes a second.
    auto f = mp3_frames(9, false, false, nullptr, 0);
    auto l = mp3_layout(f.data(), f.size(), 1000 + 16000u * 300, 1000);
    assert(l.valid && !l.exact && l.audio_start == 1000 && l.audio_bytes == 16000u * 300 && l.duration_ms == 300000);
    assert(seek_offset(l, 150000, 0, off, at) && off == 16000u * 150 && at == 150000);
    // The caller's length wins over an estimate: the file is really 310 s (variable bit rate, no Xing header).
    assert(seek_offset(l, 155000, 310000, off, at) && off == l.audio_bytes / 2 && at == 155000);
    assert(seek_offset(l, 400000, 310000, off, at) && off == l.audio_bytes && at == 310000);

    // A Xing header (variable bit rate) or an Info header (constant): the frame count is the truth, the caller's
    // length is ignored. 38.28 frames a second at 44.1 kHz.
    for (const char *name : {"Xing", "Info"}) {
      for (bool mono : {false, true}) {
        for (bool crc : {false, true}) {
          auto x = mp3_frames(9, mono, crc, name, 11484);  // 11484 * 1152 / 44100 = 299.99 s
          auto lx = mp3_layout(x.data(), x.size(), 5000000, 0);
          assert(lx.valid && lx.exact && lx.duration_ms == uint32_t(uint64_t(11484) * 1152 * 1000 / 44100));
          assert(seek_offset(lx, lx.duration_ms / 2, 999000, off, at) && off == 5000000 / 2);
        }
      }
    }
    // Two bytes that look like a header but have no second header a frame later are skipped.
    auto g = mp3_frames(9, false, false, nullptr, 0);
    std::vector<uint8_t> lead = {0xFF, 0xFB, 0x90, 0x00, 1, 2, 3};
    lead.insert(lead.end(), g.begin(), g.end());
    assert(mp3_layout(lead.data(), lead.size(), 16000u * 100, 0).duration_ms == 100000);
    // No frame in the bytes given (a tag longer than what was read): searchable only with the caller's length.
    std::vector<uint8_t> blank(256, 0);
    auto lb = mp3_layout(blank.data(), blank.size(), 2000000, 100000);
    assert(lb.valid && lb.duration_ms == 0 && lb.audio_bytes == 1900000);
    assert(!seek_offset(lb, 60000, 0, off, at));
    assert(seek_offset(lb, 60000, 240000, off, at) && off == 1900000 / 4 && at == 60000);
    assert(!mp3_layout(blank.data(), blank.size(), 100, 100).valid);
    assert(!seek_offset(MediaLayout{}, 1000, 1000, off, at));

    // What a download has to keep up with. A run of frames at one bit rate says it: 128 kbit/s is 16,000 bytes a
    // second (taken as 40,000, a link fast enough for the story was made to buffer for minutes first).
    auto run = [](std::initializer_list<unsigned> indexes, size_t cut) {
      std::vector<uint8_t> v;
      for (unsigned index : indexes) {
        auto one = mp3_frames(index, false, false, nullptr, 0);
        v.insert(v.end(), one.begin(), one.begin() + (one.size() - 8) / 2);   // one frame
      }
      v.resize(v.size() - cut);
      return v;
    };
    auto cbr = run({9, 9, 9, 9, 9}, 100);   // the bytes end inside the fifth frame, as the first 4 KB of a file do
    assert(mp3_constant_kbps(cbr.data(), cbr.size()) == 128);
    auto lc = mp3_layout(cbr.data(), cbr.size(), 16000u * 700, 0);
    assert(!lc.exact && mp3_byte_rate(lc, cbr.data(), cbr.size()) == 16000);
    // Part-way into a file (a seek) the bytes start inside a frame: the run is found behind the broken piece.
    std::vector<uint8_t> mid(cbr.begin() + 150, cbr.end());
    assert(mp3_constant_kbps(mid.data(), mid.size()) == 128);
    // Frames that differ (a variable rate), too few frames, or no frame at all: no rate from here.
    auto vbr = run({9, 5, 9, 11, 9}, 0);
    assert(mp3_constant_kbps(vbr.data(), vbr.size()) == 0);
    auto lv = mp3_layout(vbr.data(), vbr.size(), 5000000, 0);
    assert(mp3_byte_rate(lv, vbr.data(), vbr.size()) == 0);
    auto two = run({9, 9}, 0);
    assert(mp3_constant_kbps(two.data(), two.size()) == 0);
    assert(mp3_constant_kbps(blank.data(), blank.size()) == 0 && mp3_constant_kbps(blank.data(), 0) == 0);
    assert(mp3_byte_rate(lb, blank.data(), 0) == 0);
    // A file that counts its own frames: its size over its length, and an eighth. 5,000,000 bytes in 299.99 s.
    auto x = mp3_frames(9, false, false, "Xing", 11484);
    auto lx = mp3_layout(x.data(), x.size(), 5000000, 0);
    const uint32_t average = uint32_t(uint64_t(5000000) * 1000 / lx.duration_ms);
    assert(mp3_byte_rate(lx, x.data(), x.size()) == average + average / 8);
    // Never more than an MP3 can be.
    auto lh = mp3_layout(x.data(), x.size(), 50000000, 0);
    assert(mp3_byte_rate(lh, x.data(), x.size()) == 40000);
  }

  // ---- starting a download before the three seconds of watching are over ----
  {
    const size_t pre = 64 * 1024, big = 2 * 1024 * 1024;
    // A 128 kbit/s story: the pre-buffer and three seconds of audio at the 85 % margin, 122 KB.
    assert(early_start_bytes(16000, 3000, pre, big) == pre + 16000u * 3000 / 850);
    // Enough that, with not one byte more, the pre-buffer is still there when the three seconds are over...
    for (uint32_t rate : {8000u, 16000u, 40000u, 176400u}) {
      const size_t early = early_start_bytes(rate, 3000, pre, big);
      assert(early != 0 && early - size_t(uint64_t(rate) * 3) >= pre);
      // ...and that a link no faster than the audio's own rate (at the margin) cannot have delivered it in time.
      assert(uint64_t(rate) * 1000 / 850 * 3 < early);
    }
    // The rate is not known yet, or it does not fit the buffer (a card-sized buffer, a CD-quality WAV): wait.
    assert(early_start_bytes(0, 3000, pre, big) == 0);
    assert(early_start_bytes(176400, 3000, pre, 256 * 1024) == 0);
    assert(early_start_bytes(176400, 3000, pre, big) == pre + 176400u * 3000 / 850);
  }

  // ---- when to report a position ----
  {
    PositionReporter r(10000, 1500);
    assert(r.due(1000, -1, false));             // first look: nothing playing
    assert(!r.due(2000, -1, false));
    assert(r.due(3000, 0, true));               // a sound starts
    assert(!r.due(4000, 1000, true));           // steady: where expected
    assert(!r.due(12000, 9050, true));
    assert(r.due(13000, 10000, true));          // every 10 s
    assert(!r.due(14000, 11000, true));
    assert(r.due(15000, 200000, true));         // a seek
    assert(!r.due(16000, 201000, true));
    assert(r.due(17000, 202000, false));        // paused
    assert(!r.due(40000, 202000, false));       // still paused: nothing to say, however long
    assert(r.due(41000, 30000, false));         // moved while paused
    assert(r.due(42000, 30000, true));          // resumed
    assert(!r.due(43000, 31000, true));
    assert(r.due(44000, 100, true));            // the file ended and started again (repeat)
    assert(r.due(45000, 1100, true) == false);
    assert(r.due(50000, 2000, true));           // stalled: it is not where steady playback would be
    assert(r.due(51000, -1, false));            // stopped
    assert(!r.due(52000, -1, false));
    // The clock wrapping (49 days) is not a jump.
    PositionReporter w(10000, 1500);
    assert(w.due(0xFFFFFF00u, 5000, true));
    assert(!w.due(0x00000100u, 5512, true));
  }
  puts("seek ok");
  return 0;
}
