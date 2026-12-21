# Validation and bench evidence

## Reproduce the receiver checks

Run `make -B host-test CC="gcc -fsanitize=undefined -fno-sanitize-recover=all"`
to rebuild the host tests with runtime checks, including the carrier-offset
fixtures on both OFDM ring sizes. The ordinary and sanitized builds share
output paths, so use `-B` again when changing compiler flags. The HDLC
tests cover a buffer filled to its last byte, overflow and a closing flag
that turns into an abort. Modes 0 and 12 also loop a 512-byte datagram
with a two-byte protocol wrapper and FCS through the sample path.

The measurements and image hashes below describe the builds tested at
the time. Rebuild and verify the selected image before a new bench run.


This records the test coverage and measured results for the firmware, the
standard-track draft host protocol, the fixed-point C4FSK, PSK,
GFSK and AFSK engines and the single-mode images. Technical details are in
`docs/design.md`, `docs/mode-5-9.md`, `docs/mode-8-10-11.md`,
`docs/mode-0-2-4-7-12-14.md` and the MHI wire protocol
(`packet-net/modem-host`, `docs/wire-format.md`).

## Automated tests

`make test` runs:

- `make host-test`: `tests/test_modem.c` (AFSK,
  HDLC, AX.25, KISS, shared-flag HDLC rebind and AFSK loopback),
  `tests/test_wire.c` (COBS and wire framing), `tests/test_c4fsk.c` (250
  checks covering C4FSK TX stream/reference waveform, loopback, gains, DC,
  +/-1000 and +/-500 ppm clock error, noise, long frames, two-burst reset,
  pdn-generated 57.6 kHz fixtures and state size), `tests/test_il2p.c` (5336
  checks against IL2P v0.6/M0LTE vectors and error cases),
  `tests/test_ofdm.c` (884 checks for the M0LTE bounded formats 192-198
  Z=16 codec, variable symbol bursts, format/report/prelude/identification/
  announcement reference and roundtrip fixtures, +5/+-6/+-12/+/-25/
  +/-50/+/-100/+/-120 Hz carrier-offset fixtures, format 198 and long
  burst offsets, clock drift with large offsets, datagram/burst room
  calculations, reference bit vectors, streaming receiver,
  training-SNR/failure/header-fail/link metadata callbacks, reference and
  bench-capture waveform fixtures and limits), `test_ofdm_z32`
  (`tests/test_ofdm.c` compiled with `-DM0_OFDM_ENABLE_Z32=1`, 1419
  checks for the 512GP single-block Z=16/32/48/64 codec, 136/120/104/88/
  80/72/64 symbol caps and rooms, maximum-size roundtrips, Tune/Transmit
  item parsing and bounded drive-offset rendering and peak limits, plus
  an M0LTE reference format-192 68-symbol fixture), `tests/test_adapt.c`
  (176 checks for adaptive format helpers, peer learning and expiry, key/
  placeholder binding, random station selection, id-change Clash
  handling, receiver recommendation/step/cap rules, report and prelude
  sender rules, ageing, silence fallback, query retry/backoff, path state,
  format clamping, Tune item codec, receiver drive advice/trial/bar/undo
  rules and sender trial/bar/backoff rules),
  `tests/test_qpsk_tx.c` (168204 checks),
  `tests/test_bpsk_tx.c` (288685 checks), `tests/test_qpsk_rx.c` (1662
  checks across QPSK modes 5/9/11 and BPSK modes 8/10, including a
  weak-tone lead regression test), `tests/test_afsk_modes.c` (modes 7/12/14 bit packing, loopback, 5% and 30% amplitude, DC
  rejection, zero TXDELAY, long frames, two-burst gaps and stock NinoTNC
  fixtures) and `tests/test_gfsk_modes.c` (modes 0/2/4
  packing, NRZI/G3RUH layout, loopback, amplitude/DC, 10 ms mode-0
  preamble, long frames, two bursts and pdn fixtures).
- `make image-test`: `tools/verify_image.py`, `tests/test_image.py` (checks on
  the built hex, either target's bootloader bytes, signature
  line, config words and both 256GP/512GP build helpers)
  and `tests/test_tools.py` (7 checks).
- `make python-test`: `tests/test_ninotnc_host.py` (MHI framing, feature negotiation, host session reliability,
  lifetime synthesis, events, metadata, config, flasher and bootloader
  protocol against in-process fakes).

`make perf-test` runs the deterministic XC16 sim30 benchmark over all
thirteen PSK, C4FSK, GFSK and AFSK receiver modes (see below);
`make perf-ofdm` runs the 512GP OFDM clean burst, Z=32/Z=64 worst-case
LDPC and slice, and TX symbol render benchmarks.
`make qpsk-rx-oracle` runs the fixed-point PSK receiver against WAV
fixtures from a pdn-soundmodem `samples` directory. `make c4fsk-wav`,
`make afsk-wav` and `make gfsk-wav` generate the mode 3/1, 7/12/14 and
0/2/4 WAV samples; `make c4fsk-rx-decode`, `make afsk-rx-decode` and
`make gfsk-rx-decode` build the standalone host decoders.

## QPSK TX host validation

Generated with `make qpsk-wav` (57600 Hz, 16-bit mono, 500 ms lead-in,
20 ms post-burst silence, default 50 ms TXDELAY, TX RRC +/-16 symbols):

| Mode | Frame | AX.25 bytes | IL2P wire | Bits / symbols | Audio samples / airtime | Peak |
|---|---|---|---|---|---|---|
| 9 | `HELLO>CQ: hello world` | 27 | 62 | 552 / 276 | 55873 / 0.970 s | 0.732 FS |
| 5 | `Q0AAA>TEST: NinoTNC QPSK mode 5/9 fixed-point TX` | 52 | 87 | 900 / 450 | 14881 / 0.258 s | 0.723 FS |
| 8 | `HELLO>CQ: hello world` | 27 | 62 | 544 / 544 | 104448 / 1.813 s | 0.788 FS |
| 10 | `HELLO>CQ: hello world` | 27 | 62 | 580 / 580 | 27840 / 0.483 s | 0.785 FS |
| 11 | `HELLO>CQ: hello world` | 27 | 62 | 640 / 320 | 16081 / 0.279 s | 0.733 FS |

`pdn-decode --modes qpsk600,qpsk3600` on the generated 57600 Hz WAVs:

```
  frame 1  27 bytes  via qpsk600  (il2p+crc ok, il2p Type0)
    HELLO>CQ  UI  pid=F0
    text  hello world

  frame 1  52 bytes  via qpsk3600  (il2p+crc ok, 1 byte(s) FEC-corrected, -12 Hz off centre, il2p Type0)
    Q0AAA>TEST  UI  pid=F0
    text  NinoTNC QPSK mode 5/9 fixed-point TX
```

The mode 5 "1 byte FEC-corrected, -12 Hz off centre" diagnostic also
appears when pdn's own float `QpskModulator` generates the same Type 0
bit stream at 57600 Hz; it is not unique to the fixed-point engine.
The mode 8/10/11 hello WAVs decoded as `bpsk300`, `bpsk1200` and
`qpsk2400` respectively with IL2P+CRC ok and text `hello world`.
Linear-resampled 48 kHz copies decoded identically. On-air
interoperability with a stock NinoTNC remains to be checked on the wired
bench.

Occupied bandwidth (ITU 99% definition, Welch Hann 4096-point FFT, 50%
overlap, first burst excluding lead/tail):

| Mode | Rate | Bin | 99% OBW | Edges | RMS | Crest |
|---|---|---|---|---|---|---|
| 9 (50 ms default) | 57600 Hz | 14.0625 Hz | 351.56 Hz | 1321.88 to 1673.44 Hz | 0.340 FS | 6.66 dB |
| 5 (50 ms default) | 57600 Hz | 14.0625 Hz | 1968.75 Hz | 675.00 to 2643.75 Hz | 0.305 FS | 7.51 dB |
| 5 (300 ms run) | 57600 Hz | 14.0625 Hz | 1870.31 Hz | 717.19 to 2587.50 Hz | 0.307 FS | 7.43 dB |
| 8 (50 ms default) | 57600 Hz | 14.0625 Hz | 351.56 Hz | 1321.88 to 1673.44 Hz | 0.354 FS | 6.95 dB |
| 10 (50 ms default) | 57600 Hz | 14.0625 Hz | 1392.19 Hz | 801.56 to 2193.75 Hz | 0.354 FS | 6.92 dB |
| 11 (50 ms default) | 57600 Hz | 14.0625 Hz | 1378.12 Hz | 801.56 to 2179.69 Hz | 0.341 FS | 6.65 dB |

Mode 9 matches pdn's 351.6 Hz reference and is 148 Hz inside the 500 Hz
chunk limit. Mode 5 measures about 1.87 to 1.97 kHz depending on preamble
length and frame, inside the 1.8 to 2.0 kHz target and far inside a
12.5 kHz FM channel. Residual against pdn's float modulator for the same
bit streams is -52.3 dB RMS (mode 9) and -48.0 dB (mode 5) after optimal
gain alignment, mostly from the 10-bit carrier sine table.

## C4FSK host validation

Generated with `make c4fsk-wav` (57600 Hz, 16-bit mono, 500 ms lead-in,
20 ms post-burst silence, default 50 ms TXDELAY, 57-tap Hann-windowed
sinc pulse shaping with 57-zero flush):

| Mode | Frame | Stream bytes | Symbols | Preamble | Audio samples / airtime | Peak | Host 99% OBW (edges) | RMS / crest |
|---|---|---:|---:|---:|---:|---:|---|---|
| 3 | `HELLO>CQ: hello world` | 126 | 504 | 60 bytes / 480 bits | 6105 / 0.106 s | 0.979 FS | 2840.62 Hz (196.88..3037.50 Hz) | 0.612 FS / 4.12 dB |
| 1 | `HELLO>CQ: hello world` | 186 | 744 | 120 bytes / 960 bits | 4521 / 0.078 s | 0.974 FS | 5498.44 Hz (450.00..5948.44 Hz) | 0.638 FS / 3.69 dB |

`pdn-decode --modes c4fsk9600,c4fsk19200` on these 57600 Hz WAVs:

```
  frame 1  27 bytes  via c4fsk9600  (il2p+crc ok, il2p Type0)
    HELLO>CQ  UI  pid=F0
    text  hello world

  frame 1  27 bytes  via c4fsk19200  (il2p+crc ok, il2p Type0)
    HELLO>CQ  UI  pid=F0
    text  hello world
```

The fixed-point C4FSK receiver decoded pdn-generated 48 kHz WAVs after
Kaiser-sinc resampling to 57600 Hz (one 27-byte `hello world` frame,
mode 3 and mode 1, 0 RS/CRC/format failures), the committed 57.6 kHz
raw fixtures (`tests/fixtures/c4fsk_mode3_pdn_57k6.raw` 19161 samples
and `c4fsk_mode1_pdn_57k6.raw` 17961 samples), and pdn's
`samples/demo/04-c4fsk9600-ax25-ui.wav` (one 75-byte frame, 0
failures). Ad-hoc host sweeps on the pdn 57.6 kHz recordings decoded
+/-2000 ppm sample-clock error for both modes, and amplitude 0.2 FS
with sigma 1000 counts noise 5/5 seeds for mode 3 and 3/5 for mode 1
(1.0 FS with sigma 2000 counts 5/5 both). These sweeps are indicative,
not committed CI tests; the committed test uses conservative ranges.

## PSK RX host validation

`tools/qpsk_rx_fixtures.py` resamples the pdn-soundmodem fixture WAVs
(48 kHz or 12 kHz) to the receiver's 57600 Hz input using a band-limited
Kaiser-windowed sinc interpolator and runs `qpsk_rx_decode`:

| Fixture | Mode | Decoded | RS/CRC/format failures | Tracked offset | Result |
|---|---:|---:|---:|---:|---|
| `pdn/pdn-mode09-qpsk600-50ms-48k.wav` | 9 | 10/10 | 0/0/0 | -0.05 Hz | PASS |
| `pdn/pdn-mode05-qpsk3600-50ms-48k.wav` | 5 | 10/10 | 0/0/0 | -0.12 Hz | PASS |
| `pdn/pdn-mode08-bpsk300-50ms-48k.wav` | 8 | 10/10 | 0/0/0 | 0.00 Hz | PASS |
| `pdn/pdn-mode10-bpsk1200-50ms-48k.wav` | 10 | 10/10 | 0/0/0 | 0.02 Hz | PASS |
| `pdn/pdn-mode11-qpsk2400-50ms-48k.wav` | 11 | 10/10 | 0/0/0 | 0.03 Hz | PASS |
| `qtsm/qtsm-qpsk600.wav` | 9 | 10/10 | 0/0/0 | +0.31 Hz | PASS |
| `qtsm/qtsm-qpsk3600.wav` | 5 | 10/10 | 0/0/0 | +7.01 Hz | PASS |
| `qtsm/qtsm-bpsk300.wav` | 8 | 10/10 | 0/0/0 | 0.00 Hz | PASS |
| `qtsm/qtsm-bpsk1200.wav` | 10 | 10/10 | 0/0/0 | 0.00 Hz | PASS |
| `qtsm/qtsm-qpsk2400-v26a.wav` | 11 | 8/8 | 0/0/0 | +2.56 Hz | PASS |
| `ninotnc/qpsk600.wav` | 9 | 6/6 | 0/0/0 | +0.34 Hz | PASS |
| `ninotnc/qpsk3600.wav` | 5 | 3/3 | 1/0/0 | -3.50 Hz | PASS |
| `ninotnc/bpsk300.wav` | 8 | 6/6 | 0/0/0 | +0.22 Hz | PASS |
| `ninotnc/bpsk1200.wav` | 10 | 6/6 | 0/0/0 | +1.41 Hz | PASS |
| `ninotnc/qpsk2400.wav` | 11 | 8/8 | 0/0/0 | +5.23 Hz | PASS |
| `demo/03-qpsk3600-ax25-ui.wav` | 5 | 1/1 | 0/0/0 | -0.23 Hz | PASS |
| `offair/2026-08-21/packet-24738.wav` | 9 | 0/1 | 1/0/0 | +0.80 Hz | XFAIL |

