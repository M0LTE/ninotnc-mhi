# ADR 0003: Target modes 5 and 9, single-mode images

- Date: 2026-12-20
- Status: Accepted; implemented as single-mode images from v0.3.0 onward (current v0.4.0; see
  `docs/mode-5-9.md` and `docs/validation.md`).

## Context

The firmware targets two stock NinoTNC IL2P+CRC modes:

| NinoTNC mode | Switches | Modulation | Rate | Carrier / shaping | Radio path |
|---|---|---|---|---|---|
| 5 | `0101` | QPSK (NinoTNC calls the 3600 mode AQPSK) | 3600 bit/s, 1800 baud | 1650 Hz centre, roll-off about 0.25 | FM voice channel, about 5 kHz deviation |
| 9 | `1001` | QPSK (V.26A family) | 600 bit/s, 300 baud | 1500 Hz centre, 500 Hz-class chunk | SSB, 40 m NVIS |

Both carry AX.25 frames inside IL2P with the trailing CRC (IL2P+CRC).
Multi-mode firmware and simultaneous modes are not requirements: one mode
per image is acceptable. OFDM-FM is not concurrent with these modes.

Mode 9 is driven by two extra constraints from the 40 m NVIS use case:

- **Occupied bandwidth is a 500 Hz chunk, not the whole 2.7 kHz SSB
  passband.** Transmit shaping, PWM/analog cleanliness, spurs and envelope
  must keep the emission inside that chunk. Sound-card loopback can measure
  baseband occupied bandwidth and EVM; real SSB transmitter ALC, splatter
  and spurs still need a radio and a spectrum measurement.
- **Frequency accuracy and tolerance matter.** The stock receiver's
  published PSK tolerance is about +/-13 Hz for 600 QPSK, +/-25 Hz for 300
  BPSK and +/-50 Hz for 1200 BPSK. 40 m SSB tuning error and drift across
  two radios can exceed that. A custom receiver can widen acquisition and
  tracking beyond the stock figure, but a stock peer at the other end is
  still limited by its own receiver. If both ends run our firmware, a more
  tolerant waveform is possible, but it is no longer on-air compatible with
  stock mode 9.

Mode 5 is the FM performance target. It is much more tolerant of tuning,
has ample stock-board DSP headroom, and tests the phase/timing/equalisation
and transmit-cleanliness machinery in a channel where 1800 baud is close to
the practical FM voice-channel limit.

## Decision

- Target **mode 5** (3600 bit/s, FM) and **mode 9** (600 bit/s, 40 m NVIS
  SSB) with IL2P+CRC.
- Build **single-mode images**, with the mode fixed at build time and
  reported through metadata and the plain-modem `LinkState` (the HELLO
  handshake carries no mode field).
- Use the plain-modem profile of the host contract for both, with fixed
  rate/room, exact transmit timing, carrier sense and no adaptive claims.
- Do not couple mode 5/9 delivery to OFDM-FM, KISS or multi-mode support.
- Treat 500 Hz occupied-bandwidth compliance and frequency cleanliness as
  acceptance criteria for mode 9, not optional polish.

## Consequences

- Shared code splits into: transport/contract layer, IL2P+CRC framing,
  symbol/PSK engine, and board audio/PTT glue. Mode 5 and mode 9 share the
  PSK engine structure but have different symbol rates, carriers, roll-off
  and channel handling.
- Each mode image needs its own on-air compatibility tests against
  `pdn-soundmodem` and stock NinoTNC, plus frequency-offset and bandwidth
  tests.
- A future adaptive OFDM build, if pursued, is a separate image and ADR.
