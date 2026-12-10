# Hardware map

Pins, buses and addresses, with the code address each fact came from.

## How to read this

| Tag | Meaning |
|---|---|
| **[O]** | Observed: read directly from code or constant data. The address is given. |
| **[O, Ghidra]** | [O], from the Ghidra pass ([methodology.md](methodology.md)). |
| **[I]** | Inferred: a reasonable reading, not directly proven. |
| **[O, hw]** | Confirmed on the physical board. See [teardown.md](teardown.md). |

- Addresses are virtual addresses in firmware 7.1.644. Names in `<>` are auto-names from strings the function
  references ([methodology.md](methodology.md)).
- **Device:** Hatch **Rest (2nd gen)**, model **HBREST2**, the firmware's "RIoT". Main board silkscreen "RIoT Main
  V1.5" (2021-06-5). [O, hw] entries are from this teardown unit unless they say otherwise.
- The same firmware runs on "RIoT+" (hw type 2). **RIoT+** / **RIoT** (hw type 1) mark items on one variant only:
  [Board-variant detection](#board-variant-detection).
- "Probe" = [probe-firmware.md](probe-firmware.md). "Hatch Rest" = the replacement ESPHome firmware.

## SoC

| Item | Value | Tag / evidence |
|---|---|---|
| Chip | **ESP32-D0WD-V3** (classic, dual-core Xtensa LX6, rev v3.0, 240 MHz) | [O, hw] `esptool` chip detect; [O] image header `chip_id 0` |
| Module | **ESP32-WROVER-E-N16R8**, PCB-antenna variant | [O, hw] can marking ([teardown](teardown.md)); PSRAM driver + himem use → 8 MB |
| Flash | 16 MB, JEDEC `20 40 18` (manufacturer `0x20` = XMC) | [O, hw] `esptool flash-id`; XMC matches the firmware's `Unsupported XMC model` handling |
| Security | **eFuses unlocked**: flash encryption OFF (`FLASH_CRYPT_CNT=0`), secure boot v1/v2 OFF (`ABS_DONE_0/1=False`), UART download + JTAG enabled, no RD/WR-disable | [O, hw] `espefuse summary` |
| SDK | ESP-IDF v5.5.4 | [O] app descriptor |
| Entry | `0x40081b5c` | [O] image header |

Image segments:

| # | Load address | Length | Region |
|---|---|---|---|
| 0 | `0x3f400020` | `0xc218c` | DROM (rodata, strings) |
| 1 | `0x3ffbdb60` | `0xde64` | DRAM (.data) |
| 2 | `0x400d0020` | `0x1571f0` | IROM (flash code) |
| 3 | `0x3ffcb9c4` | `0xa498` | DRAM |
| 4 | `0x40080000` | `0x1d754` | IRAM |
| 5 | `0x50000298` | `0x80` | RTC slow memory |

## Direct GPIOs (summary)

| GPIO | Use | Tag |
|---|---|---|
| 0 | I2C0 SDA (also a strapping pin) | [O] |
| 2 | SD D0 | [O] |
| 4 | LED PWM ch3 | [O] |
| 5 | LED PWM ch0 | [O] |
| 13 | I2C1 SDA (RIoT+) / variant sense | [O] |
| 14 | SD CLK | [O] |
| 15 | SD CMD | [O] |
| 18 | LED PWM ch1 | [O] |
| 19 | LED PWM ch2 | [O] |
| 21 | I2S DOUT | [O] |
| 22 | I2C0 SCL | [O] |
| 23 | I2C1 SCL (RIoT+) / variant sense | [O] |
| 25 | I2S WS/LRCLK | [O] |
| 26 | I2S BCLK | [O] |
| 27 | UART1 TX → display MCU | [O] |
| 32 | variant sense | [O] |
| 33 | TOUCH input (touch controller output) | [O] |
| 34 | GPIO-expander interrupt (input-only) | [O] `gpioe_config_interrupt` → `0x401c518c` with pin `0x22` |
| 35 | ADC1_CH7: hardware-ID voltage (RIoT) | [O] |
| 36 | CONNECT = bottom button, active low (input-only); ADC1_CH0 sampled by the ULP | [O]; **[O, hw]** button |
| 39 | ADC1_CH3: battery / supply voltage (RIoT+) | [O] |

On RIoT, GPIO13, GPIO23 and GPIO32 drive the [status LEDs](#status-leds-riot).

## I2C

`<i2c_task_init>` `0x401c6190` [O]: legacy `i2c_param_config`, master, **400 kHz** (`0x61a80`), internal pull-ups
**disabled**. One I2C job task (`i2c_task_main`) carries all traffic and sends dummy transactions at boot to
recover the bus.

| Bus | SDA | SCL | Present on |
|---|---|---|---|
| I2C0 | **GPIO0** | **GPIO22** | all |
| I2C1 | **GPIO13** | **GPIO23** | RIoT+ only (set up when hw type == 2) |

**[O, hw]** Probe scan of bus 0 (GPIO0/GPIO22) on the RIoT teardown unit:

| Address | Result |
|---|---|
| **0x58** | expander (ID read `0x23`) |
| **0x27** | accelerometer; not predicted ([open-questions.md #5/#6](open-questions.md)) |
| 0x10, 0x60 | absent (RIoT+ only) |
| 0x70 | absent (display is UART, not I2C) |

**[O, hw] Bus reliability (2026-10-12):** bus 0 fails on back-to-back transactions with ESPHome's (new IDF
`i2c_master`) driver.

| Read pattern | Result |
|---|---|
| Register dumps at 400 kHz | ~65 % of reads failed |
| Register dumps at 100 kHz | ~47 % failed |
| 5 ms between reads | ~8 % failed (the first read of each burst) |
| Spaced polling (1 read/s) | clean |

- A few reads returned wrong data (`0xFF`) without an error.
- A failed transaction sometimes hung the driver (watchdog reset into a still stuck bus, power cycle needed).
- The boot-time bus scan showed phantom addresses.
- The replacement firmware drives the expander with its own **bit-banged I2C** (~50 kHz, timeouts on every wait, bus
  clear at boot and after errors, verified writes, inputs accepted only when two reads agree): 0 bus errors and
  clean OTA restarts since.
- Root cause on the wires not measured (needs a scope / logic analyser on SDA/SCL).

### I2C devices

The firmware stores 8-bit (R/W-shifted) addresses; 7-bit addresses are listed here.

| Device | 7-bit addr | Evidence | Notes |
|---|---|---|---|
| GPIO expander, Awinic (**AW9110B driver**; chip possibly AW9523B) | **0x58** | [O] `gpioe_init_device` `0x401c7018` stores `0xB0`; check in `0x40139bb8` compares to `0xB0`; **[O, hw]** probe read ID reg `0x10` = `0x23` | **[O, Ghidra]** stock uses the **AW9110B** driver (`gpioe_init_device(0)` leaves type = 0 → `gpioe_aw9110b_config_pins`, 10 pins). ID `0x23` is AW9523B's, but the AW9110B may report the same: chip identity unconfirmed (the package mark would settle it). Register layout 0x00–0x07/0x11 is compatible either way. Interrupt on GPIO34. Boot snapshot `OUT=0000 CFG=0000 GCR=00`. |
| GreenPAK (Renesas SLG46xxx) | **0x10** programmed, **0x08** blank | [O] `<greenpak_find>` `0x40117444` uses 8-bit `0x20` / `0x10` | Power latch, battery-voltage comparator (adjustable Vref), charge enable. The firmware compares and can **reprogram the GreenPAK NVM** (`greenpak_program_nvm`). RIoT+ only. |
| Accelerometer, MiraMEMS **DA213** (ID `0x13`) | **0x27** (firmware tries 0x26, 0x27, 0x62) | [O] `<accelerometer_init>` `0x400ff590`: soft reset `0x00 ← 0x24`; at 0x27 → `accelerometer_da213_setup` `0x400ffac0` writes `0x0F–0x11 = 00 03 06`. **[O, hw]** ID `0x13`; stock setup + axis reads work. | **Orientation only**: the DA213 driver has no tap support; tap detection exists only for the 0x26 parts. See [Accelerometer](#accelerometer-da213), [open-questions.md #6](open-questions.md). |
| Wireless-power IC | **0x60** | [O] `<wireless_power_find>` `0x401dffe8` uses 8-bit `0xC0` | Status, temperature, output-voltage set. [I] RIoT+ only. |
| Display MCU (I2C side) | **0x70** | [O] `<GPIO_Clock_IIC_shutdown>` `0x401380f4` writes `0x20` to 8-bit `0xE0` | Shutdown only. Display data goes over UART ([Clock display](#clock-display)). |

## GPIO expander lines

`set_level(dev, pin, level)`: level 0 = INPUT (error), 1 = LOW, 2 = HIGH. Callers pass `on + 1`, so "on" drives the
pin high.

**[O, Ghidra]** The driver in use is `gpioe_aw9110b_*`; its pin → bit table is at
**`0x3f4a8c18`** (`gpioe_aw9110b_set_level` `0x401c73bc`). The AW9523B driver's identity table at `0x3f4a8c9e` is
never used. "P0"/"P1" are register bytes 0x00/0x02/0x04 and 0x01/0x03/0x05 (the AW9110B's ports A and B).

| Logical pin | Bit | Function | Evidence |
|---|---|---|---|
| 0 | **P1_0** | LED driver enable | [O] `<hal_enable_leds>` `0x401398e0`; **[O, hw]** driving it high lit the ring (ch0 = red) |
| 1 | **P1_1** | SD card power | [O] `_set_enabled` `0x4010e330` ("Turning SD card %s"); **[O, hw]** high → card answers init, low → no response |
| 2 | **P1_2** | Audio amplifier enable | [O] `_set_enabled` `0x40104ba8` (`audio_amp`); **[O, hw]** high → chime audible, low → same I2S playback silent |
| 3 | **P1_3** | ID_OUT (drives a resistor divider for hardware-ID sensing) | [O, Ghidra] `<_enable_id_out>` `0x40139028` calls `set_level(dev, 3, on + 1)` and reads it back; **[O, hw]** high → GPIO35 0.14 V → 1.67 V |
| 4–8 | **P0_0–P0_4** | Buttons (inputs, interrupt enabled) | [O] config table; **[O, hw]** see [Buttons](#buttons) |
| 9 | **P0_5** | Touch controller enable | [O] `<hal_enable_touch_controller>` `0x40139a78`; **[O, hw]** needs P0 push-pull (GCR bit 4): high → touches show on `GPIO33` |
| none | P0_6, P0_7, P1_4–P1_7 | Not part of the AW9110B model; **never changed by stock** | [O, Ghidra] config is read-modify-write, so they keep their power-on state (output, low) |

Boot config (`gpioe_aw9110b_config_pins` `0x401c70d4`, table `0x3f4a8b4c`: entries 0–3 and 9 = 1 → output, rest
→ input):

| Register | Stock setting |
|---|---|
| CFG | `P0 |= 0x1F` (buttons in); P1_0–P1_3 and P0_5 outputs |
| OUT | low for those output pins |
| Interrupts | enabled on the button pins |
| GCR | bit 4 set (port 0 push-pull) |

- **[O, hw] Do not release P0_6.** Driving it high in open-drain mode wedged the I2C bus within ~4 ms (2026-10-12):
  expander NACKs, then a hang until a full power-cycle. Releasing P0_5 for 30 s was harmless.
- The probe refuses to change P0_6, P0_7 and P1_4–P1_7; its "button pins to INPUT" writes only `CFG0 |= 0x1F`.

## Night-light LEDs (LEDC)

`<LED_task_main>` `0x4013af30` [O]. Configs are static structs in DRAM.

- **Timer** (`0x3ffbf6e0`): high-speed mode, timer 0, **12-bit** resolution, **19 500 Hz** (`0x4c2c`).
- **Channels** (`0x3ffbf650` + n×0x24), faded with `ledc_set_fade_with_time`:

| LEDC ch | GPIO | Colour **[O, hw]** | Duty scaling (16-bit input → 12-bit duty) | Effective max |
|---|---|---|---|---|
| 0 | **GPIO5** | red | `v >> 5` | 50 % |
| 1 | **GPIO18** | green | `(v * 3) >> 7` | 37.5 % |
| 2 | **GPIO19** | blue | `v >> 6` | 25 % |
| 3 | **GPIO4** | white | `v >> 6` | 25 % |

- The scaling is in `0x4013a330`; bypassed when the hardware-info byte equals 5.
- [I] Channel order is **R, G, B, W**: the LED message's four u16 fields go to ch0..ch3 in order, and the routine
  JSON uses `{"r","g","b","w"}` in that order. **[O, hw] 2026-10-12:** each channel lit on its own gives ch0 red,
  ch1 green, ch2 blue, ch3 white.
- **[O, hw]** Emitters: a separate LED ring board (`SKT1841LWAAW 622042B-U5`) with **12 RGB LEDs (D1–D12) + 12
  white LEDs (W1–W12)**. R/G/B drive the colour LEDs in common; the 4th channel drives the whites.
- **[O, hw]** No light unless the expander **LED enable**, **P1_0** (logical pin 0), is high. Switching it on makes
  the expander NACK for ~10–25 ms (even with every channel off): space the writes after it
  ([probe-firmware.md](probe-firmware.md)).
- RIoT (hw type 1) also sets up LEDC from stack-built configs in `hal_check_riot_hardware` (`0x40139606`). Not
  decoded; check whether they override the table above on RIoT.

## Audio (I2S)

`_install` `0x40104f6c` (`audio_driver_i2s.c`) [O]. IDF 5 `i2s_std` driver, TX only:

| Field | Value |
|---|---|
| Sample rate | runtime (`0x3ffbe7cc`), from the file being played |
| Clock source | default (PLL_F160M) |
| MCLK multiple | 256 |
| Data bit width | 16 |
| Slot mode | runtime channel count (`0x3ffbe7c8`); mono → slot mask RIGHT (2), stereo → BOTH (3) |
| WS width | 16, Philips (bit_shift = 1) |
| **MCLK** | −1 (unused) |
| **BCLK** | **GPIO26** |
| **WS** | **GPIO25** |
| **DOUT** | **GPIO21** |
| DIN | −1 |

- [I] No MCLK and no codec register setup: a digital-input class-D amp (MAX98357A-style).
- `AUD_Codec` / `AUD_SDEC` are ESP-ADF *software* decoders (WAV, MP3).
- Amp enable: expander logical pin 2 = **P1_2**.
- Channel count comes from the hardware ID: [Hardware version / ID](#hardware-version--id).
- Sounds play from the SD card (`/mnt`). Files are downloaded from `images.hatchbaby.com` / `assets.ctfassets.net`
  and cached by path (`audio_filepath_cache`).

**[O, hw] 2026-10-12** (probe: I2S BCLK 26 / WS 25 / DOUT 21, 16 kHz 16-bit mono, RTTTL at 25 % gain):

- P1_2 high: the chime played audibly (3 plays, clean).
- ~12 s after the auto-revert set P1_2 low, the same playback completed on I2S but was **silent**.
- Switching P1_2 on shows the same ~10–25 ms expander NACK window as the LED enable (write succeeded on attempt 3).

## Clock display

A separate display MCU on **UART1 TX = GPIO27**: [display-protocol.md](display-protocol.md). Its I2C side (0x70) is
only used for shutdown.

## Buttons

- `0x40139bb8` [O] builds a button bitmask; it only runs when the expander is at 0x58.
- The expander's input byte is cached at `0x3ffd8843`, updated by `<hal_i2c_rx_callback>` `0x40138fdc` from the
  expander interrupt.
- **[O, Ghidra]** `GPIO_task1_service` `0x40138b68` turns the mask into button-event IDs, debounced: a bit must match
  its previous sample before a change is queued.

| Mask bit | Source | Active | Button **[O, hw]** | Button ID |
|---|---|---|---|---|
| 0 | expander input bit 0 = P0_0 | low | Volume up | 4 |
| 1 | expander input bit 3 = P0_3 | low | Volume down | 3 |
| 2 | expander input bit 1 = P0_1 | low | Brightness up | 1 |
| 3 | expander input bit 4 = P0_4 | low | Brightness down | 2 |
| 4 | expander input bit 2 = P0_2 | low | Night light | 9 |
| 5 | **GPIO36** ("CONNECT") | low | **Bottom button** | **7** |
| 6 | **GPIO33** ("TOUCH") | high | Touch (top) | 5 |

Expander input bits 0–4 = P0_0–P0_4 = logical pins 4–8: no overlap with the enable outputs (on P1).

**[O, hw]** (probe):

- The five front buttons are **active-low**: idle high (`P0 = 0x1F`), each press pulls one bit to 0. Confirmed
  2026-10-12: each pressed twice, only its own bit moved (`seen_toggling = 001F`).
- They are readable only in **input** mode. On this unit the pins default to *outputs* (reading a constant 0x00), so
  stock sets `CFG0 |= 0x1F` first. The probe's "button pins to INPUT" does the same.
- The brightness rocker is two switches (up/down); pressing its middle fires both P0_1 and P0_4.
- `GPIO33` TOUCH goes high while the top is touched, once the touch controller is enabled (P0_5 high with port 0
  push-pull; [open-questions.md #12](open-questions.md)).
- `GPIO36` "CONNECT" is the **button on the bottom of the unit**: idle high, low while pressed; no expander bit
  moves (2026-10-12).

**[O, Ghidra]** The button task (`butt_task_main` `0x401372b4`) handles single taps, tap counts, long press →
shutdown, the nightlight button and the "swap" button. For button 7 (not checked on stock hardware):

- No short-press action.
- **Held more than 2 s: logs "BT triggered"** and starts Bluetooth setup: calls `0x4010cde4`, queues a message,
  switches a mode via `0x40103550(1)` and sets a 600 s timeout (`+0x3a8 = 600`). That is the BLE pairing / Wi-Fi
  provisioning window, hence "CONNECT".
- The same check also fires while volume down (ID 3) is held, as long as brightness down (ID 2) isn't.
- The "Shutting down due to %d" long-press paths are IDs **5 (touch top, >1 s)** and 0xB, not this button.
- The "Power button pressed for 2/5 seconds" strings belong to the RIoT+ `power_task`.

## Accelerometer (DA213)

Address and setup: [I2C devices](#i2c-devices).

| Item | Value | Evidence |
|---|---|---|
| Read | 6 bytes from reg `0x02` (X, Y, Z little-endian int16), each `/ 4` → 14-bit counts | [O] `0x400ffa50` |
| Scale | **4096 counts = 1 g** (±2 g) | [O] `0x400ffa50` |
| "Is upright" | **Z < −0x7FF** (≈ −0.5 g) | [O] `0x400ffb1c` |

**[O, hw] 2026-10-12** (probe ran the stock setup, then read once a second while the unit was turned):

| Position | X | Y | Z | Stock "upright" |
|---|---|---|---|---|
| Sitting normally | 0.0 | −0.05 | **−1.02 g** | yes |
| On one side / the other | **−1.0** / **+1.0** | ~−0.3 | ~0 | no |
| Upside down | 0.0 | −0.1 | **+1.0 g** | no |
| Tilted face-forward / face-back | ~0 | **+0.9** / **−1.05** | ~0 | no |

Z points up out of the base. "Upright" = sitting normally; any tilt past ~60° clears it.

**[O, Ghidra] What uses it:**

- `hal_call_every_second` reads the axes every second.
- The periodic status/clock updater `0x4013866c` calls `accelerometer_is_device_upright` and queues a **type-2
  message to the segment-display queue** (`0x3ffd883c`, handled in `GPIO_task1_service`): **upright → status bits =
  0** (all indicators off); **not upright → status bits = `0x40134574()`**:

| Status bit | Source |
|---|---|
| 0 / 4 | connection state (event group + `0x40132a20`) |
| 2 | set when a counter at `+0x3ac` is non-zero |
| 1 / 5 | battery level (RIoT+ only) |

- `GPIO_task1_service` turns bit pairs (0/4, 1/5, 2/6) into three indicator states 0–3 for `0x40139c34`, which on
  RIoT drives **LEDC low-speed channels 1 and 2** (indicators 0 and 2; indicator 1 is RIoT+-only).
- So the **status LEDs only show while the unit is tipped over / upside down**; presumably they sit on the bottom,
  next to the CONNECT button ([Status LEDs](#status-leds-riot)). Not checked on stock firmware.
- In factory-test mode (`0x401198b8`/`0x4011987c` toggle a flag) the same check instead sends a type-2 message to
  the LED task to light one of two colours by orientation.

## Status LEDs (RIoT)

**[O, Ghidra]** `hal_check_riot_hardware` (RIoT branch, `*0x3ffd8844 == 1`) configures a **low-speed LEDC timer 0,
12-bit, 171 Hz** and three channels from stack-built configs, on the pins RIoT+ uses for I2C1 and variant sense:

| LEDC (low-speed) ch | GPIO | Initial duty | Driven by | **[O, hw]** LED |
|---|---|---|---|---|
| 0 | **GPIO23** | 0x800 | **nothing**: fixed 50 % reference for both indicators | common side of both bicolour LEDs (shared red) |
| 1 | **GPIO13** | 0x800 | indicator 0 (connection state) via `0x40139c34` | **Wi-Fi** icon bicolour LED |
| 2 | **GPIO32** | 0x800 | indicator 2 (`+0x3ac` flag) via `0x40139c34` | **lock** icon bicolour LED |

**[O, hw] 2026-10-12:**

- Three LEDs behind two icon windows on the case: **Wi-Fi** and **lock** (the toddler lock, which disables the
  hardware buttons).
- One pin driven alone (others low): GPIO23 lights **both** windows red; GPIO13 lights the Wi-Fi window green;
  GPIO32 lights the lock window green.
- **Wiring:** each window is a **red/green bicolour LED wired anti-parallel between GPIO23 and its own pin** (GPIO13
  = Wi-Fi, GPIO32 = lock): current GPIO23 → pin lights red, pin → GPIO23 lights green. Proof: GPIO23 and GPIO13
  at the same in-phase 50 % PWM → the Wi-Fi window goes **dark** while the lock window stays red.

**How stock drives it [O, Ghidra]:** nothing changes GPIO23 after boot (no `ledc_set_duty*`, fade or GPIO call on
low-speed ch0 / pin 23 on RIoT), so it is a constant 50 % square wave. `0x40139c34` sets the indicator pin's duty
and phase against it with `ledc_set_duty_with_hpoint` (duty, hpoint), where `*0x40110d28 = 0x800`:

| Indicator state | Pin duty, hpoint | vs GPIO23 | Colour |
|---|---|---|---|
| 0 | `*0x40110d28` = 0x800, 0 | in phase | **off** |
| 1 | 0x1000 (100 %), 0 | high while 23 is low | **green** |
| 2 | 0, 0 | low while 23 is high | **red** |
| 3 | `*0x40110d28` = 0x800, `*0x40110d28` = 0x800 | anti-phase | **red + green = amber** |

- From the status bits (`GPIO_task1_service`): bit *n* alone → red, bit *n+4* alone → green, both → amber, none →
  off (n = 0 Wi-Fi, 2 lock).
- **[O, hw] 2026-10-12:** the probe reproduces the stock scheme (same timer, GPIO23 fixed at 0x800; "Status:
  Wi-Fi/lock window" selects): all four states (off, green, red, **amber**) work in both windows.
- Indicator 2's `+0x3ac` flag is therefore the **toddler-lock** state. Stock shows both only while the unit is not
  upright ([Accelerometer](#accelerometer-da213)).
- Pins and colours are confirmed on hardware with the probe's "Status LED" lights; the stock state → duty mapping is
  not.
- On RIoT+ the same indicators are instead written as codes `0x17/0x11/0x10` (not traced).

## Power path (RIoT+)

Reads ADC1_CH3 (GPIO39), then finds and checks the GreenPAK (bus 0). The power task (`power_task_*`) handles:

- battery percentage via the GreenPAK comparator (it moves Vref to bracket the battery voltage);
- two charge levels;
- external and wireless 5 V detection;
- the power button, critical-battery shutdown, and the wireless-power IC.

## Board-variant detection

`<hal_riot_check_i2c_pins>` `0x401391d8` [O] sets **GPIO13, GPIO32, GPIO23** as inputs with the internal pull-down
on, waits 50 ticks, then reads them.

| Reading | Result | Log |
|---|---|---|
| All three low | **"RIoT"** (hw type 1) | `RIoT Hardware found.` |
| Pins 13 and 32 high (and 23 high) | **"RIoT+"** (hw type 2) | `RIoT Plus hardware found.` |
| Anything else | defaults to RIoT+ | an error |

- The hw type is stored at `0x3ffd8844` and read through `0x40139d14`.
- [I] On RIoT+ these pins carry the second I2C bus, whose external pull-ups pull them high.
- **[O, hw]** The probe read `GPIO13=0 GPIO32=0 GPIO23=0 → RIoT` on the teardown unit: pins and the all-low = RIoT
  decoding confirmed.

## Hardware version / ID

**[O, Ghidra]** `hal_update_hardware` `0x40139874` calls `hal_check_riot_hardware(7)`, which returns a version
`major.minor.id`, logs `HW v%d.%d.%d`, and stores it at `0x3ffbdec0 + 0x11..0x13`:

- **major** = 7 on RIoT, 8 on RIoT+ (from the GPIO13/32/23 sense). **minor** = 0.
- **id** (RIoT: `adc1_config_width(12 bit)`): the firmware toggles ID_OUT (P1_3) and reads ADC1_CH7 (GPIO35) raw
  with ID_OUT off, then on (`esp_adc_cal`, 11 dB). `0x401d6da8(v_off, v_on)` looks the voltage up in a range tree:
  **v_on** in tree `0x3f4ac110` if v_on ≤ 2999 mV, otherwise **v_off** in tree `0x3ffc05e4`:

| v_on (mV) | id | | v_off (mV), when v_on > 2999 | id |
|---|---|---|---|---|
| 18–282 | 4 | | 18–282 | 8 |
| 318–582 | 3 | | 379–643 | 15 |
| 720–984 | 2 | | 772–1036 | 14 |
| 1111–1375 | 1 | | 1154–1418 | 13 |
| **1518–1782** | **0** | | (1571–1835?) | (12?) |
| 1925–2189 | 7 | | 1952–2216 | 11 |
| 2316–2580 | 6 | | 2334–2598 | 10 |
| 2718–2982 | 5 | | 2727–2991 | 9 |

The 12 row is inferred from the spacing: the second tree's root node is a second copy of ID 11, so ID 12 cannot be
reached (same in the Rest+ image, read 2026-11-22). The other rows of both tables were confirmed.

**[O, hw] 2026-10-12** (this RIoT, 12 dB attenuation, ESPHome-calibrated):

| ID_OUT (P1_3) | GPIO35 |
|---|---|
| low | **0.14 V** (near the ADC's floor at this attenuation, ≈ 0 V) |
| high | **1.67 V** (steady over 6 samples; back to 0.14 V after release) |

1.67 V ≈ half of 3.3 V, so the divider is roughly 1:1. GPIO39 read a steady 3.00 V throughout.
**This unit: v_on = 1.67 V → id 0 → `HW v7.0.0`.**

**Uses of the version:**

| Where | Use |
|---|---|
| `_is_nuvoton` `0x40104f24` (from `_audio_decoder_impl`) | **amplifier channel count**: minor 0 → id 0 = **1 channel (mono)**, id ≠ 0 = 2; other minors warn "Unknown amplifier channel count" and use 2. Sets the I2S slot mode (mono → RIGHT slot, stereo → BOTH). |
| `0x40134460` | formats `"%d.%d.%d"` into the device state (`+0x15f`) when it changes: the hardware version reported to the cloud/app |
| `0x4013a330` (LED duty scaling) | scaling skipped when major = 5 |
| `0x40139d14` (product type getter) | type 5 with id 8–15 is reported as type 7 |

So a Rest 2nd gen gets a **mono** amp (single speaker) and reports `7.0.0`.

## ULP

`<init_ulp_program>` `0x40135958` loads a ULP program that samples ADC1_CH0 (GPIO36) for wake. It sets RTC IO on
GPIO0, 2, 12 and 15.

## SD card

`<hatch_sd_init>` `0x4010e6a4` [O]:

| Item | Value |
|---|---|
| Host | SDMMC, slot config copied from `0x3f4823a4` |
| Bus width | **1** |
| Host flags | `0x21` |
| Max frequency | **40 MHz** |
| Pins (internal pull-ups enabled) | **GPIO14 (CLK), GPIO15 (CMD), GPIO2 (D0)** |
| Power | expander logical pin 1 (**P1_1**), then waits 1 s to stabilise |
| Filesystem | FAT, mounted at **`/mnt`** |

**[O, hw] 2026-10-12** (probe, card init + registers only, no mount, 20 MHz):

- P1_1 **low**: no response (`ESP_ERR_INVALID_RESPONSE` after 4 ms).
- P1_1 **high** (~18 s settle): init succeeds in 210 ms: **SDHC/SDXC, CID name `SS16G`, 15193 MB (16 GB)**, OCR
  `0xC0FF8000`, 20 MHz. No expander NACKs on switching it on.
- **Releasing P1_1 does not cut card power.** The probe's 30 s auto-revert made P1_1 an input partway through a
  playback and reads went on without error; as an input P1_1 reads high. Only driving it low turns the card off.

### Card contents

**[O, hw] 2026-10-14** (probe, read-only FAT mount, writes refused at the disk layer, 0 refused): **FAT32**, 32 KB
clusters, volume 15185 MB, **574 MB free**. All 7.3 GB of stock content is present twice: at the root and under
`/Downloaded/sound machine backup/`.

| Path | Contents |
|---|---|
| `/Restore_Sounds/` | 340 mp3, 5479 MB (Restore library: meditations, stories, soundscapes) |
| `/RestMini_Sounds/` | 134 mp3, 897 MB (Rest Mini library: lullabies, stories, breathing) |
| `/Sleep_Sounds/` | 128 wav, 826 MB: 122 are **PCM 16-bit stereo 44.1 kHz**; 6 have a `JUNK` chunk before `fmt ` |
| `/Rest_Sounds/wav/` | 17 wav, **PCM 16-bit mono**, 32 kHz (8 kHz heartbeat, 16 kHz birds/test); 4 are 44-byte `*_zero_len.wav` |
| `/Rest_Sounds/bin/` | 13 raw sound blobs named `NNN_<name>___<rate>` (the same sounds, headerless) and `restPlus_DFU_9_9_9.bin` (16 MB; a Rest+ image by its name, not examined) |
| `/Downloaded/` | `RIOT_BrownNoise_CGV3_20240115.wav` (PCM stereo 44.1 kHz), `noSound.wav` (0 B), empty `color/` and `fw/` |
| `/Downloaded/sound machine backup/` | a full copy of the tree above (641 files, 7267 MB), with `RDL_data.ini` dated 2026-08-01 |
| `/RDL_data.ini` | 11396 B, the saved routine data (RDL); `/RDL_data_dirty.txt` = `n` |
| `/Release_date.txt` | `04-12-2021` |
| `/.tmpwav` | 7.9 MB, dated 2026-10-10: a download's temp file (stock `hatch_sd_finalize_temp_file`) |
| `/Alarm_Sounds/`, `/Logs/` | empty |

The 574 MB free is the limit for an ESPHome cache unless the backup copy is removed.

### Playback from the card

Hatch Rest uses the card as an optional audio cache (`sd_cache`,
[esphome/README.md](../esphome/README.md#sd-card-cache)).

**[O, hw] 2026-10-14, Hatch Rest playback under Wi-Fi load:**

| Item | Measured |
|---|---|
| HTTP download to the ESP32 | 30–300 KB/s, varying a lot between runs: LAN and internet, at -49 dBm; Wi-Fi power save off: no change; without Bluetooth: about +10% |
| TCP window / LAN ping | 64 KB / about 8 ms |
| OTA upload | about 85–95 KB/s |
| `resampler` speaker (44.1→48 kHz) while Wi-Fi is receiving | can't keep up: output 25–35% slow even with megabytes buffered. Without it: real time, and the download got faster (179 → 251 KB/s) |
| HTTPS connection open (mbedTLS) | the I2S speaker task fails to start unless the playback tasks' stacks are in PSRAM (internal RAM) |

**[O, hw] 2026-10-14** (probe, files read from the read-only mount and fed to the I2S speaker; timed by how fast
the speaker took data, then **confirmed by ear**: every file sounded right except the mono-mixed 44.1 kHz one,
which sounded slow as the timing predicted):

| File | Sent to I2S as | Result |
|---|---|---|
| `/Rest_Sounds/wav/003_pinknoise16.wav` (mono 32 kHz) | mono 32 kHz | 20.0 s of audio in 20.17 s: real time |
| `/Rest_Sounds/wav/009_birdschorus16.wav` (mono 16 kHz) | mono 16 kHz | 20.0 s in 20.19 s: real time |
| `/Sleep_Sounds/Beach_20191223.wav` (stereo 44.1 kHz) | stereo 44.1 kHz | 20.0 s in 20.19 s: real time |
| same file, and `Wind_Chimes_20191220.wav` (has a `JUNK` chunk) | **mixed to mono** 44.1 kHz | 20.0 s in 40.2 s: **half speed** |
| `/RestMini_Sounds/TwinkleTwinkleLittleStar_20210218.mp3` | MP3 decoded (ESPHome micro-mp3) to stereo 44.1 kHz | 20.0 s in 20.12 s: real time; 344 KB read |
| `/Restore_Sounds/Big_Singing_Bowl_3min_20200228.mp3` | same | 20.0 s in 20.24 s: real time; 348 KB read |

- 16-bit mono on the ESP32 I2S speaker runs at half rate at 44.1 kHz, not at 16 or 32 kHz. Cause unknown; untested
  idea: 44.1 kHz is the only one of these rates with an odd frame count per DMA buffer.
- Stereo plays correctly. Whether the mono amp plays one channel or a mix depends on its wiring; nobody has listened
  to tell which.
- Both MP3s decoded as stereo 44.1 kHz at about 138 kbit/s: the mono-to-stereo path is untested.
- MP3 decoding needs PSRAM. Without it the decoder's state and the speaker's 88 KB stereo ring buffer came from
  internal RAM and the speaker failed to start. With it (as in `hatch-rest-base.yaml`): internal RAM at playback
  start 182 KB free, largest block 108 KB.
- Card reads: 650–695 KB/s (20 MHz, 1-bit, 4 KB reads through FatFs), about 4× what stereo 44.1 kHz needs.
- Amp enable after the speaker reported running: 0.1 s.

**A crash can leave the unit boot-looping until it is power-cycled** (2026-10-14):

- After a crash with the card powered on P1_1 (first MP3 attempt, no PSRAM), every firmware boot-looped into safe
  mode (OTA only, no API): two probe builds and Hatch Rest. Unplugging the unit for 10 s fixed it.
- The cause is state outside the ESP32 that survives a software reset: the expander, the card or the I2C bus (which
  one is unknown; needs a serial log). The hang is in normal component setup, not the bootloader.
- The probe build **with PSRAM** then crashed twice right after a power cycle, on or after its first expander write
  (`OUT1 <- 0x02`, P1_1 on): once after logging `i2c.master: I2C bus is still busy but software timeout detected`,
  once on the playback's write 4 s after three NACKed attempts. The card was never powered, so its power-on surge
  is ruled out. Before PSRAM the same writes ran all day, failed ones just retried.
- The probe then used ESP-IDF's I2C master driver at 100 kHz. `hatch_expander` bit-bangs at 50 kHz and runs with
  PSRAM on this unit without trouble. Working guess: the IDF driver crashes after a bus timeout, more likely with
  PSRAM.
- **Fixed in the probe:** `riot_probe` bit-bangs I2C itself (`bitbang_i2c.cpp`, ported from `hatch_expander`), has
  no `i2c:` bus, clears the bus at boot and releases it on shutdown. With PSRAM on it booted, was marked good and
  played all seven test files (WAV mono/stereo, the `JUNK`-chunk WAV, two MP3s) back to back with no crash.
- The half-speed mono run went past the 30 s auto-revert. That boot's snapshot had P1_1 as an output held low (set
  by Hatch Rest before the reboot), so the revert turned the card off and the read failed cleanly.
