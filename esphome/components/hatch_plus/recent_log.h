#pragma once
// "Recent": the last RECENT_COUNT things that happened, in memory only. Owns the ring of lines and nothing else: it
// must not know the clocks (the caller gives both times) or who is asking.

#include "routine.h"
#include <cstdarg>
#include <cstdio>
#include <vector>

namespace esphome::hatch_plus {
class RecentLog {
 public:
  // `up_s`: seconds since the start. `wall_s`: seconds since 1970, 0 while the clock is not known.
  void add(uint32_t up_s, uint32_t wall_s, const char *who, const char *fmt, va_list args) {
    auto &e = events_[head_];
    e = RecentEvent{};
    e.up_s = up_s;
    e.wall_s = wall_s;
    vsnprintf(e.what, sizeof(e.what), fmt, args);
    snprintf(e.who, sizeof(e.who), "%s", who != nullptr ? who : "");
    head_ = (head_ + 1) % RECENT_COUNT;
    if (size_ < RECENT_COUNT) size_++;
  }
  std::vector<RecentEvent> newest_first() const {
    std::vector<RecentEvent> out;
    out.reserve(size_);
    for (size_t i = 0; i < size_; i++) out.push_back(events_[(head_ + RECENT_COUNT - 1 - i) % RECENT_COUNT]);
    return out;
  }

 private:
  RecentEvent events_[RECENT_COUNT]{};
  size_t head_{0}, size_{0};
};
}  // namespace esphome::hatch_plus
