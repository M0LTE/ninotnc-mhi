#!/usr/bin/env python3
"""Tests for tools/ninotnc_host.py and tools/ninotnc_flash.py (no serial port)."""
from __future__ import annotations

import collections
import pathlib
import re
import struct
import sys
import tempfile
import time
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import ninotnc_flash as flash  # noqa: E402
import ninotnc_host as host  # noqa: E402


# ---------------------------------------------------------------------------
# In-process fakes


class FakeTransport:
    """Serial-like transport (write + read(max_bytes, timeout))."""

    def __init__(self) -> None:
        self.rx = bytearray()
        self.write_chunks: list[bytes] = []
        self.on_write = None
        self.tick = None
        self.closed = False

    def inject(self, data: bytes) -> None:
        self.rx.extend(data)

    def write(self, data: bytes) -> None:
        data = bytes(data)
        if not data:
            return
        self.write_chunks.append(data)
        if self.on_write is not None:
            self.on_write(data)

    def read(self, max_bytes: int, timeout: float) -> bytes:
        if self.tick is not None:
            self.tick()
        deadline = time.monotonic() + max(0.0, timeout)
        while not self.rx:
            if self.tick is not None:
                self.tick()
            remaining = deadline - time.monotonic()
            if remaining <= 0.0:
                return b""
            time.sleep(min(0.001, remaining))
            if self.tick is not None:
                self.tick()
        count = min(max_bytes, len(self.rx))
        data = bytes(self.rx[:count])
        del self.rx[:count]
        return data

    def written(self) -> bytes:
        return b"".join(self.write_chunks)

    def close(self) -> None:
        self.closed = True


def valid_ihex_line(line: str) -> bool:
    if not line.startswith(":"):
        return False
    try:
        raw = bytes.fromhex(line[1:])
    except ValueError:
        return False
    return len(raw) >= 5 and len(raw) == raw[0] + 5 and (sum(raw) & 0xFF) == 0


class BootloaderResponder:
    """Stock bootloader ASCII/Intel HEX protocol responder."""

    def __init__(self, version: str = "d", fail_line: int | None = None,
                 fail_code: str = "N") -> None:
        self.version = version
        self.fail_line = fail_line
        self.fail_code = fail_code
        self.buf = bytearray()
        self.lines: list[str] = []
        self.resets = 0
        self.done = False

    def feed(self, data: bytes) -> bytes:
        out = bytearray()
        for byte in data:
            self.buf.append(byte)
            if len(self.buf) == 1 and byte == ord("V"):
                out.extend(self.version.encode("ascii"))
                self.buf.clear()
            elif len(self.buf) == 1 and byte == ord("R"):
                self.resets += 1
                out.extend(b"K")
                self.buf.clear()
            elif byte == ord("\n"):
                line = bytes(self.buf[:-1]).decode("ascii", errors="replace")
                self.buf.clear()
                self.lines.append(line)
                index = len(self.lines)
                if self.fail_line == index:
                    out.extend(self.fail_code.encode("ascii"))
                elif line.lower() == flash.EOF_RECORD:
                    if valid_ihex_line(line):
                        self.done = True
                        out.extend(b"Z")
                    else:
                        out.extend(b"N")
                elif valid_ihex_line(line):
                    out.extend(b"K")
                else:
                    out.extend(b"X")
        return bytes(out)


