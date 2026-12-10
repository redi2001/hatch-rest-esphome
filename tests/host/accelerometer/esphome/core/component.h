#pragma once
#include <cstdint>
namespace esphome { inline uint32_t clock_ms = 0; inline uint32_t millis() { return clock_ms; }
class PollingComponent { public: virtual ~PollingComponent()=default; virtual void update(){}; virtual void loop(){}; virtual void dump_config(){}; virtual void on_shutdown(){}; }; }
