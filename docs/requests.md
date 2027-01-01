# Working the Hatch from another card or an automation

Everything the [Hatch's own page](web-page.md) does to the touch ring, the schedules, the light and the sound, Home
Assistant does too, with the same requests and the same answers. This guide lists them for a dashboard card, a
script or an automation of your own. It applies to the release image and to any build with `hatch-plus-web.yaml`.

In the examples the Hatch's device name is `hatch-a1b2c3`, so its actions start with `esphome.hatch_a1b2c3_`. Home
Assistant gives the entities their ids and can put a room's name in front: the device's page there shows them.
[`tests/test_requests_guide.py`](../tests/test_requests_guide.py) checks the examples against the firmware.

## Entities

| Entity | Says or does |
|---|---|
| `sensor.hatch_a1b2c3_next_schedule` | when the next schedule starts, a timestamp (`2026-12-15T12:30:00+00:00`). Paused schedules, skipped starts and wake-up alarms while alarms are off are passed over. Unknown when there is none |
| `sensor.hatch_a1b2c3_next_schedule_name` | the name of the favorite that schedule starts |
| `sensor.hatch_a1b2c3_turns_off` | when what is on now turns off, a timestamp: the end of a schedule's length, of a favorite's own time or of a timer. Unknown when nothing is set to end |
| `sensor.hatch_a1b2c3_schedule_decision` | what became of each schedule whose minute came: [the list](web-page.md#with-home-assistant) |
| `sensor.hatch_a1b2c3_routine_step` | the step of the routine that is on (0 for the first), -1 when there is none |
| `button.hatch_a1b2c3_start_next_schedule` | the schedule due within the next six hours starts now and ends when it would have. Never a wake-up alarm |
| `button.hatch_a1b2c3_skip_next_schedule` | the start that Next Schedule shows is left out once |
| action `esphome.hatch_a1b2c3_favorite_play` | `index`: starts the favorite in that place, as a tap on the ring does. 0 is the first place of the touch ring; a schedule's favorite is in the place its `slot` names |

The light, the volume and the media player are ordinary Home Assistant entities
([the full list](rest-plus-2-esphome.md#more-entities-and-actions)).

## Pause wake-up alarms for vacation

In **Developer Tools → Actions**, search for `set_wake_alarms` and pick your Hatch.
In your vacation automation, turn **Enabled** off when you leave and back on when you return.
Only schedules marked **Wake-up alarm** pause. Bedtime routines still run.

To pause alarms in YAML, replace `a1b2c3` with your Hatch's ID. Use `enabled: true` to resume.

```yaml
action: esphome.hatch_a1b2c3_set_wake_alarms
data:
  enabled: false
```

## Send a JSON request from Home Assistant

In **Developer Tools → Actions**, pick your Hatch's `hatch_request` action and paste the JSON into
**Body**. Here's the same vacation example using JSON in an automation.

```yaml
action: esphome.hatch_a1b2c3_hatch_request
data:
  body: '{"op":"alarms","on":false}'
response_variable: hatch_reply
```

Keep `response_variable` alongside `data`. On success, `hatch_reply.status` is `200`.
Omit `response_variable` for the direct `set_wake_alarms` action.

### The two actions

| Action | Takes | Gives |
|---|---|---|
| `esphome.hatch_a1b2c3_hatch_request` | `body`: one request as JSON text | `status` (200 when it was done) and `body`, the answer as JSON text |
| `esphome.hatch_a1b2c3_hatch_items` | `offset` | the touch ring and the schedules as JSON text, a piece at a time |

Both give a reply and are refused when called without asking for one: in YAML every call has a `response_variable`,
and a card calls them with `return_response`:

```js
const call = (action, data) => hass.callWS({ type: "call_service", domain: "esphome",
  service: `hatch_a1b2c3_${action}`, service_data: data, return_response: true }).then((r) => r.response);

const reply = await call("hatch_request", { body: JSON.stringify({ op: "vol", v: 35 }) });
const answer = JSON.parse(reply.body);   // { ok: true }
```

## The lists

The touch ring and the schedules are kept on the Hatch and nowhere else. `hatch_items` hands them over as one JSON
text in pieces of at most 3000 bytes:

| Field of the reply | |
|---|---|
| `status` | 200; 503 with `body` when the Hatch is busy: ask again |
| `data` | the piece that starts at `offset` |
| `next` | the offset to ask for next; -1 after the last piece |
| `total` | the length of the whole text |
| `rev` | the revision of the lists: a number that changes with every change to them, whoever made it |

Ask with `offset` 0, then with each reply's `next` until it is -1, and join the `data` texts. When `rev` differs
between two pieces the lists changed in between: start again at 0. Asked with `offset` -1 the reply is `rev` alone,
with nothing read: the way to learn whether the lists changed since the last read.

The lists of the Hatch after the requests in [the touch ring](#the-touch-ring) and [schedules](#schedules) below:

```json
{"rev": 12, "room": 7, "step_events": true,
 "ring": [
  {"used": true,
   "name": "Brown noise", "on": false, "rgbw": [0,0,0,255], "b": 30, "rainbow": false, "effect": "none",
   "uri": "hatch-library:///Downloaded/RIOT_BrownNoise_CGV3_20240115.wav",
   "vol": 30, "clock": 0, "loop": true,
   "plan": {"child_lock": false, "wake_alarm": false, "wait_if_playing": false, "snooze_minutes": 0,
            "timing": {"end": 1, "seconds": 1800, "tap": 0, "fade_seconds": 1}, "extra": []}},
  {"used": true,
   "name": "Bedtime", "on": true, "rgbw": [255,60,0,0], "b": 10, "rainbow": false, "effect": "none",
   "uri": "hatch-library:///Sleep_Sounds/Crashing_Ocean_Waves_20210412.wav",
   "vol": 25, "clock": 0, "loop": true}
 ],
 "scheds": [
  {"i": 0, "h": 6, "m": 30, "days": 62, "minutes": 30, "enabled": true, "slot": 9,
   "fade_in": 10, "fade_out": 0, "sound_in": 5, "once": false, "sunrise": true, "skip": 1,
   "name": "Wake up", "on": true, "rgbw": [0,255,0,0], "b": 5, "rainbow": false, "effect": "none",
   "uri": "hatch-library:///Sleep_Sounds/Crashing_Ocean_Waves_20210412.wav",
   "vol": 20, "clock": 0, "loop": true,
   "plan": {"child_lock": false, "wake_alarm": true, "wait_if_playing": false, "snooze_minutes": 9,
            "timing": {"end": 0, "seconds": 0, "tap": 2, "fade_seconds": 1}, "extra": []}}
 ],
 "sched_room": true}
```

| Field | |
|---|---|
| `rev` | the revision, as in the reply |
| `ring` | the touch ring in order; place 0 is the first. `used` is false for an empty place, which has no other field |
| `room` | how many more items the ring takes |
| `scheds` | the schedules |
| `sched_room` | whether another schedule fits |
| `step_events` | true: each step sends an event to Home Assistant as it begins, and can name it (`event` in its `timing`). Older firmware leaves it out |

The Hatch has ten places for favorites. The touch ring uses the first ones, and each schedule holds one of the rest
for what it plays, so the ring and the schedules share the ten. There are eight schedules at most.

### A step

A ring item and a schedule both carry the step they start with: a light, a sound, or both.

| Field | In a request | |
|---|---|---|
| `on` | optional, default false | the light is on in this step |
| `rgbw` | needed when `on` | the color: `[red, green, blue, white]`, each 0 to 255, not all 0 |
| `b` | needed when `on` | brightness, 1 to 100 |
| `effect` | optional | `none`, `rainbow`, `candle`, `ocean`, `breathing`, `sound` (the light moves with the sound), `aurora`, `sunset`, `twinkle` |
| `uri` | optional | the sound: `hatch-library:///<folder>/<file>` for a file on the Hatch's card, or an `http://` or `https://` address; up to 255 characters. Empty for no sound |
| `vol` | always | volume, 0 to 100 |
| `clock` | optional | the clock's brightness in this step, 1 to 100; 0 or left out: the clock follows the light |
| `loop` | optional, default true | the sound repeats |

A step has a light or a sound. Read from the lists, a step also has `name` and `rainbow` (true when the effect is
the rainbow). A request ignores fields it does not know, so a step can be sent back as it was read. A sound is always
its `uri`: a favorite saved from Home Assistant with `store_preset` reads the same way (before 2026.12.63 it had a
`stock` name and an empty `uri`).

The action `library_page` (`directory`, `offset`, `limit` up to 64) lists the files on the card with the `uri` of
each; `directory` `/` lists the folders.

### A plan

`plan` makes the step the first of a routine and says how each step ends. Without `plan` there is one step, and it
stays on until something else starts or turns it off. The lists leave `plan` out for such an item.

| Field | In a request | |
|---|---|---|
| `timing` | always | how the first step ends |
| `extra` | always, `[]` for none | up to two more steps, each a step with a `timing` of its own |
| `child_lock` | always | the child lock is on while the routine runs |
| `wake_alarm` | schedules only | the schedule is a wake-up alarm: it does not start while alarms are switched off |
| `wait_if_playing` | schedules only | the schedule waits while something is playing |
| `snooze_minutes` | schedules only | 0 to 60: a tap on the top snoozes the alarm that long. Needs `wake_alarm` |

`wake_alarm`, `wait_if_playing` and `snooze_minutes` are sent together or not at all.

| Field of `timing` | In a request | |
|---|---|---|
| `end` | always | 0: the step stays (the last step only); 1: it ends after `seconds`; 2: it ends when its sound does (a sound with `loop` false) |
| `seconds` | always | with `end` 1, 1 to 86400; otherwise 0 |
| `tap` | optional, default 0 | what a tap on the top does during the step: 0 the next favorite, 1 the next step, 2 snooze, 3 nothing. With `snooze_minutes` set the Hatch makes every 0 a 2 |
| `fade_seconds` | optional, default 1 | 0 to 600: how long the light takes to change into this step |
| `event` | optional | the name of the `esphome.hatch_routine_step` event the step sends to Home Assistant as it begins: up to 32 bytes on one line. An explicit `""` clears a name. Editors that send the full list of names set `plan.step_events` to `true`, allowing omissions to clear names. An older editor that would drop a name gets HTTP 409 and leaves the routine intact ([routine step events](rest-plus-2-esphome.md#routine-step-events)) |

### A schedule

| Field | In `sched_save` | |
|---|---|---|
| `i` | left out for a new one | the schedule's number, 0 to 7. It stays the same while the schedule exists |
| `name` | always | up to 32 characters |
| `h`, `m` | always | the start, by the Hatch's clock: 0 to 23 and 0 to 59 |
| `days` | always | the days it runs, added up: Sunday 1, Monday 2, Tuesday 4, Wednesday 8, Thursday 16, Friday 32, Saturday 64. Monday to Friday is 62, every day 127 |
| `minutes` | always | how long it lasts, up to 1440; 0: it stays on |
| `enabled` | optional, default true | false: kept, and not run |
| `fade_in` | optional, default 0 | 0 to 60: the minutes the light takes to come up at the start |
| `fade_out` | optional, default 0 | 0 to 60: the last minutes, over which the light goes down to nothing |
| `sound_in` | optional, default 0 | 0 to 60: the minutes the sound takes to come up |
| `once` | optional, default false | it runs one time, then switches itself off |
| `sunrise` | optional, default false | while the light comes up over `fade_in` its color goes the way of a sunrise |
| `slot` | read only | the place of its favorite, for `favorite_play` |
| `skip` | read only | how many of its coming starts are left out (`sched_skip`) |

The schedule's step is beside these fields when read (`name`, `on`, `rgbw`, ..., `plan`), and under `step` and
`plan` in a request.

## Requests

A request is one JSON object with `op`, at most 4096 bytes. `status` 200 and `{"ok":true}` say it was done.
Anything else comes with the reason in words:

| `status` | `body` | |
|---|---|---|
| 400 | `{"ok":false,"error":"The brightness is 1 to 100"}` | the request is not JSON, names no known `op`, or a field is missing or out of range |
| 404 | `{"ok":false,"error":"That one is not there any more"}` | there is no item in that place of the ring, or no schedule with that number |
| 409 | `{"ok":false,"error":"This changed on the Hatch; look again","rev":7}` | the lists are not the ones the request was made for (below); or there is no room for another item; or there is nothing to snooze or step |
| 500 | `{"ok":false,"error":"The Hatch could not save that"}` | the change was not stored |
| 503 | `{"ok":false,"error":"The Hatch is busy"}` | ask again |

**`rev`.** The requests that change the ring or a schedule go by places and numbers, and those are the ones of the
lists as last read. Send the `rev` of that read with the request: when the lists have changed since, nothing is
done and the answer is 409 with the `rev` they have now. Read the lists again and make the request again from
them. When it is done the answer carries the new `rev`. A request without `rev` is taken as it comes.

A save stores values: nothing is lit or played by it.

### The touch ring

`ring_save` puts an item on the ring: `name`, `step`, and `plan` for a routine (without the alarm fields). Without
`i` it is a new item at the end:

```json
{"op":"ring_save","name":"Bedtime","step":{"on":true,"rgbw":[255,60,0,0],"b":10,"vol":25,"uri":"hatch-library:///Sleep_Sounds/Crashing_Ocean_Waves_20210412.wav"}}
```

```json
{"ok":true,"rev":2}
```

A light alone:

```json
{"op":"ring_save","name":"Reading","step":{"on":true,"rgbw":[255,180,90,0],"b":60,"vol":0}}
```

A sound that turns itself off after 30 minutes:

```json
{"op":"ring_save","name":"Brown noise","step":{"on":false,"vol":30,"uri":"hatch-library:///Downloaded/RIOT_BrownNoise_CGV3_20240115.wav"},"plan":{"child_lock":false,"timing":{"end":1,"seconds":1800},"extra":[]}}
```

With `i` the item in that place is replaced, whole:

```json
{"op":"ring_save","i":1,"rev":4,"name":"Reading","step":{"on":true,"rgbw":[255,180,90,0],"b":40,"vol":0}}
```

`ring_move` moves the item in place `i` to place `to`; the ones between shift by one:

```json
{"op":"ring_move","i":2,"to":0,"rev":5}
```

`ring_delete` takes the item in place `i` off; the later ones move up:

```json
{"op":"ring_delete","i":2,"rev":6}
```

The same request again was made for lists that have changed since, and is refused:

```json
{"op":"ring_delete","i":2,"rev":6}
```

```json
{"ok":false,"error":"This changed on the Hatch; look again","rev":7}
```

### Schedules

`sched_save` without `i` makes a schedule. This one is a wake-up alarm on weekdays at 6:30 that lasts 30 minutes,
with a light that comes up over 10 minutes in the colors of a sunrise and a snooze of 9 minutes:

```json
{"op":"sched_save","name":"Wake up","h":6,"m":30,"days":62,"minutes":30,"enabled":true,"fade_in":10,"fade_out":0,"sound_in":5,"once":false,"sunrise":true,"step":{"on":true,"rgbw":[0,255,0,0],"b":5,"vol":20,"uri":"hatch-library:///Sleep_Sounds/Crashing_Ocean_Waves_20210412.wav"},"plan":{"child_lock":false,"wake_alarm":true,"wait_if_playing":false,"snooze_minutes":9,"timing":{"end":0,"seconds":0},"extra":[]}}
```

A bedtime every day at 19:00 for two hours: light and sound for 20 minutes with the child lock on, then the sound
alone:

```json
{"op":"sched_save","name":"Bedtime","h":19,"m":0,"days":127,"minutes":120,"step":{"on":true,"rgbw":[255,60,0,0],"b":10,"vol":25,"uri":"hatch-library:///Sleep_Sounds/Crashing_Ocean_Waves_20210412.wav"},"plan":{"child_lock":true,"timing":{"end":1,"seconds":1200},"extra":[{"on":false,"vol":20,"uri":"hatch-library:///Sleep_Sounds/Crashing_Ocean_Waves_20210412.wav","timing":{"end":0,"seconds":0}}]}}
```

With `i` the schedule of that number is replaced, whole: send every field each time, since `fade_in`, `fade_out`,
`sound_in`, `once` and `sunrise` that are left out are stored as off. `skip` stays while the days and the time do,
and is cleared by a save with other days or another time.

`sched_on` switches schedule `i` on or off and changes nothing else:

```json
{"op":"sched_on","i":1,"on":false,"rev":9}
```

`sched_skip` leaves out the next `times` starts of schedule `i` (0 to 60; 0 takes the skip off):

```json
{"op":"sched_skip","i":0,"times":1,"rev":10}
```

`sched_delete` removes schedule `i` and what it plays:

```json
{"op":"sched_delete","i":1,"rev":11}
```

### What is on now

These change what the Hatch is doing and store nothing. They take no `rev`.

`light` changes only what it names: `on`, `rgbw`, `b` (1 to 100), `effect`. A color without `on` turns the light on
and ends an effect; so does an effect other than `none`.

```json
{"op":"light","on":true,"rgbw":[255,120,0,0],"b":40}
```

```json
{"op":"light","effect":"aurora"}
```

```json
{"op":"light","on":false}
```

`light_depth` sets how far the light moves in the effect `sound`, 0 to 100:

```json
{"op":"light_depth","v":60}
```

`sound` plays `uri`. `vol` (0 to 100) and `loop` are optional: without them the volume stays and the sound
repeats.

```json
{"op":"sound","uri":"hatch-library:///Sleep_Sounds/Crashing_Ocean_Waves_20210412.wav","vol":30}
```

`vol` sets the volume, 0 to 100; `mute` and `loop` take `on`; `pause`, `resume` and `stop` take nothing:

```json
{"op":"vol","v":35}
```

```json
{"op":"mute","on":true}
```

```json
{"op":"loop","on":false}
```

```json
{"op":"pause"}
```

```json
{"op":"resume"}
```

```json
{"op":"stop"}
```

`seek` goes to `pos` seconds into the sound that is playing from the card; `dur` is its length in seconds where
the asker knows it, else 0. 409 says this sound cannot be moved.

```json
{"op":"sound","uri":"hatch-library:///Recordings/Goodnight.mp3","loop":false}
```

```json
{"op":"seek","pos":120,"dur":600}
```

`loudest` sets the loudest the volume can be set, by anything, 10 to 100 (the entity Loudest Volume):

```json
{"op":"loudest","v":80}
```

`timer` turns everything off after `minutes` (up to 1440); 0 takes the timer off. Turns Off shows the moment.

```json
{"op":"timer","minutes":30}
```

```json
{"op":"timer","minutes":0}
```

`play` starts the ring item in place `i`, and `next_step` goes on to the next step of the routine that is on (409
when none is):

```json
{"op":"play","i":0}
```

```json
{"op":"next_step"}
```

`play_sched` starts what schedule `i` plays, now, as a favorite. `snooze` snoozes the wake-up alarm that is on
(409 when there is none to snooze):

```json
{"op":"play_sched","i":0}
```

```json
{"op":"snooze"}
```

`off` turns the light and the sound off and ends a routine, a snooze and a timer:

```json
{"op":"off"}
```

`alarms` with `on` false pauses all wake-up alarms until you send `on` true.
In Home Assistant you can also [pause wake-up alarms directly](#pause-wake-up-alarms-for-vacation).

```json
{"op":"alarms","on":false}
```

The page's other requests (the clock, the child lock, the timezone, updates) are in
`esphome/components/hatch_web/api.cpp`.

## Examples

Scripts and action calls for Home Assistant 2025.4 or newer. A `body` is JSON text: written out as it is, or made
from values with `to_json`.

### Read the lists

```yaml
script:
  hatch_lists:
    alias: Read the Hatch's touch ring and schedules
    sequence:
      - variables:
          pieces: []
          offset: 0
          rev: 0
          piece: {}
          lists: {}
      - repeat:
          sequence:
            - action: esphome.hatch_a1b2c3_hatch_items
              data:
                offset: "{{ offset }}"
              response_variable: piece
            - variables:
                again: "{{ offset > 0 and piece.rev != rev }}"
            - variables:
                pieces: "{{ [] if again else pieces + [piece.data] }}"
                offset: "{{ 0 if again else piece.next }}"
                rev: "{{ piece.rev }}"
          until: "{{ offset == -1 }}"
      - variables:
          lists: "{{ pieces | join | from_json }}"
      - stop: The lists are read
        response_variable: lists
```

```yaml
action: script.hatch_lists
response_variable: lists
```

`lists.ring[0].name` is the name of the first item on the ring, `lists.scheds` the schedules, `lists.rev` the
revision to send with a change. The pieces are kept as a list and joined at the end: Home Assistant takes the
spaces off the ends of a text a template makes, and a piece can end in one.

### See the upcoming schedules

Next Schedule and Next Schedule Name say what starts next. For all of them, soonest first, work each schedule's next
start out from the lists: its days and time, and `skip` starts left out.

```yaml
script:
  hatch_upcoming:
    alias: The Hatch's coming schedule starts, soonest first
    sequence:
      - variables:
          lists: {}
      - action: script.hatch_lists
        response_variable: lists
      - variables:
          upcoming: >-
            {% set out = namespace(starts=[]) %}
            {% for s in lists.scheds if s.enabled %}
              {% set find = namespace(skip=s.skip, at=none) %}
              {% for d in range(0, 7 * (s.skip + 2)) %}
                {% set t = (now() + timedelta(days=d)).replace(hour=s.h, minute=s.m, second=0, microsecond=0) %}
                {% if find.at is none and t > now() and s.days | bitwise_and(2 ** (t.isoweekday() % 7)) %}
                  {% if find.skip > 0 %}
                    {% set find.skip = find.skip - 1 %}
                  {% else %}
                    {% set find.at = t %}
                  {% endif %}
                {% endif %}
              {% endfor %}
              {% set out.starts = out.starts + [{"at": find.at.isoformat(), "i": s.i, "name": s.name, "minutes": s.minutes}] %}
            {% endfor %}
            {{ {"starts": out.starts | sort(attribute="at")} }}
      - stop: The coming starts
        response_variable: upcoming
```

```yaml
action: script.hatch_upcoming
response_variable: upcoming
```

`upcoming.starts` is a list of `at` (the start), `i`, `name` and `minutes`.

### Change a schedule's time, days, sound, color, volume or brightness

A schedule is saved whole, so the script reads it, changes what it was given and sends the rest back as it was.

```yaml
script:
  hatch_schedule_change:
    alias: Change one of the Hatch's schedules
    fields:
      index:
        description: The schedule's number (i)
      hour:
        description: 0 to 23
      minute:
        description: 0 to 59
      days:
        description: Sunday 1, Monday 2, Tuesday 4, Wednesday 8, Thursday 16, Friday 32, Saturday 64, added up
      sound:
        description: The sound's uri
      color:
        description: Red, green, blue and white, each 0 to 255
      volume:
        description: 0 to 100
      brightness:
        description: 1 to 100
    sequence:
      - variables:
          lists: {}
          reply: {}
      - action: script.hatch_lists
        response_variable: lists
      - variables:
          s: "{{ lists.scheds | selectattr('i', 'eq', index) | first }}"
      - action: esphome.hatch_a1b2c3_hatch_request
        data:
          body: >-
            {{ {"op": "sched_save", "rev": lists.rev, "i": s.i, "name": s.name,
                "h": hour | default(s.h), "m": minute | default(s.m), "days": days | default(s.days),
                "minutes": s.minutes, "enabled": s.enabled,
                "fade_in": s.fade_in, "fade_out": s.fade_out, "sound_in": s.sound_in,
                "once": s.once, "sunrise": s.sunrise,
                "step": {"on": s.on, "rgbw": color | default(s.rgbw), "b": brightness | default(s.b),
                         "effect": s.effect, "uri": sound | default(s.uri), "vol": volume | default(s.vol),
                         "clock": s.clock, "loop": s.loop},
                "plan": s.plan | default(none)} | to_json }}
        response_variable: reply
      - stop: The Hatch's answer
        response_variable: reply
```

Wake up at 7:15 instead:

```yaml
action: script.hatch_schedule_change
data:
  index: 0
  hour: 7
  minute: 15
response_variable: reply
```

Quieter and a little brighter, every day:

```yaml
action: script.hatch_schedule_change
data:
  index: 0
  days: 127
  volume: 15
  brightness: 20
response_variable: reply
```

`reply.status` is 200 when it was done, and `reply.body | from_json` the Hatch's answer.

### Switch a schedule on or off

The script reads the revision, sends the change with it, and does both again when the lists changed in between.

```yaml
script:
  hatch_schedule_switch:
    alias: Switch one of the Hatch's schedules on or off
    fields:
      index:
        description: The schedule's number (i)
      "on":
        description: true or false
    sequence:
      - variables:
          seen: {}
          reply: {}
      - repeat:
          sequence:
            - action: esphome.hatch_a1b2c3_hatch_items
              data:
                offset: -1
              response_variable: seen
            - action: esphome.hatch_a1b2c3_hatch_request
              data:
                body: >-
                  {{ {"op": "sched_on", "i": index, "on": on, "rev": seen.rev} | to_json }}
              response_variable: reply
          until: "{{ reply.status != 409 or repeat.index >= 3 }}"
      - stop: The Hatch's answer
        response_variable: reply
```

```yaml
action: script.hatch_schedule_switch
data:
  index: 0
  "on": false
response_variable: reply
```

### Change which favorite a schedule plays

A schedule holds a copy of what it plays. The script copies the name, the step and the plan of an item on the touch
ring into the schedule and leaves its time, days, length and options as they are. The alarm fields are part of the
plan: a schedule that takes a ring item's plan is not a wake-up alarm.

```yaml
script:
  hatch_schedule_plays:
    alias: Have one of the Hatch's schedules play an item of the touch ring
    fields:
      index:
        description: The schedule's number (i)
      favorite:
        description: The item's place on the touch ring, 0 for the first
    sequence:
      - variables:
          lists: {}
          reply: {}
      - action: script.hatch_lists
        response_variable: lists
      - variables:
          s: "{{ lists.scheds | selectattr('i', 'eq', index) | first }}"
          f: "{{ lists.ring[favorite] }}"
      - action: esphome.hatch_a1b2c3_hatch_request
        data:
          body: >-
            {{ {"op": "sched_save", "rev": lists.rev, "i": s.i, "name": f.name,
                "h": s.h, "m": s.m, "days": s.days, "minutes": s.minutes, "enabled": s.enabled,
                "fade_in": s.fade_in, "fade_out": s.fade_out, "sound_in": s.sound_in,
                "once": s.once, "sunrise": s.sunrise,
                "step": {"on": f.on, "rgbw": f.rgbw, "b": f.b, "effect": f.effect, "uri": f.uri,
                         "vol": f.vol, "clock": f.clock, "loop": f.loop},
                "plan": f.plan | default(none)} | to_json }}
        response_variable: reply
      - stop: The Hatch's answer
        response_variable: reply
```

```yaml
action: script.hatch_schedule_plays
data:
  index: 0
  favorite: 1
response_variable: reply
```

### Set a color, a brightness, a sound and a volume now

```yaml
- action: esphome.hatch_a1b2c3_hatch_request
  data:
    body: '{"op":"light","rgbw":[0,0,255,0],"b":25}'
  response_variable: reply
- action: esphome.hatch_a1b2c3_hatch_request
  data:
    body: '{"op":"sound","uri":"hatch-library:///Sleep_Sounds/Crashing_Ocean_Waves_20210412.wav"}'
  response_variable: reply
- action: esphome.hatch_a1b2c3_hatch_request
  data:
    body: '{"op":"vol","v":45}'
  response_variable: reply
```

With a value from Home Assistant:

```yaml
action: esphome.hatch_a1b2c3_hatch_request
data:
  body: >-
    {{ {"op": "vol", "v": states("input_number.nursery_volume") | int} | to_json }}
response_variable: reply
```

### Make a schedule

```yaml
action: esphome.hatch_a1b2c3_hatch_request
data:
  body: >-
    {"op":"sched_save","name":"Nap","h":13,"m":0,"days":127,"minutes":90,
     "step":{"on":true,"rgbw":[255,60,0,0],"b":10,"vol":25,
             "uri":"hatch-library:///Sleep_Sounds/Crashing_Ocean_Waves_20210412.wav"}}
response_variable: reply
```

### Make a favorite

```yaml
action: esphome.hatch_a1b2c3_hatch_request
data:
  body: >-
    {"op":"ring_save","name":"Night light","step":{"on":true,"rgbw":[255,0,0,0],"b":5,"vol":0}}
response_variable: reply
```

The new item is the last on the ring. `favorite_play` or `{"op":"play","i":...}` starts it.
