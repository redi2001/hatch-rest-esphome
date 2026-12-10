#pragma once
#include <cstdint>
#include <cstdio>
#include <string>

// The board's hardware ID, worked out the way the original does at every start (its hal_check_riot_hardware): the
// "ID out" line (expander P1_3) feeds a resistor divider that ADC1 channel 7 (GPIO35) reads, once with the line off
// and once with it on. An "on" reading below 3000 mV is looked up in a table of IDs 0-7; otherwise the "off" reading
// is looked up in a second table of IDs 8-15. The version the original reports is major.minor.id, with major 8 on a
// Rest+ and minor always 0; 8.0.0, 8.0.1 and 8.0.2 are the ones seen.
//
// Both tables are as read from the Rest+ image (7.1.649, 2026-11-22); the first agrees row for row with the one in
// docs/hardware-map.md, read earlier from the Rest image. The second table has no row for ID 12: its root node is a
// second copy of ID 11, whose range was not read, so a board there shows as "ID 8-15" with its voltages. No board
// of the second table has been seen.
//
// The major is not sensed. The original reads it from three strap pins, two of which are this firmware's second I2C
// bus; this firmware is built for the Rest+ only, so it says 8.
namespace esphome::hatch_plus_power {
struct HardwareIdRange {
  uint16_t low, high;
  int8_t id;
};
inline constexpr HardwareIdRange HARDWARE_ID_ON_TABLE[] = {
    {18, 282, 4},     {318, 582, 3},    {720, 984, 2},    {1111, 1375, 1},
    {1518, 1782, 0},  {1925, 2189, 7},  {2316, 2580, 6},  {2718, 2982, 5}};
// IDs 8-15, looked up by the reading with the line OFF, when the reading with it on is 3000 mV or more.
inline constexpr HardwareIdRange HARDWARE_ID_OFF_TABLE[] = {
    {18, 282, 8},     {379, 643, 15},   {772, 1036, 14},  {1154, 1418, 13},
    {1952, 2216, 11}, {2334, 2598, 10}, {2727, 2991, 9}};
inline constexpr int HARDWARE_ID_UNKNOWN = -1, HARDWARE_ID_SECOND_TABLE = -2;
inline constexpr int HARDWARE_MAJOR = 8;
inline constexpr int32_t HARDWARE_ID_ON_LIMIT_MV = 3000;
// A line that did not switch reads the same both times. The lowest row of the first table (18-282 mV, ID 4) cannot
// be told from that, so first-table readings this close together are not looked up. (A board of the second table
// can have the two close together by design: ID 9 is 2727-2991 mV off and 3000 mV or more on.)
inline constexpr int32_t HARDWARE_ID_MIN_STEP_MV = 60;
inline constexpr unsigned HARDWARE_ID_SETTLE_MS = 10;

// The ID for the two readings: 0-15, HARDWARE_ID_SECOND_TABLE for a board of the second table that fits none of its
// known rows, HARDWARE_ID_UNKNOWN for one of the first table that fits none. (The original gives 0 for both.)
inline int hardware_id_from(int32_t off_mv, int32_t on_mv) {
  if (on_mv >= HARDWARE_ID_ON_LIMIT_MV) {
    for (const auto &row : HARDWARE_ID_OFF_TABLE)
      if (off_mv >= row.low && off_mv <= row.high) return row.id;
    return HARDWARE_ID_SECOND_TABLE;
  }
  for (const auto &row : HARDWARE_ID_ON_TABLE)
    if (on_mv >= row.low && on_mv <= row.high) return row.id;
  return HARDWARE_ID_UNKNOWN;
}

enum HardwareIdProblem : uint8_t {
  HARDWARE_ID_READ = 0,
  HARDWARE_ID_LINE_FAILED = 1,  // the ID line could not be set (the expander did not answer, or did not take it)
  HARDWARE_ID_ADC_FAILED = 2,   // the line was switched, a voltage could not be read
  HARDWARE_ID_NO_STEP = 3,      // both readings are the same: the line did not reach the divider
};
struct HardwareIdReading {
  int id = HARDWARE_ID_UNKNOWN;
  int32_t off_mv = -1, on_mv = -1;  // -1: not read
  HardwareIdProblem problem = HARDWARE_ID_LINE_FAILED;
  bool line_left_on = false;
};

// One reading. IO: line(on) sets the ID line and returns true once its output reads back as asked; millivolts()
// returns the calibrated reading, or a negative number when it could not be read; wait(ms) waits.
// Off, read, on, read, off: the original's order. The line is switched off again whatever went wrong after it was
// (or may have been) switched on.
template<class IO> HardwareIdReading read_hardware_id(IO &io) {
  HardwareIdReading r;
  if (!io.line(false)) return r;  // nothing was switched on
  io.wait(HARDWARE_ID_SETTLE_MS);
  r.off_mv = io.millivolts();
  const bool on = io.line(true);
  if (on) {
    io.wait(HARDWARE_ID_SETTLE_MS);
    r.on_mv = io.millivolts();
  }
  bool off = false;
  for (int attempt = 0; attempt < 3 && !off; attempt++) off = io.line(false);
  r.line_left_on = !off;
  if (!on) return r;
  if (r.off_mv < 0 || r.on_mv < 0) {
    r.problem = HARDWARE_ID_ADC_FAILED;
    return r;
  }
  const int32_t step = r.on_mv > r.off_mv ? r.on_mv - r.off_mv : r.off_mv - r.on_mv;
  if (r.on_mv < HARDWARE_ID_ON_LIMIT_MV && step < HARDWARE_ID_MIN_STEP_MV) {
    r.problem = HARDWARE_ID_NO_STEP;
    return r;
  }
  r.problem = HARDWARE_ID_READ;
  r.id = hardware_id_from(r.off_mv, r.on_mv);
  return r;
}

// What a person is shown: "8.0.2"; or what was read when it stands for no known board.
inline std::string hardware_version_text(const HardwareIdReading &r) {
  char text[72];
  if (r.problem == HARDWARE_ID_LINE_FAILED || r.problem == HARDWARE_ID_ADC_FAILED)
    snprintf(text, sizeof(text), "not read");
  else if (r.problem == HARDWARE_ID_NO_STEP)
    snprintf(text, sizeof(text), "not read (the ID line reads %d mV off and %d mV on)", int(r.off_mv), int(r.on_mv));
  else if (r.id >= 0)
    snprintf(text, sizeof(text), "%d.0.%d", HARDWARE_MAJOR, r.id);
  else if (r.id == HARDWARE_ID_SECOND_TABLE)
    snprintf(text, sizeof(text), "%d.0.x (ID 8-15: %d mV off, %d mV on)", HARDWARE_MAJOR, int(r.off_mv), int(r.on_mv));
  else
    snprintf(text, sizeof(text), "%d.0.? (%d mV off, %d mV on)", HARDWARE_MAJOR, int(r.off_mv), int(r.on_mv));
  return text;
}
}  // namespace esphome::hatch_plus_power
