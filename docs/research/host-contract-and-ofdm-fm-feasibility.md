# Research note: Packet.ModemHost and OFDM-FM on NinoTNC hardware

Date: 2026-12-20. This records the feasibility discussion behind ADRs 0001
to 0005. Nothing here is implemented in the v0.1.0 KISS hello-world image.

## Sources read

- Blog: <https://m0lte.uk/posts/after-kiss-host-interface/>
- Contract: <https://github.com/packet-net/modem-host/blob/main/docs/contract.md>
- `M0LTE.OfdmFm` source and docs, especially `README.md`,
  `docs/station-design.md`, `docs/adaptation-protocol.md`,
  `StandardFormats.cs`, `Station*` and `TrackedReceiver.cs`
- `pdn-soundmodem` mode catalogue and `QpskModem.cs` for `qpsk600` and
  `qpsk3600`
- The N9600A4r2 schematic analysis in `docs/hardware.md` and the stock
  v3.44 bootloader/audio setup

## 1. What the host contract needs from hardware

`Packet.ModemHost` is an in-process C# interface, but the obligations are
transport-independent:

- A modem clock used by every event; event timestamps must remain valid
  across transport delay.
- `SetIdentity`, `Send`, `Cancel`, `Snapshot`; every accepted datagram ends
  in exactly one `Transmitted` or `Dropped`; cancellation only before a
  burst is built; queue pressure and `Congestion`; `Closed` semantics.
- Capability flags that let the host branch when a feature is absent.
- Plain-modem profile: fixed rate and room, `LinkState.Configured`,
  `ExactTransmitted` where honest, `ChannelBusy`, optional cancel,
  congestion, occupancy and snapshot.
- Adaptive profile: per-address link state, path reports, failed-burst
  hints, per-address queues, occupancy and reporting.

There is no wire format in the contract. A serial form must add framing,
reliable ordered delivery, flow control and a session lifetime. A
KISS-independent binary framing is preferred (ADR 0001).

### Resource estimates on the stock board

- CPU: 66.36 MIPS, 32 KB RAM, about 165 KB application flash below the
  stock bootloader, no FPU.
- A compact host layer (tag table, two queues, fixed link state, counters,
  event serialisation) costs well under 4 KB RAM and a few KB flash.
- Per-neighbour carrier-quality state from `LinkAdaptation` is 333 values
  per neighbour for 64 neighbours, over 42 KB even as int16. A stock-board
  implementation would need a much smaller neighbour table and coarser
  quality representation.
- A 30 s airtime queue at 70 kbit/s is about 260 KB of datagrams; queue
  limits must scale to the MCU. At 600 bit/s or 3600 bit/s the stock
  32 KB RAM is not the primary problem for a plain profile.

### Bootloader entry

Stock `flashtnc.py` sends three GETALL KISS frames, probes with `R`, then
sends `C0 0D 37 C0`. The stock bootloader itself is not KISS: after entry
it uses raw ASCII commands (`K`, `V`, `Z`, `R`) and Intel HEX lines.

Dual-path recommendation (ADR 0002): native `EnterBootloader` message plus
a small idle-state detector for the literal legacy `C0 0D 37 C0` bytes.
If native frames begin with a `0x00` COBS delimiter, idle non-`0x00` bytes
can be scanned for the legacy sequence without colliding with native
frames. This keeps stock `flashtnc.py` usable as a recovery path while the
host API remains entirely KISS-free. A new flasher utility speaks the
native protocol to enter the bootloader, then the stock bootloader
protocol.

## 2. OFDM-FM feasibility on the stock dsPIC

### What M0LTE.OfdmFm uses

- 48 kHz audio; 2048-point FFT; 64-sample cyclic prefix; 2112 samples per
  symbol (44 ms); 333 carriers spanning up to 8 kHz; carrier spacing
  23.4375 Hz.
- 256 formats: 8 bands (top 8, 6.5, 5, 4, 3, 2, 1.5, 1 kHz) x 32 rungs,
  BPSK through 1024-QAM, LDPC code up to 30 iterations, interleaver, CRC.
- Bursts up to 252 payload symbols (11.1 s), multi-datagram bursts capped
  at 2.5 s by `BurstCeilingSamples`; 3 openings (full, <=3 kHz, <=1.5 kHz).
