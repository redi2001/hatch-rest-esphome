#pragma once

// What the player does when something it depends on goes away for a while: a download that breaks off, a card that
// does not mount. Plain arithmetic, so it is tested on a computer (tests/host/sd_cache/resilience_test.cpp).

#include <atomic>
#include <cstddef>
#include <cerrno>
#include <cstdint>

namespace esphome::sd_cache {

// A download that broke off can be picked up when the file's length is known and some of it is still missing: the
// server is asked for the bytes from `from` on (the place this request started at, plus what has arrived). A stream
// of unknown length has no place to pick up from.
struct ResumePoint {
  bool possible;
  uint64_t from;
};
inline ResumePoint resume_point(int64_t content_length, uint64_t range_from, uint64_t fetched) {
  if (content_length <= 0 || fetched >= uint64_t(content_length))
    return {false, 0};
  return {true, range_from + fetched};
}

// The wait before attempt 1, 2, 3...: at once, then 1 s, 2 s, 4 s, then every 5 s.
inline uint32_t resume_wait_ms(uint32_t attempt) {
  static constexpr uint32_t WAITS[] = {0, 1000, 2000, 4000};
  return attempt >= 1 && attempt <= 4 ? WAITS[attempt - 1] : 5000;
}

// It is tried for two minutes from the moment the data stopped, no longer: the buffer holds about two minutes of a
// story, so a shorter outage is not heard at all, and after a longer one a story must not start up again by itself
// in the middle of the night.
constexpr uint32_t RESUME_GIVE_UP_MS = 120000;
inline bool resume_gave_up(uint32_t now_ms, uint32_t stopped_ms) { return uint32_t(now_ms - stopped_ms) >= RESUME_GIVE_UP_MS; }

// A connection that delivers nothing is given this long before it is dropped: 10 s when the download can be picked
// up on a new connection, 30 s when it cannot (then waiting is all there is).
inline uint32_t stall_limit_ms(bool can_resume) { return can_resume ? 10000 : 30000; }

// A card that did not mount is tried again after 5 s, 15 s, a minute, and then every five minutes for as long as
// the card is wanted. `failures` counts the attempts that failed so far, this one included (1, 2, 3...).
inline uint32_t mount_retry_ms(uint32_t failures) {
  static constexpr uint32_t WAITS[] = {5000, 15000, 60000};
  return failures >= 1 && failures <= 3 ? WAITS[failures - 1] : 300000;
}

// --- A card that fails after it mounted -----------------------------------------------------------------------------
// "Card Problem" used to mean only "the card did not mount". A card that mounted and then stops answering left it
// off: sounds just stopped. A read or write that fails with a device error counts (a file that is not there does
// not); two such in a row, with no good read from the card between them, make it a problem until one succeeds.
inline constexpr uint32_t CARD_ERROR_RUN = 2;
inline bool card_fault_errno(int error) { return error == EIO || error == ENODEV || error == ENXIO; }
inline bool card_in_trouble(bool wanted, bool mounted, uint32_t mount_failures, uint32_t error_run) {
  if (!wanted) return false;
  return mounted ? error_run >= CARD_ERROR_RUN : mount_failures > 0;
}

// --- A task that does not end ---------------------------------------------------------------------------------------
// The task that plays and the one that mounts the card are not watched by anything. While the play task lives every
// new sound is refused as "busy", so one that never ends silences the unit until a restart, with nothing saying so.
// Called stuck: a stop that has not ended the play task after STOP_LIMIT_MS (its helpers give up within their
// network timeout, 5 s); a play task that has not come round its loop for BEAT_LIMIT_MS (the longest proper wait in
// it is a finished download being written out to the card); a mount still running after MOUNT_LIMIT_MS.
enum class Stuck : uint8_t { NO = 0, STOP = 1, SILENT = 2, MOUNT = 3 };
inline constexpr uint32_t STOP_LIMIT_MS = 45000, BEAT_LIMIT_MS = 180000, MOUNT_LIMIT_MS = 60000;
// Time gone by since `then`, as `now` sees it. `then` can be a moment AFTER `now`: the play task writes its beat
// while the main loop, which read `now` a moment earlier, is still on its way here. That is "no time at all", not
// the 49 days an unsigned difference makes of it (on a unit that showed as "stuck" for one pass, three times in
// half an hour of ordinary playing, before this was caught).
inline uint32_t elapsed_ms(uint32_t now, uint32_t then) {
  const uint32_t gone = now - then;
  return gone >= 0x80000000u ? 0 : gone;
}
inline Stuck task_stuck(bool playing, uint32_t now, uint32_t last_beat, bool stopping, uint32_t stop_since,
                        bool mounting, uint32_t mount_since) {
  if (playing && stopping && elapsed_ms(now, stop_since) >= STOP_LIMIT_MS) return Stuck::STOP;
  if (playing && elapsed_ms(now, last_beat) >= BEAT_LIMIT_MS) return Stuck::SILENT;
  if (mounting && elapsed_ms(now, mount_since) >= MOUNT_LIMIT_MS) return Stuck::MOUNT;
  return Stuck::NO;
}
inline const char *stuck_text(Stuck stuck) {
  switch (stuck) {
    case Stuck::STOP: return "a stop has not ended the play task";
    case Stuck::SILENT: return "the play task has stopped coming round";
    case Stuck::MOUNT: return "the card's mount has not come back";
    default: return "no";
  }
}

// --- How a pass through a file ended ---------------------------------------------------------------------------------
// The decoder runs dry in two ways: the file is over, or what fed it gave up (the card stopped answering, a
// download was not picked up in time). Only the first is an end. The second is a failure: with repeat on, the file
// is not started again from its beginning as if it had been heard out, and the player is told ERROR, not IDLE.
enum class PassEnd : uint8_t { ENDED, STOPPED, SEEK, FAILED };
inline PassEnd pass_end(bool decoder_failed, bool stopped, bool seeking, bool source_complete) {
  if (stopped) return PassEnd::STOPPED;
  if (decoder_failed) return PassEnd::FAILED;
  if (seeking) return PassEnd::SEEK;
  return source_complete ? PassEnd::ENDED : PassEnd::FAILED;
}
// A download ended without the whole of it having been counted in. With a known length, or sent in chunks, that is
// a break. A file whose length the server never said, sent until the server closes the connection, has no other
// end than that close: it is taken as the end. Not when the connection went silent instead of closing.
inline bool close_is_end(int64_t content_length, bool chunked, bool went_silent) {
  return content_length <= 0 && !chunked && !went_silent;
}
// Another pass follows: after a seek (from the place asked for), or at the end of a file that is on repeat.
inline bool pass_again(PassEnd end, bool repeat) { return end == PassEnd::SEEK || (end == PassEnd::ENDED && repeat); }

// --- Telling the player that a playback is over ---------------------------------------------------------------------
// The play task says it is done a moment before it is really gone (it has still to park itself and be swapped
// out). Until it is gone no new sound can start, so "idle" is not said before: told IDLE too soon, the player
// starts the next sound at once, is refused, and drops it or tries again seconds later.
enum class EndReport : uint8_t { NOTHING, WAIT, ERROR_THEN_IDLE, IDLE };
inline EndReport end_report(bool reported_playing, bool task_running, bool task_gone, bool failed) {
  if (!reported_playing || task_running) return EndReport::NOTHING;
  if (!task_gone) return EndReport::WAIT;
  return failed ? EndReport::ERROR_THEN_IDLE : EndReport::IDLE;
}

// --- Starting a failed card afresh ----------------------------------------------------------------------------------
// A card that mounted and then fails (CARD_ERROR_RUN errors in a row) does not get better by being asked again:
// it is unmounted, its power is taken away, and it goes through the same tries as a card that did not mount
// (mount_retry_ms). Only while nothing uses it, so a sound that still plays is never cut off for this.
inline bool card_needs_restart(bool wanted, bool mounted, uint32_t error_run, bool idle) {
  return wanted && mounted && idle && error_run >= CARD_ERROR_RUN;
}

// --- How long since something last happened -------------------------------------------------------------------------
// A moment written by one task and read by another (the last piece of an upload, by the web server's task; the
// main loop asks how long ago). See elapsed_ms(): the reader's clock can be a moment behind the writer's.
struct LastTouch {
  std::atomic<uint32_t> at{0};
  void touch(uint32_t now) { this->at.store(now); }
  uint32_t idle_ms(uint32_t now) const { return elapsed_ms(now, this->at.load()); }
};

// After the card was put away for a power-off, it is left alone this long. If the power stays after all, it is
// mounted again once this is over.
inline constexpr uint32_t POWER_OFF_HOLD_MS = 20000;

}  // namespace esphome::sd_cache
