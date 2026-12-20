# NinoTNC modes 5 and 9

This is the technical reference for the single-mode v0.4.0 images:
NinoTNC mode 5 (3600 bit/s QPSK for FM) and mode 9 (600 bit/s QPSK for
40 m NVIS SSB). Both use IL2P+CRC framing and a fixed-point QPSK
transmit/receive engine at the board's nominal 57600 Hz sample clock.
Modes 1 and 3 (C4FSK) are in `docs/mode-1-3.md`; modes 8, 10 and 11
(300/1200 bit/s BPSK and 2400 bit/s QPSK) are in `docs/mode-8-10-11.md`;
the shared receiver also serves those PSK modes.
The shared firmware architecture is in `docs/design.md`; host protocol
details are in the MHI wire protocol (<https://github.com/packet-net/modem-host/blob/main/docs/wire-format.md>); measured validation results are
in `docs/validation.md`.

## Mode parameters

| Item | Mode 9 (`qpsk600`) | Mode 5 (`qpsk3600`) |
|---|---|---|
| NinoTNC DIP switches | 1001 | 0101 |
| Modulation | QPSK, IL2P differential map | QPSK, IL2P differential map |
| Symbol rate | 300 baud | 1800 baud |
| Bits per symbol | 2 | 2 |
| Bit rate | 600 bit/s | 3600 bit/s |
| Carrier centre | 1500 Hz | 1650 Hz |
| Samples per symbol at 57600 Hz | 192 | 32 |
| TX RRC roll-off | 0.35 | 0.25 |
| TX RRC span | +/-16 symbols | +/-16 symbols |
| RX matched filter | +/-6 symbols, 8 samples/symbol | +/-6 symbols, 8 samples/symbol |
| Framing | IL2P+CRC (Type 0 TX, Type 0/1 RX) | IL2P+CRC (Type 0 TX, Type 0/1 RX) |
| Occupied bandwidth requirement | 500 Hz chunk | 3000 Hz FM voice-channel target |
| Radio path | SSB, 40 m NVIS | FM voice channel |

The board's Timer3 sample clock is 57.604 kHz (Fcy / 1152), +72 ppm from
the nominal 57600 Hz used by the fixed-point tables and phase
increments. Both QPSK engines therefore run 72 ppm fast in practice; this
is well inside the tested +/-1000 ppm tolerance and every receiver
requirement. The host is told `clock_hz = 57604` in `HELLO_ACK`.

## On-air waveform

### Differential QPSK mapping

Bits are sent MSB first. Each pair of bits (first bit, second bit) selects
a phase change relative to the previous symbol:

| Dibit | Phase change |
|---|---|
| 11 | 0 degrees |
| 10 | +90 degrees |
| 01 | +270 degrees (-90) |
| 00 | +180 degrees |

The modulator starts at cumulative phase 0 and accumulates the selected
change per symbol. I and Q are shaped separately by a root-raised-cosine
pulse and mixed onto the carrier as
`s[n] = i[n] * sin(carrierPhase) + q[n] * cos(carrierPhase)`.

### Preamble and sync

A burst is:

1. All-zero preamble bits. Each `00` dibit applies a 180 degree phase
   change, giving a symbol-rate phase reversal for receiver acquisition.
2. The 24-bit sync word `0xF15E48`, sent MSB first and not scrambled.
3. The IL2P wire bytes, MSB first.
4. Silence or the next burst. Each host datagram is its own burst; there
   is no back-to-back frame preamble reuse and no HDLC flag, bit stuffing
   or NRZI.

Preamble length follows the pdn-soundmodem formula using integer
division:

```
bits = floor(tx_preamble_ms * bit_rate / 1000)
bits = max(32, bits)
if bits is odd: bits = bits + 1
```

Mode 9 default 50 ms gives 30 -> max 32 bits (53.3 ms). Mode 5 default
50 ms gives 180 bits (50 ms). The setting range is 0..2550 ms; values
below the minimum clamp to 32 bits. `tx_preamble_ms` is settable with
`SET_CONFIG` and reported with the effective `tx_preamble_bits` metadata.

The packed bit stream uses the shared 768-byte (6144-bit) `g_tx_bits`
buffer. A full 512-byte protocol-0 datagram is 579 IL2P wire bytes (4632
bits) plus 24 sync bits, leaving 1488 bits for preamble; first failing
preamble settings are 414 ms mode 5 and 2482 ms mode 9. Non-zero host
protocols add the 2-byte NinoTNC profile wrapper (581 IL2P wire bytes),
leaving 1472 bits; first failing settings are 410 ms mode 5 and 2455 ms
mode 9. A datagram that fails packing at kickoff is dropped with
`NoLongerFits` even though `SEND` was accepted earlier.
`tx_keyup_ms` (default 0 for PSK) is a silent PTT lead before the preamble;
`tx_tail_ms` (default 20 ms) holds PTT after the last audio sample.
Neither key-up nor tail is part of audio airtime, but both count as own
channel-busy and occupancy time.

### Transmit shaping and scaling

- `qpsk_tx.c` implements the fixed-point modulator with no allocation and
  no floating point. Host state is 320 bytes; XC16 object size is about
  9576 bytes of const RRC/sine tables and 1848 bytes of text.
- RRC coefficients are Q14, span +/-16 symbols, stored for half the
  sample phases and mirrored: 97 rows (mode 9) or 17 rows (mode 5) of 33
  taps.
- Symbol amplitudes are 8096 (mode 9) and 7184 (mode 5), scaled so the
  theoretical worst-case shaped envelope stays below 0.8 of int16 full
  scale. Typical framed bursts peak around 0.7 FS.
- Carrier synthesis uses a 32-bit phase accumulator and a 1024-entry Q15
  sine table indexed by the top 10 bits. Increments are 111848107 (1500
  Hz) and 123032917 (1650 Hz) at nominal 57600 Hz.
- The output sample is int16 full scale (32767 = 1.0). Firmware maps it to
  PWM as `pwm_duty_scaled(sample, 156)`, which maps the worst-case 0.8
  int16 envelope (26214 counts) to the common +/-125-count peak deviation
  around `BOARD_PWM_MID` = 128 (duty 3..253) for all firmware modes; the
  stock 4th-order 8.16 kHz Bessel filter follows.
- For N symbols the engine emits `(N + 15) * samples_per_symbol + 1`
  samples, flushing the RRC pulse through the +16 symbol tail. The
  firmware records the last audio sample tick, raises `TRANSMITTED`, then
  holds PTT for `tx_tail_ms` before returning to idle.

## IL2P+CRC framing

`firmware/src/modem/il2p.c` is a portable C99 encoder, decoder and
streaming bit deframer. It has no allocation, float or recursion and is
tested against the IL2P v0.6 specification vectors and M0LTE.Il2p
vectors.

### Frame layout

| Field | Size | Notes |
|---|---|---|
| Preamble | variable | All-zero bits for PSK, added by the QPSK layer, not part of IL2P |
| Sync word | 3 bytes | `0xF15E48`, MSB first, unscrambled, added by the QPSK layer |
| Header | 15 bytes | 13 scrambled bytes followed by 2 RS parity bytes; corrects 1 byte error |
| Payload blocks | 0..1103 bytes | 0..239 data bytes per block, scrambled, plus 16 RS parity bytes per block |
| CRC trailer | 4 bytes | Hamming(7,4)-encoded nibbles of CRC-16/X.25 over the original AX.25 frame |

The header layout is the IL2P control and addressing header (destination
and source six-bit callsigns, SSIDs, control/PID fields, payload byte
count and header type). The encoder always emits a Type 0 transparent
header with the RESERVED/max-FEC bit (bit 7 of header byte 0) set, which
is pdn-soundmodem's default setting for NinoTNC and Dire Wolf
interoperability; stock NinoTNC has been observed to transmit Type 0
throughout. The decoder accepts Type 0 and Type 1 headers, ignores
RESERVED, reconstructs Type 1 AX.25 headers from the SIXBIT/control/PID
fields, and verifies CRC-16/X.25 over the reconstructed frame. Unknown or
unrepresentable combinations are rejected.

Header byte layout (13 bytes before RS parity):

- Bytes 0..5: destination callsign as six DEC SIXBIT characters in bits
  0..5 of each byte; bytes 6..11: source callsign likewise. SIXBIT is the
  AX.25 shifted address byte (`byte >> 1`) minus 0x20, so a byte with bit
  0 clear and character in 0x20..0x5F maps to 0..63.
- Byte 12: destination SSID in bits 7..4, source SSID in bits 3..0.
- Bit 6 across bytes 0..11 carries subfields, MSB nearest the start:
  UI bit in byte 0 bit 6; 4-bit PID nibble in bits 6 of bytes 1..4; and
  7-bit CONTROL subfield in bits 6 of bytes 5..11.
- Bit 7 across bytes 0..11 carries the RESERVED pre-v0.6 max-FEC bit in
  byte 0 bit 7, header type in byte 1 bit 7, and the 10-bit payload byte
  count in bits 7 of bytes 2..11.
- Type 0 headers are zero apart from RESERVED and the payload count; the
  whole AX.25 frame is the payload. Type 1 carries a compressed AX.25
  header in these fields and only the information bytes as payload.
  `il2p_encode_frame()` always emits Type 0; helpers for Type 1 encoding
  exist for tests but are not selected automatically. RX accepts both
  header types. For a Type 1 control/UI frame the PID nibble maps to an
  AX.25 PID byte as follows: nibbles 0, 1, 7, 8, 9, A, F -> 0xF0 (with
  nibble 0 and UI=0 an S frame and nibble 1 and UI=0 a U frame without a
  PID); 2 -> 0x20 (canonical layer 3); 3 -> 0x01; 4 -> 0x06; 5 -> 0x07;
  6 -> 0x08; B -> 0xCC; C -> 0xCD; D -> 0xCE; E -> 0xCF. Encoding a
  Type 1 PID nibble accepts 0x01, 0x06, 0x07, 0x08, 0xCC..0xCF and 0xF0
  directly, maps PIDs whose bits 4..5 are 01 or 10 (0x10..0x1F or
  0x20..0x2F) to nibble 2, and rejects other PIDs. SABME, unknown U opcodes and non-representable
  addresses/PIDs are not representable as Type 1. Under IL2P+CRC a Type
  1 header is accepted only if the reconstructed AX.25 frame passes CRC.

Payload block segmentation for payload count P:
`N = ceil(P / 239)`, `small = floor(P / N)`, `large_count = P - N*small`;
the larger blocks are sent first. Each block corrects up to 8 byte errors
(errors-only; no soft erasure retries). The header RS corrects 1 byte
error.

Reed-Solomon uses GF(2^8) with reduction polynomial
`x^8 + x^4 + x^3 + x^2 + 1` (0x11D), primitive element alpha = 2 and
generator roots alpha^0..alpha^(parity-1), systematic data followed by
parity bytes on the wire.

The scrambler is the IL2P multiplicative scrambler `x^9 + x^4 + 1` in
Galois form, reset at the start of the header and each payload block,
MSB first, TX init `0x00F` with 5-bit delay/flush, RX init `0x1F0`.
Preamble, sync word, RS parity bytes and the CRC trailer are not
scrambled. The CRC-16/X.25 is the existing reflected 0x8408, init 0xffff,
final complement CRC; its four nibbles are high first, each encoded with
the Hamming(7,4) table into one byte with a zero MSB padding bit. Each
Hamming byte corrects one bit error.

### Sizes and bitstream API

`IL2P_MAX_FRAME_BYTES` defaults to 512 (host datagram limit) and can be
overridden at compile time; the v0.4.0 firmware builds with 514 so a
512-byte non-zero-protocol datagram plus its 2-byte profile wrapper fits,
while host library tests use the default 512. Type 0 wire length is
`15 + P + 16 * ceil(P / 239) + 4`; a 512-byte frame becomes 579 wire
bytes (4632 bits) and a 514-byte wrapped frame 581 bytes. The 4-byte CRC trailer is not included in the payload
count.

`il2p_encode_frame()` takes an AX.25 frame without FCS and emits the
wire bytes (no sync or preamble). `il2p_deframer_t` hunts the 24-bit sync
word with 1-bit tolerance and complement-sync inversion, collects and
corrects header/payload blocks, verifies CRC and invokes the frame
callback. On failure it resets and re-hunts; there is no large
backtracking ring. `il2p_decode_wire()` is a convenience whole-wire
decoder used by tests.

## Fixed-point QPSK receiver

`qpsk_rx.c` accepts signed 16-bit PCM at 57600 Hz and emits IL2P wire
bits, feeding the shared deframer and returning whole AX.25 frames
without FCS through a callback. It has no allocation, floating point,
libm or recursion. State is 1976 bytes on the host (832 bytes of that is
the IL2P deframer). On the dsPIC the 97-tap matched filters and the
1024-entry sine table live in program flash, the matched-filter products
run through the integer DSP MAC helper in `firmware/src/modem/dsp_fir.s`,
and the hot paths use scaled 32/16 hardware divisions instead of
software 64-bit divides. Measured full-burst deterministic sim30 cost is
267.6 cycles/sample average and 288.9 worst 1024-sample window for mode
9, and 544.2 average and 623.2 worst window for mode 5 (see
`docs/validation.md`).

Signal chain:

1. One-pole audio DC blocker in Q8 (corner about 36 Hz).
2. Quadrature downconversion with a 32-bit NCO and a 1024-entry Q15
   sine table, yielding Q14 baseband samples.
3. Order-4 CIC decimation: mode 9 divides by 8 then 3; mode 5 divides by
   4. Gain normalisation is folded into the following RRC taps.
4. 97-tap (+/-6 symbol) Q15 RRC matched filter at 8 samples/symbol, using
   the full oldest-to-newest coefficient table, the dsPIC DSP MAC helper
   on target (portable C fallback on host), and clamping to +/-16384 Q14.
5. Gardner symbol timing loop with linear interpolation over a 16-sample
   ring; loop gain 0.05 acquiring, 0.01 after DCD.
6. Fourth-power carrier-offset window and CORDIC atan2 seed
   (unambiguous within +/-baud/8: +/-37.5 Hz mode 9, +/-225 Hz mode 5),
   followed by a per-symbol rotation tracker clamped to +/-pi/20 mode 9
   or +/-pi/8 mode 5.
7. Decision-feedback differential detection (reference memory 0.95) for
   mode 9; de-rotated conjugate product with residual phase tracker for
   mode 5.
8. DCD from fourth-power decision coherence averaged over 32 symbols
   (assert 0.55, release 0.10). In-band energy detection runs in 40 ms
   blocks against a slow noise floor for occupancy/energy-busy status.
9. The shared IL2P deframer hunts sync and decodes headers, RS blocks and
   CRC trailer. On carrier loss the deframer resets for the next burst.

In the firmware the ADC ISR writes signed samples
`(ADC1BUF0 - 2048) << 4` into a 1024-sample ring. The main loop feeds up
to 256 samples per pass to `qpsk_rx_push_sample()`; the callback copies
decoded frames into RX slots for `RECEIVED` events. DCD drives the DCD
LED and `CHANNEL_BUSY`; DCD or in-band energy drives occupancy
`unreadable`. RSSI/quality in dB and soft erasure hints are not exposed.

### Frequency and timing limits

Host sweeps decode mode 9 across +/-35 Hz and mode 5 across +/-100 Hz on
clean frames, with tracked offset error within about 3-4 Hz. Both modes
decode +/-500 and +/-1000 ppm sample-clock error. The off-air TARPN
beacon fixture at `samples/offair/2026-08-21/packet-24738.wav` is a known
single-branch limit: after a clean header decode the payload block has 10
wrong bytes against the 8-byte RS limit, matching a float single-branch,
single-phase receiver; pdn-soundmodem corrects 6 bytes using its 9-branch
frequency bank and 7 timing phases. There is no equaliser, timing
diversity or soft-erasure retry.

## Truth and test references

- pdn-soundmodem `src/Packet.SoundModem/Modems/QpskModem.cs`,
  `QpskModulator.cs`, `QpskDemodulator.cs`, `BpskDemodulator.cs`,
  `CostasLoop.cs`, `TimingDiversity.cs`, `QpskDecisionDcd.cs`,
  `Il2pReceiver.cs` and its QPSK/IL2P tests and fixtures.
- IL2P v0.6 specification and M0LTE.Il2p (header/scrambler/RS/Hamming
  vectors); MMDVM-TNC `IL2P*.cpp` as an independent oracle only (GPL/LGPL,
  not copied into this repository).
- pdn fixture sets used by `tools/qpsk_rx_fixtures.py`: pdn mode 9/5
  50 ms recordings, stock NinoTNC `qpsk600`/`qpsk3600` recordings,
  QtSoundModem recordings, the mode 5 demo, and the off-air TARPN beacon.
