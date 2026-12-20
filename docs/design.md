# Firmware design

The firmware is bare-metal XC16 C for the dsPIC33EP256GP502. Portable
modem code lives in `firmware/src/modem/`; the native host layer lives in
`firmware/src/host/`; hardware and application code live in
`firmware/src/`.

## What it implements (v0.2.0)

A single-mode plain-profile modem: **1200 baud Bell 202 AFSK AX.25**
(mark 1200 Hz, space 2200 Hz, 48 samples per bit at 57.6 kHz) behind the
native binary host interface defined in
[host-wire-format.md](host-wire-format.md). ADR 0001 and ADR 0002 give the
background.

- Host port: `0x00` + COBS(payload) + `0x00` frames over UART1 at
  57600 8N1 (MCP2221A USB-UART). KISS is not part of the host API.
- Session: host `HELLO` / modem `HELLO_ACK`, stop-and-wait reliable
  delivery in each direction with 16-bit sequences (1..65535, 0 reserved)
  and 400 ms retransmit, PING/PONG heartbeat, 5000 ms lease, `CLOSE`.
  Repeated `0x00` delimiters are tolerated, and a new reliable request is
  deferred (left unacknowledged for host retry) if the event ring lacks
  headroom for its response.
- Requests: `SET_IDENTITY`, `SEND`, `CANCEL_TAG`, `CANCEL_ADDRESS`,
  `SNAPSHOT`, `META_GET`, `CLOSE`, `ENTER_BOOTLOADER`.
- Events: `TRANSMITTED`, `DROPPED`, `RECEIVED`, `LINK_STATE`,
  `CHANNEL_BUSY`, `CONGESTION`, `OCCUPANCY`, `CLOSED`.
- TX: queued host datagram (up to 512 bytes) -> AX.25 FCS (CRC-16/X.25)
  -> HDLC flags, bit stuffing and NRZI -> AFSK DDS -> OC1 PWM on RB10 ->
  stock Bessel filter -> DB9 TX, with PTT on RB0.
- RX: DB9 RX -> stock U1D amplifier -> RA0/AN0 -> ADC at 57.6 kHz ->
  quadrature AFSK demodulator -> DPLL and NRZI decoder -> HDLC deframer ->
  FCS check (any 1..512 byte datagram, 3..514 wire bytes) -> `RECEIVED`
  event with the datagram (without FCS).
- Bootloader: reliable `ENTER_BOOTLOADER` request returns a transport ACK
  and then calls the stock bootloader at `0x029400`. In addition, while
  the wire receiver is idle it scans raw non-zero bytes for the literal
  legacy `C0 0D 37 C0` escape, so stock `flashtnc.py` still works as a
  recovery path.
- Metadata: firmware identity, mode description, DIP switch nibble, PTT
  state and uptime via `META_GET`.

There is no CSMA/persistence, no digipeater, no AX.25 connected-mode state
machine (that stays on the host), no IL2P, and no multi-mode support in
v0.2.0. The stock TX delay pot RV2 is not sampled. The mode DIP switches
are reported in metadata but do not affect operation. SW2 (TEST TX) is
unused by the native firmware; the canned `HELLO>CQ` frame remains only in
the host AFSK test generator (`tools/gen_hello_wav.c`).

## Clock and sample rate

| Item | Value |
|---|---|
| Crystal | 7.3728 MHz |
| PLL | PLLFBD = 70 (M = 72), CLKDIV = 0 |
| Fosc / Fcy | 132.72 MHz / 66.36 MHz (66.36 MIPS) |
| UART1 | U1BRG = 287, BRGH = 1: 66.36e6 / (4 * 288) = 57604 baud (+72 ppm) |
| Timer3 period | PR3 = 1151: 1152 cycles = 57.604 kHz (+72 ppm) |
| Advertised clock | `HELLO_ACK.clock_hz` = 57604 ticks/s |
| Samples per bit | 48 -> 1200.09 baud |
| AFSK phase increments | 2^32 * f / 57600: mark 0x05555555, space 0x09C71C72 |
| PWM carrier | OC1 self-timed from Fcy: 66.36 MHz / 256 = 259.2 kHz, 8-bit |
| ADC | 12-bit, AN0/RA0, Timer3 compare trigger, auto-sample |

The 72 ppm sample-clock offset and 1200.09 baud are far inside the
tolerance of 1200 baud AFSK receivers. The host simulation tests decode
correctly with +/-500 ppm clock error and +/-50 Hz tone offset.

