#!/usr/bin/env python3
"""Ask a stock Hatch Rest or Rest+ (2nd gen) to update itself to a version of Hatch's own firmware.

  python stock_update.py <bluetooth address> [--version 7.1.650] [--yes] [--dry-run] [--watch 600]
                         [--skip-certificate-check]

This sends the stock "requested firmware" request (the one Hatch's cloud sends when its app updates a unit) naming a
version of Hatch's firmware and its address on Hatch's own server. The Hatch downloads that file from Hatch and checks
it itself. Nothing from this computer is installed and nothing of the Hatch's is changed otherwise.

The Hatch must already be on a Wi-Fi network with internet access (it fetches the file and the time itself).
Old stock firmware (seen: 7.1.345) refuses the install command the flasher uses; once on a current version it takes it.
"""
import argparse, asyncio, json, sys, urllib.error, urllib.request

from stock_protocol import (JsonReplies, NOTIFY, SERVICE, UART_NOTIFY, UART_WRITE, WRITE, json_packets,
                            read_device_info, requested_firmware)

HOST = "https://firmware.hatchbaby.com/prod"
PRODUCTS = {"RIOT": "riot", "RIOT Plus": "riotPlus"}   # the model the unit reports -> the folder on Hatch's server


def firmware_url(model, version):
    product = PRODUCTS.get(model)
    if product is None:
        raise ValueError(f"Unknown model {model!r}: this is for the Rest and Rest+ (2nd gen) only")
    parts = version.split(".")
    if len(parts) != 3 or not all(p.isdigit() for p in parts):
        raise ValueError("The version looks like 7.1.650")
    return f"{HOST}/{product}/{product}_DFU_{'_'.join(parts)}.bin"


def newer(a, b):
    return [int(x) for x in a.split(".")] > [int(x) for x in b.split(".")]


def published(url, verify=True):
    """(size, note) of the file on Hatch's server; size None if it is not there or could not be asked.

    verify=False asks without checking the server's certificate. That is never done unasked: the caller says so.
    """
    import ssl
    request = urllib.request.Request(url, method="HEAD")
    context = None if verify else ssl._create_unverified_context()
    try:
        with urllib.request.urlopen(request, timeout=20, context=context) as r:
            return int(r.headers.get("Content-Length") or 0), "" if verify else "CERTIFICATE NOT CHECKED"
    except urllib.error.HTTPError as exc:
        return None, f"Hatch's server answered {exc.code}"
    except ssl.SSLError as exc:
        reason = getattr(exc, "reason", None) or exc
    except urllib.error.URLError as exc:
        if not isinstance(exc.reason, ssl.SSLError):
            return None, f"could not reach Hatch's server: {exc.reason}"
        reason = getattr(exc.reason, "reason", None) or exc.reason
    # Hatch's server does not send its intermediate certificate; some computers then cannot check it.
    return None, (f"secure connection failed: {reason}. If this computer cannot check Hatch's certificate, "
                  "--skip-certificate-check asks without checking it")


async def status(args):
    """Read-only: ask the Hatch for its current state and versions and print what it says."""
    from bleak import BleakClient
    async with BleakClient(args.address, timeout=30) as client:
        info = await read_device_info(client, args.address)
        print(f"Device: {info.get('model')}, hardware {info.get('hardware')}, firmware {info.get('firmware')}")
        replies = JsonReplies()

        def on_json(_handle, data):
            try:
                reply = replies.feed(data)
            except ValueError:
                return
            if reply is not None and "wifiStatus" not in reply:
                print("  state:", json.dumps(reply, separators=(",", ":"))[:1500])

        def on_text(_handle, data):
            print("  says:", bytes(data).decode("utf-8", "replace").strip()[:300])

        await client.start_notify(NOTIFY, on_json)
        await client.start_notify(UART_NOTIFY, on_text)
        for command in ("GCS", "GVV"):   # stock read commands: current state, versions
            print(f"asking {command}")
            await client.write_gatt_char(UART_WRITE, command.encode("utf-8"), response=True)
            await asyncio.sleep(args.watch if command == "GVV" else 6)


async def run(args):
    if args.status:
        return await status(args)
    from bleak import BleakClient
    async with BleakClient(args.address, timeout=30) as client:
        if client.services.get_service(SERVICE) is None:
            raise SystemExit("This device does not offer the stock control service: nothing sent")
        info = await read_device_info(client, args.address)
        model, have = info.get("model"), info.get("firmware")
        print(f"Device: {model}, hardware {info.get('hardware')}, firmware {have}")
        url = firmware_url(model, args.version)
        request = requested_firmware(args.version, url)
        if args.skip_certificate_check:
            print("WARNING: --skip-certificate-check: this computer is NOT checking that the answer comes from Hatch's "
                  "server. It only asks whether the file exists; the Hatch fetches and checks the file itself.",
                  file=sys.stderr)
        size, note = published(url, verify=not args.skip_certificate_check)
        print(f"Hatch's file: {url} ({note if size is None else str(size) + ' bytes' + (', ' + note if note else '')})")
        print("Request:", json.dumps(request, separators=(",", ":")))
        if size is None:
            raise SystemExit("Hatch's file could not be confirmed: nothing sent")
        if have and all(p.isdigit() for p in have.split(".")) and not newer(args.version, have):
            raise SystemExit(f"The Hatch already runs {have}: nothing sent")
        if args.dry_run:
            print("Dry run: nothing sent")
            return
        if not args.yes and input(f"Ask this Hatch to update itself from {have} to {args.version}? Type YES: ") != "YES":
            raise SystemExit("Nothing sent")
        replies = JsonReplies()

        def notify(_handle, data):
            try:
                reply = replies.feed(data)
            except ValueError:
                print("  (a reply that could not be decoded)")
                return
            if reply is not None:
                print(" ", json.dumps(reply, separators=(",", ":")))

        await client.start_notify(NOTIFY, notify)
        for packet in json_packets(request, getattr(client, "mtu_size", 23)):
            await client.write_gatt_char(WRITE, packet, response=True)
        print(f"Sent. Watching for {args.watch} s (the Hatch restarts when it has installed; the link then drops).")
        try:
            for _ in range(args.watch):
                await asyncio.sleep(1)
                if not client.is_connected:
                    print("The Bluetooth link dropped (expected at a restart).")
                    break
        except Exception as exc:   # a restart mid-wait
            print("Link ended:", exc.__class__.__name__)
    print("Probe the Hatch again in a minute or two to read its version.")


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("address")
    p.add_argument("--version", default="7.1.650", help="the Hatch firmware version to ask for (default: 7.1.650)")
    p.add_argument("--yes", action="store_true", help="do not ask before sending")
    p.add_argument("--dry-run", action="store_true", help="show what would be sent and stop")
    p.add_argument("--skip-certificate-check", action="store_true",
                   help="ask Hatch's server whether the file exists without checking its certificate")
    p.add_argument("--status", action="store_true", help="only ask the Hatch for its current state and versions (read-only)")
    p.add_argument("--watch", type=int, default=None, help="seconds to watch replies (default 600 after a request, 8 for --status)")
    args = p.parse_args(argv)
    if args.watch is None:
        args.watch = 8 if args.status else 600
    asyncio.run(run(args))


if __name__ == "__main__":
    main()
