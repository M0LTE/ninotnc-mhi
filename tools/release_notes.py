#!/usr/bin/env python3
"""Build the release-notes header with a linked table of prebuilt images.

Prints Markdown with a table linking every file in prebuilt/*.hex to its
GitHub release download URL, plus links for hello-world.wav and
SHA256SUMS. The release workflow prepends the output to GitHub's
generated release notes.
"""
from __future__ import annotations

import argparse
import os
import pathlib
import sys
from urllib.parse import quote

ROOT = pathlib.Path(__file__).resolve().parent.parent
PREBUILT = ROOT / "prebuilt"

# Exact order and descriptions for the committed firmware images. An
# unknown prebuilt file fails loudly so a new image cannot ship without a
# description in the release table.
IMAGES = {
    "N9600A-native-v0.4.0.hex": (
        "256GP",
        "1200 baud Bell 202 AFSK AX.25 mule, MHI v0.4.0"),
    "N9600A-mode0-v0.4.0.hex": (
        "256GP",
        "9600 baud GFSK AX.25 HDLC, G3RUH scrambling (NinoTNC mode 0), v0.4.0"),
    "N9600A-mode1-v0.4.0.hex": (
        "256GP",
        "19200 bit/s C4FSK, 9600 baud, IL2P+CRC (mode 1), v0.4.0"),
    "N9600A-mode2-v0.4.0.hex": (
        "256GP",
        "9600 baud GFSK, IL2P+CRC (mode 2), v0.4.0"),
    "N9600A-mode3-v0.4.0.hex": (
        "256GP",
        "9600 bit/s C4FSK, 4800 baud, IL2P+CRC (mode 3), v0.4.0"),
    "N9600A-mode4-v0.4.0.hex": (
        "256GP",
        "4800 baud GFSK, IL2P+CRC (mode 4), v0.4.0"),
    "N9600A-mode5-v0.4.0.hex": (
        "256GP",
        "3600 bit/s QPSK, 1800 baud, 1650 Hz, IL2P+CRC (mode 5), v0.4.0"),
    "N9600A-mode7-v0.4.0.hex": (
        "256GP",
        "1200 baud Bell 202 AFSK, IL2P+CRC (mode 7), v0.4.0"),
    "N9600A-mode8-v0.4.0.hex": (
        "256GP",
        "300 bit/s BPSK, 1500 Hz, IL2P+CRC (mode 8), v0.4.0"),
    "N9600A-mode9-v0.4.0.hex": (
        "256GP",
        "600 bit/s QPSK, 1500 Hz, IL2P+CRC (mode 9), v0.4.0"),
    "N9600A-mode10-v0.4.0.hex": (
        "256GP",
        "1200 bit/s BPSK, 1500 Hz, IL2P+CRC (mode 10), v0.4.0"),
    "N9600A-mode11-v0.4.0.hex": (
        "256GP",
        "2400 bit/s QPSK, 1500 Hz, IL2P+CRC (mode 11), v0.4.0"),
    "N9600A-mode12-v0.4.0.hex": (
        "256GP",
        "300 baud 1600/1800 Hz AFSK AX.25 (mode 12), v0.4.0"),
    "N9600A-mode14-v0.4.0.hex": (
        "256GP",
        "300 baud 1600/1800 Hz AFSK, IL2P+CRC (mode 14), v0.4.0"),
    "N9600A-ofdm-v0.6.0.hex": (
        "256GP",
        "Experimental OFDM-FM, adaptive formats 192-198, single Z=16 block, max datagram 31"),
    "N9600A-512-ofdm-v0.7.0.hex": (
        "512GP",
        "Experimental OFDM-FM, adaptive formats 192-198, single Z=16/Z=32 block, max datagram 80 (offline-prepared, hardware validation pending)"),
}


def build_notes(tag: str, repository: str) -> str:
    present = sorted(p.name for p in PREBUILT.glob("*.hex"))
    missing = [name for name in present if name not in IMAGES]
    if missing:
        raise SystemExit(
            "prebuilt image lacks a release description: " + ", ".join(missing))
    unexpected = [name for name in IMAGES if name not in present]
    if unexpected:
        raise SystemExit(
            "release description lists missing prebuilt image: "
            + ", ".join(unexpected))

    base = (f"https://github.com/{repository}/releases/download/"
            f"{quote(tag, safe='')}/")
    lines = [
        "## Firmware images",
        "",
        "256GP images target the dsPIC33EP256GP502 and include the stock "
        "NinoTNC v3.44 bootloader; the 512GP image targets the "
        "dsPIC33EP512GP502 and includes the stock v4.44 bootloader. All "
        "images use the common 125-count peak PWM deviation.",
        "",
        "| Image | Target | Description |",
        "|---|---|---|",
    ]
    for name in IMAGES:
        target, description = IMAGES[name]
        lines.append(f"| [{name}]({base}{name}) | {target} | {description} |")
    lines += [
        "",
        f"Also attached: [hello-world.wav]({base}hello-world.wav) (57600 Hz "
        f"AFSK hello recording) and [SHA256SUMS]({base}SHA256SUMS) for all "
        "release assets.",
    ]
    return "\n".join(lines) + "\n"


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--tag", required=True, help="release tag, for example v0.7.0")
    ap.add_argument("--repository", default=os.environ.get(
        "GITHUB_REPOSITORY", "M0LTE/ninotnc-mhi"),
        help="GitHub owner/repo")
    args = ap.parse_args(argv)
    sys.stdout.write(build_notes(args.tag, args.repository))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
