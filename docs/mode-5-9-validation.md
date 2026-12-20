# Mode 5 and mode 9 validation log

This records host-side evidence for the fixed-point mode 5/9 QPSK and
IL2P+CRC implementation. The waveform definitions and oracle sources are
in `docs/research/mode-5-9-psk-waveform.md`.

## 2026-12-20: fixed-point QPSK TX against pdn-soundmodem

Engine: `firmware/src/modem/qpsk_tx.c/.h` (fixed point, 57600 Hz sample
clock, RRC span +/-16 symbols, Q14 coefficients in flash, 1024-entry Q15
carrier sine table, state 320 bytes, no allocation or floating point).
Table size on XC16: `.const` 9576 bytes, `.text` 1848 bytes, no RAM.
Host tests: `tests/test_qpsk_tx.c`, 138623 checks, 0 failures.

Generated WAVs (57600 Hz, 16-bit mono, 500 ms lead-in, 20 ms post-burst
silence, default TXDELAY 50 ms = 32 preamble bits mode 9 / 180 bits mode
5; an earlier 300 ms run produced 70081 / 29281 samples and the same pdn
decode results):

| Mode | Frame | AX.25 bytes | IL2P wire | Bits / symbols | Audio samples / airtime | Peak |
|---|---|---|---|---|---|---|
| 9 | `HELLO>CQ: hello world` | 27 | 62 | 552 / 276 | 55873 / 0.970 s | 0.732 FS |
| 5 | `Q0AAA>TEST: NinoTNC QPSK mode 5/9 fixed-point TX` | 52 | 87 | 900 / 450 | 14881 / 0.258 s | 0.723 FS |

pdn-soundmodem decode of the generated 57600 Hz WAVs
(`tools/Packet.SoundModem.MultiDecode/bin/Release/net10.0/pdn-decode
--modes qpsk600,qpsk3600`):

```
  frame 1  27 bytes  via qpsk600  (il2p+crc ok, il2p Type0)
    HELLO>CQ  UI  pid=F0
    text  hello world

  frame 1  52 bytes  via qpsk3600  (il2p+crc ok, 1 byte(s) FEC-corrected, -12 Hz off centre, il2p Type0)
    Q0AAA>TEST  UI  pid=F0
    text  NinoTNC QPSK mode 5/9 fixed-point TX
```

The mode 5 "1 byte FEC-corrected, -12 Hz off centre" diagnostic also
appears when pdn's own float `QpskModulator` generates the same Type 0 bit
stream at 57600 Hz; it is not unique to the fixed-point engine. Stock
NinoTNC interoperability still needs the wired bench check. Linear-resampled
48 kHz copies decoded identically in both pdn tools.

Occupied bandwidth (ITU 99% definition, Welch Hann 4096-point FFT, 50%
overlap, first burst excluding lead/tail):

| Mode | Sample rate | Bin | 99% OBW | Edges | RMS | Crest |
|---|---|---|---|---|---|---|
| 9 (50 ms default) | 57600 Hz | 14.0625 Hz | 351.56 Hz | 1321.88 to 1673.44 Hz | 0.340 FS | 6.66 dB |
| 5 (50 ms default) | 57600 Hz | 14.0625 Hz | 1968.75 Hz | 675.00 to 2643.75 Hz | 0.305 FS | 7.51 dB |
| 5 (300 ms run, earlier) | 57600 Hz | 14.0625 Hz | 1870.31 Hz | 717.19 to 2587.50 Hz | 0.307 FS | 7.43 dB |

Mode 9 matches pdn's 351.6 Hz reference and is 148 Hz inside the 500 Hz
chunk limit. Mode 5 measures about 1.87 to 1.97 kHz depending on preamble
length and frame; it is inside the 1.8 to 2.0 kHz target and far inside a
12.5 kHz FM channel. Both 50 ms default WAVs decode in pdn with
IL2P+CRC.

Waveform residual against pdn's float modulator for the same bit streams:
-52.3 dB RMS mode 9, -48.0 dB RMS mode 5 after optimal gain alignment,
mostly from the 10-bit carrier sine table.

Host test commands:

```sh
make host-test
make qpsk-wav
```

`make qpsk-wav` writes `firmware/build/mode9-hello.wav` and
`firmware/build/mode5-q0aaa.wav` using the 50 ms default preamble (use
`--txdelay-ms N` on `gen_qpsk_wav` for other lengths).

