#pragma once

// A sound on repeat: when the next pass is played by the session that played the last one.
//
// A file on the card, or a sound in memory, that is on repeat is read again from its start into the same buffer,
// by the same tasks, for the same decoder: nothing is taken down and put up between two passes. (Taking it all
// down and building it again for every pass meant, for the 1.6 s alarm tone, a 256 KB buffer, two tasks, a
// decoder and a look at the file's header every 1.6 s.) Everything else goes the long way round, as before: a
// stream (its next pass may come from the card), a seek, and a file that cannot be read again from its start; the
// session ends and whoever runs it starts another (pass_again() in resilience.h).
//
// The decision falls where it always fell: when the decoder has played the file out. Repeat switched off during a
// pass ends the sound at the end of that pass.
//
// Called on the play task. Plain rules and a plain loop, so that the order is tested on a computer
// (tests/host/sd_cache/loop_test.cpp).

#include "resilience.h"

namespace esphome::sd_cache {

inline bool loop_in_place(bool failed, bool stopped, bool seeking, bool source_complete, bool repeat, bool from_file) {
  return from_file && repeat && pass_end(failed, stopped, seeking, source_complete) == PassEnd::ENDED;
}

// `Session` gives: pass() (plays what is open to its end; true: it failed), stopped(), seeking(),
// source_complete(), repeat(), from_file(), rewind() (false: it cannot be played again as it stands) and
// finish(failed) (takes the session down and says how its last pass ended).
template<typename Session> PassEnd run_passes(Session &session) {
  for (;;) {
    const bool failed = session.pass();
    if (!loop_in_place(failed, session.stopped(), session.seeking(), session.source_complete(), session.repeat(),
                       session.from_file()) ||
        !session.rewind())
      return session.finish(failed);
  }
}

}  // namespace esphome::sd_cache
