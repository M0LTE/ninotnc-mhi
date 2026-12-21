#!/usr/bin/env python3
"""Flash a NinoTNC over the native host protocol or the stock KISS escape.

Usage:
    python3 tools/ninotnc_flash.py <hexfile> <serial-port> [--baud 57600] [--legacy]

Default path (native host protocol):
    1. Validate and classify the HEX file, then open the port at 57600 8N1.
    2. HELLO / HELLO_ACK handshake.
    3. Send ENTER_BOOTLOADER (0x2b), wait for its transport ACK and the
       bootloader's raw 'K'.
    4. Send 'V' and read the one-letter bootloader version (lowercase means
       dsPIC33EP256GP, uppercase means dsPIC33EP512GP).
    5. Check the target matches the bootloader.
    6. Send Intel HEX lines, the first line character by character with 100 ms
       per character, and check K/Z/F/N/X after each line.

--legacy path (stock flashtnc.py recovery sequence):
    Drain the input, probe with 'R' for a stranded bootloader, otherwise send
    three payload-less GETALL frames (C0 0B C0), then the raw bootloader entry
    bytes C0 0D 37 C0, and wait for 'K'. Then the same version, target and line
    transfer as above.
"""
from __future__ import annotations

import argparse
import pathlib
import sys
import time
from typing import Callable, Optional

try:
    from . import build_image, ninotnc_host as host
except ImportError:  # running as a script from tools/
    import build_image
    import ninotnc_host as host


EP256 = "dsPIC33EP256GP"
EP512 = "dsPIC33EP512GP"

# Exact fingerprint list copied from upstream flashtnc.py (version f, 1 May 2022).
FLASHTNC_FINGERPRINTS = {
    ":108800007a00fa0000002200000f7800c3e8a900f7": EP512,
    ":10427c007a00fa0000002200000f7800c3e8a900c1": EP256,
    ":10427c007a00fa00403f9800ce389000010f780089": EP256,
    ":10427c007c00fa00503f980000002200000f7800ec": EP256,
    ":102800007c00fa00503f980000002200000f780082": EP256,
    ":102800002f08b000889fbe008a9fbe008c9fbe002c": EP256,
    ":108800002f08b000889fbe008a9fbe008c9fbe00cc": EP512,
}

EOF_RECORD = ":00000001ff"
LEGACY_ENTRY = b"\xC0\x0D\x37\xC0"
LEGACY_GETALL = b"\xC0\x0B\xC0"
LEGACY_PROBE = b"R"

FIRST_LINE_DELAY = 0.1
BOOTLOADER_READY_TIMEOUT = 15.0
VERSION_TIMEOUT = 5.0
RESPONSE_TIMEOUT = 10.0
PROBE_TIMEOUT = 5.0


class FlashError(Exception):
    """Flashing failed or the target could not be entered."""


def classify_hex_text(text: str) -> str:
    """Return the flashtnc target chip name from the hex file text."""
    return classify_hex_lines(text.splitlines())


def classify_hex_lines(lines: list[str]) -> str:
    matches = {FLASHTNC_FINGERPRINTS[line.strip()] for line in lines
               if line.strip() in FLASHTNC_FINGERPRINTS}
    if len(matches) > 1:
        raise ValueError("conflicting chip fingerprints")
    return next(iter(matches), "unknown")


def validate_hex_lines(lines: list[str], expected: str | None = None) -> str:
    """Validate the actual transfer before sending bootloader commands."""
    if not lines or any(not line or any(c.isspace() for c in line) for line in lines):
        raise ValueError("empty or whitespace-containing hex record")
    mem = build_image.parse_ihex("\n".join(lines))
    target = classify_hex_lines(lines)
    if target == "unknown" or (expected is not None and target != expected):
        raise ValueError("unknown or mismatched hex target")
    profile = build_image.TARGETS["256gp" if target == EP256 else "512gp"]
    if any(a >= profile.hex_boot_end for a in mem):
        raise ValueError("data beyond target program/config space")
    if any(a not in mem for a in range(8)) or all(mem[i] == 0xFF for i in range(3)):
        raise ValueError("missing reset vector")
    if profile.signature_line in lines:
        signature = bytes.fromhex(profile.signature_line[9:41])
        if any(mem.get(profile.hex_boot_start + i) != b for i, b in enumerate(signature)):
            raise ValueError("misplaced bootloader fingerprint")
        entry = [mem.get(0x400 + i) for i in range(3)]
        if None in entry or entry == [0xFF] * 3:
            raise ValueError("missing application entry")
    return target


