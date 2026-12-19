"""Persistent favorites, per-button tap/hold/double/triple gestures, and adjustment repeats."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import automation
from esphome.components import light, media_player, select, sensor, switch, text, text_sensor, time
from esphome.const import CONF_ID, CONF_TRIGGER_ID

DEPENDENCIES = ["light", "media_player"]
HatchDisplay = cg.esphome_ns.namespace("hatch_display").class_("HatchDisplay", cg.Component)
HatchNightLight = cg.esphome_ns.namespace("hatch_night_light").class_("HatchNightLight", light.LightOutput, cg.Component)
ns = cg.esphome_ns.namespace("hatch_plus")
HatchPlus = ns.class_("HatchPlus", cg.Component)
ButtonTrigger = ns.class_("ButtonTrigger", automation.Trigger.template(cg.std_string, cg.std_string))
RoutineStepEvent = ns.struct("RoutineStepEvent")
RoutineStepTrigger = ns.class_("RoutineStepTrigger", automation.Trigger.template(RoutineStepEvent))
ACTIONS = ["none", "next", "previous", "play", "save", "stop", "toggle_light", "night_light", "brightness_up", "brightness_down", "volume_up", "volume_down"]

def unique_buttons(config):
    names = [button["name"] for button in config.get("buttons", [])]
    if len(set(names)) != len(names):
        raise cv.Invalid("button names must be unique")
    scene_buttons = [button for button in config.get("buttons", []) if button["hold"] == "manage_preset"]
    if scene_buttons and "presets" not in config:
        raise cv.Invalid("hold: manage_preset requires presets entity IDs")
    if len(scene_buttons) > 1:
        raise cv.Invalid("only one button may use hold: manage_preset")
    return config

CONFIG_SCHEMA = cv.All(cv.Schema({
    cv.GenerateID(): cv.declare_id(HatchPlus),
    cv.Required("light_id"): cv.use_id(light.LightState),
    cv.Required("media_player_id"): cv.use_id(media_player.MediaPlayer),
    cv.Optional("presets"): cv.Schema({
        cv.Required("stock_sound_id"): cv.use_id(select.Select),
        cv.Required("loop_switch_id"): cv.use_id(switch.Switch),
        cv.Required("clock_switch_id"): cv.use_id(switch.Switch),
        cv.Required("clock_light_id"): cv.use_id(light.LightState),
        # While this switch is on, the clock is kept as bright as the night light.
        cv.Optional("clock_follow_switch_id"): cv.use_id(switch.Switch),
        # The night light's rainbow switch, for a light that has only that: favourites then remember and restore the
        # rainbow on the device. Not needed beside night_light_id.
        cv.Optional("rainbow_switch_id"): cv.use_id(switch.Switch),
        # The night light itself: the `output_id` of a `hatch_night_light` light. Favourites, routine steps and the
        # restart note then remember and restore whichever of its effects was playing (none, the rainbow, a candle,
        # the ocean, breathing, with the sound). The effect is read from the light and given to it directly; the light's "Light
        # Effect" select and "Rainbow" switch show the same thing to Home Assistant and are not named here.
        cv.Optional("night_light_id"): cv.use_id(HatchNightLight),
        cv.Optional("light_effect_select_id"): cv.invalid(
            "light_effect_select_id is replaced by night_light_id: give the hatch_night_light light an output_id and name it there"
        ),
        cv.Required("text_id"): cv.use_id(text.Text),
        cv.Required("display_id"): cv.use_id(HatchDisplay),
    }),
    # What is playing now, as an address that can be played again ("" when nothing): with this the Hatch goes back
    # to the light and the card sound that were on after a restart that was not a power cut.
    cv.Optional("resume_uri"): cv.returning_lambda,
    cv.Optional("resume_position"): cv.returning_lambda,
    cv.Optional("resume_seek"): cv.returning_lambda,
    # The wall clock in milliseconds since 1970, 0 while it is not known: a restart's length is told by it (see
    # NoteTime). Without it the system clock is used, which only the internet time sets.
    cv.Optional("wall_clock"): cv.returning_lambda,
    # The clock the schedules run by: with it, the configuration calls clock_tick() once a second and the controller
    # looks at each minute once. Either time source will do: they set the same clock.
    cv.Optional("time_id"): cv.use_id(time.RealTimeClock),
    # While this switch is on, a routine step (a schedule's included) whose looping sound is the one already playing
    # keeps it playing and only moves the volume to the step's, instead of fading it out and starting it again.
    # Without the switch, or while it is off, every step starts its sound afresh.
    cv.Optional("keep_sound_switch_id"): cv.use_id(switch.Switch),
    # Published from clock_tick(), each when it changes: the selected favourite, the step of the routine that is on,
    # the minutes a snooze would give, and the decisions about schedules (one line a tick).
    cv.Optional("current_favorite_sensor_id"): cv.use_id(sensor.Sensor),
    cv.Optional("routine_step_sensor_id"): cv.use_id(sensor.Sensor),
    cv.Optional("alarm_snooze_sensor_id"): cv.use_id(sensor.Sensor),
    # The whole minutes until a snoozed alarm is back, rounded up (0: none is snoozed).
    cv.Optional("alarm_snoozed_sensor_id"): cv.use_id(sensor.Sensor),
    cv.Optional("schedule_decision_sensor_id"): cv.use_id(text_sensor.TextSensor),
    cv.Optional("next_schedule_sensor_id"): cv.use_id(text_sensor.TextSensor),
    cv.Optional("next_schedule_name_sensor_id"): cv.use_id(text_sensor.TextSensor),
    cv.Optional("turns_off_sensor_id"): cv.use_id(text_sensor.TextSensor),
    cv.Optional("hold_time", default="800ms"): cv.All(cv.positive_time_period_milliseconds, cv.Range(min=cv.TimePeriod(milliseconds=1), max=cv.TimePeriod(milliseconds=60000))),
    # The original firmware's way with the buttons and the sound: taps on the top are counted and the favourite starts
    # tap_start_delay after the last one (its number shows at once); volume and brightness buttons move 1 % at the
    # press and, held for repeat_delay (1.25 s unless set), ramp at 1 % every 40 ms; a sound fades out and in for a
    # time that depends on the volume; the night-light button is not locked and a locked top shows " Loc".
    cv.Optional("stock_interaction", default=False): cv.boolean,
    cv.Optional("tap_start_delay", default="500ms"): cv.All(cv.positive_time_period_milliseconds, cv.Range(max=cv.TimePeriod(milliseconds=5000))),
    # How long a volume or brightness button is held before it starts to repeat (default: the hold time).
    cv.Optional("repeat_delay"): cv.All(cv.positive_time_period_milliseconds, cv.Range(min=cv.TimePeriod(milliseconds=50), max=cv.TimePeriod(milliseconds=60000))),
    # The brightness the "night_light" button action's own light starts with (white), until one is saved on the device.
    cv.Optional("night_light_brightness", default="55%"): cv.percentage,
    cv.Optional("multi_click_time", default="350ms"): cv.All(cv.positive_time_period_milliseconds, cv.Range(min=cv.TimePeriod(milliseconds=1), max=cv.TimePeriod(milliseconds=2000))),
    cv.Optional("allow_buttons_when_locked", default=False): cv.boolean,
    cv.Optional("buttons", default=[]): cv.ensure_list(cv.Schema({
        cv.Required("name"): cv.string_strict,
        cv.Optional("tap", default="none"): cv.one_of(*ACTIONS, lower=True),
        cv.Optional("hold", default="none"): cv.one_of(*ACTIONS, "manage_preset", lower=True),
    })),
    cv.Optional("on_button"): automation.validate_automation({
        cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(ButtonTrigger),
    }),
    # A step of a favourite began, each step of a routine and a favourite without one as its only step. The variable
    # `x` (routine.h: RoutineStepEvent) says which, and what the step sets.
    cv.Optional("on_routine_step"): automation.validate_automation({
        cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(RoutineStepTrigger),
    }),
}).extend(cv.COMPONENT_SCHEMA), unique_buttons)

async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_light(await cg.get_variable(config["light_id"])))
    cg.add(var.set_media_player(await cg.get_variable(config["media_player_id"])))
    if "presets" in config:
        cg.add_define("USE_HATCH_PLUS_PRESETS")
        for key, setter in (("stock_sound_id", "set_stock_sound"), ("loop_switch_id", "set_loop_switch"),
                            ("clock_switch_id", "set_clock_switch"), ("clock_light_id", "set_clock_light"),
                            ("text_id", "set_text"), ("display_id", "set_display")):
            cg.add(getattr(var, setter)(await cg.get_variable(config["presets"][key])))
        if "clock_follow_switch_id" in config["presets"]:
            cg.add(var.set_clock_follow_switch(await cg.get_variable(config["presets"]["clock_follow_switch_id"])))
        if "rainbow_switch_id" in config["presets"]:
            cg.add(var.set_rainbow_switch(await cg.get_variable(config["presets"]["rainbow_switch_id"])))
        if "night_light_id" in config["presets"]:
            cg.add_define("USE_HATCH_PLUS_NIGHT_LIGHT")
            cg.add(var.set_night_light(await cg.get_variable(config["presets"]["night_light_id"])))
    if "resume_uri" in config:
        cg.add(var.set_resume_uri(await cg.process_lambda(config["resume_uri"], [], return_type=cg.std_string)))
    if "resume_position" in config:
        cg.add(var.set_resume_position(await cg.process_lambda(config["resume_position"], [], return_type=cg.int32)))
    if "resume_seek" in config:
        cg.add(var.set_resume_seek(await cg.process_lambda(config["resume_seek"], [(cg.uint32, "position")], return_type=cg.bool_)))
    if "wall_clock" in config:
        cg.add(var.set_wall_clock(await cg.process_lambda(config["wall_clock"], [], return_type=cg.uint64)))
    for key, setter in (("time_id", "set_time"), ("current_favorite_sensor_id", "set_favorite_sensor"),
                        ("routine_step_sensor_id", "set_routine_step_sensor"), ("alarm_snooze_sensor_id", "set_snooze_sensor"),
                        ("alarm_snoozed_sensor_id", "set_snoozed_sensor"),
                        ("schedule_decision_sensor_id", "set_decision_sensor"),
                        ("next_schedule_sensor_id", "set_next_schedule_sensor"),
                        ("next_schedule_name_sensor_id", "set_next_schedule_name_sensor"),
                        ("turns_off_sensor_id", "set_turns_off_sensor"),
                        ("keep_sound_switch_id", "set_keep_sound_switch")):
        if key in config:
            cg.add(getattr(var, setter)(await cg.get_variable(config[key])))
    cg.add(var.set_hold_ms(config["hold_time"].total_milliseconds))
    cg.add(var.set_multi_click_ms(config["multi_click_time"].total_milliseconds))
    cg.add(var.set_stock_interaction(config["stock_interaction"]))
    cg.add(var.set_tap_start_ms(config["tap_start_delay"].total_milliseconds))
    if "repeat_delay" in config:
        cg.add(var.set_repeat_delay_ms(config["repeat_delay"].total_milliseconds))
    cg.add(var.set_night_light_brightness(config["night_light_brightness"]))
    cg.add(var.set_allow_when_locked(config["allow_buttons_when_locked"]))
    for button in config["buttons"]:
        cg.add(var.add_button(button["name"], button["tap"], button["hold"]))
    for conf in config.get("on_button", []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [(cg.std_string, "button"), (cg.std_string, "gesture")], conf)
    for conf in config.get("on_routine_step", []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [(RoutineStepEvent, "x")], conf)
