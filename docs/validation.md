# Validation and bench evidence

This records the test coverage and measured results for the firmware, the
prototype native host protocol, the fixed-point QPSK engines and the
single-mode images. Technical details are in `docs/design.md`,
`docs/mode-5-9.md` and `docs/host-wire-format.md`.

## Automated tests

`make test` runs:

- `make host-test`: `tests/test_modem.c` (1047 checks covering AFSK,
  HDLC, AX.25, KISS, shared-flag HDLC rebind and AFSK loopback),
  `tests/test_wire.c` (COBS and wire framing), `tests/test_il2p.c` (5336
  checks against IL2P v0.6/M0LTE vectors and error cases),
  `tests/test_qpsk_tx.c` (138623 checks) and `tests/test_qpsk_rx.c` (614
  checks).
- `make image-test`: `tools/verify_image.py`, `tests/test_image.py` (13
  checks on the built hex, bootloader bytes, signature line, config words
  and prebuilt sync) and `tests/test_tools.py` (7 checks).
- `make python-test`: `tests/test_ninotnc_host.py` (34 checks covering
  framing, host session reliability, events, metadata, config, flasher
  and bootloader protocol against in-process fakes).

`make qpsk-rx-oracle` runs the fixed-point receiver against WAV fixtures
from a pdn-soundmodem `samples` directory (see below).

## QPSK TX host validation

Generated with `make qpsk-wav` (57600 Hz, 16-bit mono, 500 ms lead-in,
20 ms post-burst silence, default 50 ms TXDELAY, TX RRC +/-16 symbols):

| Mode | Frame | AX.25 bytes | IL2P wire | Bits / symbols | Audio samples / airtime | Peak |
|---|---|---|---|---|---|---|
| 9 | `HELLO>CQ: hello world` | 27 | 62 | 552 / 276 | 55873 / 0.970 s | 0.732 FS |
| 5 | `Q0AAA>TEST: NinoTNC QPSK mode 5/9 fixed-point TX` | 52 | 87 | 900 / 450 | 14881 / 0.258 s | 0.723 FS |

An earlier 300 ms preamble run gave 70081 / 29281 audio samples and the
same pdn decode results.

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

Mode 9 matches pdn's 351.6 Hz reference and is 148 Hz inside the 500 Hz
chunk limit. Mode 5 measures about 1.87 to 1.97 kHz depending on preamble
length and frame, inside the 1.8 to 2.0 kHz target and far inside a
12.5 kHz FM channel. Residual against pdn's float modulator for the same
bit streams is -52.3 dB RMS (mode 9) and -48.0 dB (mode 5) after optimal
gain alignment, mostly from the 10-bit carrier sine table.

## QPSK RX host validation

`tools/qpsk_rx_fixtures.py` resamples the pdn-soundmodem fixture WAVs
(48 kHz or 12 kHz) to the receiver's 57600 Hz input using a band-limited
Kaiser-windowed sinc interpolator and runs `qpsk_rx_decode`:

| Fixture | Mode | Decoded | RS/CRC/format failures | Tracked offset | Result |
|---|---:|---:|---:|---:|---|
| `pdn/pdn-mode09-qpsk600-50ms-48k.wav` | 9 | 10/10 | 0/0/0 | -0.05 Hz | PASS |
| `pdn/pdn-mode05-qpsk3600-50ms-48k.wav` | 5 | 10/10 | 0/0/0 | -0.12 Hz | PASS |
| `qtsm/qtsm-qpsk600.wav` | 9 | 10/10 | 0/0/0 | +0.31 Hz | PASS |
| `qtsm/qtsm-qpsk3600.wav` | 5 | 10/10 | 0/0/0 | +7.01 Hz | PASS |
| `ninotnc/qpsk600.wav` | 9 | 6/6 | 0/0/0 | +0.34 Hz | PASS |
| `ninotnc/qpsk3600.wav` | 5 | 3/3 | 1/0/0 | -3.48 Hz | PASS |
| `demo/03-qpsk3600-ax25-ui.wav` | 5 | 1/1 | 0/0/0 | -0.23 Hz | PASS |
| `offair/2026-08-21/packet-24738.wav` | 9 | 0/1 | 1/0/0 | +0.80 Hz | XFAIL |

The off-air TARPN beacon is a known single-branch limit: after a clean
header decode its payload block has 10 wrong bytes against the 8-byte RS
limit, matching a float single-branch/single-phase receiver. pdn corrects
6 bytes using a 9-branch frequency bank and 7 timing phases, which are
out of scope for the dsPIC budget here.

