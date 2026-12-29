"""Read SmartSolar telemetry and daily history over a BLE connection."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import ble_client, sensor, text_sensor

DEPENDENCIES = ["ble_client"]
AUTO_LOAD = ["sensor", "text_sensor"]
MULTI_CONF = True
ns = cg.esphome_ns.namespace("victron_mppt_ble")
VictronMPPT = ns.class_("VictronMPPT", cg.Component, ble_client.BLEClientNode)

VOLTAGE = ("V", "voltage", 2)
CURRENT = ("A", "current", 1)
POWER = ("W", "power", 2)
ENERGY = ("kWh", "energy", 2)
MINUTES = ("min", "duration", 0)
CODE = (None, None, 0)

# BLE register IDs. Synthetic values are configured separately below.
LIVE = {
    "pv_voltage": (0xEDBB, VOLTAGE),
    "pv_power": (0xEDBC, POWER),
    "battery_voltage": (0xED8D, VOLTAGE),
    "battery_current": (0xED8F, CURRENT),
    "load_voltage": (0xEDA9, VOLTAGE),
    "load_current": (0xEDAD, CURRENT),
    "load_state": (0xEDA8, CODE),
    "device_mode": (0x0200, CODE),
    "charger_state": (0x0201, CODE),
    "load_current_trend_raw": (0xEC89, CODE),
    "pv_power_trend_raw": (0xEC8A, CODE),
    "charger_error": (0xEDDA, CODE),
    "off_reason": (0x0207, CODE),
    "tracker_mode": (0xEDB3, CODE),
    "yield_total": (0xEDDD, ENERGY),
    "yield_since_reset": (0xEDDC, ENERGY),
    "charge_current_limit": (0xEDF0, CURRENT),
    "absorption_voltage": (0xEDF7, VOLTAGE),
    "float_voltage": (0xEDF6, VOLTAGE),
}

# Keep all 32 bits of each mask when publishing to Home Assistant.
MASKS = {"ble_capabilities": 0x0150, "remote_control_mask": 0x0202}

# Calculated from two live registers.
DERIVED = {
    "pv_current": ("A", "current", 2),
    "battery_power": POWER,
    "load_power": POWER,
}

# Field offsets within the daily record, not BLE handles.
DAY = {
    "yield": (1, ENERGY),
    "consumed": (5, ENERGY),
    "battery_max": (9, VOLTAGE),
    "battery_min": (11, VOLTAGE),
    "error_1": (14, CODE),
    "error_2": (15, CODE),
    "error_3": (16, CODE),
    "error_4": (17, CODE),
    "bulk": (18, MINUTES),
    "absorption": (20, MINUTES),
    "float": (22, MINUTES),
    "pv_max_power": (24, ("W", "power", 0)),
    "battery_max_current": (28, CURRENT),
    "pv_max_voltage": (30, VOLTAGE),
    "sequence": (32, CODE),
}


def entity(meta):
    unit, device, decimals = meta
    options = {"accuracy_decimals": decimals}
    if unit:
        options.update(unit_of_measurement=unit, device_class=device)
    return sensor.sensor_schema(**options)


def history_rows(value):
    options = dict(value) if isinstance(value, dict) else {"prefix": value}
    prefix = cv.string_strict(options.pop("prefix"))
    schema = text_sensor.text_sensor_schema(entity_category="diagnostic")
    return [schema({"name": f"{prefix} D-{day:02d}", **options}) for day in range(31)]


def assign_device(config):
    """Apply the top-level device_id to every entity that does not set its own."""
    if not isinstance(config, dict) or not config.get("device_id"):
        return config
    device = {"device_id": config["device_id"]}

    def assign(entries, keys):
        return {
            key: {**device, **value} if key in keys and isinstance(value, dict) else value
            for key, value in entries.items()
        }

    config = assign(config, {*LIVE, *MASKS, *DERIVED})
    if "history" in config:
        days = config["history"]
        days = days if isinstance(days, list) else [days]
        config["history"] = [assign(day, DAY) if isinstance(day, dict) else day for day in days]
    if isinstance(config.get("history_csv_prefix"), str):
        config["history_csv_prefix"] = {"prefix": config["history_csv_prefix"], **device}
    return config


DAY_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.Required("days_ago"): cv.int_range(min=0, max=30),
            **{cv.Optional(k): entity(meta) for k, (_, meta) in DAY.items()},
        }
    ),
    cv.has_at_least_one_key(*DAY),
)

CONFIG_SCHEMA = cv.All(
    assign_device,
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(VictronMPPT),
            cv.Optional("device_id"): cv.sub_device_id,
            cv.Optional("log_packets", default=False): cv.boolean,
            cv.Optional("history"): cv.All(cv.ensure_list(DAY_SCHEMA), cv.Length(min=1)),
            cv.Optional("history_csv_prefix"): history_rows,
            **{cv.Optional(k): entity(meta) for k, meta in DERIVED.items()},
            **{cv.Optional(k): entity(meta) for k, (_, meta) in LIVE.items()},
            **{
                cv.Optional(k): text_sensor.text_sensor_schema(entity_category="diagnostic")
                for k in MASKS
            },
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(ble_client.BLE_CLIENT_SCHEMA),
    cv.only_on_esp32,
    cv.has_at_least_one_key(
        *LIVE,
        *MASKS,
        *DERIVED,
        "history",
        "history_csv_prefix",
    ),
)


async def to_code(config):
    var = await ble_client.new_ble_node_component(config)
    if config["log_packets"]:
        cg.add(var.set_log_packets(True))
    for key, (reg, _) in LIVE.items():
        if key in config:
            target = await sensor.new_sensor(config[key])
            cg.add(var.add_sensor(reg, 0, target))
    for key, reg in MASKS.items():
        if key in config:
            target = await text_sensor.new_text_sensor(config[key])
            cg.add(var.add_row(reg, target))
    for day in config.get("history", []):
        for key, (offset, _) in DAY.items():
            if key in day:
                target = await sensor.new_sensor(day[key])
                cg.add(var.add_sensor(0x1050 + day["days_ago"], offset, target))
    for day, row in enumerate(config.get("history_csv_prefix", [])):
        target = await text_sensor.new_text_sensor(row)
        cg.add(var.add_row(0x1050 + day, target))
    for key, setter in (
        ("pv_current", var.set_pv_current),
        ("battery_power", var.set_battery_power),
        ("load_power", var.set_load_power),
    ):
        if key in config:
            cg.add(setter(await sensor.new_sensor(config[key])))
