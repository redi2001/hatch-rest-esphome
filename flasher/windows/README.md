# Windows: the PC as the Hatch's network

These scripts make a Windows PC's Mobile Hotspot the Hatch's network, so an install needs no router or firewall
rule. The install itself: [Installing on a stock Hatch](../../docs/install.md).

A stock Hatch that has never been set up in Hatch's app asks its network for one thing, once each time it joins:

| | |
|---|---|
| Request | `GET /time?mac=<its Bluetooth address>` to `time.hatchbaby.com`, plain HTTP |
| Answer | one line, the UTC time in ISO form (`2026-12-06T16:57:32.926Z`) |

| File | What it does |
|---|---|
| `hotspot-flash.ps1` | Modes `check`, `run`, `up`, `down`. `up` turns on the Mobile Hotspot on 2.4 GHz, opens the flasher's port to the hotspot only, optionally redirects or blocks names through the hosts file (the hotspot's DNS serves it), and records the hotspot's traffic with `pktmon`. `down` undoes all of it and writes the recording to `flasher\windows\captures`. A `pktmon` capture or filter of your own is left alone (this run then records nothing); only the script's own lines in the hosts file are added and removed. With `-HatchAddress` it has the running flasher give that Hatch the hotspot's name and passphrase. Needs administrator rights (one prompt). |
| `time_responder.py` | Answers the time request on the hotspot address. Use with `-Redirect time.hatchbaby.com,fw-redirector.hatchbaby.com`. `down` stops it (its PID is in `%LOCALAPPDATA%\HatchFlasher`). |
| `hotspot-task-setup.ps1` | Optional: registers an on-demand scheduled task that repeats one run of `hotspot-flash.ps1` elevated, without a prompt. See [The scheduled task](#the-scheduled-task). |

## Use

1. Start the flasher, unelevated, advertising the hotspot address:

   ```powershell
   flash-hatch.cmd 192.168.137.1
   ```

   or by hand: `.venv-flasher\Scripts\python.exe flasher\server.py --advertise 192.168.137.1 --esphome <image>`

2. Start the time answer, unelevated:

   ```powershell
   .venv-flasher\Scripts\python.exe flasher\windows\time_responder.py
   ```

3. Bring the hotspot up for ten minutes and give the Hatch its details over Bluetooth:

   ```powershell
   powershell -ExecutionPolicy Bypass -File flasher\windows\hotspot-flash.ps1 -Mode run -Minutes 10 -HatchAddress AA:BB:CC:DD:EE:FF -Redirect time.hatchbaby.com,fw-redirector.hatchbaby.com
   ```

4. Install from the flasher's page.

`-Ap direct` (the Wi-Fi Direct access point without internet sharing) comes up on 5 GHz on the adapter it was
tried on, which a Hatch cannot see.

## The scheduled task

Run once, elevated, with the settings the task should use:

```powershell
powershell -ExecutionPolicy Bypass -File flasher\windows\hotspot-task-setup.ps1 -Mode run -Minutes 10 -Redirect time.hatchbaby.com,fw-redirector.hatchbaby.com
schtasks /run /tn HatchHotspotFlash
```

| | |
|---|---|
| What the task runs | a copy of `hotspot-flash.ps1` in `%ProgramData%\HatchHotspotFlash`, with the settings saved beside it in `hotspot-params.json` |
| Who can change either | administrators only (the folder is owned by Administrators; Users can read). The task does what was approved when it was set up and nothing else |
| Changing the settings, or after updating the script | run `hotspot-task-setup.ps1` again, elevated |
| Logs and recordings of task runs | `%ProgramData%\HatchHotspotFlash\captures` |
| Removing it | `hotspot-flash.ps1 -Mode remove` (deletes the task, the copy and the settings) |

The state file that `down` reads to undo `up` is kept in the same folder for every elevated run.
