# NinoTNC native modem firmware

Custom firmware for the **NinoTNC N9600A4r2** (Microchip
dsPIC33EP256GP502) that keeps the stock bootloader intact while replacing
the host interface and modem application.

v0.2.0 is a working plain-profile modem: a **1200 baud AFSK AX.25**
protocol mule behind the native binary host interface defined in
[docs/host-wire-format.md](docs/host-wire-format.md). v0.3.0 adds
single-mode images for NinoTNC **mode 5** (3600 bit/s QPSK for FM) and
**mode 9** (600 bit/s QPSK for 40 m NVIS SSB inside a 500 Hz chunk), both
IL2P+CRC with fixed-point QPSK transmit and receive, the same native host
protocol and no KISS in the host API. See [docs/adr/](docs/adr/README.md),
[docs/research/mode-5-9-psk-waveform.md](docs/research/mode-5-9-psk-waveform.md)
and [docs/mode-5-9-validation.md](docs/mode-5-9-validation.md).

The baseline schematic is the published
[2020-11-21 N9600A4r2 schematic](https://wiki.oarc.uk/_media/packet:2020-11-21-ninotnc-n9600a4r2-sch.pdf).
The pin map, analog paths and bootloader contract recovered from it are in
[docs/hardware.md](docs/hardware.md) and [docs/bootloader.md](docs/bootloader.md).
Current work and continuation notes are in [docs/status.md](docs/status.md).

## Status

| Item | Result |
|---|---|
| Schematic pin/peripheral analysis | done, cross-checked against stock v3.44 PPS and GPIO setup |
| Firmware builds with XC16 v2.10 | yes, -O2; mule 23256 bytes, mode 5/9 images about 77.4 KB of application code and tables |
| Host modem simulation (`make host-test`) | 1047 AFSK checks, wire codec tests, 5336 IL2P checks, 138623 QPSK TX checks and 614 QPSK RX checks pass |
| pdn-soundmodem QPSK oracle | mode 9/5 TX WAVs decode with IL2P+CRC; mode 9 99% OBW 351.6 Hz, mode 5 1.87 kHz; RX decodes pdn 10/10, QtSM 10/10, stock NinoTNC 6/6 and 3/3, demo 1/1 |
| Flashable images | mule v0.2.0 (2354 hex lines) and mode 5/9 v0.3.0 (5739/5737 lines); prebuilt copies committed |
| Bootloader compatibility checks | exact `flashtnc.py` 256GP fingerprint line, stock bootloader bytes, config words, IVT/reset checks pass |
| Host library and flasher | `tools/ninotnc_host.py`, `tools/ninotnc_flash.py`; 34 Python tests pass |
| Physical N9600A4r2 bench | flashed on `pi@radio3` 2026-12-20; mule protocol suite, mode 5/9 metadata and transmit timing, native and legacy reflash verified; audio RX/closed loop awaits a sound card or radio; see [docs/bench-log.md](docs/bench-log.md) |

## What it does

- **Host**: native binary protocol at 57600 8N1 over the MCP2221A
  USB-UART: `0x00` + COBS + `0x00` framing, CRC-16/X.25, versioned
  messages, stop-and-wait reliable sequences with ACKs, PING/PONG heartbeat
  and a 5 s lease. Requests cover identity, send, cancel, snapshot,
  metadata and close; events cover transmitted, dropped, received, link
  state, channel busy, congestion, occupancy and closed.
- **Over the air (v0.2.0 mule)**: AX.25 UI/frames in HDLC with
  CRC-16/X.25 FCS, Bell 202 AFSK (mark 1200 Hz, space 2200 Hz) at 1200
  baud, 48 samples per bit.
- **TX**: queued host datagram -> FCS -> HDLC flags/bit stuffing/NRZI ->
  DDS -> OC1 PWM on RB10 -> stock 4th-order Bessel filter -> DB9 pin 1,
  with PTT on RB0 and D1 TX LED. Four shared queue slots, expedited first,
  exact `TRANSMITTED` events with burst end tick and airtime.
- **RX**: DB9 pin 5 -> stock U1D amplifier -> RA0/AN0 ADC at 57.6 kHz ->
  quadrature correlators + DPLL + NRZI -> HDLC deframer -> FCS check ->
  `RECEIVED` event to the host.
- **Bootloader**: native `ENTER_BOOTLOADER` request ACKs and hands over to
  the stock bootloader at PC `0x029400`; the idle-state `C0 0D 37 C0`
  scanner remains so stock `flashtnc.py` still works as a recovery path.
- **Metadata**: firmware name/version, board/MCU, mode description, DIP
  switch nibble, PTT state, uptime, RX frequency offset, and TX timing
  settings (`tx_keyup_ms`, `tx_preamble_ms`, `tx_tail_ms`,
  `tx_preamble_bits`).
- **TX timing configuration**: `SET_CONFIG` sets PTT key-up lead
  (0..2550 ms), NinoTNC PSK preamble TXDELAY (0..2550 ms, default 50 ms)
  and PTT tail after audio (0..2550 ms, default 20 ms). Settings persist
  until reboot and appear in metadata. `SEND` carries no timing fields.
- **Mode 5 and mode 9 images (v0.3.0)**: host datagrams are whole AX.25
  frames without FCS; the modem applies IL2P+CRC framing and fixed-point
  QPSK modulation (mode 9: 300 baud, 1500 Hz carrier, roll-off 0.35,
  500 Hz chunk, OBW 351.6 Hz measured; mode 5: 1800 baud, 1650 Hz carrier,
  roll-off 0.25, OBW 1.87 kHz). RX is a fixed-point differential receiver
  feeding the IL2P deframer; metadata reports mode parameters and tracked
  RX carrier offset.
- **Prebuilt**: `prebuilt/N9600A-native-v0.2.0.hex`,
  `prebuilt/N9600A-mode5-v0.3.0.hex` and
  `prebuilt/N9600A-mode9-v0.3.0.hex` are ready to flash and byte-identical
  to their `make` outputs; `prebuilt/hello-world.wav` is a decodable
  1200 baud AFSK recording generated from the same modem code.

Not implemented: KISS on the host port, CSMA, multi-mode operation in one
image, digipeating, connected-mode AX.25 (host side), sampling the TX
delay pot RV2, SW2 TEST TX, an equaliser or timing diversity in the QPSK
receiver, and hardware audio measurement. See [docs/design.md](docs/design.md)
for the full design and limits.

## Quick start

Toolchain: `gcc` and `python3` for tests; Microchip **XC16 v2.10** for the
firmware build (on this machine it was installed under
`/opt/microchip/xc16/v2.10`). The host library and flasher use only the
Python standard library.

```sh
make XC16_BIN=/opt/microchip/xc16/v2.10/bin firmware
make test
make wav direwolf-test   # optional independent decode with Dire Wolf atest
make qpsk-wav            # generates mode 9 and mode 5 WAV samples
```

Single-mode QPSK images are selected at build time:

```sh
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode9 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode5 firmware
```

They produce `firmware/build/N9600A-mode9-v0.3.0.hex` and
`N9600A-mode5-v0.3.0.hex`, each with the same stock bootloader overlay and
the same native host protocol. QPSK transmit and receive are integrated
and host-validated against pdn-soundmodem, stock NinoTNC, QtSoundModem and
demo WAV fixtures (`make qpsk-rx-oracle`); the hardware audio path and
closed-loop interoperability still await a sound card or radio. Mode 9/5
images default to a 50 ms preamble (32 bits effective in mode 9, 180 bits
in mode 5), 0 ms key-up lead and 20 ms tail; adjust with `config`.

`direwolf-test` decodes the generated `hello-world.wav` as
`HELLO>CQ: hello world`; this independently checks the AFSK modulation,
NRZI, HDLC framing and AX.25 FCS against a third-party decoder.

### Flashing

From stock firmware, enter the stock bootloader through the legacy escape
(stock `flashtnc.py` or the `--legacy` flag):

```sh
python3 tools/ninotnc_flash.py prebuilt/N9600A-native-v0.2.0.hex /dev/ttyACM0 --legacy
```

Once v0.2.0 is running, the native path is the default (it sends
`ENTER_BOOTLOADER` and then speaks the stock bootloader protocol):

```sh
python3 tools/ninotnc_flash.py prebuilt/N9600A-native-v0.2.0.hex /dev/ttyACM0
```

The stock updater still works as a fallback because the application
recognises the idle `C0 0D 37 C0` escape:

```sh
python3 flashtnc/flashtnc.py prebuilt/N9600A-native-v0.2.0.hex /dev/ttyACM0
```

### Host protocol smoke test

```sh
python3 tools/ninotnc_host.py --port /dev/ttyACM0 info
python3 tools/ninotnc_host.py --port /dev/ttyACM0 meta
python3 tools/ninotnc_host.py --port /dev/ttyACM0 send-hello --identity M0LTE
python3 tools/ninotnc_host.py --port /dev/ttyACM0 monitor --seconds 30
python3 tools/ninotnc_host.py --port /dev/ttyACM0 config
python3 tools/ninotnc_host.py --port /dev/ttyACM0 config --preamble-ms 50 --tail-ms 100
```

Set **SW3 TDC open** (AC coupling) before transmitting. SW1 is ignored by
v0.2.0; the nibble is reported in metadata. Full bench steps, expected
outcomes and recovery notes are in [docs/bringup.md](docs/bringup.md).

## Repository layout

```
firmware/
  src/main.c, board.c/h, app.c/h     application and dsPIC peripherals
  src/host/                          native wire framing codec and constants
  src/modem/                         portable AX.25, HDLC, AFSK, IL2P+CRC, QPSK TX/RX
  linker/p33EP256GP502_app.gld       app capped below PC 0x029400
bootloader/
  bootloader_256gp_v3.44.bin         stock v3.44 bootloader + config region
  README.md                          provenance, hashes, protocol notes
tools/
  build_image.py                     app hex + bootloader + config -> final hex
  verify_image.py                    bootloader contract checks
  extract_bootloader.py              regenerate the blob from stock hex
  ninotnc_host.py                    native host library and CLI
  ninotnc_flash.py                   native/legacy flasher over the stock bootloader
  bench_exercise.py                  live protocol exercise against a real modem
  gen_hello_wav.c                    builds the hello-world AFSK WAV
  kiss_demo.py                       older v0.1.0 KISS helper, kept for stock firmware
prebuilt/                            prebuilt hex and hello-world.wav
tests/
  test_modem.c                       host tests for the portable modem stack
  test_wire.c                        host tests for COBS and wire framing
  test_ninotnc_host.py               host library and flasher tests
  test_image.py                      image/build contract tests
  test_tools.py                      build helper tests
docs/
  hardware.md, bootloader.md, design.md, bringup.md, host-wire-format.md
  bench-log.md                       hardware bench record and observed results
  status.md                          current state and continuation notes
  adr/                               architecture decisions
  research/                          supporting analysis and mode notes
```

## Why the image is laid out the way it is

The stock bootloader lives at PC `0x029400..0x02afeb` and the six config
words at `0x02aff0..0x02affb`. `tools/build_image.py` overlays the stock
`bootloader/bootloader_256gp_v3.44.bin` over the linked application and
emits canonical lowercase 16-byte Intel HEX records. That keeps the stock
bootloader's first 16 bytes at `0005:2800` as the exact text line

```
:102800002f08b000889fbe008a9fbe008c9fbe002c
```

which stock `flashtnc.py` looks for to identify a dsPIC33EP256GP target.
The build asserts that line, the bootloader SHA-256, the config words and
that the application does not overlap the bootloader.

## Provenance and licence

The NinoTNC hardware design and the stock bootloader/firmware are the work
of Nino Carrillo, KK4HEJ, and are GPL-3.0. The unmodified bootloader and
configuration region from stock `N9600A-v3-44.hex` are included under
`bootloader/` with hashes and extraction notes. This repository's own code
is released under GPL-3.0-or-later as well; see `LICENSE`.
