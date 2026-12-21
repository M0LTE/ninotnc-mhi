# Stock NinoTNC bootloader + configuration regions

Two resident stock NinoTNC bootloader and flash configuration blobs are
kept unmodified:

- `bootloader_256gp_v3.44.bin`: dsPIC33EP256GP502, from NinoTNC v3.44.
- `bootloader_512gp_v4.44.bin`: dsPIC33EP512GP502, from NinoTNC v4.44.

## Provenance

Both source images are from <https://github.com/ninocarrillo/flashtnc>.
The firmware and bootloaders are by Nino Carrillo, KK4HEJ, GPL-3.0.

| Target | Source image | Upstream SHA-256 | Blob | Blob SHA-256 |
|---|---|---|---|---|
| 256GP | `N9600A-v3-44.hex` | `2df3405029bc349689d6ac91199b5ccc3ba80fca10a3a293f946c726f0fb94a9` | `bootloader_256gp_v3.44.bin`, 14328 bytes | `73b848db829b66edc6326ea76050db63ed3a53eb01e9ec8ecb412a4a63b6fbce` |
| 512GP | `N9600A-v4-44.hex` | `07de6a89ab1b330a259f83753e7c2621f9a7c59c33f563bb37ce35deee17cb03` | `bootloader_512gp_v4.44.bin`, 10232 bytes | `fe6cb6a473b7e4ef58625bdc893ae8c936cbce429b8440a3aab57221939d7c66` |

`tools/extract_bootloader.py` extracts each blob from the pinned
upstream hex and checks its SHA-256.

## 256GP layout

Extracted from hex byte range `0x52800..0x55ff7` inclusive, program
addresses `0x029400..0x02affb`:

| Program address | Hex byte address | Contents |
|---|---|---|
| `0x029400..0x02afeb` | `0x52800..0x55fd7` | resident bootloader (`__bootloader`, entry 0x029400) |
| `0x02afec..0x02afef` | `0x55fd8..0x55fdf` | 8 bytes not present in the stock hex; stored as `0xff` (erased state) |
| `0x02aff0..0x02affb` | `0x55fe0..0x55ff7` | six configuration words, each in a 4-byte instruction slot |

The first 16 bytes are:

```
2f 08 b0 00 88 9f be 00 8a 9f be 00 8c 9f be 00
```

which Intel HEX encodes at `0005:2800` as the exact line
`:102800002f08b000889fbe008a9fbe008c9fbe002c`. Upstream
`flashtnc.py` searches the hex file for that text line to identify
`dsPIC33EP256GP` (and `packet.net` uses the same fingerprints).
`tools/build_image.py` emits lowercase 16-byte records specifically so
this line is reproduced byte-for-byte. The stock bootloader answers `d`
to `V`.

## 512GP layout

Extracted from hex byte range `0xa8800..0xaaff7` inclusive, program
addresses `0x054400..0x0557fb`:

| Program address | Hex byte address | Contents |
|---|---|---|
| `0x054400..0x0557eb` | `0xa8800..0xaafd7` | resident bootloader (entry 0x054400) |
| `0x0557ec..0x0557ef` | `0xaafd8..0xaafdf` | 8 bytes not present in the stock hex; stored as `0xff` (erased state) |
| `0x0557f0..0x0557fb` | `0xaafe0..0xaaff7` | six configuration words, each in a 4-byte instruction slot |

The first 16 bytes are:

```
2f 08 b0 00 88 9f be 00 8a 9f be 00 8c 9f be 00
```

which Intel HEX encodes at `000a:8800` as the exact line
`:108800002f08b000889fbe008a9fbe008c9fbe00cc`. That line makes
upstream `flashtnc.py` classify the image as `dsPIC33EP512GP`. The
stock bootloader answers `D` to `V` (uppercase denotes the 512GP
family).

Configuration words in both blobs:

| Offset from config base | Name | Value |
|---|---|---|
| +0 | FICD | `0x00ffcf` |
| +2 | FPOR | `0x00ffef` |
| +4 | FWDT | `0x00fff9` (watchdog enabled) |
| +6 | FOSC | `0x00ff39` (XT crystal) |
| +8 | FOSCSEL | `0x00ff7b` (primary oscillator with PLL) |
| +10 | FGS | `0x00ffffff` |

The 256GP config base is `0x02aff0`; the 512GP config base is
`0x0557f0`.

## Bootloader host protocol (for reference)

`flashtnc.py` and `tools/kiss_demo.py` rely on this stock protocol:

- To enter the bootloader, the running application receives a KISS frame
  `c0 0d 37 c0` on UART1 at 57600 8N1 and calls the resident bootloader at
  PC `0x029400` on 256GP or `0x054400` on 512GP (the stock application
  calls it with `w0 = 0x2000`).
- The bootloader prints `K` when ready. A single `V` returns the bootloader
  version letter (`d` for the 256GP v3.44 image, `D` for the 512GP v4.44
  image). An interrupted transfer answers `R` with `K` as a stranded
  bootloader probe.
- Intel HEX lines are sent as ASCII terminated by `\n`; each is answered
  with `K` (accepted), `Z` (EOF seen, programmed, reboot), `F` (flash
  failure), `N` (checksum error) or `X` (invalid character). The first line
  is sent slowly so the bootloader can erase the first page.
- `:00000001ff` ends the transfer; the modem resets into the new image.
