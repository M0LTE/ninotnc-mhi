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
  contract checks and 34 Python host/flasher tests. `make qpsk-rx-oracle`
  passes the pdn, stock NinoTNC, QtSoundModem and demo fixtures (off-air
  fixture XFAIL as documented).
- Build commands: `make XC16_BIN=/opt/microchip/xc16/v2.10/bin firmware`
  (mule v0.2.0), `MODE=mode5 firmware`, `MODE=mode9 firmware` (v0.3.0).
- Prebuilt images: `prebuilt/N9600A-native-v0.2.0.hex` (SHA-256
  `0aca41d1...73`), `prebuilt/N9600A-mode5-v0.3.0.hex`
  (`e68feae6...ac`), `prebuilt/N9600A-mode9-v0.3.0.hex`
  (`5f5eae71...da`), each byte-identical to its `make` output and carrying
  the stock bootloader and config.
- TX timing configuration: `SET_CONFIG` (0x2c) sets `tx_keyup_ms`,
  `tx_preamble_ms` (PSK images only) and `tx_tail_ms`, each 0..2550 ms,
  persisted across sessions until reboot. Defaults: mule key-up 300 ms,
  tail 20 ms; mode 5/9 key-up 0 ms, preamble 50 ms (effective 180 bits
  mode 5, 32 bits mode 9 minimum), tail 20 ms. Metadata 0x0300..0x0303
  exposes the settings and effective preamble bits. `SEND` has no timing
  fields; host timers stay driven by `TRANSMITTED` and channel events.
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
  running the final mode 9 v0.3.0 image with default TX timing (0 ms
  key-up, 50 ms preamble, 20 ms tail). `/dev/ttyUSB0` is an unrelated
  CP2102; do not touch it.
- Verified on hardware: legacy flash from stock v3.44, native
  `ENTER_BOOTLOADER` reflash (with automatic V-probe fallback when the
  bootloader ready K is missed), legacy `C0 0D 37 C0` recovery reflash,
  mule protocol suite, identity/snapshot/key-only/Everyone/TooLarge/
  queue/congestion/cancel/close invariants, mode 5/9 metadata and
  `TRANSMITTED` timing, and TX timing configuration. With the 50 ms
  default preamble mode 9 hello is 55873 ticks (was 70081 at 300 ms) and
  mode 9 512-byte frames are 467137 ticks at 300 ms preamble; setting
  100 ms preamble gave 60 bits and 58561 ticks. Key-up 100 ms added about
  98 ms before `TRANSMITTED`; tail 250 ms delayed `CHANNEL_BUSY(false)` to
  about 245 ms after `TRANSMITTED` (versus about 95 ms at 20 ms tail).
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

## OFDM-FM mapping note

`tx_keyup_ms` and `tx_tail_ms` are radio/audio-chain settings common to
all modes. The NinoTNC PSK `tx_preamble_ms` does not map directly to
OFDM-FM: adaptive OFDM-FM bursts carry their own format-dependent
openings, header and sync structure, so that acquisition preamble should
stay format-owned and be reported as an actual burst duration through
metadata or link state. If extra guard time is needed for a radio, use the
common key-up/tail settings or a future separate minimum-lead extension,
not a host-selected fixed millisecond preamble substituted for the
format's own header.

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
