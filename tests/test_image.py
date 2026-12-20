#!/usr/bin/env python3
"""Checks on the built flashable image and the build helpers.

Run with the final hex path, or let the default locate
firmware/build/N9600A-native-v0.2.0.hex.
"""
from __future__ import annotations

import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import build_image  # noqa: E402
import verify_image  # noqa: E402

DEFAULT_HEX = ROOT / "firmware" / "build" / "N9600A-native-v0.2.0.hex"
HEX_PATH = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith("-") else DEFAULT_HEX
if len(sys.argv) > 1 and not sys.argv[1].startswith("-"):
    del sys.argv[1]

# Exact fingerprint list copied from upstream flashtnc.py (version f, 1 May 2022).
FLASHTNC_FINGERPRINTS = {
    ":108800007a00fa0000002200000f7800c3e8a900f7": "dsPIC33EP512GP",
    ":10427c007a00fa0000002200000f7800c3e8a900c1": "dsPIC33EP256GP",
    ":10427c007a00fa00403f9800ce389000010f780089": "dsPIC33EP256GP",
    ":10427c007c00fa00503f980000002200000f7800ec": "dsPIC33EP256GP",
    ":102800007c00fa00503f980000002200000f780082": "dsPIC33EP256GP",
    ":102800002f08b000889fbe008a9fbe008c9fbe002c": "dsPIC33EP256GP",
    ":108800002f08b000889fbe008a9fbe008c9fbe00cc": "dsPIC33EP512GP",
}


def flashtnc_scan(text: str) -> str:
    target = "unknown"
    for line in text.splitlines():
        s = line.strip()
        if s in FLASHTNC_FINGERPRINTS:
            target = FLASHTNC_FINGERPRINTS[s]
            break
    return target


class ImageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.text = HEX_PATH.read_text()
        cls.lines = cls.text.splitlines()
        cls.mem = build_image.parse_ihex(cls.text)
        cls.boot = (ROOT / "bootloader" / "bootloader_256gp_v3.44.bin").read_bytes()

    def test_flashtnc_detects_256gp(self) -> None:
        self.assertEqual(flashtnc_scan(self.text), "dsPIC33EP256GP")
        # No 512GP fingerprint may appear.
        for line in self.lines:
            target = FLASHTNC_FINGERPRINTS.get(line.strip())
            if target is not None:
                self.assertEqual(target, "dsPIC33EP256GP")

    def test_canonical_format(self) -> None:
        self.assertTrue(self.lines[-1] == ":00000001ff")
        for line in self.lines:
            self.assertTrue(line.startswith(":"), line)
            raw = bytes.fromhex(line[1:])
            self.assertEqual(len(raw), raw[0] + 5)
            self.assertEqual(sum(raw) & 0xFF, 0)
        # Hex digits are lowercase, including checksums and data.
        for line in self.lines:
            self.assertEqual(line, line.lower())

    def test_signature_line_exact(self) -> None:
        self.assertIn(build_image.EP256_SIGNATURE_LINE, self.lines)
        idx = self.lines.index(build_image.EP256_SIGNATURE_LINE)
        self.assertTrue(self.lines[idx - 1].startswith(":020000040005"))

    def test_bootloader_region_exact(self) -> None:
        for i, b in enumerate(self.boot):
            self.assertEqual(self.mem.get(build_image.HEX_BOOT_START + i), b,
                             f"mismatch at boot offset {i}")

    def test_config_words(self) -> None:
        for idx, expected in enumerate(build_image.CONFIG_WORDS):
            addr = (build_image.CONFIG_PC + 2 * idx) * 2
            actual = verify_image.word24_low(self.mem, addr)
            self.assertEqual(actual, expected)
            self.assertEqual(self.mem[addr + 3], 0)

    def test_reset_and_vectors(self) -> None:
        self.assertEqual(verify_image.word24(self.mem, 0), 0x040200)
        self.assertEqual(verify_image.word24(self.mem, 4), 0)
        default = 0x00052A
        for vec_pc in (0x24, 0x2A, 0x2C, 0x2E):  # T3, U1RX, U1TX, AD1
            target = verify_image.word24(self.mem, vec_pc * 2)
            self.assertNotEqual(target, default)
            self.assertNotEqual(target, 0)
            self.assertLess(target, 0x029400)

    def test_verify_image_clean(self) -> None:
        self.assertEqual(verify_image.verify(HEX_PATH, build_image.DEFAULT_BOOT), [])

    def test_prebuilt_hex_is_in_sync(self) -> None:
        prebuilt = ROOT / "prebuilt" / "N9600A-native-v0.2.0.hex"
        if HEX_PATH.name != prebuilt.name:
            self.skipTest("running against a non-prebuilt mode image")
        if HEX_PATH.resolve() == prebuilt.resolve():
            self.skipTest("running against prebuilt file itself")
        if not prebuilt.exists():
            self.skipTest("no prebuilt image committed")
        self.assertEqual(prebuilt.read_text(), self.text,
                         "prebuilt hex is stale; run make firmware and copy it")

    def test_application_stays_below_bootloader(self) -> None:
        # The final image starts at 0. Check the lowest bootloader record is
        # exactly at hex address 0x52800 and the application region has no
        # bytes in the stock bootloader area until that point.
        self.assertEqual(min(a for a in self.mem if a >= 0x10000), 0x52800)
        self.assertLess(max(a for a in self.mem if a < 0x52800), 0x10000)

    def test_parse_rejects_bad_checksum(self) -> None:
        bad = ":020000040000fa\n:00000001ff\n"
        bad = bad.replace("fa", "fb")
        with self.assertRaises(ValueError):
            build_image.parse_ihex(bad)

    def test_parse_rejects_missing_eof(self) -> None:
        with self.assertRaises(ValueError):
            build_image.parse_ihex(":020000040000fa\n")

    def test_make_record_matches_signature(self) -> None:
        line = build_image.make_record(0x2800, 0, self.boot[:16])
        self.assertEqual(line, build_image.EP256_SIGNATURE_LINE)

    def test_build_rejects_overlap(self) -> None:
        # A fake app with data at hex address 0x52800 must be refused.
        overlap_mem = {0x52800 + i: i for i in range(16)}
        overlap_hex = ROOT / "firmware" / "build" / ".overlap_test.hex"
        overlap_out = ROOT / "firmware" / "build" / ".overlap_out.hex"
        overlap_hex.write_text(build_image.emit_ihex(overlap_mem))
        try:
            with self.assertRaises(ValueError):
                build_image.build(overlap_hex, build_image.DEFAULT_BOOT, overlap_out)
        finally:
            overlap_hex.unlink(missing_ok=True)
            overlap_out.unlink(missing_ok=True)


if __name__ == "__main__":
    # Hide the custom argv handling from unittest.
    unittest.main()
