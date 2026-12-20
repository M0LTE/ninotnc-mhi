# Mode 5 and mode 9 QPSK waveform and IL2P+CRC research note

Date: 2026-12-20. Status: research only; no implementation yet.

Targets: stock NinoTNC mode 5 (DIP 0101, `qpsk3600`, 3600 bit/s QPSK/AQPSK for FM) and
mode 9 (DIP 1001, `qpsk600`, 600 bit/s QPSK for SSB / 40 m NVIS), both with IL2P+CRC.
Hardware: NinoTNC N9600A4r2, dsPIC33EP256GP502 at 66.36 MIPS, 32 KB RAM, about 165 KB
application flash below the stock bootloader, 57.6 kHz Timer3/ADC clock, 8-bit PWM TX at
259.2 kHz through the stock 8.16 kHz 4th-order Bessel filter, 12-bit ADC RX
(`ours/docs/hardware.md:11-19,84-96`; `ours/docs/research/host-contract-and-ofdm-fm-feasibility.md:39-52`).

Path abbreviations used below:

- `pdn/` = `/home/tf/work124/pdn-soundmodem/`
- `il2p/` = `/home/tf/src/M0LTE.Il2p/` (checkout commit 058c8aa)
- `il2p-pkg/` = `/home/tf/pkg/M0LTE.Il2p/` (newer checkout commit d5cb591, erasure decoding; its `PushBit(bit, confidence)` API is what pdn 0.3.0 uses; same spec vectors plus `Il2pErasureTests.cs`)
- `fec/` = `/home/tf/src/provenance-check/M0LTE.Fec/`
- `spec` = `/home/tf/src/ax25spec/doc/il2p-specification-v0.6.md`
- `mmdvm/` = `/home/tf/src/MMDVM-TNC/` (separate GPL-2.0-or-later C++ implementation; see licence note in section 2.8)
- `ours/` = `/home/tf/src/ninotnc-hello-modem/`

All percentages, levels and occupied-bandwidth (OBW) figures below are facts from the
cited source or measurements of checked-in recordings unless marked "estimate".

## 1. Transmit waveform definitions

### 1.1 Mode parameters