The off-air TARPN beacon is a known single-branch limit: after a clean
header decode its payload block has 10 wrong bytes against the 8-byte RS
limit, matching a float single-branch/single-phase receiver. pdn corrects
6 bytes using a 9-branch frequency bank and 7 timing phases, which are
out of scope for the dsPIC budget here.

Synthetic sweeps:

- Committed `tests/test_qpsk_rx.c` covers clean loopback for all five
  PSK modes, 0 and 50 ms TXDELAY, amplitudes 0.05 to 1.3 FS with
  clipping, DC offsets, mode 9 offsets -35 to +35 Hz, mode 5 offsets
  -100 to +100 Hz, mode 11 -100 to +100 Hz, mode 8 -50 to +50 Hz, mode
  10 -150 to +150 Hz, +/-500 and +/-1000 ppm clock error, three noise
  seeds at amplitude 0.2 FS with sigma 1000 counts, a 316-byte
  multi-block AX.25 frame (300-byte information field), reset after a
  damaged burst and a persistent weak 2190 Hz tone lead test for every
  mode.
- Ad-hoc host sweeps with the final receiver decoded mode 8 offsets to
  +/-70 Hz, mode 10 to +/-250 Hz and mode 11 to +/-140 Hz, and clock
  error to +/-2000 ppm for modes 10/11 and -1000/+2000 ppm for mode 8
  (the committed tests stay at the conservative ranges above). Tracked
  offset accuracy in the committed new-mode tests uses wider tolerances
  than the old modes (up to 15 Hz for mode 10 near +/-150 Hz).
- Ad-hoc host analysis (not a committed test script) additionally
  observed: tracked offset error within about 3 Hz (mode 9) and 4 Hz
  (mode 5); noise at amplitude 0.2 FS decoding mode 9 with 5/5 seeds up
  to sigma 3000 counts and 3/3 up to 6000, and mode 5 5/5 up to 2000,
  4/5 at 2500 and 1/5 at 3000; and combined offset/noise (+/-30 Hz mode
  9, +/-60 Hz mode 5 at sigma 1500 counts) decoding both modes. Treat
  these as indicative rather than reproducible CI coverage.

## GFSK and AFSK modes 0, 2, 4, 7, 12 and 14 host validation

Generated with `make afsk-wav` and `make gfsk-wav` (57600 Hz, 16-bit mono,
500 ms lead-in, 20 ms post-burst silence, default 50 ms TXDELAY, `hello`
frame; active burst measurements from Welch Hann 4096-point FFT, 50%
overlap):

| Mode | Waveform | Bits | Audio samples / TI ticks | Peak | RMS / crest | Host 99% OBW |
|---|---|---:|---:|---:|---|---:|
| 0 | 9600 GFSK AX.25, NRZI + G3RUH, 57-tap LPF | 728 | 4425 / 0.077 s | 0.786 FS | 0.459 FS / 4.68 dB | 5540.6 Hz |
| 2 | 9600 GFSK IL2P+CRC, 57-tap LPF | 1000 | 6057 / 0.105 s | 0.767 FS | 0.416 FS / 5.31 dB | 4640.6 Hz |
| 4 | 4800 GFSK IL2P+CRC, 57-tap LPF | 760 | 9177 / 0.159 s | 0.800 FS | 0.504 FS / 4.01 dB | 2840.6 Hz |
| 7 | 1200 Bell 202 AFSK IL2P+CRC | 580 | 27840 / 0.483 s | 1.000 FS | 0.707 FS / 3.01 dB | 2404.7 Hz |
| 12 | 300 baud AFSK AX.25, linear-phase TX | 272 | 54016 / 0.938 s | 0.799 FS | 0.500 FS / 4.07 dB | 337.5 Hz |
| 14 | 300 baud AFSK IL2P+CRC, linear-phase TX | 536 | 104704 / 1.818 s | 0.803 FS | 0.503 FS / 4.06 dB | 337.5 Hz |

`pdn-decode` on these 57600 Hz WAVs decoded all six as `fsk9600`,
`fsk9600-il2p`, `fsk4800-il2p`, `afsk1200-il2p`, `afsk300` and
`afsk300-il2pc` respectively, each with `hello world` and valid
FCS/IL2P+CRC. The mode 12/14 linear-phase complex-baseband path replaced
an earlier two-biquad IIR band-pass: the IIR met the bandwidth target and
pdn decoded it, but stock NinoTNC RX rejected mode 12, so the shipped
path uses a 97-tap baseband FIR, 16-phase linear-phase interpolation and
1700 Hz carrier mix. The host 99% OBW of 337.5 Hz sits inside the 500 Hz
HF limit and close to the stock 328 Hz captures; GFSK baseband widths are
5540.6 Hz (mode 0), 4640.6 Hz (mode 2) and 2840.6 Hz (mode 4).

Committed host fixtures decode as follows:

| Fixture | Mode | Decoded | Result |
|---|---:|---:|---|
| `tests/fixtures/afsk_mode7_stock_57k6.raw` | 7 | 1 frame, 56 bytes (`BENCH afsk1200-il2p`) | PASS |
| `tests/fixtures/afsk_mode12_stock_57k6.raw` | 12 | 1 frame, 56 bytes (`BENCH afsk300`) | PASS |
| `tests/fixtures/afsk_mode14_stock_57k6.raw` | 14 | 1 frame, 56 bytes (`BENCH afsk300-il2pc`) | PASS |
| `tests/fixtures/gfsk_mode0_pdn_57k6.raw` | 0 | 1 frame, 26 bytes | PASS |
| `tests/fixtures/gfsk_mode2_pdn_57k6.raw` | 2 | 1 frame, 26 bytes | PASS |
| `tests/fixtures/gfsk_mode4_pdn_57k6.raw` | 4 | 1 frame, 26 bytes | PASS |

The AFSK stock fixtures are the first bursts of the physical NinoTNC v3.44
recordings in pdn-soundmodem (`samples/ninotnc/`), resampled
band-limited from 48 kHz to 57.6 kHz. The GFSK fixtures are first bursts
from pdn's 48 kHz mode 0/2/4 reference WAVs.

Host tests cover clean loopback for every mode, 5% and 30% TX amplitude
paths, +/-300 (AFSK) and +/-500 (GFSK) DC offsets, mode 0's 10 ms flags
floor, zero TXDELAY for the IL2P modes and AFSK modes, long 300-byte
frames (single and multi-block IL2P), and two bursts separated by a gap.
The first receiver implementation failed the 5% AFSK tests and low-level
gain sweeps because a negative-shift peak update rounded to -1 count per
sample at small amplitudes; symmetric Q15 rounding fixed the peak
trackers, and all gain/DC tests now pass. State sizes are 2744 bytes
(AFSK RX), 848 bytes (AFSK TX), 1712 bytes (GFSK RX) and 272 bytes (GFSK
TX) on the host.

Deterministic sim30 full-burst receiver cycles for the six new modes
(1024-sample chunks, one decoded frame each, 1152 cycles/sample budget):

| Mode | Samples | Chunks | Total cycles | Avg cycles/sample | Worst chunk cycles/sample | Budget used |
|---|---:|---:|---:|---:|---:|---:|
| 0 | 34377 | 34 | 20021677 | 582.4 | 593.4 | 51.5% |
| 2 | 36009 | 36 | 22879026 | 635.4 | 647.0 | 56.2% |
| 4 | 39129 | 39 | 19202132 | 490.7 | 495.9 | 43.0% |
| 7 | 57792 | 57 | 19430486 | 336.2 | 349.1 | 30.3% |
| 12 | 83968 | 82 | 22160893 | 263.9 | 265.9 | 23.1% |
| 14 | 134656 | 132 | 36287091 | 269.5 | 289.4 | 25.1% |

## Hardware bench record

Date: 2026-12-20. Board: NinoTNC N9600A4r2 on `pi@radio3`,
`/dev/ttyACM0` (MCP2221A USB-UART). Before flashing it ran stock firmware
3.44 (`GETVER` returned `c0 e0 33 2e 34 34 c0`; `GETALL` reported
`BrdSwchMod:040F0002`, `FirmwareVr:3.44`), confirming the 256GP
dsPIC33EP256GP502 and board revision 04. The unrelated `/dev/ttyUSB0`
CP2102 was not touched.

Firmware images are built from source with `make images`; CI builds and
verifies every image and publishes them as GitHub release assets rather
than committing binaries to the repository.

The C4FSK images are 42460 application bytes, XC16 reports 31362 bytes
program memory, 19694 bytes static data and 8978 bytes stack headroom.
The PSK images report 65805 bytes program memory for mode 5, 65790 for
mode 9, 65775 for mode 11, 56607 for mode 8 and 56613 for mode 10, with
20792 bytes static data and 7880 bytes stack headroom for modes 5/9/11
and 20580 bytes static data and 8092 bytes stack headroom for modes 8/10.
The PSK and C4FSK images include the full-width matched-filter tables and
the dsPIC DSP FIR helper added by the receiver optimisation pass. The
OFDM image was rebuilt for the bounded 192-198 codec, complex
cyclic-prefix search, adaptive format selection, station negotiation and
operator controls: 68184 bytes program memory, 25008 bytes static data
and 3664 bytes stack headroom.
The GFSK/AFSK images report: mode 0 32832 program / 19612 static / 9060
stack; modes 2 and 4 32886/32898 program, 20196 static, 8476 stack; mode
7 42090 program / 21816 static / 6856 stack; mode 12 42072 program /
21232 static / 7440 stack; mode 14 42129 program / 21816 static / 6856
stack (XC16 map bytes). All fifteen 256GP images and the 512GP image build from source with
`make images`; CI verifies each built image and publishes them as release
assets.

### Flashing

- The legacy path (`ninotnc_flash.py --legacy`: drain, GETALL flush,
  `C0 0D 37 C0`, bootloader `K`, `V` -> `d`, line transfer) worked and
  remains the stock-compatible recovery route.
- Native `ENTER_BOOTLOADER` reflash and legacy `C0 0D 37 C0` recovery
  reflash were verified from running custom firmware, using the stock
  bootloader protocol (`V` -> `d` for 256GP).
- On several native entries the bootloader ready `K` was not seen by the
  host. The flasher falls back to probing `V`; a real bootloader answered
  `d` and the transfer completed. The fallback has a regression test in
  `tests/test_ninotnc_host.py`.
- The mode 9 v0.4.0 image (5761 lines) was natively reflashed with
  `ENTER_BOOTLOADER` (5761/5761 lines, bootloader `d`).
- Restoring stock v3.44 end to end was later verified on hardware (see
  the stock baseline sections below and the web flasher record).
- The AFSK audio waveform and receive path were first verified in host
  simulation (1047 checks; `make direwolf-test` decodes the generated
  AFSK hello WAV); hardware USB audio interface validation followed in
  the all-mode pass below.

### Mode 9 v0.4.0 protocol checks

On the mode 9 v0.4.0 image on `pi@radio3`:

- `info` returned protocol 2, firmware 0.4.0, max frame 640, max
  datagram 512, clock 57604 Hz, capabilities `0x0000070e`
  (ExactTransmitted, Cancel, ChannelBusy, Congestion, Occupancy,
  ExpeditedFirstSlot) and protocol features `0x00000007` (metadata,
  management_config, profile_extensions).
- `status` returned 22 metadata items including `0x0200 rx_freq_offset`
  and `0x0300..0x0303` timing settings; `send-hello` returned
  `TRANSMITTED ... format=9 rate_bps=600 airtime_ticks=55873`.
- A custom protocol byte `0xCC` frame was accepted and transmitted
  (`TRANSMITTED ... burst=3 ... airtime_ticks=58945` for a 29-byte AX.25
  frame plus the 2-byte profile wrapper; 292 symbols + 15 tail symbols,
  * 192 + 1). The wrapped over-air frame was not decoded on hardware
  because no receiver/loopback is attached; host tests cover layout and
  the firmware compiles the wrap/unwrap path.
- Lifetime/reconnect check: after accepting a 0xCC send (tag 0x55)
  without waiting for its outcome, a second `handshake()` emitted
  synthetic `DROPPED(LinkClosed)` for 0x55 and `CLOSED`, then completed
  protocol 2 `HELLO`/`HELLO_ACK`; a fresh send, `config` (management
  feature) and `close_session` (closed event observed) all worked.
- `tools/bench_exercise.py` passed the identity, snapshot, TooLarge and
  QueueFull, congestion, cancel and close ordering checks with the
  accepted-datagram outcome invariant satisfied.
- The mode 5 and mule images were built and host-tested but not
  separately re-flashed on hardware; they share the host layer exercised
  on mode 9.

### C4FSK mode 3 and 1 hardware checks

The final mode 3 and mode 1 v0.4.0 images were built, verified and
flashed on `pi@radio3` through the native bootloader path (3532 lines
each, final hashes above):

