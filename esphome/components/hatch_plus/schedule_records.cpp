#include "schedule_records.h"
#include <memory>

namespace esphome::hatch_plus {
BookFrom ScheduleRecords::load() {
  book_preference_ = global_preferences->make_preference<StoredBook>(BOOK_STORAGE_KEY);
  store_preference_ = global_preferences->make_preference<ScheduleStore>(SCHEDULE_STORAGE_KEY);
  fade_preference_ = global_preferences->make_preference<ScheduleFades>(FADE_STORAGE_KEY);
  legacy_extras_preference_ = global_preferences->make_preference<LegacyScheduleExtras>(LEGACY_EXTRAS_STORAGE_KEY);
  extras_preference_ = global_preferences->make_preference<ScheduleExtras>(EXTRAS_STORAGE_KEY);
  stamp_preference_ = global_preferences->make_preference<ExtrasStamp>(EXTRAS_STAMP_KEY);
  auto found = std::make_unique<OlderRecordsFound>();
  auto &r = found->records;
  found->store = store_preference_.load(&r.store) && valid_schedule_store(r.store);
  found->fades = fade_preference_.load(&r.fades) && valid_schedule_fades(r.fades);
  found->legacy_extras = legacy_extras_preference_.load(&r.legacy_extras) && valid_legacy_schedule_extras(r.legacy_extras);
  found->extras = extras_preference_.load(&r.extras) && valid_schedule_extras(r.extras);
  found->stamp = stamp_preference_.load(&r.stamp) && r.stamp.version == EXTRAS_STAMP_VERSION;
  auto stored = std::make_unique<StoredBook>();
  const bool have_stored = book_preference_.load(stored.get()) && valid_stored_book(*stored);
  // The book of 2026.12.18: the same key at that build's size (a record is only read at its exact size).
  ScheduleBook earlier{};
  bool have_earlier = false;
  if (!have_stored) {
    auto earlier_preference = global_preferences->make_preference<ScheduleBook>(BOOK_STORAGE_KEY);
    have_earlier = earlier_preference.load(&earlier) && valid_schedule_book(earlier);
  }
  const BookStart start = book_at_start(have_stored ? stored.get() : nullptr, have_earlier ? &earlier : nullptr, *found);
  book_ = start.book;
  previous_ = start.previous;
  older_ = older_records_of(book_);
  copies_in_step_ = start.copies_in_step;
  copies_behind_ = copies_in_step_ ? 0 : ALL_COPIES;
  if (start.from == BookFrom::NOTHING) {
    // Nothing is stored and nothing is behind; the first book written brings all five copies with it, also those
    // that hold nothing yet (an earlier build reads each of them).
    copies_in_step_ = true;
    return start.from;
  }
  if (start.write_book) {
    // The record is not there yet (or holds another book): until it is, the number in use stays the one flash has.
    generation_ = have_stored ? stored->generation : 0;
    issued_ = start.generation;
    const StoredBook record = stored_book_of(start.generation, book_, previous_);
    if (!(book_preference_.save(&record) && global_preferences->sync())) return start.from;  // tried again with the next write
    generation_ = start.generation;
  } else {
    generation_ = issued_ = start.generation;
  }
  if (!copies_in_step_) this->write_copies();
  return start.from;
}
bool ScheduleRecords::stage_copies_(uint8_t which) {
  bool ok = true;
  if (which & 1u) ok = store_preference_.save(&older_.store) && ok;
  if (which & 2u) ok = fade_preference_.save(&older_.fades) && ok;
  if (which & 4u) ok = legacy_extras_preference_.save(&older_.legacy_extras) && ok;
  if (which & 8u) ok = extras_preference_.save(&older_.extras) && ok;
  if (which & 16u) ok = stamp_preference_.save(&older_.stamp) && ok;
  return ok;
}
bool ScheduleRecords::write_copies() {
  if (copies_behind_ == 0) return copies_in_step_ = true;
  // One that could not be written leaves it unknown which of them were: all of them are written the next time.
  const bool ok = this->stage_copies_(copies_behind_) && global_preferences->sync();
  copies_in_step_ = ok;
  copies_behind_ = ok ? 0 : ALL_COPIES;
  return ok;
}
bool ScheduleRecords::ready() { return copies_in_step_ || this->write_copies(); }
bool ScheduleRecords::stage(const ScheduleBook &next) {
  issued_ = next_generation(issued_);
  const StoredBook record = stored_book_of(issued_, next, book_);
  return book_preference_.save(&record);
}
void ScheduleRecords::put_back() {
  if (generation_ == 0) return;  // there was no record: nothing to put back
  const StoredBook record = stored_book_of(generation_, book_, previous_);
  book_preference_.save(&record);
}
void ScheduleRecords::adopt(const ScheduleBook &next) {
  const OlderScheduleRecords before = older_;
  previous_ = book_;
  book_ = next;
  generation_ = issued_;
  older_ = older_records_of(book_);
  for (size_t i = 0; i < OLDER_RECORD_COUNT; i++)
    if (!same_older_record(i, before, older_)) copies_behind_ |= static_cast<uint8_t>(1u << i);
  copies_in_step_ = copies_behind_ == 0;
}
}  // namespace esphome::hatch_plus
