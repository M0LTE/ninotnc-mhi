# Bench bring-up and tests

Bench checklist for an N9600A4r2 (dsPIC33EP256GP502 in a 28-pin SPDIP,
stock bootloader v3.06 or later, ideally v3.44; or a pin-compatible
dsPIC33EP512GP502 with stock v4.44 bootloader). Current image families
are the v0.4.0 1200 baud AFSK AX.25 mule, the v0.4.0 C4FSK modes 1 and 3
(9600 and 19200 bit/s IL2P+CRC), the v0.4.0 PSK modes 5, 8, 9, 10 and 11
(QPSK and BPSK IL2P+CRC), the v0.4.0 GFSK modes 0, 2 and 4 (9600/4800
baud AX.25 or IL2P+CRC), the v0.4.0 AFSK modes 7, 12 and 14 (1200/300
baud IL2P+CRC or AX.25), the experimental v0.6.1 256GP OFDM-FM image
(format 192 host TX, bounded 192-198 Z=16 codec), and the
offline-prepared v0.7.2 512GP OFDM-FM image (single-block
Z=16/32/48/64 codec, adaptive drive; hardware validation pending a 512GP
board). They keep the stock bootloader and use the
version 2 standard-track draft native host protocol in
the modem-host repo (`docs/wire-format.md`, <https://github.com/packet-net/modem-host/blob/main/docs/wire-format.md>) and
`docs/ninotnc-profile.md`. The latest
hardware bench record is in `docs/validation.md`.

## 1. Build and check locally

```sh
make XC16_BIN=/opt/microchip/xc16/v2.10/bin firmware
make images XC16_BIN=/opt/microchip/xc16/v2.10/bin   # all images from source
make test
make wav direwolf-test   # optional Dire Wolf check of the AFSK hello WAV
make qpsk-wav            # 50 ms default PSK mode 5/8/9/10/11 WAV samples
make c4fsk-wav           # 50 ms default C4FSK mode 3/1 WAV samples
make afsk-wav            # 50 ms default AFSK mode 7/12/14 WAV samples
make gfsk-wav            # 50 ms default GFSK mode 0/2/4 WAV samples
make c4fsk-rx-decode     # standalone host C4FSK RX decoder
make afsk-rx-decode      # standalone host AFSK RX decoder
make gfsk-rx-decode      # standalone host GFSK RX decoder
make perf-test           # deterministic XC16 sim30 receiver cycle benchmark
make perf-ofdm           # XC16 sim30 OFDM 512GP Z=32 clean and LDPC timing
make qpsk-rx-oracle      # host PSK RX against pdn-soundmodem fixtures
```

Outputs:

- `firmware/build/N9600A-native-v0.4.0.hex` (mule, 2394 lines)
- `firmware/build/app.elf`, `app.hex`, `app.map` (application only)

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

They produce `firmware/build/N9600A-mode0-v0.4.0.hex` (3676 lines),
`mode1` (3554), `mode2` (3680), `mode3` (3554), `mode4` (3681), `mode5`
(6425), `mode7` (4447), `mode8` (5658), `mode9` (6423), `mode10` (5659),
`mode11` (6422), `mode12` (4446) and `mode14` (4451). `make images`
builds the whole set (including both OFDM images) into `firmware/build/`;
release workflow runs publish those built images as GitHub release assets
instead of committing prebuilt binaries. The
default `MODE` is `mule`; switching modes forces a rebuild through
`firmware/build/.mode-$(CHIP)-$(MODE)`. `MODE=ofdm` on the default
`CHIP=256` builds the experimental v0.6.1 OFDM image (7203 lines);
`CHIP=512 MODE=ofdm` builds the offline-prepared v0.7.2 512GP image
(8489 lines) using the stock v4.44 bootloader at PC `0x054400`. The
`CHIP=512` target also builds the other single-mode images with the
512GP linker and bootloader and `-512` filenames, e.g.
`firmware/build/N9600A-512-native-v0.4.0.hex`; those 512GP builds are
not hardware-validated yet.

`make test` runs the AFSK loopback simulation (1047 checks), C wire, C4FSK
TX/RX (250 checks), IL2P (5336 checks), M0LTE bounded formats 192-198
OFDM Z=16 (884 checks), extended 512GP OFDM (1419 checks), OFDM adaptive
selection and drive (176 checks), QPSK TX (168204), BPSK TX (288685), PSK RX
(1662), AFSK modes (152) and GFSK modes (547) tests, image/build checks
(16 and 7 tests) and 40 Python host/flasher tests. `make
qpsk-rx-oracle` needs numpy and defaults to the pdn-soundmodem `samples`
directory at `/home/tf/work124/pdn-soundmodem/samples`. To use another
checkout, run
`python3 tools/qpsk_rx_fixtures.py --decoder firmware/build/qpsk_rx_decode --samples <pdn>/samples`
directly (the Makefile target does not forward `--samples`).

## 2. Before flashing

- Keep the stock image for restore:
  `https://raw.githubusercontent.com/ninocarrillo/flashtnc/master/N9600A-v3-44.hex`
  for 256GP or
  `https://raw.githubusercontent.com/ninocarrillo/flashtnc/master/N9600A-v4-44.hex`
  for 512GP.
- For receive-only checks, disconnect the PTT line before opening a host
  session. Stock-compatible modes key on host sends. During an active
  session OFDM can also key automatically for reports, queries, address
  announcements and identification. SW2 does nothing.
- Set SW3 **TDC open** (AC coupling). Set LVL and RG for the radio/audio
  source. SW1 is ignored by all images and its nibble is reported in
  metadata.
- Run nothing else on the TNC serial port during flashing.
- Unqualified builds target dsPIC33EP256GP (256GP) and carry the v3.44
  bootloader; `CHIP=512` builds target dsPIC33EP512GP (512GP) and carry
  the v4.44 bootloader. Do not flash a 256GP image on a 512GP board or
  a 512GP image on a 256GP board; the flasher checks the signature line
  and the bootloader version case and aborts on a mismatch. The 512GP
  images are prepared and multi-image tested offline only, not yet
  hardware-validated. On the current bench the TNC is `/dev/ttyACM0` on
  `pi@radio3`; the separate `/dev/ttyUSB0` CP2102 is unrelated and must
  not be touched.

## 3. Flash from stock firmware

Stock NinoTNC firmware speaks KISS and only accepts the bootloader
escape, so first flash uses `--legacy` (or stock `flashtnc.py`):

```sh
python3 tools/ninotnc_flash.py firmware/build/N9600A-native-v0.4.0.hex /dev/ttyACM0 --legacy
python3 tools/ninotnc_flash.py firmware/build/N9600A-mode9-v0.4.0.hex /dev/ttyACM0 --legacy
```

The stock updater also works unchanged:

```sh
python3 flashtnc/flashtnc.py firmware/build/N9600A-native-v0.4.0.hex /dev/ttyACM0
```

The `flashtnc/flashtnc.py` command requires a separate checkout of
<https://github.com/ninocarrillo/flashtnc> (for example cloned as
`flashtnc/` next to this repository); that directory is not part of this
repo.