## TX path and queue

`g_txq` holds four queued datagram slots shared by all destinations, plus
the burst currently on air. Each slot stores the tag, 32-bit FIFO order,
priority, destination table index, datagram length and up to 512 bytes. A host `SEND` is
accepted only after the identity is set, the datagram is 1..512 bytes and
a slot is free. The response is queued before any transmission starts.

`tx_kickoff()` runs in the main loop when the transmitter is idle and a
slot is used. It chooses an expedited slot before an ordinary one and the
oldest slot within a priority class:

1. Append the two FCS bytes (low byte first).
2. `hdlc_encode()` zeroes the packed bit buffer and emits 16 opening
   `0x7E` flags, the bit-stuffed frame (zero inserted after every five
   consecutive 1 bits), and two closing flags. Buffer 768 bytes; worst
   case for a 514-byte frame is about 5200 bits.
3. Release the queue slot, reset the DDS, set `g_tx_tone = 1` (mark),
   sample count for the configured key-up lead (`tx_keyup_ms`, default
   300 ms for the mule, 0 for PSK images), set state `TX_DELAY` and assert
   PTT (RB0).

Timer3 ISR (`_T3Interrupt`, 57.6 kHz):

- `TX_DELAY`: count samples (`ms * 576 / 10`) with PWM at mid-scale.
- `TX_BITS`: every 48 samples read the next packed data bit. A 0 bit
  toggles the tone (NRZI), a 1 bit leaves it unchanged. Every sample calls
  `afsk_mod_sample()` (32-bit phase accumulator into a 256-entry signed
  sine table) and writes `OC1R = 128 + (sample * 100 >> 7)`. The audio
  start and end ticks are captured around this phase.
- `TX_TAIL`: hold PTT for 20 ms, then drop PTT and return to `TX_IDLE`.

When `TX_BITS` ends, the ISR records the last audio sample tick as the end
tick and enters `TX_TAIL`. The main loop queues one `TRANSMITTED` event at
that point while the configured PTT tail (default 20 ms) is still running;
airtime is the exact
number of packed bit samples (48 per HDLC bit). The event ring reserves
66 bytes per accepted datagram for its outcome, so the event cannot be
lost; the completed burst is held and retried if needed. There is no CSMA:
the modem keys when a queue slot exists.

Cancelling removes queued datagrams and queues `DROPPED(Cancelled)` in FIFO
order. A burst already keyed is not affected by cancel. `CLOSE` drops
queued datagrams with `DROPPED(LinkClosed)`, lets a keyed burst finish so
its `TRANSMITTED` is still delivered, then queues `CLOSED`. A new `HELLO`
aborts a keyed burst and clears the queue without events.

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
full). The main loop validates the FCS over any frame of 3..514 bytes and queues
one `RECEIVED` event with the datagram without its FCS. If the event ring
lacks room for the event (above the outcome reserve), the slot is kept and
retried on the next pass. After a completed frame the ISR rebinds the HDLC
buffer with `hdlc_rx_rebind()`, preserving flag state so back-to-back
frames that share a closing/opening flag decode correctly.

The demodulator was validated on the host with the exact same C code:
100% decode of random 12..84 byte UI frames at 6 dB SNR, +/-500 ppm
sample clock error, +/-50 Hz tone offset and +/-300 ADC count DC offset
(`make host-test`).

## Native host layer

UART1 runs at 57600 8N1 with PPS RP38 = U1TX and RP37 = U1RXR. Interrupt
driven RX and TX rings decouple the main loop from the serial port:

- RX ring 1024 bytes (U1RX ISR producer, main consumer),
- TX ring 2048 bytes (main producer, U1TX ISR consumer). When the TX ring
  starts from idle the main loop primes `U1TXREG` with the first byte, so
  the TX interrupt is driven even after `U1TXIF` was cleared at shutdown.

`host/wire.c` implements COBS, CRC-16/X.25 framing, frame build and
parse. Frame limits are 640 decoded bytes, 648 encoded bytes including
both delimiters. The application decodes one frame at a time from a
half-duplex stop-and-wait channel, parsing 9-byte headers and dispatching
by message type.

Session state:

- `g_session_active`, host expected/last-acked sequence, modem next/wait
  sequence, one buffered reliable modem frame awaiting ACK with a 400 ms
  retry timer, and a lease timestamp.
