# ADR 0006: Reduced OFDM-FM subset and host mode boundary

- Date: 2026-12-20
- Status: Proposed (research spike; separate from the delivered v0.2.0 to v0.4.0
  mule and mode 5/9 images)

## Context

ADR 0004 puts full adaptive OFDM-FM out of scope on the stock
dsPIC33EP256GP502: 66.36 MIPS, 32 KB RAM, no FPU, an 8.16 kHz 4th-order
Bessel TX filter, an 8-bit PWM output and a 12-bit ADC with no analog RX
anti-alias filter. Full M0LTE.OfdmFm uses 48 kHz audio, 2048-point FFTs,
333 carriers up to 8 kHz, 256 formats up to 1024-QAM/LDPC, long bursts,
a 16.4 s receive ring, a multi-pass tracked receiver and per-neighbour
adaptation.

A reduced compatible subset may still be feasible. The host protocol is
also a standard-track draft and the existing v0.4.0 profiles
are deliberately stock-compatible NinoTNC modes whose over-the-air
payloads are AX.25-shaped (AX.25 HDLC for the mule, IL2P+CRC carrying a
whole AX.25 frame for modes 5 and 9). That compatibility must not make
the host mode interface itself AX.25-specific.

## Decision

### 1. Narrow the OFDM-FM target to a fixed, compatible subset

Pursue a research spike for a **single-mode OFDM-FM image** with a small,
fixed set of M0LTE.OfdmFm-compatible formats:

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
host interface. At the time of this decision the prototype's
plain-profile `SEND` ignored the protocol byte and reported 0 on RX; the
host protocol was subsequently tightened to version 2, which carries the
protocol byte end to end (with a stock-profile wrapper for non-zero
protocols). The OFDM-FM mode must carry it natively and stay free of
AX.25 coupling.

### 3. Audio time base and timing

OFDM-FM formats are defined at 48 kHz. The firmware must either generate
an average 48 kHz sample clock (for example alternating Timer3 periods of
1382 and 1383 Fcy cycles at 66.36 MHz) or resample in fixed point; choose
by measured CPU, jitter and ISR cost. Format acquisition preamble and sync
structure are owned by the OFDM format, not by the NinoTNC PSK
`tx_preamble_ms` formula. `tx_keyup_ms` and `tx_tail_ms` remain common
radio/audio-chain settings.

### 4. Gate implementation on host proof and the 32 KB RAM budget

No OFDM code goes into the delivered mule or mode 5/9 images. The spike
proceeds through host-only fixed-point TX/RX validation and a measured
dsPIC memory/CPU budget before a single-mode OFDM image is committed.
See `docs/ofdm-fm-subset-plan.md` for the staged plan, stop/go gates and
risk list.

## Consequences

- A new single-mode build target (separate from `mule`, `mode5`, `mode9`)
  and experimental metadata/format IDs will be needed; the existing
  prebuilt images and tests remain unchanged.
- Host protocol work is needed before OFDM integration: make the protocol
  byte carried end-to-end, keep the mode interface protocol-agnostic, and
  decide how fixed-format OFDM metadata and format identifiers are
  advertised without claiming adaptive capabilities. ADR 0007 records
  the standard-track wire protocol direction for this work.
- Validation needs M0LTE.OfdmFm vectors/WAV decoding, frequency/timing
  offset and noise sweeps, a measured RAM/CPU budget, and eventually a
  sound card or radio for closed-loop audio. None of the OFDM-FM work is
  required for the features already delivered.
