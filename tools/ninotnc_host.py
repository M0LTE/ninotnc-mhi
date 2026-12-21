#!/usr/bin/env python3
"""Host library and CLI for the NinoTNC native host wire format.

Pure Python standard library for framing, session logic and parsing. pyserial
is imported only when a real serial port is opened.

Frame on the wire:
    0x00 + COBS(header + payload + CRC-16/X.25) + 0x00

Header (9 bytes, little endian):
    version=1, type, seq u16, ack u16, flags u8=0, len u16

The session is reliable stop-and-wait in both directions. The host sends
reliable requests with sequence numbers starting at 1, expects modem reliable
messages starting at 1, acknowledges every accepted reliable modem frame,
retransmits unacknowledged requests after 400 ms by default and sends PING
heartbeats every 1000 ms when idle.

Examples:
    python3 tools/ninotnc_host.py --port /dev/ttyACM0 info
    python3 tools/ninotnc_host.py --port /dev/ttyACM0 meta
    python3 tools/ninotnc_host.py --port /dev/ttyACM0 meta --key 0x0100 0x0101
    python3 tools/ninotnc_host.py --port /dev/ttyACM0 status
    python3 tools/ninotnc_host.py --port /dev/ttyACM0 send-hello
    python3 tools/ninotnc_host.py --port /dev/ttyACM0 monitor --seconds 30
    python3 tools/ninotnc_host.py --port /dev/ttyACM0 close
"""
from __future__ import annotations

import argparse
import inspect
import os
import queue
import select
import socket
import struct
import sys
import time
from dataclasses import dataclass
from typing import Any, Callable, Iterable, Optional

PROTOCOL_VERSION = 1
MAX_FRAME = 640
MIN_FRAME = 11
HEADER_SIZE = 9
CRC_SIZE = 2
DEFAULT_BAUD = 57600
DEFAULT_ACK_TIMEOUT = 0.4
DEFAULT_HEARTBEAT_INTERVAL = 1.0
DEFAULT_LEASE_MS = 5000
DEFAULT_HOST_MAX_FRAME = 640
MAX_DATAGRAM_DEFAULT = 512

# Message types.
MSG_HELLO = 0x01
MSG_HELLO_ACK = 0x02
MSG_ACK = 0x03
MSG_PING = 0x04
MSG_PONG = 0x05
MSG_ERROR = 0x06
MSG_META_GET = 0x10
MSG_META_LIST = 0x11
MSG_SET_IDENTITY = 0x20
MSG_IDENTITY_RESPONSE = 0x21
MSG_SEND = 0x22
MSG_SEND_RESPONSE = 0x23
MSG_CANCEL_TAG = 0x24
MSG_CANCEL_RESPONSE = 0x25
MSG_CANCEL_ADDRESS = 0x26
MSG_SNAPSHOT = 0x28
MSG_SNAPSHOT_RESPONSE = 0x29
MSG_CLOSE = 0x2A
MSG_ENTER_BOOTLOADER = 0x2B
MSG_SET_CONFIG = 0x2C
MSG_CONFIG_RESPONSE = 0x2D
MSG_TRANSMITTED = 0x80
MSG_DROPPED = 0x81
MSG_RECEIVED = 0x82
MSG_LINK_STATE = 0x83
MSG_CHANNEL_BUSY = 0x84
MSG_CONGESTION = 0x85
MSG_OCCUPANCY = 0x86
MSG_CLOSED = 0x87

UNSEQUENCED_TYPES = frozenset({
    MSG_HELLO, MSG_HELLO_ACK, MSG_ACK, MSG_PING, MSG_PONG, MSG_ERROR,
})

MSG_NAMES = {
    MSG_HELLO: "HELLO",
    MSG_HELLO_ACK: "HELLO_ACK",
    MSG_ACK: "ACK",
    MSG_PING: "PING",
    MSG_PONG: "PONG",
    MSG_ERROR: "ERROR",
    MSG_META_GET: "META_GET",
    MSG_META_LIST: "META_LIST",
    MSG_SET_IDENTITY: "SET_IDENTITY",
    MSG_IDENTITY_RESPONSE: "IDENTITY_RESPONSE",
    MSG_SEND: "SEND",
    MSG_SEND_RESPONSE: "SEND_RESPONSE",
    MSG_CANCEL_TAG: "CANCEL_TAG",
    MSG_CANCEL_RESPONSE: "CANCEL_RESPONSE",
    MSG_CANCEL_ADDRESS: "CANCEL_ADDRESS",
    MSG_SNAPSHOT: "SNAPSHOT",
    MSG_SNAPSHOT_RESPONSE: "SNAPSHOT_RESPONSE",
    MSG_CLOSE: "CLOSE",
    MSG_ENTER_BOOTLOADER: "ENTER_BOOTLOADER",
    MSG_SET_CONFIG: "SET_CONFIG",
    MSG_CONFIG_RESPONSE: "CONFIG_RESPONSE",
    MSG_TRANSMITTED: "TRANSMITTED",
    MSG_DROPPED: "DROPPED",
    MSG_RECEIVED: "RECEIVED",
    MSG_LINK_STATE: "LINK_STATE",
    MSG_CHANNEL_BUSY: "CHANNEL_BUSY",
    MSG_CONGESTION: "CONGESTION",
    MSG_OCCUPANCY: "OCCUPANCY",
    MSG_CLOSED: "CLOSED",
}

CAPABILITY_BITS = (
    ("adaptive", 0),
    ("exact_transmitted", 1),
    ("cancel", 2),
    ("channel_busy", 3),
    ("receiving_bracket", 4),
    ("reply_wait", 5),
    ("path_report", 6),
    ("burst_not_decoded", 7),
    ("congestion", 8),
    ("occupancy", 9),
    ("expedited_first_slot", 10),
    ("sender_address", 11),
    ("quality", 12),
)

# Protocol feature bits negotiated in HELLO/HELLO_ACK, separate from
# Packet.ModemHost capabilities.
FEAT_METADATA = 1 << 0
FEAT_MANAGEMENT_CONFIG = 1 << 1
FEAT_PROFILE_EXTENSIONS = 1 << 2
SUPPORTED_FEATURES = (FEAT_METADATA | FEAT_MANAGEMENT_CONFIG |
                      FEAT_PROFILE_EXTENSIONS)
FEATURE_BITS = (
    ("metadata", 0),
    ("management_config", 1),
    ("profile_extensions", 2),
)

IDENTITY_RESULT_NAMES = {
    0: "Accepted",
    1: "Invalid",
    2: "Different",
}

SEND_RESULT_NAMES = {
    0: "Accepted",
    1: "TooLarge",
    2: "QueueFull",
    3: "NoIdentity",
}

CONFIG_RESULT_NAMES = {
    0: "Accepted",
    1: "Invalid",
    2: "Unsupported",
}

CONFIG_KEY_KEYUP_MS = 0x0300
CONFIG_KEY_PREAMBLE_MS = 0x0301
CONFIG_KEY_TAIL_MS = 0x0302

DROP_REASON_NAMES = {
    0: "Cancelled",
    1: "Expired",
    2: "NoLongerFits",
    3: "LinkClosed",
}

ADDRESSING_NAMES = {
    0: "ToThisStation",
    1: "ToEveryone",
    2: "ForAddressNotYetLocated",
    3: "Unknown",
}

KNOWLEDGE_FIRST_CONTACT = 0
KNOWLEDGE_OWN_ESTIMATE = 1
KNOWLEDGE_REPORT = 2
KNOWLEDGE_CONFIGURED = 3

KNOWLEDGE_NAMES = {
    KNOWLEDGE_FIRST_CONTACT: "FirstContact",
    KNOWLEDGE_OWN_ESTIMATE: "OwnEstimate",
    KNOWLEDGE_REPORT: "Report",
    KNOWLEDGE_CONFIGURED: "Configured",
}

PATH_STATE_UP = 0
PATH_STATE_BEING_QUERIED = 1
PATH_STATE_GONE = 2

PATH_STATE_NAMES = {
    PATH_STATE_UP: "Up",
    PATH_STATE_BEING_QUERIED: "BeingQueried",
    PATH_STATE_GONE: "Gone",
}

META_KEY_NAMES = {
    0x0001: "firmware_name",
    0x0002: "firmware_version",
    0x0003: "hardware_board",
    0x0004: "mcu_name",
    0x0005: "fcy_hz",
    0x0100: "mode_name",
    0x0101: "modulation",
    0x0102: "framing",
    0x0103: "bit_rate",
    0x0104: "symbol_rate",
    0x0105: "carrier_hz",
    0x0106: "occupied_bw_hz",
    0x0107: "max_datagram",
    0x0108: "mode_number",
    0x0109: "tx_format_cap",
    0x0200: "rx_freq_offset",
    0x0201: "rx_quality",
    0x0202: "dip_switches",
    0x0203: "ptt_state",
    0x0204: "modem_clock",
    0x0300: "tx_keyup_ms",
    0x0301: "tx_preamble_ms",
    0x0302: "tx_tail_ms",
    0x0303: "tx_preamble_bits",
}

META_TYPE_NAMES = {
    1: "u8",
    2: "u16",
    3: "u32",
    4: "u64",
    5: "i32",
    6: "string",
    7: "bytes",
}


class ProtocolError(ValueError):
    """A payload or frame did not match the wire format."""


class FrameError(ProtocolError):
    """A decoded or framed message was malformed."""


class TransportError(RuntimeError):
    """A transport could not be opened or used."""


# ---------------------------------------------------------------------------
# CRC, COBS and framing


def crc16_x25(data: bytes) -> int:
    """CRC-16/X.25: reflected poly 0x8408, init 0xffff, final complement."""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            if crc & 1:
                crc = (crc >> 1) ^ 0x8408
            else:
                crc >>= 1
    return crc ^ 0xFFFF


def cobs_encode(data: bytes) -> bytes:
    """Encode bytes with COBS; the output contains no zero bytes."""
    data = bytes(data)
    out = bytearray()
    pos = 0
    length = len(data)
    while True:
        limit = min(pos + 254, length)
        zero = data.find(b"\x00", pos, limit)
        if zero == -1:
            block = data[pos:limit]
            out.append(len(block) + 1)
            out.extend(block)
            pos = limit
            if pos >= length:
                break
        else:
            block = data[pos:zero]
            out.append(len(block) + 1)
            out.extend(block)
            pos = zero + 1
            if pos == length:
                out.append(1)
                break
    return bytes(out)


def cobs_decode(data: bytes) -> bytes:
    """Decode a COBS stream (without the trailing zero delimiter)."""
    data = bytes(data)
    if not data:
        raise ValueError("empty COBS input")
    if 0 in data:
        raise ValueError("zero byte inside COBS stream")
    out = bytearray()
    pos = 0
    length = len(data)
    while pos < length:
        code = data[pos]
        if code == 0:
            raise ValueError("zero byte inside COBS stream")
        pos += 1
        end = pos + code - 1
        if end > length:
            raise ValueError("COBS block overruns input")
        out.extend(data[pos:end])
        pos = end
        if code < 0xFF and pos < length:
            out.append(0)
    return bytes(out)


