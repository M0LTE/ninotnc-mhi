#!/usr/bin/env python3
"""Host-side KISS helper for the NinoTNC "hello world" modem.

Requires pyserial only when a serial port is opened:
    pip install pyserial

Examples:
    python3 kiss_demo.py --port /dev/ttyACM0 --getall
    python3 kiss_demo.py --port /dev/ttyACM0 --getver
    python3 kiss_demo.py --port /dev/ttyACM0 --send-hello
    python3 kiss_demo.py --port /dev/ttyACM0 --monitor 30
"""
from __future__ import annotations

import argparse
import sys
import time

FEND = 0xC0
FESC = 0xDB
TFEND = 0xDC
TFESC = 0xDD

CMD_DATA = 0x00
CMD_GETVER = 0x08
CMD_GETALL = 0x0B
REPLY_TYPE = 0xE0


def kiss_encode(frame_type: int, payload: bytes = b"") -> bytes:
    out = bytearray([FEND, frame_type])
    for b in payload:
        if b == FEND:
            out += bytes([FESC, TFEND])
        elif b == FESC:
            out += bytes([FESC, TFESC])
        else:
            out.append(b)
    out.append(FEND)
    return bytes(out)


class KissDecoder:
    """Incremental KISS frame decoder."""

    def __init__(self) -> None:
        self._buf = bytearray()
        self._in_frame = False
        self._escaped = False
        self._overflow = False
        self.frames = 0

    def reset(self) -> None:
        self._buf.clear()
        self._in_frame = False
        self._escaped = False
        self._overflow = False

    def feed(self, data: bytes) -> list[tuple[int, bytes]]:
        frames: list[tuple[int, bytes]] = []
        for b in data:
            if b == FEND:
                if self._in_frame and not self._escaped and not self._overflow and self._buf:
                    frames.append((self._buf[0], bytes(self._buf[1:])))
                    self.frames += 1
                self.reset()
                continue
            if not self._in_frame:
                self._in_frame = True
                self._escaped = False
                self._overflow = False
                self._buf.clear()
            if self._escaped:
                self._escaped = False
                if b == TFEND:
                    b = FEND
                elif b == TFESC:
                    b = FESC
                else:
                    self._overflow = True
                    continue
            elif b == FESC:
                self._escaped = True
                continue
            if len(self._buf) >= 1024:
                self._overflow = True
                continue
            self._buf.append(b)
        return frames


def encode_call(call: str, ssid: int, crh: bool, last: bool) -> bytes:
    base = (call.upper() + "      ")[:6]
    out = bytearray((ord(c) << 1) & 0xFE for c in base)
    ssid_byte = 0x60 | ((ssid & 0x0F) << 1)
    if crh:
        ssid_byte |= 0x80
    if last:
        ssid_byte |= 0x01
    out.append(ssid_byte)
    return bytes(out)


def build_ui_frame(dest: str, dest_ssid: int, src: str, src_ssid: int,
                   info: bytes) -> bytes:
    """Build an AX.25 UI frame without FCS (as KISS carries it)."""
    dest_field = encode_call(dest, dest_ssid, crh=True, last=False)
    src_field = encode_call(src, src_ssid, crh=False, last=True)
    return dest_field + src_field + bytes([0x03, 0xF0]) + info


def _decode_call(field: bytes) -> str:
    chars = []
    for b in field[:6]:
        c = (b >> 1) & 0x7F
        chars.append(chr(c) if 0x20 <= c < 0x7F else "?")
    call = "".join(chars).rstrip()
    ssid = (field[6] >> 1) & 0x0F
    return call if ssid == 0 else f"{call}-{ssid}"


def describe_frame(frame: bytes) -> str:
    if len(frame) < 16:
        return f"short frame ({len(frame)} bytes): {frame.hex()}"
    dest = _decode_call(frame[0:7])
    src = _decode_call(frame[7:14])
    control = frame[14]
    pid = frame[15]
    info = frame[16:]
    if control == 0x03 and pid == 0xF0:
        try:
            text = info.decode("ascii")
            printable = all(32 <= ord(c) < 127 for c in text)
        except UnicodeDecodeError:
            printable = False
            text = ""
        if printable:
            return f"{src}>{dest}: {text}"
        return f"{src}>{dest}: UI PID=0x{pid:02x} info={info.hex()}"
    return (f"{src}>{dest}: control=0x{control:02x} pid=0x{pid:02x} "
            f"info={info.hex()}")


