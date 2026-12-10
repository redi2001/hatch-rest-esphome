#include "hatch_bluetooth.h"
#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#ifdef USE_ESP32
#include "esphome/components/wifi/wifi_component.h"
#include "esphome/components/audio/audio.h"
#include <esp_bt.h>
#include <esp_bt_main.h>
#include <esp_bt_device.h>
#include <esp_gap_bt_api.h>
#include <esp_a2dp_api.h>
#include <esp_a2dp_legacy_api.h>
#include <esp_avrc_api.h>
#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <cstring>

namespace esphome::hatch_bluetooth {

static const char *const TAG = "hatch_bluetooth";

// Kept through a restart, lost in a power cut (see mode.h). Not initialised: the start must not write it.
static RTC_NOINIT_ATTR ModeNote rtc_mode_note;

// The Bluetooth stack calls back with no argument of ours, so the one instance is found here.
static HatchBluetooth *instance = nullptr;
static StaticStreamBuffer_t audio_control;

// ---- callbacks, on the Bluetooth tasks: note what happened and return --------------------------------------
static void on_audio(const uint8_t *data, uint32_t length) {
  HatchBluetooth *bt = instance;
  if (bt == nullptr || bt->audio_ == nullptr || length == 0) return;
  // Never wait here: a full buffer means the player is not taking the sound, and the newest is dropped.
  const size_t sent = xStreamBufferSend(bt->audio_, data, length, 0);
  if (sent < length) bt->dropped_.fetch_add(length - sent);
}
static void on_a2dp(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *param) {
  HatchBluetooth *bt = instance;
  if (bt == nullptr || param == nullptr) return;
  switch (event) {
    case ESP_A2D_CONNECTION_STATE_EVT:
      if (param->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
        memcpy(bt->phone_address_, param->conn_stat.remote_bda, 6);
        bt->new_phone_ = true;
        bt->connected_ = true;
        // One phone at a time: while it is connected the Hatch is not offered to others.
        esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
      } else if (param->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
        bt->connected_ = false;
        bt->sending_ = false;
        esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
      }
      break;
    case ESP_A2D_AUDIO_STATE_EVT:
      bt->sending_ = param->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED;
      break;
    case ESP_A2D_AUDIO_CFG_EVT:
      if (param->audio_cfg.mcc.type == ESP_A2D_MCT_SBC) {
        const uint32_t rate = sbc_sample_rate(param->audio_cfg.mcc.cie.sbc_info.samp_freq);
        if (rate != 0) bt->sample_rate_ = rate;
      }
      break;
    default:
      break;
  }
}
static void on_gap(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param) {
  if (param == nullptr) return;
  switch (event) {
    // Pairing without a code on either side: the Hatch has no way to show or take one. Being in Bluetooth mode
    // at all is the owner's consent (it takes three presses of a button underneath, or Home Assistant).
    case ESP_BT_GAP_CFM_REQ_EVT:
      esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, true);
      break;
    case ESP_BT_GAP_PIN_REQ_EVT: {
      esp_bt_pin_code_t pin = {'0', '0', '0', '0'};
      esp_bt_gap_pin_reply(param->pin_req.bda, true, 4, pin);
      break;
    }
    default:
      break;
  }
}
static void on_remote_control(esp_avrc_ct_cb_event_t event, esp_avrc_ct_cb_param_t *param) {
  HatchBluetooth *bt = instance;
  if (bt == nullptr || param == nullptr) return;
  if (event == ESP_AVRC_CT_CONNECTION_STATE_EVT) {
    bt->control_ready_ = param->conn_stat.connected;
  } else if (event == ESP_AVRC_CT_METADATA_RSP_EVT) {
    // The title of what the phone plays. Kept only when the main loop has taken the last one.
    if (param->meta_rsp.attr_id == ESP_AVRC_MD_ATTR_TITLE && !bt->title_ready_.load()) {
      title_for_clock(param->meta_rsp.attr_text, param->meta_rsp.attr_length, bt->title_, sizeof(bt->title_) - 1);
      bt->title_ready_ = true;
    }
  }
}
// The phone's side of the volume: it sets the Hatch's volume (its buttons and slider), and asks to be told when the
// Hatch's own buttons change it.
static void on_phone_control(esp_avrc_tg_cb_event_t event, esp_avrc_tg_cb_param_t *param) {
  HatchBluetooth *bt = instance;
  if (bt == nullptr || param == nullptr) return;
  if (event == ESP_AVRC_TG_SET_ABSOLUTE_VOLUME_CMD_EVT) {
    const int steps = param->set_abs_vol.volume > 127 ? 127 : param->set_abs_vol.volume;
    bt->current_volume_ = steps;
    bt->phone_volume_ = steps;
  } else if (event == ESP_AVRC_TG_REGISTER_NOTIFICATION_EVT && param->reg_ntf.event_id == ESP_AVRC_RN_VOLUME_CHANGE) {
    bt->phone_wants_volume_ = true;
    esp_avrc_rn_param_t now;
    now.volume = static_cast<uint8_t>(bt->current_volume_.load());
    esp_avrc_tg_send_rn_rsp(ESP_AVRC_RN_VOLUME_CHANGE, ESP_AVRC_RN_RSP_INTERIM, &now);
  }
}