@dataclass
class Message:
    """A decoded native message (header fields and payload)."""

    version: int
    type: int
    seq: int
    ack: int
    flags: int
    payload: bytes

    @property
    def msg_type(self) -> int:
        return self.type

    @property
    def name(self) -> str:
        return MSG_NAMES.get(self.type, f"0x{self.type:02x}")


def encode_decoded_message(msg_type: int, payload: bytes = b"", *,
                           seq: int = 0, ack: int = 0, flags: int = 0,
                           version: int = PROTOCOL_VERSION) -> bytes:
    """Build header + payload + CRC (the COBS input)."""
    payload = bytes(payload)
    if len(payload) > 0xFFFF:
        raise ValueError("payload exceeds 65535 bytes")
    header = struct.pack(
        "<BBHHBH",
        version & 0xFF,
        msg_type & 0xFF,
        seq & 0xFFFF,
        ack & 0xFFFF,
        flags & 0xFF,
        len(payload),
    )
    body = header + payload
    return body + struct.pack("<H", crc16_x25(body))


def encode_frame(msg_type: int, payload: bytes = b"", *,
                 seq: int = 0, ack: int = 0, flags: int = 0,
                 version: int = PROTOCOL_VERSION) -> bytes:
    """Build a complete wire frame: 0x00 + COBS(body) + 0x00."""
    raw = encode_decoded_message(
        msg_type, payload, seq=seq, ack=ack, flags=flags, version=version)
    return b"\x00" + cobs_encode(raw) + b"\x00"


def decode_frame(raw: bytes, *, max_decoded: int = MAX_FRAME) -> Message:
    """Validate a decoded COBS payload (header + payload + CRC)."""
    raw = bytes(raw)
    if len(raw) < MIN_FRAME:
        raise FrameError("frame too short")
    if len(raw) > max_decoded:
        raise FrameError("frame too large")
    (version, msg_type, seq, ack, flags, length) = struct.unpack_from(
        "<BBHHBH", raw, 0)
    if version != PROTOCOL_VERSION:
        raise FrameError(f"unsupported protocol version {version}")
    if len(raw) != HEADER_SIZE + length + CRC_SIZE:
        raise FrameError("payload length mismatch")
    got_crc = struct.unpack_from("<H", raw, HEADER_SIZE + length)[0]
    calc_crc = crc16_x25(raw[:HEADER_SIZE + length])
    if got_crc != calc_crc:
        raise FrameError("CRC mismatch")
    return Message(
        version=version,
        type=msg_type,
        seq=seq,
        ack=ack,
        flags=flags,
        payload=raw[HEADER_SIZE:HEADER_SIZE + length],
    )


class FrameDecoder:
    """Incremental framed decoder with resynchronisation on 0x00."""

    def __init__(self, max_decoded: int = MAX_FRAME) -> None:
        if max_decoded < MIN_FRAME:
            raise ValueError("max_decoded is smaller than the minimum frame")
        self.max_decoded = max_decoded
        # Worst-case COBS overhead for max_decoded bytes is ceil(n/254).
        self._max_encoded = max_decoded + (max_decoded + 253) // 254 + 1
        self._buf = bytearray()
        self._overflow = False
        self.frames = 0
        self.dropped = 0
        self.last_error: Optional[str] = None

    def reset(self) -> None:
        self._buf.clear()
        self._overflow = False

    def peek_buffered(self) -> bytes:
        """Return bytes received since the last 0x00 delimiter, without clearing."""
        return bytes(self._buf)

    def take_buffered(self) -> bytes:
        """Return and clear bytes received since the last 0x00 delimiter."""
        data = bytes(self._buf)
        self._buf.clear()
        self._overflow = False
        return data

    def _drop(self, reason: str) -> None:
        self.dropped += 1
        self.last_error = reason

    def _finish_chunk(self, chunk: bytes, overflow: bool) -> Optional[Message]:
        if not chunk:
            if overflow:
                self._drop("frame too long")
            return None
        if overflow:
            self._drop("frame too long")
            return None
        try:
            raw = cobs_decode(chunk)
            msg = decode_frame(raw, max_decoded=self.max_decoded)
        except (ValueError, FrameError) as exc:
            self._drop(str(exc))
            return None
        self.frames += 1
        return msg

    def feed(self, data: bytes) -> list[Message]:
        out: list[Message] = []
        for byte in data:
            if byte == 0:
                chunk = bytes(self._buf)
                overflow = self._overflow
                self._buf.clear()
                self._overflow = False
                msg = self._finish_chunk(chunk, overflow)
                if msg is not None:
                    out.append(msg)
                continue
            if self._overflow:
                continue
            if len(self._buf) >= self._max_encoded:
                self._buf.clear()
                self._overflow = True
                continue
            self._buf.append(byte)
        return out


def next_sequence(seq: int) -> int:
    """Sequence numbers start at 1 and wrap from 65535 to 1."""
    seq &= 0xFFFF
    return 1 if seq >= 0xFFFF else seq + 1


# ---------------------------------------------------------------------------
# Link addresses and contract CRC-32 key


def link_address_key(data: bytes) -> int:
    """Contract LinkAddress.Key: CRC-32 poly 0x04C11DB7, init 0xffffffff,
    MSB-first over each byte, no reflection and no final xor."""
    reg = 0xFFFFFFFF
    for byte in bytes(data):
        for shift in range(7, -1, -1):
            bit = (byte >> shift) & 1
            top = (reg >> 31) & 1
            reg = (reg << 1) & 0xFFFFFFFF
            if top ^ bit:
                reg ^= 0x04C11DB7
    return reg


class LinkAddress:
    """A full, key-only or Everyone link address."""

    __slots__ = ("_kind", "_data", "_key")

    def __init__(self, data: bytes) -> None:
        raw = bytes(data)
        if not (1 <= len(raw) <= 32):
            raise ValueError("a link address is 1 to 32 bytes")
        self._kind = 1  # full
        self._data = raw
        self._key = link_address_key(raw)

    @classmethod
    def _make(cls, kind: int, data: bytes, key: Optional[int]) -> "LinkAddress":
        obj = cls.__new__(cls)
        obj._kind = kind
        obj._data = data
        obj._key = key
        return obj

    @classmethod
    def from_bytes(cls, data: bytes) -> "LinkAddress":
        return cls(data)

    @classmethod
    def from_key(cls, key: int) -> "LinkAddress":
        return cls._make(2, b"", key & 0xFFFFFFFF)

    @classmethod
    def everyone(cls) -> "LinkAddress":
        return cls._make(0, b"", None)

    @classmethod
    def from_ascii(cls, text: str) -> "LinkAddress":
        return cls(text.encode("ascii"))

    @property
    def is_everyone(self) -> bool:
        return self._kind == 0

    @property
    def is_key_only(self) -> bool:
        return self._kind == 2

    @property
    def is_full(self) -> bool:
        return self._kind == 1

    @property
    def bytes(self) -> bytes:
        return self._data

    @property
    def key(self) -> int:
        if self._kind == 0:
            raise ValueError("Everyone has no key")
        assert self._key is not None
        return self._key

    @property
    def key_or_none(self) -> Optional[int]:
        return None if self._kind == 0 else self._key

    def matches_key(self, key: int) -> bool:
        return self._kind != 0 and self._key == (key & 0xFFFFFFFF)

    def __eq__(self, other: object) -> bool:
        if not isinstance(other, LinkAddress):
            return NotImplemented
        if self._kind != other._kind:
            return False
        if self._kind == 0:
            return True
        if self._kind == 2:
            return self._key == other._key
        return self._data == other._data

    def __hash__(self) -> int:
        if self._kind == 0:
            return hash((0, None))
        if self._kind == 2:
            return hash((2, self._key))
        return hash((1, self._data))

    def __repr__(self) -> str:
        if self._kind == 0:
            return "LinkAddress.everyone()"
        if self._kind == 2:
            return f"LinkAddress.from_key(0x{self._key:08x})"
        return f"LinkAddress({self._data.hex()})"

    def __str__(self) -> str:
        if self._kind == 0:
            return "everyone"
        if self._kind == 2:
            return f"key 0x{self._key:08X}"
        try:
            text = self._data.decode("ascii")
            if all(32 <= ord(ch) < 127 for ch in text):
                return f"{text} ({self._data.hex()})"
        except UnicodeDecodeError:
            pass
        return self._data.hex()


EVERYONE = LinkAddress.everyone()


def encode_address(address: LinkAddress) -> bytes:
    if address.is_everyone:
        return b"\xFF"
    if address.is_key_only:
        return b"\xFE" + struct.pack("<I", address.key)
    data = address.bytes
    return bytes([len(data)]) + data


class _Reader:
    def __init__(self, data: bytes, offset: int = 0) -> None:
        self.data = bytes(data)
        self.pos = offset
        if offset < 0 or offset > len(self.data):
            raise ProtocolError("bad reader offset")

    def remaining(self) -> int:
        return len(self.data) - self.pos

    def at_end(self) -> bool:
        return self.pos == len(self.data)

    def require_end(self) -> None:
        if not self.at_end():
            raise ProtocolError(f"{self.remaining()} trailing bytes in payload")

    def take(self, count: int) -> bytes:
        if count < 0 or self.pos + count > len(self.data):
            raise ProtocolError("payload too short")
        chunk = self.data[self.pos:self.pos + count]
        self.pos += count
        return chunk

    def u8(self) -> int:
        return self.take(1)[0]

    def u16(self) -> int:
        return struct.unpack("<H", self.take(2))[0]

    def u32(self) -> int:
        return struct.unpack("<I", self.take(4))[0]

    def u64(self) -> int:
        return struct.unpack("<Q", self.take(8))[0]

    def i16(self) -> int:
        return struct.unpack("<h", self.take(2))[0]

    def i32(self) -> int:
        return struct.unpack("<i", self.take(4))[0]

    def address(self) -> LinkAddress:
        tag = self.u8()
        if tag == 0xFF:
            return LinkAddress.everyone()
        if tag == 0xFE:
            return LinkAddress.from_key(self.u32())
        if 1 <= tag <= 32:
            return LinkAddress(self.take(tag))
        raise ProtocolError(f"invalid address tag 0x{tag:02x}")


def decode_address(data: bytes, offset: int = 0) -> tuple[LinkAddress, int]:
    reader = _Reader(data, offset)
    address = reader.address()
    return address, reader.pos


# ---------------------------------------------------------------------------
# Capabilities and event value types