- Live station receive ring: 786,432 float samples (16.4 s, about 3.1 MB as
  floats; 1.5 MB even as int16). Tracked receiver keeps whole-burst arrays
  and does repeated symbol passes, delay-curve resampling and fine
  tracking; renderer buffers were about 8 MB.
- Measured reference points from the design docs: dense 2.4 s burst took
  about 0.4x airtime on a 12-thread desktop after optimisation; a Pi 4
  takes about 1.13 to 1.4x airtime on dense formats with workers.

### Stock-board arithmetic

- One 44 ms symbol at 66.36 MIPS gives about 2.9 million cycles. A single
  fixed-point 2048-point complex FFT is roughly 0.1 to 0.25 million cycles
  when written carefully, so one transform per symbol is feasible. Multiple
  passes, resampling, demapping 333 carriers with high-order QAM, and LDPC
  are much more expensive.
- A complex int16 2048-point FFT buffer is 8 KB; one 2112-sample int16 input
  buffer is 4.2 KB. That consumes a third or more of the 32 KB before LDPC,
  queues, state and stack.
- A 2.5 s top-rate burst is 120,000 samples (240 KB at 16-bit). A top-rate
  70.4 kbit/s, 2.5 s burst carries about 22 KB of information bits and well
  over 100 kbit of coded soft bits; 4-bit LLRs alone can exceed 50 KB.
- LDPC blocks hold up to 24 x 352 = 8448 information bits; larger codewords
  and decoder scratch are tens of KB at the bigger lifting sizes.
- 48 kHz clock: 7.3728 MHz does not divide to 48 kHz with an integer PLL
  divider, but alternating Timer3 periods of 1382 and 1383 cycles gives an
  exact average 48 kHz with negligible jitter.
- Analog: the TX Bessel filter is 3 dB down at about 8.16 kHz, so carriers
  near 8 kHz are attenuated and phase-shifted; the MCP6004 has 1 MHz GBW
  and 0.6 V/us slew; the RX path has no anti-alias filter; PWM is 8-bit in
  the current edge-aligned implementation. Top-band 1024-QAM formats are
  unlikely to be clean enough on the stock analog path.

### Conclusion

- Full adaptive OFDM-FM (all 256 formats, top rates, full station state
  and multi-pass tracker) is out of scope on the stock 256GP.
- A reduced compatible subset is plausible as a research spike: opening and
  header detection, reports and identification, lower bands (roughly 1 to
  3 kHz), BPSK/QPSK/low-to-mid rungs, short bursts, streaming fixed-point
  FFT, sequential LDPC blocks, small neighbour table, no 16.4 s ring and no
  multi-pass tracker. It should be evaluated against resource budgets and
  on-air compatibility before promising anything.
- A 512GP502 adds memory and is the better stock-socket vehicle for that
  experiment, but does not change the CPU class or analog limits.

## 3. Modes 5 and 9

Confirmed targets from the stock NinoTNC v3/4.44 mode table:

| Mode | DIP | Stock name | Rate / baud | Centre | Notes |
|---|---|---|---|---|---|
| 5 | 0101 | 3600 AQPSK IL2Pc | 3600 bit/s, 1800 baud | 1650 Hz | FM voice channel, about 5 kHz deviation; pdn-soundmodem `qpsk3600`, roll-off 0.25 |
| 9 | 1001 | 600 QPSK IL2Pc | 600 bit/s, 300 baud | 1500 Hz | SSB / 40 m NVIS; pdn-soundmodem `qpsk600`, roll-off 0.35 default |

Both are IL2P+CRC. `pdn-soundmodem`'s source describes `qpsk600` as the
300 baud, 1500 Hz mode 9 and `qpsk3600` as the 1800 baud, 1650 Hz mode 5.

### Mode 9 constraints

- **500 Hz chunk:** the emission must stay inside a 500 Hz occupied chunk,
  not merely inside a 2.7 kHz SSB passband. `pdn-soundmodem` comments cite
  a stock mode-9 recording at roughly 398 Hz whole-burst occupied
  bandwidth and its own 0.35 roll-off shaping at roughly 352 Hz. Maintain
  margin inside 500 Hz and measure baseband spectrum, spurs and envelope.
