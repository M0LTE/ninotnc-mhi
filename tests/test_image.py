#!/usr/bin/env python3
"""Checks on the built flashable image and the build helpers.

Run with the final hex path, or let the default locate
firmware/build/N9600A-native-v0.4.0.hex.
"""
from __future__ import annotations

import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import build_image  # noqa: E402
import extract_bootloader  # noqa: E402
import verify_image  # noqa: E402

DEFAULT_HEX = ROOT / "firmware" / "build" / "N9600A-native-v0.4.0.hex"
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
        detected = build_image.detect_target_from_hex(cls.text)
        if detected is None:
            raise AssertionError("image lacks a unique stock bootloader signature")
        cls.target = detected
        cls.boot = detected.default_boot.read_bytes()

    def test_flashtnc_detects_target(self) -> None:
        expected = ("dsPIC33EP256GP" if self.target.key == "256gp"
                    else "dsPIC33EP512GP")
        self.assertEqual(flashtnc_scan(self.text), expected)
        # No fingerprint of the other chip family may appear.
        for line in self.lines:
            target = FLASHTNC_FINGERPRINTS.get(line.strip())
            if target is not None:
                self.assertEqual(target, expected)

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
        self.assertIn(self.target.signature_line, self.lines)
        idx = self.lines.index(self.target.signature_line)
        upper = f":02000004{self.target.signature_upper:04x}"
        self.assertTrue(self.lines[idx - 1].lower().startswith(upper))

    def test_bootloader_region_exact(self) -> None:
        for i, b in enumerate(self.boot):
            self.assertEqual(self.mem.get(self.target.hex_boot_start + i), b,
                             f"mismatch at boot offset {i}")

    def test_config_words(self) -> None:
        for idx, expected in enumerate(self.target.config_words):
            addr = (self.target.config_pc + 2 * idx) * 2
            actual = verify_image.word24_low(self.mem, addr)
            self.assertEqual(actual, expected)
            self.assertEqual(self.mem[addr + 3], 0)

    def test_reset_and_vectors(self) -> None:
        self.assertEqual(verify_image.word24(self.mem, 0), 0x040200)
        self.assertEqual(verify_image.word24(self.mem, 4), 0)
        default = verify_image.word24(self.mem, 0x12 * 2)
        for vec_pc in (0x24, 0x2A, 0x2C, 0x2E):  # T3, U1RX, U1TX, AD1
            target = verify_image.word24(self.mem, vec_pc * 2)
            self.assertNotEqual(target, default)
            self.assertNotEqual(target, 0)
            self.assertLess(target, self.target.boot_pc_start)

    def test_verify_image_clean(self) -> None:
        self.assertEqual(
            verify_image.verify(HEX_PATH, self.target.default_boot,
                                self.target.key), [])

    def test_missing_code_and_out_of_range_data(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / "altered.hex"
            for addr, reason in ((0x400, "reset target"),
                                 (verify_image.word24(self.mem, 0x24 * 2) * 2, "T3 vector")):
                mem = self.mem.copy()
                del mem[addr]
                path.write_text(build_image.emit_ihex(mem))
                self.assertIn(reason, " ".join(verify_image.verify(path)))
            path.write_text(build_image.emit_ihex(self.mem | {self.target.hex_boot_end: 0}))
            self.assertIn("beyond", " ".join(verify_image.verify(path)))

    def test_emitter_splits_records_at_address_boundary(self) -> None:
        mem = {0xffff: 1, 0x10000: 2}
        encoded = build_image.emit_ihex(mem)
        self.assertIn(build_image.make_record(0xffff, 0, b"\x01"), encoded)
        self.assertEqual(build_image.parse_ihex(encoded), mem)

    def test_application_stays_below_bootloader(self) -> None:
        # Check the lowest bootloader record is exactly at the target's
        # bootloader hex address and every application byte stays below it.
        boot_start = self.target.hex_boot_start
        self.assertEqual(min(a for a in self.mem if a >= boot_start), boot_start)
        self.assertLess(max(a for a in self.mem if a < boot_start), boot_start)

    def test_parse_rejects_bad_checksum(self) -> None:
        bad = ":020000040000fa\n:00000001ff\n"
        bad = bad.replace("fa", "fb")
        with self.assertRaises(ValueError):
            build_image.parse_ihex(bad)

    def test_parse_rejects_missing_eof(self) -> None:
        with self.assertRaises(ValueError):
            build_image.parse_ihex(":020000040000fa\n")

    def test_make_record_matches_signature(self) -> None:
        for key in ("256gp", "512gp"):
            t = build_image.TARGETS[key]
            line = build_image.make_record(
                t.hex_boot_start & 0xFFFF, 0,
                t.default_boot.read_bytes()[:16])
            self.assertEqual(line, t.signature_line)

    def test_build_rejects_overlap(self) -> None:
        # A fake app with data at the bootloader start must be refused.
        overlap_mem = {self.target.hex_app_limit + i: i for i in range(16)}
        overlap_hex = ROOT / "firmware" / "build" / ".overlap_test.hex"
        overlap_out = ROOT / "firmware" / "build" / ".overlap_out.hex"
        overlap_hex.write_text(build_image.emit_ihex(overlap_mem))
        try:
            with self.assertRaises(ValueError):
                build_image.build(overlap_hex, self.target.default_boot,
                                  overlap_out, self.target.key)
        finally:
            overlap_hex.unlink(missing_ok=True)
            overlap_out.unlink(missing_ok=True)


class TargetUnitTests(unittest.TestCase):
    def test_bootloader_blobs_pinned(self) -> None:
        for key, target in build_image.TARGETS.items():
            blob = target.default_boot.read_bytes()
            self.assertEqual(len(blob), target.expected_boot_len, key)
            import hashlib
            self.assertEqual(hashlib.sha256(blob).hexdigest(),
                             target.boot_blob_sha256)
            self.assertEqual(blob[:16].hex(), target.signature_line[9:41])

    def test_build_512_image_from_synthetic_app(self) -> None:
        target = build_image.TARGETS["512gp"]
        app_mem = {0x0: 0x00, 0x1: 0x02, 0x2: 0x04,
                   0x3: 0, 0x4: 0, 0x5: 0, 0x6: 0, 0x7: 0,
                   0x600: 0x00, 0x601: 0x03, 0x602: 0x00}

        def put_word24(mem: dict[int, int], addr: int, value: int) -> None:
            mem[addr] = value & 0xFF
            mem[addr + 1] = (value >> 8) & 0xFF
            mem[addr + 2] = (value >> 16) & 0xFF
            mem[addr + 3] = 0

        put_word24(app_mem, 0x400, 0x260001)
        put_word24(app_mem, 0x12 * 2, 0x000400)  # default interrupt
        for vec_pc in (0x24, 0x2A, 0x2C, 0x2E):
            put_word24(app_mem, vec_pc * 2, 0x000300)
        with tempfile.TemporaryDirectory() as tmp:
            app_hex = pathlib.Path(tmp) / "app.hex"
            out_hex = pathlib.Path(tmp) / "out.hex"
            app_hex.write_text(build_image.emit_ihex(app_mem))
            info = build_image.build(app_hex, target.default_boot, out_hex,
                                     "512gp")
            self.assertEqual(info["target"], "512gp")
            self.assertEqual(flashtnc_scan(out_hex.read_text()),
                             "dsPIC33EP512GP")
            self.assertEqual(verify_image.verify(out_hex), [])
            mem = build_image.parse_ihex(out_hex.read_text())
            self.assertEqual(mem[0x0], 0x00)
            for i in range(16):
                self.assertEqual(
                    mem[target.hex_boot_start + i],
                    target.default_boot.read_bytes()[i])
            # Wrong bootloader must be rejected.
            self.assertTrue(verify_image.verify(
                out_hex, build_image.TARGETS["256gp"].default_boot, "512gp"))

    def test_make_record_signature_alignment(self) -> None:
        for target in build_image.TARGETS.values():
            record = build_image.make_record(
                target.hex_boot_start & 0xFFFF, 0,
                target.default_boot.read_bytes()[:16])
            self.assertEqual(record, target.signature_line)


if __name__ == "__main__":
    # Hide the custom argv handling from unittest.
    unittest.main()
