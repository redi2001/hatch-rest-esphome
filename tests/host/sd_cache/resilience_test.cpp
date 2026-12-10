// What the player does when a download breaks off or the card does not mount.
#include <string>
#include "resilience.h"
#include <cassert>
#include <cstdio>

using namespace esphome::sd_cache;

int main() {
  // A story of 11,259,032 bytes whose download broke off after 3,000,000: ask for the rest from there.
  auto p = resume_point(11259032, 0, 3000000);
  assert(p.possible && p.from == 3000000);
  // After a seek the request itself started part-way: its length is what was still to come from there.
  p = resume_point(11259032 - 5000000, 5000000, 1000000);
  assert(p.possible && p.from == 6000000);
  // Nothing received yet: the same request again, from its start.
  p = resume_point(1000, 0, 0);
  assert(p.possible && p.from == 0);
  p = resume_point(1000, 400, 0);
  assert(p.possible && p.from == 400);
  // All of it has arrived, or the length was never known (a live stream): nothing to pick up.
  assert(!resume_point(1000, 0, 1000).possible && !resume_point(1000, 0, 1001).possible);
  assert(!resume_point(-1, 0, 500).possible && !resume_point(0, 0, 0).possible);

  // At once, then a little longer each time, then every five seconds.
  assert(resume_wait_ms(1) == 0 && resume_wait_ms(2) == 1000 && resume_wait_ms(3) == 2000 && resume_wait_ms(4) == 4000);
  assert(resume_wait_ms(5) == 5000 && resume_wait_ms(50) == 5000 && resume_wait_ms(0) == 5000);
  // Two minutes from the moment the data stopped, also across the millisecond clock's wrap after 49.7 days.
  assert(!resume_gave_up(1000, 1000) && !resume_gave_up(120999, 1000) && resume_gave_up(121000, 1000));
  assert(!resume_gave_up(50000, 0xFFFFFF00u) && resume_gave_up(120000 - 0x100, 0xFFFFFF00u));
  // In two minutes that is some two dozen attempts, not hundreds.
  uint32_t t = 0, attempts = 0;
  while (t < RESUME_GIVE_UP_MS) t += resume_wait_ms(++attempts) + 100;
  assert(attempts >= 20 && attempts <= 30);
  assert(stall_limit_ms(true) == 10000 && stall_limit_ms(false) == 30000);

  // The card: 5 s, 15 s, a minute, then every five minutes, for good.
  assert(mount_retry_ms(1) == 5000 && mount_retry_ms(2) == 15000 && mount_retry_ms(3) == 60000);
  assert(mount_retry_ms(4) == 300000 && mount_retry_ms(200) == 300000 && mount_retry_ms(0) == 300000);
  puts("resilience: ok");
  // A card that fails after it mounted. Not mounted: the old meaning (it did not mount). Mounted: two device errors
  // in a row. Never a problem while the card is not wanted.
  assert(!card_in_trouble(true, true, 0, 0) && !card_in_trouble(true, true, 0, 1));
  assert(card_in_trouble(true, true, 0, 2) && card_in_trouble(true, true, 0, 250));
  assert(card_in_trouble(true, false, 1, 0) && !card_in_trouble(true, false, 0, 5));
  assert(!card_in_trouble(false, true, 0, 9) && !card_in_trouble(false, false, 3, 0));
  // A file that is not there is not a failing card; a device error is.
  assert(card_fault_errno(EIO) && card_fault_errno(ENODEV) && !card_fault_errno(ENOENT) && !card_fault_errno(0));
  assert(!card_fault_errno(ENOSPC));

  // Tasks that do not end.
  const uint32_t t0 = 1000000;
  // Playing and coming round its loop: fine, however long it plays.
  assert(task_stuck(true, t0 + 3600000, t0 + 3600000 - 50, false, 0, false, 0) == Stuck::NO);
  // A stop that ends the task in time; one that does not.
  assert(task_stuck(true, t0 + STOP_LIMIT_MS - 1, t0 + STOP_LIMIT_MS - 1, true, t0, false, 0) == Stuck::NO);
  assert(task_stuck(true, t0 + STOP_LIMIT_MS, t0 + STOP_LIMIT_MS, true, t0, false, 0) == Stuck::STOP);
  // No stop, but the task has not come round for too long (a finished download being written out takes a while).
  assert(task_stuck(true, t0 + BEAT_LIMIT_MS - 1, t0, false, 0, false, 0) == Stuck::NO);
  assert(task_stuck(true, t0 + BEAT_LIMIT_MS, t0, false, 0, false, 0) == Stuck::SILENT);
  // The beat is written by the play task, the clock read by the main loop a moment before: a beat that is "later than
  // now" is no time gone by, never a stuck task. (Seen on a unit: "stuck" for one pass during ordinary playing.)
  assert(task_stuck(true, t0, t0 + 1, false, 0, false, 0) == Stuck::NO);
  assert(task_stuck(true, t0, t0 + 40, false, 0, false, 0) == Stuck::NO);
  assert(task_stuck(true, 5, 0xfffffff0u + 30, false, 0, false, 0) == Stuck::NO);   // the same across the counter's wrap
  assert(elapsed_ms(100, 101) == 0 && elapsed_ms(101, 100) == 1 && elapsed_ms(10, 0xfffffff6u) == 20);
  // Nothing playing: old times mean nothing.
  assert(task_stuck(false, t0 + 10 * BEAT_LIMIT_MS, t0, true, t0, false, 0) == Stuck::NO);
  // A mount that does not come back.
  assert(task_stuck(false, t0 + MOUNT_LIMIT_MS - 1, 0, false, 0, true, t0) == Stuck::NO);
  assert(task_stuck(false, t0 + MOUNT_LIMIT_MS, 0, false, 0, true, t0) == Stuck::MOUNT);
  // The millisecond counter wrapping during a stop does not hide or invent one.
  assert(task_stuck(true, 100, 100, true, 0xffffff00u, false, 0) == Stuck::NO);
  assert(task_stuck(true, STOP_LIMIT_MS, STOP_LIMIT_MS, true, 0xffffff00u, false, 0) == Stuck::STOP);
  assert(std::string(stuck_text(Stuck::NO)) == "no" && std::string(stuck_text(Stuck::MOUNT)).find("mount") != std::string::npos);

  // How a pass through a file ended. The decoder running dry is an end only when what fed it brought the whole
  // file: a card that stopped answering, or a download given up, is a failure, and is never played again from its
  // beginning by repeat.
  assert(pass_end(false, false, false, true) == PassEnd::ENDED);
  assert(pass_end(false, false, false, false) == PassEnd::FAILED);
  assert(pass_end(true, false, false, true) == PassEnd::FAILED);
  // A stop is a stop whatever else happened; a seek cuts the source short on purpose.
  assert(pass_end(true, true, false, false) == PassEnd::STOPPED && pass_end(false, true, true, false) == PassEnd::STOPPED);
  assert(pass_end(false, false, true, false) == PassEnd::SEEK);
  assert(pass_again(PassEnd::ENDED, true) && !pass_again(PassEnd::ENDED, false));
  assert(pass_again(PassEnd::SEEK, false) && pass_again(PassEnd::SEEK, true));
  assert(!pass_again(PassEnd::FAILED, true) && !pass_again(PassEnd::FAILED, false) && !pass_again(PassEnd::STOPPED, true));

  // A download that stops short of a known length, or in the middle of its chunks, broke off. One of unknown
  // length that the server closes has ended; one that went silent has not.
  assert(!close_is_end(11259032, false, false) && !close_is_end(-1, true, false));
  assert(close_is_end(-1, false, false) && close_is_end(0, false, false) && !close_is_end(-1, false, true));

  // The player is told nothing while the task runs, nothing yet while it is done but not gone, and then the end.
  assert(end_report(false, false, true, false) == EndReport::NOTHING && end_report(true, true, false, false) == EndReport::NOTHING);
  assert(end_report(true, false, false, false) == EndReport::WAIT && end_report(true, false, false, true) == EndReport::WAIT);
  assert(end_report(true, false, true, false) == EndReport::IDLE && end_report(true, false, true, true) == EndReport::ERROR_THEN_IDLE);

  // A card that fails after it mounted is started afresh, once nothing uses it.
  assert(!card_needs_restart(true, true, CARD_ERROR_RUN - 1, true) && card_needs_restart(true, true, CARD_ERROR_RUN, true));
  assert(card_needs_restart(true, true, 250, true));
  assert(!card_needs_restart(true, true, CARD_ERROR_RUN, false));   // something still plays from it
  assert(!card_needs_restart(false, true, CARD_ERROR_RUN, true));   // not wanted: it is being put away anyway
  assert(!card_needs_restart(true, false, CARD_ERROR_RUN, true));   // not mounted: the mount tries are running

  // How long since the last piece of an upload: the web server's task writes the moment, the main loop reads it
  // with a clock value taken a moment earlier. That is no time at all, not 49 days.
  LastTouch touch;
  touch.touch(100000);
  assert(touch.idle_ms(99990) == 0 && touch.idle_ms(100000) == 0 && touch.idle_ms(100500) == 500);
  touch.touch(0xfffffff0u);
  assert(touch.idle_ms(0x10) == 0x20);   // across the clock's wrap

  return 0;
}
