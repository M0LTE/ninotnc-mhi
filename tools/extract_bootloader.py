#!/usr/bin/env python3
"""Extract the stock NinoTNC bootloader + config region from a stock hex.

Two stock images from https://github.com/ninocarrillo/flashtnc are pinned:

- 256gp: N9600A-v3-44.hex, SHA-256
  2df3405029bc349689d6ac91199b5ccc3ba80fca10a3a293f946c726f0fb94a9.
  The extracted binary covers hex byte addresses 0x52800..0x55ff7
  inclusive, program addresses 0x029400..0x02affb: the resident bootloader
  (0x029400..0x02afeb), eight erased bytes at 0x02afec..0x02afef that the
  stock hex does not specify (written here as 0xff), and six config words
  at 0x02aff0..0x02affb.
- 512gp: N9600A-v4-44.hex, SHA-256
  07de6a89ab1b330a259f83753e7c2621f9a7c59c33f563bb37ce35deee17cb03.
  The extracted binary covers hex byte addresses 0xa8800..0xaaff7
  inclusive, program addresses 0x054400..0x0557fb: the resident bootloader
  (0x054400..0x0557eb), eight erased bytes at 0x0557ec..0x0557ef, and six
  config words at 0x0557f0..0x0557fb.
"""
from __future__ import annotations

import argparse
import hashlib
import pathlib
import sys

from build_image import (
    DEFAULT_TARGET,
    TARGETS,
    parse_ihex,
    resolve_target,
)

UPSTREAM = {
    "256gp": {
        "sha256": "2df3405029bc349689d6ac91199b5ccc3ba80fca10a3a293f946c726f0fb94a9",
        "url": "https://raw.githubusercontent.com/ninocarrillo/flashtnc/master/N9600A-v3-44.hex",
    },
    "512gp": {
        "sha256": "07de6a89ab1b330a259f83753e7c2621f9a7c59c33f563bb37ce35deee17cb03",
        "url": "https://raw.githubusercontent.com/ninocarrillo/flashtnc/master/N9600A-v4-44.hex",
    },
}

# Backwards-compatible 256GP constants.
UPSTREAM_SHA256 = UPSTREAM["256gp"]["sha256"]
UPSTREAM_URL = UPSTREAM["256gp"]["url"]


def extract(upstream_hex: pathlib.Path, out_bin: pathlib.Path,
            target: str | None = None) -> tuple[str, bytes]:
    t = resolve_target(target or DEFAULT_TARGET)
    info = UPSTREAM[t.key]
    raw = upstream_hex.read_bytes()
    digest = hashlib.sha256(raw).hexdigest()
    if digest != info["sha256"]:
        raise ValueError(
            f"unexpected upstream hex SHA-256 {digest}; expected {info['sha256']}")
    mem = parse_ihex(raw.decode("ascii"))
    blob = bytes(mem.get(a, 0xFF) for a in range(t.hex_boot_start, t.hex_boot_end))
    if len(blob) != t.expected_boot_len:
        raise AssertionError("bad extracted length")
    blob_digest = hashlib.sha256(blob).hexdigest()
    if blob_digest != t.boot_blob_sha256:
        raise AssertionError(
            f"extracted blob SHA-256 {blob_digest} != expected {t.boot_blob_sha256}")
    out_bin.parent.mkdir(parents=True, exist_ok=True)
    out_bin.write_bytes(blob)
    return blob_digest, blob


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("upstream_hex", type=pathlib.Path,
                    help="stock N9600A-v3-44.hex (256gp) or N9600A-v4-44.hex (512gp)")
    ap.add_argument("-o", "--output", type=pathlib.Path, required=True)
    ap.add_argument("-t", "--target", choices=sorted(TARGETS),
                    default=DEFAULT_TARGET)
    args = ap.parse_args(argv)
    try:
        target = resolve_target(args.target)
        digest, blob = extract(args.upstream_hex, args.output, target.key)
    except Exception as exc:  # noqa: BLE001
        print(f"error: {exc}", file=sys.stderr)
        return 1
    print(f"wrote {args.output} ({len(blob)} bytes, {target.short}), sha256 {digest}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