Synthetic sweeps:

- Committed `tests/test_qpsk_rx.c` covers clean loopback, 0 and 50 ms
  TXDELAY, amplitudes 0.05 to 1.3 FS with clipping, DC offsets, mode 9
  offsets -35 to +35 Hz, mode 5 offsets -100 to +100 Hz, +/-500 and
  +/-1000 ppm clock error, three noise seeds at amplitude 0.2 FS with
  sigma 1000 counts, a 316-byte multi-block AX.25 frame (300-byte
  information field) and reset after a damaged burst.
- Ad-hoc host analysis (not a committed test script) additionally
  observed: tracked offset error within about 3 Hz (mode 9) and 4 Hz
  (mode 5); noise at amplitude 0.2 FS decoding mode 9 with 5/5 seeds up
  to sigma 3000 counts and 3/3 up to 6000, and mode 5 5/5 up to 2000,
  4/5 at 2500 and 1/5 at 3000; and combined offset/noise (+/-30 Hz mode
  9, +/-60 Hz mode 5 at sigma 1500 counts) decoding both modes. Treat
  these as indicative rather than reproducible CI coverage.

## Hardware bench record

Date: 2026-12-20. Board: NinoTNC N9600A4r2 on `pi@radio3`,
`/dev/ttyACM0` (MCP2221A USB-UART). Before flashing it ran stock firmware
3.44 (`GETVER` returned `c0 e0 33 2e 34 34 c0`; `GETALL` reported
`BrdSwchMod:040F0002`, `FirmwareVr:3.44`), confirming the 256GP
dsPIC33EP256GP502 and board revision 04. The unrelated `/dev/ttyUSB0`
CP2102 was not touched.

Final prebuilt images (byte-identical to the `make` outputs):

| Image | Hex lines | Application bytes | SHA-256 |
|---|---:|---:|---|
| `prebuilt/N9600A-native-v0.2.0.hex` | 2354 | 23256 | `0aca41d1690d7e0b7bf8ecef675f98e6303b36d375fe2e61e3b91d649cdc1973` |
| `prebuilt/N9600A-mode5-v0.3.0.hex` | 5739 | 77400 | `e68feae64cd68cacd2299198d26391cdaf1946af365cc6f1f2649df6d6ec47ac` |
| `prebuilt/N9600A-mode9-v0.3.0.hex` | 5737 | 77380 | `5f5eae71029a305afd5a2a9b20eb2037c157e59c58f85d48b98fc0b3851ee3da` |

### Flashing

- Stock firmware to v0.2.0: `ninotnc_flash.py --legacy` (drain, GETALL
  flush, `C0 0D 37 C0`, bootloader `K`, `V` -> `d`, line transfer)
  succeeded.
- Native `ENTER_BOOTLOADER` reflash and legacy `C0 0D 37 C0` recovery
  reflash were both verified from running custom firmware, using the
  stock bootloader protocol (`V` -> `d` for 256GP).
- On several native entries the bootloader ready `K` was not seen by the
  host. The flasher now falls back to probing with `V`; a real bootloader
  answered `d` and the transfer completed. The fallback has a regression
  test in `tests/test_ninotnc_host.py`.
- Restoring stock v3.44 end to end was not run on hardware. The upstream
  stock hex is available from the flashtnc repository and the stock
  bootloader's `V` reply was verified.

### Mule protocol and transmit checks

On the v0.2.0 mule image:

- Native `info` returned firmware 0.2.0, clock 57604 Hz and capabilities
  `0x0000670e` (ExactTransmitted, Cancel, ChannelBusy, Congestion,
  Occupancy, ExpeditedFirstSlot, Closed, Metadata); `status` returned 19
  metadata items.
- `send-hello` transmitted the 27-byte AX.25 UI frame and reported
  `TRANSMITTED ... format=6 rate_bps=1200 airtime_ticks=18048`
  (376 HDLC bits * 48 samples = 0.3133 s audio, excluding the 300 ms
  key-up lead and 20 ms tail).
- `tools/bench_exercise.py` passed: identity Accepted/Different, empty
  snapshot, one Configured link state for Bob (rate 1200, format 6, room
  512), key-only send carried Bob's address, Everyone excluded from
  snapshot, 513-byte frame TooLarge, 512-byte frame transmit, four-slot
  queue fill and QueueFull, congestion writable false, cancel by tag and
  address with `DROPPED(Cancelled)`, snapshot first-sent order, close
  dropping remaining queue items with `LinkClosed`, `CLOSED` last, no
  events after Closed, and exactly one outcome per accepted datagram.
