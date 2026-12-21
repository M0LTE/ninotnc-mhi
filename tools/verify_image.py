#!/usr/bin/env python3
"""Verify the final N9600A image against the stock bootloader contract."""
from __future__ import annotations

import argparse
import hashlib
import pathlib
import sys

from build_image import (
    TARGETS,
    Target,
    detect_target_from_hex,
    parse_ihex,
    resolve_target,
)


def word24(mem: dict[int, int], byte_addr: int) -> int:
    return (mem.get(byte_addr, 0xFF)
            | (mem.get(byte_addr + 1, 0xFF) << 8)
            | (mem.get(byte_addr + 2, 0xFF) << 16))


def word16(mem: dict[int, int], byte_addr: int) -> int:
    return mem.get(byte_addr, 0xFF) | (mem.get(byte_addr + 1, 0xFF) << 8)


def word24_low(mem: dict[int, int], byte_addr: int) -> int:
    return mem.get(byte_addr, 0xFF) | (mem.get(byte_addr + 1, 0xFF) << 8) | (mem.get(byte_addr + 2, 0xFF) << 16)


def verify(hex_path: pathlib.Path, boot_bin: pathlib.Path | None = None,
           target: str | Target | None = None) -> list[str]:
    errors: list[str] = []
    text = hex_path.read_text()
    lines = text.splitlines()
    try:
        mem = parse_ihex(text)
    except ValueError as exc:
        return [f"Intel HEX parse: {exc}"]

    if target is None:
        t = detect_target_from_hex(text)
        if t is None:
            return ["no unique stock bootloader signature line found"]
    else:
        t = resolve_target(target)
    if boot_bin is None:
        boot_bin = t.default_boot

    # 1. flashtnc.py target fingerprint must be present verbatim (lowercase).
    if t.signature_line not in lines:
        errors.append(f"exact flashtnc {t.short} signature line not present")
    else:
        n = lines.index(t.signature_line)
        upper_prefix = f":02000004{t.signature_upper:04x}"
        if n == 0 or not lines[n - 1].lower().startswith(upper_prefix):
            errors.append(
                f"signature line is not at extended address 0x{t.signature_upper:04x}")
        if not lines[-1].lower() == ":00000001ff":
            errors.append("EOF record is not the last line")

    # 2. Bootloader + config region must match the stock blob exactly.
    blob = boot_bin.read_bytes()
    if hashlib.sha256(blob).hexdigest() != t.boot_blob_sha256:
        errors.append("bootloader blob does not match its pinned SHA-256")
    for i, b in enumerate(blob):
        if mem.get(t.hex_boot_start + i) != b:
            errors.append(
                f"bootloader region mismatch at byte 0x{t.hex_boot_start + i:x}")
            break

    # 3. Nothing beyond the dsPIC program/config address range.
    if any(a >= t.hex_boot_end for a in mem):
        errors.append("unexpected data beyond program/config space")

    # 4. Config words.
    for idx, expected in enumerate(t.config_words):
        addr = (t.config_pc + 2 * idx) * 2
        actual = word24_low(mem, addr)
        if actual != expected:
            errors.append(
                f"{t.config_names[idx]} at PC 0x{t.config_pc + 2 * idx:06x} is "
                f"0x{actual:06x}, expected 0x{expected:06x}")
        if mem.get(addr + 3, 0) != 0:
            errors.append(f"{t.config_names[idx]} pad byte is not zero")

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
        target_pc = word24(mem, vec_pc * 2)
        if target_pc == default_interrupt:
            errors.append(f"{name} vector still points at __DefaultInterrupt")
        if (target_pc < 0x200 or target_pc >= t.boot_pc_start or target_pc % 2
                or any(target_pc * 2 + i not in mem for i in range(3))):
            errors.append(f"{name} vector target 0x{target_pc:06x} is invalid")

    # The reset and interrupt vectors alone are not an application.
    if any(0x400 + i not in mem for i in range(3)) or word24(mem, 0x400) == 0xFFFFFF:
        errors.append("missing application instruction at reset target PC 0x000200")

    return errors


def summary(hex_path: pathlib.Path, target: str | Target | None = None) -> None:
    text = hex_path.read_text()
    mem = parse_ihex(text)
    t = resolve_target(target) if target is not None else detect_target_from_hex(text)
    if t is None:
        raise ValueError("no unique stock bootloader signature line found")
    app_addrs = [a for a in mem if a < t.hex_app_limit]
    print(f"{hex_path}: {len(mem)} bytes, {len(text.splitlines())} hex lines "
          f"({t.key}, {t.chip})")
    print(f"  application: {len(app_addrs)} bytes in hex addresses "
          f"0x{min(app_addrs):x}..0x{max(app_addrs):x}")
    print(f"  bootloader/config: PC 0x{t.boot_pc_start:06x}..0x{t.boot_pc_end - 1:06x} "
          f"({t.hex_boot_end - t.hex_boot_start} bytes)")
    sig_line = next((i + 1 for i, l in enumerate(text.splitlines())
                     if l == t.signature_line), None)
    print(f"  flashtnc signature line: {sig_line}")
    configs = [word24_low(mem, (t.config_pc + 2 * i) * 2) for i in range(6)]
    print("  config: " + " ".join(f"{n}=0x{v:06x}" for n, v in zip(t.config_names, configs)))


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("hex_file", type=pathlib.Path)
    ap.add_argument("-b", "--bootloader", type=pathlib.Path, default=None)
    ap.add_argument("-t", "--target", choices=sorted(TARGETS), default=None,
                    help="target chip/bootloader profile (auto-detected if omitted)")
    args = ap.parse_args(argv)
    text = args.hex_file.read_text()
    target = resolve_target(args.target) if args.target is not None else detect_target_from_hex(text)
    if target is None:
        print("FAIL: no unique stock bootloader signature line found", file=sys.stderr)
        return 1
    boot = args.bootloader if args.bootloader is not None else target.default_boot
    errors = verify(args.hex_file, boot, target)
    if errors:
        for e in errors:
            print(f"FAIL: {e}", file=sys.stderr)
        return 1
    summary(args.hex_file, target)
    print(f"OK: image is a valid N9600A {target.short} bootloader-compatible image")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
