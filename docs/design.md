# Firmware design

The firmware is bare-metal XC16 C for the dsPIC33EP256GP502. Portable
modem code lives in `firmware/src/modem/`; hardware and application code
live in `firmware/src/`.

## What it implements

A single-mode KISS TNC for **1200 baud Bell 202 AFSK AX.25** (mark 1200 Hz,
space 2200 Hz, 48 samples per bit at 57.6 kHz):

- Host port: KISS over UART1 at 57600 8N1 (MCP2221A USB-UART).
- TX: KISS data frame -> AX.25 FCS (CRC-16/X.25) -> HDLC flags, bit
  stuffing and NRZI -> AFSK DDS -> OC1 PWM on RB10 -> stock Bessel filter
  -> DB9 TX, with PTT on RB0.
- RX: DB9 RX -> stock U1D amplifier -> RA0/AN0 -> ADC at 57.6 kHz ->
  quadrature AFSK demodulator -> DPLL and NRZI decoder -> HDLC deframer ->
  FCS check -> KISS data frame to host.
- TEST TX button (RB11) transmits a canned AX.25 UI frame: destination
  `CQ`, source `HELLO`, information `hello world`.
- KISS `0x0D 0x37` hands over to the stock bootloader at `0x029400`.
- KISS `0x08` (GETVER) and `0x0B` (GETALL) return diagnostic strings on
  KISS type `0xE0`.

There is no CSMA/persistence, no digipeater, no AX.25 connected-mode state
machine (that stays on the host, as in any KISS TNC), no IL2P, and no
multi-mode support. The stock TX delay pot RV2 is not sampled. The mode
DIP switches are reported in status but do not affect operation.

## Clock and sample rate

| Item | Value |
|---|---|
| Crystal | 7.3728 MHz |
| PLL | PLLFBD = 70 (M = 72), CLKDIV = 0 |
| Fosc / Fcy | 132.72 MHz / 66.36 MHz (66.36 MIPS) |
| UART1 | U1BRG = 287, BRGH = 1: 66.36e6 / (4 * 288) = 57604 baud (+72 ppm) |
| Timer3 period | PR3 = 1151: 1152 cycles = 57.604 kHz (+72 ppm) |
| Samples per bit | 48 -> 1200.09 baud |
| AFSK phase increments | 2^32 * f / 57600: mark 0x05555555, space 0x09C71C72 |
| PWM carrier | OC1 self-timed from Fcy: 66.36 MHz / 256 = 259.2 kHz, 8-bit |
| ADC | 12-bit, AN0/RA0, Timer3 compare trigger, auto-sample |

The 72 ppm sample-clock offset and 1200.09 baud are far inside the
tolerance of 1200 baud AFSK receivers. The host simulation tests decode
correctly with +/-500 ppm clock error and +/-50 Hz tone offset.

## TX path

`app_tx_submit()` copies an AX.25 frame (without FCS) into a single
pending slot. `app_tx_kickoff()` runs in the main loop when Timer3 reports
`TX_IDLE`:

1. Append the two FCS bytes (low byte first).
2. `hdlc_encode()` zeroes the packed bit buffer and emits 16 opening
   `0x7E` flags, the bit-stuffed frame (zero inserted after every five
   consecutive 1 bits), and two closing flags. Maximum payload 512 bytes;
   buffer 768 bytes (6144 bits), worst case about 5200 bits.
3. Reset the DDS, set `g_tx_tone = 1` (mark), sample count for TXDELAY
   (default 300 ms, KISS `0x01` sets it in 10 ms units), and set state
   `TX_DELAY`. PTT (RB0) is asserted now.

Timer3 ISR (`_T3Interrupt`, 57.6 kHz):

- `TX_DELAY`: count samples (`ms * 576 / 10`) with PWM at mid-scale.
- `TX_BITS`: every 48 samples read the next packed data bit. A 0 bit
  toggles the tone (NRZI), a 1 bit leaves it unchanged. Every sample calls
  `afsk_mod_sample()` (32-bit phase accumulator into a 256-entry signed
  sine table) and writes `OC1R = 128 + (sample * 100 >> 7)`.
- `TX_TAIL`: hold PTT for TXTAIL samples (default 20 ms, KISS `0x04`),
  then drop PTT and return to `TX_IDLE`.

One frame can be active and one frame pending. Frames arriving while the
pending slot is full are dropped and counted in `TxDrop` (visible in
GETALL). There is no CSMA: the host is expected to avoid collisions, just
as a host does with KISS when persistence is disabled.

## RX path

Timer3 period match starts an ADC conversion on AN0; `_AD1Interrupt`
reads `ADC1BUF0` and calls `afsk_demod_sample()`, which returns -1 or a
decoded data bit.

The demodulator is integer-only:

1. **DC tracker**: `dc += (sample - dc) >> 7`; `y = sample - dc`.
2. **Quadrature mixers** at 1200 Hz and 2200 Hz driven by two 32-bit
   phase accumulators. Cos is read as sine at index + 64.
3. **48-sample boxcar correlators**: four 48-deep int16 ring buffers
   store `y * sin/cos >> 4`; running sums give the I/Q sums for both
   tones. A boxcar of one bit period has a null at the other tone's
   centre frequency, giving about 21 dB rejection of the opposite tone at
   2200 Hz and a full null of 1200 Hz in the 2200 Hz correlator.