def load_hex_lines(path: pathlib.Path | str) -> list[str]:
    """Read and validate a flashable ASCII Intel HEX file."""
    text = pathlib.Path(path).read_text(encoding="ascii")
    lines = [line for line in text.splitlines() if line]
    validate_hex_lines(lines)
    return lines


def chip_from_bootloader_version(version_letter: str) -> str:
    """Lowercase bootloader letter means EP256, uppercase means EP512."""
    if len(version_letter) != 1:
        raise FlashError(f"invalid bootloader version reply {version_letter!r}")
    if "a" <= version_letter <= "z":
        return EP256
    if "A" <= version_letter <= "Z":
        return EP512
    raise FlashError(f"unsupported bootloader version letter {version_letter!r}")


class RawChannel:
    """Buffered raw byte channel over a host transport."""

    def __init__(self, transport, initial: bytes = b"") -> None:
        self.transport = host.coerce_transport(transport)
        self._buf = bytearray(initial)

    def write(self, data: bytes) -> None:
        self.transport.write(data)

    def read_byte(self, timeout: float) -> bytes:
        deadline = time.monotonic() + max(0.0, timeout)
        while not self._buf:
            remaining = deadline - time.monotonic()
            if remaining <= 0.0:
                return b""
            chunk = self.transport.read(256, remaining)
            if chunk:
                self._buf.extend(chunk)
        value = self._buf[0]
        del self._buf[0]
        return bytes([value])

    def drain(self, quiet: float = 0.05, total: float = 2.0) -> int:
        """Discard input until quiet seconds pass with no new bytes."""
        start = time.monotonic()
        deadline = start + max(0.0, total)
        count = 0
        while True:
            if self._buf:
                count += len(self._buf)
                self._buf.clear()
            now = time.monotonic()
            if now >= deadline:
                break
            wait = min(max(0.0, quiet), deadline - now)
            chunk = self.transport.read(256, wait)
            if not chunk:
                break
            count += len(chunk)
        return count


def wait_for_bootloader_k(channel: RawChannel, timeout: float) -> bool:
    """Wait for the bootloader's raw 'K' ready byte."""
    deadline = time.monotonic() + timeout
    while True:
        remaining = deadline - time.monotonic()
        if remaining <= 0.0:
            return False
        byte = channel.read_byte(remaining)
        if not byte:
            return False
        if byte == b"K":
            return True


def read_version_reply(channel: RawChannel, timeout: float = VERSION_TIMEOUT) -> str:
    """Read the one-letter version reply after a V command, skipping K prompts."""
    deadline = time.monotonic() + timeout
    while True:
        remaining = deadline - time.monotonic()
        if remaining <= 0.0:
            raise FlashError("no bootloader version reply to V")
        byte = channel.read_byte(remaining)
        if not byte:
            continue
        if byte == b"K" or byte == b"\r" or byte == b"\n":
            continue
        try:
            letter = byte.decode("ascii")
        except UnicodeDecodeError as exc:
            raise FlashError("non-ASCII bootloader version reply") from exc
        if not (("a" <= letter <= "z") or ("A" <= letter <= "Z")):
            continue
        return letter


def read_bootloader_version(channel: RawChannel, timeout: float = VERSION_TIMEOUT) -> str:
    """Send 'V' and return the one-letter bootloader version."""
    channel.write(b"V")
    return read_version_reply(channel, timeout)