- `status` reported 21 metadata items on both images: mode name
  `9600 C4FSK IL2P+CRC (NinoTNC mode 3)` / `19200 C4FSK IL2P+CRC
  (NinoTNC mode 1)`, modulation `C4FSK 4800 Bd` / `C4FSK 9600 Bd`,
  framing `IL2P+CRC`, rates 9600/4800 and 19200/9600, carrier 0,
  occupied bandwidth 10000 / 20000 Hz, mode number 3 / 1, max datagram
  512, and timing keys `tx_keyup_ms` 0, `tx_preamble_ms` 50,
  `tx_tail_ms` 20, `tx_preamble_bits` 480 / 960. `0x0200` was absent.
- `send-hello` (`HELLO>CQ: hello world`, 27-byte AX.25 UI frame,
  protocol 0) reported `TRANSMITTED` airtime 6105 ticks (mode 3) and
  4521 ticks (mode 1), matching the host engine sample counts. Earlier
  unoptimised C4FSK TX builds overran the Timer3 ISR (the hardware
  capture preamble tone came out near 1830/3690 Hz instead of
  2400/4800 Hz); moving the FIR to 16x16 products and removing division
  from the sample path restored exact burst timing and frequencies.
- Capture-only USB microphone recordings (48 kHz, uncalibrated) of the
  final bursts decoded with `pdn-decode` as `c4fsk9600` and
  `c4fsk19200` (IL2P+CRC ok, `hello world`) and with the fixed-point
  firmware receiver after Kaiser-sinc resampling to 57600 Hz (one
  27-byte frame, 0 failures). Active captured burst lengths were
  0.1125 s and 0.0856 s including analog/filter tails; dominant
  preamble tones measured 2400 Hz and 4800 Hz. Active-segment levels
  through the microphone path were RMS 1490 LSB (-26.8 dBFS) / peak
  2789 LSB / crest 5.4 dB for mode 3 and 1401 LSB (-27.4 dBFS) / peak
  2358 LSB / crest 4.5 dB for mode 1; active-segment 99% OBW measured
  3129 Hz (140.6..3269.5 Hz) for mode 3 and 6316 Hz (187.5..6503.9 Hz)
  for mode 1. The capture path is uncalibrated and not a substitute for
  ADC audio injection or calibrated deviation measurements.

### Not yet verified on hardware

- Receive audio path and over-the-air AFSK or QPSK decode: no sound card
  or radio is attached to the bench board. RX validation is host-only
  until a closed loop is wired.
- Reconciliation of non-zero protocol wrapper decode over the air and
  end-to-end between two v0.4.0 boards.
- Stock NinoTNC v3.44 interoperability in either direction.
- Restoring stock firmware end to end.
- PTT electrical timing, PWM spectrum, Bessel filter response, 8-bit PWM
  quantisation and deviation calibration.
- Measured QPSK RX CPU load and TX+RX coexistence on the target.


### OFDM-FM format 192 interoperability validation

Host-side interoperability with `M0LTE.OfdmFm` was validated on 2026-12-20
for the fixed standard format 192 (band 6 rung 0: 1500 Hz top, 56
carriers, BPSK payload, rate 0.2, `UpTo1500Hz` opening of 6 training and 3
header symbols, 32 payload symbols):

- **Transmit waveform decoded by the reference implementation.** The C
  encoder generated a 12 kHz waveform for sender 1, destination 0, burst 1,
  from key `3ccb0a96` (`M0LTE`), to/for key `b97c7fb1` (`G9XYZ`), protocol
  `0xF0`, datagram `hello world`. After 4x resampling to the 48 kHz
  representation (`512`-point/12 kHz symbols equivalent to `2048`-point/
  48 kHz), `M0LTE.OfdmFm` `BurstFinder`, `HeaderReader` and
  `PayloadReceiver` decoded it: header version 0, kind Data, sender 1,
  destination 0, format 192, payload symbols 32, burst 1, header code
  converged, payload `Accepted` with all blocks satisfied and check passed,
  From item key `3ccb0a96` protocol `0xF0` count 1, For item key
  `b97c7fb1`, datagram `hello world`. A to-one burst (destination 1, burst
  5, prelude plus extension block, protocol `0x42`, `to one`) also passed
  the reference payload check and unpacked with the expected datagram.
- **Reference bit vectors.** `tests/test_ofdm.c` checks the packed header
  code bits and 352 payload information bits against vectors generated by
  `M0LTE.OfdmFm`; both match byte for byte, as do the LinkAddress CRC-32
  keys. The encoded codeword was also accepted by the reference LDPC
  decoder as part of the waveform check.
- **Reference waveform decoded by this receiver.** A 48 kHz format 192
  waveform rendered by `M0LTE.OfdmFm` (same sender/destination/keys/
  protocol/datagram, 32 payload symbols, two-symbol lead-in) was decimated
  exactly to the equivalent 12 kHz representation and committed as
  `tests/fixtures/m0_ref_hello_12k.raw`. The firmware receiver decoded it
  with From key, For key, protocol `0xF0`, addressing
  `ForAddressNotYetLocated`, destination `0`, and datagram `hello world`,
  matching the source burst. The receiver also decodes its own transmitter
  output, leading sample offsets, 6 dB attenuation and deterministic noise
  tests, and rejects malformed or oversized host frames.
- **Codec structure.** Header CRC-16 (0x1021), header LDPC code (Z=9, 34
  rows, 336 coded bits), payload scrambler (x^31 + x^28 + 1, seed from
  sender/destination/burst), CRC-32 (0x04C11DB7), payload LDPC block
  (352 info bits to 1792 coded bits, Z=16, 92 rows, shortened 32), and the
  Fisher-Yates interleaver follow the reference tables and algorithm.
  Receiver demodulation uses a single timing assumption, channel estimate
  and carrier frequency offset from the six training symbols (CORDIC phase
  step and de-rotation of header/payload symbols, with sliding-sum
  cyclic-prefix search), int8 layered normalised min-sum LDPC decoding (up
  to 30 iterations), and the same header/payload parsing. The cyclic-prefix
  search correlates complex pairs using a quarter-wave half-difference, so
  the real-only correlation null near +/-5.86 Hz is gone. Host tests decode
  committed +5, +6, -6, +12 and -12 Hz carrier-offset fixtures at that
  stage; a sweep decoded continuously through +/-12 Hz (and +12.5 Hz)
  and +/-500 ppm sample-clock error. The later fractional-derotation and
  12-chunk DFT fallback extends acquisition through about +/-125 Hz, as
  recorded below.

### OFDM-FM bounded formats 192-198 and report/prelude validation

The OFDM mode layer was extended from fixed format 192 to the bounded
Z=16 subset of standard formats 192-198 (same 56 carriers and
`UpTo1500Hz` opening; formats 192-197 BPSK, 198 QPSK). The reference
`InfoBits` values are stored in a 40-entry table; shortening positions,
information positions, check-row count and the Fisher-Yates/LDPC
permutation are generated at run time from the shared Z=16 base tables.
The generated shortening, info-position and transmit-permutation arrays
match the previous committed format 192 tables byte for byte for all
eight sizes, and the previous format 192 tests, bit vectors and fixtures
still pass unchanged. Per-format maximum payload symbols keep all data
within one Z=16 block: 32 (192), 28 (193), 24 (194, 195), 20 (196), 16
(197, 198). Maximum payload room is 44 bytes (format 195, 24 symbols).

Host validation on 2026-12-20:

- Exhaustive valid-size roundtrips in `tests/test_ofdm.c` for every
  format and symbol count whose capacity holds the minimum to-everyone
  frame, plus auto-size and For-item cases for all seven formats (763
  checks before adding identification; 767 now). Invalid formats and
  oversized symbol counts are rejected.
- Reference-rendered 12 kHz fixtures generated with `M0LTE.OfdmFm` were
  committed and decoded by the firmware receiver: format 193 12 symbols
  (`m0_ref_fmt193_12k.raw`, `Hi!` from key `12345678`, protocol `0x33`),
  format 198 QPSK 8 symbols (`m0_ref_fmt198_8_12k.raw`, `QPSK` from key
  `01020304`, protocol `0xCC`), a report header (`m0_ref_report194_12k.raw`,
  sender 5, destination 6, recommended 194, failed/query/not-held set),
  a to-one data burst with prelude (`m0_ref_prelude194_12k.raw`, sender 7,
  destination 9, report wanted, recommendation 195, `Hi!` from key
  `3ccb0a96`), and an identification burst (`m0_ref_ident192_12k.raw`,
  sender 8, callsign `M0LTE-1`, capability `0x0123`).
- The C packet encoder was decoded by the `M0LTE.OfdmFm` reference
  `BurstFinder`/`HeaderReader`/`PayloadReceiver` for every format 192-198
  (10-byte datagram `Hello OFDM`, all blocks satisfied, CRC check passed,
  From/protocol/datagram correct), and for a format 194 prelude burst
  (report wanted, recommendation 196, capability `0x0123`, protocol
  `0xF0`) and a format 194 report burst (recommended 194, failed, query
  and not-held flags all set). The C encoder was run at 12 kHz and
  band-limited resampled 4x for the 48 kHz reference decoder.
- The preceding OFDM v0.6.0 build (5173 hex lines, 68344 application
  bytes, SHA-256
  `3c9aa2fe4b53c78c69344f4854f91a3fc647e38f121635a8db273b9a98cefa0a`)
  was flashed on `pi@radio3` through the native path. That build's
  `status` reported 19 metadata items with the fixed format 192 host TX
  description, capabilities `0x0000070e` and mode number 0. The capture-only microphone
  rig recorded the same 23-byte `QSO` For burst (airtime 108979 ticks) and
  two back-to-back Everyone bursts (12 and 18 bytes, airtime 78566 and
  88703 ticks); the rebuilt firmware receiver decoded all three frames and
  their protocol/address fields from the capture. Report and
  identification callbacks are in the codec only; the host interface still
  advertises `Adaptive=false` and does not emit path-report events, and
  station-number negotiation/lone-report scheduling remains unimplemented.

### Earlier OFDM-FM v0.6.0 image

The earlier single-mode image (first-contact format 192, bounded
adaptive selection over formats 192-198, station negotiation and
operator controls) was built by `MODE=ofdm` (6623 hex lines, 91556
application bytes in the hex, 68184 bytes program memory, 25008 bytes
static data and 3664 bytes stack headroom per the linker map); the
final build with host adaptive contract and extended CFO range is
recorded in the last OFDM validation section below. The earlier 5173-line
build of the same version was flashed on `pi@radio3` from v0.5.0 through
the web flasher core and stock bootloader; the earlier pre-multiformat
build of the same version had 7360 hex lines and 77025 bytes program
memory:

- `info` returned firmware 0.6.0, max datagram 23 bytes, capabilities
  `0x0000070e` and protocol features `0x00000007`.
- `status` returned 20 metadata items: mode name `OFDM-FM adaptive
  192-198 (56 BPSK/QPSK)`, modulation `OFDM-FM 56 BPSK/QPSK`, framing
  `M0LTE.OfdmFm formats 192-198`, rate 1273 bit/s (first-contact raw
  coded rate), occupied bandwidth limit 1500 Hz, max datagram 23 bytes,
  NinoTNC mode number 0, `0x0109 tx_format_cap` from RV2, and timing
  settings without PSK preamble keys.
- `send-hello` (27-byte AX.25 frame) returned `TooLarge` as expected for
  the 32-symbol maximum payload with a For item (23-byte datagram cap);
  a 10-byte custom protocol `0xCC` send to `QSO` from `M0LTE` was accepted
  and reported `Transmitted ... format=192 rate_bps=1273
  airtime_ticks=108979` (43 symbols of 528 samples at 12 kHz, resampled
  24/5 to the 57.604 kHz board clock, about 1.892 s). Shorter datagrams
  now select the shortest fitting payload of 4 to 32 symbols: 12 bytes to
  Everyone reported 78566 ticks (20 payload symbols, 31 total) and 18
  bytes reported 88703 ticks (24 payload symbols, 35 total).
- The board was left running the v0.6.0 image. A capture-only USB
  microphone rig was then attached to the board's audio output and the
  transmitter audio path was checked (see the bench audio capture section
  below). Hardware audio injection/ADC receive, bidirectional loopback,
  calibrated level measurements and over-air tests with `M0LTE.OfdmFm`
  remain pending a bidirectional audio interface. Payload bursts are
limited to the bounded Z=16 format/symbol caps by the stock RAM budget
(format 192 up to 32 symbols; shorter caps for formats 193-198); longer
or multi-block M0LTE bursts are not decoded yet.

The earlier v0.5.0 custom-format prototype (IL2P+CRC payload, two repeated
header symbols) was flashed and exercised before this format; it was
superseded by the format 192 codec and is not an interoperability target.

### Bench audio capture of OFDM-FM v0.6.0 (capture-only USB microphone)

On 2026-12-20 a hastily arranged capture-only USB microphone rig was
plugged into `pi@radio3` and wired to capture the NinoTNC audio output.
The device appeared as ALSA card 1, `Generic USB Microphone` (USB
2034:0105), capture only, 48 kHz stereo/mono S16_LE, microphone capture
gain 93% (+10.5 dB). Recordings were made with `arecord -D plughw:1,0 -f
S16_LE -r 48000 -c 1` while the v0.6.0 board transmitted through MHI.
Levels are relative to this microphone path and are not calibrated in
volts, deviation or FM deviation.

