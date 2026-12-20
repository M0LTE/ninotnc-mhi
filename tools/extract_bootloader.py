#!/usr/bin/env python3
"""Extract the stock NinoTNC 256GP bootloader + config region from a stock hex.

Source image: N9600A-v3-44.hex from https://github.com/ninocarrillo/flashtnc
(upstream SHA-256 2df3405029bc349689d6ac91199b5ccc3ba80fca10a3a293f946c726f0fb94a9).

The extracted binary covers hex byte addresses 0x52800..0x55ff7 inclusive,
which is program addresses 0x029400..0x02affb: the resident bootloader
(0x029400..0x02afeb), eight erased bytes at 0x02afec..0x02afef that the
stock hex does not specify (written here as 0xff), and the six config words
at 0x02aff0..0x02affb.
"""
from __future__ import annotations

import argparse
import hashlib
import pathlib
import sys

from build_image import (
    BOOT_BLOB_SHA256,
    EXPECTED_BOOT_LEN,
    HEX_BOOT_END,
    HEX_BOOT_START,
    parse_ihex,
)

UPSTREAM_SHA256 = "2df3405029bc349689d6ac91199b5ccc3ba80fca10a3a293f946c726f0fb94a9"
UPSTREAM_URL = "https://raw.githubusercontent.com/ninocarrillo/flashtnc/master/N9600A-v3-44.hex"


def extract(upstream_hex: pathlib.Path, out_bin: pathlib.Path) -> tuple[str, bytes]:
    raw = upstream_hex.read_bytes()
    digest = hashlib.sha256(raw).hexdigest()
    if digest != UPSTREAM_SHA256:
        raise ValueError(
            f"unexpected upstream hex SHA-256 {digest}; expected {UPSTREAM_SHA256}")
    mem = parse_ihex(raw.decode("ascii"))
    blob = bytes(mem.get(a, 0xFF) for a in range(HEX_BOOT_START, HEX_BOOT_END))
    if len(blob) != EXPECTED_BOOT_LEN:
        raise AssertionError("bad extracted length")
    blob_digest = hashlib.sha256(blob).hexdigest()
    if blob_digest != BOOT_BLOB_SHA256:
        raise AssertionError(
            f"extracted blob SHA-256 {blob_digest} != expected {BOOT_BLOB_SHA256}")
    out_bin.parent.mkdir(parents=True, exist_ok=True)
    out_bin.write_bytes(blob)
    return blob_digest, blob


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("upstream_hex", type=pathlib.Path,
                    help="stock N9600A-v3-44.hex")
    ap.add_argument("-o", "--output", type=pathlib.Path, required=True)
    args = ap.parse_args(argv)
    try:
        digest, blob = extract(args.upstream_hex, args.output)
    except Exception as exc:  # noqa: BLE001
        print(f"error: {exc}", file=sys.stderr)
        return 1
    print(f"wrote {args.output} ({len(blob)} bytes), sha256 {digest}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
