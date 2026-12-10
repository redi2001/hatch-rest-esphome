# Bluetooth flasher

Puts ESPHome firmware on a stock Hatch Rest+ (HBRESTPLUS2) or Rest (HBREST2), 2nd gen, without opening it. Over
Bluetooth it gives the Hatch a Wi-Fi network and tells it to install an image served from this computer. Runs on
Windows, macOS and Linux.

Step by step: [Installing on a stock Hatch](../docs/install.md). The flasher's own page walks through the same
steps: Find your Hatch, Wi-Fi, Install, Set it up. Everything a first install does not need (the route by hand, a
block rule or the Windows hotspot route, another firmware file, restoring stock, a subnet check, the log) is under
**Advanced** on that page. This file is the reference.

## Before you start

- **Never put an image built from `esphome/hatch-rest.yaml` on a Rest+.** It is for the Rest only, and the
  Bluetooth route cannot check that an image fits the hardware. The release image (`hatch-rest.ota.bin`,
  `firmware` branch) runs on both models; `flash-hatch.cmd` only ever picks that one.
- Only the application-only `firmware.ota.bin`. A firmware slot holds 3 MB (0x300000 bytes); the flasher, like
  `scripts/scan_image.py`, refuses an image within 64 KB of that. Never `firmware.factory.bin`, a merged image or
  a full-flash backup.
- No full-flash backup on this route. The Hatch's bootloader drops a firmware that cannot start for the previous
  one; past that, recovery is the [serial port inside the unit](../docs/serial-flashing.md).
