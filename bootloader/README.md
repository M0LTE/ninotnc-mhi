# Stock NinoTNC 256GP bootloader + configuration region

`bootloader_256gp_v3.44.bin` is the resident bootloader and flash
configuration region extracted unchanged from the stock NinoTNC v3.44
firmware image for the dsPIC33EP256GP502.

## Provenance

- Source image: `N9600A-v3-44.hex` from
  <https://github.com/ninocarrillo/flashtnc>
  (upstream file SHA-256 `2df3405029bc349689d6ac91199b5ccc3ba80fca10a3a293f946c726f0fb94a9`).
- Original firmware and bootloader: Nino Carrillo, KK4HEJ, GPL-3.0.
- Extracted by `tools/extract_bootloader.py` from the hex byte range
  `0x52800..0x55ff7` inclusive, which corresponds to dsPIC program
  addresses `0x029400..0x02affb`.
- Extracted blob SHA-256:
  `73b848db829b66edc6326ea76050db63ed3a53eb01e9ec8ecb412a4a63b6fbce`.
- Length: 14328 bytes.

## Layout

| Program address | Hex byte address | Contents |
|---|---|---|
| `0x029400..0x02afeb` | `0x52800..0x55fd7` | resident bootloader (`__bootloader`, entry 0x029400) |
| `0x02afec..0x02afef` | `0x55fd8..0x55fdf` | 8 bytes not present in the stock hex; stored as `0xff` (erased state) |
| `0x02aff0..0x02affb` | `0x55fe0..0x55ff7` | six configuration words, each in a 4-byte instruction slot |

The first 16 bytes of the blob are:

```
2f 08 b0 00 88 9f be 00 8a 9f be 00 8c 9f be 00
```

which Intel HEX encodes at `0005:2800` as the exact line
`:102800002f08b000889fbe008a9fbe008c9fbe002c`. Upstream `flashtnc.py`
searches the hex file for that text line to decide the target is
`dsPIC33EP256GP` (and upstream `packet.net` uses the same fingerprints).
`tools/build_image.py` emits lowercase 16-byte records specifically so this
line is reproduced byte-for-byte.

Configuration words extracted from the blob:

| Address | Name | Value |
|---|---|---|
| `0x02aff0` | FICD | `0x00ffcf` |
| `0x02aff2` | FPOR | `0x00ffef` |
| `0x02aff4` | FWDT | `0x00fff9` (watchdog enabled) |
| `0x02aff6` | FOSC | `0x00ff39` (XT crystal) |
| `0x02aff8` | FOSCSEL | `0x00ff7b` (primary oscillator with PLL) |
| `0x02affa` | FGS | `0xffffff` |

## Bootloader host protocol (for reference)

`flashtnc.py` and `tools/kiss_demo.py` rely on this stock protocol:

- To enter the bootloader, the running application receives a KISS frame
  `c0 0d 37 c0` on UART1 at 57600 8N1 and calls the resident bootloader at
  PC `0x029400` (stock application calls it with `w0 = 0x2000`).
- The bootloader prints `K` when ready. A single `V` returns the bootloader
  version letter (`d` for the 256GP v3.44 image). An interrupted transfer
  answers `R` with `K` as a stranded-bootloader probe.
- Intel HEX lines are sent as ASCII terminated by `\n`; each is answered
  with `K` (accepted), `Z` (EOF seen, programmed, reboot), `F` (flash
  failure), `N` (checksum error) or `X` (invalid character). The first line
  is sent slowly so the bootloader can erase the first page.
- `:00000001ff` ends the transfer; the modem resets into the new image.