- Noise floor after removing the microphone's -131 LSB DC offset: AC RMS
  17.3 LSB (-65.5 dBFS). With the final PWM gain, captured OFDM burst AC
  RMS 1156 LSB (-29.1 dBFS), peak 2752 LSB (-21.5 dBFS), crest 7.5 dB;
  the waveform is peak-limited at its reference drive ceiling by the PWM
  scaling, while the microphone and capture do not clip.
- Burst 1, a 23-byte datagram to `QSO` with a For item (protocol `0xCC`),
  was recorded and decimated 4x from 48 kHz to the 12 kHz representation.
  The firmware receiver decoded it as from key `3ccb0a96`, for key
  `f2285d71`, protocol `0xCC`, addressing `ForAddressNotYetLocated`, all
  23 bytes. A trimmed 12 kHz copy of this capture is committed as
  `tests/fixtures/m0_bench_capture_12k.raw` and tested by
  `tests/test_ofdm.c`.
- Bursts 2 and 3, queued back to back to Everyone (protocols `0x11` and
  `0x22`, 12 and 18 bytes), were captured in one recording; with variable
  payload selection these are 20 and 24 payload symbols (31 and 35 total
  symbols, airtime ticks 78566 and 88703). Both the firmware receiver and
  the M0LTE.OfdmFm reference decoder recovered both bursts (reference
  headers symbols=20 and symbols=24, all blocks satisfied, check passed).
  Active audio spans measured 1.28 s and 1.46 s (expected 1.276 s and
  1.452 s) with a 105 ms gap between active portions (expected about
  110 ms from the MHI event tick difference, including the 88 ms silent
  lead).
- Variable payload lengths of 4 to 32 symbols are supported by the codec;
  tests cover shortest-size selection, reference bit vectors for 32
  symbols, a reference-rendered 12-symbol fixture
  (`tests/fixtures/m0_ref_var12_12k.raw`) and shifted copies at +5, +6,
  -6, +12 and -12 Hz
  (`tests/fixtures/m0_ref_var12_cfo5_12k.raw`,
  `m0_ref_var12_cfo6_12k.raw`, `m0_ref_var12_cfo_m6_12k.raw`,
  `m0_ref_var12_cfo12_12k.raw`, `m0_ref_var12_cfo_m12_12k.raw`).
  C-generated 12- and 16-symbol bursts were also decoded by the
  M0LTE.OfdmFm reference decoder.
- Per-symbol comparison against the expected gain-limited host format 192
  waveform gave correlation mean 0.989 (min 0.967, max 0.999), with aligned
  residual RMS 172.9 against 1143.2 signal RMS (16.4 dB SNR). The earlier
  gain-independent capture measured a timing drift of -171.6 ppm across
  the burst (about -0.09 samples per 528-sample symbol at 12 kHz, 3.7
  samples over the 41 active symbols), absorbed by the 16-sample cyclic
  prefix and decoded without tracking.
- Noise-subtracted 99% occupied bandwidth measured 1.39 kHz (edges about
  199 to 1594 Hz), down from 1.75 kHz before gain normalisation (edges to
  1945 Hz): the earlier width was largely PWM quantisation noise. No
  out-of-band signal or spurs stood above the microphone noise floor in
  this uncalibrated capture.

The USB microphone has no playback endpoint, so this checked the NinoTNC
transmitter audio path and receiver decode only. Injecting audio into the
NinoTNC ADC, host-to-modem audio receive testing and calibrated
voltage/deviation/spectrum measurements still need a bidirectional audio
interface.

### Mule, C4FSK, mode 5/9 and OFDM hardware captures (2026-12-20)

Each prebuilt single-mode image was flashed onto the same N9600A4r2 and
its standard `HELLO>CQ: hello world` burst (27-byte AX.25 UI frame, MHI
protocol byte 0) was captured through the same capture-only USB
microphone rig at 48 kHz while the board transmitted through MHI. The
mule, modes 9 and 5 and OFDM images decoded their captured burst:
`pdn-decode` read `afsk1200` (FCS ok) from the mule, `qpsk600` and
`qpsk3600` (IL2P+CRC ok) from modes 9 and 5, and the firmware OFDM
receiver read the v0.6.0 format 192 bursts. The final C4FSK mode 3 and
mode 1 captures described above are included in the table below and
decoded with both `pdn-decode` and the firmware C4FSK receiver.

Levels are relative to the uncalibrated microphone path. Noise floor AC
RMS was about 17 LSB (-65.7 dBFS) after removing the -131 LSB DC offset.
99% OBW was measured with the ITU definition, Welch Hann 4096-point FFT,
50% overlap at 48 kHz, active burst only (excluding lead/tail), with the
quiet noise PSD subtracted; the 11.72 Hz bin differs from the 14.06 Hz bin
used for the 57.6 kHz host WAVs above.

| Image / mode | MHI format | Decode | Burst AC RMS (dBFS) | Peak (LSB) | Crest | 99% OBW (edges) |
|---|---:|---|---:|---:|---:|---|
| Mule, 1200 AFSK | 6 | `afsk1200`, FCS ok | 1741 (-25.5) | 2562 | 3.4 dB | 2332 Hz (562.5..2894.5 Hz) |
| Mode 3, 9600 bit/s C4FSK | 3 | `c4fsk9600` + firmware RX, IL2P+CRC ok | 1490 (-26.8) | 2789 | 5.4 dB | 3129 Hz (140.6..3269.5 Hz) |
| Mode 1, 19200 bit/s C4FSK | 1 | `c4fsk19200` + firmware RX, IL2P+CRC ok | 1401 (-27.4) | 2358 | 4.5 dB | 6316 Hz (187.5..6503.9 Hz) |
| Mode 9, 600 bit/s QPSK | 9 | `qpsk600`, IL2P+CRC ok | 1086 (-29.6) | 2288 | 6.5 dB | 351.6 Hz (1324.2..1675.8 Hz) |
| Mode 5, 3600 bit/s QPSK | 5 | `qpsk3600`, IL2P+CRC ok | 950 (-30.8) | 2152 | 7.1 dB | 1980 Hz (644.5..2625.0 Hz) |
| OFDM-FM v0.6.0, format 192 | 192 | firmware OFDM receiver | 1156 (-29.1) | 2752 | 7.5 dB | 1394 Hz (199.2..1593.8 Hz) |

- **The 600 bit/s mode is mode 9, 300-baud QPSK, not BPSK.** Its
  measured 99% OBW is 351.6 Hz, matching the 351.56 Hz synthetic result
  in the table above and leaving 148 Hz inside the 500 Hz chunk
  requirement. NinoTNC's 300 bit/s BPSK mode 8 and 1200 bit/s BPSK mode
  10 are implemented as their own single-mode images; their host
  synthetic 99% OBW is 351.56 Hz and 1392.19 Hz respectively.
- Mode 5 measures 1980 Hz with the 4096-point FFT (1992 Hz before gain
  normalisation), consistent with the 1968.75 Hz synthetic result and well
  inside the 3 kHz FM voice-channel target. The mule measures 2332 Hz,
  with its Bell 202 tones and HDLC transitions inside a 3 kHz voice
  channel.
- These are the recaptured levels after the PWM gain normalisation below.
  Peaks now span 2152 to 2752 LSB (within about 2 dB) and RMS 950 to 1741
  LSB; the RMS spread is the modes' own crest-factor difference (3.4 dB
  mule, 6.5 to 7.1 dB QPSK, 7.5 dB peak-limited OFDM). Every captured
  burst still decoded and all OBWs stayed inside their limits.
- **New PSK modes 8, 10 and 11 hardware captures (2026-12-20).** The
  final v0.4.0 images for modes 8, 10 and 11 were built, verified and
  flashed on `pi@radio3` through the native bootloader path (5416, 5416
  and 6180 hex lines). Metadata reported the expected mode names,
  modulation, rates, carriers, bandwidth limits and mode numbers 8/10/11.
  Each standard `HELLO>CQ: hello world` burst was sent from MHI and
  captured with the same capture-only USB microphone rig: `TRANSMITTED`
  airtime ticks were 104448 (mode 8), 27840 (mode 10) and 16081 (mode
  11), matching the host engine sample counts exactly. Both
  `pdn-decode` (`bpsk300`, `bpsk1200`, `qpsk2400`) and the firmware PSK
  receiver decoded the captured frames with IL2P+CRC ok and `hello
  world`; mode 8/10 native-level microphone captures also exposed and now
  regress the weak-tone-lead burst-reset fix described in
  `docs/mode-8-10-11.md`. Receiver audio injection and closed-loop RX
  remain unverified because the microphone has no playback endpoint.
- **PWM transmit gain normalisation.** The earlier captures showed
  OFDM-FM about 15 dB below mode 9 and using only about 1.7% of the PWM
  range (peak deviation 33 counts). All modes now go through one
  `pwm_duty_scaled()` mapping clamped to a common peak deviation of 125
  counts around `BOARD_PWM_MID` = 128 (duty 3..253, two counts to each
  rail): mule gain 32252 Q15 maps the +/-127 sine table to +/-125 counts;
  QPSK gain 156 maps the qpsk_tx worst-case 0.8 int16 envelope (26214) to
  +/-125 counts; OFDM gain 2904 maps the format 192 reference drive (RMS
  -6.8 dBFS, 0.95 FS peak limit) so the peak limit is +/-125 counts, with
  larger peaks clipped as in the reference renderer. After rebuilding
  the images then in use, OFDM burst RMS rose from 153.5 to 1156 LSB (+17.5 dB),
  peak from 553 to 2752 LSB, crest from 11.1 to 7.5 dB, OBW from 1746 to
  1394 Hz and aligned SNR from 14.8 to 16.4 dB; mode 9 RMS rose from 870
  to 1086 LSB and peak from 1860 to 2288 LSB; mode 5 RMS from 760 to 950
  and peak from 1732 to 2152; mule RMS from 1384 to 1741 and peak from
  2038 to 2562. The prebuilt images and the bench-capture fixture were
  rebuilt from this source.
- The board was restored to `N9600A-ofdm-v0.6.0.hex` after the earlier
  mode 5/9 captures and answered `info` as firmware 0.6.0; it ran the
  mode 8/10/11 v0.4.0 images for their captures, then the final C4FSK
  mode 1 and mode 3 v0.4.0 images, and was finally reflashed with the
  rebuilt OFDM v0.6.0 bounded 192-198 codec image and the capture check
  above passed; it was left running that OFDM image.

### Bidirectional USB audio interface and OFDM receiver validation (2026-12-20)

A bidirectional USB audio interface replaced the capture-only microphone
on `pi@radio3`. It appears as ALSA card 1 `GeneralPlus USB Audio Device`
(`1b3f:2008`), mono 48 kHz capture and stereo 48 kHz playback. Mixer
controls checked and left as: `Auto Gain Control` off, `Mic Playback
Switch` off, `Mic Capture Volume` at 0 dB (raw value 8), `Speaker
Playback Volume` restored to its original 17 (-19.5 dB) after confirming
decode at that setting. No loudness or boost controls are present. The
speaker was temporarily at 30 (0 dB) for the amplitude and sample-clock
sweeps below.

The OFDM receiver fixes made for this interface and captured audio:

- **Real-time sample path:** the 57.6 kHz/12 kHz 5-sample boxcar
  decimation moved into the ADC ISR, so the 1024-entry receive ring
  holds 85 ms of 12 kHz audio rather than 17.8 ms of raw samples and
  covers header LDPC/permutation work without dropped samples between
  header and payload symbols. The ADC ISR does no receive work while
  transmitting so Timer3 PWM sample timing stays clean; its divide by 5
  uses a Q15 multiply-shift.
- **Search and lock:** cyclic-prefix scoring uses O(1) sliding sums over
  complex pairs whose quarter-wave half-difference removes the real-only
  +/-5.86 Hz null, with a minimum AC-energy gate, followed by a
  matched-filter preview of every fourth sample of the complex first
  training symbol (132 multiply-adds). This cuts false FFT attempts that
  previously starved the main loop. A slow DC blocker precedes the ring
  and a regression test adds +1000 LSB DC offset.
- **Symbol timing and phase:** each payload symbol estimates the residual
  affine carrier-phase error (constant plus linear timing slope) from
  hard decisions, applies the correction, and feeds the slope back as an
  integer FFT-window shift with matching carrier-rotation compensation
  for the next symbol. Bursts with sample-clock offsets in both
  directions and the long 43-symbol burst decode. Host tests now include
  DC offset, +/-500 ppm linear-resampled drift and +5/+-6/+-12 Hz carrier
  offset checks (792 OFDM checks total, all passing).

Hardware results with the preceding build (5173 hex lines, 68344
application bytes, 50775 bytes program memory, 23704 bytes static data,
4968 bytes stack headroom, SHA-256
`3c9aa2fe4b53c78c69344f4854f91a3fc647e38f121635a8db273b9a98cefa0a`):

- **Closed-loop playback to ADC:** playing the format 192 short `X`
  burst and the 43-symbol 23-byte For burst (`0123456789abcdefghijklm`,
  from key `3ccb0a96`, for key `f2285d71`, protocol `0xCC`) through
  `plughw:1,0` produced matching `RECEIVED` events. The long burst
  decoded repeatedly at both Speaker 0 dB and the restored -19.5 dB
  setting.
- **Amplitude sweep at Speaker 0 dB:** the short burst decoded from
  `0.020` through `0.500` of the 0.95 FS reference WAV amplitude; the
  `0.005` and `0.010` files did not decode and `0.350` passed on
  retest. These levels are uncalibrated digital WAV amplitudes.
