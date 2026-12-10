# Experimental Rest+ 2 power controller

`hatch_plus_power` (power path) and the read-only `hatch_plus_indicator_probe` for the Rest+ 2 / RIoT Plus.

## Safety status

- **AS IS, without warranty or safety guarantees.**
- Compilation and host tests are not battery, charging, thermal, shutdown or wake validation. Host tests exercise
  recovered logic and injected bus failures, not electrical outcomes.
- Stock audio/UI parity and hardware safety remain unproven.
- Do not flash the compile harness onto a device.

## Hardware

Rest+ 2 / RIoT Plus hardware 8 uses two buses:

| Owner | SDA | SCL | Purpose |
| --- | --- | --- | --- |
| `hatch_expander` | GPIO0 | GPIO22 | AW9110B load/button expander, 0x58 |
| ESPHome `i2c` | GPIO13 | GPIO23 | GreenPAK and wireless receiver |

- Logical LED/amplifier pins 0/2 map to physical expander pins 8/10. Initialization configures only those two
  outputs low; unrelated latch/configuration bits are preserved.
- Battery ADC: ESP32 ADC1 channel 3 (GPIO39).
- Do not attach a second I2C driver to either owner's pins.
- Do not apply this mapping to a similar board without checking the exact hardware.

## Diagnostics (default)

`hatch_plus_power` requires `hatch_expander_id` and `i2c_id`. With `allow_control: false` (the default):

- Only RAM 0x74..0x76 is read at 0x10. No discovery, reset, programming or load writes.
- Optional raw `status_74`, `status_75`, `status_76` sensors and voltage flags.
- Wired/wireless voltage present is not measured charging current; `charge_enable_logic` is a logic flag, not proof
  that charging works.

`hatch_plus_indicator_probe` (bring-up logs, no Home Assistant entities) needs only `i2c_id`:

- ACK-only discovery at 0x10, falling back to 0x08 only on NACK.
- Reads RAM 0x32..0x35 and 0x74..0x76 only after 0x10 ACK. Never resets or writes.
- ACK is not device identity; raw indicator fields do not establish physical colours.

Both components share the native bus in main-loop context.

## Control (opt-in)

| Option | Default | Requires |
|---|---|---|
| `allow_control` | false | `light_id`, `media_player_id`, `speaker_id`, `display_id` and exactly four `pwm_channels` |
| `allow_nvm_programming` | false | `allow_control` |

- `allow_control: true` enables the recovered power scheduler, ADC/battery/thermal calculations, charging policy,
  source handling, load sequencing and power-button shutdown. Thresholds and timing constants are the original's.
- `allow_nvm_programming` can erase/program persistent GreenPAK configuration. Establish recovery and verify exact
  hardware first.
- Battery percent, report age/acceptance and owner-fault entities are optional. An accepted report is not evidence
  of electrical validity; owner fault is not a complete protection check, and startup errors may retain recovered
  stock behaviour rather than stop the controller.
- The indicator helper APIs do not require the indicator light platform.

Shutdown shows OFF on the display, stops playback and light, and best-effort blanks the three GreenPAK indicator
fields (a blanking failure does not block battery protection). Wi-Fi is disabled only after a successful final
power-off transaction and restored if the controller cancels while still powered. I2C success is not proof of
physical rail removal.

## Verification

With ESPHome 2026.10.0:

```sh
python -m pytest tests/test_plus_power_controller.py tests/test_plus_register_transport.py tests/test_plus_native_i2c_transport.py tests/test_plus_pwm_output_state.py tests/test_plus_runtime_chain.py tests/test_plus_runtime_owner.py tests/test_hatch_plus_indicator_probe.py esphome/components/hatch_plus_power/tests/ -q
python -m esphome compile esphome/hatch-plus-power-compile.yaml
```

The harness enables control to compile the full integration; its placeholder Wi-Fi and unbounded PWM defaults are
**not deployment values**. CI compiles it but publishes no flashable artifact.

Before real-hardware testing:

- establish full backup/recovery;
- inspect exact signal directions and pin maps;
- verify supply/charge-current and battery/thermal measurements independently;
- supervise power transitions;
- separately check battery-only off, power-button wake, external-power wake, boot failures, OTA/reboot/safe-mode
  and retained outputs.

## Dependencies

- Uses upstream `hatch_display` overlays for power feedback. Does not need playback, the SD library, the
  accelerometer, gestures, presets or the indicator light platform.
- The compile fixture uses ESPHome's built-in speaker media player, not `speaker_source` or `sd_cache`.
- Expander additions: load-output initialization, readback and writes, and a private multi-byte bit-bang write
  helper (`bb_write_regs_`). Power peripherals use ESPHome's native I2C bus.