@dataclass(frozen=True)
class Capabilities:
    raw: int
    adaptive: bool
    exact_transmitted: bool
    cancel: bool
    channel_busy: bool
    receiving_bracket: bool
    reply_wait: bool
    path_report: bool
    burst_not_decoded: bool
    congestion: bool
    occupancy: bool
    expedited_first_slot: bool
    sender_address: bool
    quality: bool

    @classmethod
    def from_raw(cls, raw: int) -> "Capabilities":
        raw = raw & 0xFFFFFFFF
        return cls(
            raw=raw,
            adaptive=bool(raw & (1 << 0)),
            exact_transmitted=bool(raw & (1 << 1)),
            cancel=bool(raw & (1 << 2)),
            channel_busy=bool(raw & (1 << 3)),
            receiving_bracket=bool(raw & (1 << 4)),
            reply_wait=bool(raw & (1 << 5)),
            path_report=bool(raw & (1 << 6)),
            burst_not_decoded=bool(raw & (1 << 7)),
            congestion=bool(raw & (1 << 8)),
            occupancy=bool(raw & (1 << 9)),
            expedited_first_slot=bool(raw & (1 << 10)),
            sender_address=bool(raw & (1 << 11)),
            quality=bool(raw & (1 << 12)),
        )

    def names(self) -> list[str]:
        return [name for name, bit in CAPABILITY_BITS if self.raw & (1 << bit)]


@dataclass(frozen=True)
class ProtocolFeatures:
    raw: int

    @classmethod
    def from_raw(cls, raw: int) -> "ProtocolFeatures":
        return cls(raw=raw & 0xFFFFFFFF)

    @property
    def metadata(self) -> bool:
        return bool(self.raw & FEAT_METADATA)

    @property
    def management_config(self) -> bool:
        return bool(self.raw & FEAT_MANAGEMENT_CONFIG)

    @property
    def profile_extensions(self) -> bool:
        return bool(self.raw & FEAT_PROFILE_EXTENSIONS)

    def names(self) -> list[str]:
        return [name for name, bit in FEATURE_BITS if self.raw & (1 << bit)]


@dataclass(frozen=True)
class HelloAck:
    selected_version: int
    modem_max_frame: int
    max_datagram: int
    clock_hz: int
    capabilities: Capabilities
    protocol_features: ProtocolFeatures
    lease_ms: int
    ack_timeout_ms: int
    modem_name: str
    fw_version: str


@dataclass(frozen=True)
class IdentityResponse:
    corr_seq: int
    result: int

    @property
    def result_name(self) -> str:
        return IDENTITY_RESULT_NAMES.get(self.result, f"Unknown({self.result})")


@dataclass(frozen=True)
class SendResponse:
    corr_seq: int
    result: int

    @property
    def result_name(self) -> str:
        return SEND_RESULT_NAMES.get(self.result, f"Unknown({self.result})")


@dataclass(frozen=True)
class CancelResponse:
    corr_seq: int
    count: int


@dataclass(frozen=True)
class MetaItem:
    key: int
    type: int
    raw: bytes
    value: Any

    @property
    def type_name(self) -> str:
        return META_TYPE_NAMES.get(self.type, f"type_{self.type}")

    @property
    def key_name(self) -> str:
        return META_KEY_NAMES.get(self.key, f"key_0x{self.key:04x}")


@dataclass(frozen=True)
class ConfigResponse:
    corr_seq: int
    result: int

    @property
    def result_name(self) -> str:
        return CONFIG_RESULT_NAMES.get(self.result, f"Unknown({self.result})")


@dataclass(frozen=True)
class MetaList:
    corr_seq: int
    items: tuple[MetaItem, ...]


@dataclass(frozen=True)
class Pong:
    token: int
    modem_tick: int


@dataclass(frozen=True)
class ErrorMessage:
    code: int
    text: str


@dataclass(frozen=True)
class Transmitted:
    tag: int
    to: LinkAddress
    burst: int
    format: Optional[int]
    rate_bps: int
    time_ticks: int
    airtime_ticks: int
    reply_wait_typical_ms: Optional[int] = None
    reply_wait_upper_ms: Optional[int] = None

    @property
    def address(self) -> LinkAddress:
        return self.to

    @property
    def reply_wait_typical_s(self) -> Optional[float]:
        if self.reply_wait_typical_ms is None:
            return None
        return self.reply_wait_typical_ms / 1000.0

    @property
    def reply_wait_upper_s(self) -> Optional[float]:
        if self.reply_wait_upper_ms is None:
            return None
        return self.reply_wait_upper_ms / 1000.0


@dataclass(frozen=True)
class Dropped:
    tag: int
    reason: int

    @property
    def reason_name(self) -> str:
        return DROP_REASON_NAMES.get(self.reason, f"Unknown({self.reason})")


@dataclass(frozen=True)
class Received:
    flags: int
    protocol: int
    addressing: int
    from_addr: Optional[LinkAddress]
    for_addr: Optional[LinkAddress]
    quality: Optional[int]
    quality_db: Optional[float]
    datagram: bytes
    datagram_len: int

    @property
    def has_from(self) -> bool:
        return bool(self.flags & 0x01)

    @property
    def has_for(self) -> bool:
        return bool(self.flags & 0x02)

    @property
    def has_quality(self) -> bool:
        return bool(self.flags & 0x04)

    @property
    def addressing_name(self) -> str:
        return ADDRESSING_NAMES.get(self.addressing, f"Unknown({self.addressing})")


@dataclass(frozen=True)
class LinkState:
    address: LinkAddress
    flags: int
    located: bool
    format: Optional[int]
    rate_bps: Optional[int]
    recommended_rate_bps: Optional[int]
    gone: bool
    knowledge: int
    age_ms: int
    datagram_room: int
    burst_room: int
    reply_wait_typical_ms: Optional[int]
    reply_wait_upper_ms: Optional[int]
    path_state: Optional[int]

    @property
    def has_format(self) -> bool:
        return bool(self.flags & 0x02)

    @property
    def has_rate(self) -> bool:
        return bool(self.flags & 0x04)

    @property
    def has_recommended_rate(self) -> bool:
        return bool(self.flags & 0x08)

    @property
    def has_reply_waits(self) -> bool:
        return bool(self.flags & 0x20)

    @property
    def has_path_state(self) -> bool:
        return bool(self.flags & 0x40)

    @property
    def knowledge_name(self) -> str:
        return KNOWLEDGE_NAMES.get(self.knowledge, f"Unknown({self.knowledge})")

    @property
    def path_state_name(self) -> Optional[str]:
        if self.path_state is None:
            return None
        return PATH_STATE_NAMES.get(self.path_state, f"Unknown({self.path_state})")


@dataclass(frozen=True)
class SnapshotResponse:
    corr_seq: int
    entries: tuple[LinkState, ...]


@dataclass(frozen=True)
class ChannelBusy:
    busy: bool


@dataclass(frozen=True)
class Congestion:
    address: LinkAddress
    writable: bool


@dataclass(frozen=True)
class OccupancyShare:
    busy_ppm: int
    own_ppm: int
    others_read_ppm: int
    unreadable_ppm: int

    @property
    def busy(self) -> float:
        return self.busy_ppm / 1_000_000.0

    @property
    def own(self) -> float:
        return self.own_ppm / 1_000_000.0

    @property
    def others_read(self) -> float:
        return self.others_read_ppm / 1_000_000.0

    @property
    def unreadable(self) -> float:
        return self.unreadable_ppm / 1_000_000.0


@dataclass(frozen=True)
class Occupancy:
    time_ticks: int
    last_minute: OccupancyShare
    last_ten_minutes: OccupancyShare


@dataclass(frozen=True)
class Closed:
    pass


@dataclass(frozen=True)
class UnknownMessage:
    msg_type: int
    seq: int
    payload: bytes


# ---------------------------------------------------------------------------
# Payload encoders and parsers


def encode_hello(client_name: str = "ninotnc_host",
                 host_max_frame: int = DEFAULT_HOST_MAX_FRAME,
                 host_features: int = SUPPORTED_FEATURES) -> bytes:
    name = client_name.encode("utf-8") if isinstance(client_name, str) else bytes(client_name)
    if len(name) > 31:
        raise ValueError("client name must be at most 31 bytes")
    return (struct.pack("<BBHIB", PROTOCOL_VERSION, PROTOCOL_VERSION,
                        host_max_frame & 0xFFFF,
                        host_features & 0xFFFFFFFF, len(name)) + name)


def parse_hello_ack(payload: bytes) -> HelloAck:
    reader = _Reader(payload)
    selected_version = reader.u8()
    modem_max_frame = reader.u16()
    max_datagram = reader.u16()
    clock_hz = reader.u32()
    cap_raw = reader.u32()
    feature_raw = reader.u32()
    lease_ms = reader.u16()
    ack_timeout_ms = reader.u32()
    name_len = reader.u8()
    modem_name = reader.take(name_len).decode("utf-8", errors="replace")
    fw_len = reader.u8()
    fw_version = reader.take(fw_len).decode("utf-8", errors="replace")
    reader.require_end()
    return HelloAck(
        selected_version=selected_version,
        modem_max_frame=modem_max_frame,
        max_datagram=max_datagram,
        clock_hz=clock_hz,
        capabilities=Capabilities.from_raw(cap_raw),
        protocol_features=ProtocolFeatures.from_raw(feature_raw),
        lease_ms=lease_ms,
        ack_timeout_ms=ack_timeout_ms,
        modem_name=modem_name,
        fw_version=fw_version,
    )


def encode_ping(token: int) -> bytes:
    return struct.pack("<I", token & 0xFFFFFFFF)


def parse_pong(payload: bytes) -> Pong:
    reader = _Reader(payload)
    token = reader.u32()
    tick = reader.u64()
    reader.require_end()
    return Pong(token=token, modem_tick=tick)


def parse_error_message(payload: bytes) -> ErrorMessage:
    reader = _Reader(payload)
    code = reader.u16()
    text_len = reader.u8()
    text = reader.take(text_len).decode("utf-8", errors="replace")
    reader.require_end()
    return ErrorMessage(code=code, text=text)


def encode_set_identity(callsign: str | bytes) -> bytes:
    raw = callsign.encode("ascii") if isinstance(callsign, str) else bytes(callsign)
    if len(raw) > 255:
        raise ValueError("identity is too long")
    return bytes([len(raw)]) + raw


def parse_identity_response(payload: bytes) -> IdentityResponse:
    reader = _Reader(payload)
    corr_seq = reader.u16()
    result = reader.u8()
    reader.require_end()
    return IdentityResponse(corr_seq=corr_seq, result=result)


def encode_send(datagram: bytes, to: LinkAddress, from_: LinkAddress, *,
                tag: int = 0, protocol: int = 0, expedited: bool = False,
                report_wanted: bool = False) -> bytes:
    data = bytes(datagram)
    if len(data) > 0xFFFF:
        raise ValueError("datagram exceeds 65535 bytes")
    if not isinstance(to, LinkAddress) or not isinstance(from_, LinkAddress):
        raise TypeError("to and from_ must be LinkAddress values")
    if from_.is_everyone:
        raise ValueError("from address must not be Everyone")
    flags = (0x01 if expedited else 0) | (0x02 if report_wanted else 0)
    return (
        struct.pack("<IBB", tag & 0xFFFFFFFF, flags, protocol & 0xFF)
        + encode_address(to)
        + encode_address(from_)
        + struct.pack("<H", len(data))
        + data
    )


def parse_send_response(payload: bytes) -> SendResponse:
    reader = _Reader(payload)
    corr_seq = reader.u16()
    result = reader.u8()
    reader.require_end()
    return SendResponse(corr_seq=corr_seq, result=result)


