# ADR 0005: Validation oracle and closed-loop bench

- Date: 2026-12-20
- Status: Accepted (pdn oracle used for host TX/RX validation; stock
  NinoTNC and sound-card loop still pending on the bench).

## Context

`pdn-soundmodem` already implements the NinoTNC-lineage PSK modes as
software modems: its `qpsk600` is NinoTNC mode 9 (300 baud, 1500 Hz centre,
QPSK, IL2P+CRC) and `qpsk3600` is mode 5 (1800 baud, 1650 Hz centre, QPSK,
IL2P+CRC). Its `qpsk600` has been in on-air use for months and is widely
proven. It can render and decode frames through a sound-card or file
interface and has regression fixtures and tests. It is much easier to
automate and instrument than a physical NinoTNC.

The spare NinoTNC plus sound card can provide a closed loop with controlled
audio, frequency offset, noise, band limiting and recordings. There is no
radio on that bench, so RF effects (SSB ALC/compression/splatter, FM
deviation, spurs, VOX/PTT timing, NVIS fading) cannot be signed off there.

## Decision

- Use `pdn-soundmodem` as the **primary waveform and framing oracle**:
  generate its `qpsk600`/`qpsk3600` signals for receiver tests, decode our
  transmissions with it, and use its IL2P+CRC implementation for known
  answer tests.
- Use a stock NinoTNC as the **interoperability confirmation**, not as the
  only test fixture. Keep the sound-card loop for repeatable frequency
  offset, drift, noise and level sweeps.
- Do not rely on the bench loop for RF cleanliness or regulatory
  compliance; plan a radio and spectrum measurement for mode 9 and mode 5
  before on-air use.
- Bench access, firmware variant, flashing/restore rules and recovery
  options were agreed; the 256GP board on `pi@radio3` was identified and
  used for bring-up.

## Open items

- The bench board is a 256GP (stock 3.44, board revision 04); 512GP
  images are not targeted.
- Host validation uses `pdn-soundmodem`, stock NinoTNC, QtSoundModem and
  demo WAV fixtures. The wired stock NinoTNC interoperability check and
  sound-card closed loop still need a sound card or radio connection on
  the bench.

## Consequences

- Test vectors and reports can be generated deterministically and cheaply
  in CI on the host.
- NinoTNC bench sessions are reserved for interoperability, bootloader and
  analog/host checks, reducing risk to the spare board.
