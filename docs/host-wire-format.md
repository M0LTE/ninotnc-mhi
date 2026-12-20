# NinoTNC native host wire format (draft v1)

Status: implemented by firmware v0.2.0 and `tools/ninotnc_host.py` /
`tools/ninotnc_flash.py`. It replaces KISS on UART1. ADR 0001 and ADR 0002
give the context.

This document defines the serial transport, session rules and message
payloads for the Packet.ModemHost contract. All multi-byte integers are
little-endian. "Request" means host to modem; "response" and "event" mean
modem to host.

## 1. Framing and bootloader escape

- A native frame is `0x00`, COBS-encoded payload, `0x00`. Every native
  frame begins with a `0x00` delimiter.
- The decoded payload is the 9-byte message header, `len` payload bytes,
  and a 2-byte CRC. The CRC is CRC-16/X.25 (reflected polynomial 0x8408,
  initial value 0xffff, final complement) over the header and payload,
  appended low byte first. A receiver can check the residue over the whole
  decoded payload (including CRC) equals 0xf0b8.
- The maximum decoded frame is 640 bytes. Hosts must offer at least 600
  bytes. Frames that decode shorter than 11 bytes, fail COBS, fail the CRC,
  or exceed 640 bytes are discarded.
- COBS follows the usual definition: the encoded stream contains no zero
  bytes, and the terminating zero delimiter is not part of the encoding.
