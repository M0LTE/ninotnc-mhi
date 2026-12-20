#!/usr/bin/env python3
"""Build the flashable N9600A image: application + stock bootloader + config.

The application is compiled and linked below PC 0x029400. This script parses
its Intel HEX, overlays the stock NinoTNC bootloader and configuration words
region (PC 0x029400..0x02AFFB, stored as bootloader_256gp_v3.44.bin), and
emits canonical 16-byte-per-record lowercase Intel HEX.

Lowercase matters: flashtnc.py classifies the target chip by searching for
the exact text line :102800002f08b000889fbe008a9fbe008c9fbe002c (the first
16 bytes of the 256GP bootloader). Uppercase hex digits would not match.
"""
from __future__ import annotations

import argparse
import hashlib
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
DEFAULT_BOOT = ROOT / "bootloader" / "bootloader_256gp_v3.44.bin"

# Program-memory (PC) layout of the dsPIC33EP256GP502 NinoTNC image.
# Intel HEX addresses are 2 bytes per PC address (24-bit instruction in a
# 32-bit slot: low 16 bits, high 8 bits, 0x00 pad).
BOOT_PC_START = 0x029400
BOOT_PC_END = 0x02AFFC          # exclusive; includes the six config words
HEX_BOOT_START = BOOT_PC_START * 2
HEX_BOOT_END = BOOT_PC_END * 2
HEX_APP_LIMIT = HEX_BOOT_START
EXPECTED_BOOT_LEN = HEX_BOOT_END - HEX_BOOT_START  # 14328 bytes

BOOT_BLOB_SHA256 = "73b848db829b66edc6326ea76050db63ed3a53eb01e9ec8ecb412a4a63b6fbce"

# flashtnc.py fingerprints. The first is the 256GP bootloader line present
# in every v3.x image and in our final image.
EP256_SIGNATURE_LINE = ":102800002f08b000889fbe008a9fbe008c9fbe002c"

CONFIG_PC = 0x02AFF0
CONFIG_WORDS = (0xFFCF, 0xFFEF, 0xFFF9, 0xFF39, 0xFF7B, 0xFFFFFF)
CONFIG_NAMES = ("FICD", "FPOR", "FWDT", "FOSC", "FOSCSEL", "FGS")


def parse_ihex(text: str) -> dict[int, int]:
    """Parse Intel HEX into {linear_byte_address: byte}. Checks checksums."""
    mem: dict[int, int] = {}
    upper = 0
    saw_eof = False
    lines = [line.strip() for line in text.splitlines() if line.strip()]
    for lineno, line in enumerate(lines, 1):
        if saw_eof:
            raise ValueError(f"line {lineno}: data after EOF record")
        if not line.startswith(":"):
            raise ValueError(f"line {lineno}: record does not start with ':'")
        try:
            raw = bytes.fromhex(line[1:])
        except ValueError as exc:
            raise ValueError(f"line {lineno}: not valid hex") from exc
        if len(raw) < 5 or len(raw) != raw[0] + 5:
            raise ValueError(f"line {lineno}: bad record length")
        if sum(raw) & 0xFF:
            raise ValueError(f"line {lineno}: bad checksum")
        length = raw[0]
        offset = (raw[1] << 8) | raw[2]
        rectype = raw[3]
        data = raw[4:4 + length]
        if rectype == 0:
            for i, b in enumerate(data):
                addr = upper + offset + i
                if addr in mem and mem[addr] != b:
                    raise ValueError(f"line {lineno}: overlapping data at 0x{addr:x}")
                mem[addr] = b
        elif rectype == 1:
            if length != 0:
                raise ValueError(f"line {lineno}: EOF record has data")
            saw_eof = True
        elif rectype == 2:
            if length != 2:
                raise ValueError(f"line {lineno}: bad extended segment record")
            upper = ((data[0] << 8) | data[1]) << 4
        elif rectype == 4:
            if length != 2:
                raise ValueError(f"line {lineno}: bad extended linear record")
            upper = ((data[0] << 8) | data[1]) << 16
        else:
            raise ValueError(f"line {lineno}: unsupported record type {rectype}")
    if not saw_eof:
        raise ValueError("missing :00000001ff EOF record")
    return mem


def make_record(addr16: int, rectype: int, data: bytes) -> str:
    body = bytes([len(data), (addr16 >> 8) & 0xFF, addr16 & 0xFF, rectype]) + data
    checksum = (-sum(body)) & 0xFF
    return ":" + (body + bytes([checksum])).hex().lower()


