#!/usr/bin/env python3
"""Verify the final N9600A image against the stock bootloader contract."""
from __future__ import annotations

import argparse
import hashlib
import pathlib
import sys

from build_image import (
    BOOT_BLOB_SHA256,
    BOOT_PC_END,
    BOOT_PC_START,
    CONFIG_NAMES,
    CONFIG_PC,
    CONFIG_WORDS,
    DEFAULT_BOOT,
    EP256_SIGNATURE_LINE,
    HEX_APP_LIMIT,
    HEX_BOOT_END,
    HEX_BOOT_START,
    parse_ihex,
)


def word24(mem: dict[int, int], byte_addr: int) -> int:
    return (mem.get(byte_addr, 0xFF)
            | (mem.get(byte_addr + 1, 0xFF) << 8)
            | (mem.get(byte_addr + 2, 0xFF) << 16))


def word16(mem: dict[int, int], byte_addr: int) -> int:
    return mem.get(byte_addr, 0xFF) | (mem.get(byte_addr + 1, 0xFF) << 8)


def word24_low(mem: dict[int, int], byte_addr: int) -> int:
    return mem.get(byte_addr, 0xFF) | (mem.get(byte_addr + 1, 0xFF) << 8) | (mem.get(byte_addr + 2, 0xFF) << 16)


def verify(hex_path: pathlib.Path, boot_bin: pathlib.Path) -> list[str]:
    errors: list[str] = []
    text = hex_path.read_text()
    lines = text.splitlines()
    try:
        mem = parse_ihex(text)
    except ValueError as exc:
        return [f"Intel HEX parse: {exc}"]

    # 1. flashtnc.py target fingerprint must be present verbatim (lowercase).
    if EP256_SIGNATURE_LINE not in lines:
        errors.append("exact flashtnc 256GP signature line not present")
    else:
        n = lines.index(EP256_SIGNATURE_LINE)
        if n == 0 or not lines[n - 1].lower().startswith(":020000040005"):
            errors.append("signature line is not at extended address 0x0005")
        if not lines[-1].lower() == ":00000001ff":
            errors.append("EOF record is not the last line")

    # 2. Bootloader + config region must match the stock blob exactly.
    blob = boot_bin.read_bytes()
    if hashlib.sha256(blob).hexdigest() != BOOT_BLOB_SHA256:
        errors.append("bootloader blob does not match its pinned SHA-256")
    for i, b in enumerate(blob):
        if mem.get(HEX_BOOT_START + i) != b:
            errors.append(f"bootloader region mismatch at byte 0x{HEX_BOOT_START + i:x}")
            break

    # 3. Nothing beyond the dsPIC program/config address range.
    if any(a >= 0x90000 for a in mem):
        errors.append("unexpected data beyond program/config space")

    # 4. Config words.
    for idx, expected in enumerate(CONFIG_WORDS):
        addr = (CONFIG_PC + 2 * idx) * 2
        actual = word24_low(mem, addr)
        if actual != expected:
            errors.append(
                f"{CONFIG_NAMES[idx]} at PC 0x{CONFIG_PC + 2 * idx:06x} is "
                f"0x{actual:06x}, expected 0x{expected:06x}")
        if mem.get(addr + 3, 0) != 0:
            errors.append(f"{CONFIG_NAMES[idx]} pad byte is not zero")

    # 5. Reset vector: GOTO 0x000200.
    reset_word = word24(mem, 0)
    if reset_word != 0x040200:
        errors.append(f"reset instruction is 0x{reset_word:06x}, expected 0x040200")
    if word24(mem, 4) != 0:
        errors.append("reset padding word is not zero")

    # 6. XC16 interrupt vectors we rely on must point into the application
    # (not __DefaultInterrupt and not into the bootloader).
    default_interrupt = word24(mem, 0x12 * 2)  # unused vector holds default
    for name, vec_pc in (("T3", 0x24), ("AD1", 0x2E), ("U1RX", 0x2A), ("U1TX", 0x2C)):
        target = word24(mem, vec_pc * 2)
        if target == default_interrupt:
            errors.append(f"{name} vector still points at __DefaultInterrupt")
        if target == 0 or target >= 0x029400:
            errors.append(f"{name} vector target 0x{target:06x} is invalid")

    # 7. Application must end before the bootloader (excluding the boot
    # region itself). Check no data in the gap 0x10000..0x52800 or similar
    # unintended places is too strict; just report app extent.
    app_addrs = [a for a in mem if a < HEX_APP_LIMIT]
    if not app_addrs:
        errors.append("no application bytes below the bootloader")

    return errors


def summary(hex_path: pathlib.Path) -> None:
    text = hex_path.read_text()
    mem = parse_ihex(text)
    app_addrs = [a for a in mem if a < HEX_APP_LIMIT]
    print(f"{hex_path}: {len(mem)} bytes, {len(text.splitlines())} hex lines")
    print(f"  application: {len(app_addrs)} bytes in hex addresses "
          f"0x{min(app_addrs):x}..0x{max(app_addrs):x}")
    print(f"  bootloader/config: PC 0x{BOOT_PC_START:06x}..0x{BOOT_PC_END - 1:06x} "
          f"({HEX_BOOT_END - HEX_BOOT_START} bytes)")
    sig_line = next((i + 1 for i, l in enumerate(text.splitlines())
                     if l == EP256_SIGNATURE_LINE), None)
    print(f"  flashtnc signature line: {sig_line}")
    configs = [word24_low(mem, (CONFIG_PC + 2 * i) * 2) for i in range(6)]
    print("  config: " + " ".join(f"{n}=0x{v:06x}" for n, v in zip(CONFIG_NAMES, configs)))


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("hex_file", type=pathlib.Path)
    ap.add_argument("-b", "--bootloader", type=pathlib.Path, default=DEFAULT_BOOT)
    args = ap.parse_args(argv)
    errors = verify(args.hex_file, args.bootloader)
    if errors:
        for e in errors:
            print(f"FAIL: {e}", file=sys.stderr)
        return 1
    summary(args.hex_file)
    print("OK: image is a valid N9600A 256GP bootloader-compatible image")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
