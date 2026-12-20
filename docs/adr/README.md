# Architecture decision records

These record the direction agreed during the December 2026 design
discussions. They sit alongside `docs/design.md` (firmware architecture),
`docs/mode-5-9.md` (mode 5/9 waveform and framing),
`docs/host-wire-format.md` (standard-track draft and experimental v1
baseline), `docs/ninotnc-profile.md` (NinoTNC device profile),
`docs/ofdm-fm-subset-plan.md` (reduced OFDM-FM plan) and
`docs/validation.md` (test and bench evidence).

| ADR | Status | Subject |
|---|---|---|
| [0001](0001-native-binary-host-interface.md) | Accepted | Replace KISS with a native binary host interface using the Packet.ModemHost contract |
| [0002](0002-bootloader-entry-and-flasher-compatibility.md) | Accepted | Retain stock flashtnc compatibility while adding a native bootloader request |
| [0003](0003-target-modes-5-and-9.md) | Accepted | Target NinoTNC modes 5 and 9, single-mode images, IL2P+CRC, SSB 500 Hz occupancy constraint |
| [0004](0004-ofdm-fm-scope-on-stock-hardware.md) | Proposed | Full adaptive OFDM-FM is out of scope on the stock 256GP; a reduced subset is exploratory |
| [0005](0005-validation-oracle-and-closed-loop-bench.md) | Accepted | pdn-soundmodem as primary waveform oracle, stock NinoTNC for interoperability, sound-card closed loop |
| [0006](0006-reduced-ofdm-fm-subset-and-host-mode-boundary.md) | Proposed | Reduced fixed-format OFDM-FM subset and payload-agnostic, non-AX.25 host mode boundary |
| [0007](0007-standard-track-host-protocol.md) | Proposed | Standard-track host protocol replacing KISS: layering, mandatory lifetime, separate extensions, payload neutrality, governance |

Status meanings: **Accepted** means the direction is settled and work may
rely on it. **Proposed** means recorded as the recommended direction and
open to discussion before implementation.
