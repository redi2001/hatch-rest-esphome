# What differs from stock

Compared with Hatch's own firmware on a Rest or Rest+ (2nd gen).

## Gone

- The Hatch account, the cloud and the phone app.
- Updates from Hatch.

## The same

- The light, the sounds on the card, the volume and brightness buttons, the clock and the child lock.
- The touch ring: tap to step through your favourites, hold to turn off.
- Rest+: battery, charging base, power button, the status lights underneath when tipped.
- Light and sound fade in and out as before.

## New

| | |
|---|---|
| A page of its own | Set-up, colours, sounds, favourites and schedules from any browser on your Wi-Fi. |
| Everything on the device | Favourites, schedules and the clock work with no internet and no Home Assistant. |
| Schedules | Bedtime and wake-up with a slow light, a slow sound, a length, a wind-down, skip-once and run-once. |
| Wake-up alarm | A schedule can be an alarm with a snooze: tap the top to snooze, hold to end. |
| Sunrise colours | A schedule's slow light can rise from deep red through amber to its own colour. |
| Light effects | Rainbow, Candle, Ocean, Breathing and With the sound. |
| My recordings | MP3, WAV, or any audio converted in the browser, sent from the page or the Home Assistant card; Record where the browser allows the microphone. |
| Time zone | Chosen on the page, else Home Assistant's, else the set-up phone's. |
| After a restart or power cut | It goes back to what was on, which ends at its own time. |
| Battery (Rest+) | Level and power source on the page. |
| Status lights (Rest) | Wi-Fi and lock. |
| Travel mode (Rest+) | Wi-Fi off away from home, the page on a button press, back by itself at home. |
| Its own network | Once it has a Wi-Fi, changes over the Hatch's own network need two presses of the bottom button; updates, start over, the page password and recordings only over the home Wi-Fi. |
| Night-light button | Its colour and brightness are yours to set. |
| Home Assistant | An ESPHome device; a [dashboard card](https://github.com/redi2001/hatch-rest-card) that keeps the touch ring and schedules on the Hatch; blueprints for the buttons. |
| Music | A media player for Home Assistant and Music Assistant: Spotify, AirPlay, web radio. Web sounds can be kept on the card. |
| Updates | From this repository, signed, on request or nightly, with an early channel. A version that does not prove itself is replaced by the previous one. |
| One image | The same firmware on the Rest and the Rest+. |
| Start over | Hold the buttons to wipe it before handing it on. |

How it is built: [config guide](rest-plus-2-esphome.md), [the page](web-page.md), [releases](release.md),
[Rest+ power](rest-plus-power.md), [Rest+ indicators](rest-plus-indicators.md).

## Change log

| Version | Changes |
|---|---|
| 2026.12.41 | First release. |
