# N9600A4r2 schematic analysis

Source schematic: <https://wiki.oarc.uk/_media/packet:2020-11-21-ninotnc-n9600a4r2-sch.pdf>
(NinoTNC N9600A4r2, Rev 1, 21 November 2020, drawn by Nino Carrillo KK4HEJ in
KiCad 5.1.4). The PDF is a flattened print with no text layer, so the pin
map below was read from the vector drawing and cross-checked against the
stock v3.44 firmware's peripheral setup and PPS writes.

## What the board is

- **U3**: Microchip dsPIC33EP256GP502, 28-pin SPDIP, 7.3728 MHz crystal
  (Y1, 18 pF load capacitors), 66.36 MIPS at PLLFBD = 70 / CLKDIV = 0.
  The pin-compatible dsPIC33EP512GP502 (same socket and analog chain,
  48 KB RAM, 512 KB flash) is also supported by the `CHIP=512` build
  target; its stock bootloader is v4.44 at PC `0x054400` and hardware
  validation is deferred until a 512GP board is available.
- **U4**: MCP2221A USB-to-UART bridge. USB-B connector J3. The UART side
  runs at 57600 8N1 and is wired to U3 UART1. The MCP2221A's I2C/GPIO pins
  are unconnected.
- **U2**: MCP1702-3302 LDO, +5 V USB to +3.3 V.
- **U1A/U1B**: MCP6004 dual op-amp stages forming a 4th-order Bessel
  low-pass filter, Fc = 8160 Hz, between the MCU PWM output and the radio
  TX pin.
- **U1D**: MCP6004 receive amplifier. RXA is AC coupled through C16
  (0.15 uF) to a 1.65 V bias (R15/R16, 100 k each from +3.3 V); feedback
  R19 150 k and R18 15 k + C17 1 uF give about 11x audio gain. The RG
  switch bypasses the gain (1x). Output goes to U3 RA0/AN0.
- **Q1**: IRLD120 (BOM says IRLD110PBF) N-channel MOSFET low-side switch
  on the radio PTT line. Gate is driven directly by U3 RB0; D1 (TX LED)
  sits on the same net.
- **RN3**: five 180 ohm (BOM says 200 ohm) LED cathode resistors.
- **SW1**: four-position MODE DIP switch to +3.3 V.
- **SW2**: TEST TX push button to +3.3 V.
- **SW3**: four-position signal DIP switch: LVL (level range), RG (RX
  gain), TDC (TX DC coupling bypass of C18), INH (DCD inhibit to EXT CD).
- **J1**: DB9 female radio connector. **J5**: 4-pin TTL KISS header (pin 1
  GND, pin 2 TXD, pin 3 RXD, pin 4 +5 V). **J4**: 5-pin ICSP. **J2**:
  DBG/GND. **TP1/TP2/TP3**: TXA/GND/RXA test points.

## MCU pin map

| U3 pin | Port / RP | Net | Use in this firmware |
|---|---|---|---|
| 1 | /MCLR | MCLR | reset, 47 k pull-up R11, ICSP J4-1 |
| 2 | RA0 / AN0 | U1D output | RX audio ADC input |
| 3 | RA1 / AN1 | RV2 wiper | TX delay pot; sampled only in the OFDM image while idle-quiet or transmitting, as a maximum TX format ceiling (192..198); other images do not sample it |
| 4 | RB0 | PTT | output high keys Q1 and lights D1 TX LED |
| 5 | RB1 | MODE2 | DIP switch input, pull-down on |
| 6 | RB2 / PGEC1 | MODE1 | DIP switch input (also ICSP) |
| 7 | RB3 / PGED1 | MODE0 | DIP switch input (also ICSP) |
| 8 | VSS | GND | |
| 9 | RA2 / OSC1 | crystal | 7.3728 MHz |
| 10 | RA3 / OSC2 | crystal | 7.3728 MHz |
| 11 | RB4 / RP36 | INH2 | signal switch INH1/INH2, not used by firmware |
| 12 | RA4 / RP20 | DBG | J2 pin 1, not used |
| 13 | VDD | +3.3 V | |
| 14 | RB5 / RP37 | U1RX | UART1 RX from MCP2221A UTx (pin 6) and J5 pin 3 |
| 15 | RB6 / RP38 | U1TX | UART1 TX to MCP2221A URx (pin 5) and J5 pin 2 |
| 16 | RB7 / RP39 | D6 TX QUEUE | LED anode, output high = on |
| 17 | RB8 / RP40 | ID | tied to RB9 and RB12/D4 anode in the schematic; input |
| 18 | RB9 / RP41 | ID | tied to RB8 and RB12/D4 anode; input |
| 19 | VSS | GND | |
| 20 | VCAP | C11 10 uF | core regulator capacitor |
| 21 | RB10 / RP42 | TX PWM | OC1 output to R14 and the Bessel filter |
| 22 | RB11 / RP43 | TESTTX | SW2 to +3.3 V, pull-down on |
| 23 | RB12 / RP44 | D4 PKT + ID | PKT LED anode, output high = on |
| 24 | RB13 / RP45 | D5 CRC | CRC LED anode, output high = on |
| 25 | RB14 / RP46 | D3 DCD | DCD LED anode, output high = on |
| 26 | RB15 / RP47 | MODE3 | DIP switch input, pull-down on |
| 27 | AVSS | GND | |
| 28 | AVDD | +3.3 V | |

