#pragma once
#include <cstdint>
namespace esphome {
inline uint32_t mock_now_ms = 0;
inline uint32_t millis() { return mock_now_ms; }
}  // namespace esphome
