"""The phone as a source for the speaker_source media player (platform: hatch_bluetooth)."""
import esphome.codegen as cg
from esphome.components import media_source
import esphome.config_validation as cv
from esphome.const import CONF_ID

from . import CONF_HATCH_BLUETOOTH_ID, HatchBluetooth, hatch_bluetooth_ns

HatchBluetoothSource = hatch_bluetooth_ns.class_("HatchBluetoothSource", cg.Component, media_source.MediaSource)

CONFIG_SCHEMA = media_source.media_source_schema(HatchBluetoothSource).extend({
    cv.GenerateID(CONF_HATCH_BLUETOOTH_ID): cv.use_id(HatchBluetooth),
}).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await media_source.register_media_source(var, config)
    parent = await cg.get_variable(config[CONF_HATCH_BLUETOOTH_ID])
    cg.add(var.set_parent(parent))
    cg.add(parent.set_source(var))
