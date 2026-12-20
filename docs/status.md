# Project status and continuation notes

Updated: 2026-12-20.

## Current state

- v0.2.0 native-host mule (1200 baud AFSK AX.25) is complete, committed,
  flashed and exercised on the physical N9600A4r2.
- v0.3.0 single-mode NinoTNC mode 5 (3600 bit/s QPSK, 1800 baud, 1650 Hz,
  IL2P+CRC) and mode 9 (600 bit/s QPSK, 300 baud, 1500 Hz, IL2P+CRC,
  500 Hz chunk) images are implemented with fixed-point QPSK TX and RX,
  IL2P+CRC framing, the same native host protocol, mode metadata and
  `0x0200 rx_freq_offset`. Both images have been flashed on the board and
  their native protocol, metadata and transmit timing verified.
- Tests: `make test` passes: 1047 AFSK/modem checks, C wire tests, 5336
  IL2P+CRC checks, 138623 QPSK TX checks, 614 QPSK RX checks, image
  contract checks and 33 Python host/flasher tests. `make qpsk-rx-oracle`
  passes the pdn, stock NinoTNC, QtSoundModem and demo fixtures (off-air
  fixture XFAIL as documented).
- Build commands: `make XC16_BIN=/opt/microchip/xc16/v2.10/bin firmware`
  (mule v0.2.0), `MODE=mode5 firmware`, `MODE=mode9 firmware` (v0.3.0).
- Prebuilt images: `prebuilt/N9600A-native-v0.2.0.hex` (SHA-256
  `b506e688...7a`), `prebuilt/N9600A-mode5-v0.3.0.hex`
  (`945ca5ee...5e`), `prebuilt/N9600A-mode9-v0.3.0.hex`
  (`f07869ea...3e`), each byte-identical to its `make` output and carrying
  the stock bootloader and config.
- ADRs 0001 to 0005 are recorded in `docs/adr/`. ADR 0001, 0002 and 0003
  are accepted; 0004 and 0005 are proposed.

## Documentation

- `docs/host-wire-format.md`: native wire protocol and v0.3.0 mode image
  metadata/behaviour.
- `docs/design.md`: firmware design for mule and mode 5/9 images.
- `docs/research/mode-5-9-psk-waveform.md`: waveform, IL2P+CRC and DSP
  research from pdn-soundmodem and local sources.
- `docs/mode-5-9-validation.md`: QPSK TX/RX host validation, pdn decode
  results, OBW measurements, RX fixture table and sweeps.
- `docs/bench-log.md`: hardware bring-up record, bugs found and all
  flashing/protocol/transmit results.
- `docs/bootloader.md`, `docs/bringup.md`: bootloader contract and bench
  checklist.

## Hardware bench

- Attached NinoTNC on `pi@radio3` at `/dev/ttyACM0` (MCP2221A) is left
  running the final mode 9 v0.3.0 image. `/dev/ttyUSB0` is an unrelated
  CP2102; do not touch it.
- Verified on hardware: legacy flash from stock v3.44, native
  `ENTER_BOOTLOADER` reflash (with automatic V-probe fallback when the
  bootloader ready K is missed), legacy `C0 0D 37 C0` recovery reflash,
  mule protocol suite, identity/snapshot/key-only/Everyone/TooLarge/
  queue/congestion/cancel/close invariants, and mode 5/9 metadata plus
  `TRANSMITTED` timing (mode 9 hello 70081 ticks, 512-byte frame 467137
  ticks; mode 5 hello 26081 ticks).
- Not verified on hardware: ADC RX audio path, over-the-air AFSK or QPSK
  decode, stock NinoTNC interoperability, PTT/audio spectrum, and a full
  stock restore flash. A stock v3.44 restore hex is cached at
  `/tmp/ninotnc-bench/stock-v3.44.hex` on radio3 and
  `/tmp/opencode/N9600A-v3-44.hex` locally. A sound card or second modem
  is needed for closed-loop audio tests.

## Known limitations

- QPSK RX is single-branch, single timing phase, no equaliser and no
  soft-erasure RS retry. The off-air TARPN beacon fixture needs 10-byte
  correction (limit 8) and is XFAIL; pdn's 9-branch/7-phase receiver gets
  6 corrections.
- Mode 9 receiver offset tracking is tested to +/-35 Hz (stock tolerance
  is about +/-13 Hz); mode 5 to +/-100 Hz. Sample clock error +/-1000 ppm
  passes both.
- The board runs at 57.604 kHz while the QPSK engines use nominal 57.6
  kHz increments: +72 ppm, well inside tested tolerance.
- QPSK TX output amplitude is fixed per mode (worst-case peak 0.8 FS);
  8-bit PWM quantisation and the stock Bessel filter have not been
  measured on hardware. Mode 9 host 99% OBW is 351.6 Hz against the 500 Hz
  chunk limit.
- `rx_freq_offset` metadata reflects the last tracker/seed value and can
  be nonzero on idle noise before any burst.
- Occupancy `unreadable` counts the receiver's in-band energy detector
  (small idle-noise figure of about 1% on the bench); `CHANNEL_BUSY` and
  the DCD LED use DCD only so idle noise does not flood the host with
  busy edges.

## Next steps

1. Connect a sound card or second modem to the bench NinoTNC: capture
   mode 5/9 firmware TX audio for pdn decode and OBW/level/PTT checks, and
   feed pdn/QtSoundModem stock and custom audio into DB9 RX to validate
   the firmware RX path end to end. Test interoperability with stock
   NinoTNC v3.44 in both directions and record evidence in
   `docs/mode-5-9-validation.md` and `docs/bench-log.md`.
2. Measure QPSK RX CPU load/ISR interaction and verify worst-case 512-byte
   frames, continuous RX and TX/RX coexistence on the dsPIC. Optimise if
   needed (e.g. RX ring budget, filter tables, main-loop scheduling).
3. Optionally improve weak-signal/off-air RX (timing diversity, short
   equaliser, soft-erasure RS, small frequency bank) if bench results
   justify the RAM/CPU cost.
4. Consider exposing RX quality in metadata (`0x0201`, 0.01 dB units) if a
   suitable dB measure is derived from decision coherence; keep the
   capability mask unchanged unless a capability is genuinely added.
5. Keep prebuilt images, tests, and these docs updated as changes land.
