#pragma once
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"
#include "esphome/components/media_source/media_source.h"
#include "mode.h"
#include <atomic>
#include <functional>
#include <string>

#ifdef USE_ESP32
#include <freertos/FreeRTOS.h>
#include <freertos/stream_buffer.h>
#include <freertos/task.h>
#endif

namespace esphome::hatch_bluetooth {

class HatchBluetoothSource;

// Chooses the mode at start (see mode.h) and, in Bluetooth mode, runs the Bluetooth speaker: the controller in
// Classic mode, the host, pairing without a code, and the audio receiver (A2DP, SBC decoded by the stack).
class HatchBluetooth : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  // Before Wi-Fi's setup: in Bluetooth mode Wi-Fi is told not to start.
  float get_setup_priority() const override { return setup_priority::BLUETOOTH; }

  void set_name(const std::string &name) { this->name_ = name; }
  void set_timeout_ms(uint32_t ms) { this->timeout_ms_ = ms; }
  void set_buffer_bytes(uint32_t bytes) { this->buffer_bytes_ = bytes; }
  void set_source(HatchBluetoothSource *source) { this->source_ = source; }
  // What to show on the clock when the mode changes (" on " style texts are the config's business).
  void set_show_text(std::function<void(const std::string &)> &&show) { this->show_ = std::move(show); }
  // Scroll each new track's title across the clock once.
  void set_show_titles(bool show) { this->show_titles_ = show; }

  bool is_bluetooth() const { return this->mode_ == Mode::BLUETOOTH; }
  bool is_running() const { return this->running_; }
  bool is_connected() const { return this->connected_.load(); }
  // The other mode, after a restart. Safe to call from a button.
  void switch_mode();

  // For the source.
  void pause_phone();
  void play_phone();
  size_t read_audio(uint8_t *data, size_t length, uint32_t wait_ms);
  uint32_t sample_rate() const { return this->sample_rate_.load(); }
  bool phone_is_sending() const { return this->sending_.load(); }
  void drop_audio();
  // The Hatch's own volume changed (its buttons): tell the phone, so its slider follows.
  void tell_phone_volume(float volume);
  // The phone asked for a volume since the last call (0-127), or -1.
  int take_phone_volume() { return this->phone_volume_.exchange(-1); }
  void ask_title();

 protected:
  bool start_bluetooth_();
  static constexpr uint32_t SWITCH_GUARD_MS = 10000;
  Mode mode_{Mode::NORMAL};
  bool running_{false};
  std::string name_{"Hatch"};
  uint32_t timeout_ms_{0};
  uint32_t buffer_bytes_{65536};
  uint32_t started_ms_{0};
  uint32_t restart_at_ms_{0};
  bool restart_pending_{false};
  bool shown_start_{false};
  bool show_titles_{false};
  bool was_connected_{false};
  bool was_sending_{false};
  uint8_t reconnect_tries_{0};
  uint8_t last_phone_[6]{};
  ESPPreferenceObject last_phone_pref_;
  std::string last_title_;
  HatchBluetoothSource *source_{nullptr};
  std::function<void(const std::string &)> show_;

 public:
  // Written by the Bluetooth tasks, read by the main loop.
  std::atomic<bool> connected_{false};
  std::atomic<bool> sending_{false};
  std::atomic<bool> control_ready_{false};
  std::atomic<uint32_t> sample_rate_{44100};
  std::atomic<uint32_t> dropped_{0};
  std::atomic<int> phone_volume_{-1};          // asked for by the phone, not yet given to the player
  std::atomic<int> current_volume_{64};        // what the phone was last told or last asked for (0-127)
  std::atomic<bool> phone_wants_volume_{false};  // the phone has asked to be told of the next change
  std::atomic<bool> new_phone_{false};
  std::atomic<bool> title_ready_{false};
  uint8_t phone_address_[6]{};                 // of the phone connected now (written before connected_ is set)
  char title_[49]{};                           // written by the Bluetooth task while title_ready_ is false
#ifdef USE_ESP32
  StreamBufferHandle_t audio_{nullptr};
#endif
};

// The player's view of the phone: a source like the card or Music Assistant. When the phone starts to send, it asks
// the player to play "bluetooth://phone"; the player stops whatever else is on and takes the audio from here.
class HatchBluetoothSource : public Component, public media_source::MediaSource {
 public:
  void setup() override;
  void loop() override;
  float get_setup_priority() const override { return setup_priority::LATE; }
  void set_parent(HatchBluetooth *parent) { this->parent_ = parent; }

  bool play_uri(const std::string &uri) override;
  void handle_command(media_source::MediaSourceCommand command) override;
  bool can_handle(const std::string &uri) const override { return uri.rfind("bluetooth://", 0) == 0; }
  void notify_volume_changed(float volume) override;

 protected:
#ifdef USE_ESP32
  static void writer_task(void *arg);
  TaskHandle_t writer_{nullptr};
#endif
  HatchBluetooth *parent_{nullptr};
  std::atomic<bool> playing_{false};
  bool asked_{false};
  bool stopped_by_player_{false};
};

}  // namespace esphome::hatch_bluetooth
