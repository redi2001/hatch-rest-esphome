#pragma once

#include "esphome/core/component.h"
#include "esphome/components/hatch_expander/hatch_expander.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "power_status.h"
#include "battery_display.h"
#include "runtime_adapter.h"
#include "native_i2c_transport.h"
#include "esphome/components/i2c/i2c_bus.h"
#include "adc_idf_adapter.h"
#include "greenpak_boot_transport.h"
#include "load_register_transport.h"
#include "load_controller.h"
#include "health.h"
#include <functional>
#include <vector>
#include "esphome/components/light/light_state.h"
#include "esphome/components/media_player/media_player.h"
#include "esphome/components/speaker/speaker.h"
#include "esphome/components/hatch_display/hatch_display.h"
#include <memory>

namespace esphome::hatch_plus_power {

// Diagnostics by default. Experimental local control requires explicit allow_control.
class HatchPlusPower : public PollingComponent {
 public:
  void setup() override;
  void loop() override;
  void set_allow_control(bool value) { allow_control_ = value; }
  // Indicator calls share this owner's discovered device and main-loop transport.
  bool indicators_ready() const { return allow_control_ && found_ == 0 && runtime_ && !stopped_ && !preparing_ && !is_failed(); }
  bool set_indicator(uint8_t index, uint8_t state);
  float indicator_battery_percent() const;
  bool indicator_charging() const { return hardware_status_valid_ && charging_enabled_with_power_; }
  void set_allow_nvm_programming(bool value) { allow_nvm_programming_ = value; }
  void set_light(light::LightState *value) { light_ = value; }
  void set_speaker(speaker::Speaker *value) { speaker_ = value; }
  void set_player(media_player::MediaPlayer *value) { player_ = value; }
  void set_pwm_channels(const std::vector<uint8_t> &channels) { pwm_channels_ = channels; }
  void set_display(hatch_display::HatchDisplay *value) { display_ = value; }
  int variant() { return 2; }
  // Battery state and publication run on the ESPHome loop, with no competing writer.
  int battery_report_lock() { return 1; }
  void battery_report_unlock() {}
  bool disable_critical() { return false; }
  uint32_t tick();
  void delay(unsigned ticks);
  int lock();
  void unlock() { app_locked_ = false; }
  bool amplifier() { return amplifier_enabled(load_); }
  bool led_wait() { return leds_enabled(load_); }
  void configure_virtual(unsigned bus, unsigned chip, unsigned reg, unsigned value);
  void source_changed(unsigned label);
  int reset_greenpak();
  void display(bool reset);
  void power_button_held();
  // When the power button was last seen held past the power chip's five seconds (0 = never since the start).
  uint32_t long_power_hold_at() const { return long_power_hold_at_; }
  // When the power chip last reported its button held at all (from two seconds on, on any power source, told again
  // while it is held; also while the Hatch prepares to switch off); 0 before the first time. Travel mode's hold of
  // the bottom button does not count while this is recent. (A press shorter than the chip's two seconds is not
  // reported: the chip's raw button bit is not read.)
  uint32_t power_hold_at() const { return power_hold_at_; }
  // True on a Hatch Rest (no battery or power chip), found at the start from the board's own pins.
  bool rest_board() const { return rest_board_; }
  void prepare();
  void state_shutdown(unsigned reason);
  bool prepare_power_off();
  void power_off_result(bool ok);
  void drain_logs();
  void external_critical();
  void service(uint32_t index, uint32_t delta);
  // Load-controller IO uses physical output latch transport, never UI state.
  bool device() { return loads_ != nullptr; }
  int write(unsigned pin, unsigned encoded) { return loads_->write(pin, encoded); }
  int read(unsigned pin, uint8_t &value) { return loads_->read(pin, value); }
  bool amp_lock() { if (amp_locked_) return false; amp_locked_ = true; return true; }
  void amp_unlock() { amp_locked_ = false; }
  int led_lock() { if (led_locked_) return 0; led_locked_ = true; return 1; }
  void led_unlock() { led_locked_ = false; }
  void update(unsigned group, bool ok);
  void timer_stop() { amp_timer_active_ = false; }
  bool timer_active() { return amp_timer_active_; }
  bool timer_start(uint32_t now) { amp_timer_tick_ = now; return amp_timer_active_ = true; }
  bool led_busy();
  void periodic();