def send_hex_lines(
    channel: RawChannel,
    lines: list[str],
    *,
    first_line_delay: float = FIRST_LINE_DELAY,
    response_timeout: float = RESPONSE_TIMEOUT,
    progress: Optional[Callable[[int, int], None]] = None,
    sleep: Callable[[float], None] = time.sleep,
) -> int:
    """Send hex lines and check the per-line bootloader response."""
    if not lines:
        raise FlashError("hex file has no lines")
    if lines[-1].lower() != EOF_RECORD:
        raise FlashError(f"hex file does not end with {EOF_RECORD} EOF record")
    total = len(lines)
    for index, line in enumerate(lines):
        try:
            data = line.encode("ascii") + b"\n"
        except UnicodeEncodeError as exc:
            raise FlashError(f"line {index + 1}: non-ASCII hex record") from exc
        if index == 0:
            for value in data:
                channel.write(bytes([value]))
                if first_line_delay > 0.0:
                    sleep(first_line_delay)
        else:
            channel.write(data)
        reply = channel.read_byte(response_timeout)
        if not reply:
            raise FlashError(f"no response from bootloader after line {index + 1}")
        if reply[0] > 0x7F:
            raise FlashError(
                f"non-ASCII bootloader response after line {index + 1}: {reply!r}")
        response = chr(reply[0])
        is_last = index == total - 1
        if response == "K":
            if is_last:
                raise FlashError("bootloader acknowledged EOF with K, expected Z")
        elif response == "Z":
            if not is_last:
                raise FlashError(
                    f"bootloader rebooted early after line {index + 1} of {total}")
            if progress is not None:
                progress(index + 1, total)
            return index + 1
        elif response == "F":
            raise FlashError("bootloader reported flash failure (F)")
        elif response == "N":
            raise FlashError(
                f"bootloader reported line checksum error (N) at line {index + 1}")
        elif response == "X":
            raise FlashError(
                f"bootloader reported invalid character (X) at line {index + 1}")
        else:
            raise FlashError(
                f"unexpected bootloader response {response!r} after line {index + 1}")
        if progress is not None:
            progress(index + 1, total)
    raise FlashError("bootloader did not signal completion")


def _bootloader_stage(
    channel: RawChannel,
    lines: list[str],
    target_hex: str,
    *,
    version_timeout: float = VERSION_TIMEOUT,
    response_timeout: float = RESPONSE_TIMEOUT,
    first_line_delay: float = FIRST_LINE_DELAY,
    progress: Optional[Callable[[int, int], None]] = None,
    log: Callable[[str], None] = print,
    version_letter: Optional[str] = None,
) -> int:
    letter = version_letter
    if letter is None:
        letter = read_bootloader_version(channel, version_timeout)
    chip = chip_from_bootloader_version(letter)
    log(f"bootloader version: {letter} ({chip})")
    if chip != target_hex:
        try:
            channel.write(b"R")
        except Exception:
            pass
        raise FlashError(
            f"chip mismatch: bootloader reports {chip}, hex file targets {target_hex}")
    log(f"target matches hex file: {chip}; starting transfer")
    started = time.monotonic()
    count = send_hex_lines(
        channel,
        lines,
        first_line_delay=first_line_delay,
        response_timeout=response_timeout,
        progress=progress,
    )
    elapsed = time.monotonic() - started
    log(f"wrote {count} hex lines in {elapsed:.1f} s")
    return count


def flash_native(
    port,
    lines: list[str],
    target_hex: str,
    *,
    client_name: str = "ninotnc_flash",
    hello_timeout: float = 2.0,
    entry_timeout: float = 2.0,
    boot_timeout: float = BOOTLOADER_READY_TIMEOUT,
    version_timeout: float = VERSION_TIMEOUT,
    response_timeout: float = RESPONSE_TIMEOUT,
    first_line_delay: float = FIRST_LINE_DELAY,
    progress: Optional[Callable[[int, int], None]] = None,
    log: Callable[[str], None] = print,
) -> int:
    """Enter the bootloader through the native protocol and flash lines."""
    lines = list(lines)
    validate_hex_lines(lines, target_hex)
    transport = host.coerce_transport(port)
    session = host.HostSession(transport, client_name=client_name)
    ack = session.handshake(timeout=hello_timeout)
    log(f"connected: {ack.modem_name} firmware {ack.fw_version}")
    leftover = session.enter_bootloader(timeout=entry_timeout)
    log("ENTER_BOOTLOADER acknowledged")
    channel = RawChannel(transport, initial=leftover)
    version_letter: Optional[str] = None
    if wait_for_bootloader_k(channel, boot_timeout):
        log("bootloader ready")
    else:
        # Some serial states lose the bootloader's ready K. Probe with V
        # rather than failing: a real bootloader answers one letter.
        log("no K seen; probing bootloader with V")
        channel.write(b"V")
        try:
            version_letter = read_version_reply(channel, version_timeout)
        except FlashError as exc:
            raise FlashError("did not receive K from bootloader") from exc
        log("bootloader ready (version probe)")
    return _bootloader_stage(
        channel,
        lines,
        target_hex,
        version_timeout=version_timeout,
        response_timeout=response_timeout,
        first_line_delay=first_line_delay,
        progress=progress,
        log=log,
        version_letter=version_letter,
    )


