# ADR 0007: MHI (Modem Host Interface) and standard-track wire protocol

- Date: 2026-12-20
- Status: Accepted (direction); standard-track draft version 2 is
  implemented by firmware v0.4.0 and the Python host tools as an
  experimental NinoTNC profile, not yet a published standard.

## Context

KISS carries frames and a handful of settings, but cannot express per-station
rate, exact transmit timing, queue pressure, link state, cancellation or
channel occupancy. The host interface target is `Packet.ModemHost` (see
<https://m0lte.uk/posts/after-kiss-host-interface/> and the contract at
<https://github.com/packet-net/modem-host/blob/main/docs/contract.md>).

The concept is MHI, the Modem Host Interface: a native binary host
interface and wire protocol intended to become a global replacement for
KISS, carrying the `Packet.ModemHost` contract over serial, USB and
potentially network transports. The version 2 implementation still mixes
NinoTNC-specific choices into the core (bootloader recovery bytes, fixed
baud/frame limits, NinoTNC metadata keys and mode tables, AX.25-shaped
payloads), so the core standard and the NinoTNC profile must be separated
before this can be called a standard.

## Decision

### 1. Native host interface, no KISS

- KISS is removed from the host interface as a total replacement, not
  wrapped or shimmed inside the firmware. Hosts speak the native contract.
- The serial transport is a compact binary protocol designed for the MCU:
  length-delimited frames with CRC and resynchronisation, version and
  capability exchange first, reliable ordered delivery with sequence
  numbers and acknowledgements, and explicit session close and heartbeat
  behaviour.
- Modem timestamps come from the modem's sample clock and travel in events.
- The plain-modem profile has fixed rate, fixed `LinkState` marked
  `Configured`, exact `Transmitted`, `ChannelBusy`, optional cancel,
  congestion, occupancy and snapshot. Adaptive features stay false unless
  genuinely implemented.
- The 1200 AFSK engine remains available as a protocol mule for the host
  layer alongside the target modes.

### 2. Layering

The standard-track protocol is split into independent layers:

1. **Transport profile.** How frames are delimited, resynchronised and
   checked on a carrier (for example a serial UART profile, TCP stream
   profile or USB profile). The default may be 57600 8N1 serial, but the
   protocol is not tied to it.
2. **Session and lifecycle.** Version and feature negotiation, reliable
   request/response delivery, flow control, heartbeat/lease, close,
   transport loss and reconnect.
3. **Packet.ModemHost operations and events.** Identity, send, cancel,
   snapshot, close, transmitted/dropped/received/link-state/channel-busy/
   congestion/occupancy events. Datagrams, link addresses and the
   protocol byte are opaque at this boundary.
4. **Optional extension framework.** Metadata, management/configuration
   and other optional capabilities, negotiated separately from
   `ModemCapabilities`.
5. **Device and mode profiles.** NinoTNC bootloader escape, stock mode
   numbering, AX.25-shaped payload rules, timing defaults and device
   metadata keys belong here, not in the core standard.

### 3. Mandatory lifetime and outcome semantics

- Lifetime/close is a mandatory part of the core protocol, not an
  optional `ModemCapabilities` bit. Every accepted datagram ends in
  exactly one `Transmitted` or `Dropped`; close and link loss emit
  `Dropped(LinkClosed)` for pending work, then `Closed`, with nothing
  after it. Host adapters expose this as `IModemLifetime`.
- A host-initiated new session must account for old-session accepted
  work (drain with `LinkClosed`/`Closed`, or an explicit acknowledged
  reset transaction), not silently discard it while the host is still
  connected.
- On transport loss/lease expiry the host-side adapter marks pending
  work `Dropped(LinkClosed)` and raises `Closed`; the modem clears stale
  session state so a reconnect starts clean. Exact wire exchange is a
  core specification item.

### 4. Separate capability, feature and extension negotiation

- `ModemCapabilities` bits describe only Packet.ModemHost behaviour
  (Adaptive, Cancel, Quality, PathReport, and so on). They must not be
  overloaded with transport features or optional interfaces.
- A separate protocol feature/extension negotiation reports optional
  protocol services such as metadata, management/config, authentication
  and profile extensions. Unknown extensions are ignored unless required
  for the core session.
- Lifetime is core. Metadata is an optional separate interface/extension
  (for example an optional `IModemMetadata` host interface if
  Packet.ModemHost adopts one) and never gates packet delivery or
  contract guarantees.

### 5. Payload neutrality, not AX.25

- Host datagrams are opaque byte strings, addresses are opaque, and the
  `protocol` byte is carried unchanged end to end without modem
  filtering or interpretation.
- AX.25, HDLC, IL2P, OFDM framing and stock-compatible callsign/PID
  rules are properties of specific mode profiles, not the host protocol
  or standard core. Future modes such as OFDM-FM must not be coupled to
  AX.25 (ADR 0006).

### 6. Device-specific quarantine

- The idle `C0 0D 37 C0` stock bootloader escape, NinoTNC mode numbers
  and timing defaults, NinoTNC metadata/config keys and `ENTER_BOOTLOADER`
  handoff belong in the NinoTNC profile. The core standard must not
  reserve or scan KISS bytes.
- Fixed frame/datagram limits, fixed queue sizes and fixed baud must be
  negotiated or profile-specified, with a minimal baseline every device
  can implement.

### 7. Standardization requirements

- Publish a normative document with clear MUST/SHOULD/MAY rules, stable
  registries for message types, features/extensions, metadata keys and
  mode/format identifiers, and explicit version negotiation.
- Keep the mandatory baseline small enough for constrained MCUs; keep
  metadata, configuration, authentication and advanced modes optional.
- Provide golden vectors, negative/fuzz tests, conformance tests and at
  least two independent implementations before calling the protocol
  settled, and coordinate extension interfaces with Packet.ModemHost
  maintainers.
- Define security expectations per transport; configuration and
  bootloader entry over non-local transports need authorization.
- Until these steps complete, the protocol remains experimental and the
  NinoTNC v2 implementation is a profile, not a standard.

## Open decisions before the first standard version freeze

- Framing and error detection: COBS + CRC-16 is the v2 baseline; compare
  against CRC-32 and other framing options and choose with measured
  false-accept and overhead analysis.
- Size negotiation and flow control: replace fixed 640-byte frames,
  512-byte datagrams, four-slot queues and stop-and-wait-only reliability
  with negotiated limits and optional windowed/credit flow control for
  higher-rate or network transports.
- Error responses: define normative `ERROR` behaviour for malformed,
  unsupported and unauthorized requests (v2 firmware never emits one).
- Lifetime/reset wire behaviour and host adapter obligations.
- Extension encoding and registries, metadata/config permission model,
  and authentication for non-local transports.

## Consequences

- A host-side transport and conformance harness is needed; the Python
  library, flasher and unit tests fill that role for the NinoTNC profile.
- Bootloader entry can no longer rely on the KISS entry frame in the host
  API; see ADR 0002 for how stock flashing compatibility is handled.
- The wire format is not specified by `Packet.ModemHost`; it is defined
  in the modem-host repository, which now carries the wire protocol
  design in `docs/wire-format.md` (<https://github.com/packet-net/modem-host/blob/main/docs/wire-format.md>): both the
  standard-track target requirements and the implemented version 2
  baseline. NinoTNC-specific wire details are in `docs/ninotnc-profile.md`.
- Firmware v0.4.0 and the Python tools implement protocol version 2 with
  separate capabilities/features, payload/protocol-byte carriage and
  host-adapter lifetime reconciliation; final framing, flow control,
  error responses, registries and authentication remain open before
  standard compliance can be claimed.
- Eliminating KISS keeps the protocol binary and compact at 57600 baud,
  which matters for event bursts and future higher-rate modes.
- ADR 0006's OFDM-FM subset uses a payload-agnostic host mode boundary
  built on this direction.
