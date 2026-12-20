# NinoTNC modes 3 and 1

This is the technical reference for the single-mode v0.4.0 images for
NinoTNC **mode 3** (9600 bit/s C4FSK) and **mode 1** (19200 bit/s C4FSK),
matching pdn-soundmodem's `C4fskModem` and MMDVM-TNC Mode 2 wire layout.
Both use IL2P+CRC framing and fixed-point transmit and receive engines at
the board's nominal 57600 Hz sample clock. The shared firmware
architecture is in `docs/design.md`; IL2P+CRC framing details are in
`docs/mode-5-9.md`; MHI wire protocol details are in the modem-host
repository (`docs/wire-format.md`,
<https://github.com/packet-net/modem-host/blob/main/docs/wire-format.md>);
measured validation results are in `docs/validation.md`.

## Mode parameters

| Item | Mode 3 (`c4fsk9600`) | Mode 1 (`c4fsk19200`) |
|---|---|---|
| NinoTNC DIP switches | 0011 | 0001 |
| Modulation | C4FSK, coherent 4-level FSK | C4FSK, coherent 4-level FSK |
| Symbol rate | 4800 baud | 9600 baud |
| Bits per symbol | 2 | 2 |
| Bit rate | 9600 bit/s | 19200 bit/s |
| TX samples per symbol at 57600 Hz | 12 | 6 |
| TX pulse shaping | 57-tap Hann low-pass, cutoff 4800 Hz | 57-tap Hann low-pass, cutoff 9600 Hz |
| RX low-pass | 57-tap Hann low-pass, cutoff 7200 Hz | 57-tap Hann low-pass, cutoff 14400 Hz |
| Frame sync | `5D 57 DF 7F`, deframer hunts `0x57DF7F` | `5D 57 DF 7F`, deframer hunts `0x57DF7F` |
| Framing | IL2P+CRC (Type 0 TX, Type 0/1 RX) | IL2P+CRC (Type 0 TX, Type 0/1 RX) |
| Occupied bandwidth limit | 10000 Hz | 20000 Hz |
| Radio / data path | high-bandwidth baseband data path | high-bandwidth baseband data path |

The board's Timer3 sample clock is 57.604 kHz (+72 ppm from the nominal
57600 Hz used by the fixed-point tables), as for every other image. The
C4FSK waveform is baseband (carrier 0 Hz), unlike the 1500/1650 Hz PSK
carrier modes, so the audio chain must pass the low-frequency baseband.

## On-air waveform

### Dibit mapping and levels

Bytes are sent MSB first, two bits (one dibit) per symbol. The level map
is the inverse of pdn's `C4fskModem.DibitToLevel` `[2, 3, 1, 0]`:

| Dibit (first, second) | Level index | Level amplitude (int16) |
|---|---|---:|
| 00 | 2 | +8192 |
| 01 | 3 | +24576 |
| 10 | 1 | -8192 |
| 11 | 0 | -24576 |

The outer levels are +/-0.75 full scale and the inner levels +/-0.25 full
scale (inner = outer / 3), before pulse shaping. A burst is:

1. Preamble bytes of `0x77`. Each byte decodes as dibits `01, 11, 01,
   11`, giving alternating +outer and -outer symbols (a symbol-rate
   reversal, fundamental at symbol rate / 2: 2400 Hz in mode 3 and
   4800 Hz in mode 1).
2. The four-byte sync `0x5D 0x57 0xDF 0x7F`. The IL2P deframer hunts the
   trailing 24 bits `0x57DF7F` with the usual 1-bit tolerance and
   complement-sync inversion.
3. IL2P+CRC wire bytes, MSB first.
4. The shaping FIR is flushed with 57 zero input samples, so a burst of
   `S` symbols emits `S * samples_per_symbol + 57` audio samples.

Preamble length follows pdn's C4FSK formula (integer arithmetic):

```
minimum_bytes = symbol_rate / 50 / 4
wanted_bytes  = tx_preamble_ms * bit_rate / 1000 / 8
preamble_bytes = max(minimum_bytes, wanted_bytes)
preamble_bits  = preamble_bytes * 8
```

The minimum is 20 ms of preamble: 24 bytes (192 bits, 96 symbols) in
mode 3 and 48 bytes (384 bits, 192 symbols) in mode 1. The default 50 ms
TXDELAY gives 60 bytes (480 bits, 240 symbols) in mode 3 and 120 bytes
(960 bits, 480 symbols) in mode 1. `tx_preamble_ms` is configurable from
0 to 2550 ms with `SET_CONFIG` and reported at metadata `0x0301` and
effective bits at `0x0303`. Like the PSK modes, `tx_keyup_ms` is a
silent PTT lead before the preamble and `tx_tail_ms` holds PTT after the
last audio sample; neither is part of audio airtime.

### Transmit shaping and scaling