def encode_cancel_tag(tag: int) -> bytes:
    return struct.pack("<I", tag & 0xFFFFFFFF)


def encode_cancel_address(address: LinkAddress) -> bytes:
    return encode_address(address)


def encode_set_config(*, keyup_ms: Optional[int] = None,
                      preamble_ms: Optional[int] = None,
                      tail_ms: Optional[int] = None) -> bytes:
    items: list[tuple[int, int]] = []
    if keyup_ms is not None:
        items.append((CONFIG_KEY_KEYUP_MS, keyup_ms))
    if preamble_ms is not None:
        items.append((CONFIG_KEY_PREAMBLE_MS, preamble_ms))
    if tail_ms is not None:
        items.append((CONFIG_KEY_TAIL_MS, tail_ms))
    if not items:
        raise ValueError("at least one timing setting is required")
    payload = struct.pack("<H", len(items))
    for key, value in items:
        if not (0 <= value <= 0xFFFF):
            raise ValueError("timing value out of range")
        payload += struct.pack("<HHH", key, 2, value)
    return payload


def parse_config_response(payload: bytes) -> ConfigResponse:
    reader = _Reader(payload)
    corr_seq = reader.u16()
    result = reader.u8()
    reader.require_end()
    return ConfigResponse(corr_seq=corr_seq, result=result)


def parse_cancel_response(payload: bytes) -> CancelResponse:
    reader = _Reader(payload)
    corr_seq = reader.u16()
    count = reader.u16()
    reader.require_end()
    return CancelResponse(corr_seq=corr_seq, count=count)


def parse_link_state(reader: _Reader) -> LinkState:
    address = reader.address()
    flags = reader.u8()
    located = bool(flags & 0x01)
    has_format = bool(flags & 0x02)
    has_rate = bool(flags & 0x04)
    has_recommended = bool(flags & 0x08)
    gone = bool(flags & 0x10)
    has_reply_waits = bool(flags & 0x20)
    has_path_state = bool(flags & 0x40)
    fmt = reader.u16() if has_format else None
    rate = reader.u32() if has_rate else None
    recommended = reader.u32() if has_recommended else None
    knowledge = reader.u8()
    age_ms = reader.u32()
    datagram_room = reader.u16()
    burst_room = reader.u16()
    reply_typical = None
    reply_upper = None
    if has_reply_waits:
        reply_typical = reader.u32()
        reply_upper = reader.u32()
    path_state = reader.u8() if has_path_state else None
    return LinkState(
        address=address,
        flags=flags,
        located=located,
        format=fmt,
        rate_bps=rate,
        recommended_rate_bps=recommended,
        gone=gone,
        knowledge=knowledge,
        age_ms=age_ms,
        datagram_room=datagram_room,
        burst_room=burst_room,
        reply_wait_typical_ms=reply_typical,
        reply_wait_upper_ms=reply_upper,
        path_state=path_state,
    )


def parse_snapshot_response(payload: bytes) -> SnapshotResponse:
    reader = _Reader(payload)
    corr_seq = reader.u16()
    count = reader.u8()
    entries = tuple(parse_link_state(reader) for _ in range(count))
    reader.require_end()
    return SnapshotResponse(corr_seq=corr_seq, entries=entries)


def decode_meta_value(value_type: int, raw: bytes) -> Any:
    if value_type == 1:
        if len(raw) != 1:
            raise ProtocolError("u8 metadata has wrong length")
        return raw[0]
    if value_type == 2:
        if len(raw) != 2:
            raise ProtocolError("u16 metadata has wrong length")
        return struct.unpack("<H", raw)[0]
    if value_type == 3:
        if len(raw) != 4:
            raise ProtocolError("u32 metadata has wrong length")
        return struct.unpack("<I", raw)[0]
    if value_type == 4:
        if len(raw) != 8:
            raise ProtocolError("u64 metadata has wrong length")
        return struct.unpack("<Q", raw)[0]
    if value_type == 5:
        if len(raw) != 4:
            raise ProtocolError("i32 metadata has wrong length")
        return struct.unpack("<i", raw)[0]
    if value_type == 6:
        return raw.decode("utf-8", errors="replace")
    if value_type == 7:
        return raw
    return raw


def parse_meta_list(payload: bytes) -> MetaList:
    reader = _Reader(payload)
    corr_seq = reader.u16()
    count = reader.u16()
    items: list[MetaItem] = []
    for _ in range(count):
        key = reader.u16()
        value_type = reader.u8()
        length = reader.u16()
        raw = reader.take(length)
        items.append(MetaItem(
            key=key,
            type=value_type,
            raw=raw,
            value=decode_meta_value(value_type, raw),
        ))
    reader.require_end()
    return MetaList(corr_seq=corr_seq, items=tuple(items))


def parse_transmitted(payload: bytes) -> Transmitted:
    reader = _Reader(payload)
    tag = reader.u32()
    to = reader.address()
    burst = reader.u32()
    fmt_raw = reader.u16()
    rate_bps = reader.u32()
    time_ticks = reader.u64()
    airtime_ticks = reader.u64()
    rw_typical = None
    rw_upper = None
    if reader.remaining() == 8:
        rw_typical = reader.u32()
        rw_upper = reader.u32()
    reader.require_end()
    fmt = None if fmt_raw == 0xFFFF else fmt_raw
    return Transmitted(
        tag=tag,
        to=to,
        burst=burst,
        format=fmt,
        rate_bps=rate_bps,
        time_ticks=time_ticks,
        airtime_ticks=airtime_ticks,
        reply_wait_typical_ms=rw_typical,
        reply_wait_upper_ms=rw_upper,
    )


def parse_dropped(payload: bytes) -> Dropped:
    reader = _Reader(payload)
    tag = reader.u32()
    reason = reader.u8()
    reader.require_end()
    return Dropped(tag=tag, reason=reason)


def parse_received(payload: bytes) -> Received:
    reader = _Reader(payload)
    flags = reader.u8()
    protocol = reader.u8()
    addressing = reader.u8()
    from_addr = reader.address() if flags & 0x01 else None
    for_addr = reader.address() if flags & 0x02 else None
    quality = reader.i16() if flags & 0x04 else None
    datagram_len = reader.u16()
    datagram = reader.take(datagram_len)
    reader.require_end()
    return Received(
        flags=flags,
        protocol=protocol,
        addressing=addressing,
        from_addr=from_addr,
        for_addr=for_addr,
        quality=quality,
        quality_db=None if quality is None else quality / 100.0,
        datagram=datagram,
        datagram_len=datagram_len,
    )


def parse_link_state_payload(payload: bytes) -> LinkState:
    reader = _Reader(payload)
    entry = parse_link_state(reader)
    reader.require_end()
    return entry


def parse_channel_busy(payload: bytes) -> ChannelBusy:
    reader = _Reader(payload)
    busy = reader.u8()
    reader.require_end()
    if busy not in (0, 1):
        raise ProtocolError("CHANNEL_BUSY value is not 0 or 1")
    return ChannelBusy(busy=bool(busy))


def parse_congestion(payload: bytes) -> Congestion:
    reader = _Reader(payload)
    address = reader.address()
    writable = reader.u8()
    reader.require_end()
    if writable not in (0, 1):
        raise ProtocolError("CONGESTION writable is not 0 or 1")
    return Congestion(address=address, writable=bool(writable))


def _parse_occupancy_share(reader: _Reader) -> OccupancyShare:
    busy = reader.u32()
    own = reader.u32()
    others = reader.u32()
    unreadable = reader.u32()
    if any(v > 1_000_000 for v in (busy, own, others, unreadable)):
        raise ProtocolError("occupancy value exceeds 1000000 ppm")
    return OccupancyShare(
        busy_ppm=busy,
        own_ppm=own,
        others_read_ppm=others,
        unreadable_ppm=unreadable,
    )


def parse_occupancy(payload: bytes) -> Occupancy:
    reader = _Reader(payload)
    time_ticks = reader.u64()
    minute = _parse_occupancy_share(reader)
    ten_minutes = _parse_occupancy_share(reader)
    reader.require_end()
    return Occupancy(
        time_ticks=time_ticks,
        last_minute=minute,
        last_ten_minutes=ten_minutes,
    )


def parse_closed(payload: bytes) -> Closed:
    if payload:
        raise ProtocolError("CLOSED payload must be empty")
    return Closed()


# ---------------------------------------------------------------------------
# Transports


class TermiosTransport:
    """Standard-library serial transport for POSIX tty devices (8N1, raw).

    Used when pyserial is not installed. Usable with a real serial port or a
    pty slave for tests.
    """

    def __init__(self, port: str, baud: int = DEFAULT_BAUD) -> None:
        try:
            import termios  # type: ignore
        except ImportError as exc:  # pragma: no cover - non-POSIX
            raise TransportError(
                "pyserial is not installed and termios is unavailable") from exc
        speed = getattr(termios, f"B{int(baud)}", None)
        if speed is None:
            raise TransportError(f"unsupported serial baud rate {baud}")
        try:
            self._fd = os.open(port, os.O_RDWR | os.O_NOCTTY)
        except OSError as exc:
            raise TransportError(f"cannot open serial port {port}: {exc}") from exc
        self._closed = False
        try:
            attrs = termios.tcgetattr(self._fd)
            attrs[0] = 0  # iflag: no translation, flow control or breaks
            attrs[1] = 0  # oflag: no post-processing
            attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
            attrs[3] = 0  # lflag: raw, no echo or canonical mode
            attrs[4] = speed  # ispeed
            attrs[5] = speed  # ospeed
            attrs[6][termios.VMIN] = 0
            attrs[6][termios.VTIME] = 0
            termios.tcsetattr(self._fd, termios.TCSANOW, attrs)
            termios.tcflush(self._fd, termios.TCIOFLUSH)
        except Exception as exc:
            try:
                os.close(self._fd)
            except OSError:
                pass
            self._closed = True
            raise TransportError(
                f"cannot configure serial port {port}: {exc}") from exc

    def write(self, data: bytes) -> None:
        view = memoryview(bytes(data))
        while view:
            try:
                written = os.write(self._fd, view)
            except BlockingIOError:
                select.select([], [self._fd], [], 1.0)
                continue
            except OSError as exc:
                raise TransportError(f"serial write failed: {exc}") from exc
            if written <= 0:
                raise TransportError("short write on serial port")
            view = view[written:]

    def read(self, max_bytes: int, timeout: float) -> bytes:
        if self._closed:
            return b""
        ready, _, _ = select.select([self._fd], [], [], max(0.0, timeout))
        if not ready:
            return b""
        try:
            data = os.read(self._fd, max_bytes)
        except BlockingIOError:
            return b""
        if not data:
            raise TransportError("end of input on file descriptor")
        return data

    def close(self) -> None:
        if not self._closed:
            self._closed = True
            try:
                os.close(self._fd)
            except OSError:
                pass