- **Frequency accuracy and tolerance:** stock release notes quote maximum
  frequency mismatch of about +/-13 Hz for QPSK 600 (and +/-25 Hz for BPSK
  300, +/-50 Hz for BPSK 1200, +/-25 Hz for QPSK 2400). Two SSB radios on
  40 m add tuning error and drift. A custom receiver can widen frequency
  search and carrier tracking to hear stock stations that are off
  frequency, but a stock receiver at the other end remains limited by its
  own tolerance. A custom waveform with better tolerance would not be
  stock-compatible on air.
- **TX cleanliness:** baseband RRC shaping, PWM quantisation, MCP6004
  linearity, envelope ramps and no-clicks PTT; radio ALC/compression and
  real splatter require radio plus spectrum measurement beyond the sound
  card loop.

### Validation oracle

- `pdn-soundmodem` is the primary oracle. Its `qpsk600` and `qpsk3600`
  modes, IL2P+CRC framing and test fixtures can generate reference audio,
  decode our transmissions and produce deterministic pass/fail results in
  CI without hardware. `qpsk600` has been in on-air use for months and is
  widely proven; `qpsk3600` is bench/corpus proven at the time of writing,
  so a stock NinoTNC remains the interoperability confirmation.
- The closed sound-card loop can inject frequency offset, drift, AWGN,
  level changes and band limiting, and capture our output for OBW/EVM
  analysis. It cannot sign off RF effects.

## 4. Bench board on pi@radio3

Read-only inspection on 2026-12-20, without flashing:

- `/dev/ttyACM0` is the MCP2221A bridge on the NinoTNC; no process held it.
- KISS GETVER returned `3.44` (`C0 E0 33 2E 34 34 C0`).
- KISS GETALL returned `=FirmwareVr:3.44=SerialNmbr:(blank)=UptimeMilS:...=BrdSwchMod:040F0002=...`
  with no RX/TX counters.
- Firmware 3.xx means a dsPIC33EP256GP502 (256GP, board revision 04). It
  matches the current repository image and 256GP bootloader blob. A 512GP
  would report 4.xx and use the 512GP bootloader at PC 0x054400.
- A CP2102 USB-UART is also present on `/dev/ttyUSB0`; it belongs to an
  unrelated project and is not to be used.
- No sound card is available yet; the closed-loop audio bench was a
  theoretical question. `/proc/asound/cards` showed only the Pi onboard
  headphone and HDMI outputs. It can be wired up later.
- No radio is connected. Flashing this 256GP unit is permitted by the owner
  for testing; no bootloader entry or flashing was attempted during this
  read-only inspection, so the bootloader version and package marking
  remain unverified.

Inspection without flashing can establish the variant:

- Stock firmware version via KISS GETVER/GETALL: 3.xx indicates 256GP,
  4.xx indicates 512GP (2.90 was also a 512GP-era exception).
- Bootloader `V` reply after entering bootloader: lowercase (`b`/`d`) is
  256GP, uppercase (`B`/`D`) is 512GP.
- Package marking on the dsPIC, and the stock hex target signature line:
  256GP uses `:102800002f08...` under extended address 5; 512GP uses
  `:108800002f08...` under extended address 0x0A.

The ZIF-socket board with populated ICSP pins is useful for last-resort
recovery, but there is currently no PIC programmer; keep the stock
bootloader and a tested entry path intact.

## 5. Open questions to settle before coding the host layer

1. Final framing choice: COBS + CRC with leading `0x00` delimiter and a
   reliable session layer, or another binary framing.
2. Message schema and session rules: sequence/ack window, credits, maximum
   frame size, heartbeat/lease, Close and reconnect behaviour.
3. Whether both legacy flashtnc-compatible entry and native bootloader
   request are accepted (recommended), and the new flasher utility's shape.
4. Mode image strategy: build-time mode selection (recommended) vs switch
   or management command; names and capability statement per image.
5. Which mode is implemented first. Mode 5 (FM 3600) is the easier DSP
   path; mode 9 (SSB 600) carries the frequency-tolerance and 500 Hz
   compliance requirements and has more immediate radio value.
6. Sound-card wiring when available. Flashing is already permitted on the
   spare 256GP TNC; the CP2102 on `/dev/ttyUSB0` is unrelated and ignored.
