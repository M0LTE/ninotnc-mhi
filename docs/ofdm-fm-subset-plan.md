# Reduced OFDM-FM subset: implementation plan

Status: proposed research plan, companion to ADR 0006 and ADR 0004. No
OFDM code is part of the delivered v0.4.0 images. This is a
single-mode spike, separate from the mule and NinoTNC modes 5/9.

## Goal

Prove a narrow, M0LTE.OfdmFm-compatible OFDM-FM subset on the stock
N9600A4r2 (dsPIC33EP256GP502: 66.36 MIPS, 32 KB RAM, no FPU, 8.16 kHz
4th-order Bessel TX filter, 8-bit PWM, 12-bit ADC, no RX anti-alias
filter), while keeping the host mode interface payload-agnostic and not
coupled to AX.25.

The first target is a fixed, non-adaptive format:

- lower audio bands only (roughly 1 to 3 kHz);
- BPSK, QPSK or at most low-order QAM;
- short bursts and small LDPC blocks, sequential decode, one timing and
  frequency hypothesis;
- `Adaptive = false`, Configured `LinkState`, honest format/rate/room
  metadata and a new format ID.

Higher bands, high-order QAM, long bursts, timing diversity, multi-pass
tracking, the large receive ring and adaptive neighbour state are out of
scope until the gates below pass.

## Host mode interface requirements

The host-facing interface is the Packet.ModemHost model, not AX.25:

- Datagrams are opaque byte strings. The OFDM mode must not require or
  produce AX.25 frames, callsigns, SSIDs, PID bytes, HDLC flags or
  AX.25 FCS.
- The protocol byte (`LinkProtocol`) is carried unchanged from host to
  mode and from received burst to host; the modem does not filter or
  interpret it. Version 2 of the host protocol implements this carriage;
  the stock-compatible mule/mode 5/9 profiles wrap non-zero protocols in a
  2-byte profile header because their air formats are AX.25-shaped. An
  OFDM-FM mode should carry protocol natively inside its own framing
  instead of using that wrapper.
- Link addresses remain opaque 1..32 byte values with the contract CRC-32
  key fallback. OFDM station/adaptation identifiers belong inside the
  OFDM mode layer or metadata, not in an AX.25 parser.
- HOST framing, reliability, queue, events, metadata and TX timing config
  stay independent of the burst codec. Format framing, prefix, preamble,
  training, LDPC, interleaver and CRC are owned by the OFDM mode.
- `tx_keyup_ms` and `tx_tail_ms` apply as common radio settings. The OFDM
  format owns its acquisition preamble/header; do not apply the NinoTNC
  PSK `tx_preamble_ms` formula. Report actual format preamble/header
  duration in metadata or link state.
- A fixed-format spike exposes a new format ID and Configured link state.
  It must not advertise `Adaptive`, `ReplyWait`, `PathReport` or other
  adaptive capabilities until they are genuinely implemented.

## Phase 0: scope, oracle and resource budget

1. Read the M0LTE.OfdmFm sources and docs (`StandardFormats.cs`,
   station/adaptation protocol, burst codec, FFT, LDPC, interleaver,
   tracked receiver) and record exact parameters for the candidate subset:
   band, carrier mask, cyclic prefix, symbol length, preamble/openings,
   header, LDPC code/lifting, interleaver, CRC and burst layout.
2. Build a table of candidate formats ranked by occupied bandwidth,
   frequency-offset tolerance, LDPC cost and FFT/bin activity. Select
   one fixed format first, preferably the most robust lower-band short
   burst that M0LTE.OfdmFm can generate and decode.
3. Define the host payload mapping for that format: how an opaque host
   datagram, protocol byte and link address are placed in the OFDM
   payload; define how received datagrams report protocol byte and
   addressing. Confirm no AX.25 dependency.