class FakeNativeModem:
    """In-process fake of the native host protocol modem."""

    def __init__(self, transport: FakeTransport, *, version: str = "d",
                 ack_timeout: float = 0.02,
                 suppress_bootloader_k: bool = False) -> None:
        self.transport = transport
        self.ack_timeout = ack_timeout
        self.suppress_bootloader_k = suppress_bootloader_k
        self.capability_bits = (1, 2, 3, 8, 9, 10)
        self.capabilities = sum(1 << bit for bit in self.capability_bits)
        self.supported_features = (host.FEAT_METADATA |
                                   host.FEAT_MANAGEMENT_CONFIG |
                                   host.FEAT_PROFILE_EXTENSIONS)
        self.protocol_features = 0
        self.modem_name = "N9600A native modem"
        self.fw_version = "0.4.0"
        self.clock_hz = 66_000_000
        self.max_frame = 640
        self.max_datagram = 512
        self.lease_ms = 5000
        self.ack_timeout_ms = 400
        self.hello_count = 0
        self.hello_fields: dict | None = None
        self.host_rx = bytearray()
        self.bootloader_mode = False
        self.bootloader_entered = False
        self.bootloader_responder = BootloaderResponder(version)
        self.expected_host_seq = 1
        self.last_acked_host_seq = 0
        self.modem_seq = 1
        self.outbox: collections.deque = collections.deque()
        self.pending_reliable: dict | None = None
        self.tx_queue: list[dict] = []
        self.links: list[dict] = []
        self.link_room = 256
        self.identity: str | None = None
        self.tx_config = {"keyup_ms": 0, "preamble_ms": 50, "tail_ms": 20}
        self.metadata: list[tuple[int, int, object]] = [
            (0x0001, 6, "N9600A native modem"),
            (0x0002, 6, "0.4.0"),
            (0x0003, 6, "N9600A4r2"),
            (0x0004, 6, "dsPIC33EP256GP502"),
            (0x0005, 3, 66_360_000),
            (0x0100, 6, "1200 AFSK AX.25"),
            (0x0101, 6, "AFSK"),
            (0x0102, 6, "AX.25 HDLC"),
            (0x0103, 3, 1200),
            (0x0104, 3, 1200),
            (0x0105, 3, 1700),
            (0x0106, 3, 12000),
            (0x0107, 2, 512),
            (0x0108, 2, 0),
            (0x0200, 5, -1234),
            (0x0201, 5, -350),
            (0x0202, 1, 0x0F),
            (0x0203, 1, 0),
            (0x0204, 4, 123_456_789),
        ]
        self.auto_transmit = True
        self.drop_tags: dict[int, int] = {}
        self.force_queue_full = False
        self.closing = False
        self.closed = False
        self.modem_tick = 1000
        self.next_burst = 1
        self.host_raw_frames: list[bytes] = []
        self.host_messages: list[host.Message] = []
        self.host_acks: list[int] = []
        self.reliable_requests_processed: list[int] = []
        self.retransmits = 0
        self.ping_tokens: list[int] = []
        self.drop_next_reliable_ack = 0
        self.ignore_host_acks = 0
        transport.on_write = self.on_host_write
        transport.tick = self.tick

    # -- sending to host -----------------------------------------------------

    def _send_raw(self, data: bytes) -> None:
        self.transport.inject(data)

    def _send_unsequenced(self, msg_type: int, payload: bytes = b"", *,
                          ack: int = 0) -> None:
        self._send_raw(host.encode_frame(msg_type, payload, seq=0, ack=ack))

    def queue_reliable(self, msg_type: int, payload: bytes) -> None:
        self.outbox.append((msg_type, payload))

    def send_error(self, code: int, text: str) -> None:
        raw = text.encode("utf-8")
        payload = struct.pack("<HB", code, len(raw)) + raw
        self._send_unsequenced(host.MSG_ERROR, payload)

    def tick(self) -> None:
        if self.bootloader_mode or self.closed:
            return
        now = time.monotonic()
        if self.pending_reliable is not None:
            if now - self.pending_reliable["sent_at"] >= self.ack_timeout:
                self.pending_reliable["sent_at"] = now
                self.retransmits += 1
                self._send_raw(self.pending_reliable["frame"])
            return
        if self.outbox:
            msg_type, payload = self.outbox.popleft()
            seq = self.modem_seq
            self.modem_seq = host.next_sequence(seq)
            frame = host.encode_frame(msg_type, payload, seq=seq)
            self.pending_reliable = {
                "seq": seq,
                "frame": frame,
                "sent_at": now,
                "msg_type": msg_type,
            }
            self._send_raw(frame)

    # -- receiving from host -------------------------------------------------

    def on_host_write(self, data: bytes) -> None:
        if self.bootloader_mode:
            out = self.bootloader_responder.feed(data)
            if out:
                self._send_raw(out)
            return
        index = 0
        while index < len(data):
            if self.bootloader_mode:
                out = self.bootloader_responder.feed(data[index:])
                if out:
                    self._send_raw(out)
                return
            byte = data[index]
            index += 1
            if byte == 0:
                chunk = bytes(self.host_rx)
                self.host_rx.clear()
                if not chunk:
                    continue
                try:
                    raw = host.cobs_decode(chunk)
                    msg = host.decode_frame(raw)
                except Exception:
                    continue
                self.host_raw_frames.append(raw)
                self.host_messages.append(msg)
                self._handle_message(msg)
                continue
            self.host_rx.append(byte)

    def _handle_message(self, msg: host.Message) -> None:
        if msg.type == host.MSG_HELLO:
            self._handle_hello(msg)
            return
        if msg.type == host.MSG_ACK:
            self.host_acks.append(msg.ack)
            if self.pending_reliable is not None and msg.ack == self.pending_reliable["seq"]:
                if self.ignore_host_acks > 0:
                    self.ignore_host_acks -= 1
                    return
                self.pending_reliable = None
                if self.closing and not self.outbox:
                    self.closed = True
            return
        if self.closed or self.closing:
            return
        if msg.type == host.MSG_PING:
            if len(msg.payload) == 4:
                token = struct.unpack("<I", msg.payload)[0]
                self.ping_tokens.append(token)
                self.modem_tick += 100
                self._send_unsequenced(
                    host.MSG_PONG, struct.pack("<IQ", token, self.modem_tick))
            return
        if msg.type in host.UNSEQUENCED_TYPES:
            return
        if msg.seq == self.expected_host_seq:
            self.last_acked_host_seq = msg.seq
            self.expected_host_seq = host.next_sequence(msg.seq)
            if self.drop_next_reliable_ack > 0:
                self.drop_next_reliable_ack -= 1
            else:
                self._send_unsequenced(host.MSG_ACK, ack=msg.seq)
            self.reliable_requests_processed.append(msg.type)
            self._handle_request(msg)
        elif self.last_acked_host_seq != 0 and msg.seq == self.last_acked_host_seq:
            self._send_unsequenced(host.MSG_ACK, ack=msg.seq)

    def _handle_hello(self, msg: host.Message) -> None:
        payload = msg.payload
        if len(payload) < 9:
            return
        proto_min, proto_max, host_max_frame, host_features = struct.unpack_from(
            "<BBHI", payload, 0)
        name_len = payload[8]
        name = payload[9:9 + name_len].decode("utf-8", errors="replace")
        self.hello_fields = {
            "proto_min": proto_min,
            "proto_max": proto_max,
            "host_max_frame": host_max_frame,
            "host_features": host_features,
            "client_name": name,
        }
        self.protocol_features = host_features & self.supported_features
        self.hello_count += 1
        self.expected_host_seq = 1
        self.last_acked_host_seq = 0
        self.modem_seq = 1
        self.pending_reliable = None
        self.outbox.clear()
        self.tx_queue.clear()
        self.closed = False
        self.closing = False
        self.bootloader_mode = False
        cap = self.capabilities
        name_raw = self.modem_name.encode("ascii")
        fw_raw = self.fw_version.encode("ascii")
        ack_payload = struct.pack(
            "<BHHIIIHI",
            host.PROTOCOL_VERSION,
            self.max_frame,
            self.max_datagram,
            self.clock_hz,
            cap,
            self.protocol_features,
            self.lease_ms,
            self.ack_timeout_ms,
        )
        ack_payload += bytes([len(name_raw)]) + name_raw
        ack_payload += bytes([len(fw_raw)]) + fw_raw
        self._send_unsequenced(host.MSG_HELLO_ACK, ack_payload)

    def _link_state_payload(self, link: dict) -> bytes:
        flags = 0x01 | 0x02 | 0x04  # located, has_format, has_rate
        return (
            host.encode_address(link["address"])
            + bytes([flags])
            + struct.pack("<H", 6)
            + struct.pack("<I", 1200)
            + bytes([3])  # Configured
            + struct.pack("<I", 0)
            + struct.pack("<HH", self.link_room, self.link_room)
        )

    @staticmethod
    def _encode_meta_value(value_type: int, value: object) -> bytes:
        if value_type == 1:
            return struct.pack("<B", int(value))
        if value_type == 2:
            return struct.pack("<H", int(value))
        if value_type == 3:
            return struct.pack("<I", int(value))
        if value_type == 4:
            return struct.pack("<Q", int(value))
        if value_type == 5:
            return struct.pack("<i", int(value))
        if value_type == 6:
            return str(value).encode("utf-8")
        return bytes(value)

    def _queue_outcome(self, item: dict, force_transmit: bool = False) -> None:
        tag = item["tag"]
        if not force_transmit and tag in self.drop_tags:
            reason = self.drop_tags[tag]
            self.outbox.append((host.MSG_DROPPED, struct.pack("<IB", tag, reason)))
            return
        burst = self.next_burst
        self.next_burst += 1
        payload = (
            struct.pack("<I", tag)
            + host.encode_address(item["event_address"])
            + struct.pack("<IHIQQ", burst, 6, 1200,
                          self.modem_tick + 500, 250)
        )
        self.outbox.append((host.MSG_TRANSMITTED, payload))

    def complete_next_transmitted(self) -> None:
        item = self.tx_queue.pop(0)
        self._queue_outcome(item, force_transmit=True)

    def _handle_request(self, msg: host.Message) -> None:
        payload = msg.payload
        if msg.type == host.MSG_SET_IDENTITY:
            result = 1
            text = ""
            if len(payload) >= 1:
                length = payload[0]
                if len(payload) == 1 + length:
                    raw = payload[1:]
                    try:
                        text = raw.decode("ascii")
                        valid = bool(re.fullmatch(r"[A-Z0-9/-]{1,16}", text))
                    except UnicodeDecodeError:
                        valid = False
                    if valid:
                        if self.identity is None:
                            self.identity = text
                            result = 0
                        elif self.identity == text:
                            result = 0
                        else:
                            result = 2
            self.outbox.append((host.MSG_IDENTITY_RESPONSE,
                                struct.pack("<HB", msg.seq, result)))
            return
        if msg.type == host.MSG_SEND:
            tag, flags, protocol = struct.unpack_from("<IBB", payload, 0)
            pos = 6
            to, pos = host.decode_address(payload, pos)
            from_addr, pos = host.decode_address(payload, pos)
            dlen = struct.unpack_from("<H", payload, pos)[0]
            pos += 2
            datagram = payload[pos:pos + dlen]
            result = 0
            link = None
            new_link = False
            if self.identity is None:
                result = 3
            elif not (1 <= dlen <= self.max_datagram):
                result = 1
            elif self.force_queue_full:
                result = 2
            elif not to.is_everyone:
                key = to.key
                for entry in self.links:
                    if entry["key"] == key:
                        link = entry
                        break
                if link is None:
                    if len(self.links) >= 8:
                        result = 2
                    else:
                        link = {"key": key, "address": to}
                        self.links.append(link)
                        new_link = True
            if result != 0:
                self.outbox.append((host.MSG_SEND_RESPONSE,
                                    struct.pack("<HB", msg.seq, result)))
                return
            self.outbox.append((host.MSG_SEND_RESPONSE,
                                struct.pack("<HB", msg.seq, 0)))
            if new_link:
                self.queue_reliable(host.MSG_LINK_STATE,
                                    self._link_state_payload(link))
            event_address = link["address"] if link is not None else to
            item = {
                "tag": tag,
                "to": to,
                "event_address": event_address,
                "flags": flags,
                "protocol": protocol,
                "datagram": datagram,
                "from": from_addr,
            }
            if self.auto_transmit:
                self._queue_outcome(item)
            else:
                self.tx_queue.append(item)
            return
        if msg.type == host.MSG_SET_CONFIG:
            result = 0
            updates = {}
            try:
                count = struct.unpack_from("<H", payload, 0)[0]
                pos = 2
                for _ in range(count):
                    key, vlen = struct.unpack_from("<HH", payload, pos)
                    pos += 4
                    if pos + vlen > len(payload):
                        result = 1
                        break
                    if key not in (host.CONFIG_KEY_KEYUP_MS,
                                   host.CONFIG_KEY_PREAMBLE_MS,
                                   host.CONFIG_KEY_TAIL_MS):
                        result = 2
                        break
                    if vlen != 2:
                        result = 1
                        break
                    value = struct.unpack_from("<H", payload, pos)[0]
                    pos += vlen
                    if value > 2550:
                        result = 1
                        break
                    if key == host.CONFIG_KEY_KEYUP_MS:
                        updates["keyup_ms"] = value
                    elif key == host.CONFIG_KEY_PREAMBLE_MS:
                        updates["preamble_ms"] = value
                    else:
                        updates["tail_ms"] = value
                if result == 0 and pos != len(payload):
                    result = 1
            except struct.error:
                result = 1
            if result == 0:
                self.tx_config.update(updates)
            if result == 0:
                for key, name in ((host.CONFIG_KEY_KEYUP_MS, "keyup_ms"),
                                  (host.CONFIG_KEY_PREAMBLE_MS, "preamble_ms"),
                                  (host.CONFIG_KEY_TAIL_MS, "tail_ms")):
                    for idx, (mkey, _typ, _val) in enumerate(self.metadata):
                        if mkey == key:
                            self.metadata[idx] = (mkey, 2, self.tx_config[name])
            self.outbox.append((host.MSG_CONFIG_RESPONSE,
                                struct.pack("<HB", msg.seq, result)))
            return
        if msg.type == host.MSG_CANCEL_TAG:
            tag = struct.unpack_from("<I", payload, 0)[0]
            dropped = [item for item in self.tx_queue if item["tag"] == tag]
            self.tx_queue = [item for item in self.tx_queue if item["tag"] != tag]
            for item in dropped:
                self.outbox.append((host.MSG_DROPPED,
                                    struct.pack("<IB", item["tag"], 0)))
            self.outbox.append((host.MSG_CANCEL_RESPONSE,
                                struct.pack("<HH", msg.seq, len(dropped))))
            return
        if msg.type == host.MSG_CANCEL_ADDRESS:
            address, _ = host.decode_address(payload, 0)
            dropped = []
            if not address.is_everyone:
                key = address.key
                kept = []
                for item in self.tx_queue:
                    item_to = item["to"]
                    if not item_to.is_everyone and item_to.key == key:
                        dropped.append(item)
                    else:
                        kept.append(item)
                self.tx_queue = kept
            for item in dropped:
                self.outbox.append((host.MSG_DROPPED,
                                    struct.pack("<IB", item["tag"], 0)))
            self.outbox.append((host.MSG_CANCEL_RESPONSE,
                                struct.pack("<HH", msg.seq, len(dropped))))
            return
        if msg.type == host.MSG_SNAPSHOT:
            response = struct.pack("<HB", msg.seq, len(self.links))
            for link in self.links:
                response += self._link_state_payload(link)
            self.outbox.append((host.MSG_SNAPSHOT_RESPONSE, response))
            return
        if msg.type == host.MSG_META_GET:
            count = struct.unpack_from("<H", payload, 0)[0]
            requested = [
                struct.unpack_from("<H", payload, 2 + 2 * i)[0]
                for i in range(count)
            ]
            table = {key: (typ, value) for key, typ, value in self.metadata}
            if count == 0:
                selected = list(self.metadata)
            else:
                selected = []
                for key in requested:
                    if key in table:
                        typ, value = table[key]
                        selected.append((key, typ, value))
            response = struct.pack("<HH", msg.seq, len(selected))
            for key, typ, value in selected:
                raw = self._encode_meta_value(typ, value)
                response += struct.pack("<HBH", key, typ, len(raw)) + raw
            self.outbox.append((host.MSG_META_LIST, response))
            return
        if msg.type == host.MSG_CLOSE:
            self.closing = True
            for item in self.tx_queue:
                self.outbox.append((host.MSG_DROPPED,
                                    struct.pack("<IB", item["tag"], 3)))
            self.tx_queue.clear()
            self.outbox.append((host.MSG_CLOSED, b""))
            return
        if msg.type == host.MSG_ENTER_BOOTLOADER:
            self.bootloader_entered = True
            self.bootloader_mode = True
            self.outbox.clear()
            if not self.suppress_bootloader_k:
                self._send_raw(b"K")
            return


