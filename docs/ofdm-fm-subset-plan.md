# Reduced OFDM-FM subset: implementation plan

Status: research plan, companion to ADR 0006. The host-side codec and
experimental single-mode firmware image `N9600A-ofdm-v0.6.1.hex`
implement the bounded Z=16 subset of M0LTE.OfdmFm standard formats
192-198 on 256GP (56 carriers, `UpTo1500Hz` opening; formats 192-197
BPSK, 198 QPSK; per-format symbol caps up to 32/28/24/24/20/16/16). The
offline-prepared 512GP image `N9600A-512-ofdm-v0.7.2.hex` adds
single-block Z=16/32/48/64 lifting with caps 136/120/104/88/80/72/64 and
up to 186 payload / 175 datagram bytes; it has not yet been run on
hardware. First-contact
TX uses format 192; the mode layer measures training SNR, recommends
formats, exchanges report/prelude recommendations, runs bounded query
retry/backoff, negotiates random station numbers/ids with identification
and Clash items, answers For keys with announcements, and selects
per-peer TX formats 192-198 within the RV2 maximum-format ceiling. The
codec also supports report/query headers, data prelude
recommendation/capability fields and identification reception; the OFDM
LED scheme is implemented. Host-side TX/RX cross-decode with the
reference implementation passes for all seven formats plus
report/prelude cases; the image is flashed and MHI TX timing, hardware
captures, bidirectional USB loopback, adaptive selection, host adaptive
contract, carrier offsets through about +/-125 Hz,
identification/Clash, announcement and RV2 metadata checks pass.
The 512GP v0.7.2 build also emits/parses the capability, Transmit and
Tune items, keeps 56 per-carrier SNR measurements, drives adaptation and
MHI RECEIVED quality (`Quality`) from the effective path SNR (lower of
the aggregate and the per-carrier mean), implements receiver advice,
paired trials, bars and sender trials/backoff with a bounded one-pass
clip-filter renderer for drive offsets 1..3, and bounds its payload
decoder (Z=16/32/48/64, nibble-packed check messages above Z=32) to
eight row-sliced iterations. Calibrated spectral/level measurements,
MHI v2 path-report/burst-not-decoded events, multi-block bursts beyond
the 512GP single-block Z=64 limit, 512GP hardware validation and two-way
over-air operation remain pending.
No OFDM code is part of the delivered v0.4.0 mule, C4FSK or PSK mode
images. This is a single-mode spike, separate from the mule and the
NinoTNC C4FSK/PSK modes.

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


## M0LTE bounded formats 192-198 slice (2026-12-20)

The current `MODE=ofdm` image (`N9600A-ofdm-v0.6.1.hex`) uses the
M0LTE.OfdmFm **standard formats 192-198** bounded to one Z=16 LDPC block;
format 192 remains the fixed host TX format and the interoperability
baseline.

- **Waveform and formats:** 12 kHz real baseband, 512-point Q15 FFT, 56
  carriers on bins 9..64 (210.94 to 1500 Hz), 16-sample cyclic prefix,
  528-sample / 44 ms symbols. This is the exact 12 kHz representation of
  the low 1.5 kHz band of the 48 kHz / 2048-point reference system. All
  seven formats use the `UpTo1500Hz` opening of 6 QPSK training symbols
  plus 3 QPSK header symbols over the 56 carriers. Formats 192-197 use
  BPSK payload; format 198 uses QPSK. Per-format maximum payload symbols
  keep the information bits in one Z=16 block: 32 (192, 352 info bits),
  28 (193, 352), 24 (194, 344), 24 (195, 384), 20 (196, 360), 16 (197,
  328), 16 (198, 376).
- **Header and kinds:** 51 bits (version 0, kind, 6-bit sender/destination,
  format, payload symbols in fours, 4-bit burst number, CRC-16 0x1021),
  encoded by the M0LTE header LDPC code (Z=9, 336 coded bits, 34 check
  rows) and mapped QPSK. Data kind 0 is sent and received; report kind 1
  (recommended format plus failed/query/not-held bits) is sent and
  received; identification kind 2 is received and parsed for callsign and
  capability word. Sounding kind 3 and spare kinds are not handled.