- During the install the Hatch must reach `time.hatchbaby.com` (plain HTTP) and this computer on the flasher's
  port. No block is needed as a rule (a Rest+ registered with Hatch's cloud installed with none); if a Hatch
  ignores the request, block it from the internet except the time server for the install, or use
  [the Windows hotspot route](windows/README.md). See [the install guide](../docs/install.md#if-it-does-not-go).
- The dashboard and its controls listen on `127.0.0.1` only and answer only to that name. The `--advertise`
  address is opened for the firmware URL alone, while an install runs.

## Stock versions

| Model | Stock version | Route | Result |
|---|---|---|---|
| Rest+ (`RIOT Plus`) | 7.1.645, 7.1.649, 7.1.650 | `WSUP` URL command | installs (hardware 8.0.2) |
| Rest+ (`RIOT Plus`) | 7.1.503 | BLE JSON `state.rF` | installs (hardware 8.0.1) |
| Rest (`RIOT`) | 7.1.650 | `WSUP` URL command | installs (hardware 7.0.2) |
| either | 7.1.345 | either | refused: update the Hatch once in Hatch's app, then install |

The dashboard picks the route for every row that installs (`UPDATE_PROTOCOLS` in `stock_protocol.py`). For
anything else it shows the reason and the route is chosen by hand.

## Files

| File | For |
|---|---|
| `server.py`, `dashboard.html` | the flasher and its page (`http://127.0.0.1:8000`) |
| `stock_protocol.py` | what a stock Hatch speaks over Bluetooth: framing, model and version, install routes; shared by the two below and above |
| `improv.py` | gives a freshly installed Hatch its Wi-Fi over Bluetooth (Improv); the flasher runs it after an install when started with `--wifi-secrets` |
| `stock_update.py` | reads a stock Hatch's model and version (`--dry-run`); can send the stock "requested firmware" request for a version of Hatch's own firmware (stock 7.1.345 accepts the request and does not act on it). It checks Hatch's server certificate; `--skip-certificate-check` turns that off, with a warning |
| `windows/` | [the Windows PC's Mobile Hotspot as the Hatch's network](windows/README.md), with a recording of what the Hatch asks for |
| `../flash-hatch.cmd [this PC's address]` | Windows: finds this PC's address (or takes it), sets up Python on first run, fetches the release image, starts the flasher and opens its page |

## Install

Python 3.12 or newer, a Bluetooth adapter with OS Bluetooth permission, and LAN access from the Hatch to this
computer. Bleak is the only dependency; ESPHome and Web Bluetooth are not needed. From the repository root:

```sh
python3 -m venv .venv-flasher
.venv-flasher/bin/pip install -r flasher/requirements.txt
```

## Prepare an image

Needed for an install, not for Wi-Fi set-up.

| Image | Where from |
|---|---|
| Release image, Rest+ and Rest | `hatch-rest.ota.bin` on the `firmware` branch. No Wi-Fi or keys inside; the Hatch is set up on its own page afterwards. Your own build: [Building and releasing](../docs/release.md). |
| Original Home Assistant firmware, Rest only | build `esphome/hatch-rest.yaml` ([esphome/README.md](../esphome/README.md)) and use its `firmware.ota.bin`. Give the unit a distinct name. Wi-Fi can stay out of the image (any placeholder name in `secrets.yaml`): `improv.py` sends it after the install. An image with your Wi-Fi and keys inside is private: do not share or commit it. |

## Run

1. Find this computer's LAN IPv4 address, reachable from the Hatch: not localhost, a VPN address or an isolated
   VLAN address. Allow inbound TCP 8000 from the Hatch.
2. Start the server. Without `--esphome`, load an image in the dashboard before flashing.

   ```sh
   .venv-flasher/bin/python flasher/server.py --advertise 192.0.2.20 --esphome /path/to/firmware.ota.bin
   ```

3. Open http://127.0.0.1:8000 on that computer and follow the steps. Nothing connects over Bluetooth at start-up.
4. The page shows the address and port the Hatch fetches from. If the computer's address changes, restart the
   server with the new one.
5. Stop the server with Ctrl-C.

The image is served on the LAN only through a temporary unguessable URL, after an explicit flash command, and
the `--advertise` address is listened on only for as long as that URL lives.
`server.py --help` lists every option.

### Subnet check (Advanced)

Enter the Hatch's IPv4 address (from your router) and a prefix length (default /24). On a different subnet the
page asks once more before an install. Picking another Hatch clears both.

## Give a stock Hatch Wi-Fi

Needs no image, and never flashes.

1. Put only the intended unit in pairing mode: hold the reset-arrows button about 3 seconds until the screen says
   `on`. Do not factory reset.
2. Press **Scan** and select the unit by Bluetooth name and address. On a Mac the address is a UUID, not the
   label's MAC; the page then shows only the end of the Wi-Fi address, from the Bluetooth name. Scan reads GATT
   services (Hatch may leave its WSUP service out of advertisements) and sends no update commands.
3. In the Wi-Fi step press **Find networks**, choose the network or type its name, enter the password, press
   **Send to the Hatch** and confirm. The stock Hatch stores the credentials.
4. The page then shows what the Hatch reports (joined, not connected and why). Check in the router that it has an
   address and can reach this computer.

- WGS goes over UART; credentials go as WSS then WSs over JSON. The tool does not clear registration, reset
  credentials, reboot or install certificates.
- Passwords are not kept in browser storage, server status or event logs. They travel over local HTTP to the
  server and over BLE to the Hatch, with no application-layer encryption.

## Probe and route

Selecting a scanned unit reads the standard BLE model, firmware and hardware characteristics and sends nothing
else (**Read again** repeats it). The page shows the result as one of: ready to install (with the route), too old
(update it in Hatch's app first), unknown version (the route to try: `state.rF` below 7.1.645, `WSUP` from it), or
not a Rest / Rest+. Flashing needs that reading for the selected target and a route; **Advanced > Route** overrides
the automatic one.
Model and version are read again on the flash connection, and a changed result needs reconfirmation.

- `state.rF` carries the image's ESP application descriptor version, `i:true` and the temporary URL, and has a
  separate BLE access gate.
- The probe selects a transport. It does not prove hardware compatibility, partition fit or network access.
- A BLE `OK` means the command was accepted, not that the download, flash or boot succeeded. On 7.1.503 the first
  attempt returned `OK` without downloading and a retry installed.
- Progress counts bytes written to the HTTP connection, not flash completion.
- A rejection (for example `E01`) stops observation, with no automatic fallback. `E01` can mean unsupported
  command, denied access or invalid parameters. To retry, select another route and confirm again.
- The flasher observes Bluetooth replies for 180 seconds. The temporary URL waits 300 seconds for the first
  fetch, stays while bytes are moving, allows 60 seconds for another fetch after an interrupted one, and is gone
  30 seconds after a complete download. Stock 7.1.503 has a 70-second start-up delay and a 10-second queue quiet
  period.
- No automatic retries, registration, reset or auth-key writes.

## Install on a fresh device

Steps: [Installing on a stock Hatch](../docs/install.md). Loading an image or configuring Wi-Fi never starts a
flash; **Install** does, after a confirmation naming the Hatch, the route and the file with its SHA-256. The page
follows the install from the server's `install` status (request sent, the Hatch's answer, the time fetch, the
download, the restart, the outcome) and shows what to do when it does not go. Listening on Bluetooth ends once the
download is complete (the Hatch restarts and leaves Bluetooth; leaving is given 10 seconds, as disconnecting from
a unit that has gone can hang on Windows), and the install counts as done 20 seconds after the last byte.

On the last step the page asks `GET /api/find?name=hatch-xxxxxx` every 3 seconds (loopback only, same Host rule as
the other pages, refused with a foreign `Origin` or `Sec-Fetch-Site`). The server looks the name up with the
system's resolver (`hatch-xxxxxx.local`, then `hatch-xxxxxx`, then `hatch-xxxxxx.lan`), asks each private IPv4
address it gets for `/api/state` under that name, and reports the Hatch once the answer has a firmware version, a
name ending in the same six digits and is not from its set-up network. One look at a time; none after it is found. Later
updates go through the firmware's own updater or ESPHome's network update, not this tool.

## After the install: Wi-Fi

The release image opens its own set-up network: [Your Hatch](../docs/your-hatch.md).

An image with Improv (the original Rest firmware) takes its Wi-Fi over Bluetooth:

```sh
.venv-flasher/bin/python flasher/improv.py AA:BB:CC:DD:EE:FF --secrets esphome/secrets.yaml
```

It reads `wifi_ssid` and `wifi_password` from that file (or asks), waits while you hold the Hatch's bottom button
to authorise, and reports when the Hatch has joined. With `--wifi-secrets <file>` the flasher does this itself
once the download has finished (not for the release image, which has no Improv: the flasher would wait four
minutes for it). The credentials are never logged.

## Load another image without restarting

1. Under **Advanced > Firmware file** choose a `firmware.ota.bin` and press **Load**. Selecting a file does not
   load it.
2. Review the loaded filename, bytes and SHA-256, the probe and the route.

- Loading validates the image and sends no device command. Refused within 64 KB of 3 MB, and during an
  operation.
- The image is held in memory only: load it again after a server restart.
- A pending selection, a failed upload, or a stale or missing SHA-256 confirmation blocks **Install**.

After updating the flasher's Python source, restart the server, then reload the page. Firmware actions are
blocked unless the backend advertises the current upload/hash safety contract.

## Tests

Offline: fake BLE endpoints and synthetic images, no device.

```sh
.venv-flasher/bin/python -m unittest discover -s flasher -p 'test_*.py'
node flasher/test_dashboard.cjs
```

## Restore stock

`--stock /path/to/archived-stock-application.bin` enables **Advanced > Restore stock**. It only works while
a WSUP-capable application is running, not after ESPHome has replaced it; it is not a bootloader recovery. Stock
binaries are not redistributed.