def emit_ihex(mem: dict[int, int]) -> str:
    """Emit canonical lowercase Intel HEX, 16-byte records, ascending addresses."""
    addrs = sorted(mem)
    if not addrs:
        raise ValueError("empty image")
    lines: list[str] = []
    current_upper: int | None = None
    i = 0
    n = len(addrs)
    while i < n:
        start = addrs[i]
        # Collect one contiguous run starting at start, at most 16 bytes.
        run = [mem[start]]
        j = i + 1
        while j < n and addrs[j] == start + len(run) and len(run) < 16:
            run.append(mem[addrs[j]])
            j += 1
        upper = (start >> 16) & 0xFFFF
        if upper != current_upper:
            lines.append(make_record(0, 4, bytes([(upper >> 8) & 0xFF, upper & 0xFF])))
            current_upper = upper
        lines.append(make_record(start & 0xFFFF, 0, bytes(run)))
        i = j
    lines.append(":00000001ff")
    return "\n".join(lines) + "\n"


def load_and_check_bootloader(path: pathlib.Path) -> bytes:
    blob = path.read_bytes()
    if len(blob) != EXPECTED_BOOT_LEN:
        raise ValueError(
            f"bootloader blob {path} is {len(blob)} bytes, expected {EXPECTED_BOOT_LEN}")
    digest = hashlib.sha256(blob).hexdigest()
    if digest != BOOT_BLOB_SHA256:
        raise ValueError(
            f"bootloader blob SHA-256 {digest} does not match expected {BOOT_BLOB_SHA256}")
    # Check the config words embedded at the end of the blob.
    for idx, expected in enumerate(CONFIG_WORDS):
        off = (CONFIG_PC + 2 * idx) * 2 - HEX_BOOT_START
        actual = blob[off] | (blob[off + 1] << 8) | (blob[off + 2] << 16)
        if actual != expected:
            raise ValueError(
                f"config word {CONFIG_NAMES[idx]} in blob is 0x{actual:06x}, "
                f"expected 0x{expected:06x}")
    return blob


def build(app_hex: pathlib.Path, boot_bin: pathlib.Path, out_hex: pathlib.Path) -> dict:
    app_mem = parse_ihex(app_hex.read_text())
    if not app_mem:
        raise ValueError("application hex is empty")

    # Application must stay below the bootloader region.
    bad = [a for a in app_mem if a >= HEX_APP_LIMIT]
    if bad:
        raise ValueError(
            f"application hex has {len(bad)} bytes at or above 0x{HEX_APP_LIMIT:x} "
            f"(lowest 0x{min(bad):x}); it would overlap the bootloader")
    blob = load_and_check_bootloader(boot_bin)
    final = dict(app_mem)
    for i, b in enumerate(blob):
        final[HEX_BOOT_START + i] = b

    text = emit_ihex(final)
    lines = text.splitlines()
    if EP256_SIGNATURE_LINE not in lines:
        raise AssertionError(
            "final image lacks the exact flashtnc 256GP signature line; "
            "check bootloader placement and 16-byte record alignment")
    # Sanity: the signature record must be the data record at 0x0005:2800.
    sig_index = lines.index(EP256_SIGNATURE_LINE)
    if sig_index == 0 or not lines[sig_index - 1].lower().startswith(":020000040005"):
        raise AssertionError("signature line is not under extended address 0x0005")

    out_hex.parent.mkdir(parents=True, exist_ok=True)
    out_hex.write_text(text)

    app_addrs = sorted(app_mem)
    return {
        "app_bytes": len(app_mem),
        "app_min": app_addrs[0],
        "app_max": app_addrs[-1] + 1,
        "boot_bytes": len(blob),
        "total_bytes": len(final),
        "hex_lines": len(lines),
        "signature_line": lines[sig_index],
        "signature_line_number": sig_index + 1,
    }


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("app_hex", type=pathlib.Path, help="XC16 application hex")
    ap.add_argument("-b", "--bootloader", type=pathlib.Path, default=DEFAULT_BOOT,
                    help="stock bootloader+config blob")
    ap.add_argument("-o", "--output", type=pathlib.Path, required=True,
                    help="output flashable Intel HEX")
    args = ap.parse_args(argv)
    try:
        info = build(args.app_hex, args.bootloader, args.output)
    except Exception as exc:  # noqa: BLE001 - CLI error reporting
        print(f"error: {exc}", file=sys.stderr)
        return 1
    print(f"wrote {args.output}")
    print(f"  app: {info['app_bytes']} bytes, hex addresses "
          f"0x{info['app_min']:x}..0x{info['app_max']:x}")
    print(f"  bootloader+config region: {info['boot_bytes']} bytes "
          f"(PC 0x{BOOT_PC_START:06x}..0x{BOOT_PC_END - 1:06x})")
    print(f"  total: {info['total_bytes']} bytes, {info['hex_lines']} hex lines")
    print(f"  flashtnc 256GP signature at line {info['signature_line_number']}: "
          f"{info['signature_line']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
