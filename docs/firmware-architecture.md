# Stock firmware architecture

What the stock Hatch firmware is made of. Source paths come from embedded `__FILE__` strings
(`../../src/esp/primary/components/...`).

## Components

| Component | Purpose |
|---|---|
| `tasks/LED` | LED task: LEDC setup, colour series, fades (`LED_task_main`, `LED_fade_task`) |
| `tasks/audio_task`, `audio_driver/` | Playback (ESP-ADF style decoders for WAV/MP3), I2S output, amp control, volume and fades |
| `tasks/Touch_Buttons/Button_handler.c`, `tasks/Butts_Segs` | Button and tap handling, segment-display updates |
| `seg_display/` | Display event stack and scheduler (`seg_scheduler_*`) |
| `tasks/Display_task` | Display task |
| `greenpak/` | GreenPAK find, read, write, NVM program, virtual inputs |
| `brownout/` | Custom brownout handling |
| `sd/` | SD mount, file cache, health checks, logging to SD |
| `web_streamer/` | Content scheduler and downloader (fetches sounds and colour files to SD) |
| `tasks/WiFi_task` | Wi-Fi STA, enterprise EAP with certificate pinning, credential list |
| `tasks/Bluetooth` | BLE GATT server for setup/provisioning (Bluedroid) |
| `tasks/IoT_task` | AWS IoT over coreMQTT: shadow-like state, routine/RDL parser, ALS data publish |
| `tasks/OTA_task`, `helpers/OTA_Helpers` | OTA from `firmware.hatchbaby.com`, rollback "three-pings" validation |
| `tasks/SRoutine_task`, `helpers/Routine_helpers` | Routines: light + sound steps, favourites, button controls |
| `tasks/Command` | Serial/BLE command interface (e.g. `TLRdd`, `Sc%2hx%2hx%2hx%2hx` raw colour, factory tests) |
| `icmp_ping/` | Connectivity checks |

## Routines (content model)

Default routines are embedded as JSON. A step pairs a **colour** with a **sound**:

```json
{"id":2,"steps":[{"color":{"id":2,"i":32767,"until":"indefinite",
  "series":[{"r":65535,"g":0,"b":0,"w":0,"duration":null}]},
  "sound":{"id":10146,"v":32767,
  "url":"https://images.hatchbaby.com/content/sounds/Thunderstorm_20210412.wav",
  "until":"indefinite"}}]}
```

- Colour channels are 16-bit (0–65535). Intensity `i` and volume `v` are 0–32767.
- `controls.button_0` / `button_1` list the routine IDs each physical button cycles through.

## Update path

The `WSUP` update command (below) fetches an application image from a URL and installs it. Recent stock versions
accept an ESPHome image this way over Bluetooth: see [Installing on a stock Hatch](install.md). Serial access is
not needed.

OTA runs in `tasks/OTA_task` (`OTA_task_main`), with dual app partitions and an `otadata` selector (standard
ESP-IDF):

- The image is downloaded to SD card / himem and validated before the passive app partition is written
  (`ota_download_firmware_to_himem`, `ota_image_valid`, "We failed to update the SHA256 hash", "FIRMWARE KEY
  ERROR").
- A freshly booted image is marked valid only after a "three-pings" check; otherwise it rolls back
  (`ota_check_and_record_rollback`, `esp_ota_mark_app_valid_cancel_rollback`, NVS keys `FWRB`/`FWPV`). The ESPHome
  probe reuses this bootloader rollback: see [probe-firmware.md](probe-firmware.md#updating-over-the-air).
- Updates are requested by command, by the AWS IoT shadow (`state_act_on_delta` → `processRequestedFirmware`), or
  from an image already on the SD card.

### Command interface

One dispatcher (`command_main` → `command_parser`) serves a ~98-entry table (at `0x3f483498`) from one queue fed by
serial, BLE GATT (`gatts_profile_event_handler`), the JSON/cloud interface (`JSON_interpret`) and buttons. Each
command carries a source tag. Privileged commands need a per-session auth byte that BLE/JSON set only after "Auth
Match".

| Cmd | Handler | Purpose |
|---|---|---|
| `WSUP` | `ota_update_primary_from_url` | update ESP32 app from a URL |
| `WSUR` | `ota_update_rt1020_from_url` | update the RT1020 co-processor |
| `Sc` / `SC` | `set_raw_color` / `set_full_color` | raw / full RGBW (`Sc` + four 16-bit hex values) |
| `TCR/TCG/TCB/TCW` | `test_*_leds` | per-channel LED test |
| `TLRdd` | `set_segment_brightness` | display brightness 0–15 |
| `WSR` / `TR` | reset / restart | reboot |
| `GVV` / `MV` | version getters | firmware version |

## Factory test hooks

`test_red_leds`, `test_green_leds`, `test_blue_leds`, `test_white_leds`, `test_amplifier_power`, `test_sd_card`,
`test_num_display`, `test_on_display`, `test_graphics_display_animation`.

## Cloud dependencies (not needed for ESPHome)

- AWS IoT MQTT (`$aws/rules/als/...`).
- `firmware.hatchbaby.com` (OTA), `images.hatchbaby.com` (sounds), `time.hatchbaby.com` / SNTP.
- `clients3.google.com` (connectivity check).
