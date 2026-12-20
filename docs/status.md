# Project status and continuation notes

Updated: 2026-12-20.

## Current state

- v0.2.0 native-host firmware is implemented, reviewed, flashed and
  exercised on the physical N9600A4r2. It replaces KISS on UART1 with the
  wire protocol in `docs/host-wire-format.md` and keeps the 1200 baud AFSK
  AX.25 modem as the plain-profile protocol mule.
- Tests: `make test` passes: 1047 AFSK/modem checks, C wire tests, 5336
  IL2P+CRC checks, image contract checks and 32 Python host/flasher tests.
- Host tools: `tools/ninotnc_host.py` (standard-library library and CLI,
  termios serial fallback when pyserial is absent),
  `tools/ninotnc_flash.py` (native and `--legacy` bootloader entry),
  `tools/bench_exercise.py` (live protocol exercise) and
  `tests/test_ninotnc_host.py`.
- Build command: `make XC16_BIN=/opt/microchip/xc16/v2.10/bin firmware`.
- Artifacts: `firmware/build/N9600A-native-v0.2.0.hex` and byte-identical
  `prebuilt/N9600A-native-v0.2.0.hex`: 2315 lines, 22632 bytes of
  application code (hex addresses `0x0..0x59e3`), stock bootloader and
  config overlaid. SHA-256
  `bf6fe6af17907ffb6a7e42d45d7ea4bbfdbaa971b8d09501cd5b28cdfdb664f5`.
- ADRs 0001 to 0005 are recorded in `docs/adr/`. ADR 0001, 0002 and 0003
  are accepted; 0004 and 0005 are proposed.

## Research and reusable cores

- `docs/research/mode-5-9-psk-waveform.md` is complete: exact mode 5/9
  QPSK and IL2P+CRC framing details, local oracle vectors, dsPIC budgets
  and a staged implementation plan.
- Portable IL2P+CRC core (`firmware/src/modem/il2p.c/.h`) is implemented
  with 5336 host checks passing: Type 0 TX with RESERVED bit set, Type 0
  and Type 1 RX, Reed-Solomon, scrambler, Hamming CRC trailer, sync hunt
  with 1-bit tolerance and complement, streaming deframer. Not yet wired
  into firmware images.
- Fixed-point QPSK TX/RX and mode 5/9 single-mode images are next.

## Hardware bench

- The attached NinoTNC on `pi@radio3` at `/dev/ttyACM0` (MCP2221A) is
  running the final v0.2.0 image. Full evidence and commands are in
  `docs/bench-log.md`.
- Verified on hardware: legacy flash from stock v3.44, native
  `ENTER_BOOTLOADER` reflash, legacy `C0 0D 37 C0` recovery reflash,
  handshake/capabilities/metadata, identity rules, send-hello transmit
  event with exact 18048-tick airtime, link state/snapshot, key-only and
  Everyone addresses, TooLarge, 512-byte datagram, 4-slot queue and
  QueueFull, congestion false, cancel by tag and address, close ordering
  and one-outcome-per-accepted-datagram.
- `/dev/ttyUSB0` on `pi@radio3` is an unrelated CP2102; do not touch it.
- No sound card and no radio are attached. The RX audio path, over-the-air
  AFSK decode and stock restore flash are still untested on hardware.
  Stock restore image is cached at `/tmp/ninotnc-bench/stock-v3.44.hex`
  on radio3 and `/tmp/opencode/N9600A-v3-44.hex` locally.
- Keep the stock bootloader intact. A board running stock firmware must
  enter it through the legacy `C0 0D 37 C0` path (`--legacy` or stock
  `flashtnc.py`); v0.2.0 boards can use the native `ENTER_BOOTLOADER`.

## Bugs found during bring-up (all fixed in the current image)

- UART TX ring stalled on hardware because the TX ISR was never primed
  after `U1TXIF` had been cleared; it now writes the first byte to
  `U1TXREG` when enabling the interrupt from idle.
- `handle_send` copied datagrams with an 8-bit loop index, hanging the
  main loop (and resetting via watchdog) for datagrams of 256 bytes or
  more; the index is now 16-bit and 512-byte datagrams pass.
- Protocol review fixes in `app.c` and `hdlc.c`: repeated delimiter
  tolerance and parser reset, Everyone cancel sentinel, event-ring
  outcome reservation and reliable request deferral, HDLC shared-flag
  buffer rebind, transmitted event at audio end with exact airtime,
  FCS-valid frames from 3 bytes, full ACK drain before bootloader handoff,
  RX slot clearing on new session, no ACK for requests while closing,
  32-bit queue order, 16-bit demod energy snapshot, occupancy clamps and
  suppression of busy/occupancy events while closing.

## Next steps

1. Implement fixed-point QPSK TX modulator as a shared portable engine
   for mode 9 (300 baud, 1500 Hz, roll-off 0.35, 500 Hz chunk) and mode 5
   (1800 baud, 1650 Hz, roll-off 0.25): preamble bits, sync word, Type 0
   IL2P+CRC bits, RRC shaping, carrier synthesis, tail flush. Build a host
   WAV generator and compare against `pdn-soundmodem` decoder/fixtures and
   99% OBW measurements (mode 9 <= 500 Hz, aim near 352-398 Hz).
2. Implement fixed-point QPSK RX: mode 5 first for DSP bring-up (on-frequency
   FM audio), then mode 9 with differential detection and frequency-offset
   tracker (target at least +/-30 Hz). Validate on the pdn, stock NinoTNC
   and QtSoundModem WAV fixtures listed in the research note.
3. Wire IL2P+CRC and the PSK engines into single-mode firmware images,
   with compile-time mode selection, mode-specific metadata (formats, rates,
   500 Hz occupied bandwidth limit, real frequency/quality if measured),
   and host events at audio-end timing.
4. Host test tooling for the PSK modes (WAV encode/decode loop, OBW meter,
   mode 9 chunk check) and closed-loop bench with stock NinoTNC once a
   sound card is connected.
5. Update docs and ADR statuses as mode 5/9 implementation lands; keep
   this status file current for continuation.