| Item | Mode 9 (`qpsk600`) | Mode 5 (`qpsk3600`) |
|---|---|---|
| NinoTNC switch | 1001 | 0101 |
| Modulation | QPSK, differential / V.26A-style IL2P map | QPSK, differential / IL2P map |
| Symbol rate | 300 baud | 1800 baud |
| Bits per symbol | 2 | 2 |
| Bit rate | 600 bit/s | 3600 bit/s |
| Carrier centre | 1500 Hz | 1650 Hz |
| pdn TX RRC roll-off | 0.35 (default since issue #344) | 0.25 |
| pdn TX RRC pulse span | +/-16 symbols (`PulseSpan = 16`) | +/-16 symbols |
| pdn RX matched filter span | +/-6 symbols | +/-6 symbols |
| pdn DSP rate | 12 kHz (40 samples/symbol) | 12 kHz (6.667 samples/symbol, internally x3 upsampled on the differential path) |
| Framing | IL2P+CRC | IL2P+CRC |
| Radio path | SSB / 40 m NVIS, 500 Hz-class chunk | FM voice channel, mic/speaker or data port |

Sources: `pdn/src/Packet.SoundModem/Modems/QpskModem.cs:6-9,137-163,182-222`;
`pdn/src/Packet.SoundModem/Modems/QpskModulator.cs:30-31,47-58`;
`pdn/src/Packet.SoundModem/Modems/QpskDemodulator.cs:295-326,342-362`;
`pdn/src/Packet.SoundModem/Modems/BpskDemodulator.cs:735-758`;
`pdn/src/Packet.SoundModem/Modems/ModemCatalog.cs:199-217`;
`pdn/docs/05-modes.md:13-15,54-56,126`; `ours/docs/adr/0003-target-modes-5-and-9.md:10-17`.

Note: `pdn/docs/05-modes.md:54-56` lists "Bit rate" as 1200/4800/7200 bps for the
QPSK rows. That is inconsistent with the code and mode names, which use 600/2400/3600
bit/s (baud x 2, `QpskModem.cs:43`). Treat the table's bit-rate column as an error and
the code/names as authoritative.

At 57.6 kHz both symbol periods are exact integers: 192 samples/symbol for mode 9 and
32 samples/symbol for mode 5. Carriers are also exact rational ratios at 57.6 kHz:
1500 Hz = 5 cycles per mode-9 symbol; 1650 Hz = 11/12 cycle per mode-5 symbol. This is
a significant advantage over pdn's 12 kHz choice, where 1800 baud is 6.667
samples/symbol and pdn had to upsample the decode chain x3 to avoid a clean-signal
regression (`pdn/docs/dev/mode-modulation-reference.md:109-155`;
`QpskDemodulator.cs:295-326`). Note the actual Timer3 tick is 57,604 Hz (+72 ppm):
either compute NCO increments for 57,604 Hz or accept +0.1 Hz carrier error, far inside
all tolerances (`ours/docs/design.md:30-46`; `ours/firmware/src/board.h:14-29`).

### 1.2 Symbol mapping, differential encoding and V.26A

IL2P QPSK is differentially encoded: each dibit selects a carrier phase change relative
to the previous symbol. There is no absolute constellation or pilot. The exact map is
the IL2P spec table (`spec:46-55`) and matches pdn's modulator and demodulator:

| Dibit (first bit, second bit) | Phase change |
|---|---|
| 11 | 0 deg |
| 10 | +90 deg |
| 01 | +270 deg (-90 deg) |
| 00 | +180 deg |

pdn implementation: `QpskModulator.cs:5-10,72-82,138-148`; inverse decode table
`QpskDemodulator.cs:469`. Bits are taken from the wire stream left bit first: dibit =
(first_bit << 1) | second_bit. All bytes on the wire are MSB first (`spec:115`). The
modulator starts with cumulative phase 0 and accumulates the selected phase change per
symbol, producing baseband I = cos(phase), Q = sin(phase) (`QpskModulator.cs:72-82`).
Receiver absolute quadrant ambiguity (multiples of 90 deg) is removed by differential
decoding.

pdn labels this map "V.26A" because it is the map NinoTNC and QtSoundModem's V26A
modes use (`pdn/docs/05-modes.md:13,54-56`; `pdn/docs/dev/bench/qtsm-loop.md:191-202,256-260`).
For mode 9 it pairs with QtSoundModem type 16 (`QPSK V26A 600bps`, `SPEED_Q300`). For
mode 5, QtSoundModem uses its legacy type 9 (`QPSK AX.25 3600bd`) because QtSM has no
V26 variant at 3600, and pdn's qpsk3600 still decodes it 10/10. QtSM's legacy 2400 map
(type 10) is a different phase map and does not pair with the V26A map (type 12). The
table above, not the "V.26A" name alone, is the authoritative mapping.

Differential encoding applies to the waveform. "Coherent" is only a receiver detection
method: pdn's coherent path recovers absolute carrier phase with a Costas loop and then
differentially decodes consecutive quadrants; its deployed differential path compares
consecutive symbols directly. The transmitted phase map is identical in both cases
(`QpskDemodulator.cs:8-27`; `CostasLoop.cs:3-18`; `QpskModem.cs:303-310`).

### 1.3 Pulse shaping, filters and carrier synthesis

pdn's QPSK modulator is not constant envelope. It applies a root-raised-cosine (RRC)
pulse to I and Q separately, then mixes to the carrier:

- RRC formula evaluated in symbol periods `t`, roll-off beta:
  `FilterDesign.RootRaisedCosine(t, beta)` (`fec/../M0LTE.Dsp` source at
  `/home/tf/src/provenance-check/M0LTE.Dsp/src/M0LTE.Dsp/FilterDesign.cs:66-89`;
  `pdn/src/Packet.SoundModem/Modems/QpskModulator.cs:89-108`).
- Mode 9 beta = 0.35; mode 5 beta = 0.25 (`QpskModulator.cs:28,47-58`;
  `QpskModem.cs:157-163,205-222`).
- Pulse truncation: +/-16 symbols each side of centre (`PulseSpan = 16`,
  `QpskModulator.cs:30-31`), summed in continuous time so fractional samples/symbol at
  1800 Bd need no resampling (`QpskModulator.cs:13-20,87-101`). There is no window on
  the truncation.
- Output sample: `s[n] = i[n] * sin(carrierPhase) + q[n] * cos(carrierPhase)` with
  carrierPhase incremented by `2*pi*fc/fs` per sample (`QpskModulator.cs:103-108`).
- The whole burst is peak-normalised to amplitude 0.8 full scale; average power varies
  with the symbol sequence because RRC shaping is not constant envelope
  (`QpskModulator.cs:111-136`).
- pdn's transmit audio ends at `ceil(symbolCount * samplesPerSymbol)` samples, i.e.
  about one symbol after the last symbol centre, truncating the remaining RRC tail
  (`QpskModulator.cs:84`; discussion in `Il2pReceiver.cs:119-123` and
  `Qpsk3600TrailerProbe.cs:67-73`). The channel then appends 20 ms of silence before
  unkey (`SoundModemChannel.cs:22-24,3422-3431`). This truncation is why pdn's own
  comments say received IL2P+CRC trailers can be grazed at the end of a burst; a new
  implementation should flush the RRC tail and add the silence tail rather than copy
  the truncation.

Receiver matched filter in pdn is RRC with the same beta, truncated to +/-6 symbols
and normalised to unity DC gain (`BpskDemodulator.cs:735-758`;
`QpskDemodulator.cs:352-362`). The coherent cross-check instead uses a fixed 0.75-baud
low-pass after the mixer (`QpskDemodulator.cs:345-351`).

A dsPIC transmitter can evaluate the same RRC at 57.6 kHz with 192 or 32 samples per
symbol. Because both are integers, a polyphase symbol-to-sample interpolator is
exact. Storing +/-16 symbol coefficients for all 192 mode-9 phases would be 33 x 192
= 6336 coefficients (about 12.7 KB as int16, half that with symmetry); +/-8 symbols
(17 taps, tail amplitude around -46 to -50 dB for beta 0.25/0.35) would reduce this to
about 3.3 KB half-symmetric, at the cost of a small spectral difference that must be
checked against pdn's OBW. Alternatively compute RRC coefficients at boot or use a
finer shared table with interpolation. These are design estimates, not measurements.

### 1.4 Preamble, sync, framing and TXDELAY/tail conventions

The on-air logical bit stream for one frame is built by `Il2pFramer.FrameBits`
(`il2p/Il2pFramer.cs:26-52`; `QpskModem.cs:300-310`):

1. Preamble: `preambleBits = max(32, txDelayMilliseconds * bitRate / 1000)`, rounded
   up to an even number. Style is all zeros (`PreambleStyle.Zeros`), which for QPSK
   forms dibit `00` every symbol, i.e. a 180-degree phase reversal on every preamble
   symbol (`QpskModem.cs:303-309`; `QpskModulator.cs:5-10`). Minimum preamble is 32
   bits = 16 symbols = 53.3 ms at 300 Bd or 8.9 ms at 1800 Bd. A 300 ms TXDELAY gives
   180 preamble bits (90 symbols) in mode 9 or 1080 bits (540 symbols) in mode 5.
2. Sync word: 24 bits `0xF15E48`, MSB first (bits `111100010101111001001000`),
   unscrambled (`Il2pFramer.cs:38-41`; `spec:121-123`; `Il2pCodec.cs:33-34`).
3. Encoded frame bytes from `Il2pCodec.Encode`: header block, payload blocks, optional
   Hamming-encoded CRC trailer, each byte MSB first (`Il2pFramer.cs:43-49`). Details in
   section 2.
4. No HDLC flags, no bit stuffing, no NRZI, no AX.25 FCS appended by the modem, and no
   closing flag. IL2P packets are terminated by the payload count in the header
   (`spec:107-119`). The host datagram is a whole AX.25 frame (addresses, control,
   optional PID and information, without FCS).
5. Back-to-back frames omit the preamble per the spec (`spec:117-119`). pdn's channel
   uses a 30 ms token preamble for a second frame in the same keyup
   (`SoundModemChannel.cs:3329-3330`); one host datagram per keyup need not use this.

TXDELAY and tail in pdn: `SoundModemChannel.CsmaParameters` defaults
`TxDelayMilliseconds = 300`, `TxTailMilliseconds = 20` (`SoundModemChannel.cs:13-24`).
`txDelayMilliseconds` is realised as preamble bits by the modem, not as leading
silence; PTT/radio keyup time is a separate system allowance. pdn's bench guidance:
20 ms is enough for the modems except qpsk2400 facing a NinoTNC (about 100 ms), while a
real radio needs keyup time plus 20 ms, typically 100-300 ms
(`pdn/docs/dev/bench/ninotnc-loop.md:100-141,229-244`). The existing custom firmware
treats TXDELAY as silent keyed lead and TXTAIL as 20 ms silence
(`ours/docs/design.md:59-71`; `ours/firmware/src/app.c:2006-2056`). For the new PSK
modes, define TXDELAY explicitly as preamble duration (real zero-bit symbols) to match
pdn and stock practice, add any PTT lead separately, and keep a 20 ms silence tail
after the flushed RRC end before dropping PTT. Stock NinoTNC preambles are quantised to
16-bit words (`PreamblCnt` in GETALL, `pdn/docs/dev/bench/ninotnc-loop.md:102-105`)
and its receiver needs preamble to pull in its Costas loop, like pdn's coherent path.

### 1.5 Output level, crest and occupied bandwidth

Measured on the checked-in recordings with the same 99% OBW meter used by pdn
(Welch-averaged Hann, 50% overlap, 4096-point FFT at 48 kHz; definition in
`/home/tf/src/provenance-check/M0LTE.Dsp/src/M0LTE.Dsp/OccupiedBandwidth.cs:1-87`):

| Recording | Rate | First-burst peak | First-burst RMS | Crest | Whole-burst 99% OBW |
|---|---|---|---|---|---|
| `pdn/samples/pdn/pdn-mode09-qpsk600-50ms-48k.wav` | 48 kHz | 0.800 | 0.385 | 6.3 dB | 351.6 Hz |
| `pdn/samples/ninotnc/qpsk600.wav` | 48 kHz | 0.176 | 0.087 | 6.1 dB | 398.4 Hz |
| `pdn/samples/qtsm/qtsm-qpsk600.wav` | 12 kHz | 0.500 | 0.264 | 5.5 dB | 468.8 Hz |
| `pdn/samples/pdn/pdn-mode05-qpsk3600-50ms-48k.wav` | 48 kHz | 0.828 | 0.384 | 6.7 dB | 1921.9 Hz |
| `pdn/samples/ninotnc/qpsk3600.wav` | 48 kHz | 0.161 | 0.075 | 6.7 dB | 1886.7 Hz |
| `pdn/samples/qtsm/qtsm-qpsk3600.wav` | 12 kHz | 0.500 | 0.279 | 5.1 dB | 2601.6 Hz |

The pdn figures agree with its own documented measurements: mode 9 at roll-off 0.35 is
352 Hz against the stock NinoTNC mode-9 recording's 398 Hz (whole burst, like-for-like;
the earlier 328 Hz figure was a preamble-heavy mis-measurement and the old 0.20
roll-off was superseded by issue #344) (`QpskModem.cs:139-154`;
`pdn/docs/dev/bench/ninotnc-loop.md:197-223`; `pdn/docs/dev/mode-validation.md:235`).
Mode 5 is about 1.8-2.0 kHz depending on frame/window; pdn's test/comment cites 1808 Hz
for its 0.25 transmission against the TNC's 1887 Hz, and stock measures about
1828-1887 Hz at 1800 sym/s, near the Nyquist floor
(`QpskModem.cs:182-199`; `pdn/docs/dev/bench/ninotnc-loop.md:159-191`).

Consequences:

- Mode 9 99% OBW must stay inside 500 Hz. pdn's 0.35 shape is 352 Hz (about 74 Hz
  spare each side of a 500 Hz chunk); stock is 398 Hz (about 51 Hz each side); QtSM's
  own 600-baud transmission measures 469 Hz under the same meter. The 500 Hz limit is
  a real constraint, not just a published label, and analog/PWM spurs or shaping error
  can consume the margin. pdn's CI enforces <=500 Hz published and never wider than the
  stock recording (`pdn/tests/Packet.SoundModem.Tests/Dsp/OccupiedBandwidthTests.cs:60-75,120-150`).
- Mode 5 has no published NinoTNC OBW figure; pdn treats 3 kHz as the voice-channel
  ceiling (`OccupiedBandwidthTests.cs:77-84`). The measured emission is around 1.9 kHz,
  well inside a 12.5 kHz FM channel.
- Crest factor is about 6-7 dB for these RRC QPSK bursts (peak-normalised). That is
  much larger than a sine's 3.01 dB; pdn explicitly warns that deviation calibration
  with a Bessel-null sine versus data can differ by the crest difference
  (`pdn/docs/dev/mode-validation.md:197`). For mode 5, stock NinoTNC's published
  target deviation is 5.0 kHz peak, but pdn records the provenance as doubtful and
  recommends 2.5 kHz (same 0.4 dB knee, Carson 15.4 -> 10.4 kHz on a 12.5 kHz channel)
  (`pdn/docs/dev/mode-modulation-reference.md:43-50,84-93`;
  `pdn/src/Packet.SoundModem/Modems/FmModeProfiles.cs:52-70`). Deviation is set by the
  radio and audio drive, not by the TNC firmware; our TX should emit a known full-scale
  peak (pdn uses 0.8) and document the level.