- `HELLO` at any time resets the session, sequence numbers, queue, address
  table, event ring and occupancy counters, aborts any keyed transmission
  and emits `HELLO_ACK` with the static capability mask and clock rate.
- Duplicate host reliable frames re-ACK without reprocessing. Modem
  reliable messages are generated from a 4096-byte event ring holding
  `[type u8][len u16][payload]` records and sent one at a time until ACKed.
- A host `PING` gets a `PONG` with the modem's 64-bit clock tick. Any valid
  host frame refreshes the lease; 5000 ms without one deactivates the
  session and clears the queue without events.
- `CLOSE` drops queued datagrams, queues `CLOSED` behind any active burst's
  `TRANSMITTED`, and deactivates the session once `CLOSED` is ACKed.

Plain-profile semantics (v0.2.0):

- Identity persists across sessions until reboot; valid callsigns are 1 to
  16 characters from `A-Z`, `0-9`, `/`, `-`. A different callsign returns
  `Different` and changes nothing.
- `SEND` checks identity first, then size (1..512), then queue/event/address
  table room. Refused sends queue nothing and raise no events.
- Up to 8 non-`Everyone` destination addresses are remembered by their
  contract CRC-32 key, in first-sent order. The first accepted send to a
  new address raises `LINK_STATE` (Configured, format 6, rate 1200,
  datagram/burst room 512, age 0, located, not gone). `SNAPSHOT` returns
  the remembered entries in that order; `Everyone` is not entered.
- The shared queue is bounded by four datagrams. When the fourth is
  accepted, `CONGESTION(writable=false)` is raised for its destination;
  when a slot frees so the queue has room again, `CONGESTION(writable=true)`
  is raised for the marked addresses. A send arriving while the queue is
  full gets `QueueFull`. If a send to a known address is refused while the
  queue is full, that address is marked too (if not already) so the host
  learns when it can resume.
- Capability bits set in `HELLO_ACK`: `ExactTransmitted`, `Cancel`,
  `ChannelBusy`, `Congestion`, `Occupancy`, `ExpeditedFirstSlot`,
  `Closed/Lifetime` (wire bit 13), `Metadata` (wire bit 14). `Adaptive`,
  `ReplyWait`, `PathReport`, `BurstNotDecoded`, `SenderAddress`, `Quality`
  and `ReceivingBracket` are clear.
- `TRANSMITTED` carries the destination address, burst number, format 6,
  rate 1200, burst end tick and airtime ticks. `RECEIVED` carries
  protocol 0 (AX.25), addressing Unknown, and no from/for/quality fields.
- `CHANNEL_BUSY` follows `TX active || own 100 ms tail || RX DCD` and is
  emitted on changes. DCD is `g_demod_energy > 1200`.
- `OCCUPANCY` is queued every 10 s while a session is open. Last-minute
  buckets are 60 x 1 s samples; last-ten-minute buckets are 10 x 1 min
  sums. `own` counts TX and own tail, `unreadable` counts RX DCD, and
  `others_read` is 0 in the plain mule.

## Bootloader escape

`ENTER_BOOTLOADER` writes its ACK into the UART TX ring, waits for the ring
and shift register to drain while clearing the watchdog, then calls
`board_enter_stock_bootloader()`. The idle-state legacy scanner in
`host_rx_byte()` watches bytes outside a native frame for the exact
sequence `C0 0D 37 C0` and calls the same function. Native COBS encoded
bytes never contain `0x00`, and the scanner is not run between a frame's
leading `0x00` and its terminator, so the two paths do not interfere.
`board_enter_stock_bootloader()` clears GIE, disables Timer3, ADC and UART
interrupts, drops PTT and LEDs, returns OC1 to mid-scale, clears the
watchdog, loads `w0 = 0x2000` and calls PC `0x029400`.

## Mode images (v0.3.0)

`firmware/src/app.c` is compiled for one mode at a time with `APP_MODE`:
0 for the v0.2.0 1200 AFSK AX.25 mule (default), 5 for NinoTNC mode 5 and
9 for NinoTNC mode 9. `make MODE=mode5 firmware` and
`make MODE=mode9 firmware` build the single-mode images; the default
target remains the mule so existing prebuilt and image tests are
unchanged. A mode stamp under `firmware/build` forces a rebuild when
`MODE` changes.