4. Write a resource budget against 32 KB RAM for:
   - real input buffer (2112 int16 samples = 4.2 KB for a full symbol);
   - 2048-point FFT (8 KB complex int16, or about 4 KB with a real/half
     spectrum scheme);
   - LDPC soft-bit/LLR scratch and decoder tables;
   - host rings/event queue/queue buffers and stack (~8-12 KB currently
     used by the mule/host layer; single-mode OFDM removes AFSK/QPSK
     state but must be measured).
5. Gate: if the selected format cannot be decoded by a host prototype at
   acceptable speed and fit the RAM budget with stack headroom, stop or
   choose a smaller format. Do not start firmware porting on estimates
   alone.

## Phase 1: host fixed-point primitive library and oracle

Implement portable C99, fixed-point, no-allocation primitives shared
between host tests and later firmware:

- complex/real fixed-point FFT and IFFT (2048 points), windowing, carrier
  mapping and cyclic prefix handling;
- OFDM symbol framing/preamble/opening encoding and detection;
- LDPC encoder/decoder for the selected small code(s), with fixed-point
  LLR/channel scaling;
- interleaver, scrambler if used, CRC and header codec.

Validate every primitive against M0LTE.OfdmFm reference vectors and
intermediate values (bit-exact or bounded fixed-point tolerance). Keep
all state caller-provided and bounded; no malloc, no floating point and
no recursion in the firmware path. Host-side float models may be used
only for test comparison.

Gate: unit vectors pass, FFT/LDPC fixed-point error is within the margin
seen with QPSK/IL2P, and measured host decode/encode speed is comfortably
faster than real time.

## Phase 2: host TX waveform and reference interoperability

1. Build `tools/gen_ofdm_wav` (or equivalent) for the chosen fixed format,
   producing 48 kHz 16-bit mono WAVs from an opaque test datagram.
2. Decode the WAV with M0LTE.OfdmFm. Fix framing, payload mapping, CRC
   and coding until frames decode with the expected payload/protocol.
3. Measure 99% occupied bandwidth, crest factor, out-of-band energy,
   carrier/clock offset tolerance and burst length; compare with the
   selected format's reference.
4. Test at 48 kHz and at 57.6 kHz after the intended clock/resampling
   path, including truncation/tail silence and PTT/key-up/tail timing.

Gate: reference implementation decodes our TX across the target offset
range and bandwidth is compatible with the chosen lower band and radio
path.

## Phase 3: host RX decoder

1. Implement fixed-point demodulation on host WAVs: coarse/fine timing,
   frequency offset estimation, channel estimation/equalisation (if the
   format needs it), soft demapping and LDPC decoding.
2. Start with a single timing/frequency hypothesis and short bursts; add
   a small search bank or tracking only if fixtures fail.
3. Validate against M0LTE.OfdmFm/recorded/synthetic fixtures: clean,
   frequency offsets, sample clock error (+/-500 ppm target), noise/level
   sweeps, short and maximum allowed bursts, back-to-back bursts and
   malformed/damaged bursts.
4. Measure cycles per symbol and per burst in host simulation, split
   between ISR-safe work and main-loop work.

Gate: target frame decode rate on reference fixtures/noise sweeps and
estimated dsPIC cycles per symbol leave room for the host layer and
stack.

## Phase 4: dsPIC clock, memory and architecture

1. Decide sample clock: average 48 kHz using alternating Timer3 periods
   (1382/1383 Fcy cycles at 66.36 MHz) or 57.6 kHz with fixed rational
   resampling. Measure ISR jitter and CPU cost. `clock_hz` in `HELLO_ACK`
   must report the real time base (48000 nominal or 57600).
2. Allocate and measure RAM in a single-mode OFDM linker map with stack
   headroom: input/sample buffers, FFT workspace, LDPC/LLR scratch,
   interleaver buffer, burst buffers, host rings, RX slots and event ring.
   Prefer half-spectrum/real FFT, smaller LDPC blocks and one active burst
   buffer; reduce host queue/event sizes only if documented.
