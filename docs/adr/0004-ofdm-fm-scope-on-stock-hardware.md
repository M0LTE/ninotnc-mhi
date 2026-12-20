# ADR 0004: OFDM-FM scope on stock hardware

- Date: 2026-12-20
- Status: Proposed (deferred; separate from host interface and modes 5/9)

## Context

The full `M0LTE.OfdmFm` station is much larger than a fixed-mode PSK TNC:
48 kHz audio, 2048-point FFT, 333 carriers, 64-sample cyclic prefix,
2112 samples per symbol, 256 formats from 0.25 to about 70 kbit/s, LDPC,
interleaving, burst lengths up to 252 symbols (11.1 s), a tracked
multi-pass receiver, a 16.4 s receive ring (786,432 floats, about 3.1 MB in
C#), per-neighbour carrier quality and adaptive drive/sounding, and
multi-worker decode contexts.

The stock NinoTNC CPU is a dsPIC33EP256GP502: 66.36 MIPS, 32 KB RAM, no
FPU, with the application linker region below the stock bootloader
(PC 0x000200..0x293ff, about 168K instruction slots). The
board has an 8.16 kHz 4th-order Bessel TX filter, a 12-bit ADC and no RX
anti-alias filter.

## Assessment

- A full adaptive OFDM-FM peer is **out of scope on the stock 256GP**. The
  blockers are RAM, state, multi-pass receiver cost and analog bandwidth,
  not the host contract.
- A reduced compatible subset is not categorically impossible: header and
  report/identification detection, the most robust low-band formats, short
  bursts, a streaming fixed-point 2048-point FFT, small neighbour tables
  and no whole-burst ring or multi-pass tracking. It would be a separate
  research spike with explicit stop/go criteria.
- The 512GP502 adds memory and is a better stock-socket host for such a
  subset, but the same CPU class and analog chain apply.
- Full OFDM-FM ambitions belong on an adapter MCU with external RAM (for
  example STM32H7 or i.MX RT1062 class) and would still need analog work
  for the top bands and high-order QAM.

## Decision

- Do not couple mode 5/9 or the host interface work to OFDM-FM.
- Defer any OFDM-FM work until the native host layer and at least one PSK
  target mode are working.
- If revisited, define a fixed compatible subset and measure real
  performance before promising generalized OFDM support.

## Consequences

- Host interface capabilities must stay honest for fixed-mode images:
  `Adaptive = false`, no path reports or failed-burst hints unless a real
  adaptive engine exists.
- No OFDM code or OFDM-sized buffers are added to the stock firmware now.
- A staged reduced-subset plan and host mode boundary are recorded in
  ADR 0006 and `docs/ofdm-fm-subset-plan.md`.
- When OFDM-FM is revisited, `tx_keyup_ms` and `tx_tail_ms` remain common
  radio settings, while each OFDM-FM format owns its acquisition preamble
  and sync structure; see `docs/design.md`.
