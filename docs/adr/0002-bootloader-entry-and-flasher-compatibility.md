# ADR 0002: Bootloader entry and flasher compatibility

- Date: 2026-12-20
- Status: Accepted and implemented in current firmware v0.4.0; both entry
  paths were exercised on the N9600A4r2 (see `docs/validation.md`).

## Context

The stock NinoTNC bootloader lives at PC `0x029400` in the 256GP image and
does the real flash programming. The host-visible entry handshake of the
stock application is only the four KISS bytes `C0 0D 37 C0`; after that the
bootloader speaks its own ASCII command and Intel HEX protocol (`K`, `V` ->
`d`/`D`, `Z`, `R`, and so on).

There is no PIC programmer available at present, though a board with a ZIF
socket and populated ICSP pins exists. Avoiding a stranded custom image is
therefore more important than removing every trace of KISS bytes from the
firmware.

Once KISS is removed from the host interface (ADR 0007), stock
`flashtnc.py` can no longer reflash the running custom firmware unless the
firmware still recognises its entry handshake. The very first flash of a
custom image from stock firmware requires that legacy entry handshake
(either stock `flashtnc.py` or `tools/ninotnc_flash.py --legacy`), because
the stock application only understands those bytes; ICSP is the hardware
fallback.

## Options

1. **Replace only.** Implement a native `EnterBootloader` request in the new
   wire protocol and ship a new flasher utility. Stock `flashtnc.py` works
   only while the stock firmware is running; after the first custom flash,
   reflashing and restoring require the new tool.
2. **Dual path.** Add the native `EnterBootloader` request and new flasher as
   the primary interface, and retain a tiny transport-level recovery escape
   that recognises the exact stock bytes `C0 0D 37 C0` when the transport is
   idle, then calls the stock bootloader exactly as now. The escape is not
   part of the host API and does not make the interface KISS.

## Decision

Option 2 (dual path) was chosen and implemented while the custom host
transport is young and there is no programmer:

- Keep the stock bootloader and config region unmodified at
  PC `0x029400..0x02affb`.
- Make `EnterBootloader` in the native protocol the primary path, with a
  new flasher that enters the bootloader and then uses the existing stock
  bootloader commands.
- Keep the four-byte stock handshake as a clearly documented maintenance
  escape so unmodified stock `flashtnc.py` can still recover or restore the
  board. Native frames must start in a way that cannot collide with it: for
  example every native frame begins with a `0x00` COBS delimiter, while
  idle bytes are scanned for the literal legacy sequence.
- Both entry paths were tested on hardware before relying on either; the
  native flasher also probes `V` if the bootloader's ready `K` is missed.
  Keep a stock hex and the 512GP/256GP target details at hand.
- With no PIC programmer, ICSP on the ZIF board is a last-resort recovery
  route, not the plan A.

## Consequences

- Firmware carries one small, isolated transport quirk for bootloader
  compatibility. If the native transport later proves stable, the escape can
  be removed by a one-line decision in a future ADR, but there is no need to
  remove it early.
- The native flasher must match the stock bootloader's protocol and chip
  checks (lowercase bootloader letter = 256GP, uppercase = 512GP; target
  signature line in the image).
- The first flash onto a stock-firmware board uses the legacy entry
  handshake via stock `flashtnc.py` or `ninotnc_flash.py --legacy`, which
  is acceptable because that is the bootloader-era transport, not part of
  the new host API.

## Target update (2026-12-21)

The same contract is implemented for the pin-compatible 512GP
(dsPIC33EP512GP502): the unmodified stock v4.44 bootloader and config
region live at PC `0x054400..0x0557fb` (hex `0xa8800..0xaaff7`), the
linker binds `_stock_bootloader=0x54400`, images carry the 512GP
flashtnc signature line and bootloader `V` answers `D`. The build
selects the target with `CHIP=512`; both exact legacy bytes and native
`ENTER_BOOTLOADER` remain unchanged. The 512GP image is prepared and
host-tested only; hardware entry, flash and restore checks wait for a
512GP board.
