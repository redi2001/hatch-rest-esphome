// What keeps the player out of the way of the rest of the unit (player_tuning.h): each of these was measured on a
// unit, and each check here says what the figure is for.
#include "player_tuning.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <unistd.h>
#if defined(__GLIBC__)
#include <stdio_ext.h>
#endif
using namespace esphome::sd_cache;

int main(int argc, char **argv) {
  assert(argc == 2);
  // The player never runs above the main program: above it, a decoder that does not have to wait starved the main
  // loop until the task watchdog restarted the unit in the middle of a story.
  assert(PLAY_TASK_PRIORITY <= MAIN_LOOP_PRIORITY && HELPER_TASK_PRIORITY <= MAIN_LOOP_PRIORITY);
  // ... and at equal priority it still sleeps a tick at least every 40 ms of decoding without a wait.
  assert(!decode_rest_due(1000, 1000) && !decode_rest_due(1039, 1000) && decode_rest_due(1040, 1000) && decode_rest_due(5000, 1000));
  assert(!decode_rest_due(10, 0xfffffff0u) && decode_rest_due(40, 0xfffffff0u));   // across the clock's wrap
  assert(DECODE_REST_EVERY_MS <= 40);

  // A story at 128 kbit/s needs 16 KB/s. A link that brings 500 KB/s is held to the floor (128 KB/s): the burst
  // that filled 2 MB at once made the main loop's passes 100-230 ms long.
  assert(pace_bytes_per_s(16000) == 128 * 1024);
  assert(pace_wait(500 * 1024, 1000, 16000));          // 500 KB in the first second: wait
  assert(!pace_wait(100 * 1024, 1000, 16000));         // 100 KB/s is under the floor: not held back
  assert(pace_wait(128 * 1024 + 1024, 1000, 16000) && !pace_wait(128 * 1024, 1000, 16000));
  // CD audio as WAV (176 KB/s) may come at four times its own rate, no faster.
  assert(pace_bytes_per_s(176400) == 4 * 176400ull);
  assert(!pace_wait(600 * 1000, 1000, 176400) && pace_wait(800 * 1000, 1000, 176400));
  // A link slower than the audio is never held back, and nothing waits at the very start.
  assert(!pace_wait(10 * 1024, 1000, 176400) && !pace_wait(0, 0, 16000));
  // An unknown rate is paced at the floor.
  assert(pace_bytes_per_s(0) == PACE_FLOOR);

  // A file on the card is read 4 KB at a time (eight sectors for one card command), not at the C library's default.
  const std::string path = std::string(argv[1]) + "/sound.wav";
  { FILE *w = fopen(path.c_str(), "wb"); assert(w != nullptr); for (int i = 0; i < 20000; i++) fputc(i & 0xff, w); fclose(w); }
  FILE *f = open_card_file(path.c_str());
  assert(f != nullptr && CARD_READ_CHUNK == 4096);
  unsigned char piece[100];
  assert(fread(piece, 1, sizeof(piece), f) == sizeof(piece) && piece[99] == 99);
#if defined(__GLIBC__)
  assert(__fbufsize(f) == CARD_READ_CHUNK);   // the buffer really is that size after a read
#endif
  // After 100 bytes were asked for, a whole chunk has been fetched from the file.
  assert(lseek(fileno(f), 0, SEEK_CUR) == off_t(CARD_READ_CHUNK));
  fclose(f);
  assert(open_card_file((path + ".missing").c_str()) == nullptr);
  return 0;
}