- **Stock flashtnc recovery escape:** while the receiver is idle (after a
  delimiter and before the next native frame's leading `0x00`), it scans
  non-zero bytes for the exact four-byte sequence `c0 0d 37 c0`. On a match
  the firmware calls the stock bootloader at PC 0x029400. This is a
  maintenance escape, not part of the host API, and keeps stock
  `flashtnc.py` able to reflash the custom firmware. Inside a native frame
  (between the leading `0x00` and the next `0x00`) the scanner is not run.

## 2. Message header

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | version = 1 |
| 1 | 1 | type |
| 2 | 2 | seq (sender's reliable sequence, 0 for unsequenced) |
| 4 | 2 | ack (sequence being acknowledged in MSG_ACK; 0 otherwise) |
| 6 | 1 | flags (reserved, 0) |
| 7 | 2 | payload length (`len`) |
| 9 | `len` | payload |
| 9 + len | 2 | CRC-16/X.25 over bytes 0..9+len-1 |

## 3. Session, reliability and flow control

- The session starts with host `HELLO` and modem `HELLO_ACK`, both
  unsequenced (`seq = 0`). A `HELLO` received at any time starts a new
  session: both directions reset sequence numbers to 1, all queues from the
  previous session are discarded without events, any transmission in
  progress is aborted without an event, and the modem then sends
  `HELLO_ACK`.
- Reliable messages in each direction use stop-and-wait with 16-bit
  sequence numbers starting at 1, wrapping from 65535 back to 1 and
  skipping 0 (which is reserved for unsequenced messages). The receiver
  keeps `expected_seq` and `last_acked_seq`.
  - A frame with `seq == expected_seq` is accepted, delivered/answered,
    `last_acked_seq = seq`, `expected_seq = seq + 1`, and a `MSG_ACK` with
    `ack = seq` is sent immediately.
  - A duplicate (`seq == last_acked_seq`) is not delivered again; the
    receiver re-sends `MSG_ACK` with `ack = seq`.
  - Any other sequence is ignored (no state changes).
- The sender keeps the last reliable frame until `MSG_ACK` with matching
  `ack`. If no ACK arrives within 400 ms it retransmits the identical
  encoded frame. A new reliable frame is sent only after the previous one
  is acknowledged. `MSG_ACK` itself is not acknowledged.
- The modem sends at most one reliable message at a time and holds further
  responses/events in a FIFO queue. It reserves room for every accepted
  datagram's eventual `TRANSMITTED`/`DROPPED` outcome, and defers
  processing a new reliable host request (no transport ACK, so the host
  retransmits) when the event queue lacks headroom for its response. It
  therefore never silently loses an accepted datagram's outcome or a
  reliable request's response.
- Receivers tolerate repeated `0x00` delimiters between frames; a single
  `0x00` starts a frame and the next `0x00` after a non-empty COBS payload
  ends it.
- **Heartbeat and lease:** the host sends `PING` at least every 1000 ms
  when otherwise idle. The modem sends `PONG`. Any valid frame from the
  host resets the lease timer. If 5000 ms pass with no valid host frame,
  the modem treats the host as gone, drops queued datagrams without
  events, aborts any transmission in progress, and clears the session. A new
  `HELLO` starts again.
- `MSG_CLOSE` is a reliable host request. On acceptance the modem drops
  every queued datagram with `DROPPED(LinkClosed)`, emits `CLOSED`, and
  stops the session after those events are acknowledged. A subsequent
  `HELLO` starts a new session.

## 4. Message types

Unsequenced: `HELLO` 0x01, `HELLO_ACK` 0x02, `ACK` 0x03, `PING` 0x04,
`PONG` 0x05, `ERROR` 0x06. All other types are reliable.

### 0x01 HELLO (host)
```
u8  proto_min = 1
u8  proto_max = 1
u16 host_max_frame
u8  client_name_len (0..31)
u8  client_name[...]
```

### 0x02 HELLO_ACK (modem)
```
u8  selected_version = 1
u16 modem_max_frame (640)
u16 max_datagram (512 in v0.2.0)
u32 clock_hz        (57604, the Timer3 tick rate)
u32 capabilities (bits below)
u16 lease_ms (5000)
u32 ack_timeout_ms (400)
u8  modem_name_len
u8  modem_name[...]        e.g. "N9600A native modem"
u8  fw_version_len
u8  fw_version[...]        e.g. "0.2.0"
```
Capability bits match `ModemCapabilities` plus protocol features:
`0 Adaptive, 1 ExactTransmitted, 2 Cancel, 3 ChannelBusy, 4 ReceivingBracket,
5 ReplyWait, 6 PathReport, 7 BurstNotDecoded, 8 Congestion, 9 Occupancy,
10 ExpeditedFirstSlot, 11 SenderAddress, 12 Quality, 13 Closed/Lifetime,
14 Metadata`.

### 0x03 ACK (both)
Header `seq = 0`, `ack = acknowledged seq`, empty payload.

### 0x04 PING (host), 0x05 PONG (modem)
PING payload: `u32 token`.
PONG payload: `u32 token`, `u64 modem_tick` (clock at response).

### 0x06 ERROR (modem, optional)
`u16 code`, `u8 text_len`, `text[...]`. Codes: 1 bad version, 2 bad request,
3 unsupported.

## 5. Link address encoding

An address in a payload is encoded as:
- `0xff`: `LinkAddress.Everyone`
- `0xfe`: key-only, followed by `u32 key`
- `0x01..0x20`: full address, followed by that many bytes

Empty/default addresses are invalid in a `SEND` request. Plain-profile
firmware compares addresses by the contract's CRC-32 key for key-only and
full forms.

## 6. Metadata

`META_GET` (0x10, reliable request): `u16 count`, then `count` key IDs
(`u16`). `count = 0` requests every supported key.
`META_LIST` (0x11, reliable response): `u16 corr_seq` (the request's seq),
`u16 item_count`, then items of `u16 key`, `u8 type`, `u16 len`, `value`.
Unknown requested keys are omitted. Types: `1 u8, 2 u16, 3 u32, 4 u64,
5 i32, 6 ASCII/UTF-8 string, 7 bytes`.

Keys in v0.2.0:

| Key | Type | Value |
|---|---|---|
| 0x0001 | string | firmware name |
| 0x0002 | string | firmware version |
| 0x0003 | string | hardware board |
| 0x0004 | string | MCU name |
| 0x0005 | u32 | Fcy in Hz |
| 0x0100 | string | mode name |
| 0x0101 | string | modulation |
| 0x0102 | string | framing (e.g. `AX.25 HDLC` or `IL2P+CRC`) |
| 0x0103 | u32 | bit rate, bit/s |
| 0x0104 | u32 | symbol rate, baud |
| 0x0105 | u32 | carrier centre, Hz (0 if not applicable) |
| 0x0106 | u32 | occupied bandwidth limit, Hz (0 if unknown) |
| 0x0107 | u16 | maximum datagram bytes |
| 0x0108 | u16 | NinoTNC mode number if it is a stock mode, else 0 |
| 0x0200 | i32 | last measured RX frequency offset, 0.01 Hz units (omit if unsupported) |
| 0x0201 | i32 | last measured RX quality, 0.01 dB units (omit if unsupported) |
| 0x0202 | u8 | DIP switch nibble as wired |
| 0x0203 | u8 | PTT state 0/1 |
| 0x0204 | u64 | modem clock ticks (uptime) |
| 0x0300 | u16 | configured PTT key-up lead, ms (0..2550) |
| 0x0301 | u16 | configured NinoTNC PSK preamble TXDELAY, ms (0..2550; mode 5/9 images only) |
| 0x0302 | u16 | configured PTT tail hold after audio, ms (0..2550) |
| 0x0303 | u16 | effective preamble bits in the current PSK mode (read-only; mode 5/9 images only) |

## 7. Requests and responses

### 0x20 SET_IDENTITY (request), 0x21 IDENTITY_RESPONSE
Request: `u8 len (1..16)`, ASCII callsign. Allowed characters A-Z, 0-9,
`/`, `-`. Response: `u16 corr_seq`, `u8 result` (0 Accepted, 1 Invalid,
2 Different).

### 0x22 SEND (request), 0x23 SEND_RESPONSE
Request:
```
u32 tag
u8  flags        bit0 expedited, bit1 report_wanted
u8  protocol
address to
address from
u16 datagram_len
u8  datagram[...]
```
Response: `u16 corr_seq`, `u8 result` (0 Accepted, 1 TooLarge, 2 QueueFull,
3 NoIdentity).
Checks in order: identity set, datagram 1..max_datagram, queue/event space,
address table room. A refused send queues nothing and raises no event.

### 0x24 CANCEL_TAG (request), 0x25 CANCEL_RESPONSE
Request: `u32 tag`. Response: `u16 corr_seq`, `u16 count`.

### 0x26 CANCEL_ADDRESS (request), 0x25 CANCEL_RESPONSE
Request: address encoding (Everyone or unknown key returns 0). Response as
above.

### 0x28 SNAPSHOT (request), 0x29 SNAPSHOT_RESPONSE
Request: empty. Response: `u16 corr_seq`, `u8 count`, then `count` link
state entries.

### 0x2a CLOSE (request)
Empty payload. Accepted like any reliable request (transport ACK), then the
modem queues `DROPPED(LinkClosed)` for queued datagrams and one `CLOSED`
event, in that order; after they are acknowledged it stops the session and
raises nothing more until a new HELLO.

### 0x2b ENTER_BOOTLOADER (request)
Empty payload. On acceptance the modem sends the transport ACK and then
calls the stock NinoTNC bootloader at PC 0x029400. No native frames are
processed after that. The host waits for the bootloader's raw `K` and then
speaks the stock bootloader ASCII/Intel HEX protocol. This is the primary
flashing path; the idle-state `c0 0d 37 c0` escape remains as a recovery
path for stock `flashtnc.py`.

### 0x2c SET_CONFIG (request), 0x2d CONFIG_RESPONSE
Request:
```
u16 item_count
repeat item_count:
  u16 key
  u16 len
  u8  value[len]
```
Known settable keys are `0x0300` (tx key-up ms), `0x0301` (NinoTNC PSK
preamble TXDELAY ms, mode 5/9 images only) and `0x0302` (tx tail ms), each
with `len = 2` and an unsigned value 0..2550. A request is atomic: validate
all items before applying any. Response: `u16 corr_seq`, `u8 result`
(0 Accepted, 1 Invalid malformed/out-of-range, 2 Unsupported unknown key or
key not applicable to this image). Values persist across sessions until
reboot, apply from the next burst, and are reflected by metadata
`0x0300..0x0303`. The host should not put TX timing in `SEND`; it stays
modem configuration.

### Link state entry encoding (used by LINK_STATE and SNAPSHOT)
```
address
u8  flags: bit0 located, bit1 has_format, bit2 has_rate,
           bit3 has_recommended_rate, bit4 gone, bit5 has_reply_waits,
           bit6 has_path_state
if has_format: u16 format
if has_rate: u32 rate_bps (rounded)
if has_recommended_rate: u32 recommended_rate_bps
u8  knowledge (0 FirstContact, 1 OwnEstimate, 2 Report, 3 Configured)
u32 age_ms
u16 datagram_room
u16 burst_room
if has_reply_waits: u32 typical_ms, u32 upper_ms
if has_path_state: u8 path_state (0 Up, 1 BeingQueried, 2 Gone)
```
For the plain profile: located=1, has_format=1, has_rate=1,
has_recommended_rate=0, gone=0, has_reply_waits=0, has_path_state=0,
knowledge=3 (Configured), age_ms=0, datagram_room=burst_room.

## 8. Events

All are reliable modem-to-host messages with their own seq.

### 0x80 TRANSMITTED
```
u32 tag
address to
u32 burst
u16 format (0xffff = none)
u32 rate_bps (0 = none)
u64 time_ticks     (modem clock at burst end)
u64 airtime_ticks  (burst audio start to end, excluding PTT lead/tail)
```
Reply-wait fields are absent when ReplyWait capability is false.

### 0x81 DROPPED
`u32 tag`, `u8 reason` (0 Cancelled, 1 Expired, 2 NoLongerFits,
3 LinkClosed).

### 0x82 RECEIVED
```
u8  flags          bit0 has_from, bit1 has_for, bit2 has_quality
u8  protocol
u8  addressing     0 ToThisStation, 1 ToEveryone, 2 ForAddressNotYetLocated,
                   3 Unknown
if has_from: address
if has_for: address
if has_quality: i16 quality (0.01 dB units)
u16 datagram_len
u8  datagram[...]
```
Plain profile: flags=0, protocol=0, addressing=3.

### 0x83 LINK_STATE
One link state entry.

### 0x84 CHANNEL_BUSY
`u8 busy` (0/1).

### 0x85 CONGESTION
`address`, `u8 writable` (0/1). Raised when a queue becomes full for a
destination (writable=0) and when it falls below half (writable=1).

### 0x86 OCCUPANCY
```
u64 time_ticks
for LastMinute and LastTenMinutes:
  u32 busy_ppm, own_ppm, others_read_ppm, unreadable_ppm (0..1000000)
```
Raised every 10 s while the session is open.

### 0x87 CLOSED
Empty payload. Raised once after all queued datagrams have been dropped on
`CLOSE` or link loss while the host is still connected; nothing follows it.

## 9. Plain-profile behaviour in v0.2.0

The current image is the protocol mule: one 1200 baud Bell 202 AFSK AX.25
SW modem, with the following capabilities true: ExactTransmitted, Cancel,
ChannelBusy, Congestion, Occupancy, ExpeditedFirstSlot, Closed, Metadata.
Adaptive, ReplyWait, PathReport, BurstNotDecoded, SenderAddress, Quality
and ReceivingBracket are false.

- `LinkState` is one Configured answer per non-Everyone destination address
  the first time `SEND` is accepted for it. `SNAPSHOT` returns those entries
  in first-sent order. Up to 8 addresses are remembered; further new
  addresses get `QueueFull`.
- Queue: four queued datagram slots shared by all destinations (plus the
  burst currently on air), bounded by count rather than estimated airtime. Accepted datagrams end in exactly one
  `TRANSMITTED` or `DROPPED`. `CANCEL` removes queued datagrams and emits
  `DROPPED(Cancelled)` in queue order. Accepting the fourth datagram raises
  `CONGESTION(writable=false)` for its destination; sends arriving while
  the queue is full return `QueueFull` (and if the destination is already
  in the address table it is marked too). When a slot frees,
  `CONGESTION(writable=true)` is raised for each marked address. Expedited
  datagrams are sent before ordinary ones.
- A burst already keyed when `CANCEL`, `CLOSE` or a new `HELLO` arrives is
  handled as follows: `CANCEL` does not affect it, `CLOSE` lets it finish
  and emits its `TRANSMITTED` before `CLOSED`, and a new `HELLO` aborts it
  without an event.
- `TRANSMITTED` is raised with the burst's end tick and airtime after the
  final audio sample leaves the modem (before the PTT tail finishes).
- `CHANNEL_BUSY` follows the receiver's carrier detector (and own
  transmission), with the 100 ms own tail included in busy occupancy.
- `OCCUPANCY` splits busy time into own transmissions and unreadable RX
  energy; `others_read` is 0 in the plain mule.
- Mode selection is compile-time. The 1200 AFSK mule reports format 6 and
  rate 1200 in link state and transmitted events.

## 10. Mode 5 and mode 9 images (v0.3.0)

Single-mode v0.3.0 images use the same wire protocol and plain-profile
capability mask. Mode metadata and link/transmitted values change:

| Field | Mode 5 image | Mode 9 image |
|---|---|---|
| Firmware version | 0.3.0 | 0.3.0 |
| Mode name | `3600 QPSK IL2P+CRC (NinoTNC mode 5)` | `600 QPSK IL2P+CRC (NinoTNC mode 9)` |
| Modulation / framing | `QPSK 1800 Bd` / `IL2P+CRC` | `QPSK 300 Bd` / `IL2P+CRC` |
| Format in link state and `TRANSMITTED` | 5 | 9 |
| Rate in link state and `TRANSMITTED` | 3600 bit/s | 600 bit/s |
| Bit rate / symbol rate / carrier | 3600 / 1800 / 1650 Hz | 600 / 300 / 1500 Hz |
| Occupied bandwidth metadata | 3000 Hz | 500 Hz |
| NinoTNC mode number | 5 | 9 |

The host datagram is a whole AX.25 frame without FCS; the modem applies
IL2P+CRC framing (Type 0 with the RESERVED bit set, RS parity and
Hamming-encoded CRC-16/X.25 trailer) instead of AX.25 HDLC/FCS. Airtime in
`TRANSMITTED` covers the audio from the start of the preamble through the
flushed RRC tail; key-up lead before audio and PTT tail after audio are
not part of audio airtime but do count as own channel busy/occupancy.

TX timing in v0.3.0:

| Setting | Mode 5/9 default | Mule default | Meaning |
|---|---|---|---|
| `tx_keyup_ms` | 0 ms | 300 ms | silent keyed PTT lead before audio |
| `tx_preamble_ms` | 50 ms | unsupported (fixed 16 HDLC flags) | PSK all-zero preamble duration; effective bits = max(32, ms * bit_rate / 1000) rounded even |
| `tx_tail_ms` | 20 ms | 20 ms | PTT hold after the last audio sample |

At the 50 ms default the effective preamble is 32 bits (53.3 ms minimum)
in mode 9 and 180 bits (50 ms) in mode 5. Key-up, preamble and tail are
settable with `SET_CONFIG` (0..2550 ms); `tx_preamble_bits` metadata gives
the resulting bit count.

RX uses the fixed-point QPSK demodulator plus the same IL2P+CRC deframer;
valid frames raise `RECEIVED` with addressing Unknown and no
from/for/quality fields, like the mule. Metadata key `0x0200` reports the
last tracked RX carrier offset in 0.01 Hz units (i32) and is omitted by
the mule. The capability mask stays unchanged unless a receiver-specific
capability is genuinely added.

## 11. Timing settings and future OFDM-FM

The native interface separates three timings that KISS historically
conflated:

1. `tx_keyup_ms`: physical radio/audio-chain key-up lead before any
   symbol. Applies to every mode.
2. Preamble/acquisition: for NinoTNC PSK modes this is `tx_preamble_ms`
   converted to all-zero symbols. For an adaptive OFDM-FM burst it belongs
   to the selected format's burst structure (openings, header and sync),
   not to a host-chosen millisecond value. Key-up and tail remain common
   radio settings; an OFDM-FM implementation should report its actual
   burst preamble/header length through metadata or link state rather than
   applying the PSK preamble formula. A future minimum key-up extension
   can be added without touching `SEND`.
3. `tx_tail_ms`: PTT hold after audio ends for radios with digital audio
   chains or slow unkey. Applies to every mode and shows up in
   `CHANNEL_BUSY`/occupancy, not in audio airtime.

The host never sends PTT timing in `SEND`; retry/reply timers use
`TRANSMITTED` and modem events, not a host-known lead-in value.
