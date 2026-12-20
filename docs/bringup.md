# Bench bring-up and tests

This is the bench checklist for an N9600A4r2 (dsPIC33EP256GP502 in a
28-pin SPDIP, stock bootloader v3.06 or later, ideally v3.44) running
v0.2.0. Host-side builds and tests pass, and the first full bench run on
`pi@radio3` is recorded in [bench-log.md](bench-log.md).

## 1. Build and check locally

```sh
make XC16_BIN=/opt/microchip/xc16/v2.10/bin firmware
make test
```

Outputs:

- `firmware/build/N9600A-native-v0.2.0.hex` (flashable, 2315 lines)
- `firmware/build/app.elf`, `app.hex`, `app.map` (application only, for
  inspection)

`make test` runs the AFSK loopback simulation (1047 checks), the C wire
and IL2P codec tests, image contract checks, and the Python tool tests. The image
test confirms the stock bootloader bytes, config words, reset and vector
entries, the exact `flashtnc.py` 256GP signature line, and lowercase
canonical Intel HEX.

## 2. Before flashing

- Keep the stock image to hand for restore:
  `https://raw.githubusercontent.com/ninocarrillo/flashtnc/master/N9600A-v3-44.hex`.
- Use a bench radio or a dummy load. v0.2.0 transmits only when the host
  sends a `SEND` request; SW2 does nothing.
- Set SW3 **TDC open** (AC coupling). Set LVL and RG for your radio/audio
  source. SW1 is ignored by v0.2.0 and its nibble is reported in metadata.
- Do not run any other program on the TNC serial port during flashing.
- The custom image targets dsPIC33EP256GP. Do not use it on a 512GP board.
- On the current bench the TNC is `/dev/ttyACM0` on `pi@radio3`. The
  separate `/dev/ttyUSB0` CP2102 is unrelated and must not be touched.

## 3. Flash from stock firmware

The board is normally running stock NinoTNC firmware, which speaks KISS
and only accepts the stock bootloader escape. Use the legacy path:

```sh
python3 tools/ninotnc_flash.py prebuilt/N9600A-native-v0.2.0.hex /dev/ttyACM0 --legacy
```

The stock updater also works unchanged:

```sh
python3 flashtnc/flashtnc.py prebuilt/N9600A-native-v0.2.0.hex /dev/ttyACM0
```

Expected log shape:

- target identified as dsPIC33EP256GP via the bootloader signature line
- bootloader entered and answers `K`
- bootloader version `d` (v3.44 256GP)
- about 2315 hex lines accepted
- `Z` / firmware update successful, the TNC resets and the PKT LED (D4)
  blinks once for about 250 ms.

If the updater reports the wrong target or refuses the bootloader
version, stop; do not force it.

## 4. First native smoke test over USB

```sh
python3 tools/ninotnc_host.py --port /dev/ttyACM0 info
python3 tools/ninotnc_host.py --port /dev/ttyACM0 meta
```

Expected from `info`:

- modem name `N9600A native modem`, firmware version `0.2.0`
- maximum frame 640, maximum datagram 512, clock 57604 Hz
- lease 5000 ms, ACK timeout 400 ms
- capabilities: ExactTransmitted, Cancel, ChannelBusy, Congestion,
  Occupancy, ExpeditedFirstSlot, Closed, Metadata; not Adaptive,
  ReplyWait, PathReport, BurstNotDecoded, SenderAddress, Quality or
  ReceivingBracket.

Expected metadata entries include:

- firmware name `N9600A native modem`, version `0.2.0`
- board `N9600A4r2`, MCU `dsPIC33EP256GP502`, Fcy 66360000 Hz
- mode `1200 AFSK AX.25 (native mule)`, modulation `AFSK Bell 202`,
  framing `AX.25 HDLC`
- bit rate 1200, symbol rate 1200, carrier 0, occupied bandwidth 0
- maximum datagram 512, NinoTNC mode 6
- DIP switch nibble as wired, PTT state 0, uptime ticks increasing.

If there is no reply, check UART PPS/baud, TX/RX orientation and that
the board actually reset into v0.2.0 (PKT LED blink, D6 off).

## 5. Identity, transmit and events

```sh
python3 tools/ninotnc_host.py --port /dev/ttyACM0 send-hello --identity M0LTE
```

The helper sets the identity, sends the canned AX.25 UI frame
`HELLO>CQ: hello world` to `Everyone`, and waits for its `TRANSMITTED`
event. Expect:

- D6 (TX QUEUE) and D1 (TX) light while transmitting,
- PTT line (DB9 pin 3) pulls low for roughly 0.64 s,
- filtered 1200/2200 Hz AFSK audio on TP1 / DB9 pin 1,
- audio airtime about 0.32 s: 16 preamble flags (107 ms) + 29-byte AX.25
  frame with stuffing and flags (about 200 ms) + two tail flags, excluding
  the 300 ms TXDELAY and 20 ms PTT tail,
- a `TRANSMITTED` event with format 6, rate 1200 and nonzero end tick and
  airtime.

Decode the transmission with a second TNC, a sound card running Dire Wolf
or another 1200 baud AFSK AX.25 modem, or a radio. It should decode as:

```
HELLO>CQ: hello world
```

Other queue behaviour to try:

- Send several datagrams quickly to fill the four-slot queue; the fifth
  returns `QueueFull`, and `CONGESTION` reports writable false then true
  as slots free.
