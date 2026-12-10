"""update: platform: hatch_update. The Firmware entity of a Hatch, and its whole updater (see __init__.py).

  update:
  - platform: hatch_update
    id: firmware_update
    name: Firmware
    update_interval: 12h        # how often the Hatch looks by itself (it also looks soon after every start)
    public_key: "04..."         # 130 hex digits (scripts/sign_manifest.py --public-hex)
    # unsigned: true            # instead of a key: a build of one's own that checks no signature

Where it looks is given at run time (set_source_url); only https:// addresses are asked.

public_key takes one key, or two (the one in use and a spare whose private half is kept offline): a list, or one
text with a comma between them, which is what a substitution can carry. An update signed with either is installed.
A build with no key must say so with `unsigned: true`: it then checks no signature and says so ("Updates are not
signature-checked"); an empty key without it is refused, so that no image is built unchecked by an oversight.

fallback_id (hatch_fallback, found by itself) is asked whether the running firmware has proven itself, and is told
which firmware an install is about to start. ota_id (ota: platform: http_request, found by itself) is ESPHome's own
install, which only a build without a key uses.
"""
import esphome.codegen as cg
from esphome.components import ota, update
from esphome.components.http_request import CONF_HTTP_REQUEST_ID, HttpRequestComponent
from esphome.components.http_request.ota import OtaHttpRequestComponent
import esphome.config_validation as cv
from esphome.const import CONF_UPDATE_INTERVAL
from esphome.core import HexInt

DEPENDENCIES = ["ota.http_request", "hatch_fallback"]

CONF_OTA_ID = "ota_id"
CONF_UNSIGNED = "unsigned"
CONF_PUBLIC_KEY = "public_key"
CONF_KEY_DATA_ID = "key_data_id"
CONF_SPARE_KEY_DATA_ID = "spare_key_data_id"
CONF_FALLBACK_ID = "fallback_id"
MAX_KEYS = 2

hatch_update_ns = cg.esphome_ns.namespace("hatch_update")
HatchUpdate = hatch_update_ns.class_("HatchUpdate", update.UpdateEntity, cg.Component)
HatchFallback = cg.esphome_ns.namespace("hatch_fallback").class_("HatchFallback", cg.Component)

# The curve the key is on (P-256): y^2 = x^3 - 3x + b mod p.
_P = 0xFFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFF
_B = 0x5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B


def public_key(value):
    """"" (no check), or an uncompressed P-256 point as 130 hex digits. Returns its 65 bytes (b"" for none)."""
    value = cv.string_strict(value).strip().lower().replace(":", "")
    if not value:
        return b""
    if len(value) != 130 or any(c not in "0123456789abcdef" for c in value) or not value.startswith("04"):
        raise cv.Invalid("public_key is 130 hex digits beginning with 04 (scripts/sign_manifest.py --public-hex)")
    x, y = int(value[2:66], 16), int(value[66:], 16)
    if x >= _P or y >= _P or (y * y - (x * x * x - 3 * x + _B)) % _P != 0:
        raise cv.Invalid("public_key is not a point on the P-256 curve")
    return bytes.fromhex(value)


def public_keys(value):
    """No key, one or two: a list, or one text with commas (or spaces) between. Returns a tuple of 65-byte keys."""
    if isinstance(value, (list, tuple)):
        parts = [cv.string_strict(v) for v in value]
    else:
        parts = cv.string_strict(value).replace(",", " ").split()
    keys = []
    for part in parts:
        key = public_key(part)
        if key and key not in keys:
            keys.append(key)
    if len(keys) > MAX_KEYS:
        raise cv.Invalid(f"public_key takes at most {MAX_KEYS} keys: the one in use and a spare")
    return tuple(keys)


def _key_or_unsigned(config):
    """A build checks signatures, or says in so many words that it does not."""
    if config[CONF_PUBLIC_KEY] and config[CONF_UNSIGNED]:
        raise cv.Invalid("unsigned: true is for a build without a public_key: give one or the other")
    if not config[CONF_PUBLIC_KEY] and not config[CONF_UNSIGNED]:
        raise cv.Invalid(
            "public_key is empty: this build would install updates without checking who made them. Give the "
            "publisher's key (update_public_key), or say unsigned: true (update_unsigned: \"true\") for a build of "
            "your own")
    return config


CONFIG_SCHEMA = cv.All(
    update.update_schema(HatchUpdate)
    .extend({
        cv.GenerateID(CONF_HTTP_REQUEST_ID): cv.use_id(HttpRequestComponent),
        cv.GenerateID(CONF_OTA_ID): cv.use_id(OtaHttpRequestComponent),
        cv.Optional(CONF_UPDATE_INTERVAL, default="12h"): cv.All(
            cv.positive_time_period_milliseconds, cv.Range(min=cv.TimePeriod(minutes=10), max=cv.TimePeriod(days=30))),
        cv.Optional(CONF_PUBLIC_KEY, default=""): public_keys,
        cv.Optional(CONF_UNSIGNED, default=False): cv.boolean,
        cv.GenerateID(CONF_KEY_DATA_ID): cv.declare_id(cg.uint8),
        cv.GenerateID(CONF_SPARE_KEY_DATA_ID): cv.declare_id(cg.uint8),
        cv.GenerateID(CONF_FALLBACK_ID): cv.use_id(HatchFallback),
    })
    .extend(cv.COMPONENT_SCHEMA),
    _key_or_unsigned,
)


async def to_code(config):
    var = await update.new_update(config)
    await cg.register_component(var, config)
    cg.add(var.set_request_parent(await cg.get_variable(config[CONF_HTTP_REQUEST_ID])))
    cg.add(var.set_ota_parent(await cg.get_variable(config[CONF_OTA_ID])))
    cg.add(var.set_interval_ms(config[CONF_UPDATE_INTERVAL]))
    cg.add(var.set_fallback(await cg.get_variable(config[CONF_FALLBACK_ID])))
    # ESPHome's own update from a computer and this one write the same slot: this one hears when the other begins.
    ota.request_ota_state_listeners()
    for key, data_id in zip(config[CONF_PUBLIC_KEY], (config[CONF_KEY_DATA_ID], config[CONF_SPARE_KEY_DATA_ID])):
        # One run of 65 bytes in the image for each key: scripts/sign_manifest.py looks for the signing key's
        # before it signs for an image.
        data = cg.progmem_array(data_id, [HexInt(b) for b in key])
        cg.add(var.add_public_key(data))