class FakeLegacyModem:
    """In-process fake of the stock KISS application and bootloader entry."""

    def __init__(self, transport: FakeTransport, *, stranded: bool = False,
                 version: str = "d") -> None:
        self.transport = transport
        self.responder = BootloaderResponder(version)
        self.mode = "bootloader" if stranded else "app"
        self.buf = bytearray()
        self.probe_count = 0
        self.getall_count = 0
        self.entry_count = 0
        transport.on_write = self.on_write
        transport.tick = None

    def _feed_bootloader(self, data: bytes) -> None:
        out = self.responder.feed(data)
        if out:
            self.transport.inject(out)

    def on_write(self, data: bytes) -> None:
        if self.mode == "bootloader":
            self._feed_bootloader(data)
            return
        self.buf.extend(data)
        while self.buf:
            if self.buf.startswith(flash.LEGACY_ENTRY):
                del self.buf[:4]
                self.entry_count += 1
                self.mode = "bootloader"
                self.transport.inject(b"K")
                if self.buf:
                    rest = bytes(self.buf)
                    self.buf.clear()
                    self._feed_bootloader(rest)
                return
            if self.buf.startswith(flash.LEGACY_GETALL):
                del self.buf[:3]
                self.getall_count += 1
                self.transport.inject(b"\xC0\xE0N9600A diag\xC0")
                continue
            if self.buf[0] == ord("R"):
                del self.buf[:1]
                self.probe_count += 1
                continue
            partial = bytes(self.buf)
            if (flash.LEGACY_ENTRY.startswith(partial)
                    or flash.LEGACY_GETALL.startswith(partial)):
                return
            del self.buf[:1]


def make_session(modem_kwargs: dict | None = None,
                 session_kwargs: dict | None = None):
    transport = FakeTransport()
    modem = FakeNativeModem(transport, **(modem_kwargs or {}))
    kwargs = {"ack_timeout": 0.02, "heartbeat_interval": 10.0}
    kwargs.update(session_kwargs or {})
    session = host.HostSession(transport, **kwargs)
    ack = session.handshake(timeout=0.5)
    return transport, modem, session, ack


def sample_hex_lines(target=flash.EP256) -> list[str]:
    prefix = [":080000000002040000000000f2", ":0404000001020300f2"]
    if target == flash.EP512:
        return prefix + [
            ":02000004000af0",
            ":108800002f08b000889fbe008a9fbe008c9fbe00cc",
            flash.EOF_RECORD,
        ]
    return prefix + [
        ":020000040005f5",
        ":102800002f08b000889fbe008a9fbe008c9fbe002c",
        ":00000001ff",
    ]


def decode_wire_frame(chunk: bytes) -> host.Message:
    raw_frame = bytes(chunk).strip(b"\x00")
    raw = host.cobs_decode(raw_frame)
    return host.decode_frame(raw)


# ---------------------------------------------------------------------------
# Framing, COBS, CRC and addresses


class FramingTests(unittest.TestCase):
    def test_matches_mhi_conformance_vectors(self) -> None:
        self.assertEqual(
            host.encode_frame(host.MSG_HELLO, host.encode_hello("pdn-qso")),
            bytes.fromhex("0003010101010101021006010180020701010b0770646e2d71736fd95900"),
        )
        vectors = (
            (host.MSG_PING, "78563412", 0, 0, "0003010401010101020407785634126ad700"),
            (host.MSG_ACK, "", 0, 65535, "000301030103ffff010103424600"),
            (host.MSG_CLOSE, "", 1, 0, "0004012a01010101010103ecf300"),
        )
        for kind, payload, seq, ack, wire in vectors:
            with self.subTest(kind=kind):
                self.assertEqual(host.encode_frame(kind, bytes.fromhex(payload),
                                                   seq=seq, ack=ack), bytes.fromhex(wire))

    def test_crc16_x25_vector_and_residue(self) -> None:
        self.assertEqual(host.crc16_x25(b"123456789"), 0x906E)
        raw = host.encode_decoded_message(host.MSG_DROPPED, b"\x01\x02\x03", seq=7)
        # The receiver residue is the internal register before the final
        # complement, so crc16_x25(whole frame) is the complement of 0xf0b8.
        self.assertEqual(host.crc16_x25(raw) ^ 0xFFFF, 0xF0B8)
        self.assertEqual(host.crc16_x25(raw), 0x0F47)

    def test_cobs_roundtrip_edge_cases(self) -> None:
        cases = [
            b"",
            b"\x00",
            b"\x00\x00",
            b"\x11\x00",
            b"\x00\x11",
            b"\x11\x00\x22",
            bytes([0]) + bytes(range(1, 255)),
            bytes(range(1, 255)),
            bytes(range(256)),
            b"hello world",
            bytes((i * 37 + 11) & 0xFF for i in range(600)),
        ]
        for data in cases:
            encoded = host.cobs_encode(data)
            self.assertNotIn(0, encoded, data[:16])
            self.assertEqual(host.cobs_decode(encoded), data)
        self.assertEqual(host.cobs_encode(b""), b"\x01")
        self.assertEqual(host.cobs_encode(b"\x00"), b"\x01\x01")
        self.assertEqual(host.cobs_encode(b"\x11\x22"), b"\x03\x11\x22")
        self.assertEqual(host.cobs_encode(b"\x11\x00\x22"), b"\x02\x11\x02\x22")
        # 254 non-zero bytes use one code byte; 255 use two.
        self.assertEqual(len(host.cobs_encode(bytes(range(1, 255)))), 255)
        self.assertEqual(len(host.cobs_encode(bytes(range(1, 255)) + b"\x01")), 257)

    def test_cobs_decode_rejects_bad_input(self) -> None:
        for bad in (b"", b"\x00", b"\x03\x41", b"\x02\x00", b"\x02\x41\x03"):
            with self.assertRaises(ValueError):
                host.cobs_decode(bad)

    def test_frame_encode_decode_and_limits(self) -> None:
        frame = host.encode_frame(
            host.MSG_SEND, b"abc", seq=0x1234, ack=0x5678)
        self.assertEqual(frame[0], 0)
        self.assertEqual(frame[-1], 0)
        self.assertNotIn(0, frame[1:-1])
        msg = decode_wire_frame(frame)
        self.assertEqual(msg.type, host.MSG_SEND)
        self.assertEqual(msg.seq, 0x1234)
        self.assertEqual(msg.ack, 0x5678)
        self.assertEqual(msg.flags, 0)
        self.assertEqual(msg.payload, b"abc")

        # Maximum decoded frame is 640 bytes (payload 629); 641 is rejected.
        raw_max = host.encode_decoded_message(host.MSG_RECEIVED, b"x" * 629, seq=1)
        self.assertEqual(len(raw_max), 640)
        self.assertEqual(len(host.decode_frame(raw_max).payload), 629)
        raw_over = host.encode_decoded_message(host.MSG_RECEIVED, b"x" * 630, seq=1)
        self.assertEqual(len(raw_over), 641)
        with self.assertRaises(host.FrameError):
            host.decode_frame(raw_over)

        raw = host.encode_decoded_message(host.MSG_SEND, b"abc", seq=1)
        corrupt = bytearray(raw)
        corrupt[10] ^= 0xFF
        with self.assertRaises(host.FrameError):
            host.decode_frame(bytes(corrupt))
        with self.assertRaises(host.FrameError):
            host.decode_frame(raw[:5])
        bad_version = bytearray(raw)
        bad_version[0] = 2
        crc = host.crc16_x25(bytes(bad_version[:-2]))
        bad_version[-2:] = struct.pack("<H", crc)
        with self.assertRaises(host.FrameError):
            host.decode_frame(bytes(bad_version))

    def test_frame_decoder_resync_and_rejection(self) -> None:
        good1 = host.encode_frame(host.MSG_CHANNEL_BUSY, b"\x01", seq=0)
        good2 = host.encode_frame(host.MSG_CHANNEL_BUSY, b"\x00", seq=0)
        bad_crc_wire = bytearray(host.encode_frame(host.MSG_CLOSED, b""))
        bad_crc_wire[3] ^= 0x55
        oversized = host.encode_frame(host.MSG_RECEIVED, b"z" * 700)
        junk = b"not a frame\x00"
        dec = host.FrameDecoder()
        stream = (good1 + bytes(bad_crc_wire) + junk + oversized + good2)
        # Split byte by byte to exercise incremental buffering and resync.
        out = []
        for byte in stream:
            out.extend(dec.feed(bytes([byte])))
        self.assertEqual([m.type for m in out],
                         [host.MSG_CHANNEL_BUSY, host.MSG_CHANNEL_BUSY])
        self.assertEqual([m.payload for m in out], [b"\x01", b"\x00"])
        self.assertGreaterEqual(dec.dropped, 3)
        self.assertEqual(dec.frames, 2)
        # Garbage is discarded when the next leading 0x00 arrives, and the
        # frame that follows that delimiter is still decoded.
        dec2 = host.FrameDecoder()
        self.assertEqual(dec2.feed(b"\x01\x02\x03"), [])
        got = dec2.feed(good1)
        self.assertEqual(len(got), 1)
        self.assertEqual(got[0].payload, b"\x01")
        got2 = dec2.feed(b"\x00" + good2)
        self.assertEqual(len(got2), 1)
        self.assertEqual(got2[0].payload, b"\x00")

    def test_link_address_key_and_encoding(self) -> None:
        def reference_key(data: bytes) -> int:
            bits = []
            for byte in data:
                for shift in range(7, -1, -1):
                    bits.append((byte >> shift) & 1)
            reg = 0xFFFFFFFF
            for bit in bits:
                top = (reg >> 31) & 1
                reg = (reg << 1) & 0xFFFFFFFF
                if (top ^ bit) & 1:
                    reg ^= 0x04C11DB7
            return reg

        for data in (b"A", b"K1ABC", b"NODE-1", bytes(range(32))):
            self.assertEqual(host.link_address_key(data), reference_key(data))
        # CRC-32/MPEG-2 check value for "123456789".
        self.assertEqual(host.link_address_key(b"123456789"), 0x0376E6E7)
        a = host.LinkAddress.from_ascii("K1ABC")
        self.assertEqual(a.key, host.link_address_key(b"K1ABC"))
        self.assertEqual(host.LinkAddress(b"K1ABC"), a)
        key_addr = host.LinkAddress.from_key(a.key)
        self.assertTrue(key_addr.is_key_only)
        self.assertEqual(key_addr.key, a.key)
        self.assertNotEqual(key_addr, a)
        self.assertTrue(key_addr.matches_key(a.key))
        self.assertTrue(a.matches_key(key_addr.key))
        with self.assertRaises(ValueError):
            _ = host.LinkAddress.everyone().key
        with self.assertRaises(ValueError):
            host.LinkAddress(b"")
        with self.assertRaises(ValueError):
            host.LinkAddress(b"x" * 33)

        everyone = host.LinkAddress.everyone()
        self.assertEqual(host.encode_address(everyone), b"\xFF")
        self.assertEqual(host.encode_address(key_addr),
                         b"\xFE" + struct.pack("<I", a.key))
        self.assertEqual(host.encode_address(host.LinkAddress(b"A")), b"\x01A")
        long_addr = host.LinkAddress(bytes(range(32)))
        self.assertEqual(host.encode_address(long_addr),
                         b"\x20" + bytes(range(32)))
        for address in (everyone, key_addr, a, host.LinkAddress(b"A"), long_addr):
            encoded = host.encode_address(address)
            decoded, offset = host.decode_address(encoded + b"tail")
            self.assertEqual(decoded, address)
            self.assertEqual(offset, len(encoded))
        for tag in (0x00, 0x21, 0x7F):
            with self.assertRaises(host.ProtocolError):
                host.decode_address(bytes([tag]) + b"\x00" * 32)


