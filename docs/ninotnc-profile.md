# NinoTNC wire profile (experimental v1 implementation)

This document records the NinoTNC-specific profile and the exact wire
behaviour implemented by firmware v0.2.0 (mule) and v0.3.0 (mode 5/9)
and the Python host tools. It is an **experimental device profile**, not
part of the core standard-track protocol. The generic encoding and
session rules are in `docs/host-wire-format.md`; the standard-track
direction is ADR 0007.

## Device and images

- Board: NinoTNC N9600A4r2, dsPIC33EP256GP502, MCP2221A USB-UART at
  57600 8N1 in the current profile.
- Firmware v0.2.0 mule: 1200 baud Bell 202 AFSK AX.25, format 6, rate
  1200 bit/s.
- Firmware v0.3.0 mode 5: 3600 bit/s QPSK, 1800 baud, 1650 Hz carrier,
  format 5, rate 3600 bit/s.
- Firmware v0.3.0 mode 9: 600 bit/s QPSK, 300 baud, 1500 Hz carrier,
  format 9, rate 600 bit/s.
- Mode is fixed at build time; it is not reported in the HELLO handshake.
  It appears in metadata (mode name, rates, format/mode number) and in
  Configured link-state/transmitted values.
- Host protocol version is 1. The v1 wire format predates the
  standard-track split in ADR 0007; its quirks are listed under
  "Divergences from the standard-track target" below.

## Mode payload profiles

The NinoTNC stock-compatible mode layers carry AX.25-shaped payloads,
but this is a property of these profiles, not of the host interface:

- **Mule (format 6):** a host datagram is a whole AX.25 frame without
  FCS. The mule appends the 2-byte FCS and sends it in HDLC with flags,
  bit stuffing and NRZI over Bell 202 AFSK. The receiver validates FCS
  and reports the frame without FCS. Timing defaults: 300 ms silent
  key-up lead, 20 ms tail; preamble setting is Unsupported (fixed 16
  HDLC opening flags and 2 tail flags). Metadata: 19 items.
- **Mode 5 and mode 9 (formats 5 and 9):** a host datagram is a whole
  AX.25 frame without FCS; the mode wraps it in IL2P+CRC Type 0 framing
  with all-zero preamble symbols and the QPSK waveform described in
  `docs/mode-5-9.md`. RX accepts IL2P Type 0 and Type 1 and reports the
  reconstructed AX.25 frame without FCS. Timing defaults: 0 ms key-up,
  50 ms preamble, 20 ms tail. Metadata: 22 items including RX offset
  and preamble settings.

## NinoTNC metadata keys

The NinoTNC profile uses keys 0x0001..0x0303 in the v1 generic
metadata request/response (section 9 of `docs/host-wire-format.md`):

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
| 0x0106 | u32 | all | occupied bandwidth limit, Hz (0 for mule, 3000 mode 5, 500 mode 9) |
| 0x0107 | u16 | all | maximum datagram bytes (512) |
| 0x0108 | u16 | all | NinoTNC mode number (6 mule, 5 or 9 PSK) |
| 0x0200 | i32 | PSK only | last tracked RX carrier offset, 0.01 Hz units |
| 0x0201 | i32 | none yet | RX quality, 0.01 dB units (defined, not emitted) |
| 0x0202 | u8 | all | DIP switch nibble as wired |
| 0x0203 | u8 | all | PTT state 0/1 |
| 0x0204 | u64 | all | modem clock ticks (Timer3 uptime) |
| 0x0300 | u16 | all | `tx_keyup_ms` |
| 0x0301 | u16 | PSK only | `tx_preamble_ms` |
| 0x0302 | u16 | all | `tx_tail_ms` |
| 0x0303 | u16 | PSK only | effective `tx_preamble_bits` (read-only) |

The mule emits 19 items (0x0301 and 0x0303 are omitted along with
0x0200/0x0201); mode 5/9 images emit 22. Dynamic values are sampled when
`META_GET` is answered. `0x0200` reflects the last tracker/seed value
and can be nonzero on idle noise before any burst.

## NinoTNC TX timing configuration

The v1 `SET_CONFIG` request (section 10 of `docs/host-wire-format.md`)
accepts the following profile keys, all 0..2550 ms:

