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
silence, default TXDELAY 300 ms = 180 preamble bits mode 9 / 1080 bits
mode 5):

| Mode | Frame | AX.25 bytes | IL2P wire | Bits / symbols | Audio samples / airtime | Peak |
|---|---|---|---|---|---|---|
| 9 | `HELLO>CQ: hello world` | 27 | 62 | 700 / 350 | 70081 / 1.217 s | 0.732 FS |
| 5 | `Q0AAA>TEST: NinoTNC QPSK mode 5/9 fixed-point TX` | 52 | 87 | 1800 / 900 | 29281 / 0.508 s | 0.723 FS |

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
| 9 | 57600 Hz | 14.0625 Hz | 351.56 Hz | 1321.88 to 1673.44 Hz | 0.342 FS | 6.61 dB |
| 9 (resampled) | 48000 Hz | 11.71875 Hz | 351.56 Hz | 1324.22 to 1675.78 Hz | 0.341 FS | 6.63 dB |
| 5 | 57600 Hz | 14.0625 Hz | 1870.31 Hz | 717.19 to 2587.50 Hz | 0.307 FS | 7.43 dB |
| 5 (resampled) | 48000 Hz | 11.71875 Hz | 1886.72 Hz | 714.84 to 2601.56 Hz | 0.306 FS | 7.40 dB |

Mode 9 matches pdn's 351.6 Hz reference and is 148 Hz inside the 500 Hz
chunk limit. Mode 5 is 1.87 to 1.89 kHz, inside the 1.8 to 2.0 kHz target
and far inside a 12.5 kHz FM channel.

Waveform residual against pdn's float modulator for the same bit streams:
-52.3 dB RMS mode 9, -48.0 dB RMS mode 5 after optimal gain alignment,
mostly from the 10-bit carrier sine table.

Host test commands:

```sh
make host-test
make qpsk-wav
```

`make qpsk-wav` writes `firmware/build/mode9-hello.wav` and
`firmware/build/mode5-q0aaa.wav`.

## Pending

- Fixed-point QPSK receiver (mode 5 first, then mode 9 with frequency
  offset tracking) against the pdn, stock NinoTNC and QtSoundModem WAV
  fixtures listed in the research note.
- Wiring IL2P+CRC and the QPSK engines into single-mode mode 5/9 firmware
  images with native host events and metadata.
- Closed-loop audio and stock NinoTNC interoperability once a sound card
  is connected; board PWM spectrum and deviation measurements.
