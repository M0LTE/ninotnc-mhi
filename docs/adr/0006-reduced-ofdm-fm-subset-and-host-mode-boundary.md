# ADR 0006: Reduced OFDM-FM subset and host mode boundary

- Date: 2026-12-20
- Status: Proposed (research spike in progress; the experimental
  single-mode v0.6.0 OFDM image implements the M0LTE.OfdmFm bounded
  formats 192-198 codec, first-contact format 192, a mode-layer adaptive
  format-selection slice (training-SNR recommendation, report/prelude
  exchange, query retry/backoff, internal failure reports) and bounded
  station-number/id negotiation with identification/Clash items,
  announcements, LinkState refresh, LED scheme and RV2 format ceiling;
  host-side TX/RX cross-decode against the reference implementation and
  audio loopback are verified, while per-carrier path reports, MHI
  adaptive host events and two-way over-air operation remain open, so
  the host interface remains non-adaptive and separate from the delivered
  mule and C4FSK/PSK images)

## Context

The full `M0LTE.OfdmFm` station is much larger than a fixed-mode PSK TNC:
48 kHz audio, 2048-point FFT, 333 carriers up to 8 kHz, 64-sample cyclic
prefix, 2112 samples per symbol, 256 formats from 0.25 to about 70 kbit/s
up to 1024-QAM/LDPC, interleaving, long bursts up to 252 symbols (11.1 s),
a tracked multi-pass receiver, a 16.4 s receive ring (786,432 floats,
about 3.1 MB in C#), per-neighbour carrier quality and adaptive
drive/sounding, and multi-worker decode contexts.

The stock NinoTNC CPU is a dsPIC33EP256GP502: 66.36 MIPS, 32 KB RAM, no
FPU, with the application linker region below the stock bootloader
(PC 0x000200..0x293ff, about 168K instruction slots). The board has an
8.16 kHz 4th-order Bessel TX filter, an 8-bit PWM output, a 12-bit ADC
and no analog RX anti-alias filter.

A full adaptive OFDM-FM peer is **out of scope on the stock 256GP**. The
blockers are RAM, state, multi-pass receiver cost and analog bandwidth,
not the host contract. A reduced compatible subset is not categorically
impossible: header and report/identification detection, the most robust
low-band formats, short bursts, a streaming fixed-point 2048-point FFT,
small neighbour tables and no whole-burst ring or multi-pass tracking.
The 512GP502 adds memory and is a better stock-socket host for such a
subset, but the same CPU class and analog chain apply. Full OFDM-FM
ambitions belong on an adapter MCU with external RAM (for example
STM32H7 or i.MX RT1062 class) and would still need analog work for the
top bands and high-order QAM.

The host protocol is a standard-track draft and the current v0.4.0
profiles are deliberately stock-compatible NinoTNC modes whose
over-the-air payloads are AX.25-shaped (AX.25 HDLC for the mule,
IL2P+CRC carrying a whole AX.25 frame for modes 5 and 9). That
compatibility must not make the host mode interface itself
AX.25-specific.

## Decision

### 1. Narrow the OFDM-FM target to a fixed, compatible subset

Do not couple mode 5/9 or the host interface work to OFDM-FM. Pursue a
research spike for a **single-mode OFDM-FM image** with a small, fixed
set of M0LTE.OfdmFm-compatible formats:

- lower audio bands only (roughly 1 to 3 kHz) that survive the stock TX
  Bessel filter/8-bit PWM and the unfiltered RX path;
- robust modulation only: BPSK, QPSK and at most low-order QAM;
- short bursts and small LDPC blocks with sequential (not multi-pass)
  decoding and one timing/frequency hypothesis initially;
- no top-band formats, high-order QAM, 252-symbol bursts, 16.4 s receive
  ring, large neighbour tables, timing diversity or multi-branch tracking.

Start with a fixed-format TX/RX path (`Adaptive = false`, Configured
`LinkState`, new format ID and honest metadata). Add adaptive format
selection, reports and neighbour state only as a later step, behind a
separate decision and with `Adaptive = true` only once real.

### 2. Keep the host mode interface payload-agnostic

The host-facing contract is the Packet.ModemHost model: opaque datagrams,
opaque link addresses and a `LinkProtocol`/protocol byte. The OFDM-FM
mode interface must not assume, parse or generate AX.25:

- datagrams are arbitrary byte strings (within the host frame limits);
  the mode does not require AX.25 addresses, callsigns, PID/FCS or HDLC;
- the protocol byte is carried as datagram metadata, not interpreted or
  filtered by the modem, and received events report it unchanged;
- addressing is the opaque `LinkAddress` model; any OFDM-specific station
  identification or adaptation fields belong inside the OFDM mode layer,
  not in an AX.25 header parser;
- host framing/reliability, metadata, queue and timing configuration stay
  separate from the OFDM burst codec and from payload interpretation.

The legacy NinoTNC mode profiles remain stock-compatible exceptions at
the mode layer: the mule wraps host datagrams as AX.25 HDLC, and mode
5/9 carry AX.25 frames inside IL2P+CRC because that is how stock NinoTNC
modes 5/9 work. That is a property of those mode profiles, not of the
host interface. Host protocol version 2 carries the protocol byte end to
end, using a 2-byte profile wrapper for non-zero protocols in these
stock-compatible modes. The OFDM-FM mode must carry it natively and stay
free of AX.25 coupling.

### 3. Audio time base and timing

OFDM-FM formats are defined at 48 kHz. The firmware must either generate
an average 48 kHz sample clock (for example alternating Timer3 periods of
1382 and 1383 Fcy cycles at 66.36 MHz) or resample in fixed point; choose
by measured CPU, jitter and ISR cost. Format acquisition preamble and sync
structure are owned by the OFDM format, not by the NinoTNC PSK
`tx_preamble_ms` formula. `tx_keyup_ms` and `tx_tail_ms` remain common
radio/audio-chain settings.

### 4. Gate implementation on host proof and the 32 KB RAM budget

No OFDM code or OFDM-sized buffers go into the delivered mule or mode 5/9
images. The spike proceeds through host-only fixed-point TX/RX validation
and a measured dsPIC memory/CPU budget before a single-mode OFDM image is
committed. See `docs/ofdm-fm-subset-plan.md` for the staged plan, stop/go
gates and risk list.

## Consequences

- A new single-mode build target (separate from `mule`, `mode5`, `mode9`)
  and experimental metadata/format IDs will be needed; the existing
  prebuilt images and tests remain unchanged.
- Host protocol version 2 carries the protocol byte end to end and keeps
  the mode interface protocol-agnostic. OFDM integration still needs to
  decide how fixed-format OFDM metadata and format identifiers are
  advertised without claiming adaptive capabilities.
- Host interface capabilities must stay honest for fixed-mode images:
  `Adaptive = false`, no path reports or failed-burst hints unless a real
  adaptive engine exists.
- Validation needs M0LTE.OfdmFm vectors/WAV decoding, frequency/timing
  offset and noise sweeps, a measured RAM/CPU budget, and eventually a
  sound card or radio for closed-loop audio. None of the OFDM-FM work is
  required for the features already delivered.