- Existing firmware writes PWM around mid-scale by about +/-100 counts of 256
  (`ours/firmware/src/app.c:39,2036-2037`), i.e. roughly 7.6 bits of amplitude range.
  That is equivalent to the 0.8 peak normalisation and gives an early estimate of
  quantisation spurs around -45 dB relative; actual spurs need measurement on the
  board.

### 1.6 Differences between pdn-soundmodem and stock NinoTNC accepted for interop

- Shaping/OBW is not identical: stock mode 9 measures 398 Hz vs pdn 352 Hz; stock mode
  5 sits near 1.83-1.89 kHz vs pdn's 0.25 RRC around 1.8-2.0 kHz. Both decode each
  other on the wired bench: mode 9 10/10 each way, mode 5 12/12 each way
  (`pdn/docs/dev/bench/ninotnc-loop.md:80-94`). Receivers therefore tolerate mismatched
  RRC roll-off; matched filtering is a sensitivity choice, not an interop requirement.
  pdn's receiver A/B confirms a 0.35 matched filter copies real mode-9 bursts better
  than 0.20; mismatched 0.20/0.35 TX/RX pairs were statistically identical on the
  deployed differential detector (`Qpsk600RollOffProbe.cs:24-47,183-201`).
- Header encapsulation differs: pdn's encoder uses Type 1 translated headers when the
  frame is representable and round-trips exactly under CRC, otherwise Type 0; pdn's
  tests state that real NinoTNC captures transmit Type 0 throughout
  (`Il2pCodec.cs:54-89,126-138`; `pdn/tests/Packet.SoundModem.Tests/Modems/Il2pCrcDegenerateHeaderTests.cs:5-15,25-50`).
  The decoder must accept both; a transmitter can use Type 0 for every frame (simplest
  and matches stock) and still interop with pdn.
- RESERVED/max-FEC header bit: pdn sets bit 7 of header byte 0 to 1 by default for
  NinoTNC/Dire Wolf interop because those decoders use the pre-v0.6 bit to select the
  16-parity payload plan; the spec v0.6 example packets leave it clear and pdn's decoder
  ignores it (`Il2pHeaderCodec.cs:140-159`; `Il2pCodec.cs:24-29,58-63`). Our TX should
  set it to 1; our RX should ignore it.
- Preamble length/TXDELAY: pdn's minimum is 32 bits and length follows TXDELAY in ms;
  stock is quantised to 16-bit words and its actual preamble timing can differ. Both
  accepted on the bench; test TXDELAY 0, 20, 100, 300 ms against stock.
- Detection: stock uses a coherent Costas receiver (`QpskDemodulator.cs:18-20`;
  `CostasLoop.cs:3-11`); pdn's deployed receiver is differential (DF-DD for mode 9,
  plain conjugate product for mode 5), with coherent kept as a cross-check
  (`QpskModem.cs:139-154,182-222`; `QpskMultiModem.cs:5-33`). Both recover the same
  wire bits.
- Tail/level: pdn emits 20 ms silence tail and peak-normalises to 0.8; stock recordings
  are around 0.17 peak at the fixed bench capture gain with similar crest. Level is
  not a protocol field; calibrate at the radio.
- Stock quirks to expect on the bench: TXDELAY changes take effect one frame late,
  first frames after a mode change can be unreliable, and SETHW is not acknowledged
  (`pdn/docs/dev/bench/ninotnc-loop.md:358-363`). Idents are not carried inside the
  PSK modes; NinoTNC sends 300 baud AFSK ident 200 Hz above the carrier, and pdn runs
  a receive-only listener for it (`pdn/docs/05-modes.md:138-140`). Not required for
  mode 5/9 data interop.

## 2. IL2P+CRC framing for modes 5 and 9

### 2.1 Overall packet structure and bit order

IL2P packet on the wire (`spec:107-123`; `Il2pCodec.cs:33-46`;
`Il2pFramer.cs:26-52`):

| Field | Size | Notes |
|---|---|---|
| Preamble | variable | All-zero bits for PSK, unscrambled, not part of IL2P encoder |
| Sync word | 3 bytes | `0xF15E48`, MSB first, unscrambled |
| Control and addressing header | 13 bytes | Scrambled, then 2 RS parity bytes appended |
| Header parity | 2 bytes | RS parity over the scrambled 13 bytes |
| Payload blocks | 0-1103 bytes at max | Each block: scrambled data then 16 RS parity bytes |
| Trailing CRC | 4 bytes (IL2P+CRC only) | Hamming(7,4)-encoded CRC nibbles, not RS-protected |

All bytes are transmitted MSB first (`spec:115`). All frame bytes come from
`Il2pCodec.Encode(ax25Frame, appendCrc: true)` for the target modes; there is no
scrambling of preamble or sync, and no bit stuffing anywhere.

### 2.2 Sync word, preamble and receiver sync rules

- Sync word `0xF15E48` (`Il2pCodec.cs:33-34`; `spec:121-123`). Receivers declare a
  match within 1 bit tolerance, i.e. 23 of 24 bits or better. pdn's deframer also
  hunts the complemented word (`~sync`) and inverts the rest of that frame if matched,
  to handle inverted baseband (`il2p/Il2pDeframer.cs:120-134`;
  `pdn/src/Packet.SoundModem/Modems/Il2pReceiver.cs:196-206,211-221,311-316`).
- False sync probability with 1-bit tolerance is 25/2^24 per bit position; at 3600
  bit/s the mean interval is about 186 s, and bad headers are rejected by header RS
  (`spec:123`). Track warm-up of 23 bits before testing the shift register so initial
  zeros cannot match (`Il2pDeframer.cs:110-119`).
- Deframing does not use AX.25 flags or bit stuffing. Frame length is entirely from
  the 10-bit payload count in the header. Back-to-back frames omit the preamble but
  keep their sync word (`spec:117-119`).
- `Il2pDeframer` uses a 16384-byte bit ring and backtracks after failed collections so
  a real frame inside a bogus collection is not lost
  (`il2p/Il2pDeframer.cs:18-25,35-42,207-236`). That ring is too large to copy onto
  the dsPIC; see section 3.

### 2.3 Header format

The 13-byte Control and Addressing field is specified in `spec:129-235` and implemented
in `il2p/Il2pHeaderCodec.cs:23-315`. Exact code-derived layout:

- Bytes 0-5: destination callsign, six DEC SIXBIT characters in bits 0-5 of each byte.
- Bytes 6-11: source callsign, six DEC SIXBIT characters in bits 0-5 of each byte.
- Byte 12: destination SSID in bits 7-4, source SSID in bits 3-0.
- Bit 6 across bytes 0-11 carries subfields: UI bit in bit 6 of byte 0; 4-bit PID
  nibble in bit 6 of bytes 1-4; 7-bit CONTROL subfield in bit 6 of bytes 5-11.
- Bit 7 across bytes 0-11 carries: RESERVED (pre-v0.6 max-FEC) bit in bit 7 of byte 0;
  header type in bit 7 of byte 1; 10-bit payload byte count in bit 7 of bytes 2-11.
- Subfields spanning bytes have their MSB nearest the start of the header; bit
  packing helpers are `SetField`/`GetField` (`Il2pHeaderCodec.cs:287-314`).
- SIXBIT: callsign character value is ASCII - 0x20 (0..63); AX.25 address bytes are
  ASCII shifted left one bit, so SIXBIT = (addressByte >> 1) - 0x20, and address bytes
  must have bit 0 clear and character in 0x20..0x5F
  (`Il2pHeaderCodec.cs:248-260`).

Header types:

- Type 0 (transparent): header fields zero except RESERVED/max-FEC bit and payload byte
  count. The entire AX.25 frame is the payload (`Il2pHeaderCodec.cs:150-159`;
  `spec:133-135`).
- Type 1 (translated): compressed AX.25 header in the 13 bytes and information (not
  the AX.25 header) in the payload. Supported only for no digipeaters, valid SIXBIT
  callsigns, modulo-8 control frames, exact S/U/I mapping and mappable PID
  (`Il2pHeaderCodec.cs:42-148,174-246`; `spec:137-235`). PID nibble map: 0x0 S frame,
  0x1 U frame without PID, 0x2 layer 3, 0x3 -> 0x01, 0x4 -> 0x06, 0x5 -> 0x07, 0x6 ->
  0x08, 0xB -> 0xCC, 0xC -> 0xCD, 0xD -> 0xCE, 0xE -> 0xCF, 0xF -> 0xF0
  (`Il2pHeaderCodec.cs:30-31,177-197,262-285`). SABME and unknown U opcodes fall back
  to Type 0; UI sets the UI bit and carries a PID; other U frames use PID nibble 1.