3. Keep all heavy OFDM work in the main loop from ring buffers; the Timer3
   ISR does sample clocking/ADC push (and DAC/PWM TX sample output from a
   precomputed/streamed buffer). Do not put FFT or LDPC in the 17 us ISR.
4. Gate: linker map, worst-case main-loop timing and ISR budget pass with
   margin before writing the mode into `app.c`.

## Phase 5: single-mode OFDM TX image

1. Add a build mode (for example `MODE=ofdm`) that compiles out AFSK and
   QPSK engines and includes only the OFDM subset plus the host layer.
2. Integrate host mode interface requirements: opaque datagram,
   protocol byte carried end-to-end, opaque addresses, fixed format ID,
   Configured `LinkState`, new metadata keys for OFDM format/preamble/
   occupied bandwidth, no AX.25 assumptions.
3. Generate the TX burst (IFFT, prefix, preamble/training, LDPC and CRC)
   in the main loop into a transmit buffer or stream samples to PWM with
   the existing key-up/tail timing; raise `TRANSMITTED` at last audio
   sample with accurate airtime.
4. Flash on the NinoTNC; capture audio through a sound card or radio with
   the closed-loop bench and decode with M0LTE.OfdmFm. Measure PWM/Bessel
   output spectrum, OBW, crest, spurs and deviation/level.

Gate: reference decoder decodes the over-the-wire/loopback audio of the
chosen format at the expected payload mapping.

## Phase 6: single-mode OFDM RX image

1. Add ADC ring -> main-loop OFDM receiver -> frame callback -> host
   `RECEIVED` path, carrying protocol byte and address metadata
   unchanged.
2. Implement DCD/energy-busy, `CHANNEL_BUSY`, occupancy and CRC/FEC
   failure counters/LEDs consistently with existing images.
3. Verify loopback and M0LTE.OfdmFm interoperability in both directions;
   measure real-time CPU load, missed-sample rate, watchdog margin and
   RAM headroom.
4. Gate: full duplex/host responsiveness and decode reliability pass on
   the wired bench; only then consider committing an experimental OFDM
   image or extending formats.

## Phase 7 (optional): small adaptive subset

Only after fixed-format TX/RX is proven:

- add a small fixed table of selected formats (same lower bands and
  robust modulations) with format selection, header/report fields and a
  small neighbour table;
- implement genuine link-state adaptation/reporting and failed-burst
  hints if the M0LTE.OfdmFm protocol requires them;
- advertise `Adaptive=true` and populate `LinkState` only for real
  behaviour; keep host tests for unsupported capabilities;
- keep format acquisition preamble/header duration in metadata or link
  state; key-up/tail remain common radio settings.

## Cross-cutting validation and risks

- Analog limits: 8.16 kHz Bessel TX filter phase/amplitude response,
  8-bit PWM quantisation and spurs, unfiltered RX aliasing. Measure on
  hardware early; lower bands/low-order QAM are chosen to survive them.
- Memory is the likely stopping point: 2048-point FFT plus 2112-sample
  buffers plus LDPC scratch competes with 32 KB RAM and stack. Use a
  single-mode image, minimal buffers, real FFT where possible and a
  measured map.
- CPU: fixed-point FFT at one symbol per ~44 ms looks affordable, but
  LDPC decoding and tracking may not; choose the smallest LDPC block and
  burst, and profile on target.
- Correlation/timing: no multi-pass tracked receiver or large ring; use
  the format's preamble/training for timing and frequency estimates and
  accept reduced sensitivity/fading performance for the first spike.
- Host protocol: version 2 now carries `protocol` (with a stock-profile
  wrapper for non-zero protocols); OFDM work must still keep its mode
  interface free of AX.25 coupling and carry protocol natively.
- Bench: requires a sound card or second audio path and M0LTE.OfdmFm
  reference software; RF effects and radio ALC/splatter still need a
  radio and spectrum measurement.
