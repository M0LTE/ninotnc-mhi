# ADR 0001: Native binary host interface, no KISS

- Date: 2026-12-20
- Status: Accepted (direction). The wire encoding is a proposed prototype
documented in `docs/host-wire-format.md`; it is not settled. ADR 0007
records the standard-track direction for a global KISS replacement.

## Context

KISS carries frames and a handful of settings, but cannot express per-station
rate, exact transmit timing, queue pressure, link state, cancellation or
channel occupancy. The proposed host interface is `Packet.ModemHost` (see
<https://m0lte.uk/posts/after-kiss-host-interface/> and the contract at
<https://github.com/packet-net/modem-host/blob/main/docs/contract.md>).

The v0.1.0 firmware in this repository speaks KISS at 57600 baud on UART1
only because that was the quickest proof of concept and matches the stock
NinoTNC host protocol. It is not the intended host interface for further work.

## Decision

- KISS is removed from the host interface as a total replacement, not
  wrapped or shimmed inside the firmware. Hosts speak the native contract.
- The serial transport over UART1 will be a compact binary protocol designed
  for the MCU: length-delimited frames with CRC and resynchronisation,
  version and capability exchange first, reliable ordered delivery with
  sequence numbers, acknowledgements and credit-based flow control, and
  explicit session close and heartbeat behaviour.
- Modem timestamps come from the modem's sample clock and travel in events.
- The first target is the plain-modem profile: fixed rate, fixed
  `LinkState` marked `Configured`, exact `Transmitted`, `ChannelBusy`,
  optional cancel, congestion, occupancy and snapshot. Adaptive features
  stay false unless genuinely implemented.
- The current 1200 AFSK engine remains useful as a protocol mule for the
  new host layer until the target modes are ready.

## Consequences

- A host-side transport and conformance harness were needed before the
  firmware host layer could be tested; the Python library, flasher and
  unit tests now fill that role for the prototype.
- Bootloader entry can no longer rely on the KISS entry frame in the host
  API; see ADR 0002 for how stock flashing compatibility is handled.
- The wire format is not specified by `Packet.ModemHost`; we must define it
  and test it. The proposed prototype is specified in
  `docs/host-wire-format.md`, implemented by firmware v0.2.0/v0.3.0 and
  the Python host tools, and remains open to revision.
- Eliminating KISS lets the protocol stay binary and compact at 57600 baud,
  which matters for event bursts and future higher-rate modes.