  void update() override;
  void dump_config() override;
  void on_shutdown() override { this->stopped_ = true; }
  float get_setup_priority() const override { return setup_priority::DATA; }
  void set_expander(hatch_expander::HatchExpander *expander) { this->expander_ = expander; }
  void set_i2c_bus(i2c::I2CBus *bus) { power_bus_ = bus; }
  void set_battery_percent(sensor::Sensor *sensor) { battery_percent_ = sensor; }
  void set_battery_report_age(sensor::Sensor *sensor) { battery_report_age_ = sensor; }
  void set_battery_report_accepted(binary_sensor::BinarySensor *sensor) { battery_report_accepted_ = sensor; }
  void set_owner_fault(binary_sensor::BinarySensor *sensor) { owner_fault_sensor_ = sensor; }
  void set_power_status(sensor::Sensor *sensor) { power_status_ = sensor; }
  void set_status_74(sensor::Sensor *sensor) { this->status_74_ = sensor; }
  void set_status_75(sensor::Sensor *sensor) { this->status_75_ = sensor; }
  void set_status_76(sensor::Sensor *sensor) { this->status_76_ = sensor; }
  void set_external_power_present(binary_sensor::BinarySensor *sensor) { this->external_power_ = sensor; }
  void set_wireless_voltage_present(binary_sensor::BinarySensor *sensor) { this->wireless_voltage_ = sensor; }
  void set_charge_enable_logic(binary_sensor::BinarySensor *sensor) { this->charge_enable_ = sensor; }
  // What the charging logic sees and decides, for Home Assistant. See publish_charge_telemetry_().
  void set_charge_state(sensor::Sensor *sensor) { this->charge_state_ = sensor; }
  void set_charge_temperature(sensor::Sensor *sensor) { this->charge_temperature_ = sensor; }
  void set_power_source_flags(sensor::Sensor *sensor) { this->power_source_flags_ = sensor; }
  void set_battery_comparator_index(sensor::Sensor *sensor) { this->battery_comparator_index_ = sensor; }
  void set_battery_voltage(sensor::Sensor *sensor) { this->battery_voltage_ = sensor; }
  void set_charge_register(sensor::Sensor *sensor) { this->charge_register_ = sensor; }
  void set_charge_state_changes(sensor::Sensor *sensor) { this->charge_state_changes_ = sensor; }
  void set_battery_reports_rejected(sensor::Sensor *sensor) { this->battery_reports_rejected_ = sensor; }
  void set_power_chip_resets(sensor::Sensor *sensor) { this->power_chip_resets_ = sensor; }
  void set_charge_write_failures(sensor::Sensor *sensor) { this->charge_write_failures_ = sensor; }
  void set_charge_thermal_latch(binary_sensor::BinarySensor *sensor) { this->charge_thermal_latch_ = sensor; }
  void set_charger_charging(binary_sensor::BinarySensor *sensor) { this->charger_charging_ = sensor; }
  // The board's hardware version, read once after the start. See read_hardware_id_().
  void set_hardware_version(text_sensor::TextSensor *sensor) { this->hardware_version_ = sensor; }
  void set_hardware_id_voltage(sensor::Sensor *sensor) { this->hardware_id_voltage_ = sensor; }
  // Problems that used to leave no trace. See publish_health_() and health.h.
  void set_amplifier_problem(binary_sensor::BinarySensor *sensor) { this->amplifier_problem_ = sensor; }
  void set_amplifier_enable_failures(sensor::Sensor *sensor) { this->amplifier_enable_failures_ = sensor; }
  void set_charge_temperature_read_failures(sensor::Sensor *sensor) { this->temperature_read_failures_ = sensor; }
  void set_fault_causes(text_sensor::TextSensor *sensor) { this->fault_causes_sensor_ = sensor; }
  void set_power_latch(binary_sensor::BinarySensor *sensor) { this->power_latch_ = sensor; }
  // Run right before the write that switches the unit off (power button, or a critical battery), each time it is
  // tried. For what must be put away first: the card is unmounted through this (`on_before_power_off:`).
  void add_before_power_off_callback(std::function<void()> &&callback) { before_power_off_.push_back(std::move(callback)); }

