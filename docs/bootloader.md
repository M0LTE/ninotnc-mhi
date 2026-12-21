# Bootloader compatibility

The goal is not to replace the NinoTNC bootloader but to be a well-behaved
application under it: the stock `flashtnc.py` update flow must be able to
flash this firmware, and this firmware must be able to hand the chip back
to the stock bootloader for the next flash. The same contract is kept for
both pin-compatible target families:

- 256GP: dsPIC33EP256GP502, stock NinoTNC v3.44 bootloader at PC
  `0x029400..0x02affb` (hex `0x52800..0x55ff7`), `V` answers `d`.
- 512GP: dsPIC33EP512GP502, stock NinoTNC v4.44 bootloader at PC
  `0x054400..0x0557fb` (hex `0xa8800..0xaaff7`), `V` answers `D`.
  This target is prepared offline; hardware validation awaits a 512GP
  board.

## What stays stock

`bootloader/bootloader_256gp_v3.44.bin` and
`bootloader/bootloader_512gp_v4.44.bin` are the unmodified resident
bootloader and configuration regions from NinoTNC v3.44 and v4.44
respectively (see `bootloader/README.md`). Each build overlays its
target's blob at the program addresses above. Nothing in either region
is patched or rebuilt.

Each image is a complete replacement: `flashtnc.py` receives the
application records, then the bootloader records, then the six config
words, then `:00000001ff`. After the first successful flash the resident
bootloader on the chip is again the stock loader for that family (`V`
answers `d` on 256GP, `D` on 512GP).

## Flash layout

Intel HEX addresses count bytes, 2 bytes per dsPIC program address
(24-bit instruction stored in a 32-bit slot: low 16 bits, high 8 bits,
zero pad). `N9600A-v3-44.hex` and the stock bootloader use the same
convention.

| PC address | HEX byte address | Contents in this image |
|---|---|---|
| `0x000000..0x000003` | `0x00000..0x00007` | reset: `GOTO 0x000200` |
| `0x000004..0x0001ff` | `0x00008..0x003ff` | interrupt vector table (T3, AD1, U1RX, U1TX populated) |
| `0x000200..0x0293ff` | `0x00400..0x527ff` | 256GP application region. The actual end depends on the mode and build. |
| `0x029400..0x02afeb` | `0x52800..0x55fd7` | stock bootloader |
| `0x02afec..0x02afef` | `0x55fd8..0x55fdf` | erased gap (stock hex omits these bytes; written as `0xff`) |
| `0x02aff0..0x02affb` | `0x55fe0..0x55ff7` | stock config words: FICD, FPOR, FWDT, FOSC, FOSCSEL, FGS |
| `0x800ff8..0x800fff` | not in image | FUID words, left as factory default |

The application linker script `firmware/linker/p33EP256GP502_app.gld`
reduces the program region length from `0x2adec` to `0x29200` (from
`0x200` up to `0x29400`), so XC16 cannot place application bytes on top of
the bootloader; the link fails instead. `tools/build_image.py` also
refuses an application hex with any byte at or above hex address `0x52800`.

The 512GP linker script `firmware/linker/p33EP512GP502_app.gld` reduces
the program region length from `0x555EC` to `0x54200` (from `0x200` up
to `0x54400`) and keeps the 512GP config words at `0x0557f0..0x0557fb`.
`tools/build_image.py -t 512gp` refuses application bytes at or above
hex address `0xa8800` and overlays `bootloader_512gp_v4.44.bin` over
PC `0x054400..0x0557fb`.

| 512GP PC address | HEX byte address | Contents in this image |
|---|---|---|
| `0x000000..0x0001ff` | `0x00000..0x003ff` | reset and interrupt vector table |
| `0x000200..0x0543ff` | `0x00400..0xa87ff` | application region (capped by `p33EP512GP502_app.gld`) |
| `0x054400..0x0557eb` | `0xa8800..0xaafd7` | stock v4.44 bootloader |
| `0x0557ec..0x0557ef` | `0xaafd8..0xaafdf` | erased gap (`0xff`) |
| `0x0557f0..0x0557fb` | `0xaafe0..0xaaff7` | stock 512GP config words |

The 512GP application image is built with `make CHIP=512 ...` and uses
`-Wl,--defsym=_stock_bootloader=0x54400`; the 256GP default remains
`CHIP=256` with `0x29400`.

## How the host finds the right chip

