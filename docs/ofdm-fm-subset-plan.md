# Reduced OFDM-FM subset: implementation plan

Status: research plan, companion to ADR 0006. Fixed-format host-side
prototype and experimental single-mode firmware image `N9600A-ofdm-v0.5.0.hex`
built and flashed with host TX verified; audio loopback and M0LTE.OfdmFm
compatibility are still pending. No OFDM code is part of the delivered
v0.4.0 mule or mode 5/9 images. This is a single-mode spike, separate from
the mule and NinoTNC modes 5/9.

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


## First implementation slice (2026-12-20)

The first bounded attempt chose a fixed-format, non-adaptive low-band
OFDM-FM waveform and implemented its portable fixed-point DSP core on the
host, with the firmware link next. It is deliberately honest about the
compatibility gap: the carrier grid and symbol timing match the low-band
OFDM-FM format family, but the outer code and header are the existing
IL2P+CRC and a simple repeated header, not M0LTE.OfdmFm's LDPC/header
codec. Interoperability with M0LTE.OfdmFm therefore remains a later gate,
not a claim of this slice.

### Selected fixed format 0

- **Baseband:** 12 kHz real samples, 512-point complex FFT/IFFT. This is
  equivalent to zero-padding the low 1.5 kHz of a 48 kHz / 2048-point
  system: both have 23.4375 Hz carrier spacing, the same 2112/48000 s
  symbol (528 samples at 12 kHz, 44 ms) and 16-sample cyclic prefix
  (64 samples at 48 kHz). Keeping all payload energy at or below 1500 Hz
  makes the 12 kHz representation exact; the board's 57.6 kHz sample clock
  will later use a 24/5 rational resampler rather than a 2048-point FFT.
- **Carriers:** 56 BPSK carriers in bins 9..64 (210.94 to 1500.00 Hz),
  mapped with Hermitian symmetry to a real time-domain symbol. Each
  symbol carries 56 hard bits, 56 * 12 / 528 = 1.273 kbit/s raw and
  about 0.25 kbit/s information after IL2P+CRC overhead.
- **Opening:** two identical known BPSK training symbols, then two
  repeated 7-byte header symbols (version 1, format 0, IL2P wire length,
  CRC-16/X.25 and a fixed tag). Both header copies are checked; the first
  valid one is used.
- **Payload:** the bytes of an IL2P+CRC Type 0 frame carrying the opaque
  host frame `u8 protocol, u8 to_len, to[], u8 from_len, from[],
  u16 datagram_len, datagram[]`. The protocol byte and addresses are
  never parsed as AX.25. Datagrams are 1..477 bytes inside the 512-byte
  raw host-frame cap; a burst streams as 4 + ceil(8 * wire_len / 56)
  symbols.
- **Receiver:** scan for the cyclic-prefix correlation, estimate per-bin
  complex channel from the first training symbol, equalise the header and
  payload carriers, decode header and IL2P+CRC. It is one timing
  hypothesis and one frequency hypothesis, with no tracking and no
  adaptive format field yet, as planned for the fixed spike.
- **Fixed-point:** Q15 twiddles, int16 FFT butterflies with per-stage
  normalisation, saturating int16 output, no allocation, no floating
  point and no recursion. `ofdm.c` compiles standalone with XC16; the
  host test links the existing IL2P codec and passes 152 checks covering
  symbol mapping, cyclic prefix, encode/decode with leading offset and
  amplitude loss, protocol byte 0, and malformed inputs (`make host-test`).

### Resource budget check

Host-side arrays for the prototype: FFT workspace two int16 arrays
(2 KB), one 528-sample symbol (1.06 KB), IL2P wire and raw frame buffers
(1.1 KB), plus small header/bit scratch. A firmware TX streaming path
needs one symbol buffer for the ISR and one work symbol (~2.1 KB) plus
the shared IL2P state (~1 KB) and the existing host layer; RX needs one
FFT workspace plus a sample ring. The 512-point / 12 kHz choice is what
makes the 32 KB RAM budget plausible; the 2048-point complex FFT would
not fit comfortably beside the host layer and stack.

### Firmware integration (same day)

The single-mode `MODE=ofdm` target builds `N9600A-ofdm-v0.5.0.hex`:
52660 application bytes, 26854 bytes static data, 1818 bytes stack per
the linker map. The 57.6 kHz Timer3 ISR interpolates the 12 kHz symbol
stream by 5/24 phase steps into the PWM output from two 528-sample
slots; the main loop fills one symbol ahead (about 44 ms per symbol).
The ADC ISR feeds the shared ring; the main loop applies a 5-sample
boxcar and 5/24 phase decimation to 12 kHz, then calls the streaming
receiver. Host RX frames are emitted as `RECEIVED` with the carried
protocol byte, from and to addresses. Metadata reports the experimental
mode name, 1273 bit/s, 1500 Hz occupied bandwidth limit and timing
settings without PSK preamble keys; the host datagram limit is 443
bytes so the worst-case addressed frame fits the 512-byte raw cap.

Flashed on `pi@radio3`, the image answered `info` and `status`, sent a
27-byte AX.25-shaped datagram with `airtime_ticks=38015`, and sent a
custom protocol `0xCC` addressed frame with `airtime_ticks=43084`.
The board was left running this image. What remains: analog loopback
and ADC RX check once an audio interface is attached, OBW/crest and
level measurements, reference compatibility, and the adaptive formats.

### What this slice does not yet do

- The ADC receive path and over-air decode are not yet verified with an
  audio interface; only the host streaming test and TX timing have been
  exercised.
- It does not interoperate with M0LTE.OfdmFm yet: replacing the custom
  header and IL2P+CRC with the reference payload codec, header code and
  LDPC encoder/decoder for the low-band format is the compatibility step.
  The 12 kHz / 512-point representation of the low 1.5 kHz band is the
  bridge that keeps that work inside the stock RAM budget.
- It does not adapt: format 0 is fixed and `Adaptive=false` remains the
  only honest capability claim.

### Adaptive implementation plan

The fixed format already reserves the header version and 6-bit format
field so adaptation can be added without changing the host frame:

1. **Format table:** add a small fixed set of low-band formats (same 56
   or 42 carriers, BPSK and QPSK, two or three code/rate choices) with
   their own opening lengths and symbol payload sizes. Header format
   field selects the payload decode; the receiver always tries the
   training/header first.
2. **Measure and report:** per-carrier quality from training/header and
   decoded payload; a compact report burst (header with no payload) can
   carry recommended format, failure bit and capability word, following
   the M0LTE.OfdmFm adaptation design at a much smaller scale.
3. **Sender state:** a small per-neighbour table (format, report age,
   margin, query state); start with last report obeyed and one-rung
   step-down on failure, then add two-burst step-up and query backoff.
   Keep the host interface payload-agnostic and expose `LinkState` only
   with real configured/measured values.
4. **Capabilities and metadata:** advertise `Adaptive=true`,
   `ReplyWait`, `PathReport` and `BurstNotDecoded` only for the parts
   that are genuinely implemented and tested; keep the format list,
   opening duration and occupied bandwidth in mode metadata.
5. **Compatibility gate:** before claiming the M0LTE.OfdmFm subset, port
   the reference LDPC/header/payload codec for at least the fixed format
   and prove bi-directional decode with the reference implementation,
   then add the adaptive subset behind the same header/format machinery.