Expected:

- hex target identified as dsPIC33EP256GP (or dsPIC33EP512GP for
  `CHIP=512` images, signature `:108800002f...00cc`) via the bootloader
  signature
- bootloader entered and answers `K` (or a `V` probe fallback if `K` is
  missed)
- bootloader version `d` (v3.44 256GP) or `D` (v4.44 512GP)
- expected number of hex lines accepted (2394 mule, 3676 mode 0, 3554
  modes 1/3, 3680 mode 2, 3681 mode 4, 6425 mode 5, 4447 mode 7, 5658
  mode 8, 6423 mode 9, 5659 mode 10, 6422 mode 11, 4446 mode 12, 4451
  mode 14, 7203 256GP OFDM v0.6.1, 8489 512GP OFDM v0.7.2)
- `Z` / firmware update successful; the TNC resets and the PKT LED (D4)
  blinks once for about 250 ms.

Once a v2-protocol image is running, omit `--legacy` to use the native
`ENTER_BOOTLOADER` path. On a stock-firmware board, use `--legacy` for
the first flash (the v2 HELLO will not handshake with stock firmware). If
the updater reports the wrong target or refuses the bootloader version,
stop; do not force it.

## 4. First native smoke test over USB

```sh
python3 tools/ninotnc_host.py --port /dev/ttyACM0 info
python3 tools/ninotnc_host.py --port /dev/ttyACM0 meta
```

Expected from `info`:

