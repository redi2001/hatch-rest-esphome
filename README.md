# Firmware files

What a Hatch Rest+ running this firmware fetches when asked to update (its page: Settings, Firmware).

- `manifest.json` and `hatch-rest-plus.ota.bin`: the build every Hatch gets.
- `manifest-early.json` and `hatch-rest-plus-early.ota.bin`: the build a Hatch with Early Updates switched on gets; a build goes here first and moves to the other once it has run for a day.

Source: the `home` branch.
