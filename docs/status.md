# Project status and continuation notes

Updated: 2026-12-20.

## Current state

- v0.2.0 native-host firmware is implemented and builds with XC16 v2.10.
  Commit `f09abc7` replaces KISS on UART1 with the wire protocol in
  `docs/host-wire-format.md` and keeps the 1200 baud AFSK AX.25 modem as
  the plain-profile protocol mule.
- Tests: `make test` passes: 1045 modem checks, wire codec tests, image
  contract checks and 32 Python host/flasher tests.
- Host tools: `tools/ninotnc_host.py` (standard-library library and CLI,
  with a termios serial fallback when pyserial is absent),
  `tools/ninotnc_flash.py` (native and `--legacy` bootloader entry), and
  `tests/test_ninotnc_host.py`.
- Build command: `make XC16_BIN=/opt/microchip/xc16/v2.10/bin firmware`.
- Artifacts: `firmware/build/N9600A-native-v0.2.0.hex` (21624 bytes of
  application code, stock bootloader + config overlaid).
- ADRs 0001 to 0005 are recorded in `docs/adr/`. ADR 0001 and 0003 are
  accepted; 0002, 0004 and 0005 are proposed.

- `docs/research/mode-5-9-psk-waveform.md` is complete: exact mode 5/9
  QPSK and IL2P+CRC framing details, local oracle vectors, dsPIC budgets
  and a staged implementation plan.
- Portable IL2P+CRC core (`firmware/src/modem/il2p.c/.h`) is implemented
  with 5336 host checks passing: Type 0 TX with RESERVED bit set, Type 0
  and Type 1 RX, Reed-Solomon, scrambler, Hamming CRC trailer, sync hunt
  with 1-bit tolerance and complement, streaming deframer. Not yet wired
  into firmware images.
- A read-only firmware protocol review is still running.
- README, bootloader, bring-up, design and wire-format docs are updated
  for v0.2.0.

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

1. Apply any fixes from the firmware review; commit host tools and
   research note.
2. Flash the attached board on `pi@radio3`; verify native handshake,
   metadata, identity, send/transmit events, cancel, snapshot, close,
   native bootloader entry and legacy stock flashtnc recovery.
3. Wire IL2P+CRC into the firmware send/receive path for IL2P modes
   (replacing AX.25 FCS/HDLC for those images) and add cross-checks
   against pdn-soundmodem bit output.
4. Implement fixed-point QPSK TX and host WAV oracle checks for mode 9
   (300 baud, 1500 Hz, roll-off 0.35, 500 Hz chunk) and mode 5 (1800
   baud, 1650 Hz, roll-off 0.25) with Type 0 IL2P+CRC.
5. Implement fixed-point QPSK RX (mode 5 first for DSP bring-up, then
   mode 9 with frequency-offset tracker), validate against pdn and stock
   NinoTNC WAV fixtures, then port into single-mode firmware images.