- Type 1 translation is lossy in a few cases: a single shared C bit (AX.25 command and
  response C bits are both represented by one bit) and layer-3 PID canonicalisation to
  0x20. Under IL2P+CRC the CRC is computed over the original AX.25 bytes but verified
  over the receiver's reconstruction, so pdn falls back to Type 0 unless the type-1
  header round-trips byte-exactly (`Il2pCodec.cs:73-89,126-138`;
  `il2p/tests/M0LTE.Il2p.Tests/Il2pCodecRoundtripTests.cs:224-296`). Frames with both
  C bits clear (common on air from NinoTNC) must therefore be Type 0 under IL2P+CRC.
- Real stock NinoTNC transmits Type 0 throughout per pdn's test notes
  (`Il2pCrcDegenerateHeaderTests.cs:5-15`). pdn receives Type 0 and Type 1.

### 2.4 Scrambler

Packet-synchronous multiplicative scrambler, polynomial x^9 + x^4 + 1, Galois
configuration (`spec:69-106`; `il2p/Il2pScrambler.cs:1-94`):

- Reset to fixed initial conditions at the start of the header and again at the start
  of every payload block; not free-running across the frame, and never applied to
  preamble, sync, RS parity bytes or CRC trailer (`spec:73-81`;
  `Il2pCodec.cs:96-112`).
- Transmit initial state 0x00F, receive initial state 0x1F0; bits processed MSB first.
  The transmit side has a 5-bit Galois delay: it discards the first 5 output bits and
  flushes 5 zero-fed bits at block end so output length equals input length
  (`Il2pScrambler.cs:7-10,14-15,19-63,67-93`).
- RS encoding is applied after scrambling; receive RS decoding happens before
  descrambling, so a single bit error is not spread by the LFSR inside an RS codeword
  (`spec:77-81`; `Il2pCodec.cs:96-112,206-238`).

Use the exact C# file or spec schematic as the bit-level reference; `Il2pScramblerTests`
pins the first 13 wire bytes of the spec S-frame example
(`il2p/tests/M0LTE.Il2p.Tests/Il2pScramblerTests.cs:8-20`).

### 2.5 Reed-Solomon FEC

- GF(2^8), reduction polynomial x^8 + x^4 + x^3 + x^2 + 1 (0x11D), primitive element
  alpha = 2, generator roots alpha^0 .. alpha^(parity-1) (first consecutive root 0).
  Codes are systematic and shortened; data bytes are followed by parity bytes on the
  wire (`spec:59-67`; `fec/src/M0LTE.Fec/ReedSolomon.cs:4-16,19-71,87-130`).
- Header: 13 data + 2 parity = 15 wire bytes; corrects 1 byte error
  (`Il2pCodec.cs:36-40,48`).
- Payload blocks: every block has 16 parity bytes; block layout
  `N = ceil(P / 239)`, `small = floor(P / N)`, `large_count = P - N * small`,
  `large_size = small + 1`; large blocks are transmitted first (closest to the
  header), then small blocks (`spec:237-252`; `il2p/Il2pBlockLayout.cs:11-16,47-61`).
  Each block corrects up to 8 byte errors. With erasure hints, 2*errors + erasures <=
  16 (`fec/src/M0LTE.Fec/ReedSolomon.cs:140-173`).
- Payload block data is scrambled, then parity is computed over the scrambled bytes;
  the 16 parity symbols are appended unchanged (`Il2pCodec.cs:101-112`).
- Maximum payload count is 1023 bytes (`Il2pCodec.cs:42-43`). At P = 1023: N = 5
  blocks, 3 large of 205 bytes and 2 small of 204 bytes, 80 parity bytes, payload wire
  length 1103 bytes. Total IL2P wire: 15 + 1103 + 4 CRC = 1122 bytes = 8976 bits.
- The RS decoder is needed per block; block errors are independently correctable.
  pdn's `Il2pReceiver` feeds soft dibit confidence into the deframer so failed blocks
  can be retried with the weakest bytes as erasures (`pdn/src/Packet.SoundModem/Modems/Il2pReceiver.cs:262-290,350-386`;
  `il2p-pkg/src/M0LTE.Il2p/Il2pDeframer.cs:44-58,95-122,160-216`;
  `fec/src/M0LTE.Fec/ReedSolomon.cs:140-173`). This is an optional sensitivity gain;
  hard-decision errors-only RS is the baseline and is what the spec requires.

### 2.6 Trailing CRC (IL2P+CRC)

- CRC-16/X.25, the same reflected 0x8408 / init 0xFFFF / final XOR 0xFFFF CRC as the
  AX.25 FCS, computed over the entire original AX.25 frame bytes (addresses, control,
  PID, information) before IL2P header translation, scrambling or parity
  (`spec:313-321`; `fec/src/M0LTE.Fec/Crc16X25.cs:3-26`). Existing firmware already
  has this CRC in `ours/firmware/src/modem/ax25.c:6-26`.
- The 16-bit CRC is split into four 4-bit nibbles, high nibble first (CRC3..CRC0);
  each nibble is Hamming(7,4) encoded with a zero MSB padding bit, producing 4 bytes
  (`spec:321-375`; `fec/src/M0LTE.Fec/Hamming74.cs:3-37`; `Il2pCodec.cs:114-121`).
  Encode table: `0x0,0x71,0x62,0x13,0x54,0x25,0x36,0x47,0x38,0x49,0x5a,0x2b,0x6c,0x1d,0x0e,0x7f`;
  decode uses minimum-bit-distance table in `Hamming74.cs:17-27`. Each Hamming word
  corrects one bit error (`spec:341-364`).
- CRC trailer is not part of the payload count, not scrambled and not RS-protected.
  Receiver checks it against its reconstructed AX.25 frame; mismatch means reject for
  an IL2P+CRC mode (`spec:319`; `Il2pCodec.cs:264-274`; `Il2pDeframer.cs:184-205`).
- Plain IL2P (no trailer) is a different link configuration; pdn reads both in
  parallel and withholds plain readings by default except corroborated trailers
  (`Il2pReceiver.cs:30-125,392-429`). Mode 5/9 are IL2P+CRC; strict CRC checking is
  sufficient for the firmware unless plain-IL2P monitoring is later wanted.

### 2.7 Whole AX.25 frame mapping, sizes and airtime

- Input to IL2P is the whole AX.25 frame without flags and without FCS. The current
  host datagram is a whole AX.25 frame (maximum 512 bytes in the v0.2.0 wire format,
  `ours/docs/host-wire-format.md:102,180-193`).
- Type 0 maximum whole frame = 1023 bytes. Type 1 can carry up to 16 header bytes + 1023
  payload bytes = 1039-byte AX.25 frame when representable, but Type 0 is preferred for
  simplicity and stock similarity. pdn throws `ArgumentException` for empty or
  oversized frames (`Il2pCodec.cs:64-89`; `Il2pCodecRoundtripTests.cs:100-129`).
- Wire length = 15 + P + 16 * ceil(P / 239) + 4 bytes with CRC, where P is payload
  count (Type 0: frame length; Type 1: frame length minus 15 or 16).
  For a 512-byte host frame as Type 0: 15 + 512 + 3*16 + 4 = 579 bytes = 4632 bits,
  about 7.72 s airtime at 600 bit/s or 1.29 s at 3600 bit/s, plus preamble, RRC tail
  and PTT tail. For P = 1023: 1122 bytes = 8976 bits, 14.96 s at 600 bit/s or 2.49 s
  at 3600 bit/s.
- Special cases: S frames with no information can have P = 0 (only 15 header bytes + 4
  CRC bytes on the wire); every block layout handles P = 0 with zero payload blocks.
  There is no ACKMODE or special IL2P acknowledgement format: AX.25 RR/UA/SABM etc
  are ordinary AX.25 frames encapsulated the same way. Type 1 does not support SABME,
  digipeaters, modulo-128 windows, unusual PIDs or non-SIXBIT callsigns; those use
  Type 0.

### 2.8 Local oracle vectors and fixtures