# ---------------------------------------------------------------------------
# Host session against fake modem


class HostSessionTests(unittest.TestCase):
    def test_handshake_hello_ack_capabilities(self) -> None:
        transport, modem, session, ack = make_session(session_kwargs={"client_name": "test-host"})
        self.assertEqual(modem.hello_count, 1)
        self.assertEqual(modem.hello_fields["proto_min"], 1)
        self.assertEqual(modem.hello_fields["proto_max"], 1)
        self.assertGreaterEqual(modem.hello_fields["host_max_frame"], 600)
        self.assertEqual(modem.hello_fields["host_max_frame"], 640)
        self.assertEqual(modem.hello_fields["client_name"], "test-host")
        self.assertEqual(ack.selected_version, 1)
        self.assertEqual(ack.modem_max_frame, 640)
        self.assertEqual(ack.max_datagram, 512)
        self.assertEqual(ack.clock_hz, 66_000_000)
        self.assertEqual(ack.lease_ms, 5000)
        self.assertEqual(ack.ack_timeout_ms, 400)
        self.assertEqual(ack.modem_name, "N9600A native modem")
        self.assertEqual(ack.fw_version, "0.4.0")
        self.assertEqual(session.lease_ms, 5000)
        caps = ack.capabilities
        for name in ("exact_transmitted", "cancel", "channel_busy", "congestion",
                     "occupancy", "expedited_first_slot"):
            self.assertTrue(getattr(caps, name), name)
        for name in ("adaptive", "receiving_bracket", "reply_wait", "path_report",
                     "burst_not_decoded", "sender_address", "quality"):
            self.assertFalse(getattr(caps, name), name)
        self.assertEqual(set(caps.names()), {
            "exact_transmitted", "cancel", "channel_busy", "congestion",
            "occupancy", "expedited_first_slot",
        })
        self.assertEqual(ack.protocol_features.raw, 0x7)
        self.assertEqual(set(ack.protocol_features.names()), {
            "metadata", "management_config", "profile_extensions",
        })

    def test_metadata_tlv_parsing(self) -> None:
        transport, modem, session, ack = make_session()
        result = session.meta_get(timeout=0.5)
        items = {item.key: item for item in result.items}
        self.assertEqual(result.corr_seq, 1)
        self.assertEqual(len(items), len(modem.metadata))
        self.assertEqual(items[0x0001].type, 6)
        self.assertEqual(items[0x0001].type_name, "string")
        self.assertEqual(items[0x0001].value, "N9600A native modem")
        self.assertEqual(items[0x0005].value, 66_360_000)
        self.assertEqual(items[0x0107].value, 512)
        self.assertEqual(items[0x0107].type, 2)
        self.assertEqual(items[0x0108].value, 0)
        self.assertEqual(items[0x0200].value, -1234)
        self.assertEqual(items[0x0200].type, 5)
        self.assertEqual(items[0x0202].value, 0x0F)
        self.assertEqual(items[0x0204].value, 123_456_789)
        self.assertEqual(items[0x0204].type, 4)
        self.assertEqual(items[0x0107].raw, struct.pack("<H", 512))

        modem.metadata.append((0x7F00, 7, b"\x00\x01\xFF"))
        selected = session.meta_get([0x0107, 0x7F00, 0x9999], timeout=0.5)
        self.assertEqual([i.key for i in selected.items], [0x0107, 0x7F00])
        self.assertEqual(selected.items[1].type, 7)
        self.assertEqual(selected.items[1].value, b"\x00\x01\xFF")

    def test_reliable_retransmit_and_duplicate_request(self) -> None:
        transport, modem, session, ack = make_session(
            session_kwargs={"ack_timeout": 0.02})
        modem.drop_next_reliable_ack = 1
        response = session.set_identity("M0LTE", timeout=0.5)
        self.assertEqual(response.result, 0)
        self.assertEqual(response.result_name, "Accepted")
        self.assertEqual(modem.identity, "M0LTE")
        requests = [m for m in modem.host_messages
                    if m.type == host.MSG_SET_IDENTITY]
        self.assertGreaterEqual(len(requests), 2)
        self.assertTrue(all(m.seq == 1 for m in requests))
        # The retransmitted frame is byte-for-byte identical on the wire.
        wire_chunks = [c for c in transport.write_chunks
                       if decode_wire_frame(c).type == host.MSG_SET_IDENTITY]
        self.assertGreaterEqual(len(wire_chunks), 2)
        self.assertEqual(wire_chunks[0], wire_chunks[1])
        # The modem processed the request only once despite the retransmission.
        self.assertEqual(modem.reliable_requests_processed.count(host.MSG_SET_IDENTITY), 1)
        self.assertEqual(session.host_seq, 2)

    def test_modem_retransmit_duplicate_event_not_delivered_twice(self) -> None:
        transport, modem, session, ack = make_session(
            modem_kwargs={"ack_timeout": 0.02},
            session_kwargs={"ack_timeout": 0.02})
        events = []
        session.subscribe(events.append)
        modem.ignore_host_acks = 1
        modem.queue_reliable(host.MSG_CHANNEL_BUSY, b"\x01")
        event = session.wait_for(host.ChannelBusy, timeout=0.5)
        self.assertTrue(event.busy)
        # Let the modem retransmit the same reliable frame after our ACK was lost.
        session.pump(0.12)
        self.assertGreaterEqual(modem.retransmits, 1)
        self.assertGreaterEqual(len(modem.host_acks), 2)
        busy_events = [e for e in events if isinstance(e, host.ChannelBusy)]
        self.assertEqual(len(busy_events), 1)
        queued_busy = [e for e in session.drain_events()
                       if isinstance(e, host.ChannelBusy)]
        self.assertEqual(len(queued_busy), 1)

    def test_heartbeat_ping_and_pong(self) -> None:
        transport, modem, session, ack = make_session(
            session_kwargs={"ack_timeout": 0.02, "heartbeat_interval": 0.03})
        session.pump(0.12)
        self.assertTrue(modem.ping_tokens)
        self.assertIsNotNone(session.last_pong)
        self.assertIn(session.last_pong.token, modem.ping_tokens)
        pong = session.ping(timeout=0.3)
        self.assertIn(pong.token, modem.ping_tokens)
        self.assertGreater(pong.modem_tick, 1000)
        queued = session.drain_events()
        self.assertTrue(any(isinstance(e, host.Pong) for e in queued))

    def test_duplicate_tags_and_refusal_preserve_each_accepted_send(self) -> None:
        _, modem, session, _ = make_session()
        modem.auto_transmit = False
        session.set_identity("M0LTE")
        me = host.LinkAddress.from_ascii("M0LTE")
        to = host.LinkAddress.everyone()
        for _ in range(3):
            self.assertEqual(session.send(b"data", to, me).result, 0)
        modem.force_queue_full = True
        self.assertEqual(session.send(b"refused", to, me).result, 2)
        modem.queue_reliable(host.MSG_DROPPED, struct.pack("<IB", 0, 0))
        session.wait_for(host.Dropped)
        session.drain_events()
        session.disconnect()
        self.assertEqual(session.drain_events(),
                         [host.Dropped(0, 3), host.Dropped(0, 3), host.Closed()])

    def test_late_send_response_is_reconciled_after_timeout(self) -> None:
        transport, modem, session, _ = make_session()
        modem.auto_transmit = False
        session.set_identity("M0LTE")
        transport.tick = None  # ACK arrives, response is still queued
        with self.assertRaises(TimeoutError):
            session.send(b"x", host.LinkAddress.everyone(),
                         host.LinkAddress.from_ascii("M0LTE"), tag=7, timeout=0.01)
        transport.tick = modem.tick
        self.assertEqual(session.wait_for(host.SendResponse).result, 0)
        session.drain_events()
        session.disconnect()
        self.assertEqual(session.drain_events(), [host.Dropped(7, 3), host.Closed()])

    def test_stale_event_cannot_advance_reconnected_sequence(self) -> None:
        transport, modem, session, _ = make_session()
        transport.inject(host.encode_frame(host.MSG_CHANNEL_BUSY, b"\x01", seq=1))
        session.handshake()
        self.assertEqual(modem.host_acks, [])
        self.assertEqual(session.set_identity("M0LTE", timeout=0.2).result, 0)
        self.assertFalse(any(isinstance(e, host.ChannelBusy)
                             for e in session.drain_events()))

    def test_expired_lease_and_transport_loss_close_once(self) -> None:
        for expired in (True, False):
            transport, modem, session, _ = make_session()
            modem.auto_transmit = False
            session.set_identity("M0LTE")
            session.send(b"x", host.LinkAddress.everyone(),
                         host.LinkAddress.from_ascii("M0LTE"), tag=17)
            session.drain_events()
            before = transport.written()
            if expired:
                session.last_tx_time -= session.lease_ms / 1000.0 + 1
            else:
                def fail_read(max_bytes, timeout):
                    raise host.TransportError("device removed")
                transport.read = fail_read
            with self.assertRaises(host.TransportError):
                session.pump()
            self.assertEqual(transport.written(), before)
            session.disconnect()
            self.assertEqual(session.drain_events(),
                             [host.Dropped(17, 3), host.Closed()])

    def test_writes_do_not_extend_the_receive_lease(self) -> None:
        transport, modem, session, _ = make_session()
        modem.auto_transmit = False
        session.set_identity("M0LTE")
        session.send(b"x", host.LinkAddress.everyone(),
                     host.LinkAddress.from_ascii("M0LTE"), tag=19)
        session.drain_events()
        transport.read = lambda max_bytes, timeout: b""
        session._send_ping()
        session.last_rx_time -= session.lease_ms / 1000.0 + 1
        with self.assertRaises(host.TransportError):
            session.pump()
        self.assertEqual(session.drain_events(),
                         [host.Dropped(19, 3), host.Closed()])

    def test_oversize_request_does_not_consume_sequence(self) -> None:
        transport, _, session, _ = make_session()
        before = transport.written()
        with self.assertRaisesRegex(ValueError, "frame size"):
            session.meta_get(range(314))
        with self.assertRaisesRegex(ValueError, "frame size"):
            session.send(bytes(640), host.LinkAddress.everyone(),
                         host.LinkAddress.from_ascii("M0LTE"))
        self.assertEqual(transport.written(), before)
        self.assertEqual(session.set_identity("M0LTE").corr_seq, 1)

    def test_close_event_completes_close_if_ack_was_lost(self) -> None:
        _, modem, session, _ = make_session()
        modem.drop_next_reliable_ack = 1
        self.assertTrue(session.close_session(timeout=0.1))
        self.assertEqual(session.drain_events().count(host.Closed()), 1)

    def test_reconnect_synthesizes_link_closed_outcomes_and_closed(self) -> None:
        transport, modem, session, ack = make_session()
        modem.auto_transmit = False
        events = []
        session.subscribe(events.append)
        session.set_identity("M0LTE", timeout=0.5)
        me = host.LinkAddress.from_ascii("M0LTE")
        bob = host.LinkAddress.from_ascii("G9XYZ")
        self.assertEqual(
            session.send(b"one", bob, me, tag=0x11, timeout=0.5).result, 0)
        self.assertEqual(
            session.send(b"two", bob, me, tag=0x12, timeout=0.5).result, 0)
        events.clear()
        session.handshake(timeout=0.5)
        drops = [e for e in events if isinstance(e, host.Dropped)]
        self.assertEqual([(d.tag, d.reason) for d in drops],
                         [(0x11, 3), (0x12, 3)])
        closed_idx = events.index(host.Closed())
        self.assertLess(max(i for i, e in enumerate(events)
                            if isinstance(e, host.Dropped)), closed_idx)
        self.assertIsInstance(events[-1], host.HelloAck)
        self.assertFalse(session.closed)
        self.assertFalse(session._outstanding)

    def test_enter_bootloader_synthesizes_outcomes_and_closed(self) -> None:
        transport, modem, session, ack = make_session()
        modem.auto_transmit = False
        events = []
        session.subscribe(events.append)
        session.set_identity("M0LTE", timeout=0.5)
        me = host.LinkAddress.from_ascii("M0LTE")
        bob = host.LinkAddress.from_ascii("G9XYZ")
        session.send(b"one", bob, me, tag=0x31, timeout=0.5)
        events.clear()
        leftover = session.enter_bootloader(timeout=0.5)
        self.assertEqual(leftover, b"K")
        self.assertEqual([(e.tag, e.reason) for e in events
                          if isinstance(e, host.Dropped)], [(0x31, 3)])
        self.assertEqual(events.count(host.Closed()), 1)
        session.disconnect()
        self.assertEqual(events.count(host.Closed()), 1)

    def test_feature_negotiation_gates_extensions(self) -> None:
        transport, modem, session, ack = make_session(
            session_kwargs={"host_features": host.FEAT_METADATA})
        self.assertEqual(ack.protocol_features.raw, host.FEAT_METADATA)
        self.assertEqual(len(session.meta_get(timeout=0.5).items), 19)
        with self.assertRaises(RuntimeError):
            session.set_config(tail_ms=20, timeout=0.5)
        with self.assertRaises(RuntimeError):
            session.enter_bootloader(timeout=0.5)
        modem.supported_features = (host.FEAT_METADATA |
                                    host.FEAT_MANAGEMENT_CONFIG)
        session.host_features = (host.FEAT_METADATA |
                                 host.FEAT_MANAGEMENT_CONFIG)
        ack2 = session.handshake(timeout=0.5)
        self.assertEqual(ack2.protocol_features.raw,
                         host.FEAT_METADATA | host.FEAT_MANAGEMENT_CONFIG)
        self.assertEqual(session.set_config(tail_ms=20, timeout=0.5).result, 0)
        with self.assertRaises(RuntimeError):
            session.enter_bootloader(timeout=0.5)

    def test_disconnect_synthesizes_link_closed_and_closed_once(self) -> None:
        transport, modem, session, ack = make_session()
        modem.auto_transmit = False
        events = []
        session.subscribe(events.append)
        session.set_identity("M0LTE", timeout=0.5)
        me = host.LinkAddress.from_ascii("M0LTE")
        bob = host.LinkAddress.from_ascii("G9XYZ")
        session.send(b"one", bob, me, tag=0x21, timeout=0.5)
        events.clear()
        session.disconnect()
        self.assertEqual([e.tag for e in events if isinstance(e, host.Dropped)],
                         [0x21])
        self.assertEqual(events.count(host.Closed()), 1)
        session.disconnect()
        self.assertEqual(events.count(host.Closed()), 1)

    def test_set_config_updates_timing_and_validation(self) -> None:
        transport, modem, session, ack = make_session()
        response = session.set_config(
            keyup_ms=10, preamble_ms=20, tail_ms=150, timeout=0.5)
        self.assertEqual(response.result, 0)
        self.assertEqual(response.result_name, "Accepted")
        self.assertEqual(modem.tx_config,
                         {"keyup_ms": 10, "preamble_ms": 20, "tail_ms": 150})
        response = session.set_config(tail_ms=3000, timeout=0.5)
        self.assertEqual(response.result, 1)
        self.assertEqual(response.result_name, "Invalid")
        self.assertEqual(modem.tx_config["tail_ms"], 150)
        payload = host.encode_set_config(keyup_ms=1, tail_ms=2)
        self.assertEqual(payload[:2], b"\x02\x00")
        self.assertEqual(host.parse_config_response(
            struct.pack("<HB", 7, 2)).result_name, "Unsupported")
        with self.assertRaises(ValueError):
            host.encode_set_config()
        with self.assertRaises(ValueError):
            host.encode_set_config(tail_ms=70000)

    def test_set_identity_send_transmitted_dropped_link_state(self) -> None:
        transport, modem, session, ack = make_session()
        self.assertEqual(session.set_identity("M0LTE", timeout=0.5).result, 0)
        self.assertEqual(session.set_identity("M0LTE", timeout=0.5).result, 0)
        different = session.set_identity("K1ABC", timeout=0.5)
        self.assertEqual(different.result, 2)
        self.assertEqual(different.result_name, "Different")
        invalid = session.set_identity("bad!", timeout=0.5)
        self.assertEqual(invalid.result, 1)
        self.assertEqual(invalid.result_name, "Invalid")

        addr = host.LinkAddress.from_ascii("K1ABC")
        from_addr = host.LinkAddress.from_ascii("M0LTE")
        datagram = b"hello world"
        response = session.send(
            datagram, addr, from_addr, protocol=0x00, tag=0x11223344,
            timeout=0.5)
        self.assertEqual(response.result, 0)
        self.assertEqual(response.result_name, "Accepted")
        link_event = session.wait_for(
            host.LinkState, predicate=lambda e: e.address == addr, timeout=0.5)
        self.assertTrue(link_event.located)
        self.assertEqual(link_event.format, 6)
        self.assertEqual(link_event.rate_bps, 1200)
        self.assertIsNone(link_event.recommended_rate_bps)
        self.assertTrue(link_event.has_format)
        self.assertTrue(link_event.has_rate)
        self.assertFalse(link_event.has_recommended_rate)
        self.assertFalse(link_event.gone)
        self.assertEqual(link_event.knowledge, 3)
        self.assertEqual(link_event.knowledge_name, "Configured")
        self.assertEqual(link_event.age_ms, 0)
        self.assertEqual(link_event.datagram_room, 256)
        self.assertEqual(link_event.burst_room, 256)
        self.assertIsNone(link_event.reply_wait_typical_ms)
        self.assertIsNone(link_event.path_state)

        tx_event = session.wait_for(
            host.Transmitted, predicate=lambda e: e.tag == 0x11223344,
            timeout=0.5)
        self.assertEqual(tx_event.to, addr)
        self.assertEqual(tx_event.address, addr)
        self.assertEqual(tx_event.format, 6)
        self.assertEqual(tx_event.rate_bps, 1200)
        self.assertGreater(tx_event.time_ticks, 0)
        self.assertEqual(tx_event.airtime_ticks, 250)
        self.assertGreaterEqual(tx_event.burst, 1)
        session.drain_events()

        # A key-only address hits the same link queue, and events carry the
        # first full address the host gave.
        key_addr = host.LinkAddress.from_key(addr.key)
        response2 = session.send(
            b"second", key_addr, from_addr, tag=0x55667788, timeout=0.5)
        self.assertEqual(response2.result, 0)
        tx2 = session.wait_for(
            host.Transmitted, predicate=lambda e: e.tag == 0x55667788,
            timeout=0.5)
        self.assertEqual(tx2.to, addr)
        session.pump(0.03)
        new_events = session.drain_events()
        self.assertFalse(any(
            isinstance(e, host.LinkState) and e.address == addr
            for e in new_events))

        # Dropped event with reason.
        modem.drop_tags[99] = 1
        response3 = session.send(
            b"dropme", host.LinkAddress.everyone(), from_addr, tag=99,
            timeout=0.5)
        self.assertEqual(response3.result, 0)
        dropped = session.wait_for(
            host.Dropped, predicate=lambda e: e.tag == 99, timeout=0.5)
        self.assertEqual(dropped.reason, 1)
        self.assertEqual(dropped.reason_name, "Expired")

    def test_send_refused_results_raise_no_events(self) -> None:
        transport, modem, session, ack = make_session()
        addr = host.LinkAddress.from_ascii("NODE")
        from_addr = host.LinkAddress.from_ascii("M0LTE")
        no_identity = session.send(b"x", addr, from_addr, tag=1, timeout=0.5)
        self.assertEqual(no_identity.result, 3)
        self.assertEqual(no_identity.result_name, "NoIdentity")
        self.assertEqual(session.set_identity("M0LTE", timeout=0.5).result, 0)
        too_large = session.send(b"x" * 513, addr, from_addr, tag=2, timeout=0.5)
        self.assertEqual(too_large.result, 1)
        self.assertEqual(too_large.result_name, "TooLarge")
        modem.force_queue_full = True
        queue_full = session.send(b"x", addr, from_addr, tag=3, timeout=0.5)
        self.assertEqual(queue_full.result, 2)
        self.assertEqual(queue_full.result_name, "QueueFull")
        self.assertEqual(modem.tx_queue, [])
        session.pump(0.03)
        events = session.drain_events()
        self.assertFalse(any(isinstance(e, (host.Transmitted, host.Dropped))
                             for e in events))

    def test_snapshot_and_link_state_order(self) -> None:
        transport, modem, session, ack = make_session()
        session.set_identity("M0LTE", timeout=0.5)
        from_addr = host.LinkAddress.from_ascii("M0LTE")
        first = host.LinkAddress.from_ascii("NODE1")
        second = host.LinkAddress.from_ascii("NODE2")
        for tag, addr in ((1, first), (2, second)):
            self.assertEqual(
                session.send(b"data", addr, from_addr, tag=tag, timeout=0.5).result,
                0)
            session.wait_for(host.Transmitted,
                             predicate=lambda e, t=tag: e.tag == t, timeout=0.5)
        snap = session.snapshot(timeout=0.5)
        self.assertEqual(len(snap.entries), 2)
        self.assertEqual([e.address for e in snap.entries], [first, second])
        for entry in snap.entries:
            self.assertTrue(entry.located)
            self.assertEqual(entry.format, 6)
            self.assertEqual(entry.rate_bps, 1200)
            self.assertIsNone(entry.recommended_rate_bps)
            self.assertFalse(entry.gone)
            self.assertEqual(entry.knowledge, 3)
            self.assertEqual(entry.age_ms, 0)
            self.assertEqual(entry.datagram_room, 256)
            self.assertEqual(entry.burst_room, 256)
            self.assertIsNone(entry.reply_wait_typical_ms)
            self.assertIsNone(entry.path_state)

    def test_cancel_tag_and_address(self) -> None:
        transport, modem, session, ack = make_session()
        modem.auto_transmit = False
        session.set_identity("M0LTE", timeout=0.5)
        from_addr = host.LinkAddress.from_ascii("M0LTE")
        addr1 = host.LinkAddress.from_ascii("NODE1")
        addr2 = host.LinkAddress.from_ascii("NODE2")
        for tag, addr in ((0x10, addr1), (0x11, addr1), (0x20, addr2)):
            self.assertEqual(
                session.send(b"data", addr, from_addr, tag=tag, timeout=0.5).result,
                0)
        session.drain_events()

        cancel1 = session.cancel_tag(0x10, timeout=0.5)
        self.assertEqual(cancel1.count, 1)
        events = session.drain_events()
        dropped = [e for e in events if isinstance(e, host.Dropped)]
        self.assertEqual([(d.tag, d.reason, d.reason_name) for d in dropped],
                         [(0x10, 0, "Cancelled")])

        key2 = host.LinkAddress.from_key(addr2.key)
        cancel2 = session.cancel_address(key2, timeout=0.5)
        self.assertEqual(cancel2.count, 1)
        events = session.drain_events()
        dropped = [e for e in events if isinstance(e, host.Dropped)]
        self.assertEqual([(d.tag, d.reason) for d in dropped], [(0x20, 0)])

        self.assertEqual(
            session.cancel_address(host.LinkAddress.everyone(), timeout=0.5).count, 0)
        self.assertEqual(
            session.cancel_address(host.LinkAddress.from_key(0xDEADBEEF),
                                   timeout=0.5).count, 0)
        self.assertEqual(session.cancel_tag(0x9999, timeout=0.5).count, 0)

        modem.complete_next_transmitted()
        tx = session.wait_for(host.Transmitted,
                              predicate=lambda e: e.tag == 0x11, timeout=0.5)
        self.assertEqual(tx.tag, 0x11)

    def test_all_event_payloads_parse(self) -> None:
        transport, modem, session, ack = make_session()
        # Received with from/for/quality and negative i16 quality.
        from_addr = host.LinkAddress.from_key(0x12345678)
        for_addr = host.LinkAddress.from_ascii("AB-1")
        datagram = b"\x01\x02hello"
        payload = (
            bytes([0x07, 0xCC, 2])
            + host.encode_address(from_addr)
            + host.encode_address(for_addr)
            + struct.pack("<h", -512)
            + struct.pack("<H", len(datagram))
            + datagram
        )
        modem.queue_reliable(host.MSG_RECEIVED, payload)
        rec = session.wait_for(host.Received, timeout=0.5)
        self.assertTrue(rec.has_from)
        self.assertTrue(rec.has_for)
        self.assertTrue(rec.has_quality)
        self.assertEqual(rec.protocol, 0xCC)
        self.assertEqual(rec.addressing, 2)
        self.assertEqual(rec.addressing_name, "ForAddressNotYetLocated")
        self.assertEqual(rec.from_addr, from_addr)
        self.assertEqual(rec.for_addr, for_addr)
        self.assertEqual(rec.quality, -512)
        self.assertAlmostEqual(rec.quality_db, -5.12)
        self.assertEqual(rec.datagram, datagram)
        self.assertEqual(rec.datagram_len, len(datagram))

        plain_payload = bytes([0x00, 0x00, 3]) + struct.pack("<H", 3) + b"abc"
        modem.queue_reliable(host.MSG_RECEIVED, plain_payload)
        plain = session.wait_for(host.Received, timeout=0.5)
        self.assertIsNone(plain.from_addr)
        self.assertIsNone(plain.for_addr)
        self.assertIsNone(plain.quality)
        self.assertIsNone(plain.quality_db)
        self.assertEqual(plain.addressing_name, "Unknown")
        self.assertEqual(plain.datagram, b"abc")

        # Full LinkState entry with every optional field.
        link_addr = host.LinkAddress.from_ascii("NODE")
        flags = 0x01 | 0x02 | 0x04 | 0x08 | 0x20 | 0x40
        ls_payload = (
            host.encode_address(link_addr)
            + bytes([flags])
            + struct.pack("<H", 7)
            + struct.pack("<I", 9600)
            + struct.pack("<I", 4800)
            + bytes([2])
            + struct.pack("<I", 12345)
            + struct.pack("<HH", 400, 300)
            + struct.pack("<II", 150, 250)
            + bytes([1])
        )
        modem.queue_reliable(host.MSG_LINK_STATE, ls_payload)
        ls = session.wait_for(host.LinkState, timeout=0.5)
        self.assertEqual(ls.address, link_addr)
        self.assertTrue(ls.located)
        self.assertTrue(ls.has_format)
        self.assertTrue(ls.has_rate)
        self.assertTrue(ls.has_recommended_rate)
        self.assertTrue(ls.has_reply_waits)
        self.assertTrue(ls.has_path_state)
        self.assertFalse(ls.gone)
        self.assertEqual(ls.format, 7)
        self.assertEqual(ls.rate_bps, 9600)
        self.assertEqual(ls.recommended_rate_bps, 4800)
        self.assertEqual(ls.knowledge, 2)
        self.assertEqual(ls.knowledge_name, "Report")
        self.assertEqual(ls.age_ms, 12345)
        self.assertEqual(ls.datagram_room, 400)
        self.assertEqual(ls.burst_room, 300)
        self.assertEqual(ls.reply_wait_typical_ms, 150)
        self.assertEqual(ls.reply_wait_upper_ms, 250)
        self.assertEqual(ls.path_state, 1)
        self.assertEqual(ls.path_state_name, "BeingQueried")

        modem.queue_reliable(host.MSG_CHANNEL_BUSY, b"\x01")
        busy = session.wait_for(host.ChannelBusy, timeout=0.5)
        self.assertTrue(busy.busy)

        keyed = host.LinkAddress.from_key(0xAABBCCDD)
        modem.queue_reliable(
            host.MSG_CONGESTION, host.encode_address(keyed) + b"\x00")
        congestion = session.wait_for(host.Congestion, timeout=0.5)
        self.assertEqual(congestion.address, keyed)
        self.assertFalse(congestion.writable)

        share1 = (100000, 50000, 30000, 20000)
        share2 = (500000, 200000, 150000, 150000)
        occ_payload = struct.pack("<QIIIIIIII", 987654321, *share1, *share2)
        modem.queue_reliable(host.MSG_OCCUPANCY, occ_payload)
        occ = session.wait_for(host.Occupancy, timeout=0.5)
        self.assertEqual(occ.time_ticks, 987654321)
        self.assertEqual(occ.last_minute.busy_ppm, 100000)
        self.assertEqual(occ.last_minute.own_ppm, 50000)
        self.assertEqual(occ.last_minute.others_read_ppm, 30000)
        self.assertEqual(occ.last_minute.unreadable_ppm, 20000)
        self.assertAlmostEqual(occ.last_minute.busy, 0.1)
        self.assertEqual(occ.last_ten_minutes.busy_ppm, 500000)
        self.assertEqual(occ.last_ten_minutes.unreadable_ppm, 150000)

        modem.send_error(3, "unsupported")
        err = session.wait_for(host.ErrorMessage, timeout=0.5)
        self.assertEqual(err.code, 3)
        self.assertEqual(err.text, "unsupported")

        self.assertEqual(host.DROP_REASON_NAMES[3], "LinkClosed")

    def test_adaptive_link_state_and_report_wanted(self) -> None:
        addr = host.LinkAddress.from_ascii("OFDM1")
        from_addr = host.LinkAddress.from_ascii("M0LTE")
        send_payload = host.encode_send(
            b"ADPT", addr, from_addr, tag=7, protocol=0x55,
            report_wanted=True)
        self.assertEqual(send_payload[4] & 0x02, 0x02)

        # Adaptive first contact to an address not yet located: no format
        # or rate, FirstContact knowledge, to-everyone For room (23 bytes).
        payload = (
            host.encode_address(addr)
            + bytes([0x00])
            + bytes([0])
            + struct.pack("<I", 0)
            + struct.pack("<HH", 23, 25)
        )
        ls = host.parse_link_state_payload(payload)
        self.assertFalse(ls.located)
        self.assertIsNone(ls.format)
        self.assertIsNone(ls.rate_bps)
        self.assertIsNone(ls.recommended_rate_bps)
        self.assertFalse(ls.gone)
        self.assertEqual(ls.knowledge, host.KNOWLEDGE_FIRST_CONTACT)
        self.assertEqual(ls.datagram_room, 23)
        self.assertEqual(ls.burst_room, 25)
        self.assertIsNone(ls.path_state)
        self.assertIn("located=False", host.format_event(ls))

        # Located path with a recommendation, being queried, format 195.
        flags = 0x01 | 0x02 | 0x04 | 0x08 | 0x40
        payload = (
            host.encode_address(addr)
            + bytes([flags])
            + struct.pack("<H", 195)
            + struct.pack("<I", 2545)
            + struct.pack("<I", 2545)
            + bytes([1])
            + struct.pack("<I", 1234)
            + struct.pack("<HH", 31, 33)
            + bytes([1])
        )
        ls = host.parse_link_state_payload(payload)
        self.assertTrue(ls.located)
        self.assertEqual(ls.format, 195)
        self.assertEqual(ls.rate_bps, 2545)
        self.assertEqual(ls.recommended_rate_bps, 2545)
        self.assertEqual(ls.knowledge, host.KNOWLEDGE_OWN_ESTIMATE)
        self.assertEqual(ls.path_state, 1)
        self.assertEqual(ls.path_state_name, "BeingQueried")
        self.assertEqual(ls.datagram_room, 31)
        self.assertEqual(ls.burst_room, 33)
        self.assertIn("path_state=BeingQueried", host.format_event(ls))

        # Forgotten path: not located, Gone and PathState Gone.
        payload = (
            host.encode_address(addr)
            + bytes([0x10 | 0x40])
            + bytes([host.KNOWLEDGE_FIRST_CONTACT])
            + struct.pack("<I", 0)
            + struct.pack("<HH", 23, 25)
            + bytes([2])
        )
        ls = host.parse_link_state_payload(payload)
        self.assertFalse(ls.located)
        self.assertTrue(ls.gone)
        self.assertEqual(ls.path_state, 2)
        self.assertEqual(ls.path_state_name, "Gone")

    def test_direct_optional_transmitted_reply_wait_and_dropped_parser(self) -> None:
        addr = host.LinkAddress.from_ascii("NODE")
        payload = (
            struct.pack("<I", 0x01020304)
            + host.encode_address(addr)
            + struct.pack("<IHIQQII", 9, 0xFFFF, 0, 111, 222, 333, 444)
        )
        tx = host.parse_transmitted(payload)
        self.assertEqual(tx.tag, 0x01020304)
        self.assertEqual(tx.to, addr)
        self.assertEqual(tx.burst, 9)
        self.assertIsNone(tx.format)
        self.assertEqual(tx.rate_bps, 0)
        self.assertEqual(tx.time_ticks, 111)
        self.assertEqual(tx.airtime_ticks, 222)
        self.assertEqual(tx.reply_wait_typical_ms, 333)
        self.assertEqual(tx.reply_wait_upper_ms, 444)
        self.assertAlmostEqual(tx.reply_wait_typical_s, 0.333)
        self.assertAlmostEqual(tx.reply_wait_upper_s, 0.444)
        for reason, name in enumerate(
                ("Cancelled", "Expired", "NoLongerFits", "LinkClosed")):
            dropped = host.parse_dropped(struct.pack("<IB", 0x11223344, reason))
            self.assertEqual(dropped.tag, 0x11223344)
            self.assertEqual(dropped.reason_name, name)

    def test_close_events_and_new_session(self) -> None:
        transport, modem, session, ack = make_session()
        modem.auto_transmit = False
        session.set_identity("M0LTE", timeout=0.5)
        from_addr = host.LinkAddress.from_ascii("M0LTE")
        for tag in (0x40, 0x41):
            self.assertEqual(
                session.send(b"queued", host.LinkAddress.everyone(), from_addr,
                             tag=tag, timeout=0.5).result,
                0)
        session.drain_events()
        closed_ok = session.close_session(timeout=0.5, wait_closed=True)
        self.assertTrue(closed_ok)
        self.assertTrue(session.closed)
        events = session.drain_events()
        dropped = [e for e in events if isinstance(e, host.Dropped)]
        self.assertEqual(
            [(d.tag, d.reason, d.reason_name) for d in dropped],
            [(0x40, 3, "LinkClosed"), (0x41, 3, "LinkClosed")])
        closed_events = [e for e in events if isinstance(e, host.Closed)]
        self.assertEqual(len(closed_events), 1)
        self.assertTrue(modem.closed)
        with self.assertRaises(RuntimeError):
            session.set_identity("M0LTE", timeout=0.2)

        ack2 = session.handshake(timeout=0.5)
        self.assertEqual(ack2.selected_version, 1)
        self.assertEqual(modem.hello_count, 2)
        self.assertFalse(session.closed)
        self.assertTrue(session.handshaken)
        self.assertEqual(session.host_seq, 1)
        self.assertEqual(session.expected_modem_seq, 1)
        self.assertEqual(session.set_identity("M0LTE", timeout=0.5).result, 0)
        set_requests = [m for m in modem.host_messages
                        if m.type == host.MSG_SET_IDENTITY]
        self.assertEqual(set_requests[-1].seq, 1)

    def test_enter_bootloader_and_k_leftover(self) -> None:
        transport, modem, session, ack = make_session()
        leftover = session.enter_bootloader(timeout=0.5)
        self.assertTrue(modem.bootloader_entered)
        self.assertTrue(modem.bootloader_mode)
        self.assertEqual(leftover, b"K")
        self.assertTrue(session.bootloader_mode)
        with self.assertRaises(RuntimeError):
            session.set_identity("M0LTE", timeout=0.1)
        # Raw bootloader command after the switch.
        transport.write(b"V")
        self.assertEqual(transport.read(64, 0.2), b"d")

    def test_enter_bootloader_accepts_k_without_transport_ack(self) -> None:
        transport, modem, session, ack = make_session(
            session_kwargs={"ack_timeout": 0.02})
        modem.drop_next_reliable_ack = 1
        leftover = session.enter_bootloader(timeout=0.5)
        self.assertEqual(leftover, b"K")
        self.assertTrue(modem.bootloader_mode)
        self.assertTrue(session.bootloader_mode)

    def test_socket_eof_is_distinct_from_idle(self) -> None:
        import socket
        left, right = socket.socketpair()
        with left, right:
            reader = host.SocketTransport(left)
            self.assertEqual(reader.read(16, 0.0), b"")
            right.close()
            with self.assertRaises(host.TransportError):
                reader.read(16, 0.1)

    def test_socket_transport(self) -> None:
        import socket

        left, right = socket.socketpair()
        t1 = host.SocketTransport(left)
        t2 = host.SocketTransport(right)
        try:
            t1.write(b"abc")
            self.assertEqual(t2.read(16, 0.2), b"abc")
            t2.write(b"xyz")
            self.assertEqual(t1.read(16, 0.2), b"xyz")
        finally:
            t1.close()
            t2.close()

    def test_fd_and_serial_like_transports(self) -> None:
        import os

        read_fd, write_fd = os.pipe()
        fd_writer = host.FdTransport(write_fd)
        fd_reader = host.FdTransport(read_fd)
        try:
            fd_writer.write(b"fd-bytes")
            self.assertEqual(fd_reader.read(16, 0.2), b"fd-bytes")
            self.assertEqual(fd_reader.read(16, 0.01), b"")
            fd_writer.close()
            with self.assertRaises(host.TransportError):
                fd_reader.read(16, 0.1)
        finally:
            fd_writer.close()
            fd_reader.close()

        class SerialLike:
            def __init__(self) -> None:
                self.timeout = 0
                self.buffer = bytearray()
                self.writes = []

            @property
            def in_waiting(self) -> int:
                return len(self.buffer)

            def write(self, data: bytes) -> None:
                self.writes.append(bytes(data))

            def read(self, size: int = 1) -> bytes:
                if not self.buffer:
                    return b""
                count = min(size, len(self.buffer))
                data = bytes(self.buffer[:count])
                del self.buffer[:count]
                return data

        serial_like = SerialLike()
        wrapped = host.coerce_transport(serial_like)
        wrapped.write(b"out")
        self.assertEqual(serial_like.writes, [b"out"])
        serial_like.buffer.extend(b"input")
        self.assertEqual(wrapped.read(16, 0.1), b"input")
        self.assertEqual(serial_like.timeout, 0.1)

    def test_ax25_hello_frame_matches_kiss_demo_layout(self) -> None:
        frame = host.build_ax25_ui_frame("CQ", 0, "HELLO", 0, b"hello world")
        expected = bytes.fromhex(
            "86 a2 40 40 40 40 e0 "
            "90 8a 98 98 9e 40 61 "
            "03 f0 "
            "68 65 6c 6c 6f 20 77 6f 72 6c 64")
        self.assertEqual(frame, expected)

    def test_cli_parser_subcommands(self) -> None:
        parser = host.build_arg_parser()
        args = parser.parse_args(
            ["--port", "/dev/null", "meta", "--key", "0x0100", "0x0101"])
        self.assertEqual(args.command, "meta")
        self.assertEqual(args.baud, 57600)
        self.assertEqual(args.key, [0x0100, 0x0101])
        args = parser.parse_args(["--port", "/dev/null", "send-hello"])
        self.assertEqual(args.command, "send-hello")
        self.assertEqual(args.identity, "M0LTE")


