#pragma once

// A file on the card (or a sound in memory) as what feeds the decoder: read piece by piece, and read again from
// its start when the sound is on repeat.
//
// Who calls: open() and the fields are set by the play task before the fetch task starts; read() by the fetch task
// alone while a pass runs; rewind() by the play task between two passes, when the fetch task has read the file to
// its end and waits (PlaySession). No lock.
//
// Plain C stdio, so that it is tested on a computer (tests/host/sd_cache/loop_test.cpp).

#include "player_tuning.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>

namespace esphome::sd_cache {

struct CardFeed {
  FILE *file{nullptr};
  // Starting part-way (a seek): after `head_left` bytes from the start (a WAV's header, which the decoder needs
  // first) the reader jumps to `resume_at`.
  uint64_t head_left{0}, resume_at{0};

  // A file on the card is opened here and nowhere else, so that it is read a card-sized piece at a time
  // (open_card_file() in player_tuning.h).
  bool open(const char *path) {
    this->file = open_card_file(path);
    return this->file != nullptr;
  }
  bool open_memory(const uint8_t *data, size_t size) {
    this->file = fmemopen(const_cast<uint8_t *>(data), size, "rb");
    return this->file != nullptr;
  }
  void close() {
    if (this->file != nullptr)
      fclose(this->file);
    this->file = nullptr;
  }

  enum class Read : uint8_t {
    DATA,    // `n` bytes are in the buffer
    END,     // the file is over
    FAILED,  // the card did not give the file
    LOST,    // the place to carry on from could not be reached
  };
  Read read(uint8_t *buffer, size_t chunk, size_t &n) {
    n = fread(buffer, 1, size_t(std::min<uint64_t>(chunk, this->head_left > 0 ? this->head_left : chunk)), this->file);
    if (n == 0)
      return ferror(this->file) ? Read::FAILED : Read::END;
    if (this->head_left > 0) {
      this->head_left -= n;
      if (this->head_left == 0 && fseek(this->file, long(this->resume_at), SEEK_SET) != 0)
        return Read::LOST;
    }
    return Read::DATA;
  }

  // Back to the start of the file, the whole of which is read from there. False: it cannot be read again.
  bool rewind() {
    if (this->file == nullptr || fseek(this->file, 0, SEEK_SET) != 0)
      return false;
    this->head_left = 0;
    this->resume_at = 0;
    return true;
  }
};

}  // namespace esphome::sd_cache
