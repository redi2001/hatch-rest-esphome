"""What a stock Hatch speaks over Bluetooth: framing, device identity, install routes and requests.

Shared by the flasher (server.py) and stock_update.py. Nothing here opens a connection by itself.
"""
import json
import struct

SERVICE = "02340000-5efd-47eb-9c1a-de53f7a2b232"
UART_WRITE = "02340001-5efd-47eb-9c1a-de53f7a2b232"
UART_NOTIFY = "02340002-5efd-47eb-9c1a-de53f7a2b232"
WRITE = "02340003-5efd-47eb-9c1a-de53f7a2b232"
NOTIFY = "02340004-5efd-47eb-9c1a-de53f7a2b232"

# A firmware slot on these units holds 0x300000 bytes whatever a build believes. Like scripts/scan_image.py, an
# image within 64 KB of that is refused too.
SLOT_BYTES = 0x300000
MAX_IMAGE_BYTES = SLOT_BYTES - 0x10000

# The install route per model and stock version, each from a completed install. The model is what the unit reports
# over Bluetooth: "RIOT Plus" is a Rest+, "RIOT" a Rest. Anything else is a manual choice.
UPDATE_PROTOCOLS = {
    "RIOT Plus": {"7.1.503": "state_rf", "7.1.645": "wsup", "7.1.649": "wsup", "7.1.650": "wsup"},
    "RIOT": {"7.1.650": "wsup", "7.1.651": "wsup"},
}
# The first stock version an install has completed on.
OLDEST_INSTALLABLE = (7, 1, 503)


def version_tuple(text):
    parts = text.split(".")
    return tuple(int(p) for p in parts) if parts and all(p.isdigit() for p in parts) else None


def install_route(model, firmware):
    """(route, reason): route is "wsup", "state_rf" or None; the reason says why there is no automatic route."""
    versions = UPDATE_PROTOCOLS.get(model)
    if versions is None:
        return None, f"Unknown model {model or 'unknown'}: not a Rest or Rest+ (2nd gen). Choose a route by hand."
    route = versions.get(firmware)
    if route:
        return route, None
    version = version_tuple(firmware)
    if version is not None and version < OLDEST_INSTALLABLE:
        return None, (f"Stock {firmware} is older than 7.1.503 and has refused every install request: "
                      "update the Hatch once in Hatch's app first.")
    return None, f"No install has been run on this model with stock {firmware or 'unknown'}: choose a route by hand."


def verdict(model, firmware):
    """What to do with this Hatch: (verdict, route).

    "ready": an install has completed on this model and version; route is the one that did it.
    "too_old": older than 7.1.503; update it once in Hatch's app. route is None.
    "untested": a Rest or Rest+ on a version no install has been run on; route is the one to try.
    "unknown_model": not a Rest or Rest+ (2nd gen). route is None.
    """
    route, _ = install_route(model, firmware)
    if route:
        return "ready", route
    if model not in UPDATE_PROTOCOLS:
        return "unknown_model", None
    version = version_tuple(firmware)
    if version is not None and version < OLDEST_INSTALLABLE:
        return "too_old", None
    # WSUP arrived after 7.1.503 (seen from 7.1.645 on); a version name that is not numbers is newer stock.
    return "untested", ("state_rf" if version is not None and version < (7, 1, 645) else "wsup")


def describe(model, firmware):
    """The fields the flasher adds to a reading of model and firmware."""
    route, reason = install_route(model, firmware)
    state, suggested = verdict(model, firmware)
    return dict(protocol=route or "unsupported", supported=route is not None, reason=reason,
                verdict=state, suggested=suggested)


async def read_device_info(client, address):
    fields = {"model": "2a24", "firmware": "2a26", "hardware": "2a27"}
    info = {"address": address}
    for name, short in fields.items():
        value = await client.read_gatt_char(f"0000{short}-0000-1000-8000-00805f9b34fb")
        info[name] = bytes(value).rstrip(b"\0").decode("utf-8")
    info.update(describe(info["model"], info["firmware"]))
    return info


def json_packets(command, mtu_size=23):
    """Stock-compatible little-endian framing, bounded by negotiated ATT MTU."""
    capacity = min(80, mtu_size - 3) - 4
    if capacity < 1:
        raise ValueError("BLE MTU is too small")
    raw = json.dumps(command if isinstance(command, dict) else {"command": command},
                     ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    return [struct.pack("<I", index | (0x80000000 if offset + capacity >= len(raw) else 0))
            + raw[offset:offset + capacity]
            for index, offset in enumerate(range(0, len(raw), capacity))]


def requested_firmware(version, url):
    """The stock "requested firmware" (state.rF) request: a version name and where to fetch it."""
    if not version or len(version.encode()) > 12 or len(url.encode()) > 256:
        raise ValueError("Version or URL exceeds stock state.rF limits")
    return {"state": {"rF": {"v": version, "i": True, "u": url}}}


class JsonReplies:
    """Reassemble stock little-endian JSON notifications; never retain raw replies."""
    def __init__(self):
        self.buffer = bytearray()
        self.index = 0

    def feed(self, data):
        if len(data) <= 4:
            raise ValueError("Invalid BLE JSON framing")
        header = struct.unpack("<I", bytes(data[:4]))[0]
        index, final = header & 0x7fffffff, bool(header & 0x80000000)
        if index == 0:
            self.buffer.clear()
            self.index = 0
        if index != self.index:
            # Continuation of a reply that began before we subscribed, or whose start was cut off by a
            # one-packet command reply (index 0): drop it and resync on the next index 0. A stock Rest
            # streams multi-packet wifiStatus updates every few seconds, so reporting these as INVALID
            # made the next command look rejected.
            self.buffer.clear()
            self.index = 0
            return None
        self.buffer.extend(data[4:])
        self.index += 1
        if len(self.buffer) > 65536:
            self.buffer.clear()
            self.index = 0
            raise ValueError("BLE JSON reply too large")
        if not final:
            return None
        raw = bytes(self.buffer).rstrip(b"\0")
        self.buffer.clear()
        self.index = 0
        try:
            reply = json.loads(raw.decode("utf-8"))
        except (ValueError, UnicodeError):
            raise ValueError("Invalid BLE JSON reply") from None
        if not isinstance(reply, dict):
            raise ValueError("Invalid BLE JSON reply")
        return reply
