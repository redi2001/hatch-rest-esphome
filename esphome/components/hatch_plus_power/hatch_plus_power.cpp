#include "driver/gpio.h"
#include "hatch_plus_power.h"
#include "runtime_adapter.h"
#include "adc_idf_adapter.h"
#include "hardware_id.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include <cmath>
#include <cstdio>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "pwm_output_state.h"
#include "driver/ledc.h"
#include "soc/ledc_struct.h"
#ifdef USE_WIFI
#include "esphome/components/wifi/wifi_component.h"
#endif

namespace esphome::hatch_plus_power {
static const char *const TAG = "hatch_plus_power";

// The shown battery level across a restart (battery_display.h), in memory a restart leaves alone. A power-on (the
// supply was gone, or the chip was held in reset) leaves nothing of use there.
static RTC_NOINIT_ATTR BatteryMemory rtc_battery;
BatteryDisplay HatchPlusPower::make_battery_display_() {
  const auto reason = esp_reset_reason();
  BatteryDisplay display;
  display.attach(&rtc_battery, reason != ESP_RST_POWERON && reason != ESP_RST_EXT && reason != ESP_RST_UNKNOWN);
  return display;
}

void HatchPlusPower::setup() {
  if (!power_bus_) {
    ESP_LOGE(TAG, "Power peripherals require their shared bus1 owner");
    mark_failed(); return;
  }
  bus_ = std::make_unique<Bus>(*power_bus_);
  rest_board_ = detect_rest_board_();
  if (rest_board_) {
    // A Hatch Rest: no battery, no power chip, no wireless charger. Only the two load enables on the expander are
    // looked after (night-light driver, amplifier); everything about power sources and charging stays off.
    ESP_LOGW(TAG, "Hatch Rest board found (no power chip): light and amplifier enables only");
    if (!allow_control_) return;
    if (!light_ || !player_ || !speaker_) { mark_failed(); return; }
    loads_ = std::make_unique<LoadRegisterTransport<hatch_expander::HatchExpander>>(*expander_, LoadExpander::AW9110B);
    if (loads_->initialize()) ESP_LOGW(TAG, "Power output initialization failed; continuing");
    load_.amp_initialized = 1;
    amplifier_request(load_, 0, *this);
    led_second_tick_ = tick();
    return;
  }
  capture_boot_snapshot_();  // Reads only, and before anything below resets or writes the GreenPAK.
  if (!allow_control_) {
    ESP_LOGW(TAG, "DIAGNOSTICS ONLY: power control disabled");
    return;
  }
  if (!light_ || !player_ || !speaker_ || !display_ || pwm_channels_.size() != 4) {
    ESP_LOGE(TAG, "Power control requires light, player, speaker, display and four PWM channels");
    mark_failed(); return;
  }
  loads_ = std::make_unique<LoadRegisterTransport<hatch_expander::HatchExpander>>(*expander_, LoadExpander::AW9110B);
  boot_ = std::make_unique<GreenPakBootTransport<Bus,HatchPlusPower>>(*bus_, *this, found_, allow_control_, allow_nvm_programming_);
  adc_.adc_width(12); adc_.characterize(0, 3, 12, 1100); adc_.adc_attenuation(3, 3);
  if (!adc_.ready()) { owner_fault_ = true; fault_causes_ |= FAULT_ADC_SETUP; ESP_LOGW(TAG, "Boot ADC configuration reported an error; continuing stock initialization"); }
  const int boot_raw = adc_.raw(3);
  if (boot_raw < 0) { owner_fault_ = true; fault_causes_ |= FAULT_SUPPLY_READ; ESP_LOGW(TAG, "Boot ADC returned %d; retaining stock calibration input", boot_raw); }
  const uint32_t boot_calibrated = adc_.calibrate(static_cast<uint32_t>(boot_raw));
  if (boot_raw >= 0) boot_rail_mv_ = boot_calibrated * 5U / 3U;  // Diagnostic only; same 25/15 scale as adc_sample()
  greenpak_boot(allow_control_, boot_calibrated, *boot_);
  if (boot_->last_error()) { owner_fault_ = true; fault_causes_ |= FAULT_CHIP_START; ESP_LOGW(TAG, "GreenPAK boot reported %d (NVM denied=-101); continuing with existing configuration, NOT verified safe", boot_->last_error()); }
  if (found_ == 2) { owner_fault_ = true; fault_causes_ |= FAULT_CHIP_MISSING; ESP_LOGW(TAG, "GreenPAK not found; register operations remain unavailable"); }
  runtime_ = std::make_unique<Runtime>(*bus_, greenpak_address(found_), adc_, *this, tick());
  runtime_->set_available(found_ != 2);
  runtime_->initialize();
  if (!adc_.ready()) { owner_fault_ = true; fault_causes_ |= FAULT_ADC_SETUP; ESP_LOGW(TAG, "ADC configuration reported an error; continuing stock power task"); }
  if (init_failed_) { owner_fault_ = true; fault_causes_ |= FAULT_CHIP_FIRST_WRITE; ESP_LOGW(TAG, "GreenPAK initialization write failed; continuing stock power task"); }
  // The recovered cold-boot table configures both power outputs low. Keep the
  // stock software cache defaults even when the bus reports a startup failure.
  if (loads_->initialize()) { owner_fault_ = true; fault_causes_ |= FAULT_OUTPUTS_SETUP; ESP_LOGW(TAG, "Power output initialization failed; continuing stock power task"); }
  load_.amp_initialized = 1;
  amplifier_request(load_, 0, *this);
  led_second_tick_ = tick();
  ESP_LOGW(TAG, "Experimental local power control initialized; no stock audio/UI parity claimed");
  read_hardware_id_();
}

// The board's hardware version (8.0.0, 8.0.1, 8.0.2 ...), read once after the start the way the original reads it at
// every start: the ID line (expander P1_3) off, a reading of ADC1 channel 7 (GPIO35), the line on, a second reading,
// the line off again. See hardware_id.h. It tells Home Assistant which board a unit is; nothing in this firmware acts
// on it. Only done when a config asks for the version or the voltage: without them the line is never touched.
// The expander may not answer yet at the start: tried again every 3 s, ten times in all.
void HatchPlusPower::read_hardware_id_() {
  if (!hardware_version_ && !hardware_id_voltage_) return;
  static constexpr uint8_t ID_OUT_PIN = 11, ID_ADC_CHANNEL = 7, ATTENUATION_12_DB = 3, ATTEMPTS = 10;
  struct IO {
    HatchPlusPower &owner;
    bool output = false;
    bool line(bool on) {
      if (!output) owner.expander_->pin_mode(ID_OUT_PIN, gpio::FLAG_OUTPUT);  // as the original has it
      output = true;
      if (owner.expander_->write_output_pin_status(ID_OUT_PIN, on)) return false;
      bool level = !on;
      return owner.expander_->read_output_pin_status(ID_OUT_PIN, level) == 0 && level == on;
    }
    int millivolts() {
      uint32_t sum = 0;
      for (int i = 0; i < 8; i++) {
        const int raw = owner.adc_.raw(ID_ADC_CHANNEL);
        if (raw < 0) return -1;
        sum += uint32_t(raw);
      }
      return int(owner.adc_.calibrate(sum / 8));
    }
    void wait(unsigned ms) { esphome::delay(ms); }
  } io{*this};
  HardwareIdReading reading;
  if (adc_.characterized() && adc_.extra_channel(ID_ADC_CHANNEL, ATTENUATION_12_DB)) reading = read_hardware_id(io);
  else reading.problem = HARDWARE_ID_ADC_FAILED;
  hardware_id_attempts_++;
  if (reading.line_left_on) ESP_LOGW(TAG, "The hardware ID line could not be switched off again");
  if (reading.problem == HARDWARE_ID_LINE_FAILED && hardware_id_attempts_ < ATTEMPTS) {
    set_timeout("hardware-id", 3000, [this]() { read_hardware_id_(); });
    return;
  }
  const std::string text = hardware_version_text(reading);
  if (reading.problem == HARDWARE_ID_READ && reading.id >= 0)
    ESP_LOGI(TAG, "Hardware %s (ID line: %d mV off, %d mV on)", text.c_str(), int(reading.off_mv), int(reading.on_mv));
  else
    ESP_LOGW(TAG, "Hardware version %s (problem %u, ID line: %d mV off, %d mV on, %u attempt(s))", text.c_str(),
             unsigned(reading.problem), int(reading.off_mv), int(reading.on_mv), unsigned(hardware_id_attempts_));
  if (hardware_version_) hardware_version_->publish_state(text);
  if (hardware_id_voltage_) hardware_id_voltage_->publish_state(reading.on_mv >= 0 ? float(reading.on_mv) : NAN);
}

uint32_t HatchPlusPower::tick() { return uint32_t(esp_timer_get_time() / 1000); }
void HatchPlusPower::delay(unsigned ticks) {
  if (ticks == 10000) { quiet_start_ = tick(); quiet_ticks_ = ticks; }
  else vTaskDelay(pdMS_TO_TICKS(ticks) ? pdMS_TO_TICKS(ticks) : 1);
}
int HatchPlusPower::lock() { if (app_locked_) return 0; app_locked_ = true; return 1; }
void HatchPlusPower::configure_virtual(unsigned, unsigned, unsigned reg, unsigned value) {
  const uint8_t data = value;
  if (found_ == 2 || !bus_->write(greenpak_address(found_), reg, &data, 1)) init_failed_ = owner_fault_ = true;
}
void HatchPlusPower::source_changed(unsigned label) {
  ESP_LOGD(TAG, "Power source %u", label);
  if (display_ && !preparing_) display_->show_text_overlay(label == 4 ? "base" : label == 1 ? "plug" : "batt", 3000);
}
int HatchPlusPower::reset_greenpak() {
  chip_reset_count_++;
  int result = boot_->reset();
  if (result < 0) { owner_fault_ = true; fault_causes_ |= FAULT_CHIP_RESET; }
  runtime_->set_address(greenpak_address(found_));
  runtime_->set_available(found_ != 2);
  return result;
}
void HatchPlusPower::display(bool reset) {
  // Refresh while the hardware timer is active, above clock/source overlays.
  // A released preview expires even when no shutdown request was latched.
  power_hold_at_ = esphome::millis() | 1u;
  if (reset) long_power_hold_at_ = esphome::millis() | 1u;
  display_->show_text_overlay(reset ? "rSt" : "OFF", 3000);
}
void HatchPlusPower::power_button_held() { power_hold_at_ = esphome::millis() | 1u; }
void HatchPlusPower::prepare() {
  if (!preparing_) {
    preparing_ = true;
    light_->turn_off().perform();
    player_->make_call().set_command(media_player::MEDIA_PLAYER_COMMAND_STOP).perform();
    speaker_->finish();
  }
  amplifier_request(load_, 0, *this);
  led_request(load_, 0, *this);
}
void HatchPlusPower::state_shutdown(unsigned reason) {
  if (shutdown_reason_ != reason) {
    if (reason == 4) ESP_LOGW(TAG, "Timed power-button shutdown requested");
    else ESP_LOGW(TAG, "Local shutdown reason %u", reason);
  }
  shutdown_reason_ = reason;
  display_->show_text_overlay("", 0);
}
bool HatchPlusPower::prepare_power_off() {
  // What must be put away before the power goes: the original flushes its card here, this unmounts it (the card is
  // mounted for writing). Run on every try; the callbacks have to stand being called again.
  for (auto &callback : before_power_off_) callback();
  // The indicator owner is suspended during preparation. Use the same bus and
  // discovered address, preserving every bit outside the three indicator fields.
  if (!bus_ || found_ == 2) return false;
  GreenPakRegisterTransport<Bus> registers(*bus_, greenpak_address(found_));
  bool ok = true;
  for (uint16_t field : {0x192, 0x198, 0x1a4})
    if (!registers.write_bits(field, 6, 0x11)) ok = false;
  if (!ok && !indicator_blank_failed_)
    ESP_LOGW(TAG, "Indicator blanking failed; continuing power-off for battery protection");
  indicator_blank_failed_ = !ok;
  return ok;
}
void HatchPlusPower::power_off_result(bool ok) {
  if (!ok) {
    if (!power_off_failed_) ESP_LOGW(TAG, "Final power-off transaction failed; keeping WiFi available for retry");
    power_off_failed_ = true;
    owner_fault_ = true;
    fault_causes_ |= FAULT_POWER_OFF_WRITE;
    return;
  }
  power_off_failed_ = false;
  if (!power_off_committed_) {
    power_off_committed_ = true;
    ESP_LOGW(TAG, "GreenPAK power-off committed");
#ifdef USE_WIFI
    if (wifi::global_wifi_component != nullptr && !wifi::global_wifi_component->is_disabled()) {
      wifi::global_wifi_component->disable();
      wifi_disabled_for_power_off_ = true;
    }
#endif
  }
}
void HatchPlusPower::drain_logs() { fflush(stdout); fflush(stderr); }
void HatchPlusPower::external_critical() { ESP_LOGW(TAG, "Critical battery on external charger"); }
void HatchPlusPower::service(uint32_t, uint32_t) {
  // Non-power stock slots are intentionally omitted. ESPHome schedules those
  // unrelated services itself; only the recovered power schedule is reproduced.
}
void HatchPlusPower::update(unsigned group, bool ok) {
  if (!ok) { owner_fault_ = true; fault_causes_ |= FAULT_LOAD_WRITE; status_set_warning(); ESP_LOGW(TAG, "Load group %u write failed", group); }
}
void HatchPlusPower::periodic() { if (preparing_ && !shutdown_reason_) display(false); }
bool HatchPlusPower::led_busy() {
  for (uint8_t channel : pwm_channels_)
    if (pwm_output_busy(channel)) return true;
  return false;
}

// Diagnostic, reads only. See the note at capture_boot_snapshot_() in the header.
void HatchPlusPower::capture_boot_snapshot_() {
  for (uint8_t address : {uint8_t(0x10), uint8_t(0x08)}) {
    if (bus_->read(address, 0x74, boot_status_, sizeof(boot_status_)) &&
        bus_->read(address, 0x8c, boot_reference_, sizeof(boot_reference_))) {
      boot_snapshot_valid_ = true;
      boot_snapshot_address_ = address;
      boot_virtual_ = boot_status_[6];
      return;
    }
  }
}
void HatchPlusPower::log_diagnostics_() {
  const uint32_t now = tick();
  if (!bus_ || uint32_t(now - diagnostics_tick_) < 15000) return;
  diagnostics_tick_ = now;
  auto code = [](const uint8_t *r) { return unsigned(((unsigned(r[0]) | (unsigned(r[1]) << 8)) >> 2) & 0x3f); };
  if (boot_snapshot_valid_) {
    const uint8_t *b = boot_status_;
    ESP_LOGD(TAG, "Power diag, at power-on: 74..7B=%02X %02X %02X %02X %02X %02X %02X %02X ref=%u rail=%u mV (addr 0x%02X)",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], code(boot_reference_), unsigned(boot_rail_mv_), boot_snapshot_address_);
  } else {
    ESP_LOGD(TAG, "Power diag, at power-on: GreenPAK did not answer");
  }
  uint8_t live[8]{}, ref[2]{};
  const uint8_t address = (allow_control_ && found_ != 2) ? greenpak_address(found_) : (boot_snapshot_valid_ ? boot_snapshot_address_ : uint8_t(0x10));
  if (bus_->read(address, 0x74, live, sizeof(live)) && bus_->read(address, 0x8c, ref, sizeof(ref))) {
    unsigned charge = 255, flags = 0, temperature = 0, index = 255;
    if (runtime_) {
      const auto &s = runtime_->controller().task_state();
      charge = s.charge.state; flags = s.source.flags; temperature = s.thermal.average; index = s.battery.comparator_index;
    }
    ESP_LOGD(TAG, "Power diag, now:         74..7B=%02X %02X %02X %02X %02X %02X %02X %02X ref=%u | charge state %u, source flags %02X, temp %u, comparator index %u",
             live[0], live[1], live[2], live[3], live[4], live[5], live[6], live[7], code(ref), charge, flags, temperature, index);
    // 0x7A holds the two charge-level bits (0x08, 0x10) and the lockout bit (0x20), as the chip has them now.
    if (charge_register_) charge_register_->publish_state(live[6]);
    // Bit 0x3B7: the latch that keeps the unit powered from its battery. Neither this firmware nor the original acts
    // on it at a normal start; shown so that a unit that would die when lifted off its power can be seen beforehand.
    if (power_latch_) power_latch_->publish_state((live[2] & 0x80) != 0);
  }
}