- **Sample-clock sweep at Speaker 0 dB:** the short burst decoded for
  `s+0` through `s+2000` and `s-500`, `s-1000`; `s+2500`, `s+3000` and
  `s-1500` through `s-3000` did not decode.
- **Transmit capture and loopback:** an MHI-sent 43-symbol burst
  (`TX capture test 12345`, protocol `0xCC`, for `QSO`) was captured at
  48 kHz through the interface input. The `M0LTE.OfdmFm` reference
  decoder recovered the header and payload after resampling the capture
  by +500 to +1250 ppm (the interface clock is about 700 ppm off).
  Resampling the capture by +750 ppm, normalising to 0.25 FS and playing
  it back through the same interface into the TNC decoded the datagram,
  For key `f2285d71` and protocol `0xCC` in the firmware receiver,
  closing the transmit-capture-playback-receive loop.

The board was left running this final OFDM image with Speaker restored to
17 (-19.5 dB).

### OFDM cyclic-prefix frequency-offset fix (2026-12-20)

The real-only cyclic-prefix correlation is multiplied by
`cos(2*pi*f*512/fs)` under a carrier offset `f`, producing a null near
+/-5.86 Hz where the search missed valid bursts. The receiver now stores
the quarter-wave half-difference `q[m] = (x[m-1] - x[m+1]) / 2` for the
search window (overlaid on the mode-local LLR scratch during search, so
static data rose by only 12 bytes) and correlates the complex pairs.
Sliding updates subtract and add the leaving and entering complex products
in 32-bit fixed point; the magnitude uses a max-plus-3/8-min approximation
for the complex correlation ratio.

Host validation and image rebuild:

- Committed reference-derived 12 kHz fixtures for 1-byte format 192 `X`
  bursts at +5, +6, -6, +12 and -12 Hz all decode in `tests/test_ofdm.c`
  (809 checks). An ad-hoc sweep of the base fixture decoded continuously
  from -12 Hz through +12.5 Hz; offsets at -12.5 Hz and from +/-13 Hz
  outward still fail, consistent with half-subcarrier leakage and the
  training matched-filter bandwidth.
- The cyclic-prefix build of v0.6.0 (`MODE=ofdm`) had 5279 hex lines,
  70048 application bytes in the hex, 52053 bytes program memory, 23716
  bytes static data and 4956 bytes stack headroom per the XC16 map,
  SHA-256
  `3ab0e686b99f4d2fcc823e2bd4f4cb7943591a55b5977c54beccb7b97921b9c3`.
  It was flashed on `pi@radio3` `/dev/ttyACM0` through the native
  bootloader path (5279/5279 lines, bootloader version `d`) and reports
  the same 19 metadata items.
- Hardware check: 48 kHz WAVs carrying the short format 192 `X` bursts
  with +5, +6, -6, +12 and -12 Hz offsets were played at 0.8 FS peak
  through `plughw:1,0` into the TNC ADC at the restored Speaker 17
  (-19.5 dB), Mic Capture 0 dB, AGC off and Mic Playback off settings.
  All five produced matching `RECEIVED` events (protocol `0xF0`,
  `ToEveryone`, one byte `0x58`). The board was left running the rebuilt
  image with Speaker 17 (-19.5 dB); the unrelated `/dev/ttyUSB0` was not
  touched.

### OFDM adaptive format selection (2026-12-20)

Feasibility assessment and first mode-layer slice:

- **What is feasible on the 256GP:** formats 192-198 share the same
  56-carrier `UpTo1500Hz` opening and TX/RX code path, so selecting among
  them costs no new tables or buffers. A scalar training-SNR estimate
  (variance of the six training symbols around their per-carrier channel
  estimate, linear Q8 in `snr_q8`) is cheap enough in the existing
  channel finalization pass. Payload-only AWGN sweeps put format
  thresholds at about -12.5 to -9 dB sample SNR (192 most robust, 197/198
  least), but the shared opening/training path fails earlier around 0 to
  2 dB sample SNR; in AWGN every format therefore works whenever the
  opening does. Adaptive selection is still useful for shorter bursts
  and faster airtime (format 198 carries QPSK at 2545 raw coded bit/s
  against 1273 for BPSK), and failure reports and caps provide
  step-down/recovery. Full M0LTE per-carrier quality, peak-limit
  reconstruction, per-band path fitting, margin steering and drive
  adaptation would add substantial fixed-point cost and RAM for little
  gain in this bounded subset, and are left out.
- **Implemented mode-layer behaviour:** `firmware/src/modem/m0_adapt.c`
  keeps eight learned peers keyed by station number and host link-address
  CRC-32 key (key learned from each decoded From item). The receiver
  filters training SNR, recommends formats 192-198 with fixed thresholds,
  can raise immediately in the first three measurements or after a 30 s
  gap, otherwise requires two faster bursts, caps one rung below a failed
  format until two bursts decode, and tracks the recommendation last told.
  The sender obeys a fresh report (<30 s), ages reports one rung per 30 s
  with the slower of its own two-rung-slower estimate or the report as a
  floor, falls back to own estimation minus two rungs or format 192 when
  no report exists, sets `report_wanted`, and lowers after two/three
  silences. Decoded bursts addressed to this station carry prelude
  recommendations/report requests; header-readable payload failures call
  a new failure callback and both failure and requested reports are
  queued in two internal report slots and transmitted ahead of host data
  without a host `TRANSMITTED` event. Known destinations get to-one
  bursts with the selected format and prelude; unknown destinations stay
  on to-everyone plus For at first-contact format 192. The station number
  is the host identity CRC-32 modulo 63 plus one (1 before identity).
- **Host contract (first slice):** `Adaptive` remained false and
  Configured link state still reported format 192; `TRANSMITTED` reported
  the actual chosen format and raw wire rate (192-197: 1273, 198: 2545).
  Metadata strings described adaptive 192-198. Station-number clash
  handling, random selection and identification items, announcements,
  query retry/timeout scheduling, per-carrier/path reports and the host
  adaptive contract were open at that slice; the current build below
  implements the host adaptive contract.
- **Host tests (first slice):** `tests/test_adapt.c` added 71
  adaptive-rule checks and `tests/test_ofdm.c` grew to 802 checks with
  training SNR, link metadata (`from_key`, prelude flags) and failure
  callbacks on clean and corrupted-payload bursts; all host checks pass.
- **First adaptive build hardware check:** that build had 5803 hex
  lines, 78428 application bytes in the hex, 58338 bytes program memory,
  24000 bytes static data and 4672 bytes stack headroom, SHA-256
  `14422c57d573ccb18e43125975054f7ce744511766cb89e42778cd736b968192`.
  It was flashed through the native path on `pi@radio3` `/dev/ttyACM0`
  (5803/5803 lines, bootloader `d`, 19 metadata items). After reboot,
  setting identity `M0LTE` (station number 34 at that time), a 48 kHz
  injected WAV carrying a format 192 to-one burst from station 7 to 34
  with From key `b97c7fb1` (`G9XYZ`) and prelude recommendation 198
  decoded to `RECEIVED` protocol `0x42`, `ToThisStation`, four bytes
  `ADPT`. A host send from `M0LTE` to `G9XYZ` then produced
  `TRANSMITTED` tag 291, burst 1, format 198, rate 2545, airtime 58291
  ticks. A second injected format 198 burst from station 7 to 34 with a
  corrupted payload caused an internal report transmission with no host
  `RECEIVED` or `TRANSMITTED` event.

### OFDM station negotiation, queries and operator controls (2026-12-20)

Final bounded build additions and verification:

- **Station numbers, identification and Clash:** on host identity the
  station picks a random 1..63 number unseen as a sender in the last ten
  minutes and a nonzero 32-bit id; hearing its number from another sender
  or a Clash naming its number/id moves it at once with a new id. The
  receiver parses identification Station id (tag 1) and Clash (tag 2)
  items; a changed id resets that peer, marks its host addresses Gone
  and schedules a delayed (0..10 s) Clash burst unless cancelled by a
  heard Clash for the number. Identification bursts are due before own
  data/announcement transmissions when never sent or after 15 minutes;
  a lone report queues a due identification after it. Broadcast bursts
  whose For item matches a host From key queue an announcement data
  burst with From count 0.
- **Queries and LinkState:** data bursts with `report_wanted` await a
  header for 3 s plus twice airtime, then owe query report headers
  retried after 2, 4, 8, 16, 32 and 60 s (up to 1 s spread) until
  answered or given up after six; host traffic to that peer is held
  while a query is owed or outstanding. `LinkState` refreshes with the
  selected per-address format/raw rate and knowledge (FirstContact,
  OwnEstimate, Report or Configured) and Gone on peer reset.
- **Operator controls:** LEDs implement the roadmap scheme (OFDM DCD
  from locked/energy, double PKT pulse for report/identification/
  announcement, CRC pulse on header/payload failure plus second pulse
  when a failure report is queued, TX queue blink while internal work is
  held); RV2 on AN1 sets the maximum TX format 192..198 in seven
  hysteretic bands, sampled via discarded settling conversions only
  while transmitting or idle-quiet and reported at `0x0109`.
- **Tests:** `tests/test_adapt.c` is 113 checks and `tests/test_ofdm.c`
  is 809 checks (new Station id/Clash identification, announcement
  roundtrip, header-fail callback and SNR/link/failure callback checks);
  all host and image/Python tests pass.
- **Image and hardware check (this earlier build):** that image had 6623
  hex lines, 91556 application bytes in the hex, 68184 bytes program
  memory, 25008 bytes static data and 3664 bytes stack headroom, SHA-256
  `c2d26b62189a635d3cd201cfb51e8ee8d3fc980893fc3e99bcc73ee4a30b4cf7`.
  Flashed through the native path on `pi@radio3` `/dev/ttyACM0`
  (6623/6623 lines, bootloader `d`). `status` reports 20 metadata items
  with `tx_format_cap` (`0x0109`) stable at 192 from the bench RV2
  position, and host send to `G9XYZ` after an injected broadcast from
  station 7 (From key `b97c7fb1`, `RECEIVED` `ADPT`) transmitted at
  format 192, rate 1273, airtime 78566 ticks within that ceiling (the
  first own transmission also ran the due identification burst ahead of
  host data). An injected broadcast For burst for the host `M0LTE` key
  decoded as `ForAddressNotYetLocated` `PING` and extended the transmit
  busy window from about 1.05 s for a plain broadcast to about 2.66 s,
  consistent with the queued announcement burst. Two injected
  identification bursts from station 9 with different station ids
  produced an additional `CHANNEL_BUSY` true/false pair during the
  following 12 s wait, consistent with the delayed Clash burst. The
  board was left running this final image at Speaker 17 (-19.5 dB); the
  unrelated `/dev/ttyUSB0` was untouched.

### All-mode USB audio interface pass (2026-12-20)

All nine prebuilt images were reflashed in turn and exercised through the
bidirectional USB audio interface at card 1 (`GeneralPlus USB Audio
Device`), with `Auto Gain Control` off, `Mic Playback Switch` off, `Mic
Capture Volume` at 0 dB (raw 8) and `Speaker Playback Volume` at the
restored 17 (-19.5 dB).

- **Transmit capture:** for each image the MHI host sent the standard
  `HELLO>CQ: hello world` 27-byte AX.25 UI frame (protocol 0); for OFDM
  it sent the 23-byte For burst to `QSO` (protocol `0xCC`). A 4 s
  48 kHz capture through the interface input was decoded with the
  reference pdn-soundmodem `pdn-decode` (`afsk1200`, `c4fsk19200`,
  `c4fsk9600`, `qpsk3600`, `bpsk300`, `qpsk600`, `bpsk1200`,
  `qpsk2400`) or the M0LTE.OfdmFm reference decoder. All nine decoded
  `hello world` (or the OFDM payload). The interface input path inverts
  polarity; C4FSK baseband levels swap under inversion, so the mode 1/3
  captures decoded after sign inversion (AFSK, PSK and OFDM were
  unaffected).
- **Receive injection:** 48 kHz WAVs carrying the same frames, generated
  from the repository TX tools (OFDM from the validated format 192
  waveform), peak-normalised to 0.8 FS (OFDM 0.8 FS), were played
  through `plughw:1,0` into the TNC ADC while the MHI host watched for
  `RECEIVED`. Results:

| Mode | Image | TX capture reference decode | RX injection | Notes |
|---|---|---|---|---|
| Mule 1200 AFSK | native v0.4.0 | `afsk1200`, fcs ok | PASS, 27 bytes | no drops |
| Mode 9 QPSK 600 | mode9 v0.4.0 | `qpsk600`, il2p+crc ok | PASS, 27 bytes | no drops |
| Mode 8 BPSK 300 | mode8 v0.4.0 | `bpsk300`, il2p+crc ok | PASS, 27 bytes | no drops |
| Mode 1 C4FSK 19200 | mode1 v0.4.0 | `c4fsk19200`, il2p+crc ok (after inversion) | FAIL | real-time drop |
| Mode 3 C4FSK 9600 | mode3 v0.4.0 | `c4fsk9600`, il2p+crc ok (after inversion) | FAIL | 468 samples dropped during 0.125 s burst |
| Mode 5 QPSK 3600 | mode5 v0.4.0 | `qpsk3600`, il2p+crc ok | FAIL | receiver throughput ~38.6k of 57.6k samples/s, ~21k drops/s idle |
| Mode 10 BPSK 1200 | mode10 v0.4.0 | `bpsk1200`, il2p+crc ok | FAIL | shared PSK receiver throughput |
| Mode 11 QPSK 2400 | mode11 v0.4.0 | `qpsk2400`, il2p+crc ok | FAIL | shared PSK receiver throughput |
| OFDM-FM format 192 | ofdm v0.6.0 | reference decoder ok (0/500/750/1500 ppm resample) | PASS, short `X` and 43-symbol For burst | see timing notes above |