| Path | Format / contents | Use |
|---|---|---|
| `spec:380-448` | Three IL2P spec v0.6 example packets (S, UI, I frames), AX.25 and encoded IL2P hex, CRC included, reserved bit clear | Byte-exact encoder/decoder oracle |
| `il2p/tests/M0LTE.Il2p.Tests/Il2pSpecVectorTests.cs:12-30` | Same vectors as hex C# data | Copy into C tests |
| `il2p/tests/M0LTE.Il2p.Tests/Il2pCodecRoundtripTests.cs` | Roundtrip fuzz, Type 0 fallback cases, multi-block sizes 238..1007, degenerate C bits, max blob 1023 | Framing edge cases |
| `il2p/tests/M0LTE.Il2p.Tests/Il2pScramblerTests.cs` | Scrambler/descrambler pinned to S-frame first 13 wire bytes | Bit-exact LFSR |
| `il2p/tests/M0LTE.Il2p.Tests/Il2pBlockLayoutTests.cs`, `Il2pDeframerTests.cs` | Block layout and streaming deframer behaviour | Unit oracles |
| `pdn/tests/Packet.SoundModem.Tests/Modems/Il2pReceiverTests.cs`, `Il2pCrcDegenerateHeaderTests.cs`, `Il2pPlainPassthroughTests.cs` | Receiver semantics, CRC/plain, degenerate headers | Integration oracle |
| `pdn/tests/Packet.SoundModem.Tests/Fixtures/direwolf-il2p-afsk1200-4frames.wav`, `direwolf-il2p-fsk9600-4frames.wav` | Dire Wolf IL2P generated audio (not PSK, framing cross-check) | Third-party IL2P wire cross-check |
| `pdn/samples/pdn/pdn-mode09-qpsk600-50ms-48k.wav`, `pdn-mode05-qpsk3600-50ms-48k.wav` | pdn TX, 48 kHz mono 16-bit WAV, 10 UI frames payload lengths 10..200 bytes (`Q0AAA > TEST`), 50 ms TXDELAY, 1 s gaps, 0.5 s lead-in (`pdn/samples/README.md`) | Our RX oracle and waveform comparison |
| `pdn/samples/ninotnc/qpsk600.wav`, `qpsk3600.wav` | Real NinoTNC firmware 3.44 recordings, 48 kHz mono WAV, 0.17 peak, 40-byte bench frames, one burst per mode (`pdn/samples/README.md`; `pdn/docs/dev/bench/ninotnc-loop.md:70-90`) | Stock TX waveform and OBW oracle, real decoder test |
| `pdn/samples/qtsm/qtsm-qpsk600.wav`, `qtsm-qpsk3600.wav` | QtSoundModem 0.0.0.76 transmissions, 12 kHz mono WAV, 10 UI frames each with `QTSM-<mode>-NN` payload (`pdn/docs/dev/bench/qtsm-loop.md:299-315`; `QtsmInteropTests.cs:65-88`) | Phase-map/interop oracle |
| `pdn/samples/offair/2026-08-21/packet-24738.wav` | Real off-air qpsk600 burst in noise; frame is a 103-byte TARPN ID beacon, hex in `pdn/tests/Packet.SoundModem.Tests/Modems/OffAirQpskTests.cs:29-34` | Stress receiver test (pdn copies with 6 corrected bytes of 8) |
| `pdn/samples/demo/03-qpsk3600-ax25-ui.wav` | pdn demo qpsk3600 UI frame, 48 kHz mono 16-bit WAV, 1.01 s with real preamble/TXDELAY and silence; generated by pdn's TX path (`pdn/samples/demo/README.md`) | Quick single-frame sanity |
| `pdn/tests/Packet.SoundModem.Tests/Modems/QpskLoopbackTests.cs`, `QpskCarrierOffsetTests.cs`, `QpskMultiModemTests.cs`, `NinoTncParityTests.cs`, `OccupiedBandwidthTests.cs`, `Qpsk600RollOffProbe.cs`, `Qpsk3600TrailerProbe.cs` | Executable definitions of pdn expectations | Port test cases |
| `mmdvm/IL2PTX.cpp`, `IL2PRX.cpp`, `IL2PRS.cpp`, headers and `mmdvm/test/tests_il2p_fec.cpp`, `tests_il2p_headers.cpp`, `tests_il2p_sizes.cpp`, `tests_baseline.cpp` | Independent C++ IL2P encoder/decoder with Reed-Solomon (G4KLX, 2023) and tests | Cross-check/oracle; see licence note below before any reuse |

