#pragma once
// The schedule book in flash (schedules.h says how it is kept): read at a start, written in steps a caller can put
// other records between, and beside it the copies that earlier builds read. Nothing here but storage: no light, no
// sound, no clock.
//
// A write, in the order that keeps flash readable at every moment:
//   ready()        the copies hold the book in use (they are written first where an earlier write left them behind)
//   stage(next)    the book record of `next` is handed to the preferences; the caller has it written (sync)
//   adopt(next)    it is written: `next` is the book in use
//   write_copies() the earlier builds' records of it, those that changed
// A write that failed: put_back() hands over the record of the book still in use, and the caller has that written.
// The copies never go ahead of the book, and the book is not written while they are behind: whatever a power cut
// leaves, each copy is as this book or the one before it has it.
#include "schedules.h"
#include "esphome/core/preferences.h"

namespace esphome::hatch_plus {
class ScheduleRecords {
 public:
  // Reads what is there and writes what a start has to (the record of a book made from earlier ones, copies that
  // are behind). Says where the book came from.
  BookFrom load();
  const ScheduleBook &book() const { return book_; }
  // The earlier builds' records as they follow from the book.
  const OlderScheduleRecords &older() const { return older_; }
  uint32_t generation() const { return generation_; }
  bool copies_in_step() const { return copies_in_step_; }
  bool ready();
  bool stage(const ScheduleBook &next);
  void put_back();
  void adopt(const ScheduleBook &next);
  bool write_copies();

 protected:
  bool stage_copies_(uint8_t which);
  ESPPreferenceObject book_preference_, store_preference_, fade_preference_, legacy_extras_preference_, extras_preference_,
      stamp_preference_;
  ScheduleBook book_{}, previous_{};
  OlderScheduleRecords older_{};
  // `generation_`: of the record that holds book_ (0: none is stored); `issued_`: the last one handed out, also for
  // a write that failed, so that no two records with different books carry the same number.
  uint32_t generation_{0}, issued_{0};
  bool copies_in_step_{false};
  uint8_t copies_behind_{0};  // one bit for each record of older_ that flash does not hold yet
  static constexpr uint8_t ALL_COPIES = (1u << OLDER_RECORD_COUNT) - 1;
};
}  // namespace esphome::hatch_plus
