#!/usr/bin/env python3
"""Give a freshly flashed ESPHome Hatch its Wi-Fi over Bluetooth (Improv).

The firmware image carries no Wi-Fi credentials, so it can be shared. After an install the unit
advertises the Improv service; this sends it the network name and password from a local, never
committed secrets file (ESPHome's secrets.yaml: wifi_ssid / wifi_password) or from a prompt.

Firmware built with an Improv authorizer (the Rest's bottom CONNECT button) only accepts settings
for a minute after that button is held; this waits for it.

  python improv.py <bluetooth address> [--secrets ../esphome/secrets.yaml]
"""
import argparse
import asyncio
import getpass
from pathlib import Path
import re
import sys

SERVICE = "00467768-6228-2272-4663-277478268000"
STATE = "00467768-6228-2272-4663-277478268001"
ERROR = "00467768-6228-2272-4663-277478268002"
RPC_COMMAND = "00467768-6228-2272-4663-277478268003"
RPC_RESULT = "00467768-6228-2272-4663-277478268004"

STATE_AUTHORIZATION_REQUIRED, STATE_AUTHORIZED, STATE_PROVISIONING, STATE_PROVISIONED = 1, 2, 3, 4
STATE_NAMES = {1: "authorization required", 2: "authorized", 3: "provisioning", 4: "provisioned"}
ERRORS = {
    1: "the device could not read the request",
    2: "the device does not know this request",
    3: "the device could not join that Wi-Fi network (check the network name and password)",
    4: "the device was not authorized: hold the bottom CONNECT button, then try again",
}
CMD_WIFI_SETTINGS = 0x01

FIND_SECONDS = 240       # reboot after an install, plus the image copy, before Improv advertises
AUTHORIZE_SECONDS = 180  # time for someone to hold the button
PROVISION_SECONDS = 90   # ESPHome waits up to a minute for the network before reporting failure


class ImprovError(Exception):
    """Messages never contain the credentials."""


class NotOffered(ImprovError):
    """The unit never advertised Improv: it may already have Wi-Fi, or it did not boot the new image."""


def checksum(data):
    return sum(data) & 0xFF


def validate(ssid, password):
    for label, value, limit in (("network name", ssid, 32), ("password", password, 64)):
        if not isinstance(value, str) or "\0" in value:
            raise ImprovError(f"The {label} must be text without NUL characters")
        if len(value.encode("utf-8")) > limit:
            raise ImprovError(f"The {label} is longer than {limit} bytes")
    if not ssid:
        raise ImprovError("The network name is empty")


def wifi_settings_packet(ssid, password):
    validate(ssid, password)
    s, p = ssid.encode("utf-8"), password.encode("utf-8")
    data = bytes([len(s)]) + s + bytes([len(p)]) + p
    packet = bytes([CMD_WIFI_SETTINGS, len(data)]) + data
    return packet + bytes([checksum(packet)])


def parse_rpc_result(packet):
    """Return the strings of a complete RPC result, or None if more bytes are needed."""
    if len(packet) < 3 or len(packet) < packet[1] + 3:
        return None
    length = packet[1]
    body, check = packet[2:2 + length], packet[2 + length]
    if checksum(packet[:2 + length]) != check:
        raise ImprovError("Invalid result from the device")
    strings, i = [], 0
    while i < len(body):
        n = body[i]
        strings.append(bytes(body[i + 1:i + 1 + n]).decode("utf-8", "replace"))
        i += 1 + n
    return strings


def _yaml_scalar(raw):
    raw = raw.strip()
    if raw.startswith('"'):
        out, i = [], 1
        while i < len(raw):
            c = raw[i]
            if c == "\\" and i + 1 < len(raw):
                out.append({"n": "\n", "t": "\t", "0": "\0"}.get(raw[i + 1], raw[i + 1]))
                i += 2
                continue
            if c == '"':
                return "".join(out)
            out.append(c)
            i += 1
        raise ImprovError("Unterminated quoted value in the secrets file")
    if raw.startswith("'"):
        out, i = [], 1
        while i < len(raw):
            if raw[i] == "'":
                if raw[i + 1:i + 2] == "'":
                    out.append("'")
                    i += 2
                    continue
                return "".join(out)
            out.append(raw[i])
            i += 1
        raise ImprovError("Unterminated quoted value in the secrets file")
    return re.split(r"\s#", raw, maxsplit=1)[0].strip()


def read_secrets(path, ssid_key="wifi_ssid", password_key="wifi_password"):
    values = {}
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        m = re.match(r"^([A-Za-z0-9_]+)\s*:(.*)$", line)
        if m and m.group(1) in (ssid_key, password_key):
            values[m.group(1)] = _yaml_scalar(m.group(2))
    missing = [k for k in (ssid_key, password_key) if k not in values]
    if missing:
        raise ImprovError(f"The secrets file has no {' or '.join(missing)}")
    validate(values[ssid_key], values[password_key])
    return values[ssid_key], values[password_key]