| Key | Meaning | Mule default | Mode 5/9 default |
|---|---|---|---|
| 0x0300 | silent PTT key-up lead before audio | 300 ms | 0 ms |
| 0x0301 | NinoTNC PSK all-zero preamble TXDELAY | unsupported | 50 ms |
| 0x0302 | PTT tail after audio | 20 ms | 20 ms |

For PSK modes `tx_preamble_bits = max(32, floor(tx_preamble_ms * bit_rate / 1000))`
rounded up to even; mode 5 50 ms gives 180 bits, mode 9 50 ms gives 32
bits. Values persist across sessions until reboot, apply atomically from
the next burst and are readable in metadata 0x0300..0x0303. The PSK
preamble uses the shared 768-byte (6144-bit) TX bit buffer: a full
512-byte frame (579 IL2P wire bytes plus 24 sync bits) first fails
packing at 414 ms preamble in mode 5 and 2482 ms in mode 9, and is then
dropped with `DROPPED(NoLongerFits)` at kickoff even though `SEND` was
accepted earlier.

For OFDM-FM or other new modes, `tx_keyup_ms` and `tx_tail_ms` remain
common radio settings; format-owned acquisition preamble is not governed
by `tx_preamble_ms` (ADR 0006).

## Bootloader recovery escape and native handoff

This is a NinoTNC profile feature, not a core wire protocol feature.

- While idle outside a native frame, the firmware scans raw non-zero
  bytes for literal `C0 0D 37 C0` and calls the stock bootloader at PC
  `0x029400`. Inside a native frame (leading zero through terminating
  zero) the scanner is disabled. Stock `flashtnc.py` and
  `tools/ninotnc_flash.py --legacy` use this path; stock GETALL/R probes
  are ignored harmlessly.
- The reliable `ENTER_BOOTLOADER` request (0x2b, empty payload) sends
  its transport ACK, drains the UART TX ring/shift register while
  clearing the watchdog, then calls the stock bootloader. No native
  frames are processed afterwards.
- The flasher waits for the bootloader raw `K`; if it is missed, it
  probes `V` and continues if the bootloader returns its version letter.
- `board_enter_stock_bootloader()` disables GIE, Timer3/ADC/UART interrupts, drops PTT
  and LEDs, returns PWM to mid-scale and enters at PC `0x029400` with
  `w0 = 0x2000`. Details are in `docs/bootloader.md`.

## Divergences from the standard-track target

The current NinoTNC v1 implementation predates ADR 0007 and is not yet
a compliant core standard implementation. Known gaps:

- **Protocol byte:** `SEND` accepts `protocol` and discards it;
  `RECEIVED` always reports protocol 0. The standard requires opaque
  payloads and protocol byte carried unchanged end to end. Legacy
  AX.25-shaped mode profiles are not a justification for retaining this
  in the core.
- **Lifetime/outcome semantics:** a new `HELLO` or lease expiry drops
  queued datagrams and aborts an active burst without `Dropped(LinkClosed)`
  or `Closed`; within a stable session the one-outcome rule holds. The
  standard makes lifetime mandatory and requires explicit reconciliation
  on host reset/transport loss.
- **Extension bits:** v1 uses capability bits 13 (`Closed/Lifetime`)
  and 14 (`Metadata`) beyond `ModemCapabilities`. The standard makes
  lifetime core, metadata an optional separate extension/interface and
  uses separate feature/extension negotiation.
- **Device quirks in the serial stream:** the idle bootloader byte
  escape and NinoTNC mode numbers/keys are profile-specific and must
  not be part of the core standard.
- **Fixed limits and reliability:** v1 uses 640-byte decoded frames,
  512-byte datagrams, a four-slot queue, stop-and-wait ACKs and
  CRC-16/X.25. The standard-track process will decide final framing,
  error detection, negotiated size limits, windowed/credit flow control
  and normative `ERROR` responses.
- **Management:** TX timing config is volatile across reboot and has no
  auth/permission model; metadata 0x0201 is defined but not emitted.
- **Security:** there is no authentication or authorization for
  configuration or bootloader entry; acceptable for a local serial
  bench prototype, not for a general standard over untrusted transports.
