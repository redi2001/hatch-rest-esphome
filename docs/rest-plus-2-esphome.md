# The firmware's configuration

Guide to `esphome/hatch-plus-example.yaml`, the config the release image is built on (for the Rest+ and the Rest).

- A development example, not a hardware-safety-approved image. Power control is experimental
  ([rest-plus-power.md](rest-plus-power.md)).
- Put `wifi_ssid`, `wifi_password` and a unique `encryption_key` in your own ignored `esphome/secrets.yaml`. Never
  publish rendered configuration, flash backups or device certificates.
- Builds and schema tests need ESPHome 2026.10.0 (`requirements-esphome.txt`); CI uses the same.

## Display

| Entity / action | Behaviour |
|---|---|
| **Clock Display** | on / off / brightness light |
| **Show Clock** | clock, or custom **Display Text**. Text scrolls repeatedly: two-second first and final pause, 500 ms steps |
| `send_text(message)` | scrolls once, then restores the clock or text; settings unchanged. Four glyphs or fewer show for two seconds. In Home Assistant: the ESPHome action ending `_send_text`, with `message: "HELLO"` |

## Buttons and blueprint

Each of the seven buttons emits `esphome.hatch_button` with `device`, `button` and `gesture` (`tap`, `hold`,
`double`, `triple`). `device` is the Hatch's own name: with the release image `hatch-1a2b3c` (before 2026.12.68 every
Hatch on the release image sent `hatch`). Native actions are on by default.

**Touch ring:** with **Hatch action** on, each short release advances to the next favorite immediately.
Two quick taps send two `tap` events. The night light button also acts immediately. For a ring that
only sends gestures, open **Settings → Buttons → Program buttons**. In the **Touch ring** row,
turn **Hatch action** off and leave **Send to Home Assistant** on. This applies to taps and holds
together. The ring now distinguishes `tap`, `double`, `triple` and `hold` without stepping through
favorites or turning the Hatch off. The blueprint below uses these events in the automation editor.

Step buttons are those whose native `tap` is `volume_up`, `volume_down`, `brightness_up` or `brightness_down`.

The table covers volume and brightness adjustments and buttons that wait for multiple taps.
The immediate top ring and night light actions above are exceptions.

| Gesture | Step buttons | Buttons that wait for multiple taps |
|---|---|---|
| `tap` | one step and the event on each short release, including rapid taps | waits for the multi-click window (default 350 ms after release) |
| `double` | not emitted | waits for the window; native single-tap action not executed |
| `triple` | not emitted | fires on the third release; native single-tap action not executed |
| `hold` | 800 ms; with no explicit hold action, repeats every 150 ms, no extra step on release | 800 ms |

