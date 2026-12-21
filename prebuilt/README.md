# Prebuilt artefacts

Built from the commits in this repository with XC16 v2.10 (`make firmware`,
`make MODE=mode0 firmware` through `make MODE=mode14 firmware` for the
NinoTNC modes present here, `make MODE=ofdm firmware`,
`make CHIP=512 MODE=ofdm firmware`, `make wav`).

- `N9600A-native-v0.4.0.hex`: v0.4.0 1200 baud AFSK AX.25 protocol mule
  behind the version 2 standard-track draft host protocol. SHA-256
  `843728995f2859083f2bacc192709d88a4c215fa2e313140c01a1cd0ba331448`.
- `N9600A-mode0-v0.4.0.hex`: v0.4.0 NinoTNC mode 0 single-mode image
  (9600 baud GFSK AX.25 HDLC with G3RUH scrambling, 57-tap pulse shaping,
  3676 hex lines, 44420 application bytes). SHA-256
  `856c0f3f3939e00d2d292ef6dab8acd9fe9278ceb77462e98564e953e4c84c57`.
- `N9600A-mode2-v0.4.0.hex`: v0.4.0 NinoTNC mode 2 single-mode image
  (9600 baud GFSK IL2P+CRC, 57-tap pulse shaping, 3681 hex lines, 44492
  application bytes). SHA-256
  `316332809b575ccf71e6125f3f52bb4f19ba847fd50d6b111de550bac35ffc8c`.
- `N9600A-mode4-v0.4.0.hex`: v0.4.0 NinoTNC mode 4 single-mode image
  (4800 baud GFSK IL2P+CRC, 57-tap pulse shaping, 3682 hex lines, 44508
  application bytes). SHA-256
  `36cda8cfdad27b733eea2ecd77ce3298fcb3780dbf07e9acb28207349ea3b1ff`.
- `N9600A-mode1-v0.4.0.hex`: v0.4.0 NinoTNC mode 1 single-mode image
  (19200 bit/s C4FSK, 9600 baud, baseband, IL2P+CRC, fixed-point TX and
  RX, 3554 hex lines, 42460 application bytes). SHA-256
  `dc2f282e700acda20044574c2e87bc141f326ff63c62c50163d71868e205083d`.
- `N9600A-mode3-v0.4.0.hex`: v0.4.0 NinoTNC mode 3 single-mode image
  (9600 bit/s C4FSK, 4800 baud, baseband, IL2P+CRC, fixed-point TX and
  RX, 3554 hex lines, 42460 application bytes). SHA-256
  `83a817c91340f9798a3b36c5372a329203ab499843389eb8b138b4576efe3b67`.
- `N9600A-mode5-v0.4.0.hex`: v0.4.0 NinoTNC mode 5 single-mode image
  (3600 bit/s QPSK, 1800 baud, 1650 Hz carrier, IL2P+CRC, fixed-point TX
  and RX, 6425 hex lines, 88384 application bytes). SHA-256
  `0a30bd95d7cde851208f02bc1da3d1a6026acd50dcce017142ab89483674dac0`.
- `N9600A-mode9-v0.4.0.hex`: v0.4.0 NinoTNC mode 9 single-mode image
  (600 bit/s QPSK, 300 baud, 1500 Hz carrier, IL2P+CRC, 500 Hz chunk,
  fixed-point TX and RX, 6424 hex lines, 88364 application bytes). SHA-256
  `d6f656b63f3c9eaf12202826cd99380b648bc3c75ce94f4b8acedb15328d96d9`.
- `N9600A-mode7-v0.4.0.hex`: v0.4.0 NinoTNC mode 7 single-mode image
  (1200 baud Bell 202 AFSK IL2P+CRC, 4448 hex lines, 56764 application
  bytes). SHA-256
  `7e03854b9c7d6780c2b13e7cfc61ee2837837c0bebcbaebf5549b2fd5d51c8be`.
- `N9600A-mode8-v0.4.0.hex`: v0.4.0 NinoTNC mode 8 single-mode image
  (300 bit/s BPSK, 300 baud, 1500 Hz carrier, IL2P+CRC, 500 Hz chunk,
  fixed-point TX and RX, 5659 hex lines, 76120 application bytes). SHA-256
  `e3bee1f00e72bf5570c1da9913c2aca6007125668d304f4ae7be437d2f838677`.
- `N9600A-mode10-v0.4.0.hex`: v0.4.0 NinoTNC mode 10 single-mode image
  (1200 bit/s BPSK, 1200 baud, 1500 Hz carrier, IL2P+CRC, fixed-point TX
  and RX, 5659 hex lines, 76128 application bytes). SHA-256
  `60fdd432045e9f9bf9905a2cc6f83f2f335eb4e3c176e3f0bbec0405c0cd8f57`.
