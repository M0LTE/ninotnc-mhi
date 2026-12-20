# Project status and continuation notes

Updated: 2026-12-20.

## Current state

- v0.2.0 native-host firmware is implemented, reviewed, flashed and
  exercised on the physical N9600A4r2. It replaces KISS on UART1 with the
  wire protocol in `docs/host-wire-format.md` and keeps the 1200 baud AFSK
  AX.25 modem as the plain-profile protocol mule.
- Tests: `make test` passes: 1047 AFSK/modem checks, C wire tests, 5336
  IL2P+CRC checks, 138623 QPSK TX checks, image contract checks and 33
  Python host/flasher tests.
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
- Fixed-point QPSK TX modulator (`firmware/src/modem/qpsk_tx.c/.h`,
  57600 Hz, RRC +/-16 symbols, mode 9 351.6 Hz 99% OBW, mode 5 1.87 kHz)
  is implemented and decoded by pdn-soundmodem for both modes; see
  `docs/mode-5-9-validation.md`.
- Fixed-point QPSK TX is wired into compile-time single-mode v0.3.0
  images (`make MODE=mode5 firmware`, `make MODE=mode9 firmware`):
  IL2P+CRC encode, preamble/sync packing, GPSK TX sample generation in the
  Timer3 ISR, mode metadata and host events. Both mode 5 and mode 9 images
  have been flashed on the N9600A4r2 and their native protocol and
  TRANSMITTED timing verified. RX in these images is still a placeholder
  until the QPSK receiver is integrated.
- Fixed-point QPSK RX is the active implementation task; oracle fixtures
  are pdn, stock NinoTNC, QtSoundModem and off-air WAVs listed in the
  research note.

## Hardware bench

- The attached NinoTNC on `pi@radio3` at `/dev/ttyACM0` (MCP2221A) was
  exercised with v0.2.0 and with the v0.3.0 mode 5 and mode 9 TX images.
  Full evidence and commands are in `docs/bench-log.md`.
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

1. Finish and integrate fixed-point QPSK RX: mode 5 first for DSP
   bring-up (on-frequency FM audio), then mode 9 with differential
   detection and frequency-offset tracker (target at least +/-30 Hz).
   Validate on the pdn, stock NinoTNC and QtSoundModem WAV fixtures listed
   in the research note, then wire into the IL2P deframer and the mode 5/9
   firmware images (ADC ISR sample path, DCD/occupancy, RECEIVED events,
   rx frequency/quality metadata if available).
2. Re-verify native protocol, events and host tools on the final mode 5
   and mode 9 images once RX is wired in; restore or leave a complete
   image on radio3 and optionally commit prebuilt mode 5/9 hex files.
3. Host test tooling for the PSK modes (WAV encode/decode loop, OBW meter,
   mode 9 chunk check) and closed-loop bench with stock NinoTNC once a
   sound card is connected.
4. Update docs and ADR statuses as mode 5/9 implementation lands; keep
   this status file current for continuation.