- modem name `N9600A native modem`, firmware `0.4.0` (all images)
- protocol version 2; maximum frame 640, maximum datagram 512, clock
  57604 Hz; lease 5000 ms, ACK timeout 400 ms
- capabilities `0x0000070e`: ExactTransmitted, Cancel, ChannelBusy,
  Congestion, Occupancy, ExpeditedFirstSlot; all other contract
  capabilities false
- protocol features `0x00000007`: metadata, management_config,
  profile_extensions.

Expected metadata:

- firmware name/version, board `N9600A4r2`, MCU `dsPIC33EP256GP502`, Fcy
  66360000 Hz
- mode description: mule `1200 AFSK AX.25 (native mule)` / `AFSK Bell
  202` / `AX.25 HDLC` / 1200/1200 / carrier 0 / bandwidth 0 / mode 6;
  mode 1 `19200 C4FSK IL2P+CRC (NinoTNC mode 1)` / `C4FSK 9600 Bd` /
  `IL2P+CRC` / 19200/9600 / carrier 0 / limit 20000 / mode 1; mode 3
  `9600 C4FSK IL2P+CRC (NinoTNC mode 3)` / `C4FSK 4800 Bd` /
  `IL2P+CRC` / 9600/4800 / carrier 0 / limit 10000 / mode 3; mode 5
  `3600 QPSK IL2P+CRC (NinoTNC mode 5)` / `QPSK 1800 Bd` /
  `IL2P+CRC` / 3600/1800 / carrier 1650 / limit 3000 / mode 5; mode 8
  `300 BPSK IL2P+CRC (NinoTNC mode 8)` / `BPSK 300 Bd` / `IL2P+CRC` /
  300/300 / carrier 1500 / limit 500 / mode 8; mode 9 `600 QPSK
  IL2P+CRC (NinoTNC mode 9)` / `QPSK 300 Bd` / `IL2P+CRC` / 600/300 /
  carrier 1500 / limit 500 / mode 9; mode 10 `1200 BPSK IL2P+CRC
  (NinoTNC mode 10)` / `BPSK 1200 Bd` / `IL2P+CRC` / 1200/1200 /
  carrier 1500 / limit 2400 / mode 10; mode 11 `2400 QPSK IL2P+CRC
  (NinoTNC mode 11)` / `QPSK 1200 Bd` / `IL2P+CRC` / 2400/1200 /
  carrier 1500 / limit 2400 / mode 11; mode 0 `9600 GFSK AX.25
  (NinoTNC mode 0)` / `GFSK 9600 Bd` / `AX.25 HDLC` / 9600/9600 /
  carrier 0 / limit 20000 / mode 0; mode 2 `9600 GFSK IL2P+CRC (NinoTNC
  mode 2)` / `GFSK 9600 Bd` / `IL2P+CRC` / 9600/9600 / carrier 0 /
  limit 20000 / mode 2; mode 4 `4800 GFSK IL2P+CRC (NinoTNC mode 4)` /
  `GFSK 4800 Bd` / `IL2P+CRC` / 4800/4800 / carrier 0 / limit 10000 /
  mode 4; mode 7 `1200 AFSK IL2P+CRC (NinoTNC mode 7)` / `AFSK Bell
  202` / `IL2P+CRC` / 1200/1200 / carrier 1700 / limit 3000 / mode 7;
  mode 12 `300 AFSK AX.25 (NinoTNC mode 12)` / `AFSK 300 Bd` / `AX.25
  HDLC` / 300/300 / carrier 1700 / limit 500 / mode 12; mode 14 `300
  AFSK IL2P+CRC (NinoTNC mode 14)` / `AFSK 300 Bd` / `IL2P+CRC` /
  300/300 / carrier 1700 / limit 500 / mode 14
- max datagram 512, DIP switch nibble as wired, PTT state 0, rising
  uptime ticks
- PSK modes only: `0x0200 rx_freq_offset` (i32 centi-Hz; can be nonzero
  on idle noise), `0x0301 tx_preamble_ms` and `0x0303 tx_preamble_bits`
- C4FSK and AFSK/GFSK modes: `0x0301 tx_preamble_ms` and
  `0x0303 tx_preamble_bits` (no `0x0200 rx_freq_offset`)
