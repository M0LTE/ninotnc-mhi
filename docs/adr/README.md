# Architecture decision records

These record the direction agreed during the December 2026 design
discussions. They sit alongside `docs/design.md` (firmware architecture),
`docs/mode-1-3.md` (modes 1/3 C4FSK), `docs/mode-5-9.md` (mode 5/9 waveform and framing), `docs/mode-8-10-11.md` (modes 8/10/11),
the MHI wire protocol in `packet-net/modem-host` (`docs/wire-format.md`; standard-track draft and version 2 baseline), `docs/ninotnc-profile.md` (NinoTNC device profile),
`docs/ofdm-fm-subset-plan.md` (reduced OFDM-FM plan) and
`docs/validation.md` (test and bench evidence).

| ADR | Status | Subject |
|---|---|---|
| [0002](0002-bootloader-entry-and-flasher-compatibility.md) | Accepted | Retain stock flashtnc compatibility while adding a native bootloader request |
| [0003](0003-target-modes-5-and-9.md) | Accepted | Target NinoTNC modes 5 and 9, single-mode images, IL2P+CRC, SSB 500 Hz occupancy constraint |
| [0005](0005-validation-oracle-and-closed-loop-bench.md) | Accepted | pdn-soundmodem as primary waveform oracle, stock NinoTNC for interoperability, sound-card closed loop |
| [0006](0006-reduced-ofdm-fm-subset-and-host-mode-boundary.md) | Proposed | Reduced fixed-format OFDM-FM subset and payload-agnostic, non-AX.25 host mode boundary |
| [0007](0007-standard-track-host-protocol.md) | Accepted | MHI (Modem Host Interface), a native binary host interface and standard-track wire protocol replacing KISS: layering, mandatory lifetime, separate extensions, payload neutrality, governance |

Status meanings: **Accepted** means the direction is settled and work may
rely on it. **Proposed** means recorded as the recommended direction and
open to discussion before implementation.
