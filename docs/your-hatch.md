# Your Hatch

For a Hatch Rest+ or Rest (2nd gen) on this firmware. It runs on your Wi-Fi with no account and no cloud; the
Hatch phone app does not see it.

It's a hobby project, and there's no definite way back to Hatch's software.

## Set-up

A Hatch that was on your Wi-Fi with Hatch's app joins it again by itself after the install and says "Connected":
its address crosses its clock, and its page is at `http://hatch-xxxxxx.local`. The steps below are for a Hatch that
opens its own Wi-Fi network instead.

1. Plug it in. It opens a Wi-Fi network called `hatch-xxxxxx`, with no password, and says that it is ready to set up.
2. Join it with your phone (or scan the QR code on the card). The set-up page opens; if it doesn't, go to
   `http://192.168.4.1`.
3. Pick your Wi-Fi, enter the password, save. The Hatch restarts, joins, says "Connected", and takes its clock and
   time zone from your phone. Its address then crosses its clock.
4. Its page is then at `http://hatch-xxxxxx.local` or its IP address. The set-up page copies that address when you
   tap Connect: back on your Wi-Fi, paste it into your browser. Bookmark it.

Wrong password: it reopens its own network after a minute or two. Try again.

No Wi-Fi at all: choose "Use without Wi-Fi". Buttons, touch and schedules still work.

Once the Hatch has a Wi-Fi, its own `hatch-xxxxxx` network (which it opens when it cannot find yours) only shows
what is on. To change something there, press the two-arrows button underneath twice: the Hatch says "Changes are
allowed now", for 5 minutes. Updates, starting over, the page password and recordings are taken only over your home Wi-Fi.

## Change network

On a Rest or Rest+ running 2026.12.74 or newer, open the Hatch’s own page on its current Wi-Fi.
Use a trusted network. If you just installed firmware, give the Hatch three minutes to finish its startup check.

1. Go to **Settings → Wi-Fi → Change network**.
2. Enter the new 2.4 GHz network name and password. Leave the password blank only for an open network.
3. Tap **Connect**, check the network name, and confirm with **Change network**.
4. The Hatch tries the new network and restarts. Join that network on your phone and open the Hatch’s page again.
   Its IP address may have changed.

If the Hatch cannot join within 40 seconds, it restarts with the previous network. Favorites and schedules stay
in place. If the original network is already gone, join the Hatch’s own Wi-Fi and follow the setup steps above.

## Using it

The Hatch page follows the light or dark appearance of your phone or computer. The card follows Home Assistant.

- Tap the top to step through the saved lights and sounds; hold it to turn off.
- The buttons do volume, brightness and the night light.
- Everything else is on the page: colors, sounds, the touch ring, schedules, child lock, clock.
- **Light effects:** under the colors on the Play tab. Rainbow, Candle, Ocean, Aurora and Sunset bring their own
  colors; Breathing, Twinkle and With the sound (the light moves with whatever is playing; a slider sets how far)
  use the color you chose. Tap an effect again to turn it off.
- **Clock:** Settings, Clock has 24-hour time and when the clock shows. Turn "Show the time" off and type a text
  to show instead of the time; longer text scrolls. The clock is as bright as the light; under Play, Light,
  Clock choose "Its own" to give it a brightness of its own.
- **Favorites from Hatch's app:** Settings, Sound, Hatch app favorites, Read (on the Hatch's page or in the Home Assistant card). What the app had on the
  touch ring is listed in its order, each with its light, sound, volume and length; Add puts one on this ring, Add all
  puts every one. A routine of more than three steps keeps its first three. A sound the card no longer has is named,
  and that item comes over with its light alone. The schedules the app had are listed under them: Add schedule makes
  one here with its time, its days and its length (a dated one-time schedule is left out).
- **Wake-up alarm:** mark a schedule as an alarm and give it a snooze length. When it goes off, tap the top to
  snooze; hold the top to end it.
