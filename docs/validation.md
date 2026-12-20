# Validation and bench evidence

This records the test coverage and measured results for the firmware, the
version 2 standard-track draft host protocol, the fixed-point QPSK engines and the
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
- `make python-test`: `tests/test_ninotnc_host.py` (38 checks covering
  version 2 framing, feature negotiation, host session reliability,
  lifetime synthesis, events, metadata, config, flasher and bootloader
  protocol against in-process fakes).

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
| `prebuilt/N9600A-native-v0.4.0.hex` | 2383 | 23720 | `158e1ed9bfc1b1687b273cabe509fdf2709d0a354b151e9b594b4fc64aaa2f95` |
| `prebuilt/N9600A-mode5-v0.4.0.hex` | 5762 | 77776 | `3ebf344a93283a025b5e0b7a2ae0781f0f82fd0c28bb37528817080d3833602d` |
| `prebuilt/N9600A-mode9-v0.4.0.hex` | 5761 | 77756 | `7471a37b24a5b03c31ada56be6285eb78f099353aca4ba6cd27909980835e49d` |

### Flashing

- Stock firmware to custom v0.2.0: `ninotnc_flash.py --legacy` (drain,
  GETALL flush, `C0 0D 37 C0`, bootloader `K`, `V` -> `d`, line transfer)
  succeeded.
- Native `ENTER_BOOTLOADER` reflash and legacy `C0 0D 37 C0` recovery
  reflash were verified from running custom firmware, using the stock
  bootloader protocol (`V` -> `d` for 256GP).
- On several native entries the bootloader ready `K` was not seen by the
  host. The flasher falls back to probing `V`; a real bootloader answered
  `d` and the transfer completed. The fallback has a regression test in
  `tests/test_ninotnc_host.py`.
- v0.4.0 migration: an earlier mode 9 v0.4.0 build was flashed from the
  earlier v0.3.0 v1-protocol firmware with `--legacy` because the v2 host
  tools do not handshake with v1 firmware; a native v2
  `ENTER_BOOTLOADER` reflash of that v0.4.0 image then succeeded
  (bootloader `d`). The final mode 9 v0.4.0 image (5761 lines) was then
  natively reflashed from the earlier v0.4.0 build. Users updating from
  v0.2.0/v0.3.0 must use `--legacy` or stock `flashtnc.py` once.
- Restoring stock v3.44 end to end was not run on hardware. The upstream
  stock hex is available from the flashtnc repository and the stock
  bootloader's `V` reply was verified.

### Earlier bring-up checks (v0.2.0 mule, v0.3.0 mode 5/9)

- v0.2.0 mule protocol checks: `info`/`status` capabilities `0x0000670e`,
  19 metadata items, `send-hello` format 6 / rate 1200 /
  `airtime_ticks=18048`; `tools/bench_exercise.py` passed identity
  Accepted/Different, snapshot, LinkState Bob (1200/6/512 Configured),
  key-only/Everyone addresses, TooLarge 513, 512-byte transmit, queue
  fill and QueueFull, congestion false, cancel tag/address, close
  ordering and one-outcome invariant. Those v0.2.0 capabilities included
  the old local extension bits 13/14 superseded in v0.4.0.
- v0.3.0 mode 5 and mode 9 images were flashed and verified for metadata
  (22 items including RX offset and timing settings), mode 9 hello
  airtime 55873 ticks at the 50 ms default preamble, 100 ms preamble
  giving 60 bits and 58561 ticks, 512-byte mode 9 frame 467137 ticks at
  the earlier 300 ms preamble (8.11 s airtime; 8.24 s wall-clock wait
  with heartbeat alive), key-up 0 -> 100 ms adding about 98 ms before
  `TRANSMITTED`, tail 20 -> 250 ms moving `CHANNEL_BUSY(false)` from
  about 95 ms to 245 ms, and idle monitor showing no false channel-busy
  edges after the DCD/energy split. Mode 5 default 50 ms hello airtime
  was model-derived as 11681 ticks.
- The AFSK audio waveform and receive path were verified in host
  simulation (1047 checks; `make direwolf-test` decodes the generated
  AFSK hello WAV), not captured on the hardware bench.

### v0.4.0 standard-track protocol checks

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
- The final mode 9 v0.4.0 image (5761 lines, SHA-256 above) was
  natively reflashed and re-verified: `info` and `status` gave the same
  protocol/capability/feature/metadata values, `send-hello` gave
  `airtime_ticks=55873`, the 0xCC protocol-byte send/reconnect/close
  check passed again, and `tools/bench_exercise.py` passed the address,
  snapshot, TooLarge/QueueFull, congestion, cancel and close ordering
  checks with the accepted-datagram outcome invariant satisfied.
- v0.4.0 mode 5 and mule images were built and host-tested but not
  separately re-flashed on hardware; the shared host layer changes are
  identical and mode 9 hardware exercised them.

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
