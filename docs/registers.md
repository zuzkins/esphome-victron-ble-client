# SmartSolar data reference

The [configuration schema](../components/victron_mppt_ble/__init__.py) defines the optional sensor keys. Each key accepts an ESPHome sensor configuration. The client requests only the registers needed for the configured sensors.

| Sensor key | Register | Unit or format |
|---|---|---|
| `pv_voltage` | EDBB | V |
| `pv_power` | EDBC | W |
| `battery_voltage` | ED8D | V |
| `battery_current` | ED8C, ED8F | A, signed, three decimal places |
| `load_voltage` | EDA9 | V |
| `load_current` | EDAD | A |
| `load_state` | EDA8 | code |
| `charger_state` | 0201 | code |
| `charger_error` | EDDA | code |
| `off_reason` | 0207 | bitmask, exposed as a floating-point sensor |
| `tracker_mode` | EDB3 | code |
| `yield_total` | EDDD | kWh |
| `yield_since_reset` | EDDC | kWh |
| `charge_current_limit` | EDF0 | A |
| `absorption_voltage` | EDF7 | V |
| `float_voltage` | EDF6 | V |

**Battery current and power** use the same current reading. ED8C is a signed 32-bit value in milliamps, converted to amps. While it is fresh, an ED8F update cannot overwrite it. If ED8C is missing, unavailable or more than 30 seconds old, the client uses the latest valid ED8F sample (0.1 A steps) up to 30 seconds old. If neither source is fresh, both sensors become unavailable. Power also requires fresh battery voltage. Disconnecting clears both samples. No YAML changes are needed.

Live readings have a `state_class`, so Home Assistant keeps long-term statistics for them. Codes and counters have one too, because Home Assistant otherwise ignores the number of decimals and shows `3` as `3.0`. Settings, masks and counters are in the diagnostic category. You can override any of these options per sensor.

Derived sensors are `pv_current` (A), `battery_power` (W) and `load_power` (W). Their input registers are requested automatically. Inputs expire after 30 seconds. A fresh PV power reading of 0 W gives 0 A even if PV voltage is zero, missing or stale. All other calculations require both inputs to be fresh.

## Optional diagnostics

Include `packages/diagnostics.yaml` alongside the SmartSolar package for these five read-only entities.

| Key | Register | Meaning |
|---|---|---|
| `device_mode` | 0200 | Charger switch setting. 1 means enabled, 0 or 4 means disabled. |
| `remote_control_mask` | 0202 | 32-bit mask. Bit 1 indicates that remote on/off control is enabled. |
| `ble_capabilities` | 0150 | 32-bit Bluetooth capability mask. Bit assignments can vary by device. |
| `load_current_trend_raw` | EC89 | Unsigned 8-bit DC output current trend value |
| `pv_power_trend_raw` | EC8A | Unsigned 16-bit DC input power trend value |

The charger can be enabled while `charger_state` is zero, for example after sunset. The masks are hexadecimal text sensors to preserve all 32 bits. The two trend readings have no verified physical scale. Use `load_current` and `pv_power` for live values in amperes and watts. The raw trend registers do not provide a stored time series.

## Daily records

`history` accepts entries with `days_ago` from 0 to 30. Registers range from `0x1050` to `0x106E`. Each entry can expose one or more numeric fields. For example, add this block to the node alongside the SmartSolar package. Set `state_class: total_increasing` for `yield` and `consumed` only when `days_ago` is 0, because older days change to another day's value at the start of each charger day.

```yaml
victron_mppt_ble:
  history:
    - days_ago: 7
      yield:
        name: Yield seven days ago
      pv_max_power:
        name: Peak power seven days ago
```

`history_csv_prefix` adds one diagnostic text sensor per day. Each row has 15 comma-separated values without a header. An empty field means that value was unavailable. The sequence number is a device counter, not a calendar date.

| Position | Key | Unit |
|---|---|---|
| 1 | `sequence` | day counter |
| 2, 3 | `yield`, `consumed` | kWh |
| 4, 5 | `battery_max`, `battery_min` | V |
| 6 | `pv_max_power` | W |
| 7 | `battery_max_current` | A |
| 8 | `pv_max_voltage` | V |
| 9–11 | `bulk`, `absorption`, `float` | min |
| 12–15 | `error_1` through `error_4` | codes |

## Timing and recovery

The client issues one write at a time. It refreshes the session every three seconds, polls current data and the two most recent days approximately every 20 seconds, and requests older days at startup and every 15 minutes. A configuration with only older days polls those days every 20 seconds to check the connection.

Live data expires after 60 seconds, and older daily records expire after 30 minutes. Disconnecting invalidates all readings. A failed BLE operation, an operation pending for over 15 seconds or 60 seconds without a recognized record disables the client until it is re-enabled or the node restarts.

## Reference documents

[Victron reference documents](victron/README.md) explains how to download the official register lists and protocol descriptions and convert them to searchable Markdown.
