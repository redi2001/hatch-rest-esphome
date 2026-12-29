# Building and releasing the firmware

[`esphome/hatch-release.yaml`](../esphome/hatch-release.yaml) builds one image for every Rest+ and Rest (2nd gen).
It reads three pins at start-up to tell which board it is on; on a Rest it leaves the battery, charging and
power-button code alone and drives the Rest's status lights. The image holds no Wi-Fi name, password or key: each
Hatch is set up on its own page, and Home Assistant gives it a key when it is added there.

## Build

To build with Bluetooth speaker mode, use `compile hatch-release-bluetooth.yaml`
in the command below and scan `.esphome/build/hatch-bt/build/firmware.ota.bin`.
It includes the shared release configuration. The command as printed builds without speaker mode.

Both builds use Git and CMake 3.19 or newer. Use a checkout path without spaces.
Release builds use ESPHome 2026.10.0 and sendspin-cpp 0.9.3. Configurations with the Rest+
power controller specify ESP-IDF 5.5.6 because ESP-IDF 6 removed the ADC calibration API it uses.

The `hatch_stream` component patches build-local copies of the Wi-Fi and audio sources.
CI also builds the example with the latest ESPHome. With sendspin-cpp 0.10.0, the library
handles underruns and partially late packets, so the audio patch only adjusts the initial
buffer fill for mono FLAC. An unrecognized Sendspin version or a patch mismatch stops the build.

A `secrets.yaml` must exist next to the configs (copy `secrets.yaml.example`; any values: none end up in the image).

```sh
cd esphome
esphome -s release_version <YYYY.MM.DD> \
        -s update_source https://raw.githubusercontent.com/<you>/<repo>/firmware/manifest.json \
        -s update_source_early https://raw.githubusercontent.com/<you>/<repo>/firmware/manifest-early.json \
        -s update_public_key "$(python ../scripts/sign_manifest.py --public-hex update-key.pub.pem update-key-spare.pub.pem)" \
        compile hatch-release.yaml
python ../scripts/scan_image.py .esphome/build/hatch/build/firmware.ota.bin
```