- all images: `0x0300 tx_keyup_ms`, `0x0302 tx_tail_ms`; 19 metadata
  items on the mule, 20 on the OFDM image (adds `0x0109 tx_format_cap`),
  21 on C4FSK/AFSK/GFSK modes and 22
  on PSK modes.
- Protocol byte handling: host datagrams are opaque and `protocol` is
  carried unchanged. In NinoTNC stock modes, protocol 0 (`Ax25Frame`) is
  the stock AX.25-shaped payload; non-zero protocols use the profile
  wrapper `0xFF, protocol, datagram` on air. Protocol 0 frames sent by
  older stock peers still decode unchanged.

If there is no reply, check UART PPS/baud, TX/RX orientation and that the
board reset into the expected image (PKT blink, D6 off on idle).

## 5. Identity, transmit and events

```sh
python3 tools/ninotnc_host.py --port /dev/ttyACM0 send-hello --identity M0LTE
```

The helper sets the identity, sends the 27-byte AX.25 UI frame
`HELLO>CQ: hello world` (without FCS) to `Everyone`, and waits for
`TRANSMITTED`. Expected default airtime:

| Image | Format / rate | Preamble | TRANSMITTED airtime_ticks |
|---|---|---|---|
| mule (default key-up 300 ms) | 6 / 1200 | 16 HDLC flags + 2 tail flags | 18048 (0.313 s audio) |
| mode 1 (50 ms preamble) | 1 / 19200 | 960 bits / 480 symbols | 4521 (0.078 s audio) |
| mode 3 (50 ms preamble) | 3 / 9600 | 480 bits / 240 symbols | 6105 (0.106 s audio) |
| mode 5 (50 ms preamble) | 5 / 3600 | 180 bits / 90 symbols | 11681 (0.203 s audio) |
| mode 8 (50 ms preamble) | 8 / 300 | 24 bits / 24 symbols | 104448 (1.813 s audio) |
| mode 9 (50 ms preamble) | 9 / 600 | 32 bits / 16 symbols | 55873 (0.970 s audio) |
| mode 10 (50 ms preamble) | 10 / 1200 | 60 bits / 60 symbols | 27840 (0.483 s audio) |
| mode 11 (50 ms preamble) | 11 / 2400 | 120 bits / 60 symbols | 16081 (0.279 s audio) |
| mode 0 (50 ms preamble) | 0 / 9600 | 60 flags / 480 bits | 4425 (0.077 s audio) |
| mode 2 (50 ms preamble) | 2 / 9600 | 480 bits / 480 symbols | 6057 (0.105 s audio) |
| mode 4 (50 ms preamble) | 4 / 4800 | 240 bits / 240 symbols | 9177 (0.159 s audio) |
| mode 7 (50 ms preamble) | 7 / 1200 | 60 bits | 27840 (0.483 s audio) |
| mode 12 (50 ms preamble) | 12 / 300 | 24 leading bits (8 training + 2 flags) | 54016 (0.938 s audio) |
| mode 14 (50 ms preamble) | 14 / 300 | 16 bits | 104704 (1.818 s audio) |

The mule also keys a 300 ms silent lead before flags; all single-mode
v0.4.0 images default to 0 ms key-up. All add a 20 ms PTT tail after
audio. `TRANSMITTED` is raised at
the last audio sample, before the tail finishes; key-up and tail count as
own `CHANNEL_BUSY`/occupancy but not audio airtime.

Observe D6 (TX QUEUE) and D1 (TX) lighting, PTT (DB9 pin 3) pulling low,
filtered audio on TP1 / DB9 pin 1, and decode with another modem or sound
card. The mule frame should decode as `HELLO>CQ: hello world` at 1200
baud AFSK; C4FSK frames require an IL2P+CRC C4FSK receiver (pdn-soundmodem
or the same firmware mode); PSK frames require an IL2P+CRC QPSK or BPSK
receiver; modes 0/2/4/7/12/14 require the matching GFSK or AFSK
reference decoder (pdn-soundmodem or the same firmware mode).

Queue behaviour to try:

- Send datagrams quickly to fill the four-slot queue; the next returns
  `QueueFull`, and `CONGESTION` reports writable false then true as slots
  free.
- `CANCEL_TAG` or `CANCEL_ADDRESS` before a queued burst keys produces
  `DROPPED(Cancelled)` in queue order.
- `SNAPSHOT` after sending to an address returns one Configured link
  state per non-`Everyone` destination in first-sent order.