- `N9600A-mode11-v0.4.0.hex`: v0.4.0 NinoTNC mode 11 single-mode image
  (2400 bit/s QPSK, 1200 baud, 1500 Hz carrier, IL2P+CRC, fixed-point TX
  and RX, 6423 hex lines, 88344 application bytes). SHA-256
  `461e60372bc6fc797d261a25eb0df1a3bb56fc0b8c1739914b4f643a8aef718e`.
- `N9600A-mode12-v0.4.0.hex`: v0.4.0 NinoTNC mode 12 single-mode image
  (300 baud 1600/1800 Hz AFSK AX.25 HDLC, linear-phase band-limited TX,
  4446 hex lines, 56740 application bytes). SHA-256
  `31a26aa5c12c027c7dc531bf6fc336576f7ab5d54c0383323705b3597bb177d4`.
- `N9600A-mode14-v0.4.0.hex`: v0.4.0 NinoTNC mode 14 single-mode image
  (300 baud 1600/1800 Hz AFSK IL2P+CRC, linear-phase band-limited TX,
  4451 hex lines, 56816 application bytes). SHA-256
  `2249bf501d8ae508baa8a33f46dfa34166f8c8b6e8d408ff2552923dec22bc17`.
- `N9600A-ofdm-v0.6.0.hex`: v0.6.0 experimental M0LTE.OfdmFm OFDM-FM
  single-mode image (first-contact format 192, 56 BPSK/QPSK carriers at
  12 kHz baseband; bounded adaptive format selection over formats
  192-198 from training SNR, M0LTE reports/preludes, queries and random
  station-number/id negotiation with clash handling, identification and
  address-announcement bursts, report/prelude support, LED scheme and RV2
  maximum-format ceiling, M0LTE header and payload LDPC codec, opaque
  host frames, MHI `Adaptive` with real path LinkState and max datagram
  31, receiver carrier offsets through about +/-125 Hz; 7175 hex lines,
  100388 application bytes). SHA-256
  `7e2db8b04e0ef246778ebb77d6daa966203a7c4a7fd05141a9ae247e4b7a5b88`.
- `N9600A-512-ofdm-v0.7.1.hex`: v0.7.1 offline-prepared 512GP
  (dsPIC33EP512GP502) experimental OFDM-FM single-mode image with the
  stock v4.44 bootloader at PC `0x054400`. Same adaptive mode layer as
  v0.6.0 with single-block Z=16/Z=32/Z=48/Z=64 lifting, per-format
  symbol caps 136/120/104/88/80/72/64, up to 186 payload bytes and max
  datagram 175 (171 to a located peer at format 192, 169 to Everyone
  with For, 175 to Everyone without For); bounded eight-iteration
  row-sliced payload decode; OFDM read-only tables in program memory
  read with table-read helpers while the upper data window maps the
  work union; data preludes carry capability word revision 0 while
  identification carries tuning bit 1 (`0x0002`); Transmit item marks
  band 6 usable to total drive 9 (unknown calibrated deviation); Tune
  item tag 6, receiver drive advice/trials/bars, sender trials/backoff
  and a bounded one-pass per-symbol clip-filter renderer for offsets
  1..3; 56-carrier SNR effective path quality driving adaptation and
  MHI `Quality` reporting on received frames. 8463 hex lines, 125088
  application bytes, 93333 bytes program memory, 45142 bytes data
  memory and 4010 bytes stack headroom. Not yet hardware-validated.
  SHA-256
  `413d2766709263e612faf248bce4e2b2855c3e654a86d95ac92a23359eca80f8`.
- `hello-world.wav`: 57600 Hz, 16-bit mono AFSK recording of the
  `HELLO>CQ: hello world` frame, generated by `tools/gen_hello_wav.c` from
  the same portable modem code. Dire Wolf's `atest -B 1200 hello-world.wav`
  decodes it.

All sixteen images use the common 125-count peak PWM deviation (see
`docs/validation.md`).

The fifteen 256GP hex images contain the stock v3.44 bootloader and
config words; the 512GP image contains the stock v4.44 bootloader and
config words. Each can be reflashed with `tools/ninotnc_flash.py` (native
or `--legacy`) or with the stock `flashtnc.py` recovery path. Verify with
`tools/verify_image.py` (target auto-detected, or `-t 256gp`/`-t 512gp`).
Rebuild and compare with `make firmware`,
`make MODE=mode0 firmware`, `make MODE=mode1 firmware`,
`make MODE=mode2 firmware`, `make MODE=mode3 firmware`,
`make MODE=mode4 firmware`, `make MODE=mode5 firmware`,
`make MODE=mode7 firmware`, `make MODE=mode8 firmware`,
`make MODE=mode9 firmware`, `make MODE=mode10 firmware`,
`make MODE=mode11 firmware`, `make MODE=mode12 firmware`,
`make MODE=mode14 firmware`, `make MODE=ofdm firmware`,
`make CHIP=512 MODE=ofdm firmware` and `make wav`.