Explicit hold actions are release-only. Scene holds: [below](#on-device-scene-buttons).

Each button has two settings (the Hatch's page: Settings, Buttons, Program buttons; request
`{"op":"button","name":"touch","act":false,"tell":true}`; state `buttons`). `act` off: its native actions are left
out and every gesture of it is emitted, `double` and `triple` included. `tell` off: none of its gestures is
emitted. Both off: the button does nothing. Neither depends on Home Assistant being connected. The names are
`touch`, `volume_up`, `volume_down`, `night_light`, `brightness_up`, `brightness_down` (`volume` and `brightness`
in a request name both of a pair); the settings are kept through a restart. Child Lock covers such a button as any
other.

Blueprint: import `blueprints/automation/hatch-rest-plus-2/buttons.yaml` (**Hatch Rest+ 2 buttons**).

1. Match the event device name to the config's `${name}` substitution.
2. Assign any of its 28 action sequences.
3. Allow the device to perform Home Assistant actions in its ESPHome integration settings.

The example creates and enables no automation.

The original Rest's touch-ring behaviour is a separate blueprint:
[`hatch-rest/touch-ring-favorites.yaml`](original-rest-firmware.md#touch-ring-blueprint).

## Routine step events

Every step of a touch-ring item or a schedule sends `esphome.hatch_routine_step` to Home Assistant as it begins,
with what the step sets; a favourite without a routine sends it as its only step. A step can also have an
**event name** of your own: type it under the step in the editor (the Hatch's page or the card), such as
`lights_out`. A name is optional and may be the same in as many steps and schedules as you like, as a trigger ID
would be. The event is sent when the step begins: when its routine starts, when the step before it ends or is
skipped, and when a snoozed alarm comes back to it. It is not sent again when a routine comes back after a restart
or a power cut. A named preset sends none.

| Field | Value |
|---|---|
| `device` | the Hatch's own name, as in `esphome.hatch_button` |
| `event` | the step's event name, `""` when none was given |
| `routine` | the name of the touch-ring item or schedule's routine |
| `step` / `steps` | the step that began (1 for the first) and how many the routine has |
| `schedule` | `true` when a schedule started the run, `false` when it was started by hand |
| `light_on` | whether the step's light is on |
| `color` | the light's color, `[red, green, blue, white]`, each 0–255 |
| `brightness` | the light's brightness, 1–100 |
| `effect` | the light's effect (`none`, `rainbow`, `candle`, `ocean`, `breathing`, `sound`, `aurora`, `sunset`, `twinkle`) |
| `sound` | the step's sound (its address, as in the request API's `uri`), `""` for none |
| `volume` | 0–100 |
| `repeat` | whether the sound plays on a loop |
| `clock` | the clock light's level while the step is on, 1–100; 0 leaves the clock to the Hatch |
| `end` | how the step ends: `hold` (until it is turned off), `timer` (after `seconds`) or `track` (when its track ends) |
| `seconds` | the step's time, for `end: timer`. A favourite without a routine that has a length of its own (`favorite_timer`) reports `end: timer` with that length when played by hand |
| `tap` | what a tap on the top does in the step: `next_item`, `next_step`, `snooze` or `ignore` |
| `fade_seconds` | how long the light takes to fade to the step's |

Numbers and `true`/`false` arrive as Home Assistant's own types. Match a name:

```yaml
triggers:
  - trigger: event
    event_type: esphome.hatch_routine_step
    event_data:
      event: lights_out
actions:
  - action: light.turn_off
    target:
      area_id: nursery
```

or anything else the event carries, such as the last step of one routine:

```yaml
triggers:
  - trigger: event
    event_type: esphome.hatch_routine_step
    event_data:
      routine: Bedtime
conditions:
  - condition: template
    value_template: "{{ trigger.event.data.step == trigger.event.data.steps }}"
```

Home Assistant adds the Hatch's `device_id`, so one automation can match one Hatch with `event_data.device_id`, or
every Hatch by leaving it out. The event needs no "Allow the device to perform Home Assistant actions": an event
in the `esphome.` domain is always let through. In a config of your own, the firmware's `on_routine_step` trigger
is what sends it: its variable `x` has the fields above (`x.rgbw` for the color); see
`esphome/hatch-plus-example.yaml`. In the request API a step's event name is its timing's `"event"` (up to 32
bytes; left out or `""` for none), and `/api/items` says `"step_events": true`.

## Named presets

Actions `store_preset(index, name)` and `apply_preset(index)` use slots **0–9** (`FAV0`–`FAV9`). In Home Assistant
they carry the device's name, which ends in the last six digits of its address (`hatch-a1b2c3` on the release
image):

```yaml
action: esphome.hatch_a1b2c3_store_preset
data:
  index: 1
  name: Bedtime
```

```yaml
action: esphome.hatch_a1b2c3_apply_preset
data:
  index: 1
```

| | |
|---|---|
| Saved | night light on/off, color and brightness; speaker volume; Stock Sound and Loop Sound; Show Clock; Clock Display on/off and brightness; Display Text |
| Not saved | streaming URLs |
| Store | shows `SAVn`. An empty name uses the slot label |
| Apply | shows the name (or `FAVn`), then the saved clock or text |
| Limits | name up to 32 UTF-8 bytes; Display Text up to 128 bytes |

- Presets persist across reboot; a reboot does not apply one or start playback.
- Store and recall need no Home Assistant or Wi-Fi. Stock audio must be on the SD card.
- Favorite next/previous/play share these slots. Capturing into a named slot keeps its name.
- Toddler Lock is retained. The binary sensor Buttons Locked is on whenever the buttons are locked: by that switch,
  by the lock's own rule or by a routine.

## On-device scene buttons

Mappings are set in `hatch_plus.buttons`. The example:

```yaml
buttons:
  - name: touch
    tap: next
    hold: stop
  - name: night_light
    tap: night_light
    hold: none
```

- `tap: none` on the touch button disables preset cycling.
- `tap: night_light` gives that button a light of its own, as on the original; `toggle_light` switches the main
  light instead.
- No button saves or deletes favorites in the shipped config: they are kept from the page or Home Assistant.
  `hold: manage_preset` adds that to one button (one only; it requires the `presets` entity references).

| Gesture | Result |
|---|---|
| Short top tap | cycles through occupied slots |
| With `hold: manage_preset`: released after **5 s but before 10 s** | saves to the first empty slot; shows `SAVn` for two seconds, or `FULL` |
| With `hold: manage_preset`: held **10 s** | shows `DELn` while held; releasing deletes the slot current at the 10-second mark, never its name. No scene selected: `NONE` |

Toddler Lock suppresses these.

## Audio

- Stock Sound is the list of the sounds that have a name of their own: White Noise, Ocean, Rain, Birds, Wind, Water,
  Dryer, Heartbeat, Fan, Thunderstorm, Brahms Lullaby, Twinkle, Rockabye, Crickets, and the three recordings the
  newer Ocean, Rain and Birds replaced ("Ocean (older recording)" and so on). The Hatch's page and the Home Assistant
  card use the same names for the same files (`components/hatch_plus/stock_sounds.h`).
- Selecting one (also reselecting it) turns Loop Sound on and plays it repeatedly. None stops playback.
- The list also says what plays when something else started it (a favorite, a schedule, the page, the card): the
  name of the file that is on, or None for no sound, a file with no name of its own, or music from elsewhere.
- Music Assistant is asked to stop like any other source; it stays connected.
- A new URI discards older queued requests for that pipeline.
- Repeat mode is kept when switching from Sendspin or the internal playlist to local files.
- The named sounds are files on the SD card (`hatch-library:///Rest_Sounds/wav/...` and
  `hatch-library:///Sleep_Sounds/...`) and must already be there.

Reading the card:

| | |
|---|---|
| `library_page` | lists the sound files on the card |
| `library_read` | one file a piece at a time: base64, at most 3600 bytes a call, read-only |
| Reply size | ESPHome cuts a reply's JSON at 5120 bytes, which limits the entries per `library_page` call |
| `scripts/copy_from_card.py` | copies a sound off the card through Home Assistant; waits while the Hatch plays |

## The Hatch's own web page

Package `hatch-plus-web.yaml`: [web-page.md](web-page.md).

## More entities and actions

| | |
|---|---|
| **Light Effect** (select) | None, Rainbow, Candle, Ocean, Breathing, Aurora, Sunset, Twinkle or With the sound (brightness follows whatever plays, depth by **Pulse Strength**); one plays at a time. The **Rainbow** switch is on while the rainbow is the one |
| **Time Zone** (text sensor, diagnostic) | the timezone in use and where it came from: [Timezone](web-page.md#timezone) |
| **Schedule Decision** (text sensor) | what became of each schedule whose minute came: [the list](web-page.md#with-home-assistant) |
| **Next Schedule** (timestamp), **Next Schedule Name** | when the next schedule starts and the favorite it starts, by the Hatch's own rules: a paused schedule, a skipped start and a wake-up alarm while alarms are off are passed over. Unknown when there is none or the Hatch does not know the time |
| **Turns Off** (timestamp) | when what is on now turns off: the end of a schedule's length, of a favorite's own time or of a timer. Unknown when nothing is set to end |
| **Start Next Schedule**, **Skip Next Schedule** (buttons) | start: the schedule due within the next six hours starts now and ends when it would have (never a wake-up alarm; the action `schedule_start_next`). Skip: the start that Next Schedule shows is left out once |
| **Routine Step** (sensor) | the step of the routine that is on, -1 for none |
| **Keep Same Sound** (switch, config) | off unless switched on; kept through a restart. On: a schedule or routine step whose looping sound is the one already playing keeps it playing and only moves the volume to the step's. Off: every step fades out what plays and starts its own sound. A sound set to play once always starts from the top (option `keep_sound_switch_id` of `hatch_plus`) |
| `set_wake_alarms` (action) | Set `enabled` to false to pause all wake-up alarms or true to resume them. [Vacation mode example](requests.md#pause-wake-up-alarms-for-vacation) |
| **Alarm Snooze** (sensor) | the minutes a snooze would give the alarm that is on now; 0 when there is none |
| **Alarm Snoozed For** (sensor) | the whole minutes until a snoozed alarm is back, rounded up; 0 when none is snoozed |
| **Travel Mode** (switch, release image) | [travel mode](web-page.md#travel-mode-rest). On takes the Hatch off the Wi-Fi: it is switched off at the Hatch |
| **Firmware** (update, release image), **Automatic Updates**, **Early Updates**, **Update Address**, **Firmware Trial** | [updates](release.md#publish-an-update) |
| `hatch_request`, `hatch_items`, `hatch_stock` | used by the card: [the Hatch's own page](web-page.md#with-home-assistant) |
| `recording_begin`, `recording_piece`, `recording_finish`, `recording_cancel` | a recording onto the card under `/Recordings` in base64 pieces over the ESPHome connection, so the Hatch need not reach Home Assistant; same name rules and limits as the page's upload; nothing is listed until `recording_finish` checks size and CRC-32 |
| `library_fetch`, `library_fetch_status`, `library_fetch_cancel` | a `.mp3` or `.wav` from a plain-http address in the house onto the card under `/Downloaded` |

## Entity metadata

- Battery: battery / % / measurement. Power-presence flags: power. Cache size: data_size / MB / measurement. Raw
  codes: no state class.
- Charge Enable Logic is an electrical level and the wireless icon (`mdi:battery-charging-wireless`) a label:
  neither shows charging current.

## Experimental power and peripheral components

Detail and limits: [rest-plus-power.md](rest-plus-power.md).

| Setting | |
|---|---|
| I²C | GreenPAK and receiver on the shared GPIO13/23 bus; the load expander stays on GPIO0/22. The power schema requires `i2c_id` |
| `allow_control` | off by default; drives the stock load controller and battery management. The main example enables it |
| `allow_nvm_programming` | requires `allow_control`; off in all shipped configs. Leave it off |
| Battery diagnostics | optional battery-report age/acceptance and owner-fault sensors |
| Power-button shutdown | shows OFF, blanks the bottom indicators, then powers off. Wi-Fi goes off only after that succeeds and comes back if shutdown is cancelled |

| Component | What it does | In the main example |
|---|---|---|
| `hatch_accelerometer` | optional DA213 axes, tilt and orientation; `allow_initialization` defaults false (read-only discovery) | enabled, with initialization |
| `hatch_plus_indicator` | the three bottom status lights: [bottom indicator lights](rest-plus-indicators.md) | enabled |
| `hatch_plus_indicator_probe` | read-only register logging; no Home Assistant entities | not enabled |
