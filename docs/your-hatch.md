# Your Hatch

For a Hatch Rest+ or Rest (2nd gen) on this firmware. It runs on your Wi-Fi with no account and no cloud; the
Hatch phone app does not see it.

It's a hobby project, and there's no definite way back to Hatch's software.

## Set-up

1. Plug it in. It opens a Wi-Fi network called `hatch-xxxxxx`, with no password.
2. Join it with your phone (or scan the QR code on the card). The set-up page opens; if it doesn't, go to
   `http://192.168.4.1`.
3. Pick your Wi-Fi, enter the password, save. The Hatch restarts, joins, and takes its clock and time zone from
   your phone.
4. Its page is then at `http://hatch-xxxxxx.local` or its IP address. Bookmark it.

Wrong password: it reopens its own network after a minute or two. Try again.

No Wi-Fi at all: choose "Use without Wi-Fi". Buttons, touch and schedules still work.

Once the Hatch has a Wi-Fi, its own `hatch-xxxxxx` network (which it opens when it cannot find yours) only shows
what is on. To change something there, press the two-arrows button underneath twice: that allows changes for 5
minutes. Updates, starting over, the page password and recordings are taken only over your home Wi-Fi.

## Using it

- Tap the top to step through the saved lights and sounds; hold it to turn off.
- The buttons do volume, brightness and the night light.
- Everything else is on the page: colors, sounds, the touch ring, schedules, child lock, clock.
- **Light effects:** under the colors on the Play tab. Rainbow, Candle, Ocean, Aurora and Sunset bring their own
  colors; Breathing, Twinkle and With the sound (the light moves with whatever is playing; a slider sets how far)
  use the color you chose. Tap an effect again to turn it off.
- **Clock:** Settings, Clock has 24-hour time and when the clock shows. Turn "Show the time" off and type a text
  to show instead of the time; longer text scrolls. The clock is as bright as the light; under Play, Light,
  Clock choose "Its own" to give it a brightness of its own.
- **Favorites from Hatch's app:** Settings, Sound and buttons, Hatch app favorites, Read (on the Hatch's page or in the Home Assistant card). What the app had on the
  touch ring is listed in its order, each with its light, sound, volume and length; Add puts one on this ring, Add all
  puts every one. A routine of more than three steps keeps its first three. A sound the card no longer has is named,
  and that item comes over with its light alone.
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
- **Time zone:** Settings, Clock, Timezone. Without a choice there it uses Home Assistant's, else your phone's from
  set-up. "Automatic" takes a choice off again.
- **Home Assistant** (optional) finds it as an ESPHome device. The
  [Hatch card](https://github.com/redi2001/hatch-rest-card) reads and saves the touch ring and schedules on the
  Hatch.
- **Music Assistant** (optional) finds it by itself as a Sendspin player: Spotify, AirPlay and web radio play
  through the Hatch.

  [![Add the Hatch to Home Assistant](https://my.home-assistant.io/badges/config_flow_start.svg)](https://my.home-assistant.io/redirect/config_flow_start/?domain=esphome)

Schedules live on the Hatch and run without your phone, the internet or Home Assistant. After a restart or a power
cut the Hatch goes back to what was on, and it ends at its own time.

## Travel mode

For taking a Rest+ away from home. The Hatch leaves Wi-Fi alone and runs from its buttons, touch and schedules.

1. **On:** hold the two-arrows button underneath 3 to 6 seconds and let go. The clock shows `trvL` and the Hatch
   says "Travel mode on". Or: Settings, Wi-Fi, Travel mode. Keep off the power button: with it pressed, the hold is
   ignored. So is a hold in the first 3 minutes after the Hatch starts.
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
settings. It does not touch the card: the sounds and your own recordings stay. Before giving the Hatch to someone
else, delete your recordings (My recordings on its page), then start over.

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