- `tools/bench_exercise.py /dev/ttyACM0` runs the full protocol exercise
  (it keys PTT, so connect a dummy load or radio first).

## 6. TX timing configuration

```sh
python3 tools/ninotnc_host.py --port /dev/ttyACM0 config
python3 tools/ninotnc_host.py --port /dev/ttyACM0 config --keyup-ms 10 --preamble-ms 50 --tail-ms 100
```

Values are 0..2550 ms; `tx_preamble_ms` is accepted on all C4FSK, PSK,
GFSK and AFSK single-mode images (mule returns Unsupported). Settings
persist across sessions until reboot, apply from the next burst and
appear in metadata. Mode-specific preamble formulas and defaults are in
`docs/design.md` and `docs/ninotnc-profile.md`. Examples:
mode 9 preamble 100 ms gives `tx_preamble_bits` 60 and hello airtime
58561 ticks; `tx_keyup_ms` delays `TRANSMITTED` by that lead;
`tx_tail_ms` keys the transmitter for that long after audio; `CHANNEL_BUSY`
clears for the longer of `tx_tail_ms` and the fixed 100 ms own-busy tail
after `TRANSMITTED` (20 ms tail gives about a 100 ms busy tail, 250 ms
gives about 250 ms). Key-up and tail also appear in occupancy `own`. The
TX bit/stream buffer is fixed at 768 bytes, so very large preamble
settings can make long datagrams fail packing at kickoff and be dropped
with `NoLongerFits`; for a full 512-byte protocol-0 frame the first
failing settings are 155 ms (mode 3), 78 ms (mode 1), 414 ms (mode 5),
2482 ms (mode 9), 1241 ms (mode 10), 621 ms (mode 11), 1241 ms (mode 7),
156 ms (mode 2) and 311 ms (mode 4); non-zero protocol adds the 2-byte
profile wrapper, first failing at 154 ms, 77 ms, 410 ms, 2455 ms, 1228
ms, 614 ms, 1228 ms, 154 ms and 307 ms respectively. Modes 8 and 14 fit
every configured preamble up to 2550 ms.

## 7. C4FSK, PSK, GFSK and AFSK mode receive test

```sh
python3 tools/ninotnc_host.py --port /dev/ttyACM0 monitor --seconds 30
```

For C4FSK modes 3 or 1, feed a matching C4FSK+IL2P+CRC baseband signal
into DB9 RX (TP3); for PSK modes 5, 8, 9, 10 or 11 feed a matching
QPSK/BPSK+IL2P+CRC signal; for GFSK modes 0/2/4 feed baseband GFSK; for
AFSK modes 7/12/14 feed the matching Bell 202 or 300 baud HF tones. AC
couple and keep roughly 0.1 to 1 V p-p at TP3 without clipping (C16
blocks DC; U1D and the ADC input sit at an internal 1.65 V bias). On a
good frame DCD (D3) should assert during the burst, PKT (D4) should pulse
and a `RECEIVED` event should carry the 1..512 byte AX.25 datagram
without FCS. Bad RS/CRC/FCS frames pulse CRC (D5). `0x0200` metadata
reports the tracked carrier offset on PSK modes; C4FSK/AFSK/GFSK have no
carrier-offset key. All single-mode receivers use one timing phase; the
ones with energy-gate DCD use the adaptive energy floor. Host validation
against pdn, stock NinoTNC, QtSoundModem and demo WAV fixtures, plus
bidirectional USB audio interface bench validation, is in
`docs/validation.md`.

## 8. AFSK receive test (mule)

```sh
python3 tools/ninotnc_host.py --port /dev/ttyACM0 monitor --seconds 30
```

Feed a 1200 baud AFSK AX.25 signal into DB9 RX (TP3), AC coupled and
roughly 0.1 to 1 V p-p without clipping (C16 blocks DC; stock U1D and the
ADC input sit at an internal 1.65 V bias). DCD (D3) should assert, PKT
(D4) pulse and a `RECEIVED` event carry the datagram. Bad FCS pulses CRC
(D5) and raises no event.

## 9. Reflash tests

Native path from any running custom image (mule, PSK or OFDM):

```sh
python3 tools/ninotnc_flash.py firmware/build/N9600A-mode9-v0.4.0.hex /dev/ttyACM0
```