 protected:
  // RAM 0x74 bit6 is wired external voltage, bit5 is wireless voltage;
  // RAM 0x76 bit2 is charge-enable logic, not confirmed battery charging.
  // Unlike stock external_charger (wired OR accepted wireless), these live
  // hardware levels become unknown after a failed telemetry read.
  void publish_hardware_status_();
  using Bus = NativeI2CBus<i2c::I2CBus>;
  i2c::I2CBus *power_bus_{nullptr};
  using Runtime = PowerRuntime<Bus, EspIdfAdc, HatchPlusPower>;
  std::unique_ptr<Bus> bus_;
  // Read-only diagnostic: the GreenPAK's registers as they were when this firmware started, taken before the
  // boot sequence resets or writes the chip, and logged every 15 s next to their current values.
  // The GreenPAK is powered from the battery when there is no 5 V. After mains was removed and restored, a register
  // this firmware had changed (the battery comparator reference at bit 0x462) therefore tells whether the chip kept
  // power: still the value written at run time means a battery held it up; back at its stored default means not.
  void capture_boot_snapshot_();
  void log_diagnostics_();
  uint8_t boot_status_[8]{};     // 0x74..0x7B
  uint8_t boot_reference_[2]{};  // 0x8C..0x8D
  uint8_t boot_virtual_{0};      // 0x7A is inside boot_status_; kept separately for clarity in the log
  uint8_t boot_snapshot_address_{0};
  bool boot_snapshot_valid_{false};
  uint32_t boot_rail_mv_{0}, diagnostics_tick_{0};
  std::unique_ptr<Runtime> runtime_;
  std::unique_ptr<GreenPakBootTransport<Bus, HatchPlusPower>> boot_;
  std::unique_ptr<LoadRegisterTransport<hatch_expander::HatchExpander>> loads_;
  EspIdfAdc adc_;
  LoadState load_;
  std::vector<uint8_t> pwm_channels_;
  light::LightState *light_{nullptr};
  media_player::MediaPlayer *player_{nullptr};
  speaker::Speaker *speaker_{nullptr};
  hatch_display::HatchDisplay *display_{nullptr};
  unsigned found_{2}, shutdown_reason_{0};
  uint32_t amp_timer_tick_{0}, led_second_tick_{0}, quiet_start_{0}, quiet_ticks_{0}, speaker_ready_tick_{0};
  bool speaker_ready_{false};
  bool power_off_failed_{false}, power_off_committed_{false}, wifi_disabled_for_power_off_{false}, indicator_blank_failed_{false};
  bool allow_nvm_programming_{false}, owner_fault_{false};
  bool allow_control_{false}, app_locked_{false}, amp_locked_{false}, led_locked_{false};
  bool amp_timer_active_{false}, init_failed_{false}, preparing_{false};
  bool desired_amp_{false}, desired_led_{false}, desired_initialized_{false};
  hatch_expander::HatchExpander *expander_{nullptr};
  sensor::Sensor *battery_percent_{nullptr};
  sensor::Sensor *battery_report_age_{nullptr};
  binary_sensor::BinarySensor *battery_report_accepted_{nullptr};
  binary_sensor::BinarySensor *owner_fault_sensor_{nullptr};
  sensor::Sensor *power_status_{nullptr};
  sensor::Sensor *status_74_{nullptr};
  sensor::Sensor *status_75_{nullptr};
  sensor::Sensor *status_76_{nullptr};
  binary_sensor::BinarySensor *external_power_{nullptr};
  binary_sensor::BinarySensor *wireless_voltage_{nullptr};
  binary_sensor::BinarySensor *charge_enable_{nullptr};
  void publish_charge_telemetry_();
  sensor::Sensor *charge_state_{nullptr};
  sensor::Sensor *charge_temperature_{nullptr};
  sensor::Sensor *power_source_flags_{nullptr};
  sensor::Sensor *battery_comparator_index_{nullptr};
  sensor::Sensor *battery_voltage_{nullptr};
  sensor::Sensor *charge_register_{nullptr};
  sensor::Sensor *charge_state_changes_{nullptr};
  sensor::Sensor *battery_reports_rejected_{nullptr};
  sensor::Sensor *power_chip_resets_{nullptr};
  sensor::Sensor *charge_write_failures_{nullptr};
  binary_sensor::BinarySensor *charge_thermal_latch_{nullptr};
  binary_sensor::BinarySensor *charger_charging_{nullptr};
  void read_hardware_id_();
  text_sensor::TextSensor *hardware_version_{nullptr};
  sensor::Sensor *hardware_id_voltage_{nullptr};
  uint8_t hardware_id_attempts_{0};
  void publish_health_();
  void amp_request_failed_(int result);
  binary_sensor::BinarySensor *amplifier_problem_{nullptr};
  sensor::Sensor *amplifier_enable_failures_{nullptr};
  sensor::Sensor *temperature_read_failures_{nullptr};
  text_sensor::TextSensor *fault_causes_sensor_{nullptr};
  binary_sensor::BinarySensor *power_latch_{nullptr};
  AmplifierWatch amp_watch_;
  int amp_last_error_{0};
  uint16_t fault_causes_{0}, fault_causes_published_{0xffff};
  std::vector<std::function<void()>> before_power_off_;
  // Counted since the start, for the sensors above.
  uint32_t charge_changes_count_{0}, rejected_count_{0}, chip_reset_count_{0}, charge_failure_count_{0};
  uint8_t last_charge_state_{255};
  bool hardware_status_valid_{false}, charging_enabled_with_power_{false};
  // The shown level, with the place it is kept in across a restart attached (hatch_plus_power.cpp).
  static BatteryDisplay make_battery_display_();
  BatteryDisplay battery_display_{make_battery_display_()};
  float shown_percent_{NAN};
  bool stopped_{false};
  bool rest_board_{false};
  bool detect_rest_board_();
  uint32_t long_power_hold_at_{0};
  uint32_t power_hold_at_{0};
};
}  // namespace esphome::hatch_plus_power
