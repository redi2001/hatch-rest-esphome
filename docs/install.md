# Installing on a stock Hatch

Puts this firmware on a Hatch Rest+ or Rest (2nd gen) that runs Hatch's own firmware. Nothing is opened: the
install goes over Bluetooth and Wi-Fi from your computer and takes about ten minutes. One firmware file serves
both models. You start the installer; its page then guides you.

**You need**

- a Windows PC or a Mac or Linux computer with Bluetooth, on the Wi-Fi the Hatch is on;
- a Hatch Rest+ or Rest of the 2nd generation (HBRESTPLUS2, HBREST2; the page names the model it finds), on stock
  firmware 7.1.503 or newer. Older stock turns the install down: set the Hatch up once in Hatch's app, let the app
  update it, then come back.

The sounds on the Hatch stay. The favorites and the schedules made in Hatch's app can be brought over afterwards
(Settings, Sound, Hatch app favorites).

## 1. Start the installer

Follow the part for your computer. Both end with the installer's page open in your browser. The installer finds
your computer's address and fetches the firmware by itself.

### On Windows

1. Download [hatch-installer-windows.zip](https://github.com/redi2001/hatch-rest-esphome/releases/latest/download/hatch-installer-windows.zip).
   Right-click it, **Extract All**, **Extract**. (Double-clicking inside the ZIP without extracting does not work.)
2. In the unpacked folder, double-click `flash-hatch.cmd`. If Windows asks whether to run it, run it; if the
   firewall asks, allow it on private networks.
3. A window opens, then the installer's page in your browser. Leave the window open: closing it stops the
   installer.

Nothing else is installed: the download carries its own Python.

### On a Mac or Linux

In a terminal:

```sh
curl -L https://github.com/redi2001/hatch-rest-esphome/releases/latest/download/hatch-installer.tar.gz | tar xz
sh hatch-installer/flash-hatch.sh
```

It needs Python 3.10 or newer (`python3 --version`). The first run sets itself up, then the installer's page opens
in your browser. Leave the terminal open: closing it stops the installer. On a Mac, allow the terminal to use
Bluetooth when asked.

> **More than one network connection** (a cable and Wi-Fi, a VPN): the page's first step shows the address the
> Hatch will fetch from. If it is not this computer's address on the Hatch's Wi-Fi, pick the right one under
> **Advanced**, This computer's address.

From a copy of the repository instead of the download: `flash-hatch.cmd` and `flash-hatch.sh` at its top do the
same with the Python on your computer (Windows: Python 3.12 or newer from [python.org](https://www.python.org/downloads/)).

## 2. Follow the page

The installer's page takes you through the rest, one step at a time:

1. **Find your Hatch.** Put it in pairing mode (hold the two-arrows button underneath about 3 seconds, until the
   clock shows `on`) and scan. The scan ends as soon as it hears the Hatch and shows its model, stock firmware
   and whether it can be installed. With several Hatches in pairing mode, pick one.
2. **Wi-Fi.** A Hatch that has never been set up in Hatch's app gets your network here.
3. **Install.** About two minutes: the Hatch answers `OK`, fetches the time, downloads the firmware from your
   computer (allow the installer if the firewall asks) and restarts. Switch the Hatch's light off first:
   it drops the request while its light is on and within ten minutes of one of its routines. The installer asks
   by the other route when the Hatch does not know the first, and once more when nothing is fetched. The page
   sounds two notes when the firmware is in.
4. **Set it up.** The Hatch joins the Wi-Fi it was on with Hatch's app, says "Connected", and keeps its time
   zone. The page finds it there and gives you **Open its page**. If the Hatch opens a Wi-Fi network called
   `hatch-xxxxxx` instead (it does when it could not join within a minute or two), join that from a phone or the
   computer (no password), the set-up page opens (or go to `http://192.168.4.1`), pick your Wi-Fi and save. More
   in [Your Hatch](your-hatch.md#set-up).

## What it has been run on

| Model | Stock firmware | Route | |
|---|---|---|---|
| Rest+ | 7.1.645, 7.1.649, 7.1.650 | WSUP | installs |
| Rest+ | 7.1.503 | state.rF | installs |
| Rest | 7.1.650, 7.1.651 | WSUP | installs |
| either | 7.1.345 | | refused: update it in Hatch's app first |

Another version? [Report how it went](https://github.com/redi2001/hatch-rest-esphome/issues/new/choose).

Another Hatch model (a Restore, a Rest Mini)? This firmware is not for it, but the Find step still reads what it is
and installs nothing: put it in pairing mode, scan, pick it, and use **Report this model** on the page. That is how
the list of models that can be installed this way gets made.

## If it does not go

| You see | It means |
|---|---|
| `E01` on install | its stock firmware takes neither install request (the installer tries both): update it in Hatch's app first |
| `OK`, then no download | its light was on or one of its routines was due within ten minutes (switch the light off, Install again); or it could not get the time, or could not reach your computer: allow the installer in the firewall |
| nothing at all | put it in pairing mode again and retry |
| still no download | block the Hatch from the internet except `time.hatchbaby.com` (TCP 80) for the install (the page shows its Wi-Fi address under Advanced), or on Windows use the PC's Mobile Hotspot ([`flasher/windows`](../flasher/windows/README.md); start the installer with `flash-hatch.cmd 192.168.137.1`). A Hatch that reaches Hatch's cloud can ignore the request. Take the rule out afterwards |
| no firmware on the first step | the installer could not reach GitHub: check the internet connection and start it again |
| an empty Wi-Fi list | move the Hatch closer and scan again |

### Home Assistant finds the Hatch but the Night Light is missing

Check the ESPHome device's entities and the Home Assistant logs. If only one entity of each type appears
and the log says the device does not generate unique IDs, try updating Home Assistant.
[One installer report](https://github.com/redi2001/hatch-rest-esphome/issues/14) found that moving from
Home Assistant 2025.12 to 2026.12 brought the missing entities back.

Installer reference: [flasher/README.md](../flasher/README.md).
