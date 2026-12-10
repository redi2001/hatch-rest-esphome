#pragma once

#include <cstdint>

namespace esphome::hatch_plus {

enum class LocalMode : uint8_t { MANUAL, WINDOW, ACTIVE, IDLE };

struct LocalRule {
  LocalMode mode{LocalMode::MANUAL};
  uint8_t days{127};
  uint16_t start{0};
  uint16_t end{0};
};

constexpr uint32_t LOCAL_SETTINGS_VERSION = 1;
constexpr uint32_t LOCAL_SETTINGS_KEY = 0x484c4331;  // HLC1

struct LocalSettings {
  uint32_t version{LOCAL_SETTINGS_VERSION};
  LocalRule clock{};
  LocalRule lock{};
  uint8_t clock_24h{0};
  uint8_t alarms_enabled{1};
};

inline bool valid_local_rule(const LocalRule &rule) {
  return rule.mode <= LocalMode::IDLE && rule.days > 0 && rule.days <= 127 &&
         rule.start < 1440 && rule.end < 1440 &&
         (rule.mode != LocalMode::WINDOW || rule.start != rule.end);
}

inline bool assign_local_rule(LocalRule &rule, int mode, int days, int start, int end) {
  if (mode < 0 || mode > static_cast<int>(LocalMode::IDLE) || days < 1 || days > 127 ||
      start < 0 || start >= 1440 || end < 0 || end >= 1440) return false;
  const LocalRule candidate{static_cast<LocalMode>(mode), static_cast<uint8_t>(days),
                            static_cast<uint16_t>(start), static_cast<uint16_t>(end)};
  if (!valid_local_rule(candidate)) return false;
  rule = candidate;
  return true;
}

inline bool valid_local_settings(const LocalSettings &settings) {
  return settings.version == LOCAL_SETTINGS_VERSION && settings.clock_24h <= 1 && settings.alarms_enabled <= 1 &&
         valid_local_rule(settings.clock) && valid_local_rule(settings.lock) && settings.lock.mode != LocalMode::IDLE;
}

inline bool local_window_active(const LocalRule &rule, int day, int minute) {
  if (day < 1 || day > 7 || minute < 0 || minute >= 1440) return false;
  const bool today = (rule.days & (1u << (day - 1))) != 0;
  if (rule.start < rule.end) return today && minute >= rule.start && minute < rule.end;
  const bool yesterday = (rule.days & (1u << ((day + 5) % 7))) != 0;
  return (today && minute >= rule.start) || (yesterday && minute < rule.end);
}

inline bool show_local_clock(const LocalRule &rule, int day, int minute, bool active) {
  switch (rule.mode) {
    case LocalMode::WINDOW:
      // Show the missing-time indication until a time source is available.
      return day == 0 || local_window_active(rule, day, minute);
    case LocalMode::ACTIVE: return active;
    case LocalMode::IDLE: return !active;
    default: return true;
  }
}

inline bool local_child_lock(const LocalRule &rule, int day, int minute, bool active, bool manual) {
  return manual || (rule.mode == LocalMode::ACTIVE && active) ||
         (rule.mode == LocalMode::WINDOW && local_window_active(rule, day, minute));
}

}  // namespace esphome::hatch_plus