// The original firmware tells its two boards apart by three pins, read with their pull-downs on: on a Rest+ they carry
// the second I2C bus and its outside pull-ups hold them high; on a Rest (status lights there) all three read low.
// Anything but all-low counts as a Rest+, as in the original. Reading does not disturb the bus.
bool HatchPlusPower::detect_rest_board_() {
  static constexpr gpio_num_t PINS[] = {GPIO_NUM_13, GPIO_NUM_32, GPIO_NUM_23};
  int high = 0;
  for (auto pin : PINS) {
    gpio_input_enable(pin);
    gpio_set_pull_mode(pin, GPIO_PULLDOWN_ONLY);
  }
  esphome::delay(5);
  for (auto pin : PINS) high += gpio_get_level(pin);
  for (auto pin : PINS) gpio_set_pull_mode(pin, GPIO_FLOATING);
  ESP_LOGI(TAG, "Board pins 13/32/23: %d of 3 high", high);
  return high == 0;
}

void HatchPlusPower::loop() {
  if (!rest_board_) log_diagnostics_();
  if (!allow_control_ || stopped_ || is_failed() || (!runtime_ && !rest_board_)) return;
  uint32_t now = tick();
  if (quiet_ticks_) {
    if (uint32_t(now - quiet_start_) < quiet_ticks_) return;
    quiet_ticks_ = 0;
  }
  if (amp_timer_active_ && uint32_t(now - amp_timer_tick_) >= 3000) {
    amp_timer_active_ = false; amplifier_timer(load_, *this);
  }
  if (uint32_t(now - led_second_tick_) >= 1000) {
    led_second_tick_ = now; led_second(load_, *this);
  }
  if (!preparing_) {
    const bool playing = player_->state == media_player::MEDIA_PLAYER_STATE_PLAYING ||
                         player_->state == media_player::MEDIA_PLAYER_STATE_ANNOUNCING;
    if (!speaker_->is_running()) speaker_ready_ = false;
    else if (!speaker_ready_) { speaker_ready_ = true; speaker_ready_tick_ = now; }
    const bool amp = playing && speaker_ready_ && uint32_t(now - speaker_ready_tick_) >= 30;
    const bool lit = light_->current_values.is_on();
    if (!desired_initialized_ || amp != desired_amp_ || bool(load_.amp_enabled) != amp) {
      const int amp_result = amplifier_request(load_, amp, *this);
      if (amp_result == 0) desired_amp_ = amp;
      else amp_request_failed_(amp_result);
    }
    if (!desired_initialized_ || lit != desired_led_ || bool(load_.led_enabled) != lit) {
      led_request(load_, lit, *this); desired_led_ = lit;
    }
    desired_initialized_ = true;
  }
  if (!runtime_) return;   // a Rest: nothing more to look after
  if (runtime_->poll()) {
    const auto &s = runtime_->controller().task_state();
    // The core can cancel even after an attempted off transaction. If power
    // remains, follow that decision instead of retaining an owner-only latch.
    if (!s.shutdown.request) {
      if (preparing_) {
        display_->clear_overlay();
        // A successful off write normally removes power. If the hardware stays
        // alive and the core cancels, restore networking rather than strand it.
#ifdef USE_WIFI
        if (wifi_disabled_for_power_off_ && wifi::global_wifi_component != nullptr)
          wifi::global_wifi_component->enable();
#endif
      }
      preparing_ = false;
      shutdown_reason_ = 0;
      power_off_failed_ = false;
      power_off_committed_ = false;
      wifi_disabled_for_power_off_ = false;
      indicator_blank_failed_ = false;
    }
    const bool accepted = runtime_->last_result().report_accepted;
    // Acceptance is the stock reporting path, not proof of electrical validity.
    // What is shown (battery_display.h): on battery stock's rules on the core's decisions, while charging an
    // estimate. The indicator lights keep the core's figure.
    if (accepted)
      shown_percent_ = battery_display_.update(millis(), float(battery_curve_percent(uint16_t((s.battery.total >> 6) & 65535))),
                                               s.battery.decision, (s.source.flags & 5) != 0,
                                               runtime_->last_result().charge.chip_status == 2);
    // A step whose report was not accepted shows the last level, not "unknown" (battery_display.h says for how long).
    if (battery_percent_) battery_percent_->publish_state(battery_display_.published(millis()));
    if (battery_report_accepted_) battery_report_accepted_->publish_state(accepted);
    if (battery_report_age_) battery_report_age_->publish_state(runtime_->has_report() ? runtime_->report_age_ms() / 1000.0f : NAN);
    if (owner_fault_sensor_) owner_fault_sensor_->publish_state(owner_fault_);
    if (power_status_) power_status_->publish_state(s.status.published);
    // Telemetry runs after protection, never in place of it. Read failures only
    // invalidate exposed hardware states; stock controller caches stay intact.
    publish_hardware_status_();
    publish_charge_telemetry_();
  }
}

