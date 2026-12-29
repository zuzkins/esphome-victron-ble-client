# Capture and replay

Use this workflow to reproduce a decoder issue locally. The ESP32 logs only the application's own GATT write attempts and received notifications during an active session. It cannot observe a phone's traffic or capture pairing exchanges.

**Keep captures private.** Payloads can contain device identifiers, settings and usage patterns. Full ESPHome logs can also contain network details. Anyone with log access can read the capture while it runs.

## Record a short session

1. Enable `packages/diagnostics.yaml` alongside `packages/smartsolar.yaml` and use an ESPHome logger level of `INFO` or more verbose. Install that configuration once.
2. Open the ESPHome logs and save the output locally. For example, on a machine with ESPHome CLI, run `esphome logs example.yaml > session.log 2>&1`. Use your own node YAML in place of `example.yaml`.
3. In Home Assistant turn on **Packet capture**. To include session startup, first turn **Bluetooth** off, start capture, then turn **Bluetooth** back on.
4. Turn capture off when you have the event. It also stops after 120 seconds. Stop the log command after the end marker.

Capture is off by default. A custom configuration can set `victron_mppt_ble.log_packets` to `true` for the first 120 seconds after boot. Remove that option after debugging.

## Decode offline

Build the replay tool with `mkdir -p build && c++ -std=c++17 tools/replay.cpp -o build/replay`. From the repository root, filter the log and replay it.

```sh
python tools/capture.py session.log -o captures/session.vmp
build/replay captures/session.vmp
```

On Windows the second command is `.\build\replay.exe captures\session.vmp`. The filter keeps packet bytes and relative timings, drops unrelated log messages, and refuses to overwrite an existing output file. Filtering cannot guarantee anonymity. Never attach a raw log or a capture to a public issue.

The replay executable runs the firmware's decoder locally. It ignores TX records and never writes to a BLE device. Each result shows elapsed milliseconds, the register ID, and the decoded value or CSV row. See [field units](registers.md).

## Synthetic example

Save the following lines as `example.log` and use it in place of `session.log` above. A single voltage response spans two notifications.

```text
VMP1 BEGIN
VMP1 1 10 TX 3 0/6 05038119EDBB
VMP1 2 20 RX 4 0/5 080319EDBB
VMP1 3 30 RX 3 0/3 42D007
VMP1 END
```

The replay tool prints the PV voltage register in volts.

```text
30 ms  0xEDBB  20.00
```

## Record format

Each log fragment contains `VMP1 sequence elapsed_ms direction channel offset/length hex`. Channels 2, 3 and 4 identify GATT characteristics. Each fragment contains at most 48 bytes. `BEGIN`, `RESET` and `END` delimit sessions and clear decoder state.

The filter accepts excerpts that start and end at packet boundaries. It checks lengths, offsets, sequence gaps and timestamp order within a session. A complete packet missing at either end of an excerpt cannot be detected. If a sequence gap is reported, record a shorter session at INFO level. The normalized file contains `elapsed_ms direction channel hex` lines and `RESET` boundaries. Replay discards partial frames after more than 1500 ms between data notifications.