def _open_port(port: str, timeout: float):
    try:
        import serial  # type: ignore
    except ImportError as exc:  # pragma: no cover - depends on environment
        raise SystemExit("pyserial is required: pip install pyserial") from exc
    return serial.Serial(port, baudrate=57600, bytesize=8, parity="N",
                         stopbits=1, timeout=timeout, xonxoff=False, rtscts=False)


def _drain(ser, decoder: KissDecoder, seconds: float, show_replies: bool = False) -> list[tuple[int, bytes]]:
    deadline = time.monotonic() + seconds
    collected: list[tuple[int, bytes]] = []
    while time.monotonic() < deadline:
        chunk = ser.read(ser.in_waiting or 1)
        if chunk:
            for ftype, payload in decoder.feed(chunk):
                collected.append((ftype, payload))
                if show_replies:
                    _print_frame(ftype, payload)
    return collected


def _print_frame(ftype: int, payload: bytes) -> None:
    if ftype == REPLY_TYPE:
        try:
            text = payload.decode("ascii")
        except UnicodeDecodeError:
            text = payload.hex()
        print(f"reply(0x{ftype:02x}): {text}")
    elif (ftype & 0x0F) == CMD_DATA and (ftype & 0xF0) == 0:
        print(f"rx(0x{ftype:02x}): {describe_frame(payload)}")
    else:
        print(f"kiss(0x{ftype:02x}) {len(payload)} bytes: {payload.hex()}")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True, help="serial device, e.g. /dev/ttyACM0")
    ap.add_argument("--getver", action="store_true", help="KISS GETVER (0x08)")
    ap.add_argument("--getall", action="store_true", help="KISS GETALL (0x0B)")
    ap.add_argument("--send-hello", action="store_true",
                    help="send AX.25 UI HELLO>CQ 'hello world'")
    ap.add_argument("--send-info", metavar="TEXT",
                    help="send AX.25 UI frame with this info text")
    ap.add_argument("--dest", default="CQ", help="destination callsign (default CQ)")
    ap.add_argument("--src", default="M0LTE", help="source callsign (default M0LTE)")
    ap.add_argument("--monitor", type=float, metavar="SECONDS",
                    help="listen and print KISS data/reply frames")
    ap.add_argument("--bootloader", action="store_true",
                    help="send KISS 0x0D 0x37 and print the raw bootloader reply")
    args = ap.parse_args(argv)

    ser = _open_port(args.port, 0.2)
    dec = KissDecoder()
    try:
        time.sleep(0.1)
        _drain(ser, dec, 0.1)

        if args.getver:
            ser.write(kiss_encode(CMD_GETVER, b"\x00"))
            got = _drain(ser, dec, 1.5, show_replies=True)
            if not got:
                print("no reply to GETVER", file=sys.stderr)
                return 1

        if args.getall:
            ser.write(kiss_encode(CMD_GETALL, b"\x00"))
            got = _drain(ser, dec, 1.5, show_replies=True)
            if not got:
                print("no reply to GETALL", file=sys.stderr)
                return 1

        if args.send_hello:
            frame = build_ui_frame("CQ", 0, "HELLO", 0, b"hello world")
            ser.write(kiss_encode(CMD_DATA, frame))
            print(f"sent {len(frame)} byte AX.25 frame: HELLO>CQ: hello world")

        if args.send_info is not None:
            frame = build_ui_frame(args.dest, 0, args.src, 0,
                                   args.send_info.encode("utf-8"))
            ser.write(kiss_encode(CMD_DATA, frame))
            print(f"sent {len(frame)} byte AX.25 frame: "
                  f"{args.dest.upper()}>{args.src.upper()}: {args.send_info}")

        if args.bootloader:
            ser.reset_input_buffer()
            ser.write(kiss_encode(0x0D, bytes([0x37])))
            time.sleep(0.5)
            raw = ser.read(ser.in_waiting or 1)
            print(f"raw bootloader reply: {raw!r}")

        if args.monitor is not None:
            print(f"monitoring for {args.monitor:g} s ...")
            _drain(ser, dec, args.monitor, show_replies=True)

        # Allow queued transmissions to finish before closing the port.
        if args.send_hello or args.send_info is not None:
            _drain(ser, dec, 0.2)
    finally:
        ser.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