# ---------------------------------------------------------------------------
# Flasher


class FlasherTests(unittest.TestCase):
    def test_fingerprints_and_version_classification(self) -> None:
        self.assertEqual(len(flash.FLASHTNC_FINGERPRINTS), 7)
        expected_256 = 5
        expected_512 = 2
        counts = {flash.EP256: 0, flash.EP512: 0}
        for line, target in flash.FLASHTNC_FINGERPRINTS.items():
            self.assertEqual(flash.classify_hex_text("junk\n" + line + "\n"), target)
            self.assertEqual(flash.classify_hex_lines([line]), target)
            counts[target] += 1
        self.assertEqual(counts[flash.EP256], expected_256)
        self.assertEqual(counts[flash.EP512], expected_512)
        self.assertIn(":102800002f08b000889fbe008a9fbe008c9fbe002c",
                      flash.FLASHTNC_FINGERPRINTS)
        self.assertEqual(flash.classify_hex_text(":00000001ff\n"), "unknown")

        self.assertEqual(flash.chip_from_bootloader_version("d"), flash.EP256)
        self.assertEqual(flash.chip_from_bootloader_version("a"), flash.EP256)
        self.assertEqual(flash.chip_from_bootloader_version("D"), flash.EP512)
        self.assertEqual(flash.chip_from_bootloader_version("B"), flash.EP512)
        with self.assertRaises(flash.FlashError):
            flash.chip_from_bootloader_version("1")
        with self.assertRaises(flash.FlashError):
            flash.chip_from_bootloader_version("dd")

    def test_invalid_images_never_enter_bootloader(self) -> None:
        lines = sample_hex_lines()
        for bad in (lines[2:], lines[:2] + lines[3:],
                    lines[:-1] + sample_hex_lines(flash.EP512)[2:],
                    lines[:1] + [":04040000ffffff00fb"] + lines[2:],
                    lines[:1] + [":0404000001020300 f2"] + lines[2:],
                    lines[:1] + [":0404000001020400f1"] + lines[1:]):
            for enter in (flash.flash_native, flash.flash_legacy):
                t = FakeTransport()
                with self.assertRaises(ValueError):
                    enter(t, bad, flash.EP256)
                self.assertEqual(t.written(), b"")

    def test_load_hex_lines_validation(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            good = pathlib.Path(tmp) / "good.hex"
            good.write_text("\n".join(sample_hex_lines()) + "\n")
            self.assertEqual(flash.load_hex_lines(good), sample_hex_lines())

            missing_eof = pathlib.Path(tmp) / "missing_eof.hex"
            missing_eof.write_text(":020000040005f5\n")
            with self.assertRaises(ValueError):
                flash.load_hex_lines(missing_eof)

            after_eof = pathlib.Path(tmp) / "after_eof.hex"
            after_eof.write_text(
                ":00000001ff\n:020000040005f5\n")
            with self.assertRaises(ValueError):
                flash.load_hex_lines(after_eof)

            bad_checksum = pathlib.Path(tmp) / "bad_checksum.hex"
            bad_checksum.write_text(":020000040005f6\n:00000001ff\n")
            with self.assertRaises(ValueError):
                flash.load_hex_lines(bad_checksum)

    def test_send_hex_lines_first_line_trickle_and_responses(self) -> None:
        transport = FakeTransport()
        responder = BootloaderResponder("d")

        def forward(data: bytes) -> None:
            out = responder.feed(data)
            if out:
                transport.inject(out)

        transport.on_write = forward
        channel = flash.RawChannel(transport)
        lines = sample_hex_lines()
        progress = []
        sleeps = []
        count = flash.send_hex_lines(
            channel,
            lines,
            first_line_delay=0.1,
            response_timeout=0.2,
            progress=lambda done, total: progress.append((done, total)),
            sleep=sleeps.append,
        )
        self.assertEqual(count, len(lines))
        self.assertEqual(responder.lines, lines)
        self.assertTrue(responder.done)
        first_line_bytes = [bytes([b]) for b in (lines[0] + "\n").encode("ascii")]
        self.assertEqual(transport.write_chunks[:len(first_line_bytes)],
                         first_line_bytes)
        self.assertEqual(transport.write_chunks[len(first_line_bytes)],
                         (lines[1] + "\n").encode("ascii"))
        self.assertEqual(sleeps, [0.1] * len(first_line_bytes))
        self.assertEqual(progress[-1], (len(lines), len(lines)))

    def test_send_hex_lines_error_responses(self) -> None:
        for code, expected in (("N", "checksum"), ("F", "flash failure"),
                               ("X", "invalid character")):
            transport = FakeTransport()
            responder = BootloaderResponder("d", fail_line=2, fail_code=code)

            def forward(data: bytes, r: BootloaderResponder = responder,
                        t: FakeTransport = transport) -> None:
                out = r.feed(data)
                if out:
                    t.inject(out)

            transport.on_write = forward
            channel = flash.RawChannel(transport)
            with self.assertRaisesRegex(flash.FlashError, expected):
                flash.send_hex_lines(
                    channel, sample_hex_lines(), first_line_delay=0,
                    response_timeout=0.2)

    def test_flash_native_end_to_end(self) -> None:
        transport = FakeTransport()
        modem = FakeNativeModem(transport, version="d")
        lines = sample_hex_lines()
        logs = []
        count = flash.flash_native(
            transport,
            lines,
            flash.EP256,
            hello_timeout=0.5,
            entry_timeout=0.5,
            boot_timeout=0.5,
            version_timeout=0.5,
            response_timeout=0.5,
            first_line_delay=0,
            log=logs.append,
        )
        self.assertEqual(count, len(lines))
        self.assertTrue(modem.bootloader_entered)
        self.assertEqual(modem.bootloader_responder.lines, lines)
        self.assertTrue(modem.bootloader_responder.done)
        text = "\n".join(logs)
        self.assertIn("ENTER_BOOTLOADER acknowledged", text)
        self.assertIn("bootloader ready", text)
        self.assertIn("target matches hex file", text)
        self.assertIn(f"wrote {len(lines)} hex lines", text)

    def test_flash_native_512_end_to_end(self) -> None:
        transport = FakeTransport()
        modem = FakeNativeModem(transport, version="D")
        lines = sample_hex_lines(flash.EP512)
        logs = []
        count = flash.flash_native(
            transport,
            lines,
            flash.EP512,
            hello_timeout=0.5,
            entry_timeout=0.5,
            boot_timeout=0.5,
            version_timeout=0.5,
            response_timeout=0.5,
            first_line_delay=0,
            log=logs.append,
        )
        self.assertEqual(count, len(lines))
        self.assertEqual(modem.bootloader_responder.lines, lines)
        text = "\n".join(logs)
        self.assertIn("bootloader version: D (dsPIC33EP512GP)", text)
        self.assertIn("target matches hex file: dsPIC33EP512GP", text)

    def test_flash_native_survives_missed_ready_k(self) -> None:
        transport = FakeTransport()
        modem = FakeNativeModem(transport, version="d",
                                suppress_bootloader_k=True)
        lines = sample_hex_lines()
        logs = []
        count = flash.flash_native(
            transport,
            lines,
            flash.EP256,
            hello_timeout=0.5,
            entry_timeout=0.5,
            boot_timeout=0.05,
            version_timeout=0.5,
            response_timeout=0.5,
            first_line_delay=0,
            log=logs.append,
        )
        self.assertEqual(count, len(lines))
        self.assertEqual(modem.bootloader_responder.lines, lines)
        self.assertTrue(modem.bootloader_responder.done)
        text = "\n".join(logs)
        self.assertIn("no K seen; probing bootloader with V", text)
        self.assertIn("bootloader ready (version probe)", text)
        self.assertIn("target matches hex file", text)

    def test_flash_native_chip_mismatch_aborts_before_lines(self) -> None:
        transport = FakeTransport()
        modem = FakeNativeModem(transport, version="D")
        logs = []
        with self.assertRaisesRegex(flash.FlashError, "chip mismatch"):
            flash.flash_native(
                transport,
                sample_hex_lines(),
                flash.EP256,
                hello_timeout=0.5,
                entry_timeout=0.5,
                boot_timeout=0.5,
                version_timeout=0.5,
                response_timeout=0.5,
                first_line_delay=0,
                log=logs.append,
            )
        self.assertEqual(modem.bootloader_responder.lines, [])
        self.assertEqual(modem.bootloader_responder.resets, 1)

    def test_flash_legacy_full_sequence(self) -> None:
        transport = FakeTransport()
        transport.inject(b"junk before flash")
        modem = FakeLegacyModem(transport, stranded=False, version="d")
        lines = sample_hex_lines()
        logs = []
        count = flash.flash_legacy(
            transport,
            lines,
            flash.EP256,
            drain_quiet=0.005,
            drain_total=0.1,
            probe_timeout=0.01,
            getall_delay=0.0,
            boot_timeout=0.2,
            version_timeout=0.2,
            response_timeout=0.2,
            first_line_delay=0,
            log=logs.append,
        )
        self.assertEqual(count, len(lines))
        self.assertEqual(modem.probe_count, 1)
        self.assertEqual(modem.getall_count, 3)
        self.assertEqual(modem.entry_count, 1)
        self.assertEqual(modem.responder.lines, lines)
        self.assertTrue(modem.responder.done)
        text = "\n".join(logs)
        self.assertIn("flushing serial input", text)
        self.assertIn("sending GETALL flush frames", text)
        self.assertIn("TNC entered bootloader mode", text)
        self.assertIn(f"wrote {len(lines)} hex lines", text)
        writes = transport.written()
        self.assertIn(flash.LEGACY_GETALL, writes)
        self.assertIn(flash.LEGACY_ENTRY, writes)

    def test_flash_legacy_stranded_bootloader(self) -> None:
        transport = FakeTransport()
        modem = FakeLegacyModem(transport, stranded=True, version="d")
        lines = sample_hex_lines()
        logs = []
        count = flash.flash_legacy(
            transport,
            lines,
            flash.EP256,
            drain_quiet=0.005,
            drain_total=0.1,
            probe_timeout=0.05,
            getall_delay=0.0,
            boot_timeout=0.2,
            version_timeout=0.2,
            response_timeout=0.2,
            first_line_delay=0,
            log=logs.append,
        )
        self.assertEqual(count, len(lines))
        self.assertEqual(modem.getall_count, 0)
        self.assertEqual(modem.entry_count, 0)
        self.assertGreaterEqual(modem.responder.resets, 1)
        self.assertEqual(modem.responder.lines, lines)
        self.assertTrue(modem.responder.done)
        text = "\n".join(logs)
        self.assertIn("found stranded bootloader", text)
        self.assertNotIn("sending GETALL flush frames", text)


class TermiosTransportTests(unittest.TestCase):
    def test_pty_roundtrip_via_standard_library(self) -> None:
        import os
        import pty
        master, slave = pty.openpty()
        try:
            path = os.ttyname(slave)
            transport = host.SerialTransport(path, 57600, prefer_pyserial=False)
            try:
                self.assertIsInstance(transport._termios, host.TermiosTransport)
                os.write(master, b"hello")
                self.assertEqual(transport.read(16, 0.5), b"hello")
                transport.write(b"world")
                read = b""
                import select
                deadline = time.monotonic() + 1.0
                while len(read) < 5 and time.monotonic() < deadline:
                    ready, _, _ = select.select([master], [], [], 0.1)
                    if ready:
                        read += os.read(master, 16)
                self.assertEqual(read, b"world")
            finally:
                transport.close()
        finally:
            os.close(slave)
            os.close(master)


if __name__ == "__main__":
    unittest.main()
