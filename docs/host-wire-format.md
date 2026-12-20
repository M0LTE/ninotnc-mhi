# Native host wire protocol (proposed prototype, version 1)

Status: **prototype / proposed**. This document completely specifies the
current serial protocol implemented by firmware v0.2.0 (mule) and v0.3.0
(mode 5/9) and by `tools/ninotnc_host.py` and `tools/ninotnc_flash.py`,
but the wire format is **not settled**. ADR 0001 settles only the
direction (a native binary replacement for KISS using the
`Packet.ModemHost` contract); message IDs, framing, session rules,
metadata keys and configuration persistence may still change. Section 12
lists known open design questions.

All multi-byte integers are little-endian. "Request" means host to modem;
"response" and "event" mean modem to host. The protocol carries the
`Packet.ModemHost` operations and events over UART1 at 57600 8N1.

## 1. Serial framing and bootloader escape

- A native frame is `0x00`, COBS-encoded payload, `0x00`. Every frame
  begins and ends with a `0x00` delimiter.
- The decoded payload is the 9-byte header, `len` payload bytes, then a
  2-byte CRC. The CRC is CRC-16/X.25 (reflected polynomial 0x8408, initial
  value 0xffff, final complement) over the header and payload, appended
  low byte first. The residue over the whole decoded payload including
  CRC is 0xf0b8.
- Maximum decoded frame is 640 bytes. Worst-case COBS encoding of 640
  bytes is 643 bytes, plus the two delimiters = 645 bytes on the wire; the
  firmware receive/transmit encoded buffers are 648 bytes. Hosts must
  offer at least 600 decoded bytes in `HELLO`. Frames shorter than 11
  decoded bytes, failing COBS, failing CRC, or longer than 640 bytes are
  discarded.
- COBS output contains no zero bytes. Receivers tolerate repeated `0x00`
  delimiters between frames: a zero starts a frame, and the next zero
  after a non-empty COBS payload ends it. Empty delimiter runs are not
  decoded.
- **Stock bootloader recovery escape:** while idle (outside a native
  frame), the firmware scans raw non-zero bytes for the exact sequence
  `c0 0d 37 c0` and, on a match, calls the stock bootloader at PC
  `0x029400`. Inside a native frame (between its leading zero and the
  terminating zero) the scanner is not run. This is a maintenance escape,
  not part of the host API; it lets stock `flashtnc.py` and
  `tools/ninotnc_flash.py --legacy` reflash a running board. It is a
  prototype compromise (ADR 0002).