4. **Energy comparison**: scaled I/Q energies (16-bit values squared into
   32-bit) pick mark or space; the smoothed total energy is copied to
   `g_demod_energy` for the DCD LED.
5. **DPLL**: a tone change resets a 0..47 sample counter; bits are taken
   at position 24. Without transitions the counter free-runs at exactly
   48 samples per bit. HDLC guarantees a transition at least every six
   bits (flags and bit stuffing), so the loop re-locks continuously.
6. **NRZI**: sampled tone unchanged from the previous bit = 1, changed = 0.

`hdlc_rx_bit()` performs HDLC flag detection and de-stuffing. It is
called directly into one of four RX slot buffers (4 x 514 bytes). When a
flag closes a frame, the ISR marks the slot full, stores the length and
switches to the next free slot (or a scratch buffer if all four are still
full). The main loop validates the FCS, strips it and sends the frame to
the host as a KISS data frame. Invalid or short frames increment `CrcErr`.

The demodulator was validated on the host with the exact same C code:
100% decode of random 12..84 byte UI frames at 6 dB SNR, +/-500 ppm
sample clock error, +/-50 Hz tone offset and +/-300 ADC count DC offset
(`make host-test`).

## Host interface

UART1 runs at 57600 8N1 with PPS RP38 = U1TX and RP37 = U1RXR. Interrupt
driven RX and TX rings decouple the main loop from the serial port:

- RX ring 1024 bytes (U1RX ISR producer, main consumer),
- TX ring 2048 bytes (main producer, U1TX ISR consumer).

`kiss.c` parses frames with FEND (0xC0), FESC (0xDB), TFEND (0xDC) and
TFESC (0xDD). Commands handled:

| KISS type | Meaning | Behaviour |
|---|---|---|
| `0x00` | data | queue AX.25 frame (without FCS) for 1200 AFSK AX.25 |
| `0x01` | TXDELAY | payload byte * 10 ms, capped at 2550 ms |
| `0x02` | PERSIST | ignored |
| `0x03` | SLOTTIME | ignored |
| `0x04` | TXTAIL | payload byte * 10 ms, capped at 2550 ms |
| `0x05` | FULLDUPLEX | ignored |
| `0x06` | SETHW | ignored |
| `0x08` | GETVER | reply on `0xE0`: `0.1.0-hello` |
| `0x0B` | GETALL | reply on `0xE0`: `=FirmwareVr:0.1.0=Name:N9600A-hello-modem=Mode:1200AFSK-AX25=Switches:X=TxPkts:n=RxPkts:n=CrcErr:n=TxDrop:n=KissDrop:n=UartDrop:n=UptimeMs:n` |
| `0x0D` | BOOTLOADER | if payload is exactly one byte `0x37`, jump to stock bootloader |

Only KISS port 0 is accepted (`type & 0xF0 == 0`). Replies use type
`0xE0`, matching the NinoTNC convention for direct query replies. Empty
payload-less GETALL frames (`C0 0B C0`), as sent by `flashtnc.py`, are
accepted.

## LEDs and controls

| LED | Pin | Behaviour |
|---|---|---|
| D1 TX | PTT net (RB0) | on whenever PTT is asserted |
| D3 DCD | RB14 | on while smoothed tone energy > 1200 (approximate carrier detect) |
| D4 PKT | RB12 | 80 ms pulse on each FCS-valid received frame; 250 ms blink at boot |
| D5 CRC | RB13 | 120 ms pulse on FCS failure |
| D6 TX QUEUE | RB7 | on while a frame is active or pending |

SW2 TEST TX (RB11, internal pull-down) is debounced for 20 ms in the main
loop; a press queues the canned `HELLO>CQ` / `hello world` frame when
the transmitter is idle.

## Timing and watchdog

The config word FWDT = 0xFFF9 leaves the watchdog enabled, matching the
stock image. The main loop clears it on every pass (`app_service()`);
the PLL wait loop and bootloader handoff also clear it. No loop in the
firmware waits on a peripheral without a bounded or watchdog-cleared
path.

The millisecond tick used for LEDs, button debounce and the GETALL uptime
is 58 Timer3 samples (1.0069 ms, about 0.7% slow) for cheap wrap-safe
16-bit comparisons. `UptimeMs` is therefore approximate.

## File map

| File | Role |
|---|---|
| `firmware/src/main.c` | init order, main loop |
| `firmware/src/board.c/.h` | clock, GPIO/PPS, OC1 PWM, UART1, Timer3, ADC, bootloader entry |
| `firmware/src/app.c/.h` | ISRs, TX/RX state, KISS commands, status, LEDs, button |
| `firmware/src/modem/ax25.c/.h` | CRC-16/X.25, AX.25 UI builder, hello frame |
| `firmware/src/modem/hdlc.c/.h` | HDLC bit stuffing, flag detection, packed bits |
| `firmware/src/modem/kiss.c/.h` | KISS framing and parser |
| `firmware/src/modem/afsk.c/.h` | AFSK modulator, quadrature demodulator, sine table |