- **Cause of the five receive failures:** the fixed-point receivers
  decode the injected waveforms correctly offline (host `c4fsk_rx_decode`
  decoded the ADC loopback capture of mode 3 for all tested clock
  offsets), but the live board drops samples because the receiver work
  exceeds the 57.6 kHz real-time budget. A diagnostic mode 3 image showed
  zero idle drops and kept up with every sample until the active burst,
  when it dropped 468 samples while running the per-symbol decision and
  equaliser work. A diagnostic mode 5 image processed only about 38.6k
  of 57.6k samples/s even while idle, dropping about 21k samples/s; modes
  10 and 11 share that receiver and fail in the same way, while the
  300-baud modes 8 and 9 stay inside budget and pass. The C4FSK and PSK
  images need receiver optimisation or a different scheduling/ring
  strategy before live hardware RX works on those five modes.
- The board was restored to the final OFDM v0.6.0 image with Speaker at
  17 (-19.5 dB) after the pass.

### Stock v3.44 baseline and receiver optimisation (2026-12-20)

The board was flashed with the upstream stock NinoTNC v3.44 image
(`web/stock/N9600A-v3-44.hex`, SHA-256
`2df3405029bc349689d6ac91199b5ccc3ba80fca10a3a293f946c726f0fb94a9`) to
record the TX and RX baseline before the receiver optimisation work. The
SW1 mode nibble reads 15 (KISS `SETHW` mode), so stock modes were selected
over KISS with `0x06` command payload `mode + 16` (RAM-only, no flash
write) and `GETALL` (`0x0B` with payload `0x00`) verified the reported
mode byte and the `LostADCSmp` counter. Stock mode numbers line up with
this repository as: mule = 6, mode 1 = 1, mode 3 = 3, mode 5 = 5, mode 8
= 8, mode 9 = 9, mode 10 = 10, mode 11 = 11.

Stock TX baseline: sending the standard 27-byte `HELLO>CQ: hello world`
AX.25 UI frame over KISS in each stock mode (6, 1, 3, 5, 8, 9, 10, 11)
and capturing 48 kHz USB audio produced bursts that all decoded with the
reference decoders (`pdn-decode` modes `afsk1200`, `c4fsk19200` after
sign inversion, `c4fsk9600` after sign inversion, `qpsk3600`,
`bpsk300`, `qpsk600`, `bpsk1200`, `qpsk2400`). `LostADCSmp` stayed zero
on every stock TX run.

Stock RX baseline: the 48 kHz reference injections were played through
the USB interface into the TNC ADC with Speaker at 17 (-19.5 dB) and the
mixer at AGC off, Mic Playback off, Mic Capture 0 dB. Modes 6, 1, 3, 5,
8 and 10 decoded a single clean burst and reported `LostADCSmp` zero.
Modes 9 and 11 did not decode a single clean burst in this USB bench
setup; repeating the same burst decoded mode 9 on the third and fourth
copies and mode 11 on all four copies at Speaker 17 (and on later copies
at Speaker 30), still with `LostADCSmp` zero. The stock receiver
therefore established the baseline that all eight equivalent modes work
with no dropped ADC samples, while the USB interface bench exposed
single-burst acquisition sensitivity for modes 9 and 11.

Before optimisation, deterministic sim30 runs on representative
4000-sample slices at 57600 Hz measured 920 cycles/sample idle and 1437
active for mode 5, 1252 active for mode 10, 1104 active for mode 11, and
545 to 549 idle for C4FSK modes 1 and 3, against the 1152 cycles/sample
real-time budget. These matched the hardware failure pattern: the 300
baud PSK modes passed live RX, while modes 5, 10 and 11 overran the main
loop during active symbols and C4FSK modes 1 and 3 dropped samples during
the burst.

Receiver optimisation changes:

- Replaced the folded 49-tap/29-tap C RRC and C4FSK FIR loops with full
  97-tap and 57-tap coefficient tables in oldest-to-newest order and a
  small dsPIC DSP MAC helper (`firmware/src/modem/dsp_fir.s`) called from
  C through the XC16 build; host builds keep the portable C FIR. The
  helper sets the integer multiply mode bit in CORCON for the call and
  restores it on return.
- Removed the remaining 64-bit divisions from the symbol path. The
  Gardner timing ratio and the carrier-offset frequency scaling use
  scaled 32/16 divisions (two 18-cycle hardware divide steps on XC16) or
  power-of-two shifts; DCD and coherence calculations use shifted Q15
  normalisation and squared threshold comparisons instead of square
  roots and divisions.
- Replaced per-symbol normalisation divisions with scaled 32/16 hardware
  divisions, and removed the reference-magnitude divisions from the
  decision-feedback and BPSK carrier trackers by passing raw dot/cross
  products directly to CORDIC atan2. C4FSK uses one shared scaled divide
  for the NLMS step base per symbol instead of five per-tap divisions,
  plus one scaled divide for its envelope normaliser and the energy block
  average.
- Replaced the 257-entry quarter-wave sine table and per-sample
  quadrant switch with a 1024-entry Q15 sine table read directly, and
  unrolled the order-4 CIC integrator and comb state updates.

`make perf-test` runs the deterministic XC16 sim30 benchmark
(`tools/sim_perf.py`) that builds a harness for each receiver mode, feeds
the complete 57600 Hz `hello world` burst through it in 1024-sample
chunks, checks that the frame decodes, and counts exact dsPIC instruction
cycles. The simulator is not wall-clock bounded; the cycle counts below
are deterministic chip cycles. All seven optimised PSK/C4FSK modes decoded
one frame each; the six new GFSK/AFSK modes are in the table above.

| Mode | Samples | Chunks | Frames | Total cycles | Avg cycles/sample | Worst chunk cycles/sample | Budget used |
|---|---:|---:|---:|---:|---:|---:|---:|
| 1 | 34473 | 34 | 1 | 14384796 | 417.3 | 752.5 | 65.3% |
| 3 | 36057 | 36 | 1 | 14445171 | 400.6 | 552.6 | 48.0% |
| 5 | 41633 | 41 | 1 | 22654830 | 544.2 | 623.2 | 54.1% |
| 8 | 134400 | 132 | 1 | 36829030 | 274.0 | 299.7 | 26.0% |
| 9 | 85825 | 84 | 1 | 22965104 | 267.6 | 288.9 | 25.1% |
| 10 | 57792 | 57 | 1 | 25466205 | 440.7 | 490.8 | 42.6% |
| 11 | 46033 | 45 | 1 | 19844106 | 431.1 | 496.8 | 43.1% |

Every 1024-sample window stays below the 1152 cycles/sample budget at
the 57.604 kHz Timer3 rate, including the frame-end IL2P/RS work in the
chunk containing it.

Final hardware pass after optimisation: all nine final prebuilt images
(hashes in the table above) were flashed from stock through the legacy
bootloader path on `pi@radio3` `/dev/ttyACM0` and exercised through the
bidirectional USB interface with Speaker at 17 (-19.5 dB), AGC off, Mic
Playback off and Mic Capture 0 dB. Each image transmitted its standard
hello frame (OFDM the 23-byte For burst); all nine 48 kHz USB captures
decoded with the reference decoders (C4FSK captures after sign inversion)
and all nine live RX injections produced a matching `RECEIVED` event:
mule, modes 1, 3, 5, 8, 9, 10, 11 and OFDM. Modes 1 and 3 injections were
played with sign inversion to match the interface playback polarity, as
in the earlier capture path. The board was left running
`N9600A-ofdm-v0.6.0.hex`.

### GFSK and AFSK modes baseline and final pass (2026-12-20)

The board was flashed again with stock NinoTNC v3.44 (same SHA-256
`2df3405029bc349689d6ac91199b5ccc3ba80fca10a3a293f946c726f0fb94a9`) to
record the stock baseline for the six newly implemented modes. Stock
SW1 was 1111 (mode nibble 15); modes were selected over KISS `SETHW`
(`0x06` payload `mode + 16`, RAM-only) and `GETALL` verified the mode
byte, `PreamblCnt` and `LostADCSmp`. Observed stock `PreamblCnt` values
at 50 ms were 60 (modes 0/2), 30 (mode 4), 7 (mode 7), 1 (mode 12) and 1
(mode 14); `LostADCSmp` stayed zero in every stock RX and TX run.

- **Stock TX baseline:** the same 27-byte `HELLO>CQ: hello world` AX.25
  frame was sent over KISS in each of modes 0, 2, 4, 7, 12 and 14 and
  captured for 5.5 s at 48 kHz through the USB audio interface. All six
  captures decoded with `pdn-decode` (`fsk9600`, `fsk9600-il2p`,
  `fsk4800-il2p`, `afsk1200-il2p`, `afsk300`, `afsk300-il2pc`) and text
  `hello world`; no sign inversion was needed for these GFSK/AFSK
  captures.
- **Stock RX baseline:** the 48 kHz reference injections were played
  into the TNC ADC at Speaker 17 (-19.5 dB), AGC off, Mic Playback off
  and Mic Capture 0 dB. Modes 0, 2, 4 and 7 decoded a single burst and
  incremented their KISS packet counters with `LostADCSmp` zero. The
  two 300 baud AFSK modes exposed the same USB bench acquisition
  sensitivity seen earlier for modes 9/11: a single mode 12 or 14 burst
  did not decode at Speaker 17. With repeated bursts, mode 14 decoded
  three of four copies at Speaker 17 (and three of four at Speaker 30),
  while mode 12 needed Speaker 30 and longer warm-up: pdn's mode 12
  reference decoded copies 3 and 4 of four at Speaker 30, and a
  linear-phase prototype of the final waveform decoded four later copies
  of an eight-copy stream at Speaker 30. `LostADCSmp` remained zero throughout.
- **Final new-image hardware pass:** the six final prebuilt images
  (mode 0/2/4/7/12/14 v0.4.0 hashes above) were flashed from stock
  through the legacy bootloader path on `pi@radio3 /dev/ttyACM0` and
  each run through `mode_pass.py` over the USB audio interface. Every
  image raised a `TRANSMITTED` event and captured 4 s of 48 kHz audio:

  | Mode | Format / rate | Airtime ticks | Reference TX capture decode | Live RX injection |
  |---:|---|---:|---|---|
  | 0 | 0 / 9600 | 4425 | `fsk9600`, fcs ok | PASS, 27-byte hello |
  | 2 | 2 / 9600 | 6057 | `fsk9600-il2p`, il2p+crc ok | PASS, 27-byte hello |
  | 4 | 4 / 4800 | 9177 | `fsk4800-il2p`, il2p+crc ok | PASS, 27-byte hello |
  | 7 | 7 / 1200 | 27840 | `afsk1200-il2p`, il2p+crc ok | PASS, 27-byte hello |
  | 12 | 12 / 300 | 54016 | `afsk300`, fcs ok | PASS, 27-byte hello |
  | 14 | 14 / 300 | 104704 | `afsk300-il2pc`, il2p+crc ok | PASS, 27-byte hello |

  Each live injection was a single 48 kHz burst at Speaker 17 and produced
  one matching `RECEIVED` event with the 27-byte `HELLO>CQ: hello world`
  frame. Mode 14 metadata was checked over the host API: 21 items, mode
  name `300 AFSK IL2P+CRC (NinoTNC mode 14)`, carrier 1700 Hz, limit
  500 Hz, mode number 14, and `SET_CONFIG` preamble 50 -> 100 -> 50 ms
  reported `tx_preamble_bits` 16 -> 30 -> 16. The board was then restored
  to the final OFDM v0.6.0 image with Speaker 17 (-19.5 dB), Mic Capture
  0 dB, AGC off and Mic Playback off.

### OFDM adaptive host contract, CFO range and capacity (2026-12-20)

Final bounded OFDM build additions and verification:

- **Host adaptive contract:** the OFDM image advertises `Adaptive` in
  `HELLO_ACK` (`caps=0x0000070b` plus `Adaptive` = `0x0000070f`) and
  reports real per-address `LinkState` entries. An address whose station
  is not yet located reports `located=false`, no format/rate, FirstContact
  knowledge, to-everyone For room 23/25 and no path state unless forgotten
  (Gone plus PathState Gone). A located address reports selected format
  and raw rate, knowledge OwnEstimate or Report with measurement age,
  recommended rate last told when present, per-format room (27/29 at
  format 192, 31/33 at format 195), and path state Up, BeingQueried or
  Gone. Peer reset/id change marks addresses Gone; expiry or query
  give-up follows the same path semantics; any header from the station
  clears a gone path. `SEND` enforces per-destination room: 23 bytes for
  an unlocated address, 29 to Everyone, up to 31 to a located peer; the
  metadata maximum datagram and `HELLO_ACK` limit are 31. Peer key
  binding now clears a host-created unknown-key placeholder so the first
  decoded burst binds the real station correctly. MHI has no wire
  message for PathReport or BurstNotDecoded and reply waits are not
  measured, so those capabilities stay clear and no synthetic adaptive
  event is emitted.
