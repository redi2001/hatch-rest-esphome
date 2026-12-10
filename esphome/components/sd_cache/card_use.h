#pragma once

// Who is using the card, and what may begin or end meanwhile: the one place that decides it.
//
// The card has room for three open files and one job at a time beside playing. A sound always plays (a schedule is
// never refused for a download or an upload); everything else waits for a quiet card. The card is put away (for a
// power-off, a restart, the library being switched off, a card that has to be started afresh) only when no task has
// a file open on it.
//
// Plain rules on plain flags, so they are tested on a computer (tests/host/sd_cache/card_use_test.cpp).

#include <cstdint>

namespace esphome::sd_cache {

struct CardUse {
  // What is to begin.
  enum class Kind : uint8_t {
    PLAY,         // a sound from the card
    FETCH,        // a download onto the card (library_fetch.h)
    UPLOAD,       // a person's recording onto the card (recordings.h)
    COPY,         // one piece of a file read off the card
    CHANGE,       // a recording deleted or renamed
    CLEAR_CACHE,  // every cached file deleted
  };

  // The card itself.
  bool mounted{false};   // the file system is there
  bool held{false};      // put away for a power-off: nothing begins until it is given back
  bool mounting{false};  // the mount task is at work
  bool library{false};   // the sounds on the card may be listed, added to and changed
  // Who has it.
  bool playing{false};    // the play task lives (it reads a file, or streams)
  bool caching{false};    // ... and it writes what it streams to the card
  bool fetching{false};   // the download task lives
  bool uploading{false};  // a recording is coming in, piece by piece, from the web server's task
  bool copying{false};    // pieces of a file were read off the card moments ago, and more are expected

  bool present() const { return this->mounted && !this->held; }
  // A task of its own has, or may have, a file open on the card.
  bool task_at_work() const { return this->playing || this->caching || this->fetching || this->mounting; }

  // nullptr when it may begin, else what to tell the person.
  const char *may_start(Kind kind) const {
    if (!this->present()) return "Card not mounted";
    switch (kind) {
      case Kind::PLAY:
      case Kind::COPY:
        return nullptr;
      case Kind::CLEAR_CACHE:
        return this->playing || this->caching ? "The Hatch is playing; try again when it is quiet" : nullptr;
      case Kind::CHANGE:
        return this->library ? nullptr : "The card's library is switched off";
      case Kind::FETCH:
        if (!this->library) return "The card's library is switched off";
        if (this->fetching) return "A download is already running";
        if (this->uploading) return "A recording is being added; try again when it has finished";
        break;
      case Kind::UPLOAD:
        if (!this->library) return "The card's library is switched off";
        if (this->uploading) return "Another recording is being added";
        if (this->fetching) return "A download is running; try again when it has finished";
        break;
    }
    // A download or an upload: only onto a card that has nothing else to do.
    if (this->copying) return "A sound is being copied off the card; try again when it has finished";
    if (this->playing || this->caching) return "The Hatch is playing; try again when it is quiet";
    return nullptr;
  }

  // The card may be unmounted now: no task has a file open on it. (An upload is not a task of the card's: its file
  // is closed and removed by the unmount itself. A copy holds nothing open between its pieces.)
  bool may_unmount() const { return !this->task_at_work(); }
  // Before an unmount that cannot wait (power-off, restart, the library switched off): what has to be asked to end.
  bool must_stop_playing() const { return this->playing || this->caching; }
  bool must_stop_fetching() const { return this->fetching; }
  // Nothing at all is going on: the moment for work on the card itself (starting it afresh after it failed).
  bool idle() const { return !this->task_at_work() && !this->uploading && !this->copying; }
};

}  // namespace esphome::sd_cache