| Metadata | Mode 5 | Mode 9 |
|---|---|---|
| Version | 0.3.0 | 0.3.0 |
| Mode name | `3600 QPSK IL2P+CRC (NinoTNC mode 5)` | `600 QPSK IL2P+CRC (NinoTNC mode 9)` |
| Modulation | `QPSK 1800 Bd` | `QPSK 300 Bd` |
| Framing | `IL2P+CRC` | `IL2P+CRC` |
| Format / NinoTNC mode | 5 | 9 |
| Bit rate | 3600 bit/s | 600 bit/s |
| Symbol rate | 1800 baud | 300 baud |
| Carrier | 1650 Hz | 1500 Hz |
| Occupied bandwidth | 3000 Hz limit | 500 Hz chunk |
| Max datagram | 512 bytes | 512 bytes |

The native host protocol, queue, event reservation, congestion, cancel,
snapshot and close behaviour are identical to the mule. A host datagram
in these modes is a whole AX.25 frame without FCS.

PSK transmit path in the current images:

1. `tx_kickoff()` selects the next queue slot and encodes the AX.25
   datagram with `il2p_encode_frame()` (Type 0 header with the
   RESERVED/max-FEC bit set, RS parity blocks and Hamming-encoded
   CRC-16/X.25 trailer).
2. `qpsk_tx_pack_frame_bits()` packs the all-zero preamble from the
   configured `tx_preamble_ms` (default 50 ms: mode 5 180 bits, mode 9
   effective 32-bit minimum), the 24-bit sync word `0xF15E48` and the IL2P
   wire bytes MSB first into `g_tx_bits`. Worst-case mode 5 size is 717
   bytes, inside the 768-byte buffer.
3. `qpsk_tx_init()` loads the fixed-point modulator state (IL2P
   differential map, RRC +/-16 symbols with Q14 tables in flash, 32-bit
   carrier NCO). PTT is asserted, the configured silent key-up lead
   (`tx_keyup_ms`, default 0) runs in `TX_DELAY`, then the Timer3 ISR calls
   `qpsk_tx_next()` once per 57.604 kHz tick, mapping the int16 sample to
   PWM with `BOARD_PWM_MID + (sample * 125 >> 15)`.
4. When the engine returns its flushed RRC tail, the ISR records the last
   audio tick, enters `TX_TAIL` for the configured `tx_tail_ms` (default
   20 ms) of silence, and the main loop raises `TRANSMITTED` while the tail
   is still held. Airtime ticks equal the audio sample count exactly; the
   board's +72 ppm sample clock is not compensated and is well inside mode
   9/5 symbol tolerances. Key-up and tail are not audio airtime but count
   as own channel-busy and occupancy time.

Host timing configuration (`SET_CONFIG`, 0x2c) sets `tx_keyup_ms` (all
images), `tx_tail_ms` (all images) and `tx_preamble_ms` (PSK images only;
returned Unsupported by the mule). Values 0..2550 ms persist across
sessions until reboot, apply atomically from the next burst and are
reported by metadata keys 0x0300..0x0303 (the last is the effective
preamble bits). `SEND` carries no timing fields.

For OFDM-FM, key-up and tail remain the same common radio settings, but
the acquisition preamble and sync structure belong to each adaptive burst
format (openings, header and carrier layout), so the NinoTNC PSK
millisecond-to-all-zero-bits formula should not be imposed on it. Report
the actual format preamble/header length through metadata or link state;
if a minimum on-air lead-in extension is later wanted, make it a separate
key-up/lead guard rather than changing the burst format itself.

PSK receive path in v0.3.0:

1. The ADC ISR converts the 12-bit unsigned sample to signed audio
   centred on zero (`(ADC1BUF0 - 2048) << 4`) and writes it into a
   1024-sample ring (`g_psk_adc_ring`); if the ring is full the new sample
   is dropped.
2. The main loop's `service_psk_rx()` feeds up to 256 samples per pass to
   `qpsk_rx_push_sample()` (about 2 KB fixed state: DC blocker, NCO mixer,
   CIC decimation, 97-tap Q15 RRC matched filter at 8 samples/symbol,
   Gardner timing loop, fourth-power offset seed/tracker, decision-feedback
   differential detector, DCD/energy detector and the IL2P+CRC streaming
   deframer; 778 bytes of const tables and about 7.3 KB of XC16 code).
   Mode 9 decodes offsets across +/-35 Hz and mode 5 across +/-100 Hz on
   host sweeps; both tolerate +/-1000 ppm sample clock error.