class SerialTransport:
    """Serial transport: pyserial when installed, standard-library termios otherwise."""

    def __init__(self, port: str, baud: int = DEFAULT_BAUD,
                 prefer_pyserial: bool = True) -> None:
        self._serial = None
        self._termios: Optional[TermiosTransport] = None
        if prefer_pyserial:
            try:
                import serial  # type: ignore
            except ImportError:
                serial = None
            if serial is not None:
                try:
                    self._serial = serial.Serial(
                        port,
                        baudrate=baud,
                        bytesize=8,
                        parity="N",
                        stopbits=1,
                        timeout=0,
                        xonxoff=False,
                        rtscts=False,
                    )
                    return
                except Exception as exc:
                    raise TransportError(
                        f"cannot open serial port {port}: {exc}") from exc
        self._termios = TermiosTransport(port, baud)

    def write(self, data: bytes) -> None:
        if self._serial is not None:
            self._serial.write(data)
            self._serial.flush()
        else:
            assert self._termios is not None
            self._termios.write(data)

    def read(self, max_bytes: int, timeout: float) -> bytes:
        if self._serial is not None:
            self._serial.timeout = max(0.0, timeout)
            data = self._serial.read(1)
            if not data:
                return b""
            waiting = getattr(self._serial, "in_waiting", 0) or 0
            extra = min(max_bytes - 1, waiting)
            if extra > 0:
                data += self._serial.read(extra)
            return data
        assert self._termios is not None
        return self._termios.read(max_bytes, timeout)

    def close(self) -> None:
        if self._serial is not None:
            self._serial.close()
        if self._termios is not None:
            self._termios.close()


class SocketTransport:
    """Transport over a connected SOCK_STREAM socket (or socketpair)."""

    def __init__(self, sock: socket.socket) -> None:
        self._sock = sock

    def write(self, data: bytes) -> None:
        self._sock.sendall(data)

    def read(self, max_bytes: int, timeout: float) -> bytes:
        self._sock.settimeout(max(0.0, timeout))
        try:
            data = self._sock.recv(max_bytes)
        except (socket.timeout, BlockingIOError):
            return b""
        if not data:
            raise TransportError("socket closed by peer")
        return data

    def close(self) -> None:
        self._sock.close()


class FdTransport:
    """Transport over a file descriptor, for example a pty master."""

    def __init__(self, fd: int, owns_fd: bool = True) -> None:
        self._fd = fd
        self._owns_fd = owns_fd
        self._closed = False

    def write(self, data: bytes) -> None:
        view = memoryview(bytes(data))
        while view:
            written = os.write(self._fd, view)
            if written <= 0:
                raise TransportError("short write on file descriptor")
            view = view[written:]

    def read(self, max_bytes: int, timeout: float) -> bytes:
        if self._closed:
            return b""
        ready, _, _ = select.select([self._fd], [], [], max(0.0, timeout))
        if not ready:
            return b""
        try:
            data = os.read(self._fd, max_bytes)
        except BlockingIOError:
            return b""
        if not data:
            raise TransportError("end of input on file descriptor")
        return data

    def close(self) -> None:
        if not self._closed and self._owns_fd:
            self._closed = True
            try:
                os.close(self._fd)
            except OSError:
                pass
        else:
            self._closed = True


class SerialLikeAdapter:
    """Adapt pyserial-like objects with read(size) and a timeout attribute."""

    def __init__(self, port: Any) -> None:
        self._port = port

    def write(self, data: bytes) -> None:
        self._port.write(data)
        flush = getattr(self._port, "flush", None)
        if callable(flush):
            flush()

    def read(self, max_bytes: int, timeout: float) -> bytes:
        try:
            self._port.timeout = max(0.0, timeout)
        except Exception:
            pass
        waiting = getattr(self._port, "in_waiting", None)
        if isinstance(waiting, int):
            data = self._port.read(1)
            if not data:
                return b""
            extra = min(max_bytes - 1, self._port.in_waiting or 0)
            if extra > 0:
                data += self._port.read(extra)
            return bytes(data)
        data = self._port.read(max_bytes)
        if not isinstance(data, (bytes, bytearray)):
            return b""
        return bytes(data)

    def close(self) -> None:
        close = getattr(self._port, "close", None)
        if callable(close):
            close()


def coerce_transport(transport: Any) -> Any:
    """Accept a transport (read(max_bytes, timeout)) or pyserial-like port."""
    if transport is None:
        raise TypeError("a transport is required")
    if not (hasattr(transport, "read") and hasattr(transport, "write")):
        raise TypeError("transport must provide write(data) and read(...)")
    try:
        sig = inspect.signature(transport.read)
    except (TypeError, ValueError):
        return SerialLikeAdapter(transport)
    positional = [
        p for p in sig.parameters.values()
        if p.kind in (inspect.Parameter.POSITIONAL_ONLY,
                      inspect.Parameter.POSITIONAL_OR_KEYWORD)
    ]
    has_varargs = any(
        p.kind == inspect.Parameter.VAR_POSITIONAL
        for p in sig.parameters.values()
    )
    if has_varargs or len(positional) >= 2:
        return transport
    return SerialLikeAdapter(transport)


def open_serial(port: str, baud: int = DEFAULT_BAUD) -> SerialTransport:
    return SerialTransport(port, baud)


# ---------------------------------------------------------------------------
# Session


@dataclass
class _PendingFrame:
    frame: bytes
    seq: int
    msg_type: int
    sent_at: float
    attempts: int = 1


@dataclass
class _Waiter:
    event_cls: Any
    predicate: Optional[Callable[[Any], bool]]
    result: Any = None
    done: bool = False


