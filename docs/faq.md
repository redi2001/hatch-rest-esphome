# Questions

**Which Hatches does it run on?**
The Rest+ (2nd gen, HBRESTPLUS2) and the Rest (2nd gen, HBREST2). One image serves both.

**Do I have to open it?**
No. It installs over Bluetooth and Wi-Fi from a computer: [Installing on a stock Hatch](install.md).

**Do I need Home Assistant?**
No. The Hatch has its own page and keeps its favourites and schedules itself. Home Assistant is there if you want
it.

**Does the Hatch app still work with it?**
No. The Hatch leaves Hatch's account and cloud for good.

**Do the sounds stay?**
Yes. What is on the Hatch's card stays there and shows in the list.

**Does it need the internet?**
Only for updates and for music or radio from the web. Light, card sounds, schedules and the clock run without it.

**My Hatch is on old stock firmware.**
If the flasher shows a version older than 7.1.503, set the Hatch up once in Hatch's app, let it update, then
install.

**The clock is hours off.**
Settings, Timezone on its page shows the zone in use and where it came from: chosen there, Home Assistant's, the
set-up phone's, or built in (US Central). Choose yours there.

**What happens to the time over a restart?**
The Hatch keeps its own record of the time in memory that a restart leaves alone, because Hatch's stock bootloader
overwrites the checksum of the clock the chip itself keeps. It shows that time at once, but holds schedules for up to
40 seconds for internet time or Home Assistant to confirm it, and never lets it end what is on. After a power cut the
clock waits for a time source. [Details](web-page.md#the-clock-over-a-restart).

**How do updates arrive?**
From this repository. Tap Update on the Hatch's page, or switch on automatic updates and it installs at 2 AM. Updates
are signed: the Hatch installs only what this firmware's publisher signed. A version that does not prove itself is
replaced by the previous one.

**The page says "Open the Hatch by its own address".**
Open it by its IP address, `http://hatch-xxxxxx.local`, or the name your router gives it (`hatch-xxxxxx.lan`,
`.home`, `.internal`, `.localdomain`, `.home.arpa`).

**The page says "Press the Hatch's bottom button first".**
You are on the Hatch's own network. Press the two-arrows button twice (in travel mode: once) to allow changes for
5 minutes. [More](your-hatch.md#set-up).

**There is no Record button on the page.**
Browsers allow the microphone only on https pages, and the Hatch's page is plain http. Record from the Home
Assistant card, or send a voice memo from your phone's files.

**Is the battery level exact?**
On battery it uses the original firmware's scale from the battery's voltage, in steps of 5. While charging it is an
estimate that rises with time and reads 100 only when charging has finished.

**Can I change the firmware?**
Yes. It is ESPHome: [Building and releasing](release.md).

**Something went wrong.**
[Open an issue](https://github.com/redi2001/hatch-rest-esphome/issues/new/choose) with the model and the stock
version the flasher showed.

## Not done yet

| | Where it stands |
|---|---|
| A way back to Hatch's firmware | not worked out; only a serial full-flash backup restores stock |
| Bluetooth speaker | written, not run on a Hatch |
| An installer that needs no Python | not started |
| Shake gestures | switched off |
| Recording on the Hatch's own page | browsers need https for the microphone; the page is http |
| Other Hatch models | not looked at |