3. The receiver callback copies each CRC-valid AX.25 frame (without FCS)
   into a free RX slot; `service_rx_frames()` queues `RECEIVED` events with
   event-ring backpressure. RS/CRC/format failure counters pulse the CRC
   LED and increment the error counter.
4. `rx_busy_now()` uses `dcd` for the DCD LED and `CHANNEL_BUSY` edges;
   `rx_energy_now()` uses `dcd || energy_busy` for RX occupancy
   (`unreadable`), avoiding energy-detector chatter on idle noise. Pulse
   deadline helpers treat a zero deadline as expired (the 16-bit ms clock
   wraps through 0x8000 every 32.8 s).
5. `META_GET` exposes the tracked carrier offset at key `0x0200` as i32
   centi-Hz (zero until the offset window is coherent; it was observed
   nonzero on bench noise without an audio source).

Host validation covers the pdn, stock NinoTNC, QtSoundModem and demo WAV
fixtures; see `docs/mode-5-9-validation.md`. The single-branch receiver
does not decode the off-air TARPN beacon that needs pdn's timing/offset
diversity and exceeds the 8-byte RS limit (10 bad bytes).

## LEDs and controls

| LED | Pin | Behaviour |
|---|---|---|
| D1 TX | PTT net (RB0) | on whenever PTT is asserted |
| D3 DCD | RB14 | on while smoothed tone energy > 1200 (approximate carrier detect) |
| D4 PKT | RB12 | 80 ms pulse on each valid received frame emitted to the host; 250 ms blink at boot |
| D5 CRC | RB13 | 120 ms pulse on FCS failure |
| D6 TX QUEUE | RB7 | on while a frame is active or queued |

SW2 TEST TX (RB11) is not used in v0.2.0. The transmit delay pot RV2 and
the level switch are not sampled.

## Timing and watchdog

The config word FWDT = 0xFFF9 leaves the watchdog enabled, matching the
stock image. The main loop clears it on every pass (`app_service()`);
the PLL wait loop and bootloader handoff also clear it. No loop in the
firmware waits on a peripheral without a bounded or watchdog-cleared
path. `handle_enter_bootloader()` waits at most 200000 iterations while
clearing the watchdog.

The millisecond tick used for retries, lease, congestion, occupancy and
LED pulses is 58 Timer3 samples (1.0069 ms, about 0.7% slow) for cheap
wrap-safe 16-bit comparisons. The 64-bit clock tick counts Timer3 ticks at
57.604 kHz, so event times and airtime derived from it are accurate.

## File map

| File | Role |
|---|---|
| `firmware/src/main.c` | init order, main loop |
| `firmware/src/board.c/.h` | clock, GPIO/PPS, OC1 PWM, UART1, Timer3, ADC, bootloader entry |
| `firmware/src/app.c/.h` | ISRs, TX/RX state, native host session, queue, events, LEDs |
| `firmware/src/host/wire.c/.h` | COBS, CRC-16/X.25 wire frames, message and key constants |
| `firmware/src/modem/ax25.c/.h` | CRC-16/X.25, AX.25 UI builder, hello frame |
| `firmware/src/modem/il2p.c/.h` | portable IL2P+CRC encoder/decoder, RS, scrambler, Hamming trailer, streaming deframer (not yet wired into v0.2.0 images) |
| `firmware/src/modem/qpsk_tx.c/.h` | fixed-point QPSK TX modulator for modes 9 and 5 with RRC tables |
| `firmware/src/modem/qpsk_rx.c/.h` | fixed-point QPSK RX demodulator and IL2P+CRC deframer for modes 9 and 5 |
| `firmware/src/modem/hdlc.c/.h` | HDLC bit stuffing, flag detection, packed bits |
| `firmware/src/modem/kiss.c/.h` | legacy KISS codec, host tests and WAV generator only |
| `firmware/src/modem/afsk.c/.h` | AFSK modulator, quadrature demodulator, sine table |
| `tests/test_wire.c` | host tests for COBS and wire frame codec |
| `tests/test_il2p.c` | host tests for IL2P+CRC against spec vectors and error cases |
| `tests/test_qpsk_tx.c` | host tests for the fixed-point QPSK TX modulator |
| `tests/test_qpsk_rx.c` | host tests for the fixed-point QPSK RX demodulator |