class HostSession:
    """Native protocol host session over a serial-like transport."""

    def __init__(
        self,
        transport: Any,
        *,
        ack_timeout: float = DEFAULT_ACK_TIMEOUT,
        heartbeat_interval: float = DEFAULT_HEARTBEAT_INTERVAL,
        client_name: str = "ninotnc_host",
        host_max_frame: int = DEFAULT_HOST_MAX_FRAME,
        host_features: int = SUPPORTED_FEATURES,
        max_frame: int = MAX_FRAME,
    ) -> None:
        self.transport = coerce_transport(transport)
        self.ack_timeout = float(ack_timeout)
        self.heartbeat_interval = float(heartbeat_interval)
        self.client_name = client_name
        self.host_max_frame = int(host_max_frame)
        self.host_features = int(host_features) & 0xFFFFFFFF
        # Requests are correlated by sequence, outcomes by non-unique tag.
        self._send_tags: dict[int, int] = {}
        self._outstanding: list[int] = []
        self._decoder = FrameDecoder(max_decoded=max_frame)
        self.event_queue: "queue.Queue[Any]" = queue.Queue()
        self._callbacks: list[Callable[[Any], Any]] = []
        self._typed_callbacks: dict[type, list[Callable[[Any], Any]]] = {}
        self._waiters: list[_Waiter] = []
        self.hello_ack: Optional[HelloAck] = None
        self.handshaken = False
        self.closed = False
        self.bootloader_mode = False
        self.last_pong: Optional[Pong] = None
        self.ping_token = 0
        self.last_rx_time: Optional[float] = None
        self.last_tx_time = time.monotonic()
        self._last_ping_time = self.last_tx_time
        self.last_parse_error: Optional[str] = None
        self.malformed_messages = 0
        self._reset_session_state()

    def _reset_session_state(self) -> None:
        self.host_seq = 1
        self.expected_modem_seq = 1
        self.last_acked_modem_seq = 0
        self._pending: Optional[_PendingFrame] = None

    @property
    def lease_ms(self) -> int:
        if self.hello_ack is None:
            return DEFAULT_LEASE_MS
        return self.hello_ack.lease_ms

    @property
    def capabilities(self) -> Optional[Capabilities]:
        if self.hello_ack is None:
            return None
        return self.hello_ack.capabilities

    @property
    def max_datagram(self) -> int:
        if self.hello_ack is None:
            return MAX_DATAGRAM_DEFAULT
        return self.hello_ack.max_datagram

    @property
    def modem_name(self) -> str:
        return "" if self.hello_ack is None else self.hello_ack.modem_name

    @property
    def fw_version(self) -> str:
        return "" if self.hello_ack is None else self.hello_ack.fw_version

    # -- callbacks and queues ------------------------------------------------

    def subscribe(self, callback: Callable[[Any], Any]) -> Callable[[Any], Any]:
        self._callbacks.append(callback)
        return callback

    add_callback = subscribe

    def on(self, event_type: type, callback: Callable[[Any], Any]) -> Callable[[Any], Any]:
        self._typed_callbacks.setdefault(event_type, []).append(callback)
        return callback

    def pop_event(self) -> Any:
        return self.event_queue.get_nowait()

    def drain_events(self) -> list[Any]:
        items: list[Any] = []
        while True:
            try:
                items.append(self.event_queue.get_nowait())
            except queue.Empty:
                return items

    def _dispatch(self, obj: Any) -> None:
        for waiter in list(self._waiters):
            if waiter.done:
                continue
            if not isinstance(obj, waiter.event_cls):
                continue
            if waiter.predicate is not None and not waiter.predicate(obj):
                continue
            waiter.result = obj
            waiter.done = True
        self.event_queue.put(obj)
        for callback in list(self._callbacks):
            callback(obj)
        for callback in list(self._typed_callbacks.get(type(obj), ())):
            callback(obj)

    def _add_waiter(self, event_cls: Any,
                    predicate: Optional[Callable[[Any], bool]] = None) -> _Waiter:
        waiter = _Waiter(event_cls=event_cls, predicate=predicate)
        self._waiters.append(waiter)
        return waiter

    def _remove_waiter(self, waiter: _Waiter) -> None:
        try:
            self._waiters.remove(waiter)
        except ValueError:
            pass

    # -- low level send ------------------------------------------------------

    def _write(self, data: bytes) -> None:
        try:
            self.transport.write(data)
        except (OSError, TransportError):
            self._synthesize_link_closed()
            raise
        self.last_tx_time = time.monotonic()

    def _send_unsequenced(self, msg_type: int, payload: bytes = b"", *,
                          ack: int = 0) -> bytes:
        frame = encode_frame(msg_type, payload, seq=0, ack=ack)
        self._write(frame)
        return frame

    def _send_ack(self, seq: int) -> None:
        self._send_unsequenced(MSG_ACK, b"", ack=seq & 0xFFFF)

    def _alloc_host_seq(self) -> int:
        seq = self.host_seq
        self.host_seq = next_sequence(seq)
        return seq

    def _send_ping(self, token: Optional[int] = None) -> int:
        if token is None:
            self.ping_token = (self.ping_token + 1) & 0xFFFFFFFF
            if self.ping_token == 0:
                self.ping_token = 1
            token = self.ping_token
        self._send_unsequenced(MSG_PING, encode_ping(token))
        self._last_ping_time = self.last_tx_time
        return token & 0xFFFFFFFF

    # -- timers and input pumping -------------------------------------------

    def _check_lease(self, now: float) -> None:
        if (self.handshaken and not self.closed and self.lease_ms
                and now >= self._lease_deadline()):
            self._synthesize_link_closed()
            raise TransportError("host lease expired; call handshake() again")

    def _lease_deadline(self) -> float:
        last_rx = self.last_rx_time
        if last_rx is None:
            last_rx = self.last_tx_time
        return min(last_rx, self.last_tx_time) + self.lease_ms / 1000.0

    def _service_timers(self) -> None:
        now = time.monotonic()
        self._check_lease(now)
        if self._pending is not None and now - self._pending.sent_at >= self.ack_timeout:
            self._write(self._pending.frame)
            self._pending.sent_at = now
            self._pending.attempts += 1
        if (self.handshaken and not self.closed and not self.bootloader_mode
                and now - self._last_ping_time >= self.heartbeat_interval
                and (self._pending is not None
                     or now - self.last_tx_time >= self.heartbeat_interval)):
            self._send_ping()

    def _next_timer_delay(self, now: float) -> float:
        delays: list[float] = []
        if self.handshaken and not self.closed and self.lease_ms:
            delays.append(max(0.0, self._lease_deadline() - now))
        if self._pending is not None:
            delays.append(max(0.0, self._pending.sent_at + self.ack_timeout - now))
        if self.handshaken and not self.closed and not self.bootloader_mode:
            last_ping_due = self._last_ping_time + self.heartbeat_interval
            if self._pending is None:
                last_ping_due = max(last_ping_due, self.last_tx_time + self.heartbeat_interval)
            delays.append(max(0.0, last_ping_due - now))
        if not delays:
            return 3600.0
        return min(delays)

    def _feed_bytes(self, data: bytes) -> bool:
        handled = False
        for msg in self._decoder.feed(data):
            self._handle_message(msg)
            handled = True
        return handled

    def pump(self, timeout: float = 0.0,
             stop: Optional[Callable[[], bool]] = None) -> bool:
        """Read and process frames, retransmit and heartbeat up to timeout."""
        deadline = time.monotonic() + max(0.0, timeout)
        handled_any = False
        while True:
            self._service_timers()
            if stop is not None and stop():
                break
            now = time.monotonic()
            remaining = deadline - now
            wait = 0.0
            if remaining > 0.0:
                wait = min(remaining, self._next_timer_delay(now))
            try:
                data = self.transport.read(4096, wait)
            except (OSError, TransportError):
                self._synthesize_link_closed()
                raise
            if data:
                handled_any = self._feed_bytes(data) or handled_any
                if time.monotonic() >= deadline or (stop is not None and stop()):
                    break
                continue
            if time.monotonic() >= deadline:
                break
            if wait <= 0.0:
                time.sleep(min(0.001, max(0.0, deadline - time.monotonic())))
        return handled_any

    def wait_for(self, event_cls: Any,
                 predicate: Optional[Callable[[Any], bool]] = None,
                 timeout: float = 2.0) -> Any:
        """Wait for a future event of event_cls (or tuple of classes)."""
        deadline = time.monotonic() + timeout
        waiter = self._add_waiter(event_cls, predicate)
        try:
            while not waiter.done:
                remaining = deadline - time.monotonic()
                if remaining <= 0.0:
                    name = getattr(event_cls, "__name__", str(event_cls))
                    raise TimeoutError(f"timed out waiting for {name}")
                self.pump(remaining, stop=lambda: waiter.done)
            return waiter.result
        finally:
            self._remove_waiter(waiter)

    # -- incoming message handling ------------------------------------------

    def _handle_message(self, msg: Message) -> None:
        msg_type = msg.type
        now = time.monotonic()
        if msg_type == MSG_HELLO_ACK:
            if self.handshaken or self.closed:
                return
            ack = parse_hello_ack(msg.payload)
            if ack.selected_version != PROTOCOL_VERSION or ack.modem_max_frame < MIN_FRAME:
                raise ProtocolError("incompatible HELLO_ACK")
            self.hello_ack = ack
            self.handshaken = True
            self.closed = False
            self.bootloader_mode = False
            self.last_rx_time = now
            self._dispatch(ack)
            return
        # Bytes queued before a reconnect must not consume sequence 1.
        if not self.handshaken:
            return
        if self.closed:
            if (msg_type == MSG_CLOSED and msg.seq != 0
                    and msg.seq == self.last_acked_modem_seq):
                self._send_ack(msg.seq)
            return
        if msg_type == MSG_ACK:
            self.last_rx_time = now
            if self._pending is not None and msg.ack == self._pending.seq:
                self._pending = None
            return
        if msg_type == MSG_PONG:
            pong = parse_pong(msg.payload)
            self.last_pong = pong
            self.last_rx_time = now
            self._dispatch(pong)
            return
        if msg_type == MSG_ERROR:
            error = parse_error_message(msg.payload)
            self.last_rx_time = now
            self._dispatch(error)
            return
        if msg_type in UNSEQUENCED_TYPES:
            return
        if msg.seq == 0:
            return
        if msg.seq == self.expected_modem_seq:
            self.last_acked_modem_seq = msg.seq
            self.expected_modem_seq = next_sequence(msg.seq)
            self.last_rx_time = now
            self._send_ack(msg.seq)
            try:
                event = self._decode_reliable(msg)
            except ProtocolError as exc:
                self.last_parse_error = str(exc)
                self.malformed_messages += 1
                return
            if isinstance(event, SendResponse):
                tag = self._send_tags.pop(event.corr_seq, None)
                if tag is not None and event.result == 0:
                    self._outstanding.append(tag)
            elif isinstance(event, (Transmitted, Dropped)):
                if event.tag in self._outstanding:
                    self._outstanding.remove(event.tag)
            elif isinstance(event, Closed):
                self._synthesize_link_closed()
                return
            self._dispatch(event)
            return
        if self.last_acked_modem_seq != 0 and msg.seq == self.last_acked_modem_seq:
            self.last_rx_time = now
            self._send_ack(msg.seq)
            return
        # Any other sequence is ignored with no state change.

    def _decode_reliable(self, msg: Message) -> Any:
        msg_type = msg.type
        payload = msg.payload
        if msg_type == MSG_META_LIST:
            return parse_meta_list(payload)
        if msg_type == MSG_IDENTITY_RESPONSE:
            return parse_identity_response(payload)
        if msg_type == MSG_SEND_RESPONSE:
            return parse_send_response(payload)
        if msg_type == MSG_CONFIG_RESPONSE:
            return parse_config_response(payload)
        if msg_type == MSG_CANCEL_RESPONSE:
            return parse_cancel_response(payload)
        if msg_type == MSG_SNAPSHOT_RESPONSE:
            return parse_snapshot_response(payload)
        if msg_type == MSG_TRANSMITTED:
            return parse_transmitted(payload)
        if msg_type == MSG_DROPPED:
            return parse_dropped(payload)
        if msg_type == MSG_RECEIVED:
            return parse_received(payload)
        if msg_type == MSG_LINK_STATE:
            return parse_link_state_payload(payload)
        if msg_type == MSG_CHANNEL_BUSY:
            return parse_channel_busy(payload)
        if msg_type == MSG_CONGESTION:
            return parse_congestion(payload)
        if msg_type == MSG_OCCUPANCY:
            return parse_occupancy(payload)
        if msg_type == MSG_CLOSED:
            return parse_closed(payload)
        return UnknownMessage(msg_type=msg_type, seq=msg.seq, payload=payload)

    # -- session operations --------------------------------------------------

    def _synthesize_link_closed(self) -> None:
        """Close the active local session with LinkClosed drops and Closed.

        Used when the host adapter starts a new session or disconnects
        without the modem having emitted a close (transport loss, reconnect
        or lease expiry). Every accepted datagram still awaiting an outcome
        ends with Dropped(LinkClosed) before Closed is raised.
        """
        if not self.handshaken or self.closed:
            return
        self.closed = True
        self._pending = None
        self._send_tags.clear()
        outstanding, self._outstanding = self._outstanding, []
        for tag in outstanding:
            self._dispatch(Dropped(tag=tag, reason=3))
        self._dispatch(Closed())

    def _require_feature(self, bit: int, name: str) -> None:
        self._require_session()
        features = (self.hello_ack.protocol_features
                    if self.hello_ack is not None else None)
        if features is None or not (features.raw & bit):
            raise RuntimeError(f"modem did not negotiate the {name} extension")

    def handshake(self, timeout: float = 2.0,
                  retry_interval: Optional[float] = None,
                  client_name: Optional[str] = None) -> HelloAck:
        """Send HELLO and wait for HELLO_ACK, starting a new session."""
        name = self.client_name if client_name is None else client_name
        retry = self.ack_timeout if retry_interval is None else float(retry_interval)
        if self.handshaken and not self.closed and not self.bootloader_mode:
            self._synthesize_link_closed()
        self._reset_session_state()
        self._send_tags.clear()
        self._outstanding.clear()
        self.closed = False
        self.bootloader_mode = False
        self.handshaken = False
        self.hello_ack = None
        self._decoder.reset()
        hello_frame = encode_frame(
            MSG_HELLO, encode_hello(name, self.host_max_frame,
                                    self.host_features))
        deadline = time.monotonic() + timeout
        next_send = time.monotonic()
        waiter = self._add_waiter(HelloAck)
        try:
            while not waiter.done:
                now = time.monotonic()
                if now >= deadline:
                    raise TimeoutError("timed out waiting for HELLO_ACK")
                if now >= next_send:
                    self._write(hello_frame)
                    next_send = now + retry
                wait_until = min(deadline, next_send)
                self.pump(max(0.0, wait_until - time.monotonic()),
                          stop=lambda: waiter.done)
            ack = waiter.result
            self.handshaken = True
            self.closed = False
            return ack
        finally:
            self._remove_waiter(waiter)

    def _require_session(self) -> None:
        self._check_lease(time.monotonic())
        if self.bootloader_mode:
            raise RuntimeError("modem is in bootloader mode")
        if not self.handshaken or self.closed:
            raise RuntimeError("no active session; call handshake() first")

    def _wait_until(self, predicate: Callable[[], bool], deadline: float,
                    what: str) -> None:
        while not predicate():
            remaining = deadline - time.monotonic()
            if remaining <= 0.0:
                raise TimeoutError(f"timed out waiting for {what}")
            self.pump(remaining, stop=predicate)

    def _reliable_request(
        self,
        msg_type: int,
        payload: bytes,
        response_cls: Optional[Any] = None,
        *,
        timeout: float = 2.0,
        predicate: Optional[Callable[[Any], bool]] = None,
    ) -> Any:
        self._require_session()
        deadline = time.monotonic() + timeout
        if self._pending is not None:
            self._wait_until(lambda: self._pending is None, deadline, "pending ACK")
            self._require_session()
        assert self.hello_ack is not None
        if len(payload) + MIN_FRAME > self.hello_ack.modem_max_frame:
            raise ValueError("request exceeds modem maximum decoded frame size")
        seq = self._alloc_host_seq()
        if msg_type == MSG_SEND:
            self._send_tags[seq] = struct.unpack_from("<I", payload)[0]
        waiter: Optional[_Waiter] = None
        if response_cls is not None:
            if predicate is None:
                predicate = lambda obj, s=seq: getattr(obj, "corr_seq", None) == s
            waiter = self._add_waiter(response_cls, predicate)
        try:
            frame = encode_frame(msg_type, payload, seq=seq)
            self._pending = _PendingFrame(
                frame=frame,
                seq=seq,
                msg_type=msg_type,
                sent_at=time.monotonic(),
            )
            self._write(frame)
            self._wait_until(lambda: self._pending is None, deadline,
                             f"ACK for {MSG_NAMES.get(msg_type, hex(msg_type))}")
            if waiter is None:
                return None
            self._wait_until(lambda: waiter.done, deadline,
                             getattr(response_cls, "__name__", str(response_cls)))
            return waiter.result
        finally:
            if waiter is not None:
                self._remove_waiter(waiter)

    def set_identity(self, callsign: str | bytes,
                     timeout: float = 2.0) -> IdentityResponse:
        return self._reliable_request(
            MSG_SET_IDENTITY, encode_set_identity(callsign),
            IdentityResponse, timeout=timeout)

    def send(self, datagram: bytes, to: LinkAddress, from_: LinkAddress, *,
             protocol: int = 0, tag: int = 0, expedited: bool = False,
             report_wanted: bool = False,
             timeout: float = 2.0) -> SendResponse:
        payload = encode_send(
            datagram, to, from_, tag=tag, protocol=protocol,
            expedited=expedited, report_wanted=report_wanted)
        return self._reliable_request(
            MSG_SEND, payload, SendResponse, timeout=timeout)

    def set_config(self, *, keyup_ms: Optional[int] = None,
                   preamble_ms: Optional[int] = None,
                   tail_ms: Optional[int] = None,
                   timeout: float = 2.0) -> ConfigResponse:
        self._require_feature(FEAT_MANAGEMENT_CONFIG, "management/config")
        payload = encode_set_config(
            keyup_ms=keyup_ms, preamble_ms=preamble_ms, tail_ms=tail_ms)
        return self._reliable_request(
            MSG_SET_CONFIG, payload, ConfigResponse, timeout=timeout)

    def cancel_tag(self, tag: int, timeout: float = 2.0) -> CancelResponse:
        return self._reliable_request(
            MSG_CANCEL_TAG, encode_cancel_tag(tag), CancelResponse,
            timeout=timeout)

    def cancel_address(self, address: LinkAddress,
                       timeout: float = 2.0) -> CancelResponse:
        return self._reliable_request(
            MSG_CANCEL_ADDRESS, encode_cancel_address(address), CancelResponse,
            timeout=timeout)

    def snapshot(self, timeout: float = 2.0) -> SnapshotResponse:
        return self._reliable_request(
            MSG_SNAPSHOT, b"", SnapshotResponse, timeout=timeout)

    def meta_get(self, keys: Optional[Iterable[int]] = None,
                 timeout: float = 2.0) -> MetaList:
        self._require_feature(FEAT_METADATA, "metadata")
        key_list = [] if keys is None else [int(k) & 0xFFFF for k in keys]
        if len(key_list) > 0xFFFF:
            raise ValueError("too many metadata keys")
        payload = struct.pack("<H", len(key_list))
        payload += b"".join(struct.pack("<H", key) for key in key_list)
        return self._reliable_request(
            MSG_META_GET, payload, MetaList, timeout=timeout)

    def ping(self, timeout: float = 1.0, token: Optional[int] = None) -> Pong:
        self._require_session()
        deadline = time.monotonic() + timeout
        if token is None:
            self.ping_token = (self.ping_token + 1) & 0xFFFFFFFF
            if self.ping_token == 0:
                self.ping_token = 1
            token = self.ping_token
        token &= 0xFFFFFFFF
        waiter = self._add_waiter(Pong, lambda p, t=token: p.token == t)
        try:
            self._send_unsequenced(MSG_PING, encode_ping(token))
            self._wait_until(lambda: waiter.done, deadline, "PONG")
            return waiter.result
        finally:
            self._remove_waiter(waiter)

    def close_session(self, timeout: float = 2.0,
                      wait_closed: bool = True) -> bool:
        """Send CLOSE; wait for transport ACK and optionally the CLOSED event."""
        self._require_session()
        deadline = time.monotonic() + timeout
        waiter = self._add_waiter(Closed) if wait_closed else None
        try:
            remaining = max(0.0, deadline - time.monotonic())
            self._reliable_request(MSG_CLOSE, b"", None, timeout=remaining)
            if waiter is None:
                return False
            self._wait_until(lambda: waiter.done, deadline, "CLOSED")
            return True
        finally:
            if waiter is not None:
                self._remove_waiter(waiter)

    def enter_bootloader(self, timeout: float = 2.0) -> bytes:
        """Send ENTER_BOOTLOADER and return any raw bytes after the ACK.

        Stops as soon as either the transport ACK is seen or the bootloader's
        raw 'K' appears after the request. The returned bytes usually include
        the raw 'K' if it arrived in the same serial read as the ACK. No more
        native frames are sent or processed after this call returns.
        """
        self._require_feature(FEAT_PROFILE_EXTENSIONS, "profile extensions")
        deadline = time.monotonic() + timeout
        if self._pending is not None:
            self._wait_until(lambda: self._pending is None, deadline, "pending ACK")
            self._require_session()
        seq = self._alloc_host_seq()
        frame = encode_frame(MSG_ENTER_BOOTLOADER, b"", seq=seq)
        self._pending = _PendingFrame(
            frame=frame,
            seq=seq,
            msg_type=MSG_ENTER_BOOTLOADER,
            sent_at=time.monotonic(),
        )
        self._write(frame)

        def entered() -> bool:
            return (self._pending is None
                    or self._decoder.peek_buffered() == b"K")

        try:
            while not entered():
                remaining = deadline - time.monotonic()
                if remaining <= 0.0:
                    raise TimeoutError(
                        "timed out waiting for ENTER_BOOTLOADER ACK or K")
                self.pump(remaining, stop=entered)
            leftover = self._decoder.take_buffered()
            self._pending = None
            self.bootloader_mode = True
            self._decoder.reset()
            self._synthesize_link_closed()
            return leftover
        except TimeoutError:
            leftover = self._decoder.take_buffered()
            if leftover == b"K":
                self._pending = None
                self.bootloader_mode = True
                self._decoder.reset()
                self._synthesize_link_closed()
                return leftover
            raise

    def disconnect(self) -> None:
        if not self.bootloader_mode:
            self._synthesize_link_closed()
        close = getattr(self.transport, "close", None)
        if callable(close):
            close()

    def __enter__(self) -> "HostSession":
        return self

    def __exit__(self, exc_type: Any, exc: Any, tb: Any) -> None:
        self.disconnect()


