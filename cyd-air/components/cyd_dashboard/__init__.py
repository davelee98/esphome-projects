"""CYD air dashboard: the fixed eight-cell air-quality page of
docs/cyd-dashboard-specification.md, drawn on a 320x170 mipi_spi LCD.

    cyd_dashboard:
      id: dashboard
      display_id: lcd           # mipi_spi, 16-bit, full buffer, landscape,
                                # update_interval: never, and exactly
                                #   lambda: id(dashboard).draw(it);
      time_id: ha_time
      backlight_id: backlight   # optional: switched on after the first page
      sen6x_id: sen65           # optional: shows a missing / failing sensor
      sensors: {pm_2_5: ..., pm_10_0: ..., pm_1_0: ..., voc_index: ...,
                nox_index: ..., temperature: ..., humidity: ..., co2: ...}

The dashboard decides when the screen is repainted; the display's lambda only
hands it the canvas. timing / bands default to the specification.
"""

import esphome.codegen as cg
from esphome.components import display, light, sensor
from esphome.components import time as time_
import esphome.config_validation as cv
from esphome.const import (
    CONF_DISPLAY_ID,
    CONF_ID,
    CONF_LAMBDA,
    CONF_PAGES,
    CONF_PLATFORM,
    CONF_SENSORS,
    CONF_TIME_ID,
    CONF_UPDATE_INTERVAL,
    SCHEDULER_DONT_RUN,
)
import esphome.final_validate as fv

CODEOWNERS = ["@davelee98"]
DEPENDENCIES = ["time", "sensor", "display"]

CONF_TITLE = "title"
CONF_SEN6X_ID = "sen6x_id"
CONF_BACKLIGHT_ID = "backlight_id"
CONF_TEMPERATURE_UNIT = "temperature_unit"
CONF_TIMING = "timing"
CONF_BANDS = "bands"
CONF_BUFFER_SIZE = "buffer_size"
CONF_COLOR_DEPTH = "color_depth"
CONF_AUTO_CLEAR_ENABLED = "auto_clear_enabled"

cyd_dashboard_ns = cg.esphome_ns.namespace("cyd_dashboard")
CydDashboard = cyd_dashboard_ns.class_("CydDashboard", cg.Component)
Metric = cyd_dashboard_ns.enum("Metric", is_class=True)

# YAML key -> Metric.
DASHBOARD_SENSORS = {
    "pm_2_5": Metric.PM2_5,
    "pm_10_0": Metric.PM10,
    "pm_1_0": Metric.PM1,
    "co2": Metric.CO2,
    "voc_index": Metric.VOC,
    "nox_index": Metric.NOX,
    "temperature": Metric.TEMP,
    "humidity": Metric.HUM,
}
REQUIRED_SENSORS = [k for k in DASHBOARD_SENSORS if k != "co2"]

# Glyphs of the 16 px header font: ASCII 0x20-0x7E plus degree, micro, superscript 3.
TEXT_GLYPHS = {chr(c) for c in range(0x20, 0x7F)} | {"°", "µ", "³"}
TITLE_MAX_GLYPHS = 16  # dashboard_render.h TITLE_MAX_GLYPHS

# Event bands (spec section 4.3): (classifier, enabled, enter_yellow,
# enter_red, leave_yellow, leave_red). CO2 is off by default even when bound.
BAND_DEFAULTS = {
    "pm_2_5": (Metric.PM2_5, True, 15, 35, 12, 30),
    "voc": (Metric.VOC, True, 150, 400, 130, 350),
    "nox": (Metric.NOX, True, 20, 300, 15, 250),
    "co2": (Metric.CO2, False, 1000, 1500, 900, 1300),
}


def validate_title(value):
    value = cv.string_strict(value)
    bad = sorted({c for c in value if c not in TEXT_GLYPHS})
    if bad:
        raise cv.Invalid(
            f"title has characters the header font lacks: {''.join(bad)!r} "
            "(use ASCII, plus degree, micro and superscript 3)"
        )
    if len(value) > TITLE_MAX_GLYPHS:
        raise cv.Invalid(f"title is {len(value)} characters; at most {TITLE_MAX_GLYPHS} fit")
    return value


def validate_bands(config):
    ly, ey = config["leave_yellow"], config["enter_yellow"]
    lr, er = config["leave_red"], config["enter_red"]
    if not ly < ey < lr < er:
        raise cv.Invalid(
            "bands need leave_yellow < enter_yellow < leave_red < enter_red, "
            f"got {ly} / {ey} / {lr} / {er}"
        )
    return config


def band_schema(name):
    _, enabled, ey, er, ly, lr = BAND_DEFAULTS[name]
    return cv.All(
        cv.Schema(
            {
                cv.Optional("enabled", default=enabled): cv.boolean,
                cv.Optional("enter_yellow", default=ey): cv.float_,
                cv.Optional("enter_red", default=er): cv.float_,
                cv.Optional("leave_yellow", default=ly): cv.float_,
                cv.Optional("leave_red", default=lr): cv.float_,
            }
        ),
        validate_bands,
    )


