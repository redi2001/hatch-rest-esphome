# Hardware in brief

| | |
|---|---|
| Device | Hatch **Rest (2nd gen)**, model **HBREST2** ([teardown](teardown.md)); the firmware calls it **"RIoT"**. The Rest+ (2nd gen, HBRESTPLUS2) is **"RIoT+"**, detected at boot |
| Stock image analysed | `riot_e831cd79dc02_riot_DFU_7_1_644.bin` (not committed; see [Getting a stock image](#getting-a-stock-image)): ESP-IDF application image for the ESP32 (`chip_id 0`), SHA-256 appended; project `riot`, version `X.711.644-dirty` (DFU 7.1.644), built Sep 25 2026 with ESP-IDF v5.5.4 |
| Module | **ESP32-WROVER-E-N16R8** (PCB antenna, 16 MB flash, 8 MB PSRAM); built with `-mfix-esp32-psram-cache-issue` |
| SoC | ESP32 (D0WD-V3); eFuses **unlocked** on the checked unit (no flash encryption, no secure boot), so it can be backed up and reflashed over serial |

Full detail: [hardware-map.md](hardware-map.md). Custom parts are local components in
[`esphome/components/`](../esphome/components).

| Part | Hardware | ESPHome | Pins and settings |
|---|---|---|---|
| Module | ESP32-WROVER + PSRAM | `esp32` (`esp-idf`), `psram` | `board: esp-wrover-kit` |
| I2C | two buses (bus 1 only on RIoT+) | bus 0: `hatch_expander`'s own bit-banged I2C, because ESPHome's I2C driver is unreliable on it ([I2C](hardware-map.md#i2c)) | bus 0: SDA GPIO0, SCL GPIO22; RIoT+ bus 1: SDA GPIO13, SCL GPIO23 |
| Night light | 4 PWM channels, 12 RGB + 12 white LEDs | 4 × `ledc` + `light: rgbw`, `max_power` per channel | R GPIO5 50 %, G GPIO18 37.5 %, B GPIO19 25 %, W GPIO4 25 %; 19500 Hz; LED enable on expander P1_0 |
| Sound | I2S to a mono class-D amp, no codec | `i2s_audio`, `speaker`, media player | LRCLK GPIO25, BCLK GPIO26, DOUT GPIO21; `dac_type: external`, `channel: right`, 16-bit; amp enable on expander P1_2 |
| GPIO expander | Awinic at 0x58 (chip ID 0x23, AW9523B), driven by stock's AW9110B driver | `hatch_expander` | enables on P1_0–P1_3, buttons on P0_0–P0_4, touch enable on P0_5. Read-modify-write only: never change P0_6, P0_7, P1_4–P1_7 (releasing P0_6 wedged the bus) |
| Touch top, bottom button | direct GPIO | `binary_sensor: gpio` | touch GPIO33; bottom (CONNECT) GPIO36, inverted |
| Clock display | separate display MCU fed over a TX-only UART ([display-protocol.md](display-protocol.md)) | `hatch_display` | TX GPIO27, 19200 baud, parity odd |
| Status lights (Rest) | two red/green bicolour LEDs anti-parallel, colour chosen by PWM phase | `hatch_status_led` | GPIO23 common, GPIO13 Wi-Fi, GPIO32 lock |
| Status lights (Rest+) | three windows driven by the GreenPAK | `hatch_plus_indicator` ([Rest+ indicators](rest-plus-indicators.md)) | |
| Accelerometer | DA213 at 0x27 (MSA311 at 0x62 on some Rest+ units); orientation only | `hatch_accelerometer` | bus 0 |
| SD card | the stock sound library; a cache for web audio | `sd_cache` ([SD card cache](../esphome/README.md#sd-card-cache)) | power on expander P1_1 |
| RIoT+ power path | a GreenPAK (power latch, battery comparator) and a wireless-power IC | `hatch_plus_power` ([Rest+ power](rest-plus-power.md)) | bus 1; battery ADC GPIO39 |

## Getting a stock image

Download images with the fetcher in [`fetcher/`](../fetcher/README.md), using your own Hatch account. It saves them
to `firmware/`, where the tools expect them. Firmware binaries are vendor property and are git-ignored here.

## Reproducing the analysis

```sh
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
mkdir -p work
.venv/bin/python -I tools/split_segments.py firmware/riot_*.bin work
.venv/bin/python -I tools/dis.py firmware/riot_*.bin work/listing.txt
.venv/bin/python -I tools/xr.py work/listing.txt
.venv/bin/python -I tools/q.py work/listing.txt.xr byname hal_check_riot_hardware
.venv/bin/python -I tools/nm.py work/listing.txt.xr 40139334 | .venv/bin/python -I tools/dd.py
```

Details: [methodology.md](methodology.md).