# ---------------------------------------------------------------------------
# AX.25 helper (same layout as tools/kiss_demo.py)


def encode_call(call: str, ssid: int, crh: bool, last: bool) -> bytes:
    base = (call.upper() + "      ")[:6]
    out = bytearray((ord(ch) << 1) & 0xFE for ch in base)
    ssid_byte = 0x60 | ((ssid & 0x0F) << 1)
    if crh:
        ssid_byte |= 0x80
    if last:
        ssid_byte |= 0x01
    out.append(ssid_byte)
    return bytes(out)


def build_ax25_ui_frame(dest: str, dest_ssid: int, src: str, src_ssid: int,
                        info: bytes) -> bytes:
    dest_field = encode_call(dest, dest_ssid, crh=True, last=False)
    src_field = encode_call(src, src_ssid, crh=False, last=True)
    return dest_field + src_field + bytes([0x03, 0xF0]) + bytes(info)


# ---------------------------------------------------------------------------
# Output formatting helpers


def _format_meta_value(item: MetaItem) -> str:
    if item.type == 6:
        return str(item.value)
    if item.type == 7:
        return bytes(item.value).hex()
    return str(item.value)


def format_event(obj: Any) -> str:
    if isinstance(obj, HelloAck):
        caps = ", ".join(obj.capabilities.names()) or "none"
        feats = ", ".join(obj.protocol_features.names()) or "none"
        return (
            f"HELLO_ACK protocol={obj.selected_version} modem={obj.modem_name!r} "
            f"firmware={obj.fw_version!r} max_frame={obj.modem_max_frame} "
            f"max_datagram={obj.max_datagram} clock_hz={obj.clock_hz} "
            f"lease_ms={obj.lease_ms} ack_timeout_ms={obj.ack_timeout_ms} "
            f"capabilities=0x{obj.capabilities.raw:08x} [{caps}] "
            f"features=0x{obj.protocol_features.raw:08x} [{feats}]"
        )
    if isinstance(obj, Transmitted):
        fmt = "none" if obj.format is None else str(obj.format)
        return (
            f"TRANSMITTED tag=0x{obj.tag:08x} to={obj.to} burst={obj.burst} "
            f"format={fmt} rate_bps={obj.rate_bps} "
            f"time_ticks={obj.time_ticks} airtime_ticks={obj.airtime_ticks}"
        )
    if isinstance(obj, Dropped):
        return (
            f"DROPPED tag=0x{obj.tag:08x} reason={obj.reason_name} "
            f"({obj.reason})"
        )
    if isinstance(obj, Received):
        parts = [
            f"RECEIVED len={obj.datagram_len} protocol=0x{obj.protocol:02x}",
            f"addressing={obj.addressing_name}",
        ]
        if obj.from_addr is not None:
            parts.append(f"from={obj.from_addr}")
        if obj.for_addr is not None:
            parts.append(f"for={obj.for_addr}")
        if obj.quality_db is not None:
            parts.append(f"quality={obj.quality_db:.2f} dB")
        parts.append(f"data={_format_datagram(obj.datagram)}")
        return " ".join(parts)
    if isinstance(obj, LinkState):
        fmt = "none" if obj.format is None else str(obj.format)
        rate = "none" if obj.rate_bps is None else str(obj.rate_bps)
        rec = ("none" if obj.recommended_rate_bps is None
               else str(obj.recommended_rate_bps))
        text = (
            f"LINK_STATE address={obj.address} located={obj.located} "
            f"format={fmt} rate_bps={rate} recommended_rate_bps={rec} "
            f"knowledge={obj.knowledge_name} age_ms={obj.age_ms} "
            f"datagram_room={obj.datagram_room} burst_room={obj.burst_room} "
            f"gone={obj.gone}"
        )
        if obj.reply_wait_typical_ms is not None:
            text += (
                f" reply_wait_ms={obj.reply_wait_typical_ms}/"
                f"{obj.reply_wait_upper_ms}"
            )
        if obj.path_state is not None:
            text += f" path_state={obj.path_state_name}"
        return text
    if isinstance(obj, ChannelBusy):
        return f"CHANNEL_BUSY busy={obj.busy}"
    if isinstance(obj, Congestion):
        return f"CONGESTION address={obj.address} writable={obj.writable}"
    if isinstance(obj, Occupancy):
        def share(s: OccupancyShare) -> str:
            return (f"busy={s.busy:.3f} own={s.own:.3f} "
                    f"others={s.others_read:.3f} unreadable={s.unreadable:.3f}")
        return (
            f"OCCUPANCY time_ticks={obj.time_ticks} "
            f"minute[{share(obj.last_minute)}] "
            f"ten_minutes[{share(obj.last_ten_minutes)}]"
        )
    if isinstance(obj, Closed):
        return "CLOSED"
    if isinstance(obj, Pong):
        return f"PONG token=0x{obj.token:08x} modem_tick={obj.modem_tick}"
    if isinstance(obj, ErrorMessage):
        return f"ERROR code={obj.code} text={obj.text!r}"
    if isinstance(obj, IdentityResponse):
        return (
            f"IDENTITY_RESPONSE corr_seq={obj.corr_seq} "
            f"result={obj.result_name} ({obj.result})"
        )
    if isinstance(obj, SendResponse):
        return (
            f"SEND_RESPONSE corr_seq={obj.corr_seq} "
            f"result={obj.result_name} ({obj.result})"
        )
    if isinstance(obj, CancelResponse):
        return f"CANCEL_RESPONSE corr_seq={obj.corr_seq} count={obj.count}"
    if isinstance(obj, ConfigResponse):
        return (f"CONFIG_RESPONSE corr_seq={obj.corr_seq} "
                f"result={obj.result_name} ({obj.result})")
    if isinstance(obj, SnapshotResponse):
        parts = [f"SNAPSHOT_RESPONSE corr_seq={obj.corr_seq} count={len(obj.entries)}"]
        parts.extend(format_event(entry) for entry in obj.entries)
        return " | ".join(parts)
    if isinstance(obj, MetaList):
        parts = [f"META_LIST corr_seq={obj.corr_seq} count={len(obj.items)}"]
        parts.extend(format_meta_item(item) for item in obj.items)
        return " | ".join(parts)
    if isinstance(obj, MetaItem):
        return format_meta_item(obj)
    if isinstance(obj, UnknownMessage):
        return (
            f"UNKNOWN type=0x{obj.msg_type:02x} seq={obj.seq} "
            f"payload={obj.payload.hex()}"
        )
    return repr(obj)