// What the charging logic sees and decides, as Home Assistant sensors: the charge state (0-8), the temperature index
// it compares with 60 and 79 (read on the pad only), the source flags (1 wired, 2 battery, 4 pad), the battery
// comparator's step and the voltage it stands for, whether a temperature latch holds the charge levels back, whether
// the charger chip reports charging, and counts since the start of state changes, rejected battery reports, resets of the power
// chip and failed writes. It reads the controller's state after a step and changes nothing that is switched.
// Until now these were in one debug log line every 15 s, so five units could not be watched.
void HatchPlusPower::publish_charge_telemetry_() {
  const auto &s = runtime_->controller().task_state();
  const auto &r = runtime_->last_result();
  if (last_charge_state_ != 255 && s.charge.state != last_charge_state_) charge_changes_count_++;
  last_charge_state_ = s.charge.state;
  if (r.sampled && !r.report_accepted) rejected_count_++;
  if (r.charge.transaction_failed) charge_failure_count_++;
  if (charge_state_) charge_state_->publish_state(s.charge.state);
  // Only on the base is the temperature read (through the chip that receives the base's power). Off it the average
  // keeps its last value, or the 0 it started with: that is not a reading, and is not published as one.
  if (charge_temperature_) charge_temperature_->publish_state((s.source.flags & 4) ? float(s.thermal.average) : NAN);
  if (power_source_flags_) power_source_flags_->publish_state(s.source.flags);
  if (battery_comparator_index_) battery_comparator_index_->publish_state(s.battery.comparator_index);
  if (battery_voltage_) battery_voltage_->publish_state(s.battery.initialized ? float(s.battery.total >> 6) : NAN);
  if (charge_thermal_latch_) charge_thermal_latch_->publish_state(s.charge.flag_9080 != 0 || s.charge.flag_907f != 0);
  // The charger chip says "charging" by holding its status line low (bit 0x3A8 reads 0; the original's own logs name it
  // so). A read that failed counts as "not charging", as it does for the charge levels.
  if (charger_charging_) charger_charging_->publish_state(r.charge.chip_status == 2);
  if (charge_state_changes_) charge_state_changes_->publish_state(charge_changes_count_);
  if (battery_reports_rejected_) battery_reports_rejected_->publish_state(rejected_count_);
  if (power_chip_resets_) power_chip_resets_->publish_state(chip_reset_count_);
  if (charge_write_failures_) charge_write_failures_->publish_state(charge_failure_count_);
  publish_health_();
}