- The AFSK audio waveform and receive path were verified in host
  simulation (1047 checks; `make direwolf-test` also decodes the generated
  AFSK hello WAV), not captured on the hardware bench.

### Mode 5 and mode 9 image checks

- Both mode 5 and mode 9 v0.3.0 images were flashed on the board. The
  mode 9 image reported mode name `600 QPSK IL2P+CRC (NinoTNC mode 9)`,
  `QPSK 300 Bd`, `IL2P+CRC`, bit rate 600, symbol rate 300, carrier
  1500 Hz, occupied bandwidth 500 Hz, mode number 9. The mode 5 image
  reported the matching mode 5 values (3600 bit/s, 1800 baud, 1650 Hz,
  3000 Hz, mode 5). Final mode 5/9 images report 22 metadata items
  including 0x0300..0x0303 and 0x0200 (the mule reports 19; earlier
  pre-config PSK test images reported 18).
- Mode 9 `send-hello` with the 50 ms default preamble reported
  `format=9 rate_bps=600 airtime_ticks=55873` (276 symbols + 15 tail
  symbols, * 192 + 1). With a 100 ms preamble, `tx_preamble_bits` rose
  from 32 to 60 and hello airtime was 58561 ticks.
- A mode 9 512-byte datagram transmitted at the earlier 300 ms preamble
  default reported `airtime_ticks=467137` (8.11 s airtime at 57604 Hz;
  8.24 s wall-clock wait for delivery); the host heartbeat ran throughout
  and the main loop stayed responsive while the Timer3 TX ISR generated
  samples.
- TX timing configuration on the mode 9 image: `config` readback at
  defaults gave key-up 0 ms, preamble 50 ms, tail 20 ms, effective
  preamble bits 32. `config --preamble-ms 100 --keyup-ms 100 --tail-ms
  250` returned `Accepted`, persisted across a new host session, and
  metadata reported the new values. A timing probe measured key-up
  0 -> 100 ms moving `TRANSMITTED` from about 1.023 s to 1.121 s after
  send acceptance (about +98 ms), and tail 20 -> 250 ms moving
  `CHANNEL_BUSY(false)` from about 95 ms to 245 ms after `TRANSMITTED`.
  Settings were restored to defaults.
- Idle monitoring after the DCD/energy split and pulse deadline fix showed
  no false `CHANNEL_BUSY` events, one occupancy report (idle `unreadable`
  about 1.3% from bench noise), and no session loss.
- Mode 5's default 50 ms hello airtime is 11681 ticks by the same model;
  the mode 5 default-preamble build was not separately re-timed on
  hardware after the timing defaults changed.

### Not yet verified on hardware

- Receive audio path and over-the-air AFSK or QPSK decode: no sound card
  or radio is attached to the bench board. RX validation is host-only
  until a closed loop is wired.
- Stock NinoTNC v3.44 interoperability in either direction.
- Restoring stock firmware end to end.
- PTT electrical timing, PWM spectrum, Bessel filter response, 8-bit PWM
  quantisation and deviation calibration.
- Measured QPSK RX CPU load and TX+RX coexistence on the target.

### Defects found during bring-up and fixed

- UART TX interrupt start: `U1TXIF` had been cleared at shutdown and never
  re-set until `U1TXREG` was written; the TX ring now primes `U1TXREG`
  with the first byte.
- 8-bit copy loop in `handle_send` hung on datagrams of 256 bytes or more;
  the loop index is now 16-bit.
- Pulse deadline zero sentinel appeared active in the upper half of the
  16-bit millisecond clock wrap, corrupting idle channel-busy/occupancy;
  zero deadlines are now expired.
- Receiver energy-busy chatter on idle noise flooded `CHANNEL_BUSY`;
  DCD now drives channel-busy/DCD edges and DCD or energy drives
  occupancy.
- Protocol review fixes: repeated delimiter tolerance and parser reset,
  Everyone cancel sentinel, event-ring outcome reservation and deferred
  reliable requests, HDLC shared-flag buffer rebind, transmitted event at
  audio end with exact airtime, short-frame RX, full ACK drain before
  bootloader handoff, RX slot clearing on new session, closing request
  handling, 32-bit queue order and occupancy clamps.
