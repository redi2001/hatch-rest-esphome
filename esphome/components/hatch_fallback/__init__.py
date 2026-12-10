"""Goes back to the firmware that last proved itself when a newer one does not.

These units' bootloader is too old for ESP-IDF's own rollback, but an update leaves the previous firmware in the other
slot. This component counts the starts of a firmware that has not yet run for a few minutes with its network up, and
after too many of them, or after ten minutes without the network, makes the bootloader start the previous one again.
While the network is off on purpose (travel mode: set_network_held) a trial waits, see trial.h.
See hatch_fallback.h."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID
from esphome.core import CoroPriority, coroutine_with_priority

CODEOWNERS = []
DEPENDENCIES = ["wifi"]

ns = cg.esphome_ns.namespace("hatch_fallback")
HatchFallback = ns.class_("HatchFallback", cg.Component)

CONFIG_SCHEMA = cv.Schema({
    cv.GenerateID(): cv.declare_id(HatchFallback),
    # Starts of an unproven firmware before the previous one is brought back.
    cv.Optional("starts", default=5): cv.int_range(min=2, max=20),
    # How long an unproven firmware must run, with its network up, to count as proven.
    cv.Optional("good_after", default="3min"): cv.positive_time_period_milliseconds,
    # How long an unproven firmware may run without its network before the previous one is brought back.
    cv.Optional("give_up_after", default="10min"): cv.positive_time_period_milliseconds,
    # For trying this out: never count this build as proven.
    cv.Optional("never_good", default=False): cv.boolean,
}).extend(cv.COMPONENT_SCHEMA)


# Right after safe mode's own check, before anything else is made or set up.
@coroutine_with_priority(CoroPriority.APPLICATION - 1)
async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    cg.add(var.set_limits(config["starts"], config["good_after"], config["give_up_after"], config["never_good"]))
    if config["never_good"]:
        # Marks the image as a test build (hatch_fallback.cpp).
        cg.add_define("HATCH_FALLBACK_NEVER_GOOD")
    # Before any component is set up: a firmware that falls over while starting must still be counted.
    cg.add(var.early_check())
    await cg.register_component(var, config)
