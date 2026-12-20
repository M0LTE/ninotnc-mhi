# Bench bring-up and tests

This is the first-flash checklist for an N9600A4r2 (dsPIC33EP256GP502
in a 28-pin SPDIP, stock bootloader v3.06 or later, ideally v3.44).
The image has been compiled, validated as a bootloader-compatible Intel HEX
and exercised through the host modem simulation. It has **not** been flashed
to physical hardware in the environment where the repository was prepared,
so treat the first run as a bench bring-up.

## 1. Build and check locally

```sh
make            # needs XC16 v2.10 on PATH, or XC16_BIN=/opt/microchip/xc16/v2.10/bin
make test       # host modem simulation + image verification
```

Outputs:

- `firmware/build/N9600A-hello-v0.1.0.hex` (flashable, about 1592 lines)
- `firmware/build/app.elf`, `app.hex`, `app.map` (application only, for
  inspection)

The host test prints AFSK loopback results and runs about 1000 checks.
The image test confirms the stock bootloader bytes, config words, reset
and vector entries, the exact `flashtnc.py` 256GP signature line, and
lowercase canonical Intel HEX.

## 2. Before flashing

- Keep the stock image to hand for restore:
  `https://raw.githubusercontent.com/ninocarrillo/flashtnc/master/N9600A-v3-44.hex`.
- Use a bench radio or a dummy load. The custom firmware starts transmitting
  only when the host sends a KISS data frame or SW2 is pressed.
- Set SW3 **TDC open** (AC coupling). Set LVL and RG for your radio/audio
  source. SW1 position is ignored; `0110` is a sensible label-compatible
  setting. SW2 is the TEST TX button.
- Do not run any other program on the TNC serial port during flashing.
- The custom image targets dsPIC33EP256GP. Do not use it on a 512GP board.

## 3. Flash

Use the stock updater as-is; no patched host tool is needed:

```sh
python3 flashtnc.py firmware/build/N9600A-hello-v0.1.0.hex /dev/ttyACM0
```

Expected log shape:

- `Hex file target: dsPIC33EP256GP` (found via the 256GP signature line)
- `TNC successfully entered bootloader mode.`
- `TNC bootlader version:  d` (v3.44 256GP bootloader)
- ~1592 accepted lines; this is a small image, so the flash takes seconds
  rather than the 2 to 4 minutes of the full stock image
- `Firmware update successful.`
- The TNC resets and the PKT LED (D4) blinks once for about 250 ms.

If the updater reports the wrong target or refuses the bootloader version,
stop; do not force it.

## 4. First smoke test over USB

With a terminal or the bundled helper (needs `pyserial`):

```sh
python3 tools/kiss_demo.py --port /dev/ttyACM0 --getall
```

Expected GETALL reply (KISS type `0xE0`):

```
=FirmwareVr:0.1.0=Name:N9600A-hello-modem=Mode:1200AFSK-AX25=Switches:6=TxPkts:0=RxPkts:0=CrcErr:0=TxDrop:0=KissDrop:0=UartDrop:0=UptimeMs:...
```

Then press **SW2 TEST TX** on the board. Expect:

- D6 (TX QUEUE) and D1 (TX) light while transmitting,
- PTT line (DB9 pin 3) pulls low,
- filtered 1200/2200 Hz AFSK audio on TP1 / DB9 pin 1,
- total on-air time about 0.42 s: 300 ms TXDELAY + 16 preamble flags
  (107 ms) + 29-byte AX.25 frame (about 216 ms with stuffing/flags) + 20 ms tail,
- `TxPkts` in GETALL increments.

Decode the transmission with a second TNC, a sound card running Dire Wolf
or another 1200 baud AFSK AX.25 modem, or a radio. It should decode as:

```
HELLO>CQ: hello world
```

## 5. Host-to-air and air-to-host

Send the same frame from the host instead of the button:

```sh
python3 tools/kiss_demo.py --port /dev/ttyACM0 --send-hello
```

Receive test:

1. Decode a 1200 baud AFSK AX.25 signal into the TNC DB9 RX pin (TP3)
   from another TNC, a sound card interface or a signal generator. Keep
   the input within 0 to 3.3 V at TP3 (the stock U1D stage is biased at
   1.65 V; AC couple into RXA).
2. Run:
   ```sh
   python3 tools/kiss_demo.py --port /dev/ttyACM0 --monitor 30
   ```
3. Send a UI frame from the other station, e.g. `HELLO>CQ: hello world`.
   The TNC should raise DCD (D3) while the carrier is present, pulse PKT
   (D4) on a good frame and print the decoded AX.25 frame. A bad FCS pulses
   CRC (D5), increments `CrcErr`, and sends nothing to the host.

## 6. Reflash test (bootloader handoff)

The important compatibility test is that the custom firmware can be
reflashed by the stock tool. Run the same `flashtnc.py` command again
with either the custom hex or the stock hex. The host first sends
`C0 0D 37 C0`; the custom firmware should jump to the stock bootloader,
which answers `K` and accepts the image. Restoring stock:

```sh
python3 flashtnc.py N9600A-v3-44.hex /dev/ttyACM0
```

After a successful restore, the stock `GETVER` (KISS command `0x08`)
should return `3.44`, and the next stock flash must still work.

## 7. If something does not work

| Symptom | Things to check |
|---|---|
| No USB serial device | USB cable, MCP2221A enumeration; board 3.3 V rail (U2, C3) |
| No GETALL reply | UART PPS/baud, TX/RX orientation (MCP2221A URx pin 5 from RB6, UTx pin 6 to RB5), crystal |
| TX LED/PTT works but no audio | OC1 PWM on RB10, SW3 TDC open, level pot RV1, Bessel filter supplies |
| Audio but no decode by receiver | TX deviation too high/low (RV1/LVL), radio not FM discriminator-friendly at 1200 AFSK, TXDELAY/settling |
| RX never decodes | Signal level at TP3 (should be roughly 0.1 to 1 V p-p around 1.65 V, not clipping), RG gain switch, ADC input on RA0 |
| Flash fails at bootloader entry | Check that the app reached its main loop (PKT blink), then check UART1 PPS and baud |
| Bricked before UART responds | Recover with ICSP on J4 and a PICkit-compatible programmer |

## 8. Scope reminders

This is a proving-grounds firmware, not a daily driver. Known limits:

- fixed 1200 baud AFSK AX.25 only; no IL2P, GFSK, C4FSK, BPSK, QPSK;
- no CSMA/persistence, no connected-mode AX.25 (host's job), no digipeating;
- TX delay pot RV2 is not sampled; use KISS TXDELAY or the 300 ms default;
- SW1 is read for status only; DCD threshold is fixed;
- the first version has no host-selectable deviations or calibration commands.