Spec vector hex (from `Il2pSpecVectorTests.cs:12-30`; note these have
`legacyMaxFecBit:false`, while pdn's default TX sets that bit):

```
S-frame  AX25: 968264888AAEE4969668908A946F81
         IL2P: 26574D57F1D2A8F06AF27BAD23BDC07F001D2B
UI-frame AX25: 86A24040404060969668908A94FF03F0
         IL2P: 6AEA9CC20111FC141FDA6EF25391BD476C5454
I-frame  AX25: 968264888AAEE4969668908A9465B8CF303132333435363738
         IL2P: 26136D028CFEFBE8AA942D6A3443353C699F0C755A38A17FA5DAD8F6EA57373DB12AB0DE44A820D01D5A2B38
```

Licence note on `mmdvm/`: `IL2PTX.cpp`, `IL2PRX.cpp` and `IL2PRS.cpp` carry G4KLX copyright
under GPL-2.0-or-later; the Reed-Solomon portion also carries Phil Karn's LGPL notice
(`mmdvm/IL2PTX.cpp:1-17`, `mmdvm/IL2PRS.cpp:1-22`, `mmdvm/README.md:19`, `mmdvm/LICENCE`).
Our repository is GPL-3.0-or-later (`ours/LICENSE`; `ours/README.md:169-175`). The files are
useful as an independent implementation and test oracle, but do not copy them into the
firmware without a deliberate licence/provenance decision. Prefer a clean-room C
implementation from the spec v0.6 and the test vectors above, with `mmdvm/` tests and
M0LTE vectors as cross-checks.

## 3. Receiver design requirements for dsPIC

Facts: pdn's deployed QPSK receiver is differential (DF-DD) with RRC matched filter,
DPLL timing, rotation seed/tracker, fourth-power offset estimator, decision-quality
DCD, seven timing phases and (for mode 9) a nine-branch frequency bank. Stock NinoTNC
uses coherent Costas detection for these modes. pdn's measured stock frequency
tolerance figure, quoted in our ADRs from stock release notes, is about +/-13 Hz for
QPSK 600 (`qpsk600`), compared with +/-25 Hz for BPSK 300, +/-50 Hz for BPSK 1200 and
+/-25 Hz for QPSK 2400 (`ours/docs/adr/0003-target-modes-5-and-9.md:26-33`;
`ours/docs/research/host-contract-and-ofdm-fm-feasibility.md:143-150`). The dsPIC
constraints and most implementation numbers below are estimates.

### 3.1 Front end and fixed-point architecture

Recommended processing chain:

1. ADC at 57.6 kHz, 12-bit unsigned; remove DC with the existing tracked offset
   (`ours/firmware/src/modem/afsk.c:84-90`) or a block mean. Keep the existing Timer3
   57,604 Hz clock; both modes have exact integer samples/symbol.
2. Quadrature downconvert with 32-bit NCO at 1500 Hz (mode 9) or 1650 Hz (mode 5) and a
   sine/cosine table (the existing 256-entry int8 sine table is a starting point but
   may need 16-bit entries for QPSK phase accuracy; `ours/firmware/src/modem/afsk.c:7-35`).
3. Decimate and matched-filter with an RRC filter matching the expected TX roll-off
   (0.35 mode 9, 0.25 mode 5). Direct 57.6 kHz FIR with +/-6 symbols would be 2305
   taps for mode 9 and 385 taps for mode 5; do it as a polyphase decimating RRC or
   first decimate to a low intermediate rate with a cheap CIC/FIR and then match. A
   polyphase RRC producing 8 complex samples/symbol (2400 Hz mode 9, 14.4 kHz mode 5)
   is about 96 MACs per output sample for a +/-6 symbol, 12-symbol-span filter, i.e.
   roughly 0.23 MMAC/s mode 9 and 1.38 MMAC/s mode 5. Coefficient storage for the
   decimating RRC is roughly 2-5 KB int16 per mode. Treat these as estimates to verify
   against actual filter design.
4. Symbol timing, carrier/rotation recovery, differential decision, DCD and IL2P bit
   sink at 300 / 1800 symbols/s. Run the heavy block/symbol work in the main loop
   from a small decimated I/Q buffer, not all in the 57.6 kHz Timer3 ISR: the ISR has
   only 1152 Fcy cycles (17.4 us) per ADC sample (`ours/firmware/src/board.h:21-29`).

Fixed-point scaling: pdn has no AGC in the BPSK/QPSK chain; decisions are signs or
quadrants and scale-invariant, working from -72 dBFS up to clipping for QPSK
(`pdn/docs/dev/receive-levels.md:14-33,88-101`). On the dsPIC, keep a block exponent or
slow RMS/peak normaliser only to keep filter and product accumulators in range; do not
build a fast AGC that pumps on the preamble. 12-bit ADC values with a 16x16 -> 40-bit
MAC and Q15 coefficients are enough for the matched filter; use 32-bit intermediates
for products and accumulators. The RX front end has no analog anti-alias filter on the
board (`ours/docs/hardware.md:94-96`), so the digital channel filter must reject noise
outside the ~500 Hz (mode 9) or ~2.2 kHz occupied band.

### 3.2 Timing recovery

pdn's differential timing uses the quadrant changes of the de-rotated one-symbol
conjugate product to drive a DPLL, with sub-sample crossing interpolation; inertia is
0.94 for acquisition and 0.995 once decision DCD asserts, with seven timing phases at
2.5% symbol steps (`QpskDemodulator.cs:67-87,402-466,674-705,862-871`;
`TimingDiversity.cs:20-80`). Key facts for a dsPIC implementation:

- At 57.6 kHz, mode 9 has 192 samples/symbol and mode 5 32 samples/symbol; after
  decimation to 8 samples/symbol the timing grid is 12.5% of a symbol. Interpolate
  the decision sample with the DPLL fractional phase (linear interpolation is likely
  enough at 8 samples/symbol; pdn's timing diversity shows a couple of percent of a
  symbol matters near the RS threshold). A starting DPLL increment is exactly 1/8
  sample per symbol at the decimated rate; the loop must track crystal error (the
  board's +72 ppm is negligible; allow at least +/-500 ppm for arbitrary peers) and
  transmitter timing.
- Transition timing on a differential QPSK product works on the signal used for
  decisions only after de-rotation; pdn found the un-de-rotated product biased the
  clock under carrier offset (`QpskDemodulator.cs:660-670`). If using a Costas coherent
  loop instead, the DPLL can take quadrant transitions of the absolute symbol stream.
- A simpler early/late Gardner loop at 4-8 samples/symbol is a reasonable starting
  point; validate against pdn's 7-phase performance later. Timing diversity (multiple
  deframers) is optional and RAM-costly; single-phase with interpolation first.

### 3.3 Carrier recovery and frequency offset

Two viable architectures, both producing the same IL2P bits:

- Differential decision-feedback (pdn's deployed path). Mix to baseband, matched
  filter, form the one-symbol conjugate product for timing/offset; decide the current
  symbol against an exponentially averaged decision-remodulated reference
  (`ReferenceMemory = 0.95`, about 20 symbols), with a rotation tracker: per-burst seed
  from a fourth-power offset window, tracker clamp +/-pi/20 per symbol (+/-baud/40:
  +/-7.5 Hz at 300 Bd, +/-45 Hz at 1800 Bd), acquisition gain 0.05 and tracking gain
  0.01 once DCD asserts (`QpskDemodulator.cs:42-114,757-794,795-877,879-962`). The
  fourth-power estimator strips 90-degree data steps, giving an unambiguous range of
  +/-baud/8 (+/-37.5 Hz at 300 Bd, +/-225 Hz at 1800 Bd), and the window averages over
  about 1000 contributing samples (`QpskDemodulator.cs:89-92,1028-1049`). pdn measures
  a single branch copying qpsk600 at +/-30 Hz at +4 dB with a 150 ms TXDELAY, and the
  nine-branch bank covering +/-30 Hz at 300 Bd (+/-step 7.5 Hz) and +/-120 Hz at
  1200 Bd; qpsk3600's half-width was about +/-60 Hz in earlier characterisation
  (`pdn/docs/dev/mode-validation.md:225,230,235`;
  `QpskMultiModem.cs:26-32`; `pdn/docs/dev/archive/qpsk/plan.md:270-274`). A single
  branch with seed/tracker therefore exceeds the stock +/-13 Hz figure with margin,
  which is attractive on the dsPIC because the nine-branch bank is unaffordable in
  RAM/CPU.
- Coherent Costas (stock NinoTNC's method, pdn's cross-check). Second-order
  decision-directed Costas loop with QPSK error `sign(I)*Q - sign(Q)*I`, damping 0.707,
  frequency clamp default 100 Hz; loop bandwidth defaults to 6% of baud, and qpsk3600
  uses 3% = 54 Hz (`CostasLoop.cs:22-95`; `QpskDemodulator.cs:18-20,257-260,367-370`;
  `QpskModem.cs:209-222`). The loop pulls in only a few Hz within a normal preamble
  (pdn's qpsk3600 comment says about 5 Hz; tests use 5 Hz coherent vs 10 Hz
  differential for offset reading), which is insufficient for the worst stock mode-9
  stations unless paired with a frequency bank or a wider loop. pdn's early AWGN
  baseline showed coherent about 1.5-2 dB better than plain single-sample differential
  on qpsk600, but the DF-DD reference closed most of that gap
  (`pdn/docs/dev/archive/qpsk/plan.md:159-202`). For mode 5, audio tones arrive on
  frequency through FM (no RF offset term) and the Costas loop is practical; for mode 9,
  differential with explicit offset tracker is simpler to make robust.

Fixed-point carrier details: complex rotation can be done with a phasor updated by a
small-angle step or CORDIC; quadrant decisions need only signs and `|I|` vs `|Q|`, no
atan2. The fourth-power estimator needs normalisation (divide by magnitude) and two
complex squarings; its angle can be obtained by CORDIC or a lookup. Keep the seed
across a payload where the fourth-power window collapses at low SNR, release it on DCD
falling edge and clear trackers on burst start (`QpskDemodulator.cs:795-877`). Design
target for mode 9 should be at least +/-20 Hz clean and >= +/-13 Hz at the pdn noise
knee; stock peers still cannot hear us if our TX is off frequency by more than their
own tolerance.

### 3.4 Equalisation needs

- Mode 9 (40 m NVIS SSB): pdn has no equaliser; its Watterson results show good
  channels work but Moderate/Poor fading remains equaliser-bound, and the docs call
  this a mode limit for QPSK (`pdn/docs/dev/archive/qpsk/plan.md:193-202,223-235`;
  `pdn/docs/dev/mode-validation.md:42-44`). Stock NinoTNC compatibility fixes the
  waveform; a baseline receiver without equalisation is the right first implementation.
  A short decision-directed equaliser (3-5 symbol-spaced or T/2 taps) is a possible
  later enhancement if off-air multipath tests show losses; it must not assume a
  training sequence richer than the all-reversal preamble, and its fixed-point cost
  and adaptation stability need measurement.
- Mode 5 (FM): no multipath equalisation is expected; the effective channel is the FM
  discriminator audio path (mic/speaker band-limiting and tilt). pdn qpsk3600 decodes
  through its modelled mic path without an equaliser (25/25 at +18 dB CNR) and through
  the data port; an FM receiver's limiter/audio response is the main analog impairment
  (`pdn/docs/dev/mode-validation.md:94,173-175`). No equaliser initially.

### 3.5 AGC, level handling and DCD

- Angle/quadrant slicers are scale-invariant, so no strict AGC is required in
  principle (`receive-levels.md:88-101`). In fixed point, a slow block normalisation
  (or keeping an exponent) prevents overflow; avoid clipping in the ADC and in the
  mixer/products. Existing firmware AFSK expects a strong signal; for SSB HF inputs
  the ADC level can be much lower, so use the board's RX gain RG switch or digital
  scaling and verify sensitivity down to low ADC counts.
- DCD: pdn's differential path uses decision quality, not transition timing: take the
  fourth power of the unit decision phasor, average over 32 symbols, assert at 0.55
  and release at 0.10 (`QpskDecisionDcd.cs`; described in
  `pdn/docs/dev/mode-validation.md:230`). This is cheap in fixed point and avoids
  false DCD on the all-reversal preamble and noise. Reset the IL2P deframer when the
  carrier has gone, using both DCD and in-band energy (DCD alone can dip mid-burst on
  qpsk3600 and drop frames; `QpskModem.cs:93-128`). Energy-busy detection on the band
  is also needed for `CHANNEL_BUSY` / occupancy events.

### 3.6 IL2P receive architecture, RS cost and buffers

- Streaming receiver: hunt 24-bit sync with 1-bit tolerance (and optionally
  complement) on the demodulated bit stream; collect 15 header bytes; RS-decode
  header with 2 parity; descramble 13 bytes; read payload count and header type;
  compute block layout; collect each block (data + 16 parity), RS-decode, descramble
  and append to frame buffer; after all payload blocks collect 4 CRC bytes, Hamming
  decode, recompute CRC-16/X.25 over reconstructed AX.25 frame, compare; emit whole
  frame to host or discard. Type 0 payload is the frame; Type 1 reconstructs the
  15/16-byte AX.25 header from header fields and appends payload.
- Do not copy pdn's 16 KB backtracking ring. On failure replay is a rare sensitivity
  feature; a compact 16-bit sync shift register plus a frame buffer of max wire length
  is enough initially. For 512-byte host datagrams, max Type 0 wire = 579 bytes; for
  full IL2P max = 1122 bytes. A single active collection buffer of 1122 bytes plus a
  decoded frame buffer of up to 1039 bytes covers the worst case; half that covers the
  512-byte datagram limit. Synchronous state machine with byte collection at bit rate
  (600 bit/s = 75 bytes/s; 3600 bit/s = 450 bytes/s) is trivial CPU.
- RS decoder cost estimate: GF(256) log table 256 bytes and exp table 510 bytes (768 B
  total, can live in flash); header parity polynomial 2 bytes and payload generator 16
  bytes. Syndromes are 16 GF multiplies per byte of codeword (up to 255 bytes) = about
  4080 GF multiply-accumulates for a full payload block; Chien search is another
  255 x 16 = 4080 if errors are found; Berlekamp-Massey and Forney add a few hundred.
  Each GF multiply via log/exp tables is 2 table reads + add/xor. Estimate 5-20
  cycles per operation on dsPIC33E, so roughly 0.1-0.5 M cycles (2-8 ms at 66.36
  MIPS) per damaged 255-byte block, less for a clean block (syndromes only, about
  0.03-0.1 M cycles). A maximum 5-block frame is roughly 10-40 ms of RS work, against
  14.96 s airtime at 600 bit/s or 2.49 s at 3600 bit/s; a 512-byte frame has 3 blocks
  (about 5-25 ms) against 7.72 s / 1.29 s airtime. These are hand estimates; measure on
  target. Soft-erasure retries multiply this by the number of attempts (pdn's
  erasure path is optional; start with errors-only; `il2p-pkg` `Il2pErasureTests.cs` is
  the oracle if added later).
- CRC-16 and Hamming decode are negligible (16-bit/byte table loops). Header RS
  decode is one 15-byte codeword with 2 parity.

### 3.7 RAM, flash and CPU budget estimates

All numbers in this table are estimates unless marked fact; they assume a single-mode
image, 57.6 kHz fixed point, one RX phase first, host max datagram 512 bytes.

| Item | Estimated RAM | Notes |
|---|---|---|
| Existing host transport rings and protocol state | about 5-7 KB | Existing UART RX 1024 + TX 2048 rings (`ours/docs/design.md:115-122`), 4 x 512 datagram queue plus event/state structures. Measure current linker map. |
| TX staging: AX.25 frame + IL2P wire + symbols | about 1.5-2.5 KB | 512 frame + up to 579 wire bytes (or 1039 + 1122 for full IL2P max); TX DSP state < 0.5 KB; RRC coefficient tables live in flash |
| RX front end: NCO, mixer, decimating RRC history, decimated I/Q ring | about 1.5-3 KB | Filter history length depends on polyphase design (e.g. 12-symbol span at 57.6 kHz); block buffers |
| RX demod state: DPLL, seed/tracker, DCD, timing phases | < 0.5 KB single phase; about 1 KB for 7 phases | Complex reference, rotation, DCD average, ring of samples |
| RX IL2P: wire collection, decoded frame, RS codeword/scratch, header/CRC | about 2-2.5 KB | 1122 wire + 1039 frame + 255 codeword + stack scratch; about 1.2-1.5 KB if capped at 512-byte datagrams |
| Stack and misc | about 1-2 KB | RS Berlekamp-Massey/Chien arrays on stack; avoid deep recursion |
| Total single phase, 512 B datagrams | about 11-16 KB | Leaves roughly half of 32 KB RAM; multi-phase deframers and full 1023-byte support push toward 18-24 KB |

Fact: pdn's receiver uses 16384-byte ring buffers per deframer and seven timing
phases, plus a nine-branch bank for mode 9 (`Il2pDeframer.cs:35-42`;
`QpskModem.cs:47-58`; `QpskMultiModem.cs:26-32,133-167`), which is far beyond the
dsPIC's 32 KB. The design must simplify (single branch, single deframer phase, no
large backtracking ring) rather than port pdn structurally.

Flash estimate: the v0.2.0 application is 21.6 KB of code and data (`ours/docs/status.md`; includes the native host layer and 1200 AFSK mule).
IL2P+CRC encoder/decoder + RS + Hamming + CRC + deframer is roughly 4-8 KB code and
about 1 KB constant tables; RRC coefficient tables for TX and RX are the variable
cost, roughly 3-13 KB for TX span +/-8 to +/-16 and 2-5 KB for RX polyphase matched
filter per mode; QPSK DSP and glue roughly 3-8 KB. Total new flash estimate about
15-35 KB, still comfortably inside the roughly 143 KB application region left
below the bootloader after v0.2.0, but verify the actual linker map and stock
bootloader boundary (`ours/docs/design.md:30-41`;
`ours/docs/research/host-contract-and-ofdm-fm-feasibility.md:39-52`).

CPU estimate: TX RRC is 17 or 33 MACs per 57.6 kHz sample (about 1.0-1.9 million
MAC/s) plus one sine/cos lookup and PWM write, a few percent of 66 MIPS with the DSP
MAC unit. RX front end is the mixer per sample plus decimating RRC about 0.2-1.4
million MAC/s depending on mode and output rate, plus symbol-rate tracking/rotation
work (hundreds of operations per symbol; mode 5 at 1800 symbols/s is still small), so
front end plus demod is likely under 20-30% CPU. IL2P bit handling and RS are bursty
per frame/block as estimated above. The tight point is the Timer3 ISR: keep per-sample
work to ADC read + mixer/decimator accumulation or move samples to a ring and run DSP
in the main loop; measure worst-case ISR cycles early.

## 4. Staged implementation plan and oracle comparisons

### Stage 0 - Portable IL2P+CRC core and host tests

Implement in plain C (portable, no dsPIC headers; proposed location
`firmware/src/modem/il2p.c/.h` in a later change, not touched here) with host unit
tests compiled by gcc and run by `make host-test` alongside existing tests:

- Scrambler/descrambler (poly x^9+x^4+1, initial states, 5-bit delay/flush, per-block
  reset, MSB first).
- Header encode/decode: Type 0 first; decode both Type 0 and Type 1. Start TX with
  Type 0 for every frame (matches stock NinoTNC, always CRC-exact, simpler) and set
  the RESERVED/max-FEC bit to 1; optionally add Type 1 exact encoder later to save
  15/16 bytes on UI/I/S frames.
- SIXBIT packing, PID nibble mapping, S/U/I control subfields, header bit placement.
- Block layout formula, RS encoder/decoder (GF(256) 0x11D, fcr 0, 2 header parity, 16
  payload parity, errors-only correction; optional erasure API later), Hamming(7,4)
  CRC trailer encoding/decoding, CRC-16/X.25 using existing `ax25_crc16`.
- Streaming deframer: sync hunt 1-bit tolerance (and optionally complement), collect
  header/payload/CRC, length validation, max sizes, reject bad RS/CRC, return whole
  AX.25 frame without FCS.
- Tests: spec S/UI/I vectors with `legacyMaxFecBit=false`; pdn/M0LTE default vectors
  with bit set; random roundtrips across Type 0/Type 1; degenerate C bits fall back to
  Type 0 under CRC; Type 0 fallback for digipeaters/PID/SABME; single-byte header
  correction and 8-byte payload correction; multi-block 238/239/240/512/1023; CRC
  Hamming single-bit absorption; wrong CRC/length/RS rejection; sync tolerance and
  inverted stream; maximum-size buffers. Cross-check against both M0LTE checkouts and
  the `mmdvm/test/tests_il2p_*.cpp` cases; implement clean-room rather than copying
  GPL/LGPL source unless a licence decision is recorded first.

### Stage 1 - Bit-level oracle against pdn

- For a common AX.25 UI frame (e.g. `Q0AAA > TEST`, 40-byte ASCII payload as in
  pdn's bench/samples), compare our encoded IL2P wire bytes byte-for-byte with pdn
  `Il2pCodec.Encode` output (forcing the same `legacyMaxFecBit` and header type
  policy; pdn defaults to Type 1 when exact, so either compare against Type 0 output
  from our encoder via pdn's decoder or force pdn fallback frame).
- Compare our full `Il2pFramer.FrameBits` output for preamble lengths 32/180/1080 and
  sync word with pdn's bit array; feed both directions through each other's deframers.
- Confirm the 512-byte host datagram -> 579-byte wire / 4632-bit packet path and airtime
  calculation (7.72 s mode 9, 1.29 s mode 5) matches expected events.

### Stage 2 - Fixed-point QPSK TX modulator (shared engine, both modes)

- Parameterise roll-off, carrier, symbol rate, RRC span; generate TX audio at 57.6 kHz
  in a host test harness from the same C code, write WAV, and compare:
  - pdn `qpsk600` / `qpsk3600` receiver decodes our frames (use pdn tests/fixtures
    style; pdn `QpskModem` can decode WAVs or `sm-decode`).
  - stock NinoTNC (via sound card/CM108 loop) decodes our frames; both stock modes;
    reply frames decode in our RX later.
  - 99% OBW measured like pdn (`OccupiedBandwidth.Measure` definition): mode 9 <= 500
    Hz, aim close to pdn's 352 Hz and inside stock 398 Hz; mode 5 inside 3 kHz voice
    channel and near stock ~1.9 kHz.
  - Crest, peak/RMS, symbol rate, carrier frequency; preamble lengths 0/20/100/300 ms.
  - Trailing RRC flush and 20 ms silence tail; no click at start/end.
- Decide sample/amplitude quantisation (8-bit PWM output scaling) by simulating
  quantisation and measuring the generated WAV/board output spectrum.

### Stage 3 - Fixed-point QPSK receiver

Order recommendation: the shared engine serves both modes. Mode 5 RX first is the
easier DSP bring-up: FM audio arrives on frequency (no frequency offset bank needed),
1800 Bd at 57.6 kHz is exactly 32 samples/symbol, and it exercises RRC matched filter,
timing recovery, IL2P deframer and RS end to end. Mode 9 RX follows, adding the
carrier offset seed/tracker and the 500 Hz/SSB acceptance tests; if 40 m SSB is the
first operational goal, swap the order, because pdn's qpsk600 is the most proven
oracle and its CFO tracking is the main extra design item.

Oracle comparisons and pass criteria:

- Host simulation of exact C fixed-point demodulator feeds WAVs:
  `samples/pdn/pdn-mode09-qpsk600-50ms-48k.wav`, `pdn-mode05-qpsk3600-50ms-48k.wav`,
  `samples/ninotnc/qpsk600.wav`, `qpsk3600.wav`, `samples/qtsm/qtsm-qpsk600.wav`,
  `qtsm-qpsk3600.wav`. Check frame contents (pdn samples payloads `PDN ...`; QtSM
  payloads `QTSM-...`; NinoTNC corpus frames are bench frames) and counts.
- pdn off-air `samples/offair/2026-08-21/packet-24738.wav`: expected one 103-byte
  TARPN ID beacon, CRC valid; this is near the RS limit and catches fixed-point
  precision/timing losses.
- Frequency offset sweep: mode 9 at least +/-13 Hz (stock tolerance), target +/-30 Hz
  with margin; mode 5 +/-60 Hz or better; verify sign/measurement if metadata exposes
  `rx.freq_offset_hz`. For mode 5 FM, also test small audio-frequency offsets if using
  data port.
- Noise/level sweeps: replicate pdn AWGN ladders/levels around the mode knees; check
  fixed-point vs float loss and no clipping at full-scale ADC; test weak input levels.
- Sample-clock error: test +/-500 ppm (matching existing AFSK validation target) or
  stronger; plus DC offset and level changes. Note the board's +72 ppm is well inside.
- Timing/preamble sweep: TXDELAY 0, 20, 100, 300 ms from pdn and stock; mode 9 minimum
  preamble 32 bits; stock transmit acquisition; our RX acquisition from short preambles.
- Bit-level IL2P cross-check: pdn deframer on our bits, our deframer on pdn bits, both
  for headers Type 0/Type 1, reserved bit set/clear, degenerate C frames, bit errors
  within RS budget, CRC trailer errors.

### Stage 4 - DsPIC port, hardware and radio validation

- Measure ISR cycles and stack/RAM/flash with XC16 map; verify no watchdog starve;
  keep host protocol deterministic timing.
- Board loopback: PWM TX -> Bessel filter -> audio capture -> spectrum analyzer; check
  mode 9 99% OBW, spurs, harmonics, in-band flatness, envelope ramp, 8-bit
  quantisation; mode 5 same plus deviation calibration.
- Closed sound-card loop with stock NinoTNC both directions, all frame sizes including
  512 bytes, TXDELAY and frequency-offset sweeps, then real radio tests (40 m NVIS SSB
  for mode 9, FM voice for mode 5); record firmware-only GETALL counters and capture
  evidence. RF effects (SSB ALC/compression/splatter, FM deviation/IF, NVIS fading)
  cannot be signed off in a wired loop (`ours/docs/adr/0005-validation-oracle-and-closed-loop-bench.md:16-34`).

### Risks and mitigations

- **Mode 9 500 Hz OBW:** pdn 352 Hz, stock 398 Hz, QtSM 469 Hz leave limited margin.
  Risks: RRC coefficient truncation, fixed-point quantisation, 8-bit PWM spurs,
  envelope discontinuities, Bessel filter phase/ripple, radio ALC. Mitigate by matching
  pdn's 0.35 RRC and OBW meter, measuring both baseband and radio spectrum, adding
  smooth burst edge ramps and tail flush, and keeping amplitude at full pdn-like
  headroom without clipping.
- **TX cleanliness and 8-bit PWM:** existing PWM gives about +/-100 counts (~7.6
  effective bits) around mid-scale; quantisation/spurs and PWM images at 57.6 kHz
  sample update / 259.2 kHz carrier. The 8.16 kHz 4th-order Bessel filter strongly
  attenuates the 259.2 kHz carrier and its harmonics, but cannot remove in-band
  quantisation spurs, periodic limit cycles, DC offset or hard key clicks. Measure
  spectral regrowth and EVM on hardware; consider dithering or lower-carrier
  higher-resolution PWM only if measurements demand and fit the filter; do not assume
  8-bit is sufficient without measurement.
- **Frequency offset and tuning:** stock mode 9 receiver tolerance is only about +/-13
  Hz; our TX must be accurately on frequency (SSB dial tuning dominates), and our RX
  should cover at least +/-25-30 Hz to hear off-frequency stock stations. Differential
  tracker/seed in fixed point is the main design work; verify with shifted audio and
  measure the tracker range/accuracy at low SNR.
- **8.16 kHz filter and analog path:** passband flatness/group delay across mode 5's
  ~700-2600 Hz and mode 9's ~1300-1700 Hz; Bessel filter is not brick-wall; RX has no
  anti-alias filter; TX AC coupling; FM mic/speaker tilt and deviation uncertainty
  (5.0 kHz stock figure disputed, pdn recommends 2.5 kHz). Verify with board spectrum
  and radio measurements; do not rely on the sound-card loop for RF compliance.
- **Fixed-point DSP loss and CPU:** all cycle/RAM estimates are hand estimates; pdn's
  receiver is float with 7 timing phases and 9 branches, ours is fixed point single
  branch. Budget headroom, measure on target, and keep the C core host-testable so
  float vs fixed point can be A/B tested on the oracle WAVs.
- **Trailing CRC and tail truncation:** pdn's own comments record frames failing only
  the CRC trailer because the transmit pulse truncates at the end of the burst
  (`Il2pReceiver.cs:119-123`; `Qpsk3600TrailerProbe.cs`). Flush RRC tails and provide
  tail silence; test last-byte/CRC integrity against pdn and stock.
- **Interop differences:** Type 0 vs Type 1, RESERVED bit, roll-off mismatch, preamble
  quantisation and stock firmware quirks. Decode both header types and ignore
  RESERVED; transmit Type 0 with bit set; validate against real stock NinoTNC with
  firmware revision recorded (v3.44 in local fixtures).

## 5. Validation status and proof level

- pdn-soundmodem `qpsk600` has been in on-air use for months and is widely proven; it
  is the primary waveform and framing oracle (`ours/docs/adr/0005-validation-oracle-and-closed-loop-bench.md:8-14`;
  pdn's local mode table still labels it "Bench" with corpus/caveat wording at
  `pdn/docs/05-modes.md:54`, while its fixtures include real NinoTNC, QtSM and off-air
  captures).
- pdn-soundmodem `qpsk3600` is bench/corpus-level in its docs: `pdn/docs/05-modes.md:56`
  labels it "Bench - corpus; not yet proven on air". Note that the local validation
  ledger later records one on-air connected session with GB7RDG on 2026-09-26
  (`pdn/docs/dev/mode-validation.md:254`), so its on-air evidence is much thinner than
  qpsk600's. Treat stock NinoTNC interoperability confirmation as required for mode 5.
- Stock NinoTNC interop on pdn's wired bench: mode 5 12/12 each way, mode 9 10/10 each
  way (`pdn/docs/dev/bench/ninotnc-loop.md:80-94`); QtSM interop: qpsk600 10/10
  qtsm->ours and 8/10 ours->QtSM (QtSM receiver-side marginality), qpsk3600 10/10 both
  ways (`pdn/docs/dev/bench/qtsm-loop.md:191-202,261-269`). Our firmware still needs
  its own bench evidence against both oracles before claiming compatibility.
