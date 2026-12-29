# Contributing

Start with a small, synthetic reproduction. Include the charger model, firmware version, ESPHome version, expected units and observed behavior. Keep device identifiers, secrets, complete logs and real packet captures out of commits, issues and pull requests.

## Commit messages

Use an English imperative subject with a component scope, followed by a blank line and a short summary of the change and its purpose. Use separate commits for independent features and regression suites.

```text
feat(mppt): Add SmartSolar diagnostic sensors

Expose charger mode and Bluetooth capability flags so users can
distinguish device configuration from live charging activity.
```

Use `test(mppt)` for test coverage, `fix(mppt)` for corrections and `docs(mppt)` for documentation changes.

## Offline tests

Use Python 3.12 and a C++17 compiler. The test scripts use the Python standard library. Run commands from the repository root.

```sh
python tools/test.py
```

On Windows, an alternative is to install Zig in a Python virtual environment.

```powershell
python -m pip install ziglang==0.14.1
python tools/test.py --zig
```

On Linux with Clang, run `CXX=clang++ python tools/test.py --sanitize` for address and undefined behavior checks.

| Test | Coverage |
|---|---|
| `tests/protocol_test.cpp` | Frame splitting at each byte, invalid lengths, signed current, unavailable values, daily layouts, clock rollover and request encoding |
| `tests/mock/session.cpp` | GATT subscription order, write queue, telemetry, D-30, disconnects, timeouts, failure paths and capture expiry |
| `tests/test_capture.py` | Filtering, malformed input, safe file creation and replay of the actual component's log output |

The test harness builds the same C++ component against small BLE and sensor test doubles. It exercises callbacks without a radio. [Capture and replay](docs/capture.md) explains how to debug a local session.

## ESPHome checks

Use a fresh checkout for this sequence. The secrets helper creates dummy credentials for validation only and refuses to overwrite an existing file.

```sh
python -m pip install esphome==2026.12.3
python tools/test_secrets.py
esphome config example.yaml
esphome compile tests/full.yaml
```

The full test includes archive and capture support. Do not install the test build. CI runs both test groups without uploading binaries. Before claiming support for another model, verify pairing, fresh values, reconnection, units and oldest available history on the physical device.

## Code style

Use `clang-format` with the repository configuration for C++ and `ruff format` and `ruff check` for Python. Run the tests after formatting. Changes to sensor keys, units, packet format or the order of history fields require a matching documentation update.