`c4fsk_tx.c` is a portable fixed-point modulator with no allocation and
no floating point. The 57-tap Hann-windowed sinc low-pass has cutoff
equal to the symbol rate (4800 Hz mode 3, 9600 Hz mode 1) and Q15
coefficients summing to 32768, stored as a symmetric half table.

- Symbol input is a 4-level int16 value from the table above.
- The symmetric FIR uses 16x16 products accumulated in 32 bits: 29
  coefficient pairs and one centre tap per output sample. The state
  machine tracks the current symbol, samples remaining and byte position
  with counters, with no integer division on the sample path.
- This matters on the target: the Timer3 ISR calls `c4fsk_tx_next()` at
  57.604 kHz. Keeping the FIR short and division-free leaves the ISR
  inside its 1152-cycle (17.4 us) period; an earlier division and
  32x32-product version overran Timer3 and produced an effective
  ~44 kHz sample rate. Hardware captures after the optimisation show
  exact 2400 Hz and 4800 Hz preamble tones and the expected burst
  lengths.
- The shaped output peaks at about 32073 counts (0.979 FS) for a mode 3
  test burst and 31903 counts (0.974 FS) for mode 1. Firmware maps the
  sample through `pwm_duty_scaled(sample, 128)` to the common
  +/-125-count peak deviation around `BOARD_PWM_MID` = 128 (duty
  3..253), then through the stock 4th-order 8.16 kHz Bessel filter.
- For N symbols the engine emits `N * samples_per_symbol + 57` samples.
  The firmware captures the audio start and end ticks in the ISR, raises
  `TRANSMITTED` at the last sample, and holds PTT for `tx_tail_ms`.

### IL2P+CRC framing

The IL2P+CRC encoder and shared streaming deframer are the same as the
PSK modes; the framing rules, Type 0/1 handling, RS blocks and CRC
trailer are documented in `docs/mode-5-9.md`. The C4FSK images differ in
two integration details:

- The 24-bit sync word is `0x57DF7F` instead of `0xF15E48`. This is a
  build-time override (`-DIL2P_SYNC_WORD=0x57DF7FUL`) for the C4FSK
  images only. The PSK images keep the IL2P default and remain
  byte-identical rebuilds of their earlier prebuilt hex files.
- The C4FSK wire stream includes the 4-byte `5D 57 DF 7F` sync followed
  by the IL2P wire bytes (no all-zero PSK preamble). The IL2P frame
  limit is 514 bytes in firmware, as for PSK, so a 512-byte protocol-0
  AX.25 frame or a 512-byte non-zero-protocol datagram plus the 2-byte
  profile wrapper fits.

## Fixed-point C4FSK receiver

`c4fsk_rx.c` accepts signed 16-bit mono PCM at 57600 Hz. It is designed
for the firmware main loop and host tests, with no allocation, no
floating point and no libm. State is 1176 bytes on the host (about 1.1 KB
in the single-mode XC16 map, dominated by the shared IL2P deframer).

Signal chain:

1. **Receive low-pass:** 57-tap symmetric Hann-windowed sinc FIR, cutoff
   1.5 times the symbol rate (7200 Hz mode 3, 14400 Hz mode 1), stored as
   a full oldest-to-newest Q15 table. On the dsPIC the products run
   through the integer DSP MAC helper in `firmware/src/modem/dsp_fir.s`;
   host builds use the portable C loop.
2. **Energy gate:** 20 ms blocks (1152 samples) compare block energy
   against an adaptive noise floor. The first 8 blocks seed the floor
   with the maximum observed block; thereafter the floor falls with
   time constant about 5 blocks and rises slowly (gain 2/1024). The gate
   asserts at 6 dB above the floor (4x) and releases below 3 dB (2x)
   after a 5-block (100 ms) hold. While the gate is closed the burst
   state, equaliser and deframer are reset. With the 20 ms minimum
   preamble the receiver has time to open the gate before the sync.
3. **Interpolation and symbol clock:** mode 3 runs at one point per
   sample (12 points per symbol). Mode 1 interpolates 2x between samples,
   giving 12 points per symbol from its 6 samples/symbol, as pdn does.
   The Q16 clock accumulator advances by 5461 per point (1/12 symbol).
   Symbol decisions occur when the phase crosses 32768; on data-sign
   transitions the phase is multiplied by 24248/32768 (0.74, Dire Wolf's
   acquiring DPLL inertia). There is one timing phase, not pdn's
   seven-phase diversity bank.
4. **Envelope acquisition and tracking:** the first 32 symbols use an
   asymmetric peak follower for the positive and negative envelope
   extremes. After 32 symbols, outer-level decisions drive a
   decision-directed tracker (gain 13/256, clamped to keep inner/outer
   separation), which supplies mid and half-swing for normalisation.
