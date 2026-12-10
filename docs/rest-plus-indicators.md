# Rest+ 2 bottom indicator lights

The `hatch_plus_indicator` light platform drives the Rest+ 2's Wi-Fi, battery and toddler lock windows through the
`hatch_plus_power` owner. It claims no GPIO pins and no second I2C bus. Do not use the non-Plus `hatch_status_led`
on a Plus.

## Config

```yaml
external_components:
  - source:
      type: local
      path: components
    components: [hatch_plus, hatch_plus_power, hatch_plus_indicator]

light:
  - platform: hatch_plus_indicator
    name: Wi-Fi Indicator
    indicator: wifi
    hatch_plus_power_id: plus_power_diagnostics
  - platform: hatch_plus_indicator
    name: Battery Indicator
    indicator: battery
    hatch_plus_power_id: plus_power_diagnostics
  - platform: hatch_plus_indicator
    name: Toddler Lock Indicator
    indicator: lock
    hatch_plus_power_id: plus_power_diagnostics
    hatch_plus_id: hatch_controller
```

Writes need the power owner to have `allow_control: true`, a programmed device at address 0x10, and an active,
non-shutdown owner. The platform never enables power control or NVM programming itself. Review
[rest-plus-power.md](rest-plus-power.md) before enabling power control.

## Colours and modes

Red/green bicolour LEDs: off, red, green, yellow (both). Nonzero red/green channels map to those states; blue alone
gives nothing. No dimming.

| Effect | Behaviour |
|---|---|
| **Automatic** (boot default) | follows device state; on/off shows or hides the status. Colour and charging blink are not published as light-state changes. A plain turn-on resumes Automatic (`resume_effect: true`) |
| **None** | manual colour; stays manual across an off/on cycle |

## Automatic defaults

| Indicator | State | Shows |
|---|---|---|
| Wi-Fi | travel mode: the Wi-Fi is off on purpose (with `away_id`) | yellow |
| | disconnected | red |
| | connected, Home Assistant not connected (with `connected_id`) | yellow |
| | connected | green |
| Battery | no report yet from the power owner | off |
| | 10% or below | red |
| | above 10%, up to 20% | yellow |
| | above 20% | green |
| | charging | the battery colour alternates 500ms on / 500ms off |
| Toddler lock | enabled | red |
| | disabled | off |

- "Charging" = a fresh successful telemetry sample has charge-enable logic AND wired or wireless voltage present.
  It is not a measurement of charging current. A failed read stops the blink until the next good one.
- Home Assistant sees a steady enabled state, not blink phases.
- With `upright_id` (set in the shipped config) the automatic status is dark while the Hatch stands upright and
  shows when it is tipped, like stock.

## Evidence

Stock 7.1.645: indicator writer 0x40139f14 (Plus branch 0x40139f98), RAM-bit helper 0x40117fac.

| Field (six bits) | Address |
|---|---|
| Wi-Fi | 0x192 |
| Battery | 0x198 |
| Lock (spans two bytes) | 0x1a4 |

| Code | Colour |
|---|---|
| 0x11 | off |
| 0x00 | green |
| 0x17 | red |
| 0x10 | yellow |

Each write reads, modifies and writes only its own field.

Seen on a Rest+ on its base, Wi-Fi joined, lock off: Wi-Fi green, battery green blinking, lock off. Red and yellow
have not been looked at on hardware. ESPHome 2026.10.0 compile with all three lights passed; indicator, owner,
register-transport, schema and metadata tests: 45 passed, 1 skipped (opt-in stock QEMU execution).