- **Payload:** M0LTE `PayloadCodec` framing (From item with 4-byte
  LinkAddress key, protocol byte and count; optional For item key; to-one
  prelude with report-wanted, recommendation, capability, failed and
  extension flags), padded, scrambled (x^31 + x^28 + 1, seed from
  sender/destination/burst), CRC-32 (0x04C11DB7), link QC-LDPC block
  (Z=16, shared base table, up to 92 rows, runtime shortening and row
  selection), Fisher-Yates interleaver and BPSK/QPSK payload mapping
  generated at run time. Maximum payload room is 44 bytes (format 195, 24
  symbols); format 192 remains 40 bytes (4-32 symbols).
- **Host mapping:** opaque host datagrams and the protocol byte are
  carried in the From item; opaque host link addresses are carried as
  their contract CRC-32 keys. The final mode layer uses learned
  station-number negotiation, reports/preludes, queries and the adaptive
  host contract (real `LinkState`, per-address room, max datagram 31);
  the receiver reports key-only From/For addresses and addressing state
  in MHI `RECEIVED` events.
- **Receiver:** streaming 12 kHz search by sliding-sum complex
  cyclic-prefix correlation (a quarter-wave half-difference removes the
  real-only null near +/-5.86 Hz) with a minimum-energy gate, a 132-point
  analytic first-training-symbol matched-filter preview, channel estimate from the
  6 training symbols, QPSK header demapping and header LDPC decode with
  CRC check, payload demapping with the generated permutation, int8
  layered normalised min-sum LDPC decode (up to 30 iterations on
  256GP, capped at 8 row-sliced iterations on 512GP), CRC-32
  check, descrambling and framing parsing. A slow DC blocker precedes the
  ring. The six training symbols estimate carrier frequency offset; each
  payload symbol also fits the residual affine phase error (constant plus
  timing slope) from hard decisions, corrects it per symbol, and feeds
  the slope back as an integer FFT-window shift for the next symbol with
  matching rot compensation. This tracks sample-clock offsets in either
  direction, including long 43-symbol bursts.
- **Validation:** reference-rendered fixtures for formats 193 and 198,
  a report header, a prelude burst, an identification burst and
  format 192 offsets +5, +6, -6, +/-12, +/-25, +/-50, +/-100 and +/-120
  Hz, plus format 198 and long hello bursts at +/-100 Hz and clock
  drift + large offset combinations, are committed and decode in
  `tests/test_ofdm.c` (884 checks); a sweep decodes through +/-120 Hz
  (failures at +/-129 Hz and beyond). The C encoder's
  12 kHz output resampled to 48 kHz was decoded by the M0LTE.OfdmFm
  reference `BurstFinder`/`HeaderReader`/`PayloadReceiver` for every format
  192-198, plus a prelude burst and a report burst with exact fields.
  Header-coded and payload-information bits for format 192 still match the
  reference vectors byte for byte; generated shortening/info/permutation
  arrays match the old format 192 tables bit for bit.
- **Firmware memory and streaming:** TX and RX contexts share one union on
  the half-duplex path. The union holds the streaming receiver (530-sample
  ring/symbol buffer, 1856-byte codeword LLRs, 7728-byte check message
  array, demod workspace and the 1792-entry permutation) or the TX
  codeword, two 528-sample ISR slots and the TX permutation. Runtime
  generation removed the large per-format tables: the rebuilt v0.6.1 map
  reports 74808 bytes program memory, 25134 bytes static data and 3538
  bytes stack headroom (complex cyclic-prefix search overlays its
  quarter-wave scratch on the mode-local LLR scratch during search;
  adaptive selection adds an eight-peer learned table, 63-station
  heard/id record arrays and internal report/announcement/identification
  queues); `MODE=ofdm` compiles out AFSK, HDLC and QPSK/IL2P engines.
  First-contact TX stays format 192 with shortest-fit 4-32 symbol bursts
  and 23 datagram bytes for an unlocated For burst; learned peers get
  to-one bursts at the selected format 192-198 within the RV2 ceiling,
  with up to 31 datagram bytes at format 195 (29 to Everyone). The next
  format symbol step needs Z=32 lifting: the check-message array doubles
  from 7728 to 15456 bytes before larger LLR and permutation buffers and
  cannot fit the 32 KB RAM and 3538-byte stack headroom, so multi-block
  and longer bursts stay out of scope on 256GP. The 512GP v0.7.2 build
  implements the single-block Z=16/32/48/64 extension with caps
  136/120/104/88/80/72/64 and 175-byte maximum datagram; see
  `docs/design.md` and `docs/validation.md`.
