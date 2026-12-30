"""Host-side tests for the capture format and the device's C++ decoder."""

import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from tools.capture import packets

ROOT = Path(__file__).resolve().parents[1]
SUFFIX = ".exe" if os.name == "nt" else ""


def execute(command, data="", check=True):
    return subprocess.run(
        command, input=data, capture_output=True, text=True, check=check, cwd=ROOT
    )


class CaptureTests(unittest.TestCase):
    def test_strips_metadata_and_preserves_sessions(self):
        lines = [
            "[I] unrelated sensitive message",
            "[I][demo] VMP1 BEGIN",
            "\x1b[32m[I] VMP1 1 4 TX 3 0/3 AABB\x1b[0m",
            "[I] VMP1 1 4 TX 3 2/3 CC",
            "[I] VMP1 RESET",
            "[I] VMP1 2 70 RX 4 0/1 00",
        ]
        rows = [p.line() if p else None for p in packets(lines)]
        self.assertEqual(rows, [None, "4 TX 3 AABBCC", None, "70 RX 4 00"])

    def test_rejects_lost_corrupted_and_reordered_chunks(self):
        for invalid in (
            ["1 1 RX 3 0/2 AA"],
            ["1 1 RX 3 0/2 AA", "RESET"],
            ["1 1 RX 3 0/1 AA", "3 2 RX 3 0/1 BB"],
            ["1 1 RX 3 0/2 AA", "1 1 RX 3 0/2 BB"],
            ["1 1 RX 3 0/2 AA", "1 1 RX 4 1/2 BB"],
            ["1 1 RX 3 0/1 AA", "2 0 RX 4 0/1 BB"],
            ["1 1 RX 3 0/1 AABB"],
            ["1 1 RX 3 0/1 GG"],
            ["1 1 RX 3 0/2 AAA"],
            ["1 1 RX 3 0/513 AA"],
        ):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                list(packets("VMP1 " + row for row in invalid))

    def test_invalid_input_never_overwrites_a_capture(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "private.vmp"
            cmd = [sys.executable, "tools/capture.py", "-", "-o", output]
            self.assertNotEqual(execute(cmd, "noise", check=False).returncode, 0)
            self.assertFalse(output.exists())
            execute(cmd, "VMP1 1 2 RX 3 0/1 FF")
            retry = execute(cmd, "VMP1 1 3 RX 3 0/1 AA", check=False)
            self.assertNotEqual(retry.returncode, 0)
            self.assertEqual(output.read_text(), "2 RX 3 FF\n")

    def test_device_to_replay(self):
        # The mock runs the actual GATT callbacks, packet formatter and timeout logic.
        log = execute([ROOT / "build" / ("session" + SUFFIX)]).stdout
        self.assertIn("PASS:", log)
        filtered = execute([sys.executable, "tools/capture.py", "-"], log)
        self.assertIn("12 packets", filtered.stderr)
        self.assertIn("RX 2 " + "00" * 105, filtered.stdout)
        self.assertNotIn("PASS", filtered.stdout)
        replay = execute([ROOT / "build" / ("replay" + SUFFIX)], filtered.stdout)
        self.assertEqual(
            replay.stdout.splitlines(),
            [
                "700 ms  0xEDBC  100.00",
                "700 ms  0xEDBB  20.00",
                "700 ms  0x106E  D-30  42.00,0.00,0.00,0.00,0.00,308.00,0.00,0.00,0.00,0.00,0.00,0.00,0.00,0.00,0.00",
            ],
        )

    def test_smartsolar_night(self):
        fixture = ROOT / "tests" / "fixtures" / "smartsolar_75_15" / "night.vmp"
        replay = execute([ROOT / "build" / ("replay" + SUFFIX), fixture])
        # One full polling cycle, followed by two asynchronous PV updates.
        # D-00 spans two notifications. The last voltage crosses channels 4 and 3.
        expected = [
            ("EDBB", "0.03"),
            ("EDBC", "0.00"),
            ("ED8D", "18.66"),
            ("ED8F", "0.00"),
            ("EDA9", "18.70"),
            ("EDAD", "0.00"),
            ("EDA8", "1.00"),
            ("0201", "0.00"),
            ("EDDA", "0.00"),
            ("0207", "1.00"),
            ("EDB3", "0.00"),
            ("EDDD", "5.84"),
            ("EDDC", "5.84"),
            ("EDF0", "15.00"),
            ("EDF7", "23.10"),
            ("EDF6", "22.80"),
            (
                "1050",
                "D-00  119.00,0.00,0.01,18.87,18.66,1.00,0.10,37.13,"
                "439.00,0.00,0.00,0.00,0.00,0.00,0.00",
            ),
            (
                "1051",
                "D-01  118.00,0.00,0.00,19.12,18.87,1.00,0.10,37.00,"
                "445.00,0.00,0.00,0.00,0.00,0.00,0.00",
            ),
            ("EDBB", "0.04"),
            ("EDBB", "0.03"),
        ]
        rows = [line.split("  ", 2) for line in replay.stdout.splitlines()]
        self.assertEqual(
            [(register, value) for _, register, value in rows],
            [(f"0x{register}", value) for register, value in expected],
        )
        self.assertEqual([stamp for stamp, _, _ in rows[-4:]], ["2988 ms"] * 3 + ["2992 ms"])

    def test_smartsolar_morning_low_power(self):
        fixture = ROOT / "tests" / "fixtures" / "smartsolar_75_15" / "morning_low_power.vmp"
        replay = execute([ROOT / "build" / ("replay" + SUFFIX), fixture])
        # Three excerpts: a 2 W peak, a Bulk charging poll and a dip below 1 W.
        # Keep fractional live power separate from the coarser trend register.
        readings = {}
        for line in replay.stdout.splitlines():
            _, register, value = line.split("  ", 2)
            readings.setdefault(register, []).append(value)
        self.assertEqual(
            readings,
            {
                "0xEDBC": ["2.00", "1.37", "1.49", "1.00", "1.40", "1.00", "0.60"],
                "0xEC8A": ["2.00"] + ["1.00"] * 7,
                "0xEDBB": ["30.82", "30.47", "29.45", "32.08", "35.16", "22.10", "22.12"],
                "0xED8D": ["18.48", "18.48", "18.46"],
                "0xED8F": ["0.00", "0.00", "0.10", "0.00", "0.00", "0.10", "0.00"],
                "0xED8C": ["0.040", "0.000", "-0.030"],
                "0xEDA9": ["18.52"] * 3,
                "0xEC89": ["0.00"] * 2,
                "0xEDAD": ["0.00"],
                "0xEDA8": ["1.00"],
                "0x0200": ["1.00"] * 2,
                "0x0202": ["0x00000002"],
                "0x0201": ["3.00"],
                "0xEDDA": ["0.00"],
                "0x0207": ["0.00"],
                "0xEDB3": ["2.00"],
            },
        )

    def test_replay_boundaries_and_errors(self):
        exe = ROOT / "build" / ("replay" + SUFFIX)
        for boundary in ["RESET\n20", "1511"]:
            data = f"10 RX 4 080319ED\n{boundary} RX 3 BB42D007\n"
            self.assertEqual(execute([exe], data).stdout, "")
        for bad in ["12 RX 3 0", "0 TX 2 ZZ", "2 RX 1 AA", "0 RX 4 FF extra"]:
            self.assertNotEqual(execute([exe], bad, check=False).returncode, 0)
