# NinoTNC native modem firmware

Custom firmware for the **NinoTNC N9600A4r2** (Microchip
dsPIC33EP256GP502) that keeps the stock bootloader intact while replacing
the host interface and modem application.

- **v0.4.0 mule**: a 1200 baud Bell 202 AFSK AX.25 plain-profile modem
  behind the version 2 standard-track draft MHI (Modem Host Interface) protocol.
- **v0.4.0 modes 1 and 3**: single-mode NinoTNC C4FSK images covering
  **mode 3** (9600 bit/s, 4800 baud) and **mode 1** (19200 bit/s, 9600
  baud), IL2P+CRC with fixed-point transmit and receive, matching
  pdn-soundmodem's `C4fskModem` and MMDVM-TNC Mode 2.
- **v0.4.0 modes 0, 2, 4, 7, 12 and 14**: single-mode NinoTNC GFSK and
  AFSK images covering **mode 0** (9600 baud GFSK AX.25), **mode 2**
  (9600 baud GFSK IL2P+CRC), **mode 4** (4800 baud GFSK IL2P+CRC),
  **mode 7** (1200 baud Bell 202 AFSK IL2P+CRC), **mode 12** (300 baud
  AFSK AX.25) and **mode 14** (300 baud AFSK IL2P+CRC), all with
  fixed-point transmit and receive and gain-invariant receivers.
- **v0.4.0 modes 5, 8, 9, 10 and 11**: single-mode NinoTNC PSK images
  covering **mode 5** (3600 bit/s QPSK for FM), **mode 8** (300 bit/s
  BPSK for 40 m NVIS SSB inside a 500 Hz chunk), **mode 9** (600 bit/s
  QPSK for 40 m NVIS), **mode 10** (1200 bit/s BPSK) and **mode 11**
  (2400 bit/s QPSK), all IL2P+CRC with fixed-point transmit and receive.
- **v0.6.0 experimental OFDM-FM**: a low-band OFDM-FM single-mode image
  with bounded adaptive format selection over M0LTE.OfdmFm standard
  formats 192-198 (56 carriers; 192-197 BPSK, 198 QPSK; per-format
  Z=16 symbol caps). The mode estimates SNR from its six training
  symbols, exchanges recommendations in reports and data preludes, and
  picks per-neighbour TX formats (first contact 192, up to 198 with a
  fresh report, within an RV2 maximum-format ceiling). Random station
  numbers/ids, identification and Clash items, announcements and query
  retry/backoff are implemented, as is the OFDM LED scheme; `LinkState`
  reports the real per-address path (format, rate, recommended rate,
  room, knowledge, age, Gone and path state) and `Adaptive` is set.
  Opaque host frames and protocol bytes are carried natively, and the
  receiver accepts carrier offsets through about +/-125 Hz. The
  offline-prepared v0.7.1 512GP image extends this to single-block
  Z=16/32/48/64 bursts (136/120/104/88/80/72/64 symbols, 186 payload
  bytes, 175-byte maximum datagram), identification tuning capability,
  the Tune item and bounded adaptive drive, and per-carrier path
  quality for MHI `Quality`.

