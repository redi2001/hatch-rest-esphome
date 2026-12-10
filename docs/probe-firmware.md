# Probe firmware: test plan

`esphome/hatch-riot-probe.yaml` is a **diagnostic** ESPHome firmware, not a replacement for the stock features. It
confirms or disproves items in [hardware-map.md](hardware-map.md) and [open-questions.md](open-questions.md) with
as little risk to the device as possible.

## Safety model

| Risk | Mitigation |
|---|---|
| Can't return to stock | `scripts/backup.sh` reads the whole flash **twice**, checks the hashes match, saves the eFuse summary and partition table. `scripts/restore.sh` writes it back and verifies. |
| Device is locked (flash encryption / secure boot) | `backup.sh` checks the eFuses and **stops** if either is on. Do not flash in that case. (Checked unit: unlocked, see [open-questions.md #9](open-questions.md).) |
| Bricking via a wrong strapping state | GPIO0 (I2C SDA) and GPIO5 (LED PWM) are strapping pins, used as stock uses them. Download mode stays available via GPIO0 + EN. |
| Corrupting the GreenPAK (power/battery logic) | **No code path writes to it.** The only I2C write path is hard-wired to expander address 0x58, registers 0x02–0x05 / 0x11. The I2C scan sends zero-length address probes only. |
| Writing an unknown chip | Expander writes are refused unless its ID register reads `0x23`. |
| Releasing pins stock never touches | P0_6, P0_7 and P1_4–P1_7 are never driven (releasing P0_6 wedged the bus). "Button pins to INPUT" writes only `CFG0 |= 0x1F`, exactly the stock config. |
| Driving an expander pin into a button (short to GND/VCC) | Writes need **"Expander writes armed"** (always off at boot). A pin seen changing as an input is **permanently refused** for that boot. Writes auto-revert to the boot snapshot after **30 s** and on disarm. One pin changes per action. |
| Over-driving LEDs | Each LEDC channel's `max_power` is the stock cap (50 / 37.5 / 25 / 25 %). All lights start OFF. |
| Loud audio / speaker damage | RTTTL beeps only, at 25 % gain, only on button press. |
| RIoT+ battery behaviour | No power-latch, charger or deep-sleep code. **Keep RIoT+ units on external power** for the whole session. The second I2C bus is added only via `riot-plus.yaml`, scan only. |
| Display MCU | UART frames only; never written over I2C. |
| Accelerometer (0x27) | Written only by "Accel: stock setup + start reading": the stock DA213 soft reset and 3 config registers (`0x0F–0x11 = 00 03 06`). Then read-only X/Y/Z once a second. |
| Unauthenticated re-flash over the network | API and OTA both use the encryption key from `secrets.yaml`; web-UI firmware upload is disabled (`web_server: ota: false`). |

## Prerequisites

1. Open the unit and solder to the ESP32 module's UART0 pads: TX = GPIO1, RX = GPIO3, plus GND, 3V3 (or keep the
   unit's own supply), EN and GPIO0. Pads and wiring: [serial-flashing.md](serial-flashing.md).
2. Use a 3.3 V USB-UART adapter. **Do not power the board from the adapter if it is also on its own supply.**
3. Enter download mode: hold GPIO0 low, pulse EN.

## Procedure

### 0. Backup (mandatory)

```sh
scripts/backup.sh /dev/ttyUSB0
```

If it prints `STOP`, do not continue.

Each full-flash read takes ≈6–8 min (460800 baud, 16 MB) and a serial hiccup can abort the second. Pass 1 is kept
in `backups/<mac>_<ts>/`; verify it with one more read at a safer baud:

```sh
scripts/backup.sh --verify-existing backups/<mac>_<ts> /dev/ttyUSB0 115200
```

A match writes `flash_full.bin.sha256` (what `restore.sh` checks). A mismatch keeps both reads and says to lower
the baud and retry.

### 1. Flash the probe (serial, once)

The **first** flash must be over serial: the stock firmware cannot install a third-party image
[over the air](#updating-over-the-air), and step 0 needs the serial connection anyway.

```sh
cd esphome
cp secrets.yaml.example secrets.yaml   # fill in Wi-Fi etc.
../.venv-esphome/bin/esphome run hatch-riot-probe.yaml --device /dev/ttyUSB0
```

Keep the serial console open (`esphome logs … --device /dev/ttyUSB0`): every probe result is logged there. Web UI:
`http://hatch-riot-probe.local/`.

### 2. Passive checks (no writes)

| Check | Expected (from static analysis) | Confirms |
|---|---|---|
| Boot log `Variant sense GPIO13/32/23` | all 0 → RIoT, all 1 → RIoT+ | variant detection |
| I2C scan on bus 0 | 0x58 ACK; probably 0x26 (accel), 0x70 (display) | I2C0 = GPIO0/22, addresses |
| Boot log `Expander ID=` | `0x23` → AW9523B | expander part |
| `Boot snapshot: OUT/CFG/GCR` | record these values | expander power-on state |
| Press each physical button, one at a time | one `P0_n` bit per button (expect P0_0..P0_4, active low); text sensor "bits seen toggling" grows | [open question 1](open-questions.md#1-expander-pin-overlap), button map |
| GPIO34 INT sensor | toggles low on button activity | expander INT pin |
| GPIO33 TOUCH | goes high on touch (may need touch-enable first, step 3) | TOUCH input |
| GPIO36 CONNECT | note the level with and without the power/base connected | CONNECT meaning |
| ADC GPIO35 / GPIO39 | record values | ID / supply sense |
| "Dump accelerometer 0x26" | non-`--` values; reg 0x01 = part ID | accelerometer address |
| RIoT+ only: add `riot-plus.yaml`, re-flash [over OTA](#updating-over-the-air) | bus 1 scan: 0x10 (GreenPAK), 0x60 (wireless power)? | I2C1 = GPIO13/23 |

Finish step 2 **before** arming writes: it fills the "seen toggling" guard with the real button pins.

**First boot results (RIoT teardown unit, MAC 90:38:0c:…):**

```
Variant sense GPIO13=0 GPIO32=0 GPIO23=0 -> RIoT
I2C bus 0 scan: Found device at 0x27, Found device at 0x58
Expander ID=0x23 (AW9523B). Boot snapshot: OUT=00 00 CFG=00 00 GCR=00
Register dump 0x58 [0x10..0x13]: 23 00 FF FF
Expander inputs initial P1:P0 = 00 00
WiFi Connected  IP 192.0.2.20  RSSI -51 dB
```

- Confirmed: variant detect, I2C0 pins and expander, AW9523B identity, Wi-Fi/OTA path.
- A later dump of **0x27** read part ID `0x13` = **MSA301/DA213 accelerometer**, not the ALS
  (resolves [#6](open-questions.md)).
- Button results ([hardware-map.md](hardware-map.md#buttons)): all five confirmed; P0_4 is brightness down, not the
  touch ring.

**I2C bus behaviour** (details: [hardware-map.md](hardware-map.md#gpio-expander-lines)):

- After a brownout the bus can come up wedged (`Recovery: failed, SCL is held low`, scattered `--` in dumps). Only
  a full power-cycle (not just EN) clears it. Use a supply that handles the ESP32 + PSRAM + radio current spikes.
- 2026-10-12: the main loop hung right after `Write expander reg 0x04 <- 0xFF` on a boot ~94 s old (device still
  pinged, web server dead) until a power-cycle. Afterwards
  `i2c.master: I2C bus is still busy but software timeout detected` once while idle, and "all pins to INPUT" failed
  silently twice before working.
- Idle baseline, expander at power-on default: ~2 errors per ~3,800 reads (≈0.05 %).
- A build that set **all** pins to INPUT at boot hung every time (the bootloader rolled it back) until a
  power-cycle. Released one at a time: **P0_5 harmless, P0_6 wedged the bus within ~4 ms**. Stock never changes
  P0_6/P0_7/P1_4–P1_7, so the probe doesn't either.
- Switching a load from the expander (P1_0 LED enable, even with every LED channel off) makes it NACK for
  ~10–25 ms; a transaction in that window can hang the IDF I2C driver until a power-cycle.
- The bus is unreliable for the first ~2 s after boot: the first ID read and register dump fail, then recover.

What the probe does about it:

- reads the expander only on GPIO34 INT low, with a 1 s fallback, instead of 20 Hz polling;
- runs the bus at 400 kHz like stock;
- waits 20 ms after every expander write, retries failed writes 3× at 10 ms spacing, logs the I2C error code and
  reverts a half-done INPUT switch (LED enable typically succeeds on attempt 3; the 30 s auto-revert restores
  cleanly with the LEDs lit);
- logs `I2C stats (30 s)` every 30 s: expander reads/writes and errors by code (2 = NACK, 3 = timeout,
  6 = unknown), plus totals since boot.

`buttons_at_boot: true` under `riot_probe:` (off by default) applies the stock button config (`CFG0 |= 0x1F`) at
boot **without arming** and makes it the `restore()` baseline. It is the one exception to "no writes unless
armed".

### 3. Display (UART only)

1. "Display: all segments", then "Display text" `1234`.
2. If nothing shows: change "Display UART parity" to `NONE`, then `EVEN`, and retry. Record which one works
   (open question 3).
3. Step "Display misc bits" 0–7. All digits show `8`; note which colon or dots appear (open question 4).
4. Step "Display brightness level" 0–15. **Level 0 is brightest and 15 is off**, and nothing shows until a
   visible level has been sent, so set one (e.g. 4) first.

**Results (2026-10-12):** parity ODD; bit 0 = colon; brightness inverted as above (open questions 3 and 4).

### 4. LEDs

Turn on each "LED chN" light at low brightness. If they stay dark, the LED driver needs its enable line: do
step 5 first and retry within the 30 s window. Record each channel's colour (open question 2).

### 5. Expander outputs (guarded)

1. Turn on **"Expander writes armed"**. Don't press buttons while armed.
2. Press "Hypothesis: LED enable = P1_0 high", then within 30 s turn on an LED channel.
3. "Hypothesis: amp enable = P1_2 high", then within 30 s "Audio: short beep".
4. "Hypothesis: touch enable = P0_5 high", then touch the top and watch GPIO33.
5. If a hypothesis fails, try "Expander P0 push-pull (stock mode)" (the stock driver sets it), or step through
   other pins with "Expander test pin" + "Expander: drive test pin".
6. Turn "Expander writes armed" off when finished. This restores the boot snapshot.
7. SD power: "Hypothesis: SD power = P1_1 high", wait ≥1 s, then "SD: probe card (read-only)". It initialises the
   card on the stock slot and logs its type/name/size: card registers only, no filesystem mount, no data I/O.
   Without SD power it logs `SD: no card response`.

   **"SD: list files (read-only mount)"** (needs arm):
   - Powers P1_1 itself, waits 1 s, mounts the FAT volume and logs the tree from "SD: list start folder"
     (default `/`) down "SD: list depth" levels (default 4): up to 400 files with size and date, a count and size
     per folder (totals count every file), WAV formats, small `.txt` contents and free space.
   - Read-only: the disk driver stands in for IDF's SDMMC driver, the volume reports write-protected, and the
     write hook refuses anything that gets through. The final log line counts refused writes (expect 0).
   - The 30 s auto-revert cuts card power; a listing still running fails with read errors. Harmless.
   - `could not power the card` = the expander NACKed the power-on write; press again.
   - The listing paces itself at 30 ms per line (each line takes ~11 ms on the 115200-baud UART). At 5 ms the
     main loop's unbounded log drain never finished and the **task watchdog reset the unit** (2026-10-14). Any
     background task that logs heavily needs the same pacing.

   **"SD: play file (read-only)"**:
   - Plays "SD: file to play" from the same mount through the I2S speaker at volume 0.5, for up to 20 s.
   - `.mp3`: ESPHome's MP3 decoder, always sent as stereo (mono is duplicated); needs the `psram:` block.
     Anything else is treated as WAV: 16-bit PCM, mono or stereo, `JUNK`/`LIST` chunks skipped.
   - Powers the card, starts the speaker, switches the amp (P1_2) on once I2S is running (enabling it first
     pops), then reverts both pins.
   - "SD: mix stereo WAV to mono" is off by default: see
     [hardware-map.md](hardware-map.md#playback-from-the-card).
   - If the unit stops answering the API after a crash and stays in safe mode even after a reflash, unplug it for
     10 s (same section).
8. Accelerometer: "Accel: stock setup + start reading", then watch "Accelerometer XYZ (g)" while turning the unit.
   "(upright)" = the stock test (Z < −0.5 g), i.e. sitting normally.
9. Status LEDs (RIoT): "Status: Wi-Fi window" / "Status: lock window" → off / green / red / amber, driven exactly
   like stock ([hardware-map.md](hardware-map.md#status-leds-riot)). The LEDC setup runs on first use: done at
   boot (before ESPHome's own LEDC outputs started), the duties read back correctly but nothing lit; cause not
   pinned down.

A "Hypothesis" button refused because the pin was seen toggling as an input answers open question 1 by itself:
the pin is a button, not an enable line.

### 6. Back to stock (optional)

```sh
scripts/restore.sh /dev/ttyUSB0 backups/<mac>_<timestamp>
```

## Updating over the air

After the first flash every change is an ordinary ESPHome OTA over
Wi-Fi, so the unit can be closed up:

```sh
cd esphome
../.venv-esphome/bin/esphome run hatch-riot-probe.yaml   # no --device; picks the network upload
```

OTA uploads use the encryption key from `secrets.yaml` (`ota: platform esphome`, with `encryption:`). The web-UI
upload endpoint is disabled, so that key is the only way in.

**Rollback** (`enable_ota_rollback: true` = `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`, paired with `safe_mode:`),
confirmed on hardware:

- A freshly OTA'd image must run and connect for `Successful after: 60s` to be marked valid
  (`esp_ota_mark_app_valid`).
- If it resets before then (a crash **or a brownout**), the bootloader reverts to the previous image on the next
  boot and logs:

  ```
  OTA rollback detected! Rolled back from partition 'app1'
   The device reset before the boot was marked successful
  ```
- `dump_config` prints `Bootloader rollback: support unknown` (an ESPHome reporting quirk); rollback fires anyway.
- `safe_mode` (`Invoke after: 10 attempts`, `Duration: 300s`) is the app-level backstop on top.
- The stock firmware's "rollback cancelled" and "three-pings validation" logs are a separate vendor mechanism.

⚠ On an unstable supply the new image kept browning out inside the 60 s window, so every OTA was rolled back and
the update appeared not to "take". Either power the board from a stable 3.3 V supply, or flash that build **over
serial** (a serial write boots directly, with no pending-validation state to roll back).

### Installing from stock without serial

The stock update command (`WSUP` → `ota_update_primary_from_url`) installs an application image from a URL, and
stock 7.1.503 and newer accept an ESPHome image that way over Bluetooth: [Installing on a stock Hatch](install.md).
The procedure above assumes a serial first flash, which also gives the full backup. Command table:
[firmware-architecture.md](firmware-architecture.md#update-path).

## Recording results

Update [hardware-map.md](hardware-map.md) (change `[I]` to `[O, hw]`) and close items in
[open-questions.md](open-questions.md). Include the serial log excerpt for each.