### Schematic quirks worth knowing

- The pin 15 label in the PDF reads `RB6/RP36`; RB6 is really **RP38**
  (RP36 is RB4 on pin 11). Stock firmware maps U1TX to RP38 and U1RX to
  RP37, matching the wiring to the MCP2221A and confirming the typo.
- The stock v3.44 firmware contains a helper at `0x01b0ae` that samples
  RB3, RB4, RB2 and RB15, whereas the A4r2 schematic wires MODE0/1/2/3 to
  RB3/RB2/RB1/RB15 and puts INH2 on RB4. This firmware follows the
  schematic for the metadata switch readout and does not use SW1 to
  choose a mode; the mode is fixed at build time.
- D4 PKT shares its anode node with the ID net (RB8/RB9). The firmware
  configures RB8/RB9 as inputs and drives RB12 as an output; RB12 high
  lights D4 and is read back high on RB8/RB9.
- The LED anodes are on the MCU pins through RN3 to ground, so all LEDs
  (including the TX LED D1 on the PTT net) are active high.

## Modem signal paths

**TX**: RB10/RP42 = OC1 PWM, 259.2 kHz carrier at 8-bit resolution
(OC1RS = 255), duty centred at 50% and moved by the audio sample. The PWM
is smoothed by the two-stage MCP6004 Bessel low-pass (R14 14.7 k, R13
7.15 k, R12 4.75 k, R10 7.87 k, C9 1500 p, C6 3300 p, C7 1200 p, C10
1200 p) and passes through the level network (R4 100 k, RV1 10 k with LVL
switch) and C18 1 uF (AC coupling; TDC switch bypasses it) to DB9 pin 1
and TP1.

**RX**: DB9 pin 5 (TP3) -> C16 -> U1D -> RA0/AN0. ADC1 samples AN0 at
57.6 kHz (Timer3 period match trigger, 12-bit mode). The analog bias is
about 1.65 V; the demodulator removes DC digitally.

**PTT**: RB0 high turns on Q1, pulling DB9 pin 3 low, and lights D1.
RB0 low releases PTT.

## Switch settings for this firmware

- **SW3 TDC**: leave open (AC coupling through C18). The PWM idles at 50%
  duty so the filter sits at a 1.65 V DC level; closing TDC would put that
  DC on the radio TX pin.
- **SW3 LVL, RG, INH**: set for the radio as usual (LVL selects the level
  range, RG selects 1x/11x RX gain, INH is unused by this firmware).
- **SW1 MODE**: ignored for mode selection in all images. Metadata key
  `0x0202` reports the raw nibble; setting `0110` matches the stock
  NinoTNC 1200 AFSK AX.25 switch position.
- **SW2 TEST TX**: unused in all current images; there is no built-in
  button transmit. The canned `HELLO>CQ` frame is built by
  `ax25_build_hello()` in `firmware/src/modem/ax25.c` and used only by
  host tests and the host WAV generators.

## Firmware modes and the analog path

The single-mode image families exercise the same board hardware:

- v0.4.0 mule: 1200 baud Bell 202 AFSK AX.25 with HDLC framing, 48
  samples per bit at the 57.6 kHz ADC/PWM rate.
- v0.4.0 C4FSK modes 3 and 1: fixed-point 4-level FSK at 4800 and 9600
  baud (9600 and 19200 bit/s) with IL2P+CRC framing. The waveform is
  baseband (0 Hz carrier), so it relies on the PWM TX filter and ADC RX
  path passing the low-frequency baseband.
- v0.4.0 PSK modes 5, 8, 9, 10 and 11: fixed-point QPSK/BPSK with
  IL2P+CRC framing at 1800, 300, 300, 1200 and 1200 baud, using the same
  PWM TX filter and ADC RX path.
- v0.4.0 GFSK modes 0, 2 and 4: fixed-point direct-FSK at 9600 and 4800
  baud with 57-tap shaping, AX.25/G3RUH (mode 0) or IL2P+CRC (modes 2/4).
- v0.4.0 AFSK modes 7, 12 and 14: 1200 baud Bell 202 IL2P+CRC (mode 7)
  and 300 baud 1600/1800 Hz AFSK AX.25/IL2P+CRC (modes 12/14) with
  linear-phase band-limited transmit shaping and gain-invariant receive.
- v0.6.1 OFDM-FM (256GP): first-contact format 192 and bounded adaptive
  format selection over formats 192-198 on the same PWM TX and ADC RX
  path.
- v0.7.2 OFDM-FM (512GP, offline): the same analog path with single-block
  Z=16/32/48/64 formats 192-198, larger single-block capacity and bounded
  adaptive drive; built and host/simulator tested, not yet run on
  hardware.

The host interface is the native binary protocol, not KISS;
see `docs/design.md`, the MHI wire protocol in `packet-net/modem-host`
(`docs/wire-format.md`), `docs/mode-1-3.md`, `docs/mode-5-9.md`,
`docs/mode-8-10-11.md` and `docs/mode-0-2-4-7-12-14.md`. The analog chain
was analysed from the schematic and stock firmware. All fifteen images
share the common 125-count peak PWM deviation and have been exercised
through the bidirectional USB audio interface for TX reference decode
and live RX injection; host waveform OBW/level measurements, the stock
v3.44 baseline and hardware evidence are in `docs/validation.md`.
Calibrated voltage/deviation, PWM spurs and the Bessel filter response
still need a calibrated audio measurement setup.
