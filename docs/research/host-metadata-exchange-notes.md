# Research note: metadata exchange in the native host interface

Date: 2026-12-20. Status: discussion input for the wire-format draft; no
decision yet.

## Question

Should the KISS-free host interface carry a metadata exchange in addition
to the contract's operations, events and capability statement?

## Recommendation

Yes, but keep it a separate, optional layer with three distinct jobs:

1. **Core handshake (mandatory).** Protocol version, selected version,
   capability bits, maximum message size, sequence/window parameters, clock
   units and rate, and the identity of the service. This is the only part
   the host needs in order to speak the protocol safely.
2. **Static device and modem descriptor (optional, read-only).** What the
   modem is and what waveband/waveform it is running. Suitable for display,
   logging, commissioning and test selection. Unknown keys are ignored.
3. **Runtime diagnostics (optional, queryable).** Values that change while
   running, such as measured frequency offset, EVM/SNR or switch state.
   These are informational and must not alter the delivery guarantees of
   the contract.

The contract's guarantees must continue to rest on the capability flags and
on the typed events. A host must not have to parse arbitrary metadata to
know whether `ExactTransmitted`, `Cancel`, `Adaptive` or `PathReport` are
real. Metadata enriches the host; it does not become a second capability
negotiation.

## Why not fold everything into one handshake blob

- The required handshake should stay small and fixed so every host and
  every MCU can implement it identically.
- Hardware descriptions, mode descriptions and diagnostics will grow over
  time and differ between images (mode 5, mode 9, later adaptive work).
- Typed key/value extensions let a host display what it understands and
  ignore the rest without breaking forward compatibility.
- Static strings belong in flash on the MCU and can be streamed at connect
  or read on demand. They do not belong in RAM state.

## Concrete shape

- A small fixed header for every message plus typed extensions where useful.
- Metadata items as a key ID, type/length and value. Keys are namespaced or
  assigned centrally; unknown keys are skipped.
- A `MetaGet` request with optional key selection and a `MetaList` response
  with a bounded total size. Static keys can be returned from the same
  table at every connection; dynamic keys are sampled at request time.
- Optional `MetaChanged` subscription only if a host really needs push
  updates. A pull model is simpler and sufficient for display and tuning.
- Values are little-endian binary, with ASCII/UTF-8 only for names and
  call-sign text. No JSON.
- Metadata is informational unless a specific key is explicitly defined as
  part of a feature. No host-visible settings should sneak in through the
  metadata channel; configuration remains a separate management concern.

## Suggested keys for the NinoTNC single-mode images

Core handshake fields (not repeated as metadata):

- `protocol.version` (offered/selected)
- capability flags, `transport.max_frame`, `transport.window`
- `clock.rate_hz` or units of `NowSeconds`

Static descriptor:

| Key | Example | Notes |
|---|---|---|
| `fw.name` | `N9600A custom modem` | ASCII |
| `fw.version` | `0.2.0` | build version |
| `fw.build` | git describe or counter | optional |
| `hw.board` | `N9600A4r2` | board revision |
| `hw.mcu` | `dsPIC33EP256GP502` | 256GP vs 512GP |
| `hw.fcy_hz` | `66360000` | MCU instruction clock |
| `mode.number` | `5` or `9` | NinoTNC mode number |
| `mode.name` | `3600 QPSK FM` / `600 QPSK SSB` | display text |
| `mode.modulation` | `QPSK` | waveform family |
| `mode.bit_rate` | `3600` / `600` | bit/s |
| `mode.symbol_rate` | `1800` / `300` | baud |
| `mode.carrier_hz` | `1650` / `1500` | audio centre |
| `mode.rolloff` | `0.25` / `0.35` | RRC roll-off if fixed |
| `mode.occupied_bw_hz` | `500` | mode 9 constraint; mode 5 FM channel |
| `mode.framing` | `IL2P+CRC` | on-air framing |
| `mode.max_datagram` | configured value | largest whole datagram one burst takes |

Optional runtime diagnostics (query, not guaranteed):

| Key | Example | Notes |
|---|---|---|
| `rx.freq_offset_hz` | `-7` | measured carrier error while receiving |
| `rx.quality_db` | `12.4` | EVM/SNR-like measurement, same source as `QualityDb` if enabled |
| `rx.snr_db` | `9.8` | if the modem computes a meaningful figure |
| `hw.switches` | `0x0F` | DIP switches if still used |
| `tx.ptt` | `0` or `1` | current PTT state |
| `uptime_ms` | `123456` | diagnostic |

The exact numeric encodings (fixed-point scale, signed units) must be
specified per key in the wire-format document. Do not send floating-point
values as host machine floats on the wire.

## Contract mapping

- `ModemCapabilities` stays the authority for behaviour the host branches
  on.
- `LinkState`, `Transmitted`, `Received`, `PathReport`, `BurstNotDecoded`,
  `ChannelBusy` and `Congestion` stay typed contract events. Metadata must
  not replace them.
- Mode/format details in metadata describe how to display or test the
  modem, not a way for the host to choose a format, which the contract
  deliberately excludes.

## Open questions

1. Should static descriptor keys be fixed fields in a `HelloAck` or a TLV
   table? Recommendation: minimal fixed handshake, optional TLV query.
2. Do we need push `MetaChanged` events for frequency offset or PTT, or is
   polling/event piggybacking enough?
3. Which `Quality` measurement is worth exposing in mode 5 and mode 9, and
   under what scale?
4. Does any host need to send its own metadata (application name, version)
   for logging? Optional and non-normative if added.
5. How big can a `MetaList` response be? Bound it to a fixed maximum well
   under the transport frame limit so a slow 57600 link is not flooded at
   connect.