void HatchPlusPower::amp_request_failed_(int result) {
  amp_watch_.failed();
  amp_last_error_ = result;
}

// Problems that used to leave no trace (health.h): the amplifier's enable not taking while sound plays, failed
// reads of the base's temperature (the charge logic counts them as heat), and what set Power Owner Fault.
// Called after each power step; it reads and reports, nothing more.
void HatchPlusPower::publish_health_() {
  const bool playing = player_->state == media_player::MEDIA_PLAYER_STATE_PLAYING ||
                       player_->state == media_player::MEDIA_PLAYER_STATE_ANNOUNCING;
  const bool wanted = !preparing_ && playing && speaker_->is_running();
  if (amp_watch_.update(wanted, load_.amp_enabled != 0, tick())) {
    if (amp_watch_.problem)
      ESP_LOGW(TAG, "The amplifier's enable does not take: sound is playing and the speaker stays silent (last error 0x%X, %u failed request(s))",
               unsigned(amp_last_error_), unsigned(amp_watch_.failures));
    else
      ESP_LOGI(TAG, "The amplifier's enable is back");
  }
  if (amplifier_problem_) amplifier_problem_->publish_state(amp_watch_.problem);
  if (amplifier_enable_failures_) amplifier_enable_failures_->publish_state(amp_watch_.failures);
  if (temperature_read_failures_) temperature_read_failures_->publish_state(runtime_->temperature_failures());
  if (fault_causes_sensor_ && fault_causes_ != fault_causes_published_) {
    fault_causes_published_ = fault_causes_;
    fault_causes_sensor_->publish_state(power_fault_text(fault_causes_));
  }
}