- `CANCEL_TAG` or `CANCEL_ADDRESS` before a queued burst keys produces
  `DROPPED(Cancelled)` in queue order.
- `SNAPSHOT` after sending to an address returns one Configured link
  state per non-`Everyone` destination in first-sent order.

## 6. Receive test

```sh
python3 tools/ninotnc_host.py --port /dev/ttyACM0 monitor --seconds 30
```

Feed a 1200 baud AFSK AX.25 signal into the TNC DB9 RX pin (TP3) from
another TNC, a sound card interface or a signal generator. Keep the input
within 0 to 3.3 V at TP3 (the stock U1D stage is biased at 1.65 V; AC
couple into RXA). The TNC should raise DCD (D3) while the carrier is
present, pulse PKT (D4) on a good frame, and print a `RECEIVED` event with
the datagram bytes. A bad FCS pulses CRC (D5) and produces no event.

There is no sound card on the current bench, so a full audio loopback
needs one wired up or a second 1200 baud modem.

## 7. Reflash tests

Native path (v0.2.0 running): the flasher handshakes, sends
`ENTER_BOOTLOADER`, drains the transport ACK, then uses the stock
bootloader protocol.

```sh
python3 tools/ninotnc_flash.py prebuilt/N9600A-native-v0.2.0.hex /dev/ttyACM0
```

Legacy escape (v0.2.0 running, as stock `flashtnc.py` would do):

```sh
python3 tools/ninotnc_flash.py prebuilt/N9600A-native-v0.2.0.hex /dev/ttyACM0 --legacy
```

Both should reach `K`, answer `V` with `d`, accept the image and reset
into v0.2.0 again. Restoring stock with the upstream `flashtnc.py` and
`N9600A-v3-44.hex` should also work, after which stock GETVER (KISS
`0x08`) returns `3.44`.

## 8. If something does not work

| Symptom | Things to check |
|---|---|
| No USB serial device | USB cable, MCP2221A enumeration; board 3.3 V rail (U2, C3) |
| No `HELLO_ACK` | UART PPS/baud, TX/RX orientation (MCP2221A URx pin 5 from RB6, UTx pin 6 to RB5), crystal, board running v0.2.0 not stock v3.44 |
| TX LED/PTT works but no audio | OC1 PWM on RB10, SW3 TDC open, level pot RV1, Bessel filter supplies |
| Audio but no decode by receiver | TX deviation too high/low (RV1/LVL), radio not FM discriminator-friendly at 1200 AFSK, TXDELAY/settling |
| RX never decodes | Signal level at TP3 (roughly 0.1 to 1 V p-p around 1.65 V, not clipping), RG gain switch, ADC input on RA0 |
| Native flasher cannot enter bootloader | Confirm the board is running v0.2.0 and `info` works; `ENTER_BOOTLOADER` needs a live session |
| Legacy flash fails at bootloader entry | Check that the app reached its main loop (PKT blink), then check UART1 PPS and baud |
| Bricked before UART responds | Recover with ICSP on J4 and a PICkit-compatible programmer |

## 8a. Mode 5 and mode 9 single-mode images (v0.3.0)

Build the single-mode QPSK images with:

```sh
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode9 firmware
make XC16_BIN=/opt/microchip/xc16/v2.10/bin MODE=mode5 firmware
```

Flash the resulting `firmware/build/N9600A-mode9-v0.3.0.hex` or
`N9600A-mode5-v0.3.0.hex` (prebuilt copies are in `prebuilt/`) with the
native flasher. `status` should report firmware 0.3.0, framing `IL2P+CRC`,
the mode's bit/symbol rates, carrier and occupied bandwidth, an 18th
metadata item `0x0200 rx_freq_offset`, and mode number 5 or 9.
`send-hello` should raise `TRANSMITTED` with format 5/9, rate 3600/600,
and default airtime_ticks 14881 for mode 5 or 55873 for mode 9 (the
27-byte hello frame with 50 ms preamble and flushed RRC tail). TX timing
is read and set with `ninotnc_host.py config` (`--keyup-ms`,
`--preamble-ms`, `--tail-ms`, each 0..2550 ms); metadata reports the
effective `tx_preamble_bits`, and settings persist until reboot. Changing
the mode 9 preamble from 50 ms to 100 ms changes `tx_preamble_bits` from
32 to 60 and hello airtime ticks to 58561. Key-up and tail show up in
`CHANNEL_BUSY` timing, not in airtime.

The QPSK receiver is integrated and validated on host WAV fixtures (pdn,
stock NinoTNC, QtSoundModem and demo recordings). A hardware RX audio test
needs a sound card or second modem feeding DB9 RX; the current bench has
none, so closed-loop audio and on-air checks remain open.

## 9. Scope reminders

This is a proving-grounds firmware, not a daily driver. Known limits of
v0.2.0:

- fixed 1200 baud AFSK AX.25 plain-profile mule only; no IL2P, modes 5
  or 9 PSK, multi-mode, CSMA/persistence, connected-mode AX.25 (host's
  job) or digipeating;
- TX delay pot RV2 is not sampled; TXDELAY is fixed at 300 ms;
- SW1 is read for metadata only; SW2 is unused; DCD threshold is fixed;
- the queue holds four datagrams and the address table holds eight;
- no sound-card calibration or frequency/quality measurement events yet.
