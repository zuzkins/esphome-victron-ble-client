# ESPHome Victron BLE Client

Read live telemetry and daily history from a **Victron SmartSolar MPPT 75/15** over an active Bluetooth Low Energy connection. The ESP32 pairs with the charger, requests data and publishes native ESPHome entities to Home Assistant.

**Early release.** SmartSolar 75/15 is the only hardware model verified so far. The component reads selected registers and has no controls for changing charger settings. It works independently of Instant Readout. It does not import VictronConnect Stored Trends.

| Package | What you get |
|---|---|
| [SmartSolar](packages/smartsolar.yaml) | PV, battery and load readings, charger state, error codes, yield, selected settings, today's and yesterday's statistics |
| [Archive](packages/archive.yaml) | 31 optional text sensors with daily summaries from D-00 through D-30 |
| [Diagnostics](packages/diagnostics.yaml) | Charger mode, remote control and BLE masks, two raw trend values, and a two-minute capture switch for [offline replay](docs/capture.md) |

## Quick start

Use an ESP32 with BLE and the ESP-IDF framework. The build target is `esp32dev` with ESPHome 2026.12.3. You need the charger's Bluetooth MAC and its current six-digit pairing PIN. Keep the PIN quoted to preserve leading zeroes.

1. Add the following entries to your local ESPHome `secrets.yaml`. Replace both example values.

```yaml
mppt_mac: "02:00:00:00:00:15"
mppt_pin: "123456"
```

2. Merge the following blocks into your existing node configuration. For reproducible builds, pin both references to the same tested Git tag.

```yaml
substitutions:
  mppt_mac: !secret mppt_mac
  mppt_pin: !secret mppt_pin

external_components:
  - source: github://zuzkins/esphome-victron-ble-client@master
    components: [victron_mppt_ble]

packages:
  solar:
    url: https://github.com/zuzkins/esphome-victron-ble-client
    ref: master
    files:
      - packages/smartsolar.yaml
      # - packages/archive.yaml
      # - packages/diagnostics.yaml
```

3. Close the device view in VictronConnect, validate the YAML and install the firmware. Watch the ESPHome logs for `All three GATT channels ready`. Confirm a fresh reading such as **Battery voltage**. The ready message only confirms subscription.

The package enables the BLE client at boot. Turn **Bluetooth** off in Home Assistant to release the connection for a phone. Turn it back on to reconnect. The switch reflects whether the client is enabled. Availability of individual readings depends on the device and firmware.

### Separate device in Home Assistant

The SmartSolar package creates a device named **SmartSolar MPPT** for all charger entities, connected via the ESPHome node. Entities from other components, such as a battery monitor, stay on the node. To use another name, add `mppt_device_name` to the substitutions in your node YAML.

If you configure the component without the package, define a device under `esphome: devices:` and set `device_id` in the `victron_mppt_ble` block. It applies to every entity in the block. An entity with its own `device_id` keeps it.

### Local installation

Copy [secrets.example.yaml](secrets.example.yaml) to `secrets.yaml` and replace every example value. Generate a unique API encryption key with the command below. Adjust the board and optional packages in [example.yaml](example.yaml), then run these commands from the repository root with ESPHome installed.

```sh
python -c "import base64, secrets; print(base64.b64encode(secrets.token_bytes(32)).decode())"
esphome config example.yaml
esphome run example.yaml
```

The example uses encrypted ESPHome API access and USB installation. Configure OTA separately if needed. Keep secrets, build output and captures private.

## What the numbers mean

- **PV current** is 0 A when the charger reports 0 W. At nonzero power, it is calculated as power divided by voltage and requires a positive PV voltage. Battery and load power are calculated from each output's own voltage and current.
- **Battery current** prefers the milliamps register and falls back to the 0.1 A reading when needed. The same current drives **Battery power**. Both readings refer to the charger. Other loads and charging sources can change the net current at the battery.
- **Charging state**, **tracker mode** and **error** are numeric codes. **Off reason** is a bitmask. Missing or expired measurements become unavailable.
- **D-00** means the current charger day. **D-30** means thirty charger days earlier. These are rolling summaries. Home Assistant records the time each summary arrived.

See the [register and history reference](docs/registers.md) for field names, units and CSV order. To reduce memory use, leave the archive disabled or copy the SmartSolar package locally and remove unused sensor entries.

## Troubleshooting

| Symptom | Check |
|---|---|
| No connection | Check the MAC, BLE range and whether a phone is connected. The package uses passive scanning for discovery and a GATT connection for data. |
| Pairing failed | Check the current pairing PIN. The Instant Readout key and the PUK serve different purposes. |
| Client switched itself off | Look for the preceding warning. After correcting the cause, enable **Bluetooth** again. |
| Missing readings | Check that the selected register exists on your device. Compare units and values with VictronConnect before using them in automations. |
| Troubleshooting a packet | Follow [Capture and replay](docs/capture.md). Never post unreviewed logs or captures. |

## Development

[Run the offline suite](CONTRIBUTING.md) to test decoding, GATT events, timeouts, capture filtering and replay without an ESP32. CI also compiles a test configuration. This project distributes source code only.

## License

[MIT](LICENSE) covers this project's source code. ESPHome and other dependencies retain their own licenses. This is an independent community project, unaffiliated with Victron Energy or ESPHome.