- **Receiver CFO range:** the cyclic-prefix search now requires a
  four-sample above-threshold peak run before trying a lock, reducing
  noise-driven attempts. The original coherent 132-point training
  prefilter remains the cheap small-offset gate. On its failure, a
  strong cyclic-prefix candidate is derotated by the cyclic-prefix
  fractional offset estimate and the 132 template products are summed in
  12 equal chunks; a 12-point DFT over chunk phase recovers the coherent
  correlation for integer 23.4375 Hz bin shifts -5..5. The chosen bin
  and fractional step drive a time-domain NCO on the FFT window with
  continuous phase across symbols. Host tests add reference-derived
  fixtures and sweeps at +/-25, +/-50, +/-100 and +/-120 Hz, format 198
  QPSK at +/-100 Hz, the long hello burst at +/-100 Hz, and +/-500 ppm
  clock drift combined with +/-100 Hz; the receiver decodes continuously
  through +/-120 Hz and fails at +/-129 Hz and beyond.
- **Capacity and RAM assessment:** the bounded single-block formats
  192-198 already use their maximum multiple-of-four symbol counts within
  one Z=16 block (next step needs 400 to 604 information bits, above
  384, forcing Z=32 lifting). Z=32 doubles the 483*Z check-message array
  from 7728 to 15456 bytes before larger LLR and permutation buffers,
  which does not fit the 32 KB part with 76% static data (25134 bytes)
  and 3538 bytes stack headroom. Multi-block/larger-lifting bursts are
  therefore not implemented. Host-visible capacity is raised to 31
  datagram bytes for a located peer at format 195 (44 payload bytes,
  24 symbols), with tests for the 31-byte fit and 32-byte rejection.
- **Tests:** at that 256GP build `tests/test_ofdm.c` was 882 checks and
  `tests/test_adapt.c` was 126 checks (now 176 with the 512GP drive
  tests); `tests/test_ninotnc_host.py` is 40 tests with adaptive
  LinkState/report-wanted parsing and formatting coverage; all host,
  image (16 + 7), Python and web flasher (3) checks pass.
- **Image and hardware check:** final image has 7175 hex lines, 100388
  application bytes in the hex, 74808 bytes program memory, 25134 bytes
  static data and 3538 bytes stack headroom, SHA-256
  `7e2db8b04e0ef246778ebb77d6daa966203a7c4a7fd05141a9ae247e4b7a5b88`.
  Flashed through the native path on `pi@radio3` `/dev/ttyACM0` (7175/
  7175 lines, bootloader `d`, version 0.6.0). `HELLO_ACK` reported
  capabilities `0x0000070f` and max datagram 31; metadata `0x0107` was
  31 and `0x0109 tx_format_cap` was 192. A first 4-byte send to `G9XYZ`
  produced unlocated FirstContact `LINK_STATE` (room 23/25) and
  transmitted; 24 bytes to the unlocated address returned TooLarge. An
  injected clean broadcast from station 7 with From key `G9XYZ` decoded
  (`ADPT`, protocol 0x42) and updated `LINK_STATE` to located
  OwnEstimate format 192 rate 1273 age 1 ms room 27/29 path Up; 27-byte
  to-one and 29-byte Everyone sends transmitted at format 192 (airtime
  108979 ticks) while 28-byte to-one and 30-byte Everyone sends returned
  TooLarge. After the report wait the path reported BeingQueried with
  recommended rate 2545. USB playback into the TNC ADC decoded the short
  X burst at 0, +100 and -120 Hz in 1 to 2 attempts and the long 43-symbol
  hello burst at 0 and +100 Hz in 2 to 3 attempts; a separate final run
  decoded long +100 Hz in 3 attempts and short +100/-120 Hz in 1 attempt
  each. The board was left running this final image with Speaker 17
  (-19.5 dB), Mic Capture 0 dB, AGC off and Mic Playback off; the
  unrelated `/dev/ttyUSB0` was untouched.

## Web flasher validation

The static flasher in `web/` was exercised on 2026-12-20:

- `node --test web/flasher.test.mjs` passes three checks covering Intel HEX
  validation and 256GP/512GP fingerprint classification, bootloader version to chip
  mapping, and the legacy bootloader entry plus per-line transfer logic.
- Over a serial bridge to the N9600A on `pi@radio3`, the same JavaScript
  flasher core (the protocol code behind the Web Serial channel) restored
  the upstream NinoTNC v3.44 stock image from the custom OFDM image
  (16573 lines, bootloader `d`), flashed the OFDM v0.5.0 image back from
  stock firmware, and later flashed the OFDM v0.6.0 format 192 image from
  v0.5.0 (4728 lines, bootloader `d`).
- The Pages workflow deploys the site with stock and all sixteen source-built
  images (mule, modes 0/1/2/3/4/5/7/8/9/10/11/12/14, 256GP OFDM and
  512GP OFDM) at
  <https://m0lte.github.io/ninotnc-mhi/>.

### 512GP extended single-block bursts and adaptive drive (2026-12-21)

The 512GP target and its extended single-block OFDM codec were prepared
offline; no 512GP hardware was available for flashing or on-air checks,
so 512GP hardware validation, calibrated spectral/level measurements and
two-way over-air operation remain on issue #1. At the time of this pass the 256GP v0.6.0 source path, build and image
stayed byte-identical (SHA-256
`7e2db8b04e0ef246778ebb77d6daa966203a7c4a7fd05141a9ae247e4b7a5b88`);
the later receiver phase-feedback fix supersedes that image with v0.6.1
(and v0.7.2 on 512GP) as recorded below. Prebuilt binaries are no longer
committed; CI builds them from source and publishes them as release
assets.

- **Bootloader and flasher contract:** `N9600A-v4-44.hex` from the
  upstream `flashtnc` repository (SHA-256
  `07de6a89ab1b330a259f83753e7c2621f9a7c59c33f563bb37ce35deee17cb03`)
  was used by `tools/extract_bootloader.py -t 512gp` to extract
  `bootloader/bootloader_512gp_v4.44.bin` (10232 bytes, SHA-256
  `fe6cb6a473b7e4ef58625bdc893ae8c936cbce429b8440a3aab57221939d7c66`),
  covering PC `0x054400..0x0557fb`. Its signature line is
  `:108800002f08b000889fbe008a9fbe008c9fbe00cc` at extended address
  `0x000a`, matching the flashtnc 512GP fingerprint, and the stock
  bootloader answers `D`. `firmware/linker/p33EP512GP502_app.gld` caps
  the 512GP application at PC `0x000200..0x0543ff`; `make CHIP=512`
  selects the 512GP CPU, linker, `_stock_bootloader=0x54400`, bootloader
  blob and `-512` output names, while `CHIP=256` remains the default and
  rebuilds the 256GP image from source. `tools/build_image.py`,
  `tools/verify_image.py`, `tools/extract_bootloader.py`,
  `tests/test_image.py` and `tests/test_ninotnc_host.py` cover both
  targets; the Python flasher test includes an EP512 `D` end-to-end
  transfer.
- **Extended single-block codec:** `m0_ofdm_z32.c` uses the M0LTE.OfdmFm
  protograph and Z=16/32/48/64 shifts (`rows=98`, 506 edges) with
  `SelectLifting` matching thresholds: Z=16 up to 384 info bits, Z=32 up
  to 768, Z=48 up to 1152 and Z=64 up to 1536. The extended format table
  caps formats 192-198 at 136/120/104/88/80/72/64 payload symbols;
  maximum payload is 186 bytes (format 192), maximum datagram is 175
  bytes to Everyone without For, 169 with For, and 171 to a located peer
  at format 192 (159 at format 195, 168 at format 197, 169 at format
  198). For Z=48/64 the payload check-message buffer (16192 bytes total,
  unchanged in size) packs each message as a signed four-bit nibble
  scaled by 16 instead of int8 bytes; Z=16/32 remain int8. The 256GP
  Z=16 codec source, 32/28/24/24/20/16/16 caps and 31-byte maximum
  datagram are unchanged by the 512GP extension; both receivers later
  received the common-phase feedback fix below.
- **Bounded decode:** the payload LDPC decoder is capped at eight
  iterations (the tiny Z=9 header decoder keeps 30) and is issued one
  check row at a time by `m0_rx_service()` from the main loop, eight
  rows per service call; `service_ofdm_rx()` drains the ADC ring while
  pending and discards samples during the bounded decode window. Host
  tests exercise the row-sliced API and verify delivery after bounded
  decode. At the format-192 maximum-burst AWGN threshold the eight
  iterations recover delivery; a deterministic additive Gaussian sweep
  decoded all seven formats' maximum bursts at 6 dB time-domain SNR,
  format 192 (175 bytes) and format 198 (173 bytes) down to 5 dB, and
  failed both at 4 dB. Over-air noisy-frame validation remains part of
  issue #1.
- **Capability, Transmit and Tune items:** the 512GP image sends
  capability word revision 0 (`0x0000`) in report-wanted data preludes
  and tuning capability bit 1 (`0x0002`) in identification bursts. Its
  six-byte Transmit item (tag 4: band 0-7 nibbles) marks only band 6
  usable to total drive 9 dB (6 dB format drive plus 3 dB adaptive
  offset), all other bands not used, calibrated deviation unknown; it is
  emitted in identification, announcement and fitting to-one data
  bursts and parsed into the peer table. Tune item tag 6 carries one byte
  (low nibble used offset 0..3, high nibble advice 0..3, 4..7 for the
  same advice with no-trials, 15 none) in fitting to-one data bursts,
  announcements and eight-symbol no-data trial bursts; received Tune
  items are parsed from data and identification bursts and update peer
  state. Host tests cover emission, full-datagram omission without
  dropping the datagram, announcement and identification encoding, and
  field parsing.
- **Adaptive drive:** `m0_adapt.c` implements receiver advice starting at
  offset 0 on first decoded data to this station, trial pairing on
  opening path SNR in 0.01 dB, two gains of at least 0.5 dB raising one
  decibel up to the sender's Transmit band-6 limit, two misses barring
  an offset for 10 minutes doubling to 24 hours, and an opening-healthy
  failure within five bursts of a rise taking one decibel back. The
  sender tries trials after the format has held ten bursts at pace one in
  four for the first twenty then one in twenty, only in a selected data
  turn and only when the no-data trial fits eight payload symbols
  (formats 196-198; lower formats fall back to the advised burst); it
  bars a drive after sixteen unraised trials and backs off Tune items
  after three unanswered offers with 60 s doubling to one hour. A
  no-trials high nibble is honored and a receiver bar is signaled when
  the next offset is barred. Offset 0 rendering is byte-identical to the
  original encoder. Offsets 1..3 render each non-lead data symbol with a
  bounded one-pass clip at the 1410 sample-unit peak limit, 512-point
  scaled forward FFT, carrier mask bins 9..64, scaled inverse FFT,
  cyclic-prefix copy and fixed conservative Q15 scaling; host tests
  verify all seven formats' maximum bursts stay at or below peak 1410,
  CP consistency, offset-0 identity and offset-3 decode of a 175-byte
  burst. The reference renderer uses four passes on a prebuilt buffer;
  one pass is used here so the driven symbol fits the real-time TX
  budget. On these restricted formats offset advice can stay at 0 when
  trials do not improve path quality; the state machine and protocol are
  genuine and tested even if hardware tuning remains unproven.
- **Per-carrier quality, adaptation and MHI Quality:** channel
  finalization computes linear Q8 SNR for each of the 56 carriers
  (`m0_rx_carrier_snr_q8`) and the aggregate training SNR. The effective
  path SNR `m0_rx_path_snr_q8` is the lower of aggregate and mean carrier
  SNR; the receiver uses it for peer adaptation and drive trials and
  reports it as a 0.01 dB i16 figure in `RECEIVED` events (`Quality`
  capability `0x170f`). Host tests check all 56 carrier values, the path
  formula and centi-dB conversion.
- **Cross-validation:** the C encoder's 175-byte format-192 136-symbol
  burst, including a driven offset-3 burst, was decoded by M0LTE.OfdmFm
  at 48 kHz with all 175 bytes matching (offset-3 report: signal 21 dB).
  The committed M0LTE.OfdmFm reference 68-symbol format-192 burst
  (`tests/fixtures/m0_ref_fmt192_68_12k.raw`) still decodes in
  `test_ofdm_z32`, along with exhaustive per-format roundtrips up to each
  format's 136/120/104/88/80/72/64 maximum symbols, 175-byte Everyone,
  159-byte format 195 and room checks, offset/attenuation decode, bounded
  sliced decode, capability/Transmit/Tune items and adaptive-drive
  rendering. All host tests pass: `test_ofdm.c` 884 checks,
  `test_ofdm_z32` 1419, `test_adapt.c` 176, all other host suites, image
  tests 15+7, Python host/flasher 40 and web flasher 3.
- **512GP memory and link map:** `make CHIP=512 MODE=ofdm firmware`
  produces `N9600A-512-ofdm-v0.7.2.hex` (8489 hex lines, 135740 total
  bytes, 125508 application bytes, 45142 bytes data memory, 4010 bytes
  stack headroom, SHA-256
  `b4aaa53ca93c7e2b3b86cb8001dcebaa89b962ad995f0d13bba7ac3415c84f81`).
  The 512GP has 48 KB RAM but only 28 KB directly addressable in the
  normal data model; the build keeps small app constants in data
  (`-mconst-in-data`), declares the OFDM read-only tables in program
  memory via `m0_prog.h` and reads them with table-read helpers so the
  `DSRPAG = DSWPAG = 1` upper data-window mapping for the 29442-byte work
  union does not conflict with PSV. The union is placed from `0x5cfe` to
  `0xd000` across the 32 KB boundary with ordinary direct 16-bit
  addressing and no `__eds__` pointer qualifiers. `board_init_clock()`
  sets `DSRPAG = DSWPAG = 1` once before any work-union access.