`flashtnc.py` (and `packet.net`'s native flasher) scans the hex file for
one of seven exact text lines. For the 256GP variant the relevant line is
the first 16 bytes of the bootloader at extended address `0x0005`, offset
`0x2800`:

```
:102800002f08b000889fbe008a9fbe008c9fbe002c
```

The 512GP equivalent is at extended address `0x000a`, offset `0x8800`:

```
:108800002f08b000889fbe008a9fbe008c9fbe00cc
```

`build_image.py` emits canonical Intel HEX with records of at most 16 bytes
that stay within a 64 KiB address window, lowercase hex digits and lowercase checksums, so these
exact lines appear naturally. The selected target's line is asserted
during the build and checked by `tools/verify_image.py` and
`tests/test_image.py`. An uppercase hex writer would break the stock
`flashtnc.py` target check even though the binary content was identical.

The build also checks the target bootloader blob's SHA-256 and its six
config words, so an accidentally swapped 256GP/512GP blob cannot slip
into an image.

## Web flasher

A browser flasher using Web Serial is published at
<https://m0lte.github.io/ninotnc-mhi/>. It first probes the native MHI handshake on wire versions 1 and 2 and, when a custom image answers, enters through `ENTER_BOOTLOADER`; otherwise it falls back to the stock-compatible legacy entry sequence described below. It logs raw bytes received during bootloader entry. The bundled stock v3.44 restore image is for 256GP only. For 512GP restore, choose a local stock v4.44 file. Hardware validation of 512GP remains pending.

Both this flasher and the Python CLI check record lengths, checksums,
address ranges, conflicting writes, reset vector presence and chip
fingerprints before bootloader entry. For the v3.44 and v4.44 signatures
they also check bootloader placement and reject a missing or erased
application entry. These structural checks cannot establish that a local image works.
Use a trusted image for the correct target. The Pages and release builds
also run `tools/verify_image.py` to check the pinned bootloader bytes,
configuration and interrupt vectors of the generated images.

## Entering the bootloader from this firmware

There are two host-visible entry paths. Both call
`board_enter_stock_bootloader()` in `firmware/src/board.c`.

### Native entry (primary)

`docs/ninotnc-profile.md` and the MHI wire protocol in
`packet-net/modem-host` (`docs/wire-format.md`) define the
NinoTNC profile extension reliable request `ENTER_BOOTLOADER` (type
`0x2b`, empty payload). The firmware sends the transport `MSG_ACK`,
drains the UART TX ring and shift register while clearing the watchdog,
and jumps to the stock bootloader. `tools/ninotnc_flash.py` uses this path
by default once custom firmware is running, then speaks the stock
bootloader's ASCII and Intel HEX protocol. If the bootloader ready `K` is
not seen, the flasher probes `V` and continues when a real bootloader
answers with its version letter; this fallback covers missed prompts.

### Legacy escape (recovery)

The stock application, stock `flashtnc.py` and the stock bootloader agree
on this host-visible trigger:

```
C0 0D 37 C0    KISS frame: type 0x0D (BOOTLOADER), one payload byte 0x37
```

The native firmware has no KISS parser. Instead, the native wire receiver
(`host_rx_byte()` in `firmware/src/app.c`) scans raw non-zero bytes for
that exact four-byte sequence whenever it is idle outside a native frame.
Native frames are `0x00` + COBS bytes + `0x00`; COBS bytes are never zero,
and the scanner is not run between a frame's leading zero and terminator.
On a match it calls `board_enter_stock_bootloader()` immediately. The
GETALL frames and lone `R` probe sent by stock `flashtnc.py` before the
magic are ignored harmlessly. This path is a maintenance escape, not part
of the host API, and keeps `tools/ninotnc_flash.py --legacy` and stock
`flashtnc.py` able to reflash the board.

### Handoff

`board_enter_stock_bootloader()`:

1. clears GIE and disables Timer3, ADC and UART interrupts,
2. drops PTT and the LEDs, returns OC1 to mid-scale, clears the watchdog,
3. loads `w0 = 0x2000` and calls the bound `_stock_bootloader` symbol
   (`0x029400` on 256GP, `0x054400` on 512GP), the same entry point and
   argument the stock application uses (the bootloader ignores the
   argument and initialises its own RAM, ports, PPS and 57600 baud UART).

The symbol is bound by the linker with `--defsym=_stock_bootloader=0x29400`
or `0x54400`, and the application is compiled with `-mlarge-code` so the
24-bit `CALL` can reach the bootloader from the application region.

After that handoff the stock bootloader answers `K` on the UART, accepts
`V` (returns `d`), accepts Intel HEX lines and uses the usual `R` soft
reset. That is why the stock `flashtnc.py` can flash this firmware again,
or flash the stock image back over it, with no special host changes.

Before the first custom flash, the chip runs the stock application, which
implements the `C0 0D 37 C0` handshake, so the normal stock `flashtnc.py`
flow or `tools/ninotnc_flash.py --legacy` applies unchanged.

## Stock host protocol summary

At 57600 8N1, no flow control:

1. Drain RX to silence.
2. Probe a stranded bootloader with a single `R`; `K` means a previous
   flash was interrupted and the bootloader is already listening.
3. Otherwise send three payload-less GETALL KISS frames (`C0 0B C0`) and
   drain them. Stock firmware replies with a diagnostic string on KISS
   type `0xE0`; `flashtnc.py` discards it. Custom firmware ignores those
bytes.
4. Send `C0 0D 37 C0`; wait for `K` (up to 15 s).
5. Send `V`; one letter comes back (lowercase = dsPIC33EP256GP, uppercase
   = dsPIC33EP512GP; `d` for v3.44, `D` for v4.44). A hex target mismatch
   aborts.
6. Send the hex file line by line; the first line is trickled at 100 ms
   per character so the first page erase can complete. `K` means line
   accepted, `Z` means EOF reached and the bootloader is rebooting.
   `F`/`N`/`X` are flash/checksum/character failures.

While no native session is open, the firmware emits nothing on the host
port, so it does not confuse the drain step. It also ignores a lone `R`
byte outside native framing, exactly as the probe expects from an
application.

## Risk and recovery notes

- Flashing any custom image carries the usual risk of a non-bootable
  result if the application never reaches its host receiver. The
  bootloader itself is not erased until the transfer starts; once the
  transfer starts the image is being replaced.
- If a future custom build hangs before its UART is running, software
  recovery via `C0 0D 37 C0` is unavailable and ICSP (J4) with a PICkit or
  equivalent is required. Keep a stock hex and a known-good build handy.
- This repository's images were built and validated on the host and
  flashed to a physical N9600A4r2 on `pi@radio3`; see
  `docs/validation.md` for the bring-up record.