def format_meta_item(item: MetaItem) -> str:
    return (
        f"0x{item.key:04x} {item.key_name} "
        f"({item.type_name}, {len(item.raw)} bytes): {_format_meta_value(item)}"
    )


def _format_datagram(data: bytes) -> str:
    try:
        text = data.decode("ascii")
        if all(32 <= ord(ch) < 127 for ch in text):
            return repr(text)
    except UnicodeDecodeError:
        pass
    return data.hex()


# ---------------------------------------------------------------------------
# CLI


def _parse_key(text: str) -> int:
    try:
        value = int(text, 0)
    except ValueError:
        value = int(text, 16)
    if not (0 <= value <= 0xFFFF):
        raise argparse.ArgumentTypeError("metadata key must be 0..0xffff")
    return value


def _print_hello_ack(ack: HelloAck) -> None:
    print(f"protocol: {ack.selected_version}")
    print(f"modem: {ack.modem_name}")
    print(f"firmware: {ack.fw_version}")
    print(f"max frame: {ack.modem_max_frame} bytes")
    print(f"max datagram: {ack.max_datagram} bytes")
    print(f"clock: {ack.clock_hz} Hz")
    print(f"lease: {ack.lease_ms} ms")
    print(f"ack timeout: {ack.ack_timeout_ms} ms")
    names = ", ".join(ack.capabilities.names()) or "none"
    print(f"capabilities: 0x{ack.capabilities.raw:08x} ({names})")
    feats = ", ".join(ack.protocol_features.names()) or "none"
    print(f"protocol features: 0x{ack.protocol_features.raw:08x} ({feats})")


def _drain_and_print(session: HostSession, *, show_pong: bool = False) -> None:
    for event in session.drain_events():
        if isinstance(event, Pong) and not show_pong:
            continue
        print(format_event(event), flush=True)


def _open_cli_session(args: argparse.Namespace) -> HostSession:
    transport = SerialTransport(args.port, args.baud)
    return HostSession(transport, client_name=args.client_name)


def _cmd_info(session: HostSession, args: argparse.Namespace) -> int:
    ack = session.handshake(timeout=args.timeout)
    _print_hello_ack(ack)
    return 0


def _cmd_meta(session: HostSession, args: argparse.Namespace) -> int:
    session.handshake(timeout=args.timeout)
    keys = args.key if args.key else None
    result = session.meta_get(keys, timeout=args.timeout)
    print(f"metadata items: {len(result.items)}")
    for item in result.items:
        print(format_meta_item(item))
    return 0


def _cmd_status(session: HostSession, args: argparse.Namespace) -> int:
    ack = session.handshake(timeout=args.timeout)
    print(f"modem: {ack.modem_name}")
    print(f"firmware: {ack.fw_version}")
    print(f"clock: {ack.clock_hz} Hz")
    names = ", ".join(ack.capabilities.names()) or "none"
    print(f"capabilities: 0x{ack.capabilities.raw:08x} ({names})")
    feats = ", ".join(ack.protocol_features.names()) or "none"
    print(f"protocol features: 0x{ack.protocol_features.raw:08x} ({feats})")
    result = session.meta_get(None, timeout=args.timeout)
    print(f"metadata: {len(result.items)} items")
    for item in result.items:
        print(f"  {format_meta_item(item)}")
    return 0


def _cmd_send_hello(session: HostSession, args: argparse.Namespace) -> int:
    session.handshake(timeout=args.timeout)
    identity = args.identity.upper()
    identity_response = session.set_identity(identity, timeout=args.timeout)
    print(f"identity {identity}: {identity_response.result_name}")
    if identity_response.result != 0:
        return 1
    frame = build_ax25_ui_frame("CQ", 0, "HELLO", 0, b"hello world")
    tag = 1
    response = session.send(
        frame,
        LinkAddress.everyone(),
        LinkAddress.from_ascii(identity),
        protocol=0x00,
        tag=tag,
        timeout=args.timeout,
    )
    print(f"send result: {response.result_name}")
    if response.result != 0:
        return 1
    print(f"sent {len(frame)} byte AX.25 UI frame: HELLO>CQ: hello world")
    event = session.wait_for(
        (Transmitted, Dropped),
        predicate=lambda ev: ev.tag == tag,
        timeout=args.wait,
    )
    print(format_event(event))
    return 0 if isinstance(event, Transmitted) else 1


def _cmd_monitor(session: HostSession, args: argparse.Namespace) -> int:
    session.handshake(timeout=args.timeout)
    if args.identity:
        response = session.set_identity(args.identity.upper(), timeout=args.timeout)
        print(f"identity {args.identity.upper()}: {response.result_name}")
    if args.seconds is None:
        print("monitoring (Ctrl-C to stop) ...")
        deadline = None
    else:
        print(f"monitoring for {args.seconds:g} s ...")
        deadline = time.monotonic() + args.seconds
    _drain_and_print(session)
    try:
        while deadline is None or time.monotonic() < deadline:
            if deadline is None:
                wait = 0.1
            else:
                wait = min(0.1, max(0.0, deadline - time.monotonic()))
            session.pump(wait)
            _drain_and_print(session)
    except KeyboardInterrupt:
        print("stopped")
    return 0


def _cmd_config(session: HostSession, args: argparse.Namespace) -> int:
    session.handshake(timeout=args.timeout)
    if (args.keyup_ms is None and args.preamble_ms is None and
            args.tail_ms is None):
        result = session.meta_get(
            [CONFIG_KEY_KEYUP_MS, CONFIG_KEY_PREAMBLE_MS,
             CONFIG_KEY_TAIL_MS, 0x0303], timeout=args.timeout)
        for item in result.items:
            print(format_meta_item(item))
        return 0
    response = session.set_config(
        keyup_ms=args.keyup_ms, preamble_ms=args.preamble_ms,
        tail_ms=args.tail_ms, timeout=args.timeout)
    print(format_event(response))
    if response.result != 0:
        return 1
    result = session.meta_get(
        [CONFIG_KEY_KEYUP_MS, CONFIG_KEY_PREAMBLE_MS,
         CONFIG_KEY_TAIL_MS, 0x0303], timeout=args.timeout)
    for item in result.items:
        print(format_meta_item(item))
    return 0


def _cmd_close(session: HostSession, args: argparse.Namespace) -> int:
    session.handshake(timeout=args.timeout)
    session.close_session(timeout=args.timeout, wait_closed=True)
    _drain_and_print(session)
    print("session closed")
    return 0


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("--port", required=True, help="serial device, e.g. /dev/ttyACM0")
    parser.add_argument("--baud", type=int, default=DEFAULT_BAUD,
                        help=f"serial baud rate (default {DEFAULT_BAUD})")
    parser.add_argument("--timeout", type=float, default=2.0,
                        help="request timeout in seconds (default 2.0)")
    parser.add_argument("--client-name", default="ninotnc_host",
                        help="client name sent in HELLO")
    sub = parser.add_subparsers(dest="command", required=True)

    sub.add_parser("info", help="handshake and print HELLO_ACK fields")

    meta = sub.add_parser("meta", help="query metadata TLVs")
    meta.add_argument("--key", action="extend", nargs="+", type=_parse_key,
                      metavar="KEY",
                      help="metadata key(s), decimal or 0x-prefixed hex")

    sub.add_parser("status", help="print modem, firmware, clock, caps, metadata")

    hello = sub.add_parser("send-hello", help="set identity and send HELLO>CQ UI frame")
    hello.add_argument("--identity", default="M0LTE",
                       help="callsign to set (default M0LTE)")
    hello.add_argument("--wait", type=float, default=30.0,
                       help="seconds to wait for TRANSMITTED or DROPPED")

    monitor = sub.add_parser("monitor", help="listen and print modem events")
    monitor.add_argument("--seconds", type=float, default=None,
                         help="seconds to monitor (default until Ctrl-C)")
    monitor.add_argument("--identity", default=None,
                         help="optional callsign to set before monitoring")

    cfg = sub.add_parser("config",
                         help="read or set TX key-up, preamble and tail timing")
    cfg.add_argument("--keyup-ms", type=int, default=None,
                     help="silent PTT key-up lead in ms (0..2550)")
    cfg.add_argument("--preamble-ms", type=int, default=None,
                     help="NinoTNC preamble TXDELAY in ms (0..2550; PSK and C4FSK images)")
    cfg.add_argument("--tail-ms", type=int, default=None,
                     help="PTT hold after audio end in ms (0..2550)")

    sub.add_parser("close", help="send CLOSE and wait for CLOSED")
    return parser


def main(argv: Optional[list[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)
    commands = {
        "info": _cmd_info,
        "meta": _cmd_meta,
        "status": _cmd_status,
        "send-hello": _cmd_send_hello,
        "monitor": _cmd_monitor,
        "config": _cmd_config,
        "close": _cmd_close,
    }
    session: Optional[HostSession] = None
    try:
        session = _open_cli_session(args)
        return commands[args.command](session, args)
    except (TimeoutError, ProtocolError, TransportError, RuntimeError, OSError, ValueError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    finally:
        if session is not None:
            try:
                session.disconnect()
            except Exception:
                pass


if __name__ == "__main__":
    raise SystemExit(main())
