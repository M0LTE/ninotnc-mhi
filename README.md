# NinoTNC "hello world" modem

A small custom firmware for the **NinoTNC N9600A4r2** (Microchip
dsPIC33EP256GP502) that is a real, working proof-of-concept instead of a
blinking LED: a single-mode **1200 baud AFSK AX.25 KISS modem** that uses
the board's USB serial port, PWM transmit filter, ADC receive path, PTT and
TEST TX button, and remains compatible with the stock NinoTNC bootloader
and stock `flashtnc.py` updater.

The baseline schematic is the published
[2020-11-21 N9600A4r2 schematic](https://wiki.oarc.uk/_media/packet:2020-11-21-ninotnc-n9600a4r2-sch.pdf).
The pin map, analog paths and bootloader contract recovered from it are in
[docs/hardware.md](docs/hardware.md) and [docs/bootloader.md](docs/bootloader.md).

## Direction after v0.1.0

The v0.1.0 firmware below is the KISS hello-world proof of concept. The
next architecture is recorded in [docs/adr/](docs/adr/README.md) and
[docs/research/host-contract-and-ofdm-fm-feasibility.md](docs/research/host-contract-and-ofdm-fm-feasibility.md):

- a native binary host interface implementing the Packet.ModemHost contract,
  with KISS removed from the host API (ADR 0001);
- stock bootloader/flasher compatibility kept as a recovery path while a
  native bootloader request and flasher are added (ADR 0002);
- single-mode images for NinoTNC mode 5 (3600 bit/s PSK for FM) and mode 9
  (600 bit/s QPSK for 40 m NVIS SSB), both IL2P+CRC, with the 500 Hz chunk
  and frequency tolerance as mode 9 acceptance criteria (ADR 0003);
- full adaptive OFDM-FM out of scope on the stock 256GP, with a reduced
  subset left as a separate deferred experiment (ADR 0004);
- `pdn-soundmodem` as primary test oracle, stock NinoTNC for
  interoperability, and a sound-card closed loop before radio tests (ADR 0005).

## Status

| Item | Result |
|---|---|
| Schematic pin/peripheral analysis | done, cross-checked against stock v3.44 PPS and GPIO setup |
| Firmware builds with XC16 v2.10 | yes, -O2, 5.7 KB code, clean `-Wall -Wextra` |
| Host modem simulation (`make host-test`) | 1045 checks pass, 100% frame decode down to 6 dB SNR, +/-500 ppm clock, +/-50 Hz offset, DC offset |
| Flashable image (`make firmware`) | generated: app + stock bootloader + config, 1592 lines |
| Bootloader compatibility checks | exact `flashtnc.py` 256GP fingerprint line, stock bootloader bytes, config words, IVT/reset checks pass |
| Flashed on physical N9600A4r2 hardware | **not yet**; see [docs/bringup.md](docs/bringup.md) for the bench checklist |

## What it does

- **Host**: KISS at 57600 8N1 over the MCP2221A USB-UART.
- **Over the air**: AX.25 UI/frames in HDLC with CRC-16/X.25 FCS, Bell 202
  AFSK (mark 1200 Hz, space 2200 Hz) at 1200 baud, 48 samples per bit.
- **TX**: KISS data frame -> FCS -> HDLC flags/bit stuffing/NRZI -> DDS ->
  OC1 PWM on RB10 -> stock 4th-order Bessel filter -> DB9 pin 1, with PTT on
  RB0 and D1 TX LED.
- **RX**: DB9 pin 5 -> stock U1D amplifier -> RA0/AN0 ADC at 57.6 kHz ->
  quadrature correlators + DPLL + NRZI -> HDLC deframer -> FCS check ->
  KISS data frame to host.
- **Built-in hello world**: pressing SW2 (TEST TX) transmits
  `HELLO>CQ: hello world`.
- **Bootloader**: KISS `C0 0D 37 C0` enters the resident stock bootloader
  at PC `0x029400`, so the stock `flashtnc.py` can reflash this firmware or
  restore the stock image.
- **Prebuilt**: `prebuilt/N9600A-hello-v0.1.0.hex` is ready to flash and
  byte-identical to `make firmware`; `prebuilt/hello-world.wav` is a decodable
  recording of the built-in frame (Dire Wolf `atest -B 1200` decodes it as
  `HELLO>CQ:hello world`).
- **Diagnostics**: KISS GETVER (`0x08`) and GETALL (`0x0B`) return
  firmware name/version, switch nibble, counters and uptime on KISS type
  `0xE0`.
- **LEDs**: TX, DCD, PKT, CRC and TX QUEUE behave sensibly; SW2 is the only
  button needed.

Not implemented: multi-mode operation, IL2P, CSMA, digipeating, connected
mode AX.25 (host side), sampling the TX delay pot RV2, and use of SW1 to
choose a mode. See [docs/design.md](docs/design.md) for the full design and
limits.

## Quick start

Toolchain: `gcc` and `python3` for tests; Microchip **XC16 v2.10** for the
firmware build (on this machine it was installed under
`/opt/microchip/xc16/v2.10`). Python `pyserial` only for `kiss_demo.py`.

```sh
make XC16_BIN=/opt/microchip/xc16/v2.10/bin firmware
make test
make wav direwolf-test   # optional independent decode with Dire Wolf atest
```

`direwolf-test` decodes the generated `hello-world.wav` as
`HELLO>CQ: hello world`; this independently checks the AFSK modulation,
NRZI, HDLC framing and AX.25 FCS against a third-party decoder.

Flashing with the stock updater (clone
<https://github.com/ninocarrillo/flashtnc> and install `pyserial` if needed):

```sh
python3 flashtnc/flashtnc.py prebuilt/N9600A-hello-v0.1.0.hex /dev/ttyACM0
```

The prebuilt hex is byte-identical to `make firmware`; rebuild it yourself
if you change any code.

Bench checks:

```sh
python3 tools/kiss_demo.py --port /dev/ttyACM0 --getall
python3 tools/kiss_demo.py --port /dev/ttyACM0 --send-hello
python3 tools/kiss_demo.py --port /dev/ttyACM0 --monitor 30
```

Set **SW3 TDC open** (AC coupling) before transmitting. SW1 is ignored;
`0110` (MODE2 and MODE1 on) matches NinoTNC's stock 1200 AFSK AX.25 switch
position. Press SW2 to transmit the canned hello frame. Full bench steps,
expected outcomes and recovery notes are in [docs/bringup.md](docs/bringup.md).

## Repository layout

```
firmware/
  src/main.c, board.c/h, app.c/h     application and dsPIC peripherals
  src/modem/                         portable KISS, AX.25, HDLC, AFSK code
  linker/p33EP256GP502_app.gld       app capped below PC 0x029400
bootloader/
  bootloader_256gp_v3.44.bin         stock v3.44 bootloader + config region
  README.md                          provenance, hashes, protocol notes
tools/
  build_image.py                     app hex + bootloader + config -> final hex
  verify_image.py                    bootloader contract checks
  extract_bootloader.py              regenerate the blob from stock hex
  kiss_demo.py                       host KISS helper and AX.25 monitor
  gen_hello_wav.c                    builds the hello-world AFSK WAV
prebuilt/                            prebuilt hex and hello-world.wav
tests/
  test_modem.c                       host tests for the portable modem stack
  test_image.py                      image/build contract tests
docs/
  hardware.md, bootloader.md, design.md, bringup.md
  adr/                                decisions for the post-v0.1.0 direction
  research/host-contract-and-ofdm-fm-feasibility.md
  research/host-metadata-exchange-notes.md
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
