# SPDX-License-Identifier: GPL-2.0-only
import importlib.util
from pathlib import Path
import unittest

SCRIPT = Path(__file__).resolve().parents[1] / "scripts/c778-hex-to-bin.py"
SPEC = importlib.util.spec_from_file_location("c778_hex", SCRIPT)
HEX = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(HEX)


def record(address, kind, payload=b""):
    data = bytes([len(payload)]) + address.to_bytes(2, "big") + bytes([kind]) + payload
    return ":" + (data + bytes([-sum(data) & 255])).hex()


class FirmwareHexTests(unittest.TestCase):
    header = record(0, 0, b"\x02\x12\x34")
    version = record(0x1003, 0, bytes.fromhex("26120801"))
    eof = record(0, 1)

    def test_sparse_input_preserves_addresses_and_erased_bytes(self):
        image = HEX.convert("\n".join((self.version, self.header, self.eof)))
        self.assertEqual(image[:3], b"\x02\x12\x34")
        self.assertEqual(image[3:0x1003], b"\xff" * 0x1000)
        self.assertEqual(image[0x1003:], bytes.fromhex("26120801"))

    def test_corrupt_checksum_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "checksum"):
            HEX.convert("\n".join((self.header[:-2] + "00", self.version, self.eof)))

    def test_overlapping_data_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "overlapping"):
            HEX.convert("\n".join((self.header, self.header, self.version, self.eof)))

    def test_crc_slot_is_reserved(self):
        with self.assertRaisesRegex(ValueError, "outside"):
            HEX.convert("\n".join((self.header, self.version, record(0x7FFF, 0, b"\xb1"), self.eof)))

    def test_missing_eof_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "missing EOF"):
            HEX.convert("\n".join((self.header, self.version)))
