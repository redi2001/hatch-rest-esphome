#include "esphome/components/hatch_plus_power/hardware_id.h"
#include <cassert>
#include <string>
#include <vector>

using namespace esphome::hatch_plus_power;

// A board whose divider gives `on_mv` with the ID line on and `off_mv` with it off.
struct Board {
  int32_t off_mv = 140, on_mv = 850;
  bool line_on = true;  // as a board left it at power-on: the reading must not depend on it
  int fail_line_at = -1, line_calls = 0;
  bool adc_ok = true, stuck = false;
  std::vector<std::string> steps;
  bool line(bool on) {
    steps.push_back(on ? "on" : "off");
    if (line_calls++ == fail_line_at) return false;
    if (!stuck) line_on = on;
    return true;
  }
  int millivolts() {
    steps.push_back("read");
    if (!adc_ok) return -1;
    return line_on ? on_mv : off_mv;
  }
  void wait(unsigned ms) {
    assert(ms >= 5);
    steps.push_back("wait");
  }
};

int main() {
  // The three boards seen, at the middle and at both ends of their rows (the rows as the original has them).
  struct Row { int32_t low, high; int id; const char *text; };
  for (Row row : {Row{1518, 1782, 0, "8.0.0"}, Row{1111, 1375, 1, "8.0.1"}, Row{720, 984, 2, "8.0.2"}}) {
    for (int32_t mv : {row.low, (row.low + row.high) / 2, row.high}) {
      Board board; board.on_mv = mv;
      HardwareIdReading r = read_hardware_id(board);
      assert(r.problem == HARDWARE_ID_READ && r.id == row.id && r.on_mv == mv && r.off_mv == 140);
      assert(hardware_version_text(r) == row.text);
      assert(!board.line_on && !r.line_left_on);
    }
    // Just outside a row is no board the table knows.
    assert(hardware_id_from(140, row.low - 1) == HARDWARE_ID_UNKNOWN && hardware_id_from(140, row.high + 1) == HARDWARE_ID_UNKNOWN);
  }
  // The rest of the first table.
  assert(hardware_id_from(0, 150) == 4 && hardware_id_from(0, 450) == 3 && hardware_id_from(0, 2057) == 7);
  assert(hardware_id_from(0, 2448) == 6 && hardware_id_from(0, 2850) == 5);
  // "Below 3000 mV" with the line on picks the first table; from 3000 mV on it is the second table, looked up by the
  // reading with the line OFF (rows as read from the Rest+ image, 2026-11-22).
  assert(hardware_id_from(900, 2999) == HARDWARE_ID_UNKNOWN);
  struct Off { int32_t low, high; int id; };
  for (Off row : {Off{18, 282, 8}, Off{2727, 2991, 9}, Off{2334, 2598, 10}, Off{1952, 2216, 11}, Off{1154, 1418, 13},
                  Off{772, 1036, 14}, Off{379, 643, 15}}) {
    for (int32_t mv : {row.low, (row.low + row.high) / 2, row.high}) assert(hardware_id_from(mv, 3000) == row.id);
    assert(hardware_id_from(row.low - 1, 3100) == HARDWARE_ID_SECOND_TABLE);
    assert(hardware_id_from(row.high + 1, 3100) == HARDWARE_ID_SECOND_TABLE);
  }
  {  // A whole reading of a second-table board; two-digit IDs are written out.
    Board board; board.on_mv = 3120; board.off_mv = 900;
    HardwareIdReading r = read_hardware_id(board);
    assert(r.problem == HARDWARE_ID_READ && r.id == 14 && hardware_version_text(r) == "8.0.14");
  }
  {  // ID 9 has the two readings close together by design: it is still read.
    Board board; board.on_mv = 3010; board.off_mv = 2980;
    HardwareIdReading r = read_hardware_id(board);
    assert(r.problem == HARDWARE_ID_READ && r.id == 9 && hardware_version_text(r) == "8.0.9");
  }
  {  // The place where an ID 12 would be: the original has no such row (it answers with a copy of 11 whose range was
     // not read), so nothing is made up.
    Board board; board.on_mv = 3120; board.off_mv = 1700;
    HardwareIdReading r = read_hardware_id(board);
    assert(r.problem == HARDWARE_ID_READ && r.id == HARDWARE_ID_SECOND_TABLE);
    assert(hardware_version_text(r) == "8.0.x (ID 8-15: 1700 mV off, 3120 mV on)");
  }
  {  // Between two rows: the readings are shown, no version is made up.
    Board board; board.on_mv = 1450;
    HardwareIdReading r = read_hardware_id(board);
    assert(r.problem == HARDWARE_ID_READ && r.id == HARDWARE_ID_UNKNOWN);
    assert(hardware_version_text(r) == "8.0.? (140 mV off, 1450 mV on)");
  }
  {  // The order is the original's: off, read, on, read, off.
    Board board;
    read_hardware_id(board);
    assert(board.steps == std::vector<std::string>({"off", "wait", "read", "on", "wait", "read", "off"}));
  }
  {  // The line cannot be set at all: nothing is switched on and nothing is read.
    Board board; board.fail_line_at = 0; board.line_on = false;
    HardwareIdReading r = read_hardware_id(board);
    assert(r.problem == HARDWARE_ID_LINE_FAILED && board.steps == std::vector<std::string>({"off"}));
    assert(hardware_version_text(r) == "not read");
  }
  {  // Switching it on fails: it is still switched off afterwards, and no version is given.
    Board board; board.fail_line_at = 1;
    HardwareIdReading r = read_hardware_id(board);
    assert(r.problem == HARDWARE_ID_LINE_FAILED && r.id == HARDWARE_ID_UNKNOWN && !r.line_left_on);
    assert(board.steps.back() == "off" && hardware_version_text(r) == "not read");
  }
  {  // Switching it off again fails once: tried again.
    Board board; board.fail_line_at = 2;
    HardwareIdReading r = read_hardware_id(board);
    assert(r.problem == HARDWARE_ID_READ && r.id == 2 && !r.line_left_on && !board.line_on && board.line_calls == 4);
  }
  {  // The voltage cannot be read.
    Board board; board.adc_ok = false;
    HardwareIdReading r = read_hardware_id(board);
    assert(r.problem == HARDWARE_ID_ADC_FAILED && r.id == HARDWARE_ID_UNKNOWN && !board.line_on);
  }
  {  // The line reports "set" but nothing changes at the divider: not taken for the board of the lowest row (ID 4).
    Board board; board.stuck = true; board.line_on = false;
    HardwareIdReading r = read_hardware_id(board);
    assert(r.problem == HARDWARE_ID_NO_STEP && r.id == HARDWARE_ID_UNKNOWN);
    assert(hardware_version_text(r) == "not read (the ID line reads 140 mV off and 140 mV on)");
  }
  return 0;
}
