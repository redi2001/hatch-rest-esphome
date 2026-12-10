# Hatch firmware fetcher

Finds and downloads the firmware image Hatch's cloud serves for the devices on **your own account**. This is how
`firmware/riot_e831cd79dc02_riot_DFU_7_1_644.bin` was obtained.

- Nothing here talks to a device or flashes anything; it fetches a file over HTTPS.
- The token is account-scoped: treat `~/.cache/hatch/token.json` like a password.
- Downloaded images are vendor property and git-ignored (`firmware/`, `*.bin`).
- Hatch can change the API at any time.

| File | For |
|---|---|
| `hatch_auth.py` | log in, get and cache an API token |
| `hatch_firmware.py` | list devices, call the firmware version check, download the image it returns |
| `hatch_api.py` | shared client (endpoints, auth header, request shapes) |

## Usage

Needs Python 3.10+ and `requests` (in the repo's `requirements.txt`). Run from the repo root, without
`python -I`: the scripts import `hatch_api` from their own directory.

```sh
# 1. Authenticate (token cached at ~/.cache/hatch/token.json)
export HATCH_EMAIL=you@example.com
export HATCH_PASSWORD='your-password'
.venv/bin/python fetcher/hatch_auth.py

# 2. See what's on the account
.venv/bin/python fetcher/hatch_firmware.py --list

# 3. Check and download firmware for every device, into firmware/
.venv/bin/python fetcher/hatch_firmware.py --insecure
```

The download link is short-lived: download promptly.

| Option | Does |
|---|---|
| `--insecure` | skips TLS verification for the download (`firmware.hatchbaby.com`'s certificate is expired) |
| `--mac AA:BB:CC:DD:EE:FF` | one device |
| `--product riot` | force the product type |
| `--check-only` | show the JSON, don't download |
| `--current-fw 1.2.3`, `--current-hw` | ask whether anything newer than that version exists; left empty (the default), the server reports the latest image |
| `--out ./fw` | another download directory |

## Environment variables

| Var | Meaning | Default |
|---|---|---|
| `HATCH_EMAIL`, `HATCH_PASSWORD` | credentials for `hatch_auth.py` | prompt |
| `HATCH_TOKEN` | pre-obtained token for `hatch_firmware.py` | cached token |
| `HATCH_BASE_URL` | API base | `https://data.hatchbaby.com/` |
| `HATCH_TOKEN_CACHE` | token cache path | `~/.cache/hatch/token.json` |
| `HATCH_USER_AGENT` | User-Agent header | `hatch_rest_api` |

## API

From the Hatch Sleep Android app (`com.hatchbaby.rest` 6.40.1), cross-checked against
<https://github.com/dahlb/hatch_rest_api>.

| Purpose | Request |
|---|---|
| Login | `POST https://data.hatchbaby.com/public/v1/login` `{email,password}` → `{token}` |
| Auth | header `X-HatchBaby-Auth: <token>` |
| List devices | `GET /service/app/iotDevice/v2/fetch?iotProducts=restMini,restPlus,riot,...` |
| Firmware check | `GET /service/app/firmwareVersion/v1/check?os=Android&product=<p>&macAddress=<mac>&currentAppVersion=&currentFirmwareVersion=&currentHardwareVersion=&mrb=false` |

- The check's response maps to the app's `FirmwareVersionApi(url, <bool>, <bool>, version)`; `url` is the download
  link. The app flashes it over BLE with Nordic DFU.
- On an unexpected response shape `hatch_firmware.py` prints the raw JSON, and `_find_url()` scans the whole
  response for a firmware-looking URL.
- `mrb` is a boolean the app passes (`DeviceService.checkFirmwareVersion`); its meaning isn't documented. It
  defaults to `false`.
