"""Bluetooth-speaker mode for the Hatch Rest+ (ESP32 only). See mode.h for how the mode is chosen and why."""
import esphome.codegen as cg
from esphome.components import esp32
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_NAME

CODEOWNERS = []
DEPENDENCIES = ["esp32", "wifi"]
AUTO_LOAD = ["audio", "media_source"]

CONF_TIMEOUT = "timeout"
CONF_BUFFER_SIZE = "buffer_size"
CONF_SHOW_TEXT = "show_text"
CONF_SHOW_TITLES = "show_titles"
CONF_HATCH_BLUETOOTH_ID = "hatch_bluetooth_id"

hatch_bluetooth_ns = cg.esphome_ns.namespace("hatch_bluetooth")
HatchBluetooth = hatch_bluetooth_ns.class_("HatchBluetooth", cg.Component)

CONFIG_SCHEMA = cv.Schema({
    cv.GenerateID(): cv.declare_id(HatchBluetooth),
    # The name phones see. 1 to 32 characters.
    cv.Optional(CONF_NAME, default="Hatch"): cv.All(cv.string_strict, cv.Length(min=1, max=32)),
    # Bluetooth mode ends by itself after this long (0s: it stays until the button or a restart).
    cv.Optional(CONF_TIMEOUT, default="0s"): cv.All(cv.positive_time_period_milliseconds, cv.Range(max=cv.TimePeriod(hours=24))),
    cv.Optional(CONF_BUFFER_SIZE, default=65536): cv.int_range(min=8192, max=1048576),
    # A lambda given `text` (std::string) that shows it on the clock for a moment (longer texts should scroll).
    cv.Optional(CONF_SHOW_TEXT): cv.lambda_,
    # Give each new track's title to show_text (needs show_text).
    cv.Optional(CONF_SHOW_TITLES, default=False): cv.boolean,
}).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_name(config[CONF_NAME]))
    cg.add(var.set_timeout_ms(config[CONF_TIMEOUT].total_milliseconds))
    cg.add(var.set_buffer_bytes(config[CONF_BUFFER_SIZE]))
    if CONF_SHOW_TEXT in config:
        show = await cg.process_lambda(config[CONF_SHOW_TEXT], [(cg.std_string.operator("const").operator("ref"), "text")], return_type=cg.void)
        cg.add(var.set_show_text(show))
    cg.add(var.set_show_titles(config[CONF_SHOW_TITLES]))
    # Classic Bluetooth only (the audio kind), no low-energy part, the host's memory in the external RAM first,
    # and the stack's own tables taken from the heap when it starts instead of sitting in memory in normal mode.
    esp32.include_builtin_idf_component("bt")
    for name, value in (
        ("CONFIG_BT_ENABLED", True), ("CONFIG_BT_CONTROLLER_ENABLED", True), ("CONFIG_BT_BLUEDROID_ENABLED", True),
        ("CONFIG_BT_CLASSIC_ENABLED", True), ("CONFIG_BT_A2DP_ENABLE", True), ("CONFIG_BT_SPP_ENABLED", False),
        ("CONFIG_BT_HFP_ENABLE", False), ("CONFIG_BT_BLE_ENABLED", False), ("CONFIG_BTDM_CTRL_MODE_BR_EDR_ONLY", True),
        ("CONFIG_BTDM_CTRL_MODE_BLE_ONLY", False), ("CONFIG_BTDM_CTRL_MODE_BTDM", False), ("CONFIG_BT_SSP_ENABLED", True),
        ("CONFIG_BT_ALLOCATION_FROM_SPIRAM_FIRST", True), ("CONFIG_BT_BLE_DYNAMIC_ENV_MEMORY", True),
        ("CONFIG_BT_STACK_NO_LOG", True),
    ):
        esp32.add_idf_sdkconfig_option(name, value)