- **Offline timing assessment:** `make perf-ofdm` runs XC16 sim30 on the
  dsPIC33EP512GP502 layout. The clean 79-symbol format-192 reference
  burst plus flush decoded (frames=1) in 49301284 cycles over 43760
  12 kHz samples (1126.6 cycles/sample, 20.4% of the 5530-cycle real-time
  budget). A deliberately unsatisfiable Z=32 block running the capped
  eight LDPC iterations took 19134128 cycles (288.3 ms total CPU) with
  the first eight-row service slice at 936038 cycles (14.11 ms); a Z=64
  block took 46465195 cycles (700.2 ms) with the first slice at 1744570
  cycles (26.29 ms), both slices well inside the 85.3 ms 1024-entry
  12 kHz ADC ring. TX symbol rendering at format 192 maximum payload
  measured 351446 cycles (5.30 ms, 12.0% of the 44 ms symbol budget) at
  drive offset 0 and 1388465 cycles (20.92 ms, 47.6% of budget, peak
  1005 on the sampled payload symbol) at drive offset 3. Real hardware
  timing, ADC/PWM audio, flash/bootloader handoff, analog deviation and
  spectral limits, and over-air noisy validation remain for a 512GP
  board (issue #1).

### Dual-NinoTNC cross-cable hardware test (2026-12-21)

A second NinoTNC 256GP was attached as `/dev/ttyACM1` on `pi@radio3` and cross-cabled directly to the first at `/dev/ttyACM0` for audio and serial testing, without radios between them. The second board initially ran stock NinoTNC v3.44 (SW1 1111 KISS SETHW mode, SIGNALS 0100, TX delay zero, deviation midpoint). Stock modes were selected over KISS `SETHW` (command `0x06`, payload mode + 16); custom images were flashed to `/dev/ttyACM0` over the native bootloader path, and stock v3.44 was restored to `/dev/ttyACM1` over the native path before interop runs. No firmware source was changed in this pass.

**Stock-versus-custom interop.** Each direction sent the standard 27-byte `HELLO>CQ: hello world` AX.25 UI frame. Stock transmit was sent over KISS and checked for a matching custom MHI `RECEIVED` event; custom transmit was sent over MHI and checked for a matching KISS data frame from stock. Two attempts were made in each direction unless noted:

| Mode | Stock -> custom | Custom -> stock | Notes |
|---:|---:|---:|---|
| mule 6 | 2/2 | 2/2 | AFSK 1200 AX.25 |
| 0 | 2/2 | 2/2 | GFSK 9600 AX.25 |
| 1 | 0/2 | 2/2 | custom RX real-time drop, known C4FSK issue |
| 2 | 2/2 | 2/2 | GFSK 9600 IL2P |
| 3 | 0/2 | 2/2 | custom RX real-time drop, known C4FSK issue |
| 4 | 2/2 | 2/2 | GFSK 4800 IL2P |
| 5 | 2/2 | 2/2 | QPSK 3600 IL2P |
| 7 | 3/3 | 3/3 | AFSK 1200 IL2P |
| 8 | 2/2 | 2/2 | BPSK 300 IL2P |
| 9 | 2/2 | 2/2 | QPSK 600 IL2P |
| 10 | 2/2 | 2/2 | BPSK 1200 IL2P |
| 11 | 3/3 | 0/5 | stock RX also failed 0/4 queued bursts; custom-to-custom mode 11 decoded both ways |
| 12 | 3/3 | 2/5 | stock RX decoded only after three earlier bursts, matching its known warm-up sensitivity |
| 14 | 2/2 | 2/2 | AFSK 300 IL2P |

Modes 1 and 3 custom receivers still fail live stock transmission as recorded in the earlier all-mode pass; mode 11 stock receive remains unverified for custom transmit (custom-to-custom mode 11 worked in both directions), and mode 12 stock receive needs repeated bursts.

**Two custom OFDM instances.** Both boards were flashed with `N9600A-ofdm-v0.6.0.hex` and opened as separate MHI sessions (`M0LTE-1` on `/dev/ttyACM0`, `M0LTE-2` on `/dev/ttyACM1`). Broadcast and located bursts decoded in both directions, including 27-byte located and 29-byte Everyone datagrams; 28-byte located and 30-byte Everyone sends returned `TooLarge`. `LinkState` reported located format 192, rate 1273 bit/s, rooms 27/29 and path state Up; both boards reported the RV2 format cap as 192, so adaptive format changes above 192 were not exercised. The direct audio link was marginal: after a fresh boot of both boards, broadcasts decoded 4/5 in each direction and located messages decoded 4/5 from A to B and 2/5 from B to A, with retries eventually succeeding. Receiver recommendations settled at format 192, indicating the direct-cable level leaves little OFDM SNR margin. This needs cable attenuation or level adjustment before claiming reliable direct-wired OFDM operation. Both boards were left running OFDM v0.6.0 at the end of the pass.

### OFDM direct-cable level change and ADC diagnostic (2026-12-21)

Following the marginal dual-OFDM result at SIGNALS `0100` (MIC TX range with R4 100k in series and 1x RX), switch 1 (DATA/MIC) was moved to ON on both boards, leaving switch 2 ON (1x), switch 3 OFF (AC) and switch 4 OFF (CD ignored), for SIGNALS `1100`. The TX deviation pots were not moved from their midpoint positions.

A fresh boot of both boards on `N9600A-ofdm-v0.6.0.hex` then decoded 18 of 20 host bursts: broadcasts decoded 5/5 from A to B and 4/5 from B to A; located messages decoded 4/5 from A to B and 5/5 from B to A. The earlier `0100` run decoded 14/20. `LinkState` recommendation reached 2545 bit/s (format 198), whereas it had previously remained at 1273 bit/s (format 192).

To check whether the remaining misses were caused by level or clipping, a temporary 256GP OFDM diagnostic build was flashed to both boards. It added ADC statistics in the ADC ISR during the non-transmit receive path and exposed them through temporary metadata key `0x02fe`; it was built only in `/tmp/opencode/ninotnc-diag`, not in this repository or the prebuilt images. With the boards at SIGNALS `1100` and the pots at midpoint:

| Measurement | Peak abs counts | Max 1024-sample mean abs counts | Latest block mean abs counts | Clip count | Bursts decoded |
|---|---:|---:|---:|---:|---:|
| Idle A | 16 | 6 | 5 | 0 | n/a |
| Idle B | 23 | 6 | 6 | 0 | n/a |
| B transmitting to A (4 bursts) | 926 to 934 | 375 to 420 | 4 to 5 after burst | 0 | 4/4 |
| A transmitting to B (4 bursts) | 1043 to 1061 | 434 to 460 | 5 to 6 after burst | 0 | 4/4 |

The centered 12-bit ADC range is +/-2048 counts, so the received OFDM bursts peak at about 45 to 52 percent of full scale with no clips; idle noise is about 5 to 6 counts mean absolute. The post-burst `snr_q8` metadata field read zero because the temporary read occurred after the receiver had reset its per-burst estimate. Both boards were restored to `N9600A-ofdm-v0.6.0.hex` after the diagnostic run. The remaining two misses in the 20-burst clean run are therefore not explained by low receive level or ADC clipping; internal adaptation query/report transmissions and channel-busy timing are the next hypothesis.

### OFDM receiver common-phase feedback fix (2026-12-21)

The remaining direct-cable OFDM misses at SIGNALS `1100` were traced to the payload receiver's decision-directed phase tracker, not to audio level or internal transmissions. Diagnostic builds exposed the per-symbol common phase estimate, timing slope and shift, ADC drops and hard-decision bit signs through temporary metadata keys. On failed bursts the header decoded normally and the ADC peaks stayed at 45 to 52 percent of full scale with zero clips, but the common residual phase drifted linearly from about -14 to -80 degrees across the payload; at the BPSK +/-90 degree ambiguity point the phase-slope estimate jumped to approximately -1000 Q15 units, the integer timing shift moved to +3 samples, and every later symbol had roughly 33 to 43 of its 56 hard bits wrong, so the payload LDPC block failed. The slope and timing corrections were computed per symbol and applied to the LLRs, but the common phase correction was not fed back into the carrier rotator, so residual phase accumulated over long bursts.

The fix feeds the per-symbol common phase estimate back into `rx->rot` after the symbol-step and timing-shift rotations in both `firmware/src/modem/m0_ofdm.c` and `firmware/src/modem/m0_ofdm_z32.c`. A deterministic host regression case in `tests/test_ofdm.c` rotates each payload symbol of a 20-byte format-192 Everyone burst by an additional 4 degrees and adds an xorshift noise sequence (seed 10, amplitude 64). The original receiver fails that case in both the Z=16 and Z=16/32/48/64 builds; with the feedback fix both pass. The OFDM suites now report 884 checks for Z=16 and 1419 checks for the extended build, and all other host, Python, image and web tests pass.

On the two cross-cabled boards running the fixed v0.6.1 image at SIGNALS `1100`, the temporary diagnostic build decoded 32/32 directed bursts with common phase stable and all timing shifts zero, the clean fixed build decoded 20/20 broadcast stress bursts and 20/20 fresh dual-clean bursts (5/5 broadcasts and 5/5 located messages each way), and the final v0.6.1 image was flashed to both boards (`pi@radio3` `/dev/ttyACM0` and `/dev/ttyACM1`) and decoded 10/10 broadcast stress bursts. The phase-fix images are `N9600A-ofdm-v0.6.1.hex` (7203 hex lines, 100828 application bytes, SHA-256 `63325955c4f5cbd7e9dcb92725559f7173eaf138224b25fd2f19468344b431df`) and `N9600A-512-ofdm-v0.7.2.hex` (8489 hex lines, 125508 application bytes, SHA-256 `b4aaa53ca93c7e2b3b86cb8001dcebaa89b962ad995f0d13bba7ac3415c84f81`). The `prebuilt/` directory was removed; CI builds all images from source with `make images` and publishes them as GitHub release assets.

### PR 2 to 5 integration hardware validation (2026-12-21)

PRs 2, 3, 4 and 5 were integrated on top of the OFDM common-phase feedback fix. The combined tree builds all sixteen images with XC16 v2.10, verifies each against the bootloader contract, and passes the host suites normally and under UBSan, the Python host/flasher tests, the image/tool tests and all six browser flasher tests.

Hardware checks on the two cross-cabled NinoTNC 256GP boards (`pi@radio3` `/dev/ttyACM0` and `/dev/ttyACM1`, SIGNALS `1100`) after the merge:

- Both boards were flashed with the post-merge `N9600A-ofdm-v0.6.1.hex` using the updated native flasher; the legacy path was also exercised on `/dev/ttyACM0`. The dual-OFDM clean run decoded 20/20 bursts (5/5 broadcasts and 5/5 located messages in each direction). Maximum-size 29-byte Everyone broadcasts decoded in both directions and a 30-byte Everyone send was refused as `TooLarge`.
- Duplicate host tags were tested on the OFDM link: two accepted sends using tag `0xBEEF` produced two `TRANSMITTED` events and two matching `RECEIVED` payloads. After 5.8 s without host traffic the updated host library raised a lease-expired `TransportError`; a new `HELLO` handshake reconnected and a post-reconnect OFDM burst decoded.
- Both boards were flashed with the post-merge mode 0 image. Wrapped 512-byte datagrams (protocol `0x42`, two-byte wrapper plus two-byte FCS) decoded intact in both directions, as did unwrapped protocol-0 512-byte datagrams in both directions, exercising the full 516-byte HDLC receive buffer.
- The updated flasher rejected a bad-checksum image and a conflicting-fingerprint image before touching the board; `info` still showed OFDM v0.6.1 afterward. Both boards were left running post-merge OFDM v0.6.1.

Still pending after these PRs: Web Serial flashing in a real browser, 512GP hardware validation, and calibrated analog/spectral/over-air checks.

### Web flasher native MHI entry and raw byte diagnostics (2026-12-21)

The web flasher was changed to probe the native MHI handshake on wire versions 1 and 2 before falling back to the legacy `C0 0D 37 C0` sequence, and to log raw bytes received during each bootloader entry phase. `node --test web/flasher.test.mjs` passes 10 checks, including MHI/COBS/CRC vectors from the Python host, native entry on both wire versions, legacy fallback, and a silent-link case that logs zero raw bytes at every phase.

The JavaScript flasher core was exercised over a TCP serial bridge to `pi@radio3` `/dev/ttyACM0` running the post-merge OFDM v0.6.1 image from before the wire re-baseline. The two-probe implementation under test got no reply from the current draft probe. Its historical fallback got `HELLO_ACK` from `N9600A native modem` firmware `0.6.1`, sent `ENTER_BOOTLOADER` (transport ACK plus bootloader `K`), read `V` as `d` and reset with `R`; `info` confirmed OFDM v0.6.1 returned. A separate legacy-path run sent `R` (no reply), three GETALL frames, `C0 0D 37 C0` (`K`), `V` (`d`) and `R`, with raw byte logs matching each phase. A real-browser Web Serial run is still required to diagnose the reported silent connection; the new raw-byte log in the deployed page will show whether the browser receives any bytes.