- **Adaptive format selection and negotiation (mode-layer):** the
  receiver estimates linear SNR from the six training symbols and
  recommends formats 192-198 with fixed thresholds, two-burst step-up
  after the first three measurements and an immediate one-rung failure
  cap until two bursts decode. The eight-peer table (`m0_adapt.c`) keys
  station number and learned From CRC-32 key; fresh reports (<30 s) are
  obeyed, reports age one rung per 30 s, no-report starts from its own
  estimate two rungs slower or format 192 with `report_wanted`, and
  failure or requested bursts trigger internal report headers ahead of
  host data. Station numbers are chosen randomly at identity among
  numbers unheard for ten minutes with a nonzero 32-bit id; identification
  bursts carry callsign/capability/Station id/Clash items (15-minute
  cadence before own transmissions, after a lone report, or delayed Clash
  after an id change), and For bursts matching a host From key trigger
  internal announcements. A data burst asking for a report waits 3 s plus
  twice its airtime, then owes a query report header retried at 2, 4, 8,
  16, 32 and 60 s (up to 1 s spread) until answered or given up after
  six; host traffic for that peer is held while a query is owed or
  outstanding. Feasibility: formats 192-198 share one opening/training
  path, so payload AWGN thresholds (about -12.5 to -9 dB sample SNR) sit
  well below the opening/training floor (around 0 to 2 dB); every format
  works whenever the opening does. Selection still cuts airtime by using
  faster formats (198: 2545 raw coded bit/s vs 1273) and gives honest
  failure reporting/fallback, while full per-carrier quality/peak-limit
  measurement and drive adaptation are not worth their RAM/CPU cost in
  this bounded subset. `TRANSMITTED` reports the actual format/rate;
  `LinkState` refreshes with real path fields (located, selected
  format/raw rate, recommended rate last told, knowledge and age,
  per-format datagram/burst room, Gone and path state), metadata
  describes adaptive 192-198 and adds `0x0109` maximum TX format, and
  `Adaptive` is advertised as `0x070f`. MHI v2 has no path-report or
  burst-not-decoded event message, so `PathReport`, `BurstNotDecoded`
  and `ReplyWait` stay clear and no synthetic adaptive event is emitted.
- **CFO acquisition and capacity:** a four-sample cyclic-prefix peak-run
  gate keeps noise from triggering repeated work; the first training
  matched filter remains the cheap coherent gate at small offsets, and
  on failure a strong cyclic-prefix candidate is derotated by the
  fractional offset estimate and its 132-point product split into 12
  chunks whose 12-point DFT tests integer 23.4375 Hz bin shifts -5..5.
  This extends decode through about +/-125 Hz without lowering the
  coherent correlation threshold, and hardware injections at +100 and
  -120 Hz (short and long bursts) decode with occasional retries on the
  USB audio bench. Multi-block/larger-lifting bursts remain blocked by
  RAM as above; the host-visible located datagram room rises to 31 bytes.