## 2. Message header

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | `version` = 1 |
| 1 | 1 | `type` |
| 2 | 2 | `seq` (sender's reliable sequence; 0 for unsequenced) |
| 4 | 2 | `ack` (acknowledged sequence in `MSG_ACK`; 0 otherwise) |
| 6 | 1 | `flags` (reserved, 0) |
| 7 | 2 | `len` (payload length) |
| 9 | `len` | payload |
| 9 + `len` | 2 | CRC-16/X.25 over bytes 0..8+`len` |

Frames with a version other than 1 are discarded by the firmware; there
is no version negotiation beyond `HELLO`.

## 3. Session, reliability and flow control

- A session starts with host `HELLO` and modem `HELLO_ACK`, both
  unsequenced (`seq = 0`). A valid `HELLO` at any time starts a new
  session: both sequence directions reset to 1, queues and address table
  are dropped without events, RX slots and event ring are cleared,
  occupancy resets, any transmission in progress is aborted without an
  event, and `HELLO_ACK` is sent. Configuration (identity and TX timing)
  survives across sessions until reboot.
- Reliable messages in each direction use stop-and-wait with 16-bit
  sequence numbers starting at 1, wrapping from 65535 to 1 and skipping
  0. Each receiver keeps `expected_seq` and `last_acked_seq`.
  - `seq == expected_seq`: the frame is accepted, delivered/answered,
    `last_acked_seq` and `expected_seq` advance, and a `MSG_ACK` with
    `ack = seq` is sent.
  - `seq == last_acked_seq`: treated as a duplicate; not delivered again,
    and `MSG_ACK` is re-sent.
  - Any other sequence: ignored with no state change.
- The sender keeps the last reliable frame until a `MSG_ACK` with
  matching `ack` arrives. If no ACK arrives within 400 ms it retransmits
  the identical frame. A new reliable frame is sent only after the
  previous one is acknowledged. `MSG_ACK` itself is not acknowledged.
- The modem sends at most one reliable message at a time; further
  responses and events wait in a FIFO event ring. It reserves 66 bytes
  for every accepted datagram's eventual `TRANSMITTED` or `DROPPED`
  outcome. A new reliable host request is processed only when the event
  ring has at least 600 free bytes above that reserve and the UART TX
  ring has room for its ACK; otherwise it is left unacknowledged so the
  host retransmits after its ACK timeout. Non-outcome events use the same
  reserve check. This prevents a lost outcome or response under
  backpressure.
- **Heartbeat and lease:** the host sends `PING` when otherwise idle,
  at least every 1000 ms. The modem replies `PONG`. Any valid host frame
  refreshes the lease timer. After 5000 ms with no valid host frame, the
  modem drops queued datagrams without events, aborts any transmission in
  progress, clears the session and ignores traffic until a new `HELLO`.
- **Close:** `CLOSE` is a reliable host request with empty payload.
  After its transport ACK the modem drops queued datagrams with
  `DROPPED(LinkClosed)`, lets any already-keyed burst finish and emit
  `TRANSMITTED`, then queues one `CLOSED`. Once `CLOSED` is acknowledged
  the session stops. New reliable requests other than `CLOSE`
  are not acknowledged while closing; a duplicate or fresh `CLOSE` is
  still received harmlessly. A new `HELLO` starts a new
  session.
- **Malformed input:** frames failing COBS/CRC/length/version are
  discarded silently. A reliable host frame with a well-formed header but
  malformed payload is still transport-ACKed; each handler then either
  returns an `Invalid`/`Unsupported` result where defined
  (`SET_IDENTITY`/`SET_CONFIG`) or silently drops the request
  (`SEND`/cancels/snapshot/meta/close/bootloader). No `ERROR` response is
  emitted by the current prototype. Hosts must send well-formed payloads.

## 4. Message types

Unsequenced (`seq = 0`): `HELLO` 0x01, `HELLO_ACK` 0x02, `ACK` 0x03,
`PING` 0x04, `PONG` 0x05, `ERROR` 0x06. All other defined types are
reliable.

### 0x01 HELLO (host)

```
u8  proto_min = 1
u8  proto_max = 1
u16 host_max_frame        (>= 600)
u8  client_name_len       (0..31)
u8  client_name[...]
```

Payload length must be exactly `5 + client_name_len`; `proto_min` must
be <= 1 and `proto_max` >= 1. Invalid `HELLO` frames are ignored with no
session state change; like any valid-CRC host frame they still refresh
the lease timer.

### 0x02 HELLO_ACK (modem)

```
u8  selected_version = 1
u16 modem_max_frame = 640
u16 max_datagram = 512
u32 clock_hz = 57604
u32 capabilities
u16 lease_ms = 5000
u32 ack_timeout_ms = 400
u8  modem_name_len
u8  modem_name[...]        "N9600A native modem"
u8  fw_version_len
u8  fw_version[...]        "0.2.0" or "0.3.0"
```

Capability bits follow `Packet.ModemHost.ModemCapabilities` plus two
protocol extensions:

| Bit | Name | Current value |
|---:|---|---|
| 0 | Adaptive | 0 |
| 1 | ExactTransmitted | 1 |
| 2 | Cancel | 1 |
| 3 | ChannelBusy | 1 |
| 4 | ReceivingBracket | 0 |
| 5 | ReplyWait | 0 |
| 6 | PathReport | 0 |
| 7 | BurstNotDecoded | 0 |
| 8 | Congestion | 1 |
| 9 | Occupancy | 1 |
| 10 | ExpeditedFirstSlot | 1 |
| 11 | SenderAddress | 0 |
| 12 | Quality | 0 |
| 13 | Closed/Lifetime | 1 |
| 14 | Metadata | 1 |

The current mask is `0x0000670e` for all images.

### 0x03 ACK (both)

Header `seq = 0`, `ack = acknowledged sequence`, empty payload.

### 0x04 PING (host), 0x05 PONG (modem)

PING payload: `u32 token`. PONG payload: `u32 token`, `u64 modem_tick`
(the 64-bit Timer3 clock at response). PONG is only sent while a session
is active and the PING payload is 4 bytes.

### 0x06 ERROR (modem, optional)

`u16 code`, `u8 text_len`, `text[...]`. Defined codes: 1 bad version,
2 bad request, 3 unsupported. The host parser accepts it, but the current
firmware never emits `ERROR`.

## 4a. Payload and protocol-byte model

The intended host interface is payload-agnostic. A host datagram is an
opaque byte string, a link address is opaque, and the `protocol` byte is
datagram metadata: the modem should carry it unchanged from `SEND` into
the transmitted mode payload and from a received payload into
`RECEIVED`, without filtering or interpreting it. Mode-specific framing
(HDLC/AX.25 FCS for the mule, IL2P+CRC for modes 5/9, OFDM coding for
future OFDM-FM) belongs below that boundary.

The current v0.2.0/v0.3.0 prototype does not yet meet this: their mode
profiles are stock-compatible AX.25-shaped modes, `SEND` accepts and
discards `protocol`, and `RECEIVED` always reports 0. That is a prototype
gap to fix before non-AX.25 or OFDM-FM use (ADR 0006). The OFDM-FM mode
interface must not require AX.25 frames, callsigns, PID/FCS or HDLC.

## 5. Link address encoding

An address in a payload is:

- `0xff`: `LinkAddress.Everyone`.
- `0xfe`: key-only, followed by `u32 key`.
- `0x01..0x20`: full address, followed by that many opaque bytes.

Empty/default addresses are invalid in `SEND`: `to` must not be empty and
`from` must be a non-empty station address (not `Everyone`). Plain-profile
firmware compares addresses by the contract CRC-32 key (polynomial
0x04C11DB7, init 0xffffffff, MSB-first per byte, no reflection or final
invert). Key-only and full forms of the same key share one address table
entry and queue; events carry the form stored when the address was first
accepted.

## 6. Metadata

`META_GET` (0x10, reliable request): `u16 count`, then `count` key IDs
(`u16`); `count = 0` requests every supported key. Payload length must be
`2 + 2*count`.

`META_LIST` (0x11, reliable response): `u16 corr_seq`, `u16 item_count`,
then items of `u16 key`, `u8 type`, `u16 len`, `value`. Unknown keys are
omitted. Types: `1 u8, 2 u16, 3 u32, 4 u64, 5 i32, 6 ASCII/UTF-8 string,
7 bytes`. Current response buffer caps the encoded payload at 560 bytes
(including `corr_seq` and `item_count`); items are appended until full.

Keys implemented by the current images:

| Key | Type | Images | Meaning |
|---|---|---|---|
| 0x0001 | string | all | firmware name (`N9600A native modem`) |
| 0x0002 | string | all | firmware version (`0.2.0` mule, `0.3.0` mode 5/9) |
| 0x0003 | string | all | hardware board (`N9600A4r2`) |
| 0x0004 | string | all | MCU name (`dsPIC33EP256GP502`) |
| 0x0005 | u32 | all | Fcy in Hz (66360000) |
| 0x0100 | string | all | mode name |
| 0x0101 | string | all | modulation |
| 0x0102 | string | all | framing (`AX.25 HDLC` or `IL2P+CRC`) |
| 0x0103 | u32 | all | bit rate, bit/s |
| 0x0104 | u32 | all | symbol rate, baud |
| 0x0105 | u32 | all | carrier centre, Hz (0 for mule) |
| 0x0106 | u32 | all | occupied bandwidth limit, Hz (0 for mule) |
| 0x0107 | u16 | all | maximum datagram bytes (512) |
| 0x0108 | u16 | all | NinoTNC mode number: 6 mule, 5 or 9 PSK |
| 0x0200 | i32 | PSK only | last tracked RX carrier offset, 0.01 Hz units |
| 0x0201 | i32 | none yet | RX quality in 0.01 dB units (defined, not emitted) |
| 0x0202 | u8 | all | DIP switch nibble as wired |
| 0x0203 | u8 | all | PTT state 0/1 |
| 0x0204 | u64 | all | modem clock ticks (Timer3 uptime) |
| 0x0300 | u16 | all | `tx_keyup_ms` (0..2550) |
| 0x0301 | u16 | PSK only | `tx_preamble_ms` (0..2550) |
| 0x0302 | u16 | all | `tx_tail_ms` (0..2550) |
| 0x0303 | u16 | PSK only | effective `tx_preamble_bits` (read-only) |

The mule reports 19 metadata items; mode 5/9 images report 22. Dynamic
values (`0x0200`, `0x0202`..`0x0204`, config) are sampled when
`META_GET` is answered. `0x0200` reflects the last tracker/seed value and
can be nonzero on idle noise before any burst. Metadata is informational;
the capability bits and typed events remain authoritative.

## 7. Requests and responses

### 0x20 SET_IDENTITY (request), 0x21 IDENTITY_RESPONSE

Request: `u8 len` (1..16), then ASCII callsign bytes from `A-Z`, `0-9`,
`/`, `-`. Response: `u16 corr_seq`, `u8 result` (0 Accepted, 1 Invalid,
2 Different). Identity persists across sessions until reboot; a different
callsign returns `Different` and changes nothing; same callsign returns
`Accepted`.

### 0x22 SEND (request), 0x23 SEND_RESPONSE

Request payload:

```
u32 tag
u8  flags        bit0 expedited, bit1 report_wanted (ignored)
u8  protocol     accepted and ignored by plain profile (RX reports 0)
address to
address from
u16 datagram_len
u8  datagram[datagram_len]
```

Response: `u16 corr_seq`, `u8 result` (0 Accepted, 1 TooLarge, 2 QueueFull,
3 NoIdentity). Checks occur in order: identity set, datagram length
1..512, queue/address table room. A refused send queues nothing and
raises no `TRANSMITTED`/`DROPPED` outcome; a `QueueFull` refusal may
raise `CONGESTION(writable=0)` as described in section 8, while
`TooLarge`, `NoIdentity` and unknown-address refusals raise no event.
The modem swallows malformed `SEND` payloads after the transport ACK
rather than returning a response.

The datagram is an opaque whole AX.25 frame without FCS (the mule adds
AX.25 FCS/HDLC; PSK images add IL2P+CRC framing). `flags` bit 0 selects
the expedited queue ahead of ordinary datagrams; `report_wanted` is
accepted and ignored because `ReplyWait`/`PathReport` are false.
`protocol` is accepted and ignored by the plain profile (it is not stored
or carried into TX state or events; received events always report
protocol 0). `from` is parsed and validated as a non-empty non-`Everyone`
address, then unused by the plain profile.

### 0x24 CANCEL_TAG (request), 0x25 CANCEL_RESPONSE

Request: `u32 tag` (exact length 4). Response: `u16 corr_seq`, `u16 count`
(number of queued datagrams removed). Removes queued datagrams matching
the tag in FIFO order and queues `DROPPED(Cancelled)` for each; an
already-keyed burst is unaffected.

### 0x26 CANCEL_ADDRESS (request), 0x25 CANCEL_RESPONSE

Request: one address encoding (exact length). Response as above. Matches
a stored destination by key, or `Everyone`; unknown address returns 0.
Cannot cancel a keyed burst.

### 0x28 SNAPSHOT (request), 0x29 SNAPSHOT_RESPONSE

Request: empty payload (non-empty is ignored). Response: `u16 corr_seq`,
`u8 count`, then `count` link state entries in first-sent order.

### 0x2a CLOSE (request)

Empty payload. Reliable transport ACK, then drop queued datagrams with
`DROPPED(LinkClosed)`, allow an active burst to finish and emit
`TRANSMITTED`, then queue `CLOSED`; after `CLOSED` is acknowledged the
session deactivates. New reliable requests other than `CLOSE` are not
acknowledged while closing; a duplicate or fresh `CLOSE` is accepted
harmlessly. A new `HELLO` starts a session.

### 0x2b ENTER_BOOTLOADER (request)

Empty payload. On acceptance the modem sends the transport ACK, drains
the UART TX ring and shift register while clearing the watchdog, then
calls the stock NinoTNC bootloader at PC `0x029400`. No native frames are
processed afterwards. The host waits briefly for the bootloader's raw
`K`, or probes `V` if `K` is missed (the current flasher does this), then
uses the stock bootloader ASCII/Intel HEX protocol.

### 0x2c SET_CONFIG (request), 0x2d CONFIG_RESPONSE

Request payload:

```
u16 item_count
repeat item_count:
  u16 key
  u16 len
  u8  value[len]
```

Settable keys are `0x0300` (`tx_keyup_ms`, all images), `0x0301`
(`tx_preamble_ms`, PSK images only) and `0x0302` (`tx_tail_ms`, all
images). Known keys require `len = 2` and an unsigned value 0..2550.
Unknown keys and `0x0301` on the mule return Unsupported. A request is
atomic: all items are validated before any is applied; malformed item
length, truncated payload, trailing bytes or out-of-range value returns
Invalid; otherwise Accepted. Duplicate keys use the last value.
Response: `u16 corr_seq`, `u8 result` (0 Accepted, 1 Invalid,
2 Unsupported). Values persist across sessions until reboot, apply from
the next burst, and are visible in metadata `0x0300..0x0303`. For the
preamble setting the effective bit count is
`bits = floor(tx_preamble_ms * bit_rate / 1000)`, clamped to at least 32
and incremented if odd; it is reported read-only at `0x0303`. `SEND`
carries no timing fields. `SET_CONFIG` accepts the full 0..2550 ms
range, but the packed TX bit buffer is fixed at 768 bytes (6144 bits).
A `SEND` accepted under a large preamble can later fail packing at
kickoff and be dropped with `DROPPED(NoLongerFits)`: for a full 512-byte
frame (579 IL2P wire bytes plus 24 sync bits), the first failing
preamble settings are 414 ms in mode 5 and 2482 ms in mode 9.

### Link state entry encoding (LINK_STATE and SNAPSHOT)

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

Plain profile: `located=1, has_format=1, has_rate=1,
has_recommended_rate=0, gone=0, has_reply_waits=0, has_path_state=0,
knowledge=3 (Configured), age_ms=0, datagram_room=burst_room`.

## 8. Events

All are reliable modem-to-host messages with their own sequence number.

### 0x80 TRANSMITTED

```
u32 tag
address to
u32 burst
u16 format (0xffff = none)
u32 rate_bps (0 = none)
u64 time_ticks     (modem clock at the last audio sample)
u64 airtime_ticks  (audio start to end; excludes key-up lead and PTT tail)
```

Reply-wait fields are absent because `ReplyWait` is false. Formats/rates
are 6/1200 for the mule, 5/3600 for mode 5 and 9/600 for mode 9.
`time_ticks` is the end-of-audio tick; `airtime_ticks` counts audio
samples at the 57604 Hz tick rate. The PTT tail is still held when this
event is raised.

### 0x81 DROPPED

`u32 tag`, `u8 reason` (0 Cancelled, 1 Expired, 2 NoLongerFits,
3 LinkClosed). The current firmware emits 0 for cancel, 2 when HDLC/IL2P
or preamble bit packing fails at kickoff, and 3 for CLOSE; reason 1 is
defined but not currently emitted (no expiry timeout is implemented).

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

Plain profile: `flags=0`, `protocol=0`, `addressing=3` (Unknown), no
from/for/quality fields. Datagram is the whole AX.25 frame without FCS
(1..512 bytes).

### 0x83 LINK_STATE

One link state entry as above. Raised once when a non-`Everyone`
destination is first accepted into the address table.

### 0x84 CHANNEL_BUSY

`u8 busy` (0 or 1). Emitted when the modem's channel-busy state changes:
own keyed transmission or receiver DCD. The transmitter itself is keyed
for `tx_keyup_ms`, the audio burst and `tx_tail_ms`. `CHANNEL_BUSY`
remains true for the longer of that PTT tail and a fixed 100 ms own-busy
tail after `TRANSMITTED`, so with a short PTT tail it clears about 100 ms
after the event while the transmitter has already unkeyed.

### 0x85 CONGESTION

`address`, `u8 writable` (0/1). Accepting the fourth queued datagram
raises `writable=0` for its destination; a send refused while the queue
is full also marks the destination if it is already in the address table
(or `Everyone`). When a queue slot frees, `writable=1` is raised for each
marked destination. Other refused sends (`TooLarge`, `NoIdentity`,
unknown new address when the table is full) raise no congestion event.

### 0x86 OCCUPANCY

```
u64 time_ticks
for LastMinute and LastTenMinutes:
  u32 busy_ppm, own_ppm, others_read_ppm, unreadable_ppm (0..1000000)
```

Queued every 10 s while a session is open. `own` counts keyed TX and own
tail; `unreadable` counts RX DCD (mule) or DCD/in-band energy (PSK);
`others_read` is 0 because no decoded-burst sharing is implemented.

### 0x87 CLOSED

Empty payload. Raised once after all queued datagrams have been dropped
with `LinkClosed` and any active burst has emitted `TRANSMITTED`;
nothing follows it in the session.

## 9. Plain-profile behaviour by image

Common capability mask `0x0000670e`: ExactTransmitted, Cancel,
ChannelBusy, Congestion, Occupancy, ExpeditedFirstSlot, Closed/Lifetime
(wire bit 13), Metadata (wire bit 14) are true. Adaptive, ReplyWait,
PathReport, BurstNotDecoded, SenderAddress, Quality and ReceivingBracket
are false.

Queue: four queued datagram slots shared by all destinations plus the
burst on air, bounded by count rather than estimated airtime. Within a
stable session, accepted datagrams end in exactly one `TRANSMITTED` or
`DROPPED`. Exception in this prototype: a new `HELLO`, lease expiry or
session reset drops queued datagrams and aborts an active burst without
events (see section 12); this differs from the contract's one-outcome
and LinkClosed rules and is an open prototype issue. `CANCEL` emits
`DROPPED(Cancelled)` in queue order. Expedited datagrams precede ordinary
ones. Up to eight non-`Everyone` destinations are remembered in
first-sent order; further new addresses are refused `QueueFull`.
`SNAPSHOT` returns those address entries in first-sent order.

A burst already keyed when `CANCEL`, `CLOSE` or a new `HELLO` arrives:
`CANCEL` does not affect it, `CLOSE` lets it finish and emits
`TRANSMITTED` before `CLOSED`, and a new `HELLO` aborts it without an
event. `TRANSMITTED` is raised at the last audio sample before the PTT
tail ends.

Mule v0.2.0: 1200 baud Bell 202 AFSK AX.25; format 6, rate 1200,
metadata 19 items; key-up default 300 ms, preamble setting Unsupported,
tail default 20 ms; DCD from smoothed tone energy; RX validates AX.25
FCS.

Mode 5 v0.3.0: 3600 bit/s QPSK, 1800 baud, 1650 Hz carrier; format 5,
rate 3600, metadata 22 items; key-up default 0 ms, preamble default
50 ms (180 effective bits), tail default 20 ms; RX uses the fixed-point
QPSK demodulator and IL2P+CRC; `0x0200` reports tracked carrier offset.

Mode 9 v0.3.0: 600 bit/s QPSK, 300 baud, 1500 Hz carrier; format 9,
rate 600, metadata 22 items; key-up default 0 ms, preamble default 50 ms
(32 effective bits), tail default 20 ms; RX uses the fixed-point QPSK
demodulator and IL2P+CRC; `0x0200` reports tracked carrier offset.

## 10. Timing configuration semantics

Three timings are independent:

1. `tx_keyup_ms`: silent keyed PTT lead before any audio symbol. Applies
   to all images.
2. Preamble/acquisition: for NinoTNC PSK modes, `tx_preamble_ms`
   produces all-zero preamble bits using the formula in section 7 and
   `docs/mode-5-9.md`. For a future adaptive OFDM-FM format the preamble
   and sync structure belong to the format itself; do not apply the PSK
   formula. Report actual format acquisition duration through metadata or
   link state; use key-up/tail for radio guard time. See
   `docs/design.md` for the OFDM-FM timing mapping.
3. `tx_tail_ms`: PTT hold after the last audio sample for radios with
   digital audio chains or slow unkey. Applies to all images and shows up
   in `CHANNEL_BUSY`/occupancy, not in audio airtime.

The host does not send PTT timing in `SEND`. Host retry and reply timers
use `TRANSMITTED` and modem events, not a host-known lead-in value.

## 11. Protocol version and extension rules

- `version` is 1. Both sides currently implement only version 1;
  `HELLO` advertises min/max 1 and the firmware selects 1.
- Unknown message types with a valid CRC: the host parser returns an
  `UnknownMessage` event if reliable; the firmware's reliable handler
  ignores unknown types after transport ACK. Unknown metadata keys are
  omitted; unknown config keys return Unsupported.
- Reserved header flags are 0 and ignored on receive.
- New capability bits must be added without reusing existing bit
  positions; the two highest bits (13, 14) are local extensions beyond
  the C# `ModemCapabilities` fields.
- Metadata keys are grouped by kind: 0x00xx firmware/hardware, 0x01xx
  mode, 0x02xx runtime diagnostics, 0x03xx TX timing configuration.

## 12. Open design questions (prototype not settled)

The current protocol is implemented and hardware-exercised, but these
choices are explicitly provisional:

- Final framing and session design: COBS+CRC16 and stop-and-wait may be
  replaced or revised; maximum frame size and ACK timeout are prototype
  values. Flow control is currently stop-and-wait with event-ring outcome
  reservation and deferred requests; there are no credit fields or credit
  messages.
- Message type allocation and payload layouts, especially `ERROR`
  semantics and whether malformed reliable requests should receive an
  error response instead of a silent drop.
- Configuration persistence: TX timing is volatile across reboot and
  persists across sessions; long-term storage and reset-to-defaults are
  not settled.
- Bootloader escape: retaining the idle `C0 0D 37 C0` bytes is a
  maintenance compromise and may be revisited.
- Payload and protocol-byte boundary: carry `protocol` unchanged through
  TX/RX and keep mode framing out of the host layer; the current plain
  profile discards it and reports 0 (see section 4a and ADR 0006).
- Extension capability bits 13 (`Closed/Lifetime`) and 14 (`Metadata`):
  decide whether they stay local serial-protocol extension bits, move to
  a separate feature/extension word distinct from `ModemCapabilities`, or
  are promoted as optional host-contract interfaces (`IModemLifetime`
  already exists in the contract; metadata could become an optional
  metadata/descriptor interface). They should not be confused with core
  modem capabilities that drive packet delivery.
- Accepted-datagram outcomes on reset: within a stable session accepted
  datagrams end in `TRANSMITTED` or `DROPPED` and `CLOSE` emits
  `DROPPED(LinkClosed)` before `CLOSED`, but new `HELLO` and lease expiry
  drop queued/active work without events. Decide whether resets should
  emit `DROPPED(LinkClosed)`/`CLOSED` or whether this prototype reset
  behaviour is intended; the contract expects every accepted datagram to
  have one outcome.
- Metadata keys, dynamic RX quality (`0x0201` is defined but not emitted)
  and whether extra host configuration belongs in metadata or separate
  requests.
- Adaptive/OFDM-FM extensions, multi-mode images, transmit flow control
  beyond queue limits, and any authentication or multi-host arbitration
  are out of scope for the prototype.