KISS is not part of the host API. The native wire format is a
**version 2 standard-track draft implementation, not yet a published
standard**; its current definition is in
the modem-host repository ([docs/wire-format.md](https://github.com/packet-net/modem-host/blob/main/docs/wire-format.md)), with NinoTNC device
details in [docs/ninotnc-profile.md](docs/ninotnc-profile.md) and
standard-track direction in ADR 0007. Architecture is in
[docs/design.md](docs/design.md), modes 1/3 C4FSK in
[docs/mode-1-3.md](docs/mode-1-3.md), mode 5/9 waveform and framing in
[docs/mode-5-9.md](docs/mode-5-9.md), modes 8/10/11 in
[docs/mode-8-10-11.md](docs/mode-8-10-11.md), modes 0/2/4/7/12/14 in
[docs/mode-0-2-4-7-12-14.md](docs/mode-0-2-4-7-12-14.md), and test/bench evidence in
[docs/validation.md](docs/validation.md). Decisions are recorded in
[docs/adr/](docs/adr/README.md).

## Web flasher

A browser-based flasher is published at
<https://m0lte.github.io/ninotnc-mhi/>. It uses Web Serial in a
Chromium-based browser, enters the stock bootloader through the legacy
recovery sequence (from stock or custom firmware), flashes the prebuilt
MHI images or a local Intel HEX file, and can restore the stock NinoTNC
v3.44 image. The source is in `web/` and deploys through
`.github/workflows/pages.yml`.

The baseline schematic is the published
[2020-11-21 N9600A4r2 schematic](https://wiki.oarc.uk/_media/packet:2020-11-21-ninotnc-n9600a4r2-sch.pdf).
Pin map, signal paths and bootloader details are in
[docs/hardware.md](docs/hardware.md) and
[docs/bootloader.md](docs/bootloader.md).

## Releases

Pushing a `vMAJOR.MINOR.PATCH` tag runs `.github/workflows/release.yml`.
It validates the tag, runs the host C tests, Python host/flasher tests and
web flasher tests, verifies every committed `prebuilt/*.hex` image against
the bootloader contract, and creates a GitHub release with a description
table linking and describing each prebuilt image, plus a `SHA256SUMS`
file. Tags with a suffix such as `-rc1` are published as prereleases.

## Status

| Item | Result |
|---|---|
| Schematic pin/peripheral analysis | done, cross-checked against stock v3.44 PPS and GPIO setup |
| Firmware builds with XC16 v2.10 | yes, -O2; mule 23908 bytes application, modes 1/3 31362 bytes program memory (19694 static data, 8978 stack headroom), mode 5/11 65805/65775 bytes program memory (20792 static data, 7880 stack headroom), modes 8/10 56607/56613 bytes program memory (20580 static data, 8092 stack headroom), mode 9 65790 bytes program memory (20792 static data, 7880 stack headroom), mode 0 32832 bytes program memory (19612 static data, 9060 stack headroom), modes 2/4 32886/32898 bytes program memory (20196 static data, 8476 stack headroom), mode 7 42090 bytes program memory (21816 static data, 6856 stack headroom), mode 12 42072 bytes program memory (21232 static data, 7440 stack headroom), mode 14 42129 bytes program memory (21816 static data, 6856 stack headroom), OFDM v0.6.0 74808 bytes program memory (25134 bytes static data, 3538 stack headroom), 512GP OFDM v0.7.1 93333 bytes program memory (45142 bytes static data, 4010 stack headroom) |
| Host tests (`make host-test`) | 1047 AFSK/modem checks, wire codec tests, 250 C4FSK checks, 5336 IL2P checks, 882 M0LTE bounded formats 192-198 OFDM checks, 1417 extended 512GP OFDM checks, 176 OFDM adaptive-selection and adaptive-drive checks, 168204 QPSK TX checks, 288685 BPSK TX checks, 1662 PSK RX checks, 152 AFSK new-mode checks and 547 GFSK checks pass |
| pdn-soundmodem C4FSK oracle | mode 3/1 TX WAVs and hardware captures decode as `c4fsk9600`/`c4fsk19200` with IL2P+CRC ok; firmware C4FSK RX decodes pdn-generated 57.6 kHz recordings and both hardware captures; host 99% OBW: mode 3 2.84 kHz, mode 1 5.50 kHz; hardware captures through the capture-only rig measure 3.13 kHz and 6.32 kHz |
| pdn-soundmodem PSK oracle | mode 5/8/9/10/11 TX WAVs decode with IL2P+CRC; 99% OBW: mode 8 351.6 Hz, mode 5 1.87 to 1.97 kHz, mode 10 1392 Hz, mode 9 351.6 Hz, mode 11 1378 Hz; RX decodes pdn 10/10 all five, QtSoundModem 10/10 (qpsk2400 8/8), stock NinoTNC bpsk300 6/6, bpsk1200 6/6, qpsk600 6/6, qpsk2400 8/8, qpsk3600 3/3, demo 1/1; off-air beacon XFAIL |
| pdn-soundmodem GFSK/AFSK oracle | modes 0/2/4/7/12/14 TX WAVs decode as `fsk9600`, `fsk9600-il2p`, `fsk4800-il2p`, `afsk1200-il2p`, `afsk300`, `afsk300-il2pc`; host 99% OBW: mode 0 5541 Hz, mode 2 4641 Hz, mode 4 2841 Hz, mode 7 2405 Hz, modes 12/14 337.5 Hz; firmware RX decodes stock v3.44 AFSK fixtures and pdn GFSK fixtures; final images decode single-burst live USB injection |
| Flashable images | mule v0.4.0 (2394 hex lines), modes 0/2/4 v0.4.0 (3676/3681/3682 lines), modes 1/3 v0.4.0 (3554/3554 lines), modes 5/8/9/10/11 v0.4.0 (6425/5659/6424/5659/6423 lines), modes 7/12/14 v0.4.0 (4448/4446/4451 lines), OFDM v0.6.0 (7175 lines) and 512GP OFDM v0.7.1 (8463 lines); prebuilt copies in `prebuilt/` |
| Bootloader checks | exact `flashtnc.py` 256GP signature line, stock bootloader bytes, config words, reset/vector checks pass |
| Host library and flasher | `tools/ninotnc_host.py`, `tools/ninotnc_flash.py`; 40 host/flasher tests pass |
| Physical N9600A4r2 bench | flashed on `pi@radio3` 2026-12-20; all fifteen implemented images verified through the USB audio interface: TX captures decode with the pdn/M0LTE reference decoders and live RX injection yields `RECEIVED`; v0.4.0 modes 0/1/2/3/4/5/7/8/9/10/11/12/14 and experimental OFDM v0.6.0 checked for protocol 2 handshake, metadata, TX timing config, protocol in metadata and native/legacy reflash; stock v3.44 TX/RX and `LostADCSmp` baseline recorded for all equivalent stock modes; deterministic sim30 cycle tests in `make perf-test`; stock over-air interoperability and two-way over-air OFDM-FM still pending; see [docs/validation.md](docs/validation.md) |

## What it does

- **Host (version 2 standard-track draft)**: 57600 8N1 over the MCP2221A
  USB-UART, `0x00` + COBS + `0x00` framing, CRC-16/X.25, versioned
  messages, stop-and-wait reliable sequences with ACKs and 400 ms
  retransmit, PING/PONG heartbeat and 5 s lease. `HELLO`/`HELLO_ACK`
  negotiate contract capabilities (`0x070f` on adaptive OFDM, `0x070e`
  on the other images) separately from
  protocol features (`0x07`: metadata, management/config, profile
  extensions). Requests cover identity, send, cancel, snapshot, metadata,
  TX timing config, close and bootloader entry; events cover transmitted,
  dropped, received, link state, channel busy, congestion, occupancy and
  closed. Host adapters convert reconnect/disconnect with pending work
  into `Dropped(LinkClosed)` outcomes followed by `Closed`.
- **Payload neutrality**: host datagrams are opaque and the protocol byte
  is carried unchanged. In the NinoTNC stock-compatible mode profiles,
  protocol 0 (`Ax25Frame`) uses the stock AX.25-shaped payload; non-zero
  protocols use a `<0xFF><protocol><datagram>` profile encapsulation on
  air (first byte 0xFF cannot begin an AX.25 address) and are unwrapped on
  receive. Future modes such as OFDM-FM should carry protocol natively
  rather than using this profile wrapper.
- **Mule over the air**: AX.25 frames in HDLC with CRC-16/X.25 FCS, Bell
  202 AFSK at 1200 baud, 48 samples per bit, 16 opening flags, 300 ms
  default key-up lead and 20 ms default PTT tail.
- **Mode 1/3 over the air**: host datagrams are whole AX.25 frames
  without FCS; the modem applies IL2P+CRC Type 0 framing (C4FSK sync
  `5D 57 DF 7F`, deframer word `0x57DF7F`) and fixed-point 4-level FSK
  (mode 3: 9600 bit/s, 4800 baud, 12 samples/symbol; mode 1: 19200
  bit/s, 9600 baud, 6 samples/symbol) with 57-tap Hann low-pass pulse
  shaping. TX and RX are fixed point and host-validated against pdn
  fixtures; RX has a 5-tap decision-directed NLMS equaliser, single
  timing phase and 20 ms energy gate.
- **Mode 5/8/9/10/11 over the air**: host datagrams are whole AX.25
  frames without FCS; the modem applies IL2P+CRC Type 0 framing and
  fixed-point PSK (mode 5: 1800 baud QPSK, 1650 Hz, roll-off 0.25; mode
  9: 300 baud QPSK, 1500 Hz, roll-off 0.35; mode 11: 1200 baud QPSK,
  1500 Hz, roll-off 0.35; mode 8: 300 baud BPSK, 1500 Hz, roll-off 0.35;
  mode 10: 1200 baud BPSK, 1500 Hz, roll-off 0.35). TX and RX are fixed
  point and host-validated; RX is differential with frequency-offset
  tracking and weak-tone burst reset.
- **Modes 0/2/4/7/12/14 over the air**: 9600 and 4800 baud direct
  GFSK (mode 0 AX.25 HDLC with G3RUH scrambling; modes 2/4 IL2P+CRC),
  1200 baud Bell 202 AFSK (mode 7 IL2P+CRC), and 300 baud 1600/1800 Hz
  AFSK (mode 12 AX.25 HDLC; mode 14 IL2P+CRC) with linear-phase
  band-limited transmit filtering. RX uses a gain-invariant envelope
  discriminator, adaptive energy floor and single timing phase.
- **TX timing configuration**: `SET_CONFIG` sets silent PTT key-up lead
  (`tx_keyup_ms`, default 0 ms PSK/C4FSK/AFSK/GFSK / 300 ms mule), NinoTNC
  preamble TXDELAY (all single-mode v0.4.0 images; default 50 ms = 32 bits
  mode 9, 180 bits mode 5, 120 bits mode 11, 24 bits mode 8, 60 bits mode
  10, 480 bits mode 3, 960 bits mode 1, 60 bits mode 7, 16 bits modes 2/4,
  30 bits mode 12 and 16 bits mode 14) and PTT tail after audio
  (`tx_tail_ms`, default 20 ms), each 0..2550 ms. Settings persist
  across sessions until reboot, apply from the next burst and appear in
  metadata. `SEND` carries no timing fields.
- **Bootloader**: native `ENTER_BOOTLOADER` request ACKs and hands over
  to the stock bootloader at PC `0x029400`; the idle-state `C0 0D 37 C0`
  scanner keeps stock `flashtnc.py` and `ninotnc_flash.py --legacy`
  working as recovery paths.
- **OFDM-FM codec and format selection**: M0LTE.OfdmFm standard formats
  192-198 bounded to one Z=16 LDPC block (format 192 to 32 payload
  symbols, shorter caps for the higher-rate formats; format 198 QPSK),
  with runtime shortening and interleaver generation, report/query
  headers, prelude recommendation and capability fields, and
  identification burst reception. The mode layer measures training SNR,
  recommends formats, sends failure/requested reports and selects TX
  formats 192-198 per learned peer from reports and preludes, carrying
  the chosen format and raw rate in `TRANSMITTED` (192/1273 or
  198/2545), carries MHI `Adaptive` with real `LinkState` recommended
  rate, room and path state, advertises max datagram 31 and receives
  carrier offsets through about +/-125 Hz. Station-number clash handling
  and the link-state contract are implemented. The offline-prepared
  512GP v0.7.1 image adds single-block Z=16/32/48/64 formats with
  136/120/104/88/80/72/64 symbol caps and up to 175 datagram bytes
  (186 payload bytes), bounded eight-iteration row-sliced payload
  decode, capability/Transmit/Tune item emission and parsing, a bounded
  adaptive-drive state machine and one-pass clip-filter renderer,
  per-carrier SNR measurement driving adaptation and MHI `Quality`
  reporting on received frames, and table-read access to its OFDM
  constants while the upper data window maps the work union; multi-block
  bursts beyond one LDPC block and MHI v2 path-report or
  burst-not-decoded events remain open.
- **Metadata**: firmware name/version, board/MCU, mode details, DIP switch
  nibble, PTT state, uptime, RX carrier offset (PSK modes only) and TX
  timing settings (21 items on C4FSK, AFSK and GFSK modes, 22 on PSK, 19
  on mule, 20 on OFDM including `tx_format_cap`).
- **Prebuilt**: `prebuilt/N9600A-native-v0.4.0.hex`,
  `prebuilt/N9600A-mode0-v0.4.0.hex`,
  `prebuilt/N9600A-mode1-v0.4.0.hex`,
  `prebuilt/N9600A-mode2-v0.4.0.hex`,
  `prebuilt/N9600A-mode3-v0.4.0.hex`,
  `prebuilt/N9600A-mode4-v0.4.0.hex`,
  `prebuilt/N9600A-mode5-v0.4.0.hex`,
  `prebuilt/N9600A-mode7-v0.4.0.hex`,
  `prebuilt/N9600A-mode8-v0.4.0.hex`,
  `prebuilt/N9600A-mode9-v0.4.0.hex`,
  `prebuilt/N9600A-mode10-v0.4.0.hex`,
  `prebuilt/N9600A-mode11-v0.4.0.hex`,
  `prebuilt/N9600A-mode12-v0.4.0.hex`,
  `prebuilt/N9600A-mode14-v0.4.0.hex`,
  `prebuilt/N9600A-ofdm-v0.6.0.hex` and
  `prebuilt/N9600A-512-ofdm-v0.7.1.hex` are byte-identical to their
  `make` outputs; `prebuilt/hello-world.wav` is a decodable 1200 baud AFSK
  recording generated from the same modem code.

Not implemented: KISS on the host port, CSMA, multi-mode operation in one
image, digipeating, connected-mode AX.25 (host side), sampling TX delay
pot RV2, SW2 TEST TX, an equaliser/timing diversity/soft-erasure RS in
the PSK receiver, timing diversity or frequency bank in the C4FSK
receiver, persistent configuration across reboot, RX quality metadata,
and calibrated hardware audio/RF measurement.

## Quick start

Toolchain: `gcc` and `python3` for tests (numpy only for the optional
`qpsk-rx-oracle` fixture runner); Microchip **XC16 v2.10** for the
firmware build (on the reference machine at
`/opt/microchip/xc16/v2.10`). Host library and flasher use only the
Python standard library (termios fallback when pyserial is absent).

```sh
make XC16_BIN=/opt/microchip/xc16/v2.10/bin firmware   # mule v0.4.0
make MODE=ofdm XC16_BIN=/opt/microchip/xc16/v2.10/bin firmware   # experimental OFDM v0.6.0 (format 192 TX, bounded 192-198 codec)
make CHIP=512 MODE=ofdm XC16_BIN=/opt/microchip/xc16/v2.10/bin firmware   # offline-prepared 512GP OFDM v0.7.1
make test
make wav direwolf-test   # optional Dire Wolf atest decode of AFSK hello WAV
make qpsk-wav            # PSK WAV samples at 50 ms default preamble
make c4fsk-wav           # C4FSK mode 3/1 WAV samples
make afsk-wav            # AFSK mode 7/12/14 WAV samples
make gfsk-wav            # GFSK mode 0/2/4 WAV samples
make qpsk-rx-oracle      # host PSK RX against pdn fixtures
make perf-test           # deterministic XC16 sim30 receiver cycle benchmark
```

`make perf-test` builds an XC16 harness for each PSK, C4FSK, GFSK and
AFSK receiver, feeds full 57600 Hz reference bursts through sim30 in
1024-sample chunks, checks that each decodes and that every chunk stays
below the 1152 cycles/sample real-time budget, and prints the measured
cycles.

Single-mode C4FSK, PSK, GFSK and AFSK images are selected at build time:

```sh
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode0 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode1 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode2 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode3 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode4 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode5 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode7 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode8 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode9 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode10 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode11 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode12 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode14 firmware
```

They produce `firmware/build/N9600A-mode0-v0.4.0.hex` through
`mode14-v0.4.0.hex` with the stock bootloader overlay and native host
protocol. All single-mode v0.4.0 images integrate fixed-point TX and RX,
pass host validation and have been exercised through the USB audio
interface on the bench; stock over-air interoperability remains to be
tested. All single-mode v0.4.0 modes default to 0 ms key-up, 50 ms
preamble and 20 ms tail; adjust with the `config` command.

### Flashing

From stock firmware, enter the bootloader with the legacy path (or stock
`flashtnc.py`):

```sh
python3 tools/ninotnc_flash.py prebuilt/N9600A-native-v0.4.0.hex /dev/ttyACM0 --legacy
```

Once custom firmware is running, the native path is the default:

```sh
python3 tools/ninotnc_flash.py prebuilt/N9600A-mode9-v0.4.0.hex /dev/ttyACM0
```

The stock updater remains a recovery fallback because the application
recognises the idle `C0 0D 37 C0` escape (this needs a separate checkout
of <https://github.com/ninocarrillo/flashtnc>, for example cloned as
`flashtnc/` beside this repository):

```sh
python3 flashtnc/flashtnc.py prebuilt/N9600A-native-v0.4.0.hex /dev/ttyACM0
```

### Host smoke test

```sh
python3 tools/ninotnc_host.py --port /dev/ttyACM0 info
python3 tools/ninotnc_host.py --port /dev/ttyACM0 meta
python3 tools/ninotnc_host.py --port /dev/ttyACM0 send-hello --identity M0LTE
python3 tools/ninotnc_host.py --port /dev/ttyACM0 monitor --seconds 30
python3 tools/ninotnc_host.py --port /dev/ttyACM0 config
python3 tools/ninotnc_host.py --port /dev/ttyACM0 config --preamble-ms 50 --tail-ms 100
python3 tools/bench_exercise.py /dev/ttyACM0
```

Set **SW3 TDC open** (AC coupling) before transmitting. SW1 is ignored
and reported in metadata. Full bench steps, expected values,
troubleshooting and recovery are in
[docs/bringup.md](docs/bringup.md).

## Documentation

| Document | Contents |
|---|---|
| [docs/design.md](docs/design.md) | firmware architecture, host layer, mule, C4FSK/PSK mode integration, OFDM-FM bounded multi-format codec, timing mapping, bootloader, LEDs, file map |
| MHI wire protocol in [packet-net/modem-host](https://github.com/packet-net/modem-host/blob/main/docs/wire-format.md) | standard-track target requirements and exact version 2 draft wire encoding, session, messages, extensions, events, open questions |
| [docs/ninotnc-profile.md](docs/ninotnc-profile.md) | NinoTNC device profile: metadata/config keys, protocol wrapper, mode payload profiles, bootloader escape and remaining standard gaps |
| [docs/mode-1-3.md](docs/mode-1-3.md) | mode 1/3 C4FSK parameters, waveform, fixed-point TX/RX engines and host limits |
| [docs/mode-5-9.md](docs/mode-5-9.md) | mode 5/9 QPSK waveform, IL2P+CRC framing, fixed-point TX/RX engines and limits |
| [docs/mode-8-10-11.md](docs/mode-8-10-11.md) | mode 8/10 BPSK and mode 11 QPSK parameters, waveform, RX additions and host limits |
| [docs/mode-0-2-4-7-12-14.md](docs/mode-0-2-4-7-12-14.md) | mode 0/2/4 GFSK and mode 7/12/14 AFSK parameters, waveform, linear-phase TX, gain, RX and host limits |
| [docs/validation.md](docs/validation.md) | automated test coverage, pdn oracle results, OBW measurements, hardware bench record and unverified items |
| [docs/hardware.md](docs/hardware.md) | N9600A4r2 schematic analysis, pin map and signal paths |
| [docs/bootloader.md](docs/bootloader.md) | stock bootloader layout, entry paths, flasher and recovery |
| [docs/bringup.md](docs/bringup.md) | build, flash, smoke test, receive test, timing config and troubleshooting checklist |
| [web/](web/) | browser Web Serial flasher published at <https://m0lte.github.io/ninotnc-mhi/> with prebuilt images and stock v3.44 restore |
| [docs/ofdm-fm-subset-plan.md](docs/ofdm-fm-subset-plan.md) | proposed staged plan, gates and host mode boundary for a reduced OFDM-FM subset (ADR 0006) |
| [docs/adr/](docs/adr/README.md) | architecture decision records |

## Repository layout

```
firmware/
  src/main.c, board.c/h, app.c/h     application, peripherals and mode integration
  src/host/                          native wire framing codec and constants
  src/modem/                         AX.25, HDLC, AFSK, GFSK, KISS (host tests only), IL2P+CRC, C4FSK TX/RX, QPSK/BPSK TX, PSK RX, AFSK/GFSK TX/RX, OFDM-FM 192-198 codec
  linker/p33EP256GP502_app.gld       application capped below PC 0x029400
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
  gen_c4fsk_wav.c, c4fsk_rx_decode.c builds and decodes mode 1/3 C4FSK WAV samples
  gen_qpsk_wav.c                     builds mode 5/8/9/10/11 PSK WAV samples
  gen_afsk_wav.c, gen_gfsk_wav.c     build mode 7/12/14 and mode 0/2/4 WAV samples
  afsk_rx_decode.c, gfsk_rx_decode.c standalone host AFSK/GFSK RX decoders
  qpsk_rx_decode.c, qpsk_rx_fixtures.py  PSK RX decoder and oracle fixture runner
  sim_perf.py                        deterministic XC16 sim30 receiver cycle benchmark
  kiss_demo.py                       KISS helper for stock firmware
prebuilt/                            prebuilt hex images and hello-world.wav
tests/
  test_modem.c, test_wire.c, test_c4fsk.c, test_il2p.c, test_ofdm.c,
  test_qpsk_tx.c, test_bpsk_tx.c, test_qpsk_rx.c, test_afsk_modes.c, test_gfsk_modes.c
  test_image.py, test_tools.py, test_ninotnc_host.py
docs/                                design, protocol, modes, validation, hardware, bootloader, bringup, ADRs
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