- **Hardware check:** the final image (7175 hex lines, 100388 application
  bytes, 74808 bytes program memory, 25134 bytes static data, 3538 bytes
  stack headroom, SHA-256
  `7e2db8b04e0ef246778ebb77d6daa966203a7c4a7fd05141a9ae247e4b7a5b88`)
  flashed through the native path on `pi@radio3` `/dev/ttyACM0` and
  reports 20 metadata items including `OFDM-FM adaptive 192-198 (56
  BPSK/QPSK)`, max datagram 31 and `tx_format_cap` (`0x0109`, 192 after
  RV2 sampling). `HELLO_ACK` advertises capabilities `0x0000070f` with
  `Adaptive`. Host checks on this build: first send to `G9XYZ` produced
  unlocated FirstContact `LINK_STATE` (room 23/25) and accepted 4 bytes,
  rejected 24; an injected broadcast from station 7 with From key `G9XYZ`
  decoded and updated `LINK_STATE` to located OwnEstimate format 192
  rate 1273 room 27/29 path Up; 27-byte to-one and 29-byte Everyone sends
  transmitted while 28 and 30 were refused TooLarge; after the report
  wait the path reported BeingQueried with recommended rate 2545. Short
  bursts at 0, +100 and -120 Hz and long 43-symbol bursts at 0 and +100
  Hz decoded in 1 to 3 USB playback attempts each. The board was left
  with Speaker 17 (-19.5 dB), Mic Capture 0 dB, AGC off and Mic Playback
  off; `/dev/ttyUSB0` was untouched.
- **Still open:** calibrated level/deviation measurements, 512GP hardware
  and over-air validation, burst lengths beyond the single-block Z=64
  caps / multiple LDPC blocks, sounding bursts, MHI v2
  path-report/burst-not-decoded event encodings, reply-wait measurement,
  and two-way over-air operation with a second M0LTE peer.

## Operator controls and indicators

These use the existing N9600A4r2 LEDs and TX delay potentiometer without
adding hardware. They are implemented in the v0.6.1 OFDM image.

### LED scheme

Keep the five existing LEDs, give every one a meaning specific to the OFDM
image, and make internal adaptation traffic visible without a host:

- **D1 TX (PTT net):** on whenever the transmitter is keyed, as now.
- **D6 TX QUEUE:** on while a data burst is active or queued. Blink at
  about 2 Hz while traffic is held for an owed report or an unanswered
  query.
- **D3 DCD:** on while the OFDM receiver detects in-band energy above the
  channel-busy floor or has locked onto a burst. This is a real channel
  presence indication rather than only "locked".
- **D4 PKT:** 80 ms pulse on each valid data frame delivered to the host.
  Use a distinct double pulse for decoded report, identification and
  address-announcement bursts, so adaptation traffic is visible.
- **D5 CRC:** 120 ms pulse on an OFDM header or payload decode failure. If
  the modem then sends a failure report, give a second pulse after it is
  queued, so the operator can distinguish a lost burst from a reported and
  answered fallback.

The LEDs remain driven from the main loop from event/latch state; no
addressing or format information is encoded on the LEDs, keeping them
useful without documentation.

### TX delay pot (RV2 on AN1)

Use RV2 as a **maximum adaptive TX format / rate ceiling**, not as a TX
delay. Seven equal ranges across the pot select the highest format the
adaptive sender may use, 192 through 198:

- fully counter-clockwise (192) forces fixed first-contact format 192 and
  effectively disables adaptation;
- each step up permits one faster format, with fully clockwise permitting
  all of 192..198;
- broadcast first-contact bursts stay at 192 regardless, and adaptive
  reports stay in the robust report header class.

This gives the operator a single physical conservatism control, much like
the M0LTE occupied-bandwidth cap, that works without the host and can only
slow the link, never push it past what the path or the host allows. The
selected ceiling is reported read-only at metadata `0x0109` (`u16`).

RV2 shares the ADC with the AN0 receive input. The firmware reads AN1 only
while transmitting or while the receiver is idle in search with energy
below the floor, discards the ambiguous channel-switch samples and first
AN0 return sample, switches the channel back to AN0 immediately, averages
eight readings per update and applies 64-count hysteresis at the band
boundaries.

## Superseded v0.5.0 prototype (historical)

The first bounded attempt chose a fixed-format, non-adaptive low-band
OFDM-FM waveform and implemented its portable fixed-point DSP core on the
host, with the firmware link next. The carrier grid and symbol timing
matched the low-band OFDM-FM format family, but its outer code and header
were IL2P+CRC and a simple repeated header, not the M0LTE.OfdmFm
LDPC/header codec. That custom format is superseded; the section below
records its original design for history.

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

