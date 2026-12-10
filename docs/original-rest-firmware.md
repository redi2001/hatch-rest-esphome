# The original Rest firmware (`hatch-rest.yaml`)

The original project's Home Assistant firmware for the Hatch Rest (2nd gen, RIoT): a plain ESPHome config. The
release image runs on the Rest too; this one is for people who want a Home Assistant-only build. **Rest only: never
put it on a Rest+.**

Files and build: [esphome/README.md](../esphome/README.md). Install over Bluetooth like the release image
([flasher](../flasher/README.md)), then give it Wi-Fi with `flasher/improv.py` (hold the bottom button when asked);
or over [serial](serial-flashing.md), after a backup with [`scripts/backup.sh`](../scripts/backup.sh).

## What it does

All confirmed on a Rest 2nd gen (2026-10-12):

| Feature | How |
|---|---|
| RGBW night light | 4 × high-speed `ledc` (stock power caps) + `light: rgbw`; LED enable P1_0 as a `power_supply` |
| Speaker | I2S → mono class-D amp; `speaker_source` media player with two sources: **Sendspin** (Music Assistant, found over mDNS) and `audio_http` (Home Assistant URLs). Amp enable P1_2 goes on once the I2S clocks run, off 2 s after idle; no start-up pop |
| Buttons | volume ±, brightness ±, night light (expander P0_0–P0_4) with local actions; touch top (GPIO33, enable P0_5) and bottom button (GPIO36) exposed to Home Assistant. [Button map](../esphome/README.md#buttons) |
| Toddler lock | template switch that blocks the button actions; lock icon lit |
| Clock | `hatch_display` over UART1, 12 h time from Home Assistant, brightness control |
| Status LEDs | Wi-Fi icon green / amber / red for Home Assistant connected / Wi-Fi only / offline |
| OTA updates | with bootloader rollback |

| Component | Notes |
|---|---|
| `hatch_expander` | the 0x58 expander as ESPHome GPIO pins, stock pin model. Its own bit-banged I2C on GPIO0/GPIO22 (~50 kHz), because ESPHome's `i2c:` bus failed on this board ([hardware-map.md](hardware-map.md#i2c)). Timeouts on every wait; bus clear at boot, after errors and before reboot; ≥ 5 ms between transactions; verified writes; inputs accepted when two reads agree; start-up retries forever |
| `hatch_display` | clock frames, stock font, colon, inverted brightness. Sends a brightness frame at start (the display stays dark without one) |
| `hatch_status_led` | Wi-Fi / lock bicolour LEDs, off / green / red / amber, configured after the other LEDC outputs |

Limits:

- Home Assistant TTS and media URLs depend on Home Assistant's ffmpeg proxy, which returned empty (0-byte) FLAC
  streams in testing. Music Assistant over Sendspin is unaffected.
- The status LEDs show for 30 s on a short press of the bottom button, not while tipped over as on stock.
- Holding the bottom button authorises Bluetooth Wi-Fi set-up (Improv); it has no other hold action.
- The card is a cache for web sounds only.

## Touch ring blueprint

[`blueprints/automation/hatch-rest/touch-ring-favorites.yaml`](../blueprints/automation/hatch-rest/touch-ring-favorites.yaml)
brings back the stock touch ring in Home Assistant (2024.10 or later).

[![Import blueprint](https://my.home-assistant.io/badges/blueprint_import.svg)](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fgithub.com%2Fredi2001%2Fhatch-rest-esphome%2Fblob%2Fhome%2Fblueprints%2Fautomation%2Fhatch-rest%2Ftouch-ring-favorites.yaml)

| Gesture | Action |
|---|---|
| Tap | the favourite (a scene or script) after the one used most recently. With light and speaker both off, a tap starts from the first favourite (configurable: resume the last one, or go to the next) |
| Touch and hold 1 s | light and sound off |

| Input | |
|---|---|
| Touch sensor, light, media player, favourites | required |
| Toddler Lock switch | optional: the ring is ignored while it is on |
| Display Text entity and Show Clock switch | optional: the clock shows the favourite's number on a tap and "Off" on a hold |

A scene can set the light plus the speaker's volume and media; use a script for anything else.