TIMING_SCHEMA = cv.Schema(
    {
        cv.Optional("persistence", default="3min"): cv.positive_time_period_milliseconds,
        cv.Optional("stale_after", default="180s"): cv.positive_time_period_milliseconds,
        cv.Optional("startup_wait", default="180s"): cv.positive_time_period_milliseconds,
        cv.Optional("test_page", default="60s"): cv.positive_time_period_milliseconds,
    }
)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(CydDashboard),
        cv.Required(CONF_DISPLAY_ID): cv.use_id(display.Display),
        cv.Required(CONF_TIME_ID): cv.use_id(time_.RealTimeClock),
        cv.Optional(CONF_BACKLIGHT_ID): cv.use_id(light.LightState),
        # The sen6x component itself, so a missing or failing sensor shows as
        # SENSOR MISSING / SENSOR ERROR in the header instead of a page that
        # looks like it is still starting.
        cv.Optional(CONF_SEN6X_ID): cv.use_id(cg.Component),
        cv.Optional(CONF_TITLE, default="INDOOR AIR"): validate_title,
        cv.Optional(CONF_TEMPERATURE_UNIT, default="C"): cv.one_of("C", "F", upper=True),
        cv.Required(CONF_SENSORS): cv.Schema(
            {
                **{cv.Required(k): cv.use_id(sensor.Sensor) for k in REQUIRED_SENSORS},
                cv.Optional("co2"): cv.use_id(sensor.Sensor),
            }
        ),
        cv.Optional(CONF_TIMING, default={}): TIMING_SCHEMA,
        cv.Optional(CONF_BANDS, default={}): cv.Schema(
            {cv.Optional(name, default={}): band_schema(name) for name in BAND_DEFAULTS}
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


def _final_validate(config):
    """The display this draws on must hold the whole 16-bit page in one
    buffer, hand its canvas to the dashboard and leave repaints to it."""
    target = config[CONF_DISPLAY_ID]
    full = fv.full_config.get()
    for index, disp in enumerate(full.get("display", [])):
        if disp.get(CONF_ID) != target:
            continue
        path = ["display", index]
        if disp.get(CONF_PLATFORM) != "mipi_spi":
            raise cv.Invalid(f"display '{target}' must be a mipi_spi display", path=path)
        if CONF_PAGES in disp:
            raise cv.Invalid(f"display '{target}' is drawn by cyd_dashboard; remove its pages", path=path)
        if CONF_LAMBDA not in disp:
            # Without a lambda mipi_spi drops its buffer and shows a test card.
            raise cv.Invalid(
                f"display '{target}' needs `lambda: id({config[CONF_ID]}).draw(it);` so the dashboard can draw",
                path=path,
            )
        depth = str(disp.get(CONF_COLOR_DEPTH, "16")).lower().removesuffix("bit")
        if depth != "16":
            raise cv.Invalid(
                f"set color_depth: 16 on display '{target}'; the dashboard's colours need 16-bit",
                path=path + [CONF_COLOR_DEPTH],
            )
        if "psram" not in full:
            raise cv.Invalid("cyd_dashboard needs psram: for the display's full-frame buffer")
        size = disp.get(CONF_BUFFER_SIZE)
        if size is not None and float(size) < 1.0:
            raise cv.Invalid(
                f"display '{target}' needs a full buffer (buffer_size: 100%, or leave it out with psram:)",
                path=path + [CONF_BUFFER_SIZE],
            )
        interval = disp.get(CONF_UPDATE_INTERVAL)
        if interval is None or interval.total_milliseconds != SCHEDULER_DONT_RUN:
            raise cv.Invalid(
                f"set update_interval: never on display '{target}'; cyd_dashboard decides when to repaint",
                path=path + [CONF_UPDATE_INTERVAL],
            )
        # Left unspecified, a display with a lambda clears itself first.
        if disp.get(CONF_AUTO_CLEAR_ENABLED) is not False:
            raise cv.Invalid(
                f"set auto_clear_enabled: false on display '{target}'; the page paints every pixel",
                path=path + [CONF_AUTO_CLEAR_ENABLED],
            )
        return config
    raise cv.Invalid(f"display '{target}' not found", path=[CONF_DISPLAY_ID])


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    disp = await cg.get_variable(config[CONF_DISPLAY_ID])
    cg.add(var.set_display(disp))
    clock = await cg.get_variable(config[CONF_TIME_ID])
    cg.add(var.set_time(clock))
    if CONF_BACKLIGHT_ID in config:
        backlight = await cg.get_variable(config[CONF_BACKLIGHT_ID])
        cg.add(var.set_backlight(backlight))
    if CONF_SEN6X_ID in config:
        source = await cg.get_variable(config[CONF_SEN6X_ID])
        cg.add(var.set_sensor_component(source))
    cg.add(var.set_title(config[CONF_TITLE]))
    cg.add(var.set_fahrenheit(config[CONF_TEMPERATURE_UNIT] == "F"))
    for key, metric in DASHBOARD_SENSORS.items():
        if key in config[CONF_SENSORS]:
            sens = await cg.get_variable(config[CONF_SENSORS][key])
            cg.add(var.set_sensor(metric, sens))
    t = config[CONF_TIMING]
    cg.add(
        var.set_timing(
            t["persistence"].total_milliseconds,
            t["stale_after"].total_milliseconds,
            t["startup_wait"].total_milliseconds,
            t["test_page"].total_milliseconds,
        )
    )
    for name, (metric, *_unused) in BAND_DEFAULTS.items():
        b = config[CONF_BANDS][name]
        cg.add(
            var.set_bands(
                metric,
                b["enabled"],
                b["enter_yellow"],
                b["enter_red"],
                b["leave_yellow"],
                b["leave_red"],
            )
        )
