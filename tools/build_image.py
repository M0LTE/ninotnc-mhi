#!/usr/bin/env python3
"""Build the flashable N9600A image: application + stock bootloader + config.

Two stock bootloader targets are supported:

- 256gp (default): dsPIC33EP256GP502, NinoTNC v3.44 bootloader at
  PC 0x029400..0x02affb, stored as bootloader_256gp_v3.44.bin.
- 512gp: dsPIC33EP512GP502, NinoTNC v4.44 bootloader at
  PC 0x54400..0x557fb, stored as bootloader_512gp_v4.44.bin.

The application is compiled and linked below the target's bootloader. This
script parses its Intel HEX, overlays the stock bootloader and configuration
words region, and emits canonical 16-byte-per-record lowercase Intel HEX.

Lowercase matters: flashtnc.py classifies the target chip by searching for
one of seven exact text lines, including the first 16 bytes of each stock
bootloader. Uppercase hex digits would not match.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent


@dataclass(frozen=True)
class Target:
    key: str
    chip: str
    short: str
    boot_file: str
    boot_pc_start: int
    boot_pc_end: int          # exclusive; includes the six config words
    config_pc: int
    config_words: tuple[int, ...]
    config_names: tuple[str, ...]
    boot_blob_sha256: str
    signature_line: str
    signature_upper: int

    @property
    def default_boot(self) -> pathlib.Path:
        return ROOT / "bootloader" / self.boot_file

    @property
    def hex_boot_start(self) -> int:
        return self.boot_pc_start * 2

    @property
    def hex_boot_end(self) -> int:
        return self.boot_pc_end * 2

    @property
    def hex_app_limit(self) -> int:
        return self.hex_boot_start

    @property
    def expected_boot_len(self) -> int:
        return self.hex_boot_end - self.hex_boot_start


CONFIG_NAMES = ("FICD", "FPOR", "FWDT", "FOSC", "FOSCSEL", "FGS")
CONFIG_WORDS = (0xFFCF, 0xFFEF, 0xFFF9, 0xFF39, 0xFF7B, 0xFFFFFF)

TARGETS = {
    "256gp": Target(
        key="256gp",
        chip="dsPIC33EP256GP502",
        short="256GP",
        boot_file="bootloader_256gp_v3.44.bin",
        boot_pc_start=0x029400,
        boot_pc_end=0x02AFFC,
        config_pc=0x02AFF0,
        config_words=CONFIG_WORDS,
        config_names=CONFIG_NAMES,
        boot_blob_sha256=(
            "73b848db829b66edc6326ea76050db63ed3a53eb01e9ec8ecb412a4a63b6fbce"),
        signature_line=":102800002f08b000889fbe008a9fbe008c9fbe002c",
        signature_upper=0x0005,
    ),
    "512gp": Target(
        key="512gp",
        chip="dsPIC33EP512GP502",
        short="512GP",
        boot_file="bootloader_512gp_v4.44.bin",
        boot_pc_start=0x054400,
        boot_pc_end=0x0557FC,
        config_pc=0x0557F0,
        config_words=CONFIG_WORDS,
        config_names=CONFIG_NAMES,
        boot_blob_sha256=(
            "fe6cb6a473b7e4ef58625bdc893ae8c936cbce429b8440a3aab57221939d7c66"),
        signature_line=":108800002f08b000889fbe008a9fbe008c9fbe00cc",
        signature_upper=0x000A,
    ),
}

TARGET_ALIASES = {
    "256": "256gp",
    "256gp": "256gp",
    "512": "512gp",
    "512gp": "512gp",
}

DEFAULT_TARGET = "256gp"
DEFAULT_BOOT = TARGETS[DEFAULT_TARGET].default_boot

# Backwards-compatible 256GP module constants used by older callers/tests.
BOOT_PC_START = TARGETS["256gp"].boot_pc_start
BOOT_PC_END = TARGETS["256gp"].boot_pc_end
HEX_BOOT_START = TARGETS["256gp"].hex_boot_start
HEX_BOOT_END = TARGETS["256gp"].hex_boot_end
HEX_APP_LIMIT = TARGETS["256gp"].hex_app_limit
EXPECTED_BOOT_LEN = TARGETS["256gp"].expected_boot_len
BOOT_BLOB_SHA256 = TARGETS["256gp"].boot_blob_sha256
EP256_SIGNATURE_LINE = TARGETS["256gp"].signature_line
EP512_SIGNATURE_LINE = TARGETS["512gp"].signature_line
CONFIG_PC = TARGETS["256gp"].config_pc


def resolve_target(target: str | Target | None) -> Target:
    if isinstance(target, Target):
        return target
    key = DEFAULT_TARGET if target is None else target.lower()
    try:
        return TARGETS[TARGET_ALIASES[key]]
    except KeyError as exc:
        raise ValueError(f"unknown target {target!r}; use 256gp or 512gp") from exc


def detect_target_from_hex(text: str) -> Target | None:
    """Return the target whose exact flashtnc signature line is present."""
    lines = set(text.splitlines())
    matches = [t for t in TARGETS.values() if t.signature_line in lines]
    if len(matches) == 1:
        return matches[0]
    return None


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
        if any(c.isspace() for c in line):
            raise ValueError(f"line {lineno}: whitespace inside record")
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
        if rectype != 0 and offset:
            raise ValueError(f"line {lineno}: non-zero control record offset")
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
    if addrs[0] < 0 or addrs[-1] > 0xFFFFFFFF:
        raise ValueError("address outside 32-bit Intel HEX range")
    while i < n:
        start = addrs[i]
        # Collect one contiguous run starting at start, at most 16 bytes.
        run = [mem[start]]
        j = i + 1
        while (j < n and addrs[j] == start + len(run) and len(run) < 16
               and addrs[j] >> 16 == start >> 16):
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


def load_and_check_bootloader(path: pathlib.Path,
                              target: str | Target | None = None) -> bytes:
    t = resolve_target(target)
    blob = path.read_bytes()
    if len(blob) != t.expected_boot_len:
        raise ValueError(
            f"bootloader blob {path} is {len(blob)} bytes, expected {t.expected_boot_len}")
    digest = hashlib.sha256(blob).hexdigest()
    if digest != t.boot_blob_sha256:
        raise ValueError(
            f"bootloader blob SHA-256 {digest} does not match expected "
            f"{t.boot_blob_sha256} for {t.short}")
    # Check the config words embedded at the end of the blob.
    for idx, expected in enumerate(t.config_words):
        off = (t.config_pc + 2 * idx) * 2 - t.hex_boot_start
        actual = blob[off] | (blob[off + 1] << 8) | (blob[off + 2] << 16)
        if actual != expected:
            raise ValueError(
                f"config word {t.config_names[idx]} in blob is 0x{actual:06x}, "
                f"expected 0x{expected:06x}")
    return blob


def build(app_hex: pathlib.Path, boot_bin: pathlib.Path, out_hex: pathlib.Path,
          target: str | Target | None = None) -> dict:
    t = resolve_target(target)
    app_mem = parse_ihex(app_hex.read_text())
    if not app_mem:
        raise ValueError("application hex is empty")

    # Application must stay below the bootloader region.
    bad = [a for a in app_mem if a >= t.hex_app_limit]
    if bad:
        raise ValueError(
            f"application hex has {len(bad)} bytes at or above 0x{t.hex_app_limit:x} "
            f"(lowest 0x{min(bad):x}); it would overlap the {t.short} bootloader")
    blob = load_and_check_bootloader(boot_bin, t)
    final = dict(app_mem)
    for i, b in enumerate(blob):
        final[t.hex_boot_start + i] = b

    text = emit_ihex(final)
    lines = text.splitlines()
    if t.signature_line not in lines:
        raise AssertionError(
            f"final image lacks the exact flashtnc {t.short} signature line; "
            "check bootloader placement and 16-byte record alignment")
    # Sanity: the signature record must sit right under the expected upper record.
    sig_index = lines.index(t.signature_line)
    upper_prefix = f":02000004{t.signature_upper:04x}"
    if sig_index == 0 or not lines[sig_index - 1].lower().startswith(upper_prefix):
        raise AssertionError(
            f"signature line is not under extended address 0x{t.signature_upper:04x}")

    out_hex.parent.mkdir(parents=True, exist_ok=True)
    out_hex.write_text(text)

    app_addrs = sorted(app_mem)
    return {
        "target": t.key,
        "chip": t.chip,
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
    ap.add_argument("-b", "--bootloader", type=pathlib.Path, default=None,
                    help="stock bootloader+config blob (target default if omitted)")
    ap.add_argument("-o", "--output", type=pathlib.Path, required=True,
                    help="output flashable Intel HEX")
    ap.add_argument("-t", "--target", choices=sorted(TARGETS), default=DEFAULT_TARGET,
                    help="target chip/bootloader profile")
    args = ap.parse_args(argv)
    try:
        target = resolve_target(args.target)
        boot = args.bootloader if args.bootloader is not None else target.default_boot
        info = build(args.app_hex, boot, args.output, target)
    except Exception as exc:  # noqa: BLE001 - CLI error reporting
        print(f"error: {exc}", file=sys.stderr)
        return 1
    print(f"wrote {args.output} ({info['target']}, {info['chip']})")
    print(f"  app: {info['app_bytes']} bytes, hex addresses "
          f"0x{info['app_min']:x}..0x{info['app_max']:x}")
    print(f"  bootloader+config region: {info['boot_bytes']} bytes "
          f"(PC 0x{target.boot_pc_start:06x}..0x{target.boot_pc_end - 1:06x})")
    print(f"  total: {info['total_bytes']} bytes, {info['hex_lines']} hex lines")
    print(f"  flashtnc {target.short} signature at line "
          f"{info['signature_line_number']}: {info['signature_line']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
