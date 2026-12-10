#pragma once

// The figures that keep the player from getting in the way of everything else on the unit, each found by measuring
// on a unit, and the small rules that use them. Plain, so they are tested on a computer
// (tests/host/sd_cache/tuning_test.cpp): a change to one of them fails a test that says what it was for.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace esphome::sd_cache {

// The main program runs at priority 1. The player runs at the same priority, not above it: above it, a decoder that
// does not have to wait (filling an empty speaker, a slow decode on a busy link) keeps the main program off the
// processor it is pinned to, 200-350 ms at every stream start and once long enough (5 s) for the task watchdog to
// restart the unit in the middle of a story. At equal priority the scheduler shares the core between the two, and the
// decoder still gets far more than the third of a core it needs.
inline constexpr unsigned MAIN_LOOP_PRIORITY = 1;
inline constexpr unsigned PLAY_TASK_PRIORITY = 1;
// The download and the card writer as well: both spend their time waiting for the network or the card.
inline constexpr unsigned HELPER_TASK_PRIORITY = 1;

// Whatever the scheduler does, the decoder sleeps one tick whenever it has gone this long without a sleep of its own.
inline constexpr uint32_t DECODE_REST_EVERY_MS = 40;
inline bool decode_rest_due(uint32_t now_ms, uint32_t rested_ms) { return uint32_t(now_ms - rested_ms) >= DECODE_REST_EVERY_MS; }

// A download that is ahead of the audio need not come as fast as the link carries it. Once playback has what it
// starts on, the rest is taken at PACE_TIMES the audio's own rate and never under PACE_FLOOR: filling a 2 MB buffer
// at 500 KB/s kept the radio, the external RAM and the download task busy at once, and the main loop's passes took
// 100-230 ms for the first seconds of every story. A link slower than that is not held back at all.
inline constexpr uint32_t PACE_TIMES = 4;
inline constexpr uint64_t PACE_FLOOR = 128 * 1024;
inline uint64_t pace_bytes_per_s(uint32_t audio_byte_rate) { return std::max<uint64_t>(uint64_t(audio_byte_rate) * PACE_TIMES, PACE_FLOOR); }
// `taken` bytes arrived in `elapsed_ms` since pacing began: more than the pace allows, so the download waits.
inline bool pace_wait(uint64_t taken, uint32_t elapsed_ms, uint32_t audio_byte_rate) {
  return taken * 1000 > pace_bytes_per_s(audio_byte_rate) * (uint64_t(elapsed_ms) + 1);
}

// A file on the card is read this much at a time. Left at the C library's default (128 bytes on the unit) every
// 4 KB the player asked for was 32 reads, each one sector fetched from the card by its own command through a
// temporary buffer: about 340 card commands a second for a sleep sound, all night. With this it is one command for
// eight sectors. Every file that is played from the card is opened here.
inline constexpr size_t CARD_READ_CHUNK = 4096;
inline FILE *open_card_file(const char *path) {
  FILE *f = fopen(path, "rb");
  if (f != nullptr)
    setvbuf(f, nullptr, _IOFBF, CARD_READ_CHUNK);
  return f;
}

}  // namespace esphome::sd_cache