async def find_improv_device(address, timeout=FIND_SECONDS):
    """Wait until the given Bluetooth address advertises the Improv service."""
    from bleak import BleakScanner
    want = address.upper()
    return await BleakScanner.find_device_by_filter(
        lambda d, ad: d.address.upper() == want and SERVICE in [u.lower() for u in (ad.service_uuids or [])],
        timeout=timeout)


async def provision(address, ssid, password, log=print, *, find_timeout=FIND_SECONDS,
                    authorize_timeout=AUTHORIZE_SECONDS, provision_timeout=PROVISION_SECONDS,
                    on_state=None):
    """Send Wi-Fi settings to the unit at `address`. Returns the URLs the device reports, if any."""
    from bleak import BleakClient
    packet = wifi_settings_packet(ssid, password)
    log(f"Waiting for {address} to offer Bluetooth Wi-Fi setup")
    device = await find_improv_device(address, find_timeout)
    if device is None:
        raise NotOffered(f"The unit did not offer Bluetooth Wi-Fi setup within {find_timeout} s "
                         "(it may already have Wi-Fi); nothing sent")
    loop = asyncio.get_running_loop()
    changed = asyncio.Event()
    seen = {"state": None, "error": 0}
    result = bytearray()
    result_done = asyncio.Event()

    def set_state(value):
        if value != seen["state"]:
            seen["state"] = value
            log(f"Device Wi-Fi setup state: {STATE_NAMES.get(value, value)}")
            if on_state:
                on_state(STATE_NAMES.get(value, str(value)))
        changed.set()

    def on_state_notify(_h, data):
        if data:
            loop.call_soon_threadsafe(set_state, data[0])

    def on_error_notify(_h, data):
        if data:
            def apply():
                seen["error"] = data[0]
                changed.set()
            loop.call_soon_threadsafe(apply)

    def on_result_notify(_h, data):
        def apply():
            result.extend(data)
            try:
                if parse_rpc_result(result) is not None:
                    result_done.set()
            except ImprovError:
                result_done.set()
        loop.call_soon_threadsafe(apply)

    async def wait_for(predicate, seconds, client):
        deadline = loop.time() + seconds
        while not predicate():
            if seen["error"]:
                raise ImprovError(ERRORS.get(seen["error"], f"the device reported error {seen['error']}"))
            remaining = deadline - loop.time()
            if remaining <= 0:
                return False
            changed.clear()
            try:
                await asyncio.wait_for(changed.wait(), min(2, remaining))
            except asyncio.TimeoutError:
                # Notifications can be missed; read the state as well.
                set_state(bytes(await client.read_gatt_char(STATE))[0])
        return True

    async with BleakClient(device, timeout=30) as client:
        if client.services.get_service(SERVICE) is None:
            raise ImprovError("The unit does not offer Bluetooth Wi-Fi setup; nothing sent")
        await client.start_notify(STATE, on_state_notify)
        await client.start_notify(ERROR, on_error_notify)
        await client.start_notify(RPC_RESULT, on_result_notify)
        set_state(bytes(await client.read_gatt_char(STATE))[0])
        if seen["state"] == STATE_PROVISIONED:
            log("The unit already has Wi-Fi; nothing sent")
            return []
        if seen["state"] == STATE_AUTHORIZATION_REQUIRED:
            log("Hold the bottom CONNECT button on the Hatch until it is authorized")
            if not await wait_for(lambda: seen["state"] != STATE_AUTHORIZATION_REQUIRED, authorize_timeout, client):
                raise ImprovError("Nobody authorized Wi-Fi setup with the CONNECT button in time; nothing sent")
        props = client.services.get_characteristic(RPC_COMMAND).properties
        mtu = getattr(client, "mtu_size", 23)
        chunk = max(20, mtu - 3)
        log("Sending the Wi-Fi settings")
        for i in range(0, len(packet), chunk):
            await client.write_gatt_char(RPC_COMMAND, packet[i:i + chunk], response="write" in props)
        if not await wait_for(lambda: seen["state"] == STATE_PROVISIONED, provision_timeout, client):
            raise ImprovError("The unit did not report joining Wi-Fi in time")
        try:
            await asyncio.wait_for(result_done.wait(), 5)
        except asyncio.TimeoutError:
            pass
        try:
            urls = parse_rpc_result(result) or []
        except ImprovError:
            urls = []
    log("The unit joined Wi-Fi" + (f": {', '.join(urls)}" if urls else ""))
    return urls


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("address", help="Bluetooth address of the flashed unit, e.g. AA:BB:CC:DD:EE:FF")
    parser.add_argument("--secrets", type=Path, help="ESPHome secrets.yaml holding wifi_ssid and wifi_password")
    args = parser.parse_args()
    try:
        if args.secrets:
            ssid, password = read_secrets(args.secrets)
        else:
            ssid = input("Wi-Fi network name: ")
            password = getpass.getpass("Wi-Fi password: ")
        print(f"Network: {ssid}")
        asyncio.run(provision(args.address, ssid, password))
    except ImprovError as exc:
        sys.exit(f"Wi-Fi setup failed: {exc}")


if __name__ == "__main__":
    main()