| Substitution | |
|---|---|
| `release_version` | the name the Hatch reports and compares. Use dates: automatic updates install only a newer name. Dotted numbers compare as numbers (`2026.12.7` = `2026.12.07`); a suffix after `-` is a pre-release, older than the same numbers without it (`2026.12.08-rc1` < `2026.12.08`), and pre-releases compare by the suffix, numbers as numbers (`-rc9` < `-rc10`) |
| `update_source`, `update_source_early` | the stable and early manifests; `https://` only |
| `update_public_key` | the public keys whose signatures the build accepts: the key in use and the spare, comma-separated ([Signed updates](#signed-updates)). `esphome/update-key.pub.pem` and `update-key-spare.pub.pem` are this project's; for your own builds make your own pair |
| `update_unsigned` | `true` builds an image with no key, which installs updates unchecked and says so on its page ("Updates are not signature-checked"). Without a key and without this, the build is refused |
| `auto_update_hour` | the hour of the night for Automatic Updates (2) |
| `crash_at_start`, `fallback_never_good` | builds that fail on purpose, to try the safety nets on a spare unit |

`scan_image.py` fails if any value from `secrets.yaml` is in the image, or the image comes within 64 KB of 3 MB
(a firmware slot on these units); the flasher refuses the same sizes. Install `firmware.ota.bin`. **Never
`firmware.factory.bin`:** it would overwrite the bootloader.

## Install

| Unit | How |
|---|---|
| Stock | over Bluetooth: [Installing on a stock Hatch](install.md), [flasher](../flasher/README.md) |
| On this firmware | its own update ([below](#publish-an-update)), or ESPHome's network update (port 3232) with its [update password](#the-update-password) |

## Publish an update

Hatches read a signed manifest in ESPHome's update format and the image it names, from the `firmware` branch:

| File | What | Read by |
|---|---|---|
| `manifest-early.json` | the early channel's signed manifest | Hatches with **Early Updates** on |
| `manifest.json` | the stable channel's signed manifest | all others |
| `hatch-rest-<version>.ota.bin` | the image of one version, named by the manifests | a Hatch installing that version |
| `hatch-rest.ota.bin` | the stable image under a fixed name; no manifest names it | older copies of the installer (today's reads `manifest.json` and fetches the image it names) |

Each image's file name holds its version, so a manifest only ever points at the bytes it was signed for, even while
a server still hands out an older copy of one of the files.

A release also carries the installer's two downloads, which the [install guide](install.md) links as
`releases/latest/download/...`: `hatch-installer-windows.zip` (the installer, the firmware and python.org's
embeddable Python with the Bluetooth library inside) and `hatch-installer.tar.gz` (Mac and Linux). The
`Installer downloads` workflow builds them with `scripts/build_installer.py` when a release is published, starts
each on Windows, a Mac and Linux, and attaches them; it waits until the published manifest names the release's
version, so the firmware inside is that release's. Run by hand with a tag, it attaches them to that release. By
hand on any computer: `python scripts/build_installer.py --out dist [--image <file>]`.

The installer and SD card checks use an Intel Mac first by default. If GitHub cancels the Mac job
while the workflow is still active, the same steps run once on the other Mac architecture. A failed
test still blocks attachment. Cancelling the workflow stops the retry.

In a checkout of the `firmware` branch, with the private key at hand:

1. **Early:** `python scripts/sign_manifest.py --image <firmware.ota.bin> --version <YYYY.MM.DD> --channel early
   --summary "What is new" --key <private.pem> --out <firmware checkout>`. It copies the image to
   `hatch-rest-<version>.ota.bin` and writes `manifest-early.json`. Commit, push.
2. Let it run a day on a Hatch with Early Updates on.
3. **Stable:** the same command with `--channel stable`. It writes `manifest.json` (naming the same image) and
   `hatch-rest.ota.bin`. Commit, push.
4. The tool lists versioned images no manifest names any more. Remove them a day later, commit, push.

Rules:

- Sign each channel with its own `--channel`. Never copy one channel's manifest to the other: Hatches refuse it
  ("This update is signed for the other channel").
- Publish early first, then stable, every time: a Hatch with Early Updates on reads only the early manifest.
- A version is published once: the tool refuses other bytes under a version's file name.
- `--also-fixed-name` with `--channel early` also writes `hatch-rest-early.ota.bin`; `--release-url` adds a link.

Check a manifest: `python scripts/sign_manifest.py --verify manifest.json --public-key esphome/update-key.pub.pem
--image hatch-rest-<version>.ota.bin`. It prints the channel it is signed for and warns when that does not match its
file name. `--newer-than <version>` fails unless a Hatch on that version would install it by itself.

### How a Hatch updates

- It looks at its update address soon after every start, every 12 hours, and when asked. Nothing in the manifest
  is believed before its signature is checked; a refusal shows as no update, with the reason. No answer, or
  something that is not a manifest, shows as "couldn't check".
- It installs when someone taps Update (the page: Settings, Firmware; Home Assistant: the **Firmware** entity), or
  by itself at 2:00 if **Automatic Updates** is on.
- Nothing installs while the running version is on trial ("This version is still being checked"). Nothing older
  installs by itself, and the same version is not installed again. Going back is a person's choice: the page shows
  **Install this older version** to a page signed in with a password; Home Assistant: `hatch_request` with
  `{"op":"update_install","older":true}`.
- At the built-in addresses the manifest must be signed for that channel. **Update Address** sets another address
  per Hatch (`https://` only); there either channel's manifest is taken.

### The update password

Each Hatch makes its own password for ESPHome's network update (port 3232). Whoever holds it can install any
firmware on that Hatch, so only Home Assistant is told it: action `hatch_request` with `{"op":"about"}`, field
`update_password` in the reply's `body`. The page never shows it.

## Signed updates

A build with `update_public_key` installs only what the holder of a matching private key signed, wherever the files
are hosted.

- The manifest carries the proof: `signed` (base64 of a short text naming the version, the image's file, MD5,
  SHA-256, size and channel) and `signature` (base64 of 64 bytes, r then s: ECDSA P-256 over the SHA-256 of that
  text).
- Before an install the Hatch fetches the manifest again, checks the signature against its built-in keys, and goes
  on only if the signed version is the one offered. The image comes in on a task of its own: sound, buttons and the
  page carry on.
- It writes the image to the spare slot and starts from it only if all of it arrived with the signed SHA-256.
  Otherwise it stays where it is ("The download did not match; try again later"); an install it began by itself at
  night is tried again ten minutes later, up to three times.
- Nothing switches the check off.

| Refusal | Means |
|---|---|
| This update is not signed by this firmware's publisher | no statement, or one this firmware's keys did not sign |
| This update is signed for the other channel | the publisher's manifest for the other channel |
| The update changed: check again | the manifest names another version than the one offered |
| The download did not match; try again later | the image that came is not the one the manifest names (size or SHA-256) |
| The update could not be fetched | no answer, or the download stopped |

`sign_manifest.py` refuses:

- an image that does not hold the public half of the signing key (the Hatches on it could not take the next
  update); `--any-image` signs it anyway;
- a `--version` other than the image's `release_version`;
- a test build (`crash_at_start`, `fallback_never_good`) with a key from `esphome/update-key*.pub.pem`.

### Keys

- Make a pair: `openssl ecparam -name prime256v1 -genkey -noout -out private.pem`, then
  `openssl ec -in private.pem -pubout -out update-key.pub.pem`.
- Make a second pair the same way as the spare: its public half is `esphome/update-key-spare.pub.pem`, its private
  half kept offline, apart from the first. Builds hold both public halves and install what either signed.
- Keep private keys out of every repository, and backed up. Without one, no further update reaches Hatches through
  their own updater; each can still be updated with ESPHome and its update password.
- If the key in use is lost or leaked: sign with the spare a build that holds the spare and a new key, but not the
  old one, and publish it. Then make the next spare.

## Moving the update address

Every Hatch has its update addresses built in. To move them (another repository or host):

1. Build with `update_source` and `update_source_early` set to the new addresses; publish that build at the old
   address, early then stable.
2. Wait until every Hatch has installed it.
3. Only then switch the old address off.

A Hatch that missed step 2: put the new manifest's address into its **Update Address** and update it.

## When a build is bad

| Problem | What catches it |
|---|---|
| Restarts within its first minute | Hatch's own bootloader goes back to the previous firmware |
| Keeps restarting later, or runs 10 minutes without its network | `hatch_fallback` boots the previous firmware and remembers the bad one, so automatic update skips it |
| The proven firmware fails 10 starts in a row | ESPHome safe mode: Wi-Fi and the update port only |

- A new firmware is proven after 3 minutes running with its network up. More than 5 unproven starts and it is left.
- In travel mode (Wi-Fi off on purpose) a firmware on trial waits: it is neither proven nor given up on, and the
  trial goes on when travel mode ends. One that keeps falling over is still left after 5 starts.
- In safe mode the update password is the config's placeholder, not the unit's own: anyone on the same network can
  update a Hatch in safe mode.

## Starting over

Erases everything saved, Wi-Fi included; set-up begins again.

| Model | How |
|---|---|
| Rest+ | hold power and the two-arrows button about 6 seconds (the clock shows `rSt` after five; hold a second more) |
| Rest | hold the two-arrows button 10 seconds |
| Either | the page's Settings, Start over, or the `start_over` action |
