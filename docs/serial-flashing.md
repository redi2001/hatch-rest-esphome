# Serial backup and first flash

A Rest or Rest+ does not need this to install: it [installs over Bluetooth](install.md), unopened. Serial is for
recovery and for a full-flash backup, the only way back to stock.

Before you start:

- **Back up first.** The backup is the only way back to stock, and it holds the unit's device certificates and
  Wi-Fi credentials: keep it safe and private. If the backup script prints `STOP`, don't continue.
- Never 5 V logic. Never two supplies on 3V3 at once.
- `esphome/hatch-rest.yaml` is for the Rest. **Never put it on a Rest+.**
- There is no usable header: no breakout or test-pad cluster on RIoT Main has all the pins (the through-holes
  next to the module don't). The wires go straight onto the ESP32-WROVER-E module's edge pads, 1.27 mm apart.

## What you need

- The main board out of the unit ([teardown.md](teardown.md), steps 1–11).
- A **3.3 V** USB-to-serial adapter (CP2102, CH340, FT232 or similar).
- A fine-tip soldering iron, flux, thin wire (30 AWG wire-wrap wire works well) and magnification.
- Kapton tape, so the wires don't pull the pads off.
- `.venv-esphome`, set up as in [esphome/README.md](../esphome/README.md#build).

## Soldering to the module

| Signal | Module pad (ESP32-WROVER-E pin) | Connect to |
|---|---|---|
| GND | 38 | adapter GND |
| 3V3 | 2 | 3.3 V supply (see [Power](#power)) |
| EN | 3 | a wire you can briefly touch to GND (reset) |
| IO0 | 25 | GND while resetting = download mode |
| TXD0 (GPIO1) | 35 | adapter **RX** |
| RXD0 (GPIO3) | 34 | adapter **TX** |

Pin numbers follow the
[ESP32-WROVER-E datasheet](https://www.espressif.com/sites/default/files/documentation/esp32-wrover-e_esp32-wrover-ie_datasheet_en.pdf):
antenna at the top, shield facing you, pins 1–14 run down the left side, 15–24 along the bottom, 25–38 up the
right side. Check against the datasheet before soldering.

1. Tin the wire ends.
2. Tack each wire to the side of its pad with a little flux.
3. Check for bridges to neighbouring pads before powering up.

- Use GND pin 38, not pin 1: pins 1–3 (GND, 3V3, EN) sit side by side.
- IO0 is also the I2C SDA line. Holding it low only matters at reset; release it to boot normally.

## Power

Out of the unit, nothing else powers the board. Feed the module's 3V3 pad from the adapter's 3.3 V pin; that is
enough for the backup and the flash. If reads fail or the chip resets, use a separate 3.3 V supply with its GND
tied to the adapter's GND.

## Download mode

By hand; the adapter's DTR/RTS are not wired for auto-reset.

1. Hold **IO0 to GND**.
2. Briefly touch **EN to GND** (or power up) and release it.
3. Release IO0, or keep it grounded for the whole session.

Check the connection (read-only):

```sh
.venv-esphome/bin/esptool --port /dev/ttyUSB0 chip-id
```

It prints the chip type (ESP32-D0WD-V3) and the MAC address.

## 1. Back up the stock flash (mandatory)

```sh
scripts/backup.sh /dev/ttyUSB0
```

It never writes to the device. It checks the eFuses (and stops if flash encryption or secure boot is on), reads
the whole 16 MB flash twice, compares the reads and saves to `backups/<mac>_<timestamp>/`. Each read takes 6–8
minutes.

If the second read fails, verify the first with one more read at a lower baud:

```sh
scripts/backup.sh --verify-existing backups/<mac>_<timestamp> /dev/ttyUSB0 115200
```

## 2. Flash ESPHome

1. Put the module in download mode.
2. Build and flash from this repo:

   ```sh
   cd esphome
   ../.venv-esphome/bin/esphome run hatch-rest.yaml --device /dev/ttyUSB0
   ```

   or write the ESPHome Builder's **Manual download** image ("Factory format"):

   ```sh
   .venv-esphome/bin/esptool --port /dev/ttyUSB0 write-flash 0x0 hatch-rest.factory.bin
   ```

3. Release IO0 and reset (touch EN to GND). The device boots ESPHome and joins Wi-Fi. Watch it with
   `esphome logs hatch-rest.yaml --device /dev/ttyUSB0`.

## 3. Finish

Once Home Assistant sees it, later updates go over the air ([esphome/README.md](../esphome/README.md)). Remove
the wires and reassemble ([teardown.md](teardown.md#reassembly)).

## Going back to stock

Same wiring, download mode:

```sh
scripts/restore.sh /dev/ttyUSB0 backups/<mac>_<timestamp>
```

It checks the backup's checksum and that the MAC matches, asks for confirmation, then writes and verifies the
whole flash.

## Replacing the module

For a chip that is locked (flash encryption or secure boot in eFuses) or dead.

| | |
|---|---|
| Part | genuine Espressif **ESP32-WROVER-E-N16R8**: PCB antenna (not IPEX/U.FL), 16 MB flash, 8 MB PSRAM. Confirmed from the [teardown](teardown.md) and `esptool flash-id`; board "RIoT Main V1.5" |
| Rework | module-level hot air (castellated 18 × 31 mm module) |
| Result | blank eFuses. One way: the stock firmware's encrypted NVS (device certificates, Wi-Fi) is lost, so there is no return to stock |
