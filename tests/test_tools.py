#!/usr/bin/env python3
"""Host tests for tools/kiss_demo.py helpers (no serial port needed)."""
from __future__ import annotations

import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import kiss_demo  # noqa: E402


class KissDemoTests(unittest.TestCase):
    def test_hello_frame_matches_firmware_layout(self) -> None:
        frame = kiss_demo.build_ui_frame("CQ", 0, "HELLO", 0, b"hello world")
        expected = bytes.fromhex(
            "86 a2 40 40 40 40 e0 "
            "90 8a 98 98 9e 40 61 "
            "03 f0 "
            "68 65 6c 6c 6f 20 77 6f 72 6c 64")
        self.assertEqual(frame, expected)

    def test_bootloader_frame(self) -> None:
        self.assertEqual(kiss_demo.kiss_encode(0x0D, bytes([0x37])),
                         bytes.fromhex("c0 0d 37 c0"))

    def test_kiss_roundtrip_and_escapes(self) -> None:
        payload = bytes([0xC0, 0xDB, 0x00, 0xDC, 0xDD, 0x7E])
        wire = kiss_demo.kiss_encode(0x00, payload)
        # FEND -> DB DC, FESC -> DB DD
        self.assertIn(bytes([0xDB, 0xDC]), wire)
        self.assertIn(bytes([0xDB, 0xDD]), wire)
        dec = kiss_demo.KissDecoder()
        frames = []
        # Feed one byte at a time, with leading FENDs.
        for b in bytes([0xC0, 0xC0]) + wire:
            frames.extend(dec.feed(bytes([b])))
        self.assertEqual(frames, [(0x00, payload)])

    def test_kiss_invalid_escape_drops_frame(self) -> None:
        dec = kiss_demo.KissDecoder()
        good = kiss_demo.kiss_encode(0x0B, b"ok")
        bad = bytes([0xC0, 0x00, 0x41, 0xDB, 0x11, 0xC0])
        frames = dec.feed(bad + good)
        self.assertEqual(frames, [(0x0B, b"ok")])

    def test_getall_request(self) -> None:
        self.assertEqual(kiss_demo.kiss_encode(kiss_demo.CMD_GETALL, b"\x00"),
                         bytes.fromhex("c0 0b 00 c0"))

    def test_describe_frame(self) -> None:
        frame = kiss_demo.build_ui_frame("CQ", 0, "HELLO", 0, b"hello world")
        self.assertEqual(kiss_demo.describe_frame(frame), "HELLO>CQ: hello world")

    def test_ssid_and_padding(self) -> None:
        frame = kiss_demo.build_ui_frame("A", 3, "B2", 15, b"x")
        # dest: 'A', five spaces, SSID byte C=1 SSID=3 ext=0
        self.assertEqual(frame[0], ord("A") << 1)
        self.assertEqual(frame[1:6], b"\x40" * 5)
        self.assertEqual(frame[6], 0xE0 | (3 << 1))
        # src: 'B2', four spaces, SSID 15, C=0 ext=1
        self.assertEqual(frame[13], 0x61 | (15 << 1))
        self.assertEqual(kiss_demo.describe_frame(frame), "B2-15>A-3: x")


if __name__ == "__main__":
    unittest.main()