- **Sunrise colors:** a schedule's slow light can rise from deep red through amber to its own color.
- **My recordings:** in the sound list, under My recordings. Send an MP3 or WAV, or a voice memo or any other audio,
  which your browser converts first (up to 20 minutes, 50 MB; in the Home Assistant card up to 5 minutes, 10 MB).
  Where the browser allows the microphone (an https page, such as Home Assistant's), a Record button records
  straight to the Hatch. A recording plays like any other sound; rename or delete it there.
- **Battery (Rest+):** the page shows the level, with a bolt while the Hatch has power. On battery the level uses
  the original firmware's scale, in steps of 5, and only goes down; while charging it rises with time and reads 100
  when charging is done. A Hatch whose battery no longer holds a charge works as long as it stays plugged in. The
  battery is one cylindrical 3.7 V lithium-ion cell in blue wrap, with a three-wire plug (red, black, white), in
  the centre column under the shade. The way in is the [teardown](teardown.md); the last two pages of the FCC
  filing's internal photos ([2AFYZHBRESTPLUS2](https://fccid.io/2AFYZHBRESTPLUS2)) show the cell and its plug.
- **Spoken messages:** the Hatch says a few words when you press something on it: "Travel mode on" and "off",
  "Changes are allowed now", "Starting over". Settings, Sound, Spoken messages turns them off (in Home
  Assistant: the switch Spoken Messages). It never speaks by itself, for a schedule, or for anything done from the
  page or Home Assistant. A sound that is playing stops for the line and goes on afterwards from where it was. The
  lines of set-up are always said.
- **Child Lock:** Settings, Buttons. "Buttons are" shows Unlocked or Locked; tap the other one to change it. While
  locked, presses are ignored; the night light button still works. "Lock automatically" locks at set times (from, to
  and the days) or while light or sound is on. Tapping Unlocked while it is locked automatically unlocks it until
  the next time it would lock.
- **Program buttons** is under Settings → Buttons. The touch ring, volume, brightness and night light
  each have two independent switches. **Hatch action** runs the built-in action. **Send to Home Assistant**
  reports presses to your automations. Both can be on together. Turn both off to disable a button.
  For **Home Assistant only**, turn off **Hatch action** and leave the other switch on. You can then map
  tap, double tap, triple tap and hold with the [buttons blueprint](rest-plus-2-esphome.md#buttons-and-blueprint).
  Its “Event device name” is the name in the Hatch's address, like `hatch-1a2b3c`. Local actions stay
  off even if Home Assistant disconnects. Child Lock covers every button but the night light.
  The two-arrows button has no switches.
- **Night light button:** Settings, Buttons, Night light button. Choose the color and the brightness the button
  turns on and tap Save; the Hatch does not light up for it. "Use the light as it is now" takes the light the
  Hatch shows at that moment.
- **Time zone:** Settings, Clock, Timezone. Without a choice there it uses Home Assistant's, else your phone's from
  set-up. "Automatic" takes a choice off again.
- **Home Assistant** (optional) finds it as an ESPHome device. The
  [Hatch card](https://github.com/redi2001/hatch-rest-card) reads and saves the touch ring and schedules on the
  Hatch.

  [![Add the Hatch to Home Assistant](https://my.home-assistant.io/badges/config_flow_start.svg)](https://my.home-assistant.io/redirect/config_flow_start/?domain=esphome)

Schedules live on the Hatch and run without your phone, the internet or Home Assistant.
After a power cut, a schedule that can resume uses the clock to work out how much time is left.

Starting with 2026.12.75, a favorite you start by hand can also return after a power cut. It must loop a
sound from the Hatch's memory card without a timer or extra steps. Give it a few seconds to save changes.
The light and sound return together, with the track starting from the beginning. Stop playback to clear
the saved favorite. Streams, previews and timed favorites stay off. After recovery the Hatch waits for a
minute of stable playback before saving again, so a failing power supply cannot keep restarting the sound.

## Music Assistant

If you use Music Assistant, it finds the Hatch as a [Sendspin player](https://www.music-assistant.io/player-support/sendspin/).
You can play Spotify, AirPlay and web radio through it. The Hatch's page shows the track title and artist.

1. In Music Assistant, open **Settings → Players** and choose your Hatch.
2. Turn on **Show advanced settings**. Under **Output protocols → Sendspin**, set **Preferred audio format**
   to **FLAC 48kHz/16bit mono** and save. Repeat for each Hatch.
3. To play from the Spotify app, go to **Settings → Plugins**. Add the
   [Spotify Connect plugin](https://www.music-assistant.io/plugins/spotify-connect/) if needed, then open its
   settings. Under **Connected players**, select the Hatches you want in the Spotify app.
4. Set **Streaming quality** to **Very high (about 320 kbps)** and save.

**Streaming quality** sets the maximum quality Music Assistant requests from Spotify for all players using
the plugin. **Preferred audio format** controls what Music Assistant sends over Wi-Fi to each Hatch.

## Phone alerts

With Home Assistant and its app on your phone, a blueprint sends an alert when a Hatch needs a look.

[![Import the alerts blueprint](https://my.home-assistant.io/badges/blueprint_import.svg)](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fgithub.com%2Fredi2001%2Fhatch-rest-esphome%2Fblob%2Fhome%2Fblueprints%2Fautomation%2Fhatch%2Falerts.yaml)

1. Import the blueprint (the button above, or Settings, Automations, Blueprints, Import, with the address of
   [`blueprints/automation/hatch/alerts.yaml`](../blueprints/automation/hatch/alerts.yaml)).
2. Create an automation from it: choose the Hatch and the phone.
3. Make one automation for each Hatch.

| Alert | Sent when | On the phone |
|---|---|---|
| Offline | Home Assistant has not heard from the Hatch for 15 minutes | **Nursery Hatch is offline**<br>No contact for 15 min. Schedules still run. |
| On battery | off its base and its cable for 20 minutes | **Nursery Hatch is on battery**<br>Off base 20 min. Battery 62 %. |
| Battery low | on battery at 20 % or under | **Nursery Hatch battery is low**<br>Battery 20 %. Still off base. |
| A schedule didn't start | the Hatch reports a schedule as missed or failed | **Nursery Hatch missed a schedule**<br>06:00 schedule didn't start. |
| Restarted itself | it started again without being asked | **Nursery Hatch restarted itself**<br>It froze and reset. Light on, sound playing. |
| Lost power | it started after a power cut | **Nursery Hatch lost power**<br>Power is back. Light on, sound off. |
| No sounds | the card inside has not started for two minutes | **Nursery Hatch has no sounds**<br>Sound card didn't start. Hatch keeps retrying. |
| | the card works again | **Nursery Hatch has sounds again**<br>Sound card started. |
| Silent | a sound should play and the speaker or the player is not running | **Nursery Hatch is silent**<br>Speaker didn't switch on. Restart in Home Assistant. |

Each alert is written into the Hatch's logbook in Home Assistant too. Each alert can be switched off in the
automation, and the three waiting times and the battery level can be changed there. A schedule that didn't start, a
restart, no sounds and silent arrive as time-sensitive on an iPhone. An update, the Restart button and travel mode
send no alert. A Rest has no battery: its two battery alerts stay quiet.

## Travel mode

For taking a Rest+ away from home. The Hatch leaves Wi-Fi alone and runs from its buttons, touch and schedules.

1. **On:** hold the two-arrows button underneath 3 to 6 seconds and let go. The clock shows `trvL` and the Hatch
   says "Travel mode on". Or: Settings, Wi-Fi, Travel mode. Keep off the power button: with it pressed, the hold is
   ignored. So is a hold in the first 3 minutes after the Hatch starts (a start that follows leaving travel mode is
   not counted).
2. **The page while away:** press the two-arrows button once. The clock shows `PAGE`. Join the `hatch-xxxxxx` Wi-Fi
   within 5 minutes and the page opens, with changes allowed. It sets the Hatch's clock from your phone.
3. **Off:** the same hold again. The clock shows `hoME` and the Hatch restarts onto your Wi-Fi. Back home on its
   base or a cable, it does this by itself within a few minutes.

Tip the Hatch to see the lights underneath: the Wi-Fi light is yellow in travel mode. At home, green means connected
to Home Assistant, yellow means on Wi-Fi without it, red means no Wi-Fi.

## Updates

On the page: Settings, Updates, Check, Update. About 30 seconds. Turn on "Update automatically" and it does this
itself at 2 AM. If a new version does not run well, the Hatch goes back to the previous one. **New versions early** (on the page; **Early Updates** in Home Assistant) gets
each new version a day before everyone else.

| The page says | Meaning |
|---|---|
| This update is not signed by this firmware's publisher | the file at the update address is not the publisher's; nothing is installed |
| The download did not match; try again later | the file was being replaced on the server; check again in a few minutes (an automatic update does this itself) |
| This version is still being checked | the version installed minutes ago is proving itself; update after that |

An update address of your own must start with `https://`.

## Starting over

Rest+: hold the power button and the two-arrows button together about 6 seconds, until it says "Starting over".
Rest: hold the two-arrows button 10 seconds. Or Settings, Start over. This wipes the Wi-Fi, favorites, schedules and
settings, and the Wi-Fi and settings the original Hatch firmware had saved. It does not touch the card: the sounds
and your own recordings stay. Before giving the Hatch to someone else, delete your recordings (My recordings on its
page), then start over.

## Trouble

- **Page won't open:** try `http://hatch-xxxxxx.local`, the IP address from your router's device list, or the name
  your router gives it (`hatch-xxxxxx.lan`, `.home`, `.internal`, `.localdomain`, `.home.arpa`). Any other name
  gets "Open the Hatch by its own address".
- **"Press the Hatch's bottom button first":** you are on the Hatch's own network. Press the two-arrows button twice
  (in travel mode: once).
- **Dropped off Wi-Fi:** it reopens its `hatch-xxxxxx` network. Join it, press the two-arrows button twice and set
  the Wi-Fi again.
- **The clock is hours off:** Settings, Clock, Timezone shows the zone in use and where it came from; choose yours.
- **Still stuck:** start over.

More: [Questions](faq.md).
