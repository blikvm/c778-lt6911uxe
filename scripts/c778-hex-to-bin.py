#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Convert Intel HEX into the raw LT6911UXE payload, reserving 0x7fff for CRC."""
import argparse
from pathlib import Path

PAYLOAD_LIMIT = 0x7FFF


def convert(text):
    image = bytearray(b"\xff" * PAYLOAD_LIMIT)
    occupied = set()
    base = 0
    end = 0
    eof = False
    for line_number, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line:
            continue
        try:
            if eof or not line.startswith(":") or any(c.isspace() for c in line):
                raise ValueError("unexpected record")
            record = bytes.fromhex(line[1:])
            if len(record) < 5 or len(record) != record[0] + 5 or sum(record) & 255:
                raise ValueError("record length or checksum mismatch")
            address = int.from_bytes(record[1:3], "big")
            kind, payload = record[3], record[4:-1]
            if kind == 0:
                start = base + address
                stop = start + len(payload)
                if stop > PAYLOAD_LIMIT or address + len(payload) > 0x10000:
                    raise ValueError("data outside the firmware payload area")
                if occupied.intersection(range(start, stop)):
                    raise ValueError("overlapping data")
                occupied.update(range(start, stop))
                image[start:stop] = payload
                end = max(end, stop)
            elif kind == 1 and address == 0 and not payload:
                eof = True
            elif kind in (2, 4) and address == 0 and len(payload) == 2:
                base = int.from_bytes(payload, "big") << (4 if kind == 2 else 16)
            else:
                raise ValueError(f"unsupported or malformed record type {kind}")
        except ValueError as error:
            raise ValueError(f"line {line_number}: {error}") from error
    if not eof or 0 not in occupied or not set(range(0x1003, 0x1007)) <= occupied:
        raise ValueError("missing EOF, image start or LT6911UXE version field")
    return image[:end]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("hex", type=Path)
    parser.add_argument("bin", type=Path)
    args = parser.parse_args()
    try:
        result = convert(args.hex.read_text(encoding="ascii"))
        with args.bin.open("xb") as output:
            output.write(result)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
