"""Filter VMP1 log records and reassemble packets without copying ESPHome metadata."""

import argparse
import re
import sys
from collections.abc import Iterable, Iterator
from dataclasses import dataclass
from pathlib import Path

ANSI = re.compile(r"\x1b\[[0-9;]*m")
CHUNK = re.compile(r"(\d{1,8}) (\d{1,6}) (TX|RX) ([234]) (\d{1,3})/(\d{1,3}) ([A-Fa-f0-9]{2,96})")


@dataclass(frozen=True)
class Packet:
    index: int
    ms: int
    direction: str
    channel: int
    data: bytes

    def line(self) -> str:
        return f"{self.ms} {self.direction} {self.channel} {self.data.hex().upper()}"


def packets(lines: Iterable[str]) -> Iterator[Packet | None]:
    """Yield complete events. None marks a stream boundary."""
    last_index = None
    last_time = 0
    pending = None
    payload = bytearray()
    for number, line in enumerate(lines, start=1):
        _, marker, record = ANSI.sub("", line).partition("VMP1 ")
        if not marker:
            continue
        record = record.strip()
        if record in {"BEGIN", "END", "RESET"}:
            if pending is not None:
                raise ValueError(f"line {number}: incomplete packet at session boundary")
            last_index = None
            last_time = 0
            yield None
            continue
        match = CHUNK.fullmatch(record)
        if not match:
            raise ValueError(f"line {number}: malformed capture record")
        seq, stamp, direction, channel, start, total, hex_data = match.groups()
        index, ms, offset, length = map(int, (seq, stamp, start, total))
        if not (1 <= length <= 512 and index > 0 and last_time <= ms <= 120000):
            raise ValueError(f"line {number}: invalid packet size, sequence or timestamp")
        key = (index, ms, direction, int(channel), length)
        if pending is None:
            if last_index is not None and index != last_index + 1:
                raise ValueError(f"line {number}: missing or duplicate packet")
            pending = key
        if key != pending or offset != len(payload) or len(hex_data) % 2:
            raise ValueError(f"line {number}: incomplete or overlapping chunks")
        payload.extend(bytes.fromhex(hex_data))
        if len(payload) > length:
            raise ValueError(f"line {number}: extra bytes in packet")
        if len(payload) == length:
            yield Packet(index, ms, direction, int(channel), bytes(payload))
            pending = None
            last_index, last_time = index, ms
            payload.clear()
    if pending is not None:
        raise ValueError("truncated final packet")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", help="ESPHome log file or - for stdin")
    parser.add_argument("-o", "--output", type=Path, help="new .vmp file (default stdout)")
    args = parser.parse_args()
    try:
        if args.log == "-":
            events = list(packets(sys.stdin))
        else:
            with open(args.log, encoding="utf-8-sig", errors="replace") as source:
                events = list(packets(source))
        count = sum(event is not None for event in events)
        if not count:
            raise ValueError("no VMP1 packets found")
        text = "".join((event.line() if event else "RESET") + "\n" for event in events)
        if args.output:
            args.output.parent.mkdir(exist_ok=True, parents=True)
            with args.output.open("x", encoding="ascii") as output:
                output.write(text)
        else:
            sys.stdout.write(text)
        print(f"{count} packets. Payloads may contain private data.", file=sys.stderr)
        return 0
    except (OSError, ValueError) as error:
        print(f"Capture error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