def flash_legacy(
    port,
    lines: list[str],
    target_hex: str,
    *,
    drain_quiet: float = 0.05,
    drain_total: float = 15.0,
    probe_timeout: float = PROBE_TIMEOUT,
    getall_delay: float = 0.5,
    boot_timeout: float = BOOTLOADER_READY_TIMEOUT,
    version_timeout: float = VERSION_TIMEOUT,
    response_timeout: float = RESPONSE_TIMEOUT,
    first_line_delay: float = FIRST_LINE_DELAY,
    progress: Optional[Callable[[int, int], None]] = None,
    log: Callable[[str], None] = print,
    sleep: Callable[[float], None] = time.sleep,
) -> int:
    """Use the stock flashtnc sequence to enter the bootloader and flash."""
    lines = list(lines)
    validate_hex_lines(lines, target_hex)
    transport = host.coerce_transport(port)
    channel = RawChannel(transport)

    log("flushing serial input")
    discarded = channel.drain(quiet=drain_quiet, total=drain_total)
    if discarded:
        log(f"discarded {discarded} input bytes")

    log("probing for stranded bootloader")
    channel.write(LEGACY_PROBE)
    probe_reply = channel.read_byte(probe_timeout)
    stranded = probe_reply == b"K"
    if stranded:
        log("found stranded bootloader")
    else:
        log("sending GETALL flush frames")
        for _ in range(3):
            channel.write(LEGACY_GETALL)
            if getall_delay > 0.0:
                sleep(getall_delay)
            channel.drain(quiet=min(0.02, max(0.0, drain_quiet)), total=1.0)
        channel.drain(quiet=min(0.02, max(0.0, drain_quiet)), total=1.0)
        log("starting TNC reflash mode")
        channel.write(LEGACY_ENTRY)
        if not wait_for_bootloader_k(channel, boot_timeout):
            raise FlashError("bootloader mode not detected after C0 0D 37 C0")
        log("TNC entered bootloader mode")

    return _bootloader_stage(
        channel,
        lines,
        target_hex,
        version_timeout=version_timeout,
        response_timeout=response_timeout,
        first_line_delay=first_line_delay,
        progress=progress,
        log=log,
    )


def _progress_printer(total: int, log: Callable[[str], None] = print) -> Callable[[int, int], None]:
    state = {"last": 0}

    def progress(count: int, total_lines: int) -> None:
        if count == total_lines or count - state["last"] >= 1000:
            log(f"lines written: {count}/{total_lines}")
            state["last"] = count

    return progress


def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("hexfile", type=pathlib.Path, help="Intel HEX image to flash")
    parser.add_argument("serial_port", help="serial device, e.g. /dev/ttyACM0")
    parser.add_argument("--baud", type=int, default=host.DEFAULT_BAUD,
                        help=f"serial baud rate (default {host.DEFAULT_BAUD})")
    parser.add_argument("--legacy", action="store_true",
                        help="use the stock KISS escape sequence instead of native ENTER_BOOTLOADER")
    args = parser.parse_args(argv)

    try:
        lines = load_hex_lines(args.hexfile)
        target = classify_hex_lines(lines)
        if target == "unknown":
            raise FlashError("unknown hex file target (no flashtnc fingerprint)")
    except (OSError, ValueError, FlashError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    print(f"hex file: {args.hexfile} ({len(lines)} lines), target {target}")

    try:
        transport = host.SerialTransport(args.serial_port, args.baud)
    except Exception as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    print(f"opened {args.serial_port} at {args.baud} baud")

    progress = _progress_printer(len(lines))
    try:
        if args.legacy:
            print("using legacy KISS recovery entry")
            flash_legacy(transport, lines, target, progress=progress, log=print)
        else:
            print("using native host protocol entry")
            flash_native(transport, lines, target, progress=progress, log=print)
    except (FlashError, host.TransportError, host.ProtocolError, TimeoutError,
            OSError, RuntimeError, ValueError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    finally:
        try:
            transport.close()
        except Exception:
            pass
    print("flash successful")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