Legacy recovery path (also what stock `flashtnc.py` uses):

```sh
python3 tools/ninotnc_flash.py firmware/build/N9600A-native-v0.4.0.hex /dev/ttyACM0 --legacy
```

Both should enter the bootloader (`K` or `V` probe fallback), read `d`
from `V`, accept the image and reset into it. Restoring stock with the
upstream `flashtnc.py` and `N9600A-v3-44.hex` should also work; after
that stock GETVER (KISS `0x08`) returns `3.44`. Stock restore was not run
end to end during the latest bench session.

## 10. If something does not work

| Symptom | Things to check |
|---|---|
| No USB serial device | USB cable, MCP2221A enumeration; board 3.3 V rail (U2, C3) |
| No `HELLO_ACK` | UART PPS/baud, TX/RX orientation (MCP2221A URx pin 5 from RB6, UTx pin 6 to RB5), crystal, correct image running (not stock v3.44) |
| TX LED/PTT works but no audio | OC1 PWM on RB10, SW3 TDC open, level pot RV1, Bessel filter supplies |
| Audio but no decode by receiver | radio/audio level and deviation, mode match (1, 3, 5, 8, 9, 10, 11 or AFSK), 50 ms default preamble/settling, receiver carrier offset for PSK; for C4FSK check the baseband path passes the 9600/19200 bit/s signal and the gain is not clipping |
| AFSK RX never decodes | AC-coupled signal at TP3 (roughly 0.1 to 1 V p-p, not clipping; internal 1.65 V bias), RG gain, ADC RA0 |
| PSK RX never decodes | mode image match, IL2P+CRC source, signal level, frequency offset beyond tested ranges (+/-35 Hz mode 9, +/-50 Hz mode 8, +/-100 Hz mode 11, +/-150 Hz mode 10, +/-100 Hz mode 5), `0x0200` offset while receiving |
| C4FSK RX never decodes | mode image match (1 or 3), IL2P+CRC source, 0.1 to 1 V p-p baseband level without clipping, AC-coupled signal path, preamble/settling, no RX offset metadata on these images |
| Native flasher cannot enter bootloader | Confirm custom firmware is running and `info` works; `ENTER_BOOTLOADER` needs a live session; flasher probes `V` if `K` is missed |
| Legacy flash fails at bootloader entry | Check app reached main loop (PKT blink), UART1 PPS/baud, and that the legacy scanner sees idle bytes |
| Bricked before UART responds | Recover with ICSP on J4 and a PICkit-compatible programmer |

## 11. Scope and known limits

- Single-mode images only: v0.4.0 mule 1200 AFSK AX.25, v0.4.0 modes 1
  and 3 C4FSK+IL2P+CRC, v0.4.0 modes 5, 8, 9, 10 or 11 PSK+IL2P+CRC, or
  the experimental v0.6.1 256GP OFDM image (first-contact format 192;
  bounded adaptive format selection over 192-198 with Z=16 caps from
  training SNR and reports/preludes; host contract `Adaptive` with real
  path LinkState and max datagram 31; carrier offsets through about
  +/-125 Hz), or the offline-prepared v0.7.2 512GP OFDM image (same mode
  layer with single-block Z=16/32/48/64 caps, max datagram 175 and
  adaptive drive, pending hardware validation). No multi-mode image,
  CSMA/persistence, digipeating or connected-mode AX.25 (host side) and
  no KISS host API.
- TX timing key-up/tail/preamble is set through the host protocol; RV2 is
  sampled only by the OFDM image as its maximum TX format ceiling and SW2
  is unused. Configuration is volatile across reboot.
- The queue holds four datagrams plus the active burst; eight non-
  `Everyone` addresses are remembered.
- PSK RX is single-branch, single timing phase, without equaliser,
  timing diversity or soft-erasure RS. The off-air beacon fixture needs
  more than its 8-byte RS correction limit. RX quality is not reported.
- C4FSK RX is single timing phase (no frequency bank or timing
  diversity), with a 5-tap decision-directed NLMS equaliser and an
  energy-gate DCD. Hardware C4FSK RX audio and closed-loop decode are
  pending a bidirectional audio interface.
- Hardware RX audio, over-the-air decode, stock NinoTNC interoperability,
  PTT/audio spectrum and deviation measurements are still pending.