## 2026-12-20: fixed-point QPSK RX against pdn, stock, QtSM and off-air WAVs

Engine: `firmware/src/modem/qpsk_rx.c/.h` (fixed point, 57600 Hz input,
mode 9 CIC /8 then /3 and mode 5 CIC /4, 97-tap Q15 RRC matched filter at
8 samples/symbol, Gardner timing, fourth-power frequency-offset seed and
per-symbol tracker, decision-feedback differential detector for mode 9 and
de-rotated conjugate product for mode 5, DCD/energy busy detection and the
IL2P+CRC deframer). State size 1968 bytes on host; XC16 `.text` about
7292 bytes and `.const` 778 bytes plus 64-bit helper routines. No
allocation, no floating point and no libm in the engine. Estimated CPU
cost is roughly 4-8% (mode 9) to 10-18% (mode 5) of 66.36 MIPS, not yet
measured on target. Host tests: `tests/test_qpsk_rx.c`, 614 checks, 0
failures.

Oracle fixtures (resampled to 57600 Hz with a Kaiser-windowed sinc
resampler by `tools/qpsk_rx_fixtures.py`):

| Fixture | Mode | Decoded | RS/CRC/format failures | Tracked offset | Result |
|---|---:|---:|---:|---:|---|
| pdn-mode09-qpsk600-50ms-48k.wav | 9 | 10/10 | 0/0/0 | -0.05 Hz | PASS |
| pdn-mode05-qpsk3600-50ms-48k.wav | 5 | 10/10 | 0/0/0 | -0.12 Hz | PASS |
| qtsm-qpsk600.wav | 9 | 10/10 | 0/0/0 | +0.31 Hz | PASS |
| qtsm-qpsk3600.wav | 5 | 10/10 | 0/0/0 | +7.01 Hz | PASS |
| ninotnc/qpsk600.wav | 9 | 6/6 | 0/0/0 | +0.34 Hz | PASS |
| ninotnc/qpsk3600.wav | 5 | 3/3 | 1/0/0 | -3.48 Hz | PASS |
| demo/03-qpsk3600-ax25-ui.wav | 5 | 1/1 | 0/0/0 | -0.23 Hz | PASS |
| offair/2026-08-21/packet-24738.wav | 9 | 0/1 | 1/0/0 | +0.80 Hz | XFAIL |

The off-air TARPN beacon is a known single-branch limit: after a clean
header decode its payload block has 10 wrong bytes against the 8-byte RS
limit, matching a float single-branch/single-phase receiver. pdn corrects
6 bytes using a 9-branch frequency bank and 7 timing phases, which are out
of scope for the dsPIC budget here.

Synthetic sweeps:
- Mode 9 decodes -35 to +35 Hz (including +/-13, +/-20 and +/-30 Hz) and
  mode 5 decodes -100 to +100 Hz (including +/-60 Hz) on clean frames.
  Tracked offset error is within about 3 Hz (mode 9) and 4 Hz (mode 5).
- Both modes decode +/-500 and +/-1000 ppm sample clock error.
- Noise with amplitude 0.2 FS: mode 9 5/5 seeds up to sigma 3000 counts
  and 3/3 up to 6000; mode 5 5/5 up to 2000, 4/5 at 2500 and 1/5 at 3000.
- Combined offset and noise (+/-30 Hz mode 9, +/-60 Hz mode 5 at sigma
  1500 counts) decodes both modes.
- Host tests also cover 0/50 ms TXDELAY, amplitudes 0.05 to 1.3 FS with
  clipping, DC offsets, 300-byte multi-block frames and reset after a
  damaged burst.

Host test commands:

```sh
make host-test        # includes 614 QPSK RX checks
make qpsk-rx-oracle   # pdn/stock/QtSM/demo fixtures, off-air XFAIL
```

Both complete mode 5 and mode 9 images have been flashed on the
N9600A4r2; native status, metadata (18 items including
`0x0200 rx_freq_offset`), `send-hello`, idle monitor/occupancy and a
512-byte mode 9 transmission were re-verified. The audio input path has
no sound card or radio on the bench yet, so RX decoding is validated on
host WAVs only until a closed loop is wired.

## Pending

- Closed-loop audio and stock NinoTNC interoperability once a sound card
  is connected; board PWM spectrum and deviation measurements.
- Optional sensitivity work: timing diversity, short equaliser, soft
  erasures in RS, or a small frequency bank for fading/off-air signals.
- Hardware measurement of QPSK RX CPU load and ISR interaction.