// ---- the mode ----------------------------------------------------------------------------------------------
void HatchBluetooth::setup() {
  instance = this;
  this->mode_ = take(rtc_mode_note, esp_reset_reason() == ESP_RST_POWERON);
  if (this->mode_ == Mode::NORMAL) {
    // Bluetooth will not be used until the next start: its reserved memory goes back to everything else.
    esp_bt_mem_release(ESP_BT_MODE_BTDM);
    return;
  }
  // One radio, and not the memory for both: Wi-Fi stays off for this start. Its component still sets up the
  // network layer that the other components expect.
  if (wifi::global_wifi_component != nullptr) wifi::global_wifi_component->set_enable_on_boot(false);
  this->last_phone_pref_ = global_preferences->make_preference<uint8_t[6]>(0x48425032);  // HBP2
  if (!this->last_phone_pref_.load(&this->last_phone_)) memset(this->last_phone_, 0, 6);
  this->started_ms_ = millis();
  this->running_ = this->start_bluetooth_();
  if (!this->running_) {
    // No Bluetooth and no Wi-Fi is no use to anyone: back to normal mode (the note is already used up).
    ESP_LOGE(TAG, "Bluetooth did not start; restarting into normal mode");
    this->restart_pending_ = true;
    this->restart_at_ms_ = millis() + 3000;
  }
}
bool HatchBluetooth::start_bluetooth_() {
  // The sound waits here between the Bluetooth task and the player. In the big external memory when there is some.
  auto *storage = static_cast<uint8_t *>(heap_caps_malloc_prefer(this->buffer_bytes_ + 1, 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT));
  if (storage == nullptr) return false;
  this->audio_ = xStreamBufferCreateStatic(this->buffer_bytes_, 1, storage, &audio_control);
  if (this->audio_ == nullptr) return false;

  esp_bt_controller_mem_release(ESP_BT_MODE_BLE);
  esp_bt_controller_config_t controller = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
  esp_err_t err = esp_bt_controller_init(&controller);
  if (err == ESP_OK) err = esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Controller: %s", esp_err_to_name(err));
    return false;
  }
  esp_bluedroid_config_t host = BT_BLUEDROID_INIT_CONFIG_DEFAULT();
  err = esp_bluedroid_init_with_cfg(&host);
  if (err == ESP_OK) err = esp_bluedroid_enable();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Host: %s", esp_err_to_name(err));
    return false;
  }
  esp_bt_gap_register_callback(on_gap);
  esp_bt_gap_set_device_name(this->name_.c_str());
  esp_bt_io_cap_t no_input_no_output = ESP_BT_IO_CAP_NONE;
  esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &no_input_no_output, sizeof(no_input_no_output));
  esp_bt_pin_code_t pin = {'0', '0', '0', '0'};
  esp_bt_gap_set_pin(ESP_BT_PIN_TYPE_FIXED, 4, pin);

  // Remote control first (the audio profile looks for it when a phone connects): the Hatch can ask the phone to
  // pause and play.
  esp_avrc_ct_init();
  esp_avrc_ct_register_callback(on_remote_control);
  // And the other direction: the phone sets the Hatch's volume and is told of changes made on the Hatch.
  esp_avrc_tg_init();
  esp_avrc_tg_register_callback(on_phone_control);
  esp_avrc_rn_evt_cap_mask_t told = {0};
  esp_avrc_rn_evt_bit_mask_operation(ESP_AVRC_BIT_MASK_OP_SET, &told, ESP_AVRC_RN_VOLUME_CHANGE);
  esp_avrc_tg_set_rn_evt_cap(&told);
  esp_a2d_register_callback(on_a2dp);
  esp_a2d_sink_register_data_callback(on_audio);
  err = esp_a2d_sink_init();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Audio receiver: %s", esp_err_to_name(err));
    return false;
  }
  esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE);
  ESP_LOGI(TAG, "Bluetooth speaker \"%s\" is on; Wi-Fi is off until the next start", this->name_.c_str());
  return true;
}
void HatchBluetooth::switch_mode() {
  if (this->restart_pending_) return;
  // Not in the first seconds after a start: a finger still on the button from the switch that caused this start
  // must not switch straight back.
  if (millis() < SWITCH_GUARD_MS) return;
  if (this->mode_ == Mode::NORMAL) {
    ask_for_bluetooth(rtc_mode_note);
    if (this->show_) this->show_("bLUE");
    ESP_LOGI(TAG, "Restarting into Bluetooth mode");
  } else {
    forget(rtc_mode_note);
    if (this->show_) this->show_("HOME");
    ESP_LOGI(TAG, "Restarting into normal mode");
  }
  this->restart_pending_ = true;
  this->restart_at_ms_ = millis() + 1500;  // long enough for the clock to show it
}
void HatchBluetooth::loop() {
  const uint32_t now = millis();
  if (this->restart_pending_) {
    if (static_cast<int32_t>(now - this->restart_at_ms_) >= 0) App.safe_reboot();
    return;
  }
  if (this->mode_ != Mode::BLUETOOTH) return;
  if (!this->shown_start_ && now - this->started_ms_ > 2500) {
    this->shown_start_ = true;
    if (this->show_) this->show_("bLUE");
  }
  if (this->running_) {
    // A phone has connected: remember it, so the next time Bluetooth mode starts the Hatch goes to it by itself.
    if (this->new_phone_.exchange(false) && memcmp(this->last_phone_, this->phone_address_, 6) != 0) {
      memcpy(this->last_phone_, this->phone_address_, 6);
      this->last_phone_pref_.save(&this->last_phone_);
      global_preferences->sync();
    }
    const bool connected = this->connected_.load();
    if (connected != this->was_connected_) {
      this->was_connected_ = connected;
      if (this->show_) this->show_(connected ? "Conn" : "GonE");
      if (!connected) this->last_title_.clear();
    }
    // Nobody connected yet: go to the phone that was connected last, a few times, then just wait to be found.
    if (!connected && known_phone(this->last_phone_) && reconnect_due(now - this->started_ms_, this->reconnect_tries_)) {
      this->reconnect_tries_++;
      esp_a2d_sink_connect(this->last_phone_);
    }
    const bool sending = this->sending_.load();
    if (sending && !this->was_sending_) this->ask_title();
    this->was_sending_ = sending;
    if (this->title_ready_.load()) {
      const std::string title = this->title_;
      this->title_ready_ = false;
      if (!title.empty() && title != this->last_title_) {
        this->last_title_ = title;
        if (this->show_titles_ && this->show_) this->show_(title);
      }
    }
  }
  if (time_is_up(now, this->started_ms_, this->timeout_ms_)) {
    ESP_LOGI(TAG, "Bluetooth mode's time is up");
    this->switch_mode();
  }
}
void HatchBluetooth::dump_config() {
  ESP_LOGCONFIG(TAG, "Hatch Bluetooth:\n  Mode: %s\n  Name: %s", this->mode_ == Mode::BLUETOOTH ? "Bluetooth speaker (Wi-Fi off)" : "normal",
                this->name_.c_str());
  ESP_LOGCONFIG(TAG, "  Internal memory free: %u KB (largest block %u KB)",
                static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
}
void HatchBluetooth::pause_phone() {
  if (!this->control_ready_.load()) return;
  esp_avrc_ct_send_passthrough_cmd(0, ESP_AVRC_PT_CMD_PAUSE, ESP_AVRC_PT_CMD_STATE_PRESSED);
  esp_avrc_ct_send_passthrough_cmd(1, ESP_AVRC_PT_CMD_PAUSE, ESP_AVRC_PT_CMD_STATE_RELEASED);
}
void HatchBluetooth::play_phone() {
  if (!this->control_ready_.load()) return;
  esp_avrc_ct_send_passthrough_cmd(2, ESP_AVRC_PT_CMD_PLAY, ESP_AVRC_PT_CMD_STATE_PRESSED);
  esp_avrc_ct_send_passthrough_cmd(3, ESP_AVRC_PT_CMD_PLAY, ESP_AVRC_PT_CMD_STATE_RELEASED);
}
size_t HatchBluetooth::read_audio(uint8_t *data, size_t length, uint32_t wait_ms) {
  if (this->audio_ == nullptr) return 0;
  return xStreamBufferReceive(this->audio_, data, length, pdMS_TO_TICKS(wait_ms));
}
void HatchBluetooth::tell_phone_volume(float volume) {
  const int steps = volume_for_phone(volume);
  if (steps == this->current_volume_.load()) return;
  this->current_volume_ = steps;
  // A phone asks once and is answered once; it asks again after each answer.
  if (!this->running_ || !this->phone_wants_volume_.exchange(false)) return;
  esp_avrc_rn_param_t now;
  now.volume = static_cast<uint8_t>(steps);
  esp_avrc_tg_send_rn_rsp(ESP_AVRC_RN_VOLUME_CHANGE, ESP_AVRC_RN_RSP_CHANGED, &now);
}
void HatchBluetooth::ask_title() {
  if (!this->control_ready_.load()) return;
  esp_avrc_ct_send_metadata_cmd(4, ESP_AVRC_MD_ATTR_TITLE);
}
void HatchBluetooth::drop_audio() {
  if (this->audio_ == nullptr) return;
  uint8_t scrap[256];
  while (xStreamBufferReceive(this->audio_, scrap, sizeof(scrap), 0) > 0) {
  }
}

// ---- the source --------------------------------------------------------------------------------------------
void HatchBluetoothSource::setup() {
  if (this->parent_ == nullptr || !this->parent_->is_bluetooth()) return;
  xTaskCreate(writer_task, "bt_audio", 4096, this, 5, &this->writer_);
}
// Takes the sound out of the buffer and hands it to the player, which may make it wait. Whole stereo samples only.
void HatchBluetoothSource::writer_task(void *arg) {
  auto *self = static_cast<HatchBluetoothSource *>(arg);
  static uint8_t chunk[2048];
  size_t held = 0;
  while (true) {
    if (!self->playing_.load()) {
      held = 0;
      self->parent_->drop_audio();  // nobody is listening: do not let old sound pile up
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }
    held += self->parent_->read_audio(chunk + held, sizeof(chunk) - held, 20);
    const size_t whole = held & ~static_cast<size_t>(3);
    if (whole == 0) continue;
    const audio::AudioStreamInfo format(16, 2, self->parent_->sample_rate());
    size_t done = 0;
    while (done < whole && self->playing_.load()) done += self->write_output(chunk + done, whole - done, 50, format);
    held -= whole;
    if (held != 0) memmove(chunk, chunk + whole, held);
  }
}
void HatchBluetoothSource::notify_volume_changed(float volume) {
  if (this->parent_ != nullptr && this->parent_->is_running()) this->parent_->tell_phone_volume(volume);
}
void HatchBluetoothSource::loop() {
  if (this->parent_ == nullptr || !this->parent_->is_running()) return;
  // The phone's volume buttons and slider set the Hatch's volume.
  const int asked = this->parent_->take_phone_volume();
  if (asked >= 0) this->request_volume_(volume_from_phone(static_cast<uint8_t>(asked)));
  const bool sending = this->parent_->phone_is_sending();
  const auto state = this->get_state();
  if (sending && state == media_source::MediaSourceState::IDLE && !this->asked_ && !this->stopped_by_player_) {
    // The phone has started: ask the player for the speaker. It stops what else is on, then calls play_uri().
    this->asked_ = true;
    this->request_play_uri_("bluetooth://phone");
  }
  if (!sending) {
    this->asked_ = false;
    this->stopped_by_player_ = false;  // a pause on the phone clears a stop from the Hatch: its next play is taken
    if (state != media_source::MediaSourceState::IDLE) {
      this->playing_ = false;
      this->set_state_(media_source::MediaSourceState::IDLE);
    }
  }
}
bool HatchBluetoothSource::play_uri(const std::string &uri) {
  this->asked_ = false;
  if (this->parent_ == nullptr || !this->parent_->is_running() || !this->has_listener() || !this->can_handle(uri)) return false;
  if (this->get_state() != media_source::MediaSourceState::IDLE) return false;
  if (!this->parent_->phone_is_sending()) return false;
  this->parent_->drop_audio();
  this->stopped_by_player_ = false;
  this->playing_ = true;
  this->set_state_(media_source::MediaSourceState::PLAYING);
  return true;
}
void HatchBluetoothSource::handle_command(media_source::MediaSourceCommand command) {
  if (this->parent_ == nullptr || !this->parent_->is_running()) {
    if (command == media_source::MediaSourceCommand::STOP && this->get_state() != media_source::MediaSourceState::IDLE)
      this->set_state_(media_source::MediaSourceState::IDLE);
    return;
  }
  switch (command) {
    case media_source::MediaSourceCommand::STOP:
    case media_source::MediaSourceCommand::PAUSE:
      // The Hatch stops taking the sound and asks the phone to pause. If the phone plays on regardless, it is
      // not taken again until it has paused once.
      this->playing_ = false;
      this->stopped_by_player_ = this->parent_->phone_is_sending();
      this->parent_->pause_phone();
      if (this->get_state() != media_source::MediaSourceState::IDLE) this->set_state_(media_source::MediaSourceState::IDLE);
      break;
    case media_source::MediaSourceCommand::PLAY:
      this->stopped_by_player_ = false;
      this->parent_->play_phone();
      break;
    default:
      break;
  }
}

}  // namespace esphome::hatch_bluetooth
#endif  // USE_ESP32
