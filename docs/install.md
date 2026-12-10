# Installing on a stock Hatch

Puts this firmware on a Hatch Rest+ or Rest (2nd gen) that runs Hatch's own firmware. Nothing is opened: the
install goes over Bluetooth and Wi-Fi from your computer and takes about fifteen minutes. One firmware file serves
both models. You start the flasher; its page then guides you.

**You need**

- a Windows PC or a Mac or Linux computer with Bluetooth, on the Wi-Fi the Hatch will use;
- Python 3.12 or newer ([python.org](https://www.python.org/downloads/));
- a Hatch Rest+ or Rest of the 2nd generation (HBRESTPLUS2, HBREST2; the page names the model it finds), on stock
  firmware 7.1.503 or newer. Older stock turns the install down: set the Hatch up once in Hatch's app, let the app
  update it, then come back.

The sounds on the Hatch stay. The favourites made in Hatch's app can be brought over to the touch ring afterwards
(Settings, Sound and buttons, Hatch app favourites). Its schedules are set up again on the Hatch's page.

## 1. Start the flasher

Follow the part for your computer. Both end with the flasher's page open in your browser.

### On Windows

1. Download [the installer (ZIP)](https://github.com/redi2001/hatch-rest-esphome/archive/refs/heads/home.zip).
   Right-click it, **Extract All**, **Extract**. (Double-clicking inside the ZIP without extracting does not work.)
2. In the unpacked folder, double-click `flash-hatch.cmd`.
3. A window opens. It shows your PC's address, sets things up (the first time only), downloads the firmware and opens
   the flasher's page in your browser. Leave the window open: closing it stops the flasher.

> **If the address it shows is wrong** (it should be your PC's address on the Wi-Fi the Hatch will use; a PC with more
> than one network connection can pick another): close the window, open a command prompt in the unpacked folder
> (type `cmd` in the folder's address bar, press Enter), run `ipconfig`, find the "IPv4 Address" of your Wi-Fi or
> Ethernet, and start the flasher with it: `flash-hatch.cmd 192.168.1.23` (your own address in place of this one).

### On a Mac or Linux

1. Find your computer's address on the Wi-Fi. Mac: System Settings, Wi-Fi, Details, "IP address".
   Linux: run `hostname -I` (the first address).
2. In a terminal, run these lines, putting your address in place of `192.168.1.23` in the last one:

   ```sh
   git clone https://github.com/redi2001/hatch-rest-esphome
   cd hatch-rest-esphome
   python3 -m venv .venv-flasher
   .venv-flasher/bin/pip install -r flasher/requirements.txt
   curl -LO https://raw.githubusercontent.com/redi2001/hatch-rest-esphome/firmware/hatch-rest.ota.bin
   .venv-flasher/bin/python flasher/server.py --advertise 192.168.1.23 --esphome hatch-rest.ota.bin
   ```

3. Open `http://127.0.0.1:8000` in your browser. Leave the terminal open: closing it stops the flasher.

## 2. Follow the page

The flasher's page takes you through the rest, one step at a time:

1. **Find your Hatch.** Put it in pairing mode (hold the two-arrows button underneath about 3 seconds, until the
   clock shows `on`) and scan. Picking it shows its model, stock firmware and whether it can be installed.
2. **Wi-Fi.** A Hatch that has never been set up in Hatch's app gets your network here.
3. **Install.** About two minutes: the Hatch answers `OK`, fetches the time, downloads the firmware from your
   computer (TCP 8000: allow the flasher if the firewall asks) and restarts.
4. **Set it up.** The Hatch opens a Wi-Fi network called `hatch-xxxxxx`. Join it from a phone or the computer (no
   password), the set-up page opens (or go to `http://192.168.4.1`), pick your Wi-Fi and save. The page then finds
   the Hatch on your Wi-Fi by itself and gives you **Open its page**. More in [Your Hatch](your-hatch.md#set-up).

## What it has been run on

| Model | Stock firmware | Route | |
|---|---|---|---|
| Rest+ | 7.1.645, 7.1.649, 7.1.650 | WSUP | installs |
| Rest+ | 7.1.503 | state.rF | installs |
| Rest | 7.1.650 | WSUP | installs |
| either | 7.1.345 | | refused: update it in Hatch's app first |

Another version? [Report how it went](https://github.com/redi2001/hatch-rest-esphome/issues/new/choose).

Another Hatch model (a Restore, a Rest Mini)? This firmware is not for it, but the Find step still reads what it is
and installs nothing: put it in pairing mode, scan, pick it, and use **Report this model** on the page. That is how
the list of models that can be installed this way gets made.

## If it does not go

| You see | It means |
|---|---|
| `E01` on install | this version wants the other route (choose it under Advanced on the page); older than 7.1.503: update it in Hatch's app first |
| `OK`, then no download | the Hatch could not get the time, or could not reach your computer on TCP 8000: allow the flasher in the firewall |
| nothing at all | put it in pairing mode again and retry |
| still no download | block the Hatch from the internet except `time.hatchbaby.com` (TCP 80) for the install (the page shows its Wi-Fi address under Advanced), or on Windows use the PC's Mobile Hotspot ([`flasher/windows`](../flasher/windows/README.md); start the flasher with `flash-hatch.cmd 192.168.137.1`). A Hatch that reaches Hatch's cloud can ignore the request. Take the rule out afterwards |
| an empty Wi-Fi list | move the Hatch closer and scan again |

Flasher reference: [flasher/README.md](../flasher/README.md).