bool HatchPlusPower::set_indicator(uint8_t index, uint8_t state) {
  if (!indicators_ready() || index > 2 || state > 3) return false;
  static constexpr uint16_t fields[] = {0x192, 0x198, 0x1a4};
  static constexpr uint8_t codes[] = {0x11, 0x00, 0x17, 0x10};
  GreenPakRegisterTransport<Bus> registers(*bus_, greenpak_address(found_));
  return registers.write_bits(fields[index], 6, codes[state]);
}

float HatchPlusPower::indicator_battery_percent() const {
  if (!indicators_ready() || !runtime_->has_report()) return NAN;
  return runtime_->controller().task_state().battery.reported;
}

void HatchPlusPower::dump_config() {
  ESP_LOGCONFIG(TAG, "RIoT+ power control: %s", allow_control_ ? "EXPERIMENTAL enabled" : "disabled (diagnostics only)");
  ESP_LOGCONFIG(TAG, "GreenPAK NVM erase/program approval: %s", allow_nvm_programming_ ? "enabled (persistent hardware changes)" : "disabled");
  LOG_UPDATE_INTERVAL(this);
}

void HatchPlusPower::update() {
  if (this->stopped_ || this->allow_control_)
    return;
  publish_hardware_status_();
}

void HatchPlusPower::publish_hardware_status_() {
  hardware_status_valid_ = false;
  uint8_t data[3];
  // Diagnostics use the configured part only. Control uses the address already
  // discovered by the power owner; this read never probes, resets or writes.
  const uint8_t address = allow_control_ ? greenpak_address(found_) : 0x10;
  if ((allow_control_ && found_ == 2) ||
      !bus_ || !bus_->read(address, 0x74, data, sizeof(data))) {
    this->status_set_warning();
    if (this->status_74_ != nullptr)
      this->status_74_->publish_state(NAN);
    if (this->status_75_ != nullptr)
      this->status_75_->publish_state(NAN);
    if (this->status_76_ != nullptr)
      this->status_76_->publish_state(NAN);
    if (this->external_power_ != nullptr)
      this->external_power_->invalidate_state();
    if (this->wireless_voltage_ != nullptr)
      this->wireless_voltage_->invalidate_state();
    if (this->charge_enable_ != nullptr)
      this->charge_enable_->invalidate_state();
    return;
  }
  if (owner_fault_) this->status_set_warning();
  else this->status_clear_warning();
  const PowerStatus status{data[0], data[1], data[2]};
  hardware_status_valid_ = true;
  charging_enabled_with_power_ = status.charge_enable_logic() &&
      (status.external_power_present() || status.wireless_voltage_present());
  // Said when 74 or 75 changes, and for 76 (its low bits flicker at rest) at most once a minute. It was a log
  // line at every step: 80 of the 82 lines a resting unit wrote in a minute.
  static uint8_t said[3];
  static uint32_t said_tick = 0;
  static bool said_once = false;
  const uint32_t said_now = tick();
  if (!said_once || said[0] != data[0] || said[1] != data[1] ||
      (said[2] != data[2] && uint32_t(said_now - said_tick) >= 60000)) {
    said_once = true;
    said_tick = said_now;
    said[0] = data[0]; said[1] = data[1]; said[2] = data[2];
    ESP_LOGD(TAG, "GreenPAK RAM 74=%02X 75=%02X 76=%02X (read-only)", data[0], data[1], data[2]);
  }
  if (this->status_74_ != nullptr)
    this->status_74_->publish_state(data[0]);
  if (this->status_75_ != nullptr)
    this->status_75_->publish_state(data[1]);
  if (this->status_76_ != nullptr)
    this->status_76_->publish_state(data[2]);
  if (this->external_power_ != nullptr)
    this->external_power_->publish_state(status.external_power_present());
  if (this->wireless_voltage_ != nullptr)
    this->wireless_voltage_->publish_state(status.wireless_voltage_present());
  if (this->charge_enable_ != nullptr)
    this->charge_enable_->publish_state(status.charge_enable_logic());
}
}  // namespace esphome::hatch_plus_power
