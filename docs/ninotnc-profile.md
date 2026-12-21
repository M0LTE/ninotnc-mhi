# NinoTNC wire profile (version 2 standard-track draft implementation)

This document records the NinoTNC-specific profile and the exact wire
behaviour implemented by firmware v0.4.0 (mule, C4FSK modes 3 and 1,
PSK modes 5, 8, 9, 10 and 11, GFSK modes 0, 2 and 4 and AFSK modes 7, 12
and 14), the experimental v0.6.1 OFDM-FM adaptive formats 192-198
256GP image, the offline-prepared v0.7.2 512GP Z=16/32/48/64 OFDM-FM image,
and the Python host tools. It is a **device profile implementing the version
2 standard-track draft**, not a published standard. The generic MHI encoding
and session rules are in the modem-host repository
(`docs/wire-format.md`, <https://github.com/packet-net/modem-host/blob/main/docs/wire-format.md>); the standard-track
direction is ADR 0007.

## Device and images

- Board: NinoTNC N9600A4r2, dsPIC33EP256GP502 (or pin-compatible
  dsPIC33EP512GP502, selected at build time with `CHIP=512`, with stock
  NinoTNC v4.44 bootloader at PC `0x054400`), MCP2221A USB-UART at
  57600 8N1 in the current profile. 512GP hardware validation is
  deferred until a 512GP board is available.
- Firmware v0.4.0 mule: 1200 baud Bell 202 AFSK AX.25, format 6, rate
  1200 bit/s.
- Firmware v0.4.0 mode 0: 9600 baud GFSK AX.25 HDLC baseband, format 0,
  rate 9600 bit/s, 20000 Hz occupied-bandwidth limit.
- Firmware v0.4.0 mode 1: 19200 bit/s C4FSK, 9600 baud, baseband,
  format 1, rate 19200 bit/s, 20000 Hz occupied-bandwidth limit.
- Firmware v0.4.0 mode 2: 9600 baud GFSK IL2P+CRC baseband, format 2,
  rate 9600 bit/s, 20000 Hz occupied-bandwidth limit.
- Firmware v0.4.0 mode 3: 9600 bit/s C4FSK, 4800 baud, baseband, format
  3, rate 9600 bit/s, 10000 Hz occupied-bandwidth limit.
- Firmware v0.4.0 mode 4: 4800 baud GFSK IL2P+CRC baseband, format 4,
  rate 4800 bit/s, 10000 Hz occupied-bandwidth limit.
- Firmware v0.4.0 mode 5: 3600 bit/s QPSK, 1800 baud, 1650 Hz carrier,
  format 5, rate 3600 bit/s.
- Firmware v0.4.0 mode 7: 1200 baud Bell 202 AFSK IL2P+CRC, format 7,
  rate 1200 bit/s, 3000 Hz occupied-bandwidth limit.
- Firmware v0.4.0 mode 8: 300 bit/s BPSK, 300 baud, 1500 Hz carrier,
  format 8, rate 300 bit/s, 500 Hz occupied-bandwidth limit.
- Firmware v0.4.0 mode 9: 600 bit/s QPSK, 300 baud, 1500 Hz carrier,
  format 9, rate 600 bit/s, 500 Hz occupied-bandwidth limit.
- Firmware v0.4.0 mode 10: 1200 bit/s BPSK, 1200 baud, 1500 Hz carrier,
  format 10, rate 1200 bit/s, 2400 Hz occupied-bandwidth limit.
- Firmware v0.4.0 mode 11: 2400 bit/s QPSK, 1200 baud, 1500 Hz carrier,
  format 11, rate 2400 bit/s, 2400 Hz occupied-bandwidth limit.
- Firmware v0.4.0 mode 12: 300 baud 1600/1800 Hz AFSK AX.25 HDLC, format
  12, rate 300 bit/s, 500 Hz occupied-bandwidth limit.
- Firmware v0.4.0 mode 14: 300 baud 1600/1800 Hz AFSK IL2P+CRC, format
  14, rate 300 bit/s, 500 Hz occupied-bandwidth limit.
- Firmware v0.6.1 experimental OFDM-FM (256GP): M0LTE.OfdmFm formats
  192-198 (56 carriers, 1500 Hz top, 12 kHz baseband; 192-197 BPSK, 198
  QPSK, per-format Z=16 symbol caps), with first-contact format 192 and bounded
  mode-layer adaptive format selection from training SNR and M0LTE
  reports/preludes. Metadata describes adaptive 192-198, mode number 0
  (not a NinoTNC stock mode), max datagram 31 bytes for a located peer
  (format 195; 23 bytes for an unlocated first-contact For burst and 29
  to Everyone). Report/query headers, data preludes with recommendation
  and capability fields, and identification burst reception are parsed;
  reports, preludes and bounded query retry/backoff drive TX format
  selection, failed or requested bursts trigger internal report bursts,
  and random station-number/id selection, identification item parsing,
  delayed Clash handling and address announcements are implemented.
  `Adaptive` is advertised: `LinkState` reports located/unlocated,
  selected format/raw rate, recommended rate last told, knowledge and
  age, per-format datagram/burst room, Gone and path state (Up,
  BeingQueried, Gone). `TRANSMITTED` reports the actual chosen format and
  raw wire rate (1273 bit/s BPSK, 2545 bit/s QPSK). MHI v2 has no
  PathReport or BurstNotDecoded event message and no measured reply-wait
  figures here, so `ReplyWait`, `PathReport` and `BurstNotDecoded` remain
  clear. The receiver acquires carrier offsets through about +/-125 Hz
  using fractional derotation and a 12-chunk DFT bin search. RV2 sets the
  maximum TX format reported at `0x0109`, and the LED scheme distinguishes
  data, report/identification/announcement and failure traffic.
- Firmware v0.7.2 experimental OFDM-FM (512GP, offline prepared): the
  same adaptive mode layer and formats 192-198 with single-block
  Z=16/32/48/64 lifting (M0LTE.OfdmFm `LinkLdpcTables.SelectLifting`),
  symbol caps 136/120/104/88/80/72/64, up to 186 payload bytes and
  `MAX_DATAGRAM` 175 (171 to a located peer at format 192, 175 to
  Everyone without For, 169 for an unlocated For burst). It adds
  identification tuning capability bit 1 (`0x0002`), Tune item tag 6,
  bounded adaptive drive with receiver advice/trials/bars and sender
  trials/backoff plus a one-pass clip-filter renderer for drive offsets
  1..3, and per-carrier path SNR driving MHI `Quality`. It uses the
  stock v4.44 bootloader fingerprint and answers bootloader version `D`;
  MCU metadata reports `dsPIC33EP512GP502`. The 512GP image is built,
  host-tested and simulator-tested but has not yet been flashed or
  exercised on hardware.
- Mode is fixed at build time; it is not reported in the HELLO handshake.
  It appears in metadata (mode name, rates, format/mode number) and in
  link-state/transmitted values.
- Host protocol version is 2. Contract capabilities are `0x0b0f` for the
  256GP adaptive OFDM image (`Adaptive` and `SenderAddress` set), `0x1b0f` for the 512GP
  adaptive OFDM image (`Adaptive`, `SenderAddress` and `Quality` set) and `0x030e` for
  the other images;
  protocol features are `0x07` (metadata, management/config, profile
  extensions). NinoTNC-specific details and remaining standard gaps are
  listed below.

## Mode payload profiles

The NinoTNC stock-compatible mode layers carry AX.25-shaped payloads,
but this is a property of these profiles, not of the host interface:

- **Protocol 0 (`Ax25Frame`) is stock AX.25-shaped:** for protocol 0 the
  mule treats the opaque datagram as a whole AX.25 frame without FCS,
  appends FCS and sends HDLC/flags/bit stuffing/NRZI over Bell 202 AFSK;
  modes 0 (GFSK AX.25) and 12 (300 AFSK AX.25) do the same with their
  pulse shaping and NRZI (mode 0 also G3RUH scrambles); the C4FSK modes
  (3 and 1), PSK modes (5, 8, 9, 10 and 11), GFSK modes 2 and 4 and AFSK
  modes 7 and 14 wrap it in IL2P+CRC Type 0 with their mode preamble and
  sync (`5D 57 DF 7F` for C4FSK, `0xF15E48` for PSK/GFSK/AFSK). RX
  validates FCS (mule/modes 0/12) or IL2P, accepts Type 0/1, and reports
  the frame/payload with protocol 0.
- **Non-zero protocol profile encapsulation:** for any `protocol != 0`
  the host payload is wrapped on air as `0xFF`, protocol byte, opaque
  datagram and unwrapped by a receiving NinoTNC v0.4.0 profile. The
  leading `0xFF` cannot begin an AX.25 address field (AX.25 address bytes
  are even values 0x40..0xBE), so protocol 0 frames remain byte-for-byte
  stock compatible. Stock peers will not decode non-zero protocol
  wrappers (they have no host protocol byte). OFDM-FM carries the
  protocol byte natively.
- **OFDM-FM formats 192-198 payload profile:** the M0LTE payload codec
  carries the opaque datagram and protocol byte natively (no NinoTNC
  wrapper): the From item carries the sender's contract CRC-32 key,
  protocol byte and run count; a specific host destination is carried as
  a For item in a to-everyone first-contact burst until the peer's
  6-bit station number is learned from a received burst, then as a
  to-one burst with a prelude (recommendation and report-wanted fields)
  and the selected format 192-198. Received addresses are reported
  key-only. Host TX uses the shortest fitting payload symbols at the
  chosen format: on 256GP v0.6.1 at most 31 datagram bytes to a located
  peer at format 195's 24 symbols (30 at format 198, 27 at format 192),
  29 to Everyone without For, and 23 for an unlocated first-contact For
  burst; on 512GP v0.7.2 the Z=16/32/48/64 single-block caps carry 171
  datagram bytes to a located peer at format 192 (159 at format 195),
  175 to Everyone without For, and 169 for an unlocated first-contact
  For burst. The v0.7.2 build emits capability word revision 0 in
  report-wanted preludes, tuning bit 1 in identification bursts, a
  Transmit item (band 6 usable to total drive 9 dB, unknown calibrated
  deviation, all other bands not used) in identification, announcement
  and fitting to-one data bursts, and Tune item tag 6 (one byte: low
  nibble used drive offset 0..3, high nibble advice 0..3 or 4..7 with
  no-trials, or 15 none) when required; received Transmit and Tune items
  are parsed and retained per peer. The receiver keeps per-carrier linear
  SNR for all 56 carriers and reports the effective path SNR (lower of
  aggregate and per-carrier mean) as `RECEIVED` quality in 0.01 dB units
  (`Quality` capability set), using the same path SNR for adaptation and
  drive trials. Adaptive drive advice begins at offset 0, rises one
  decibel after two paired trial gains of at least 0.5 dB, bars an
  offset for 10 minutes doubling to 24 hours after two misses, and
  lowers one decibel on an opening-healthy failure within five bursts
  of a rise; the sender tries no-data trials after a format holds ten
  bursts (pace one in four early, one in twenty later; eight-symbol
  trial cap), bars a drive after sixteen unraised trials and backs off
  Tune offers after three unanswered items (60 s doubling to one hour).
  Offsets 1..3 use a bounded one-pass per-symbol clip-filter and fixed
  conservative peak scale; offset 0 is unchanged. The payload LDPC
  decoder is capped at eight iterations and issued check-row slices from
  the main loop so a noisy block cannot block the 12 kHz ring. 0 ms
  key-up / 20 ms tail apply. The receiver accepts bounded
  formats 192-198 data bursts within their symbol caps (Z=16 only on
  256GP, Z=16/32/48/64 on 512GP), measures training
  SNR, updates a small learned peer table, sends internal report bursts
  for failures, report requests and unanswered-query retry/backoff,
  answers For items for its own host address keys with announcements,
  identifies with its callsign/capability/station-id items and handles
  Clash items, and chooses formats from reports/preludes within the RV2
  ceiling. `Adaptive` is set and `LinkState` updates describe real
  per-address format/rate/room, recommended rate, knowledge, age, Gone
  and path state; MHI v2 path-report or burst-not-decoded events are not
  defined and are not advertised. The receiver's cyclic-prefix fractional
  estimate and 12-chunk DFT fallback decode offsets through about
  +/-125 Hz (both targets stay single-block; 256GP limits bursts to the
  per-format Z=16 caps and 512GP to the Z=16/32/48/64 single-block caps).
- **Mule timing:** 300 ms silent key-up lead, 20 ms tail; preamble
  setting Unsupported (fixed 16 HDLC opening flags and 2 tail flags).
  Metadata: 19 items.
- **C4FSK timings (modes 3 and 1):** 0 ms key-up, 50 ms preamble,
  20 ms tail; metadata 21 items including preamble settings but no RX
  frequency offset. Firmware builds IL2P with a 514-byte frame limit to
  fit the 2-byte wrapper around a 512-byte non-zero-protocol datagram;
  stock protocol 0 frames remain up to 512 bytes. Default 50 ms preamble
  bits: mode 3 480 (60 bytes of 0x77), mode 1 960 (120 bytes of 0x77).
- **PSK timings (modes 5, 8, 9, 10, 11):** 0 ms key-up, 50 ms preamble,
  20 ms tail; metadata 22 items including RX offset and preamble
  settings. Firmware builds IL2P with a 514-byte frame limit to fit the
  2-byte wrapper around a 512-byte non-zero-protocol datagram; stock
  protocol 0 frames remain up to 512 bytes. Default 50 ms preamble bits:
  mode 5 180, mode 8 24, mode 9 32, mode 10 60, mode 11 120.
- **GFSK timings (modes 0, 2, 4):** 0 ms key-up, 50 ms preamble, 20 ms
  tail; metadata 21 items (no RX offset). Frame limit 514 bytes as for
  the other wrapped modes. Default 50 ms preamble: mode 0 60 opening HDLC
  flags (480 bits), mode 2 480 alternating IL2P preamble bits, mode 4
  240 bits.
- **AFSK new timings (modes 7, 12, 14):** 0 ms key-up, 50 ms preamble,
  20 ms tail; metadata 21 items (no RX offset). Frame limit 514 bytes.
  Default 50 ms preamble: mode 7 60 alternating IL2P preamble bits, mode
  12 8 training zero bits plus two opening flags (metadata reports 24
  leading bits), mode 14 16 alternating IL2P preamble bits.

## NinoTNC metadata keys

The NinoTNC profile uses keys 0x0001..0x0303 in the v2 generic
metadata request/response (section 9 of the MHI wire protocol, <https://github.com/packet-net/modem-host/blob/main/docs/wire-format.md>):

| Key | Type | Images | Meaning |
|---|---|---|---|
| 0x0001 | string | all | firmware name (`N9600A native modem`) |
| 0x0002 | string | all | firmware version (`0.4.0`; `0.6.1` 256GP OFDM; `0.7.2` 512GP OFDM) |
| 0x0003 | string | all | hardware board (`N9600A4r2`) |
| 0x0004 | string | all | MCU name (`dsPIC33EP256GP502` or `dsPIC33EP512GP502`) |
| 0x0005 | u32 | all | Fcy in Hz (66360000) |
| 0x0100 | string | all | mode name |
| 0x0101 | string | all | modulation |
| 0x0102 | string | all | framing (`AX.25 HDLC` or `IL2P+CRC`) |
| 0x0103 | u32 | all | bit rate, bit/s |
| 0x0104 | u32 | all | symbol rate, baud |
| 0x0105 | u32 | all | carrier centre, Hz (0 for mule/baseband; 1700 for modes 7/12/14; 1500/1650 for PSK) |
| 0x0106 | u32 | all | occupied bandwidth limit, Hz (0 mule, 3000 modes 5/7, 500 modes 8/9/12/14, 2400 modes 10/11, 10000 modes 3/4, 20000 modes 0/1/2, 1500 OFDM) |
| 0x0107 | u16 | all | maximum datagram bytes (512; 31 for 256GP OFDM v0.6.1; 175 for 512GP OFDM v0.7.2) |
| 0x0108 | u16 | all | NinoTNC mode number (6 mule; 0, 1, 2, 3, 4, 5, 7, 8, 9, 10, 11, 12 or 14 single-mode; 0 for OFDM) |
| 0x0109 | u16 | OFDM only | maximum TX format selected by RV2 (192..198) |
| 0x0200 | i32 | PSK only | last tracked RX carrier offset, 0.01 Hz units (omitted on C4FSK) |
| 0x0201 | i32 | none yet | RX quality, 0.01 dB units (defined, not emitted) |
| 0x0202 | u8 | all | DIP switch nibble as wired |
| 0x0203 | u8 | all | PTT state 0/1 |
| 0x0204 | u64 | all | modem clock ticks (Timer3 uptime) |
| 0x0300 | u16 | all | `tx_keyup_ms` |
| 0x0301 | u16 | PSK/C4FSK/AFSK/GFSK | `tx_preamble_ms` |
| 0x0302 | u16 | all | `tx_tail_ms` |
| 0x0303 | u16 | PSK/C4FSK/AFSK/GFSK | effective `tx_preamble_bits` (read-only) |

The mule emits 19 items (0x0301 and 0x0303 are omitted along with
0x0200/0x0201); the OFDM image emits 20 items adding 0x0109; C4FSK images (1, 3) and AFSK/GFSK modes
(0, 2, 4, 7, 12, 14) emit 21 items (0x0200 and 0x0201 omitted); PSK
images (5, 8, 9, 10, 11) emit 22. Dynamic values are
sampled when `META_GET` is answered. `0x0200` reflects the last
tracker/seed value and can be nonzero on idle noise before any burst. Metadata is negotiated
by protocol feature bit 0; the Python host refuses `meta_get` if it was
not negotiated.

## NinoTNC TX timing configuration

The v2 `SET_CONFIG` request (section 10 of the MHI wire protocol, <https://github.com/packet-net/modem-host/blob/main/docs/wire-format.md>)
accepts the following profile keys, all 0..2550 ms:

| Key | Meaning | Mule default | Single-mode v0.4.0 default |
|---|---|---|---|
| 0x0300 | silent PTT key-up lead before audio | 300 ms | 0 ms |
| 0x0301 | NinoTNC preamble TXDELAY (mode-specific flags/bits/bytes) | unsupported | 50 ms |
| 0x0302 | PTT tail after audio | 20 ms | 20 ms |

For QPSK PSK modes (5, 9, 11) `bits = floor(tx_preamble_ms * bit_rate /
1000)`, clamped to at least 32 and incremented if odd. For BPSK modes (8,
10) `bits = max(24, floor(tx_preamble_ms * bit_rate / 1000))` with no
parity rounding. For C4FSK modes (3, 1) `bytes = max(symbol_rate / 50 /
4, floor(tx_preamble_ms * bit_rate / 1000 / 8))` and `bits = bytes * 8`.
At 50 ms: mode 5 gives 180 bits, mode 8 24, mode 9 32, mode 10 60, mode
11 120, mode 3 480 (60 bytes), mode 1 960 (120 bytes), mode 7 60, mode
0 and mode 2 480, mode 4 240, mode 12 24 (8 training zeros + two opening flags) and
mode 14 16. Mode 0 and mode 12 AX.25 packing depends on the frame's
bit stuffing; over-long preamble settings are refused and dropped with
`NoLongerFits` at kickoff. Values persist
across sessions until reboot, apply atomically from the next burst and
are readable in metadata 0x0300..0x0303. The preamble uses the shared
768-byte TX stream/bit buffer: a full 512-byte protocol-0 frame first
fails packing at 414 ms preamble in mode 5, 2482 ms mode 9, 1241 ms mode
10, 621 ms mode 11, 155 ms mode 3, 78 ms mode 1, 1241 ms mode 7,
156 ms mode 2 and 311 ms mode 4 (mode 8 and mode 14 fit all configured
preamble values up to 2550 ms); a non-zero protocol adds the 2-byte
wrapper, first failing at 410 ms mode 5, 2455 ms mode 9, 1228 ms mode
10, 614 ms mode 11, 154 ms mode 3, 77 ms mode 1, 1228 ms mode 7,
154 ms mode 2 and 307 ms mode 4. Such a frame is
dropped with `DROPPED(NoLongerFits)` at kickoff even though `SEND` was
accepted earlier. Config is negotiated by protocol feature bit 1;
requests without it are ignored.

For OFDM-FM or other new modes, `tx_keyup_ms` and `tx_tail_ms` remain
common radio settings; format-owned acquisition preamble is not governed
by `tx_preamble_ms` (ADR 0006).

## Bootloader recovery escape and native handoff

This is a NinoTNC profile feature, not a core wire protocol feature.

- While idle outside a native frame, the firmware scans raw non-zero
  bytes for literal `C0 0D 37 C0` and calls the stock bootloader at PC
  `0x029400` on 256GP or `0x054400` on 512GP. Inside a native frame
  (leading zero through terminating zero) the scanner is disabled. Stock `flashtnc.py` and
  `tools/ninotnc_flash.py --legacy` use this path; stock GETALL/R probes
  are ignored harmlessly.
- The reliable `ENTER_BOOTLOADER` request (0x2b, empty payload, negotiated
  protocol feature bit 2) sends its transport ACK, drains the UART TX
  ring/shift register while clearing the watchdog, then calls the stock
  bootloader. No native frames are processed afterwards. Entering the
  bootloader ends the host session; the Python host adapter treats it like
  disconnect and synthesises `DROPPED(LinkClosed)` for outstanding accepted
  datagrams plus `CLOSED` before returning the bootloader prompt bytes.
- Native flashing waits for the bootloader prompt `K`. If it is missed,
  the flasher probes `V` and continues on a valid version reply. The
  Python `--legacy` path requires `K` before asking for the version.
- `board_enter_stock_bootloader()` disables GIE, Timer3/ADC/UART interrupts, drops PTT
  and LEDs, returns PWM to mid-scale and enters the target bootloader with
  `w0 = 0x2000`. Details are in `docs/bootloader.md`.

## Python session lifetime

Call `HostSession.pump()` regularly while idle. It services retries and
heartbeats synchronously, including while a request is awaiting an ACK.
After a full negotiated lease without a host write or without a reply or
reliable frame from the modem, the next pump or request closes the local
session and raises `TransportError`. Successful writes alone cannot keep
a silent modem session alive. Start another handshake before sending more work.
A transport error or EOF also closes the session.

A transport ACK confirms a request reached the modem. Acceptance comes
from `SEND_RESPONSE`, correlated by request sequence. A caller timeout
leaves the result uncertain. Keep pumping for a late response before
deciding whether to resend. Tags can repeat (including the default zero).
Each accepted send needs one outcome, so use distinct tags if individual
datagrams need to be identified. At session end the adapter emits one
`DROPPED(LinkClosed)` for each remaining accepted send, then one `CLOSED`.

## Remaining gaps from the standard-track target

v2 implements the core direction of ADR 0007 (contract-only capability
bits, separate protocol feature negotiation, payload/protocol-byte
carriage, host-adapter lifetime reconciliation). Remaining gaps:

- **Device quirks in the serial stream:** the idle bootloader byte
  escape, NinoTNC mode numbers/keys/timing defaults and the non-zero
  protocol wrapper are profile-specific and not part of the core
  standard. The wrapper is a compatibility measure for stock AX.25-shaped
  modes; new modes must carry protocol natively.
- **Fixed limits and reliability:** v2 uses 640-byte decoded frames,
  profile-specific datagram limits, a four-slot queue, 4096-byte event ring,
  stop-and-wait ACKs, fixed 400/5000 ms timers and COBS+CRC-16/X.25.
  Final framing/error detection, negotiated size limits, windowed/credit
  flow control and normative `ERROR` responses remain standard-track
  decisions.
- **Reset wire exchange:** modem `HELLO`/lease expiry clears old state as
  a clean reconnect; the Python host adapter synthesises LinkClosed
  outcomes and Closed. A future standard may define an explicit wire
  reset transaction and other host implementations must implement the
  adapter obligation.
- **Management:** TX timing config is volatile across reboot and has no
  auth/permission model; metadata 0x0201 is defined but not emitted.
- **Security:** there is no authentication or authorization for
  configuration or bootloader entry; acceptable for a local serial bench
  prototype, not for a general standard over untrusted transports.
