# Project status and continuation notes

Updated: 2026-12-20.

## Current state

- v0.2.0 native-host firmware is implemented and builds with XC16 v2.10.
  Commit `f09abc7` replaces KISS on UART1 with the wire protocol in
  `docs/host-wire-format.md` and keeps the 1200 baud AFSK AX.25 modem as
  the plain-profile protocol mule.
- Tests: `make host-test` passes (1045 modem checks plus wire codec tests).
  `make image-test` still needs its prebuilt hex and filename references
  updated from v0.1.0 to v0.2.0.
- Build command: `make XC16_BIN=/opt/microchip/xc16/v2.10/bin firmware`.
- Artifacts: `firmware/build/N9600A-native-v0.2.0.hex` (about 21500 bytes
  of application code, stock bootloader + config overlaid).
- ADRs 0001 to 0005 are recorded in `docs/adr/`. ADR 0001 and 0003 are
  accepted; 0002, 0004 and 0005 are proposed.

## In progress

- `tools/ninotnc_host.py`, `tools/ninotnc_flash.py` and
  `tests/test_ninotnc_host.py` are being written by a subagent per
  `docs/host-wire-format.md`. Review and run their tests when complete.
- `docs/research/mode-5-9-psk-waveform.md` is being written by another
  subagent from `pdn-soundmodem` sources and local fixtures. It will feed
  the IL2P+CRC and PSK implementation stages.
- Docs `README.md`, `docs/bootloader.md` and `docs/bringup.md` still
  describe v0.1.0 KISS behaviour and need updating for the native host
  layer.

## Hardware bench

- Attached NinoTNC on `pi@radio3` at `/dev/ttyACM0` (MCP2221A) was last
  seen running stock firmware 3.44, board revision 04 (256GP). Flashing is
  permitted by the owner.
- `/dev/ttyUSB0` on `pi@radio3` is an unrelated CP2102; do not touch it.
- No sound card and no radio are attached. Native bring-up can check the
  serial protocol, firmware events, PTT/LEDs by inspection and reflashing
  via both the native and stock paths. A 1200 baud audio loopback needs a
  sound card or second modem.
- Keep the stock bootloader intact. First flash from stock firmware must
  enter the bootloader through the stock KISS `C0 0D 37 C0` path (stock
  `flashtnc.py` or `tools/ninotnc_flash.py --legacy`). Later flashes can
  use the native `ENTER_BOOTLOADER` request.

## Next steps

1. Finish and review host library, flasher and Python tests; run them.
2. Update prebuilt hex, image tests, README, bootloader and bring-up docs
   for v0.2.0; commit and push.
3. Flash the attached board on `pi@radio3`; verify native handshake,
   metadata, identity, send/transmit events, cancel, snapshot, close,
   native bootloader entry and legacy stock flashtnc recovery.
4. Implement portable IL2P+CRC core and host tests against
   `pdn-soundmodem` vectors.
5. Implement mode 9 (300 baud QPSK, 1500 Hz, 500 Hz chunk) and mode 5
   (1800 baud QPSK, 1650 Hz) TX/RX in fixed point, validating first
   against `pdn-soundmodem` WAV/decoder and then stock NinoTNC.
