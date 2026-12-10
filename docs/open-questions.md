# Open questions

Numbers are fixed: other documents refer to them. **[O, hw]** = observed on a device, **[O, Ghidra]** = read from
the decompile.

## Open

### 5. Ambient light sensor

The firmware publishes ALS data to AWS IoT, but no sensor was found. **[O, hw]** the one unexplained bus-0 device,
at 0x27, is the accelerometer (#6), so the value is most likely ADC/ULP-derived or absent on this variant.
**Resolve:** trace the callers of `als_data_send.c`.

### 7. RIoT+ power latch

The GreenPAK appears to hold the power latch and gate charging. **Resolve:** decode `power_task_*` and the GreenPAK
virtual-input usage.

### 8. RIoT LEDC override

On RIoT (hw type 1), `hal_check_riot_hardware` sets up an LEDC timer and channels from stack structs. Not decoded;
may differ from the `LED_task_main` table.

## Resolved

### 1. Expander pin overlap

**No overlap; the enable mapping was misread.**

- **[O, hw]** the chip is an **AW9523B** (ID `0x23`).
- **[O, Ghidra]** the firmware drives it with its **AW9110B** driver, whose pin table (`0x3f4a8c18`) puts the
  enables on **P1_0–P1_3** (LED, SD, amp, ID_OUT), the buttons on **P0_0–P0_4** (logical 4–8) and touch enable on
  **P0_5**. See [hardware-map.md](hardware-map.md#gpio-expander-lines).
- **[O, hw]** buttons, active-low: Volume up = P0_0, Brightness up = P0_1, Night light = P0_2, Volume down = P0_3,
  Brightness down = P0_4.
- The expander pins power up as **outputs reading 0x00**: presses are invisible until the pins are switched to
  input.

### 2. RGBW channel order

**[O, hw]** with the LED enable (P1_0) high: ch0 GPIO5 = red, ch1 GPIO18 = green, ch2 GPIO19 = blue, ch3 GPIO4 =
white.

### 3. UART parity for the display

**ODD** (`uart_config_t`: 19200, 8 data bits, parity 3 = `UART_PARITY_ODD`, 1 stop), confirmed **[O, hw]**. The
display stays dark until a visible brightness is sent: see
[display-protocol.md](display-protocol.md#brightness-0x18).

### 4. Display `misc` bits

**[O, hw]** bit 0 = the colon. Bits 1 and 2 lit nothing visible on a Rest 2nd gen.

### 6. Accelerometer bus

**Bus 0 (GPIO0/GPIO22) at 0x27, a DA213, on this unit.**

- **[O, hw]** reg 0x01 (part ID) = `0x13`, the MiraMEMS MSA301 / DA213 (MSA3xx) family.
- **[O, Ghidra]** `accelerometer_init` tries 0x26, 0x27 and 0x62 in turn (list at `0x3f430d38`: `4c 4e c4`). The
  address picks the driver: 0x26 → MSA301/DA217/DA260 (by probing regs 0x34/0x40), 0x62 → MSA311/MSA321, 0x27 →
  DA213.
- The DA213 driver table (`0x3f445a10`) has setup, read-axes and "is upright" only: no tap detection. See
  [hardware-map.md](hardware-map.md#i2c-devices).

### 9. Flash encryption / Secure Boot

**Unlocked.** `espefuse summary` (via `scripts/backup.sh`): `FLASH_CRYPT_CNT=0`, `ABS_DONE_0=False`,
`ABS_DONE_1=False`, `UART_DOWNLOAD_DIS` and `JTAG_DISABLE` False, no read/write-protect bits. The chip can be read,
backed up, reflashed over serial and restored. One unit (MAC `90:38:0c:…`); re-check any other before flashing it.

### 10. Which retail product is which variant

The [teardown](teardown.md) unit, model **HBREST2 = Hatch Rest (2nd gen)**, is the plain **"RIoT"** variant (main
board "RIoT Main V1.5"). By extension RIoT+ = Rest+ 2nd gen.

### 11. LED driver enable line

**P1_0** (logical pin 0 in the AW9110B pin table). **[O, hw]** with LED ch0 (GPIO5) at ~48 %, driving P1_0 high lit
the ring red; the four LEDC channels (GPIO5/18/19/4) give no light without it. The OUT1 write reported an I2C
timeout/NACK yet took effect, and the board then hung until a power-cycle: see
[probe-firmware.md](probe-firmware.md).

### 12. GPIO33 TOUCH behaviour

**Touch enable is P0_5 (logical 9), driven high with port 0 in push-pull** (GCR bit 4, as stock sets it).
**[O, hw]** each touch of the top then makes `GPIO33` go high, low on release. In the power-on open-drain mode the
controller stays off: the enable has no pull-up. P1_1 switches SD power, not touch.