5. **Slicer and equaliser:** the filtered sample is normalised to Q8
   relative to the current half-swing and clamped to +/-768. A 5-tap
   decision-directed NLMS equaliser (targets -256, -85, +85, +256 in Q8,
   step constant about 0.2) updates while not frozen. Eight consecutive
   outer-level alternations (the 0x77 preamble) freeze the taps; four
   non-alternating outer/inner updates unfreeze them. The equalised
   value is sliced at -171, 0 and +171 into levels 0..3, converted back
   to dibits and pushed into the IL2P deframer (two bits per symbol).
6. **DCD and statistics:** the energy gate's `energy_busy` is used for
   DCD, `CHANNEL_BUSY` and occupancy energy, matching the simple
   energy-block detector; it is not a coherent modulation-quality DCD.
   There is no RX carrier-frequency-offset tracker in this engine, so
   C4FSK images do not expose metadata `0x0200`.

The hot paths avoid 64-bit arithmetic: 32-bit scaled forms are used for
envelope and filter arithmetic, and divisions use scaled 32/16 hardware
divide sequences on XC16 (one normaliser division per symbol plus one
shared NLMS step base per symbol instead of one division per tap).
Hardware RX injection through the USB audio interface and deterministic
sim30 cycle measurements are recorded in `docs/validation.md`; full
reference bursts decode at 417.3 cycles/sample average (mode 1) and 400.6
(mode 3), with worst 1024-sample windows at 752.5 and 552.6
cycles/sample.

## Host integration and limits

Each image is built with `MODE=mode3` or `MODE=mode1` on the `make`
command line (see `docs/design.md`). Metadata reports:

| Image | Mode name | Modulation | Format / NinoTNC mode | Bit/symbol rate | BW limit |
|---|---|---|---:|---:|---:|
| mode 3 | `9600 C4FSK IL2P+CRC (NinoTNC mode 3)` | `C4FSK 4800 Bd` | 3 / 3 | 9600 / 4800 | 10000 Hz |
| mode 1 | `19200 C4FSK IL2P+CRC (NinoTNC mode 1)` | `C4FSK 9600 Bd` | 1 / 1 | 19200 / 9600 | 20000 Hz |

Both images carry protocol 0 as a whole AX.25 frame and non-zero
protocols with the 2-byte NinoTNC profile wrapper, use IL2P with a
514-byte frame limit, accept `tx_keyup_ms`, `tx_preamble_ms` and
`tx_tail_ms` settings (0..2550 ms), and expose 21 metadata items: the
common items plus `0x0301 tx_preamble_ms` and `0x0303 tx_preamble_bits`.
`0x0200 rx_freq_offset` is omitted because the receiver does not track a
carrier offset, and `0x0201 rx_quality` is not emitted.

The shared 768-byte TX stream buffer holds preamble bytes, 4 sync bytes
and IL2P wire bytes. A full 512-byte protocol-0 AX.25 frame is 579 wire
bytes, leaving 185 preamble bytes; the first failing `tx_preamble_ms` is
155 ms in mode 3 and 78 ms in mode 1. A non-zero protocol adds the
2-byte profile wrapper (581 wire bytes, 183 preamble bytes), first
failing at 154 ms in mode 3 and 77 ms in mode 1. A frame that fails
packing at kickoff is dropped with `NoLongerFits` even though `SEND` was
accepted earlier. The default 50 ms preamble produces these standard
`HELLO>CQ: hello world` bursts:

| Image | Stream bytes | Symbols | Preamble | Audio samples / airtime | Peak |
|---|---:|---:|---:|---:|---:|
| mode 3 | 126 | 504 | 60 bytes / 480 bits | 6105 / 0.106 s | 0.979 FS |
| mode 1 | 186 | 744 | 120 bytes / 960 bits | 4521 / 0.078 s | 0.974 FS |

The `make c4fsk-wav` target generates 57600 Hz WAVs for these bursts;
`pdn-decode --modes c4fsk9600,c4fsk19200` decodes them with IL2P+CRC ok
and text `hello world`. `make c4fsk-rx-decode` builds the standalone host
receiver, and committed pdn-generated recordings in
`tests/fixtures/c4fsk_mode3_pdn_57k6.raw` and
`tests/fixtures/c4fsk_mode1_pdn_57k6.raw` are covered by
`tests/test_c4fsk.c`.

Single-branch, single-timing-phase receive limits apply: there is no
timing diversity, frequency bank or soft-erasure RS. The 57.6 kHz sample
rate and the analog Bessel filter shape the 9600/19200 bit/s baseband;
host tests cover clean loopback, pedestal/DC/gain, sample-clock error,
noise and two-burst reset paths. Hardware TX captures decode with both
pdn-decode and the firmware receiver, and live USB audio interface
injection decodes both modes (with the interface playback polarity
inverted); stock v3.44 TX captures were also decoded as the baseline.
Calibrated analog levels/deviation and over-air tests remain open.