The bounded 192-198 codec, report/prelude/identification layer and
reference cross-decode are in place. The next gates are station state and
real adaptation:

1. **Burst sizes and blocks (bounded done; 512GP Z=64 offline):**
   variable single-block sizes are implemented for formats 192-198 with
   runtime shortening/permutation and host tests. The 256GP remains
   limited to Z=16 (32/28/24/24/20/16/16 symbols, 31-byte maximum
   datagram). The offline-prepared 512GP v0.7.2 build uses the 48 KB RAM
   with small constants in data, OFDM tables in program memory read by
   table-read helpers, and a fixed upper data window for the work union;
   it reaches the single-block Z=16/32/48/64 caps (136/120/104/88/80/72/64
   symbols, 186 payload bytes, 175-byte maximum datagram), with Z=48/64
   check messages packed as signed nibbles scaled by 16. The payload
   decoder is capped at eight iterations and runs as eight-row
   check-row slices from the main loop (14.11 ms Z=32 or 26.29 ms Z=64
   measured slice; 288.3 ms or 700.2 ms capped bad-block CPU), draining
   the ADC ring while pending. Hardware validation remains open.
   Multi-block bursts beyond that single-block limit still need more
   RAM or a different buffer plan.
2. **Format table (bounded done, adaptive selection done):** formats
   192-198 (BPSK and QPSK, per-format Z=16 caps) are selected by the
   header format field; the firmware estimates training SNR, recommends
   formats, obeys reports/preludes, ages/falls back, runs query retry/
   backoff, and selects per-peer TX formats from 192-198 within the RV2
   ceiling. Metadata describes adaptive 192-198 and `0x0109`; LinkState
   carries real per-address format/rate, recommended rate, knowledge/age,
   room, Gone and path state; host capability is `Adaptive=true` for the
   OFDM image.
3. **Reports, preludes and identification (bounded done):** report/query
   headers, data prelude recommendation/capability fields, failure
   callbacks, learned From-key station binding, internal failure/requested
   reports, random station number/id selection, identification Station id
   and Clash items, delayed Clash handling, id-change peer reset/Gone and
   For-key address announcements are implemented. The 512GP v0.7.2
   build emits and parses capability/Transmit-limit items (band 6
   usable to total drive 9 dB, unknown deviation, other bands unused),
   carries tuning bit 1 in identification, and keeps per-carrier linear
   SNR from the training symbols and drives adaptation and MHI RECEIVED
   quality from the effective path SNR (lower of aggregate and
   per-carrier mean). Adaptive drive is implemented: Tune item tag 6,
   receiver advice/trial comparisons/bars/undo, sender trials after a
   format hold with 16-trial bars and 3-item backoff, and bounded
   one-pass per-symbol clip-filter rendering for offsets 1..3.
4. **Sender state (bounded done):** the eight-peer table tracks station/
   key, report age/format, silences, unanswered count, receiver
   recommendation/cap/path SNR and query state; LinkState is refreshed
   with selected and recommended rates and path state. The 512GP v0.7.2
   receiver keeps per-carrier SNR, drives adaptation and MHI RECEIVED
   quality from the effective path SNR, runs the Tune-item drive state
   machine and emits Quality; MHI v2 PathReport/BurstNotDecoded event
   types remain open.
5. **Capabilities and metadata:** metadata is updated (20 OFDM items);
   the OFDM image sets `Adaptive` (mask `0x0000070f`) with tested real
   LinkState values. `ReplyWait`, `PathReport` and `BurstNotDecoded` stay
   clear because MHI v2 has no event encoding for them here and reply
   waits are not measured.
6. **On-air and analog gate (partly done):** host and bench checks
   cover adaptive format selection, identification/clash and announcement
   transmission, RV2 ceiling metadata and failure reports with injected
   audio; two-way over-air operation with a second M0LTE.OfdmFm station
   still needs to be proved before claiming adaptive support.
