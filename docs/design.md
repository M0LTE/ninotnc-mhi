# Firmware design

The firmware is bare-metal XC16 C for the NinoTNC N9600A4r2
(dsPIC33EP256GP502, with a pin-compatible dsPIC33EP512GP502 target
selected by `CHIP=512`), with a portable C99 modem core shared with host
tests. It replaces the stock host interface with MHI (the Modem Host Interface), a
native binary host interface, while keeping the stock bootloader intact.
The MHI protocol is a **standard-track draft with a version 2 baseline, not
yet settled**; its definition is in the modem-host repo (`docs/wire-format.md`, <https://github.com/packet-net/modem-host/blob/main/docs/wire-format.md>), its NinoTNC
profile in `docs/ninotnc-profile.md`, and standard-track direction in
ADR 0007.

## Image families

One mode is compiled per image with `APP_MODE` (set by `MODE=mule`,
`MODE=mode0` through `MODE=mode14` except unsupported `mode6`/`mode13`, or
`MODE=ofdm` on the `make` command line; internal `APP_MODE` equals the
NinoTNC mode number, with the mule using internal 6, modes 1/3 C4FSK and
OFDM using 192):

| Image | Version | Mode | Host datagram | On-air framing |
|---|---|---|---|---|
| mule (default) | 0.4.0 | 1200 baud Bell 202 AFSK AX.25 | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | AX.25 HDLC + FCS |
| mode 0 | 0.4.0 | 9600 baud GFSK AX.25, baseband | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | AX.25 HDLC + FCS, NRZI, G3RUH |
| mode 1 | 0.4.0 | 19200 bit/s C4FSK, 9600 baud, baseband | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | IL2P+CRC, C4FSK |
| mode 2 | 0.4.0 | 9600 baud GFSK IL2P+CRC, baseband | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | IL2P+CRC, GFSK |
| mode 3 | 0.4.0 | 9600 bit/s C4FSK, 4800 baud, baseband | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | IL2P+CRC, C4FSK |
| mode 4 | 0.4.0 | 4800 baud GFSK IL2P+CRC, baseband | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | IL2P+CRC, GFSK |
| mode 5 | 0.4.0 | 3600 bit/s QPSK, 1800 baud, 1650 Hz | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | IL2P+CRC, QPSK |
| mode 7 | 0.4.0 | 1200 baud Bell 202 AFSK IL2P+CRC | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | IL2P+CRC, AFSK |
| mode 8 | 0.4.0 | 300 bit/s BPSK, 300 baud, 1500 Hz | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | IL2P+CRC, BPSK |
| mode 9 | 0.4.0 | 600 bit/s QPSK, 300 baud, 1500 Hz | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | IL2P+CRC, QPSK |
| mode 10 | 0.4.0 | 1200 bit/s BPSK, 1200 baud, 1500 Hz | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | IL2P+CRC, BPSK |
| mode 11 | 0.4.0 | 2400 bit/s QPSK, 1200 baud, 1500 Hz | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | IL2P+CRC, QPSK |
| mode 12 | 0.4.0 | 300 baud 1600/1800 Hz AFSK AX.25 | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | AX.25 HDLC + FCS, NRZI, AFSK |
| mode 14 | 0.4.0 | 300 baud 1600/1800 Hz AFSK IL2P+CRC | opaque datagram; protocol 0 AX.25 frame, non-zero wrapped | IL2P+CRC, AFSK |
| OFDM 256GP (experimental) | 0.6.1 | first-contact format 192; bounded adaptive selection over formats 192-198 (56 carriers, BPSK/QPSK, Z=16 caps) from training SNR and reports/preludes | opaque datagram and protocol carried natively | M0LTE.OfdmFm bounded formats 192-198; adaptive TX 192-198 |
| OFDM 512GP (experimental, offline) | 0.7.2 | same adaptive selection over 192-198; single Z=16/32/48/64 blocks with caps 136/120/104/88/80/72/64 symbols, up to 186 payload bytes and 175 datagram bytes; Tune-item adaptive drive and per-carrier quality; prepared with `CHIP=512 MODE=ofdm`, hardware validation pending | opaque datagram and protocol carried natively | M0LTE.OfdmFm bounded single-block formats 192-198, Z=16/32/48/64 lifting |

Modes 1/3 C4FSK waveform and fixed-point engines are in
`docs/mode-1-3.md`; mode 5/9 waveform, IL2P+CRC and fixed-point QPSK
details are in `docs/mode-5-9.md`; modes 8, 10 and 11 are in
`docs/mode-8-10-11.md`; modes 0, 2, 4 (GFSK) and 7, 12, 14 (AFSK) are in
`docs/mode-0-2-4-7-12-14.md`. Validation results are in `docs/validation.md`.

All images carry the same native host layer, four-slot queue, event
reservation, congestion, cancel, snapshot, close, metadata and bootloader
entry. KISS is not part of the host API; the KISS codec in
`firmware/src/modem/kiss.c/.h` is retained only for host tests, and the
literal idle `C0 0D 37 C0` scanner remains as the bootloader escape.
The level switch is not sampled. RV2 is sampled only by the OFDM image as
its maximum TX format ceiling (0x0109). The mode DIP
switches are reported in metadata but do not select a mode. SW2 (TEST TX)
is unused; the canned `HELLO>CQ` frame is built by `ax25_build_hello()`
in `firmware/src/modem/ax25.c` and used only by host tests and the host
WAV generators, not by the running application.

## Clock and peripherals

| Item | Value |
|---|---|
| Crystal | 7.3728 MHz |
| PLL | PLLFBD = 70 (M = 72), CLKDIV = 0 |
| Fosc / Fcy | 132.72 MHz / 66.36 MHz (66.36 MIPS) |
| UART1 | U1BRG = 287, BRGH = 1: 66.36e6 / (4 * 288) = 57604 baud (+72 ppm) |
| Timer3 period | PR3 = 1151: 1152 cycles = 57.604 kHz (+72 ppm) |
| Advertised clock | `HELLO_ACK.clock_hz` = 57604 ticks/s |
| PWM carrier | OC1 self-timed from Fcy: 66.36 MHz / 256 = 259.2 kHz, 8-bit |
| ADC | 12-bit, AN0/RA0, Timer3 compare trigger, auto-sample |

`main()` initialises clock, GPIO/PPS, PWM, UART1 and Timer3/ADC, calls
`app_init()`, enables interrupts, then loops on `app_service()`:

1. `ClrWdt()`
2. drain up to 128 bytes from the UART RX ring through the wire parser
3. (PSK, C4FSK, AFSK and GFSK images) feed up to 256 ADC samples from the
   RX ring to the active demodulator
4. complete a transmitted burst / queue the `TRANSMITTED` event
5. start the next queued burst
6. emit ready `RECEIVED` events from RX slots
7. complete close handling
8. check the host lease
9. send the next reliable modem event or retry an unacknowledged one
10. update channel-busy/occupancy accounting and LED outputs

The Timer3 ISR runs at 57.6 kHz. It increments the 64-bit modem clock and
the approximate millisecond tick, advances the transmitter sample state
(AFSK, GFSK, C4FSK, QPSK or BPSK), and its period match triggers the ADC
conversion. The ADC ISR runs the AFSK demodulator in the mule, or pushes a
converted sample into a 1024-entry ring in the PSK, C4FSK, AFSK-new and
GFSK images.

## Native host layer

UART1 uses PPS RP38 = U1TX and RP37 = U1RXR, 57600 8N1. Interrupt-driven
rings decouple the main loop from the port:

- RX ring 1024 bytes (U1RX ISR producer, main consumer),
- TX ring 2048 bytes (main producer, U1TX ISR consumer). When starting
  from idle the main loop writes the first queued byte to `U1TXREG` before
  enabling `U1TXIE`, because `U1TXIF` has been cleared at shutdown.

`host/wire.c` implements COBS, frame build/parse, and CRC-16/X.25
framing using `ax25_append_fcs()` and `ax25_check_frame()` from
`modem/ax25.c`. Frame limits are 640 decoded bytes; worst-case COBS
encoding plus delimiters is 645 bytes and the encoded buffer capacity is
648 bytes. One frame is decoded at a time from a stop-and-wait channel,
parsing the 9-byte header and dispatching by message type.

Session and flow control:

- Sequence numbers start at 1 and wrap from 65535 to 1, skipping 0. Each
  direction is stop-and-wait with a 400 ms retransmit timeout. Duplicate
  host frames are re-ACKed without reprocessing.
- The modem buffers one reliable outbound frame awaiting ACK. Responses
  and events are kept in a 4096-byte ring of
  `[type u8][len u16][payload]` records.
- The ring reserves 66 bytes for each accepted datagram's eventual
  `TRANSMITTED` or `DROPPED` outcome. A new reliable host request is left
  unacknowledged (so the host retries) unless the ring has at least 600
  free bytes above the outcome reserve. This prevents a lost response or
  datagram outcome under backpressure.
- `PING`/`PONG` heartbeats and a 5000 ms lease detect a vanished host.
  Lease expiry drops queued work and aborts any transmission without
  events.
- `HELLO` (version 2) carries host max frame and a host feature mask;
  `HELLO_ACK` returns selected version 2, max frame/datagram, clock,
  contract capabilities (`0x070f` for the adaptive OFDM image, `0x070e`
  for the other images), negotiated protocol features (`0x07`:
  metadata, management/config, profile extensions), lease/ACK values and
  names. `HELLO` resets session sequence numbers, queue, address table,
  event ring, RX slots and occupancy, aborts a keyed burst and sends
  `HELLO_ACK`. Configuration (identity and TX timing) persists across
  sessions until reboot. Metadata, config and bootloader requests are
  accepted only when their negotiated feature bit is set.
- Repeated `0x00` delimiters are tolerated. The idle-state legacy scanner
  is active only while idle outside a native frame; from a leading zero
  through its terminating zero the scanner is disabled.
- `CLOSE` drops queued datagrams with `DROPPED(LinkClosed)`, lets a keyed
  burst finish and emit `TRANSMITTED`, queues `CLOSED`, and deactivates
  the session once `CLOSED` is acknowledged. Requests other than `CLOSE`
  are not accepted while closing.

Queue and address semantics:

- `SEND` checks identity first, then datagram size (1..512 bytes), then
  queue/address room. A refused send queues nothing and raises no
  `TRANSMITTED`/`DROPPED`; a `QueueFull` refusal may raise
  `CONGESTION(writable=false)` for a known destination or `Everyone`.
- Four datagram slots are shared by all destinations, plus the burst on
  air. Expedited datagrams go before ordinary ones; FIFO order is 32-bit.
  Accepting the fourth queued datagram raises `CONGESTION(writable=false)`
  for its destination; sends refused while full also mark the destination
  if it is known (or `Everyone`). When a slot frees, each marked address
  gets `CONGESTION(writable=true)`. If the event ring lacks space, the
  main loop retries each undelivered edge while a slot is available.
- Up to eight non-`Everyone` destinations are remembered by the contract
  CRC-32 address key in first-sent order. The first accepted send raises
  one Configured `LINK_STATE`; `SNAPSHOT` returns those entries. Key-only
  and full forms of an address share an entry and events carry the stored
  form first given. `Everyone` is not stored.
- Cancellation removes queued datagrams in FIFO order and queues
  `DROPPED(Cancelled)`; an already keyed burst is unaffected.

Capability bits set in `HELLO_ACK` are `ExactTransmitted`, `Cancel`,
`ChannelBusy`, `Congestion`, `Occupancy` and `ExpeditedFirstSlot`
(mask `0x070e` on the v0.4.0 images). Both OFDM images (v0.6.1 on
256GP and v0.7.2 on 512GP) also set `Adaptive` (mask `0x070f` on
256GP, `0x170f` on 512GP): their format, rate and datagram room vary
per address and `LinkState` reports measured path values. The 512GP
v0.7.2 image also sets `Quality`: `RECEIVED` carries an i16 quality
figure in 0.01 dB units converted from its effective path SNR, and the
receiver keeps a 56-carrier SNR array from the six training symbols
(`m0_rx_carrier_snr_q8`). The adaptation path and quality figure use
`m0_rx_path_snr_q8`, the lower of the aggregate training SNR and the
mean of all 56 per-carrier SNRs, so a narrowband notch can lower the
effective path quality even when strong carriers hold the aggregate up. `ReplyWait`, `PathReport`, `BurstNotDecoded`,
`SenderAddress` and `ReceivingBracket` remain clear on every image; MHI
version 2 does not define wire messages for `PathReport` or
`BurstNotDecoded` events, so the OFDM image does not advertise them. Lifetime, metadata and management/config
are not capability bits: lifetime is mandatory host-adapter/session
behaviour, while metadata and config are protocol feature bits in
`protocol_features`. All generic payload layouts are in the MHI wire
protocol (`packet-net/modem-host`, `docs/wire-format.md`); NinoTNC-specific
keys and profile values are in `docs/ninotnc-profile.md`.

Payload handling in v2: `SEND` stores the host `protocol` byte with the
queued datagram and the mode layer carries it end to end. NinoTNC
stock-compatible mode profiles keep protocol 0 (`Ax25Frame`) as the
unmodified AX.25-shaped payload; any non-zero protocol is wrapped as
`0xFF`, protocol byte, opaque datagram and unwrapped by a receiving
NinoTNC v0.4.0 mode layer. This profile wrapper preserves the protocol
byte without changing stock interoperability for protocol 0.

Lifetime in v2: `CLOSE` drops queued datagrams with `LinkClosed`, lets an
active burst finish with `Transmitted`, then raises `Closed`. A new
`HELLO` or lease expiry clears old modem session state as a clean
reconnect; the host library tracks accepted datagrams, emits
`Dropped(LinkClosed)` for outstanding ones and raises `Closed` before a
new handshake, on disconnect or on bootloader entry. The wire
`HELLO`/lease reset itself does not deliver old-session events (ADR 0007
host-adapter obligation).

### TX timing configuration

Three settings are stored in RAM across sessions until reboot, set by the
reliable `SET_CONFIG` request and readable in metadata:

| Setting | Metadata | Mule default | Single-mode v0.4.0 default | Meaning |
|---|---|---|---|---|
| `tx_keyup_ms` | 0x0300 | 300 ms | 0 ms | silent keyed PTT lead before audio |
| `tx_preamble_ms` | 0x0301 | unsupported | 50 ms | NinoTNC preamble TXDELAY (mode-specific bits/flags) |
| `tx_tail_ms` | 0x0302 | 20 ms | 20 ms | PTT hold after audio ends |

For QPSK PSK modes (5, 9, 11) the effective preamble bits are computed
with integer division: `bits = floor(tx_preamble_ms * bit_rate / 1000)`;
if `bits` is below 32 it is set to 32; if odd it is incremented by one.
For BPSK modes (8, 10) `bits = max(24, floor(tx_preamble_ms * bit_rate /
1000))` with no parity rounding, matching pdn's BPSK framing. For C4FSK
modes (3, 1), `bytes = max(symbol_rate / 50 / 4, floor(tx_preamble_ms *
bit_rate / 1000 / 8))` and `bits = bytes * 8`, matching pdn's
`C4fskModem`. For AFSK/GFSK modes, mode 7 and mode 14 use
`bits = max(16, floor(tx_preamble_ms * 1200 / 1000))` and
`max(16, floor(tx_preamble_ms * 300 / 1000))`; modes 2 and 4 use
`max(16, floor(tx_preamble_ms * baud / 1000))`; mode 0 sends
`max(2, floor(tx_preamble_ms * 9600 / 8000))` HDLC opening flags
(reported as `flags * 8` bits); mode 12 sends
`max(8, floor(tx_preamble_ms * 300 / 1000) - 16)` training zeros plus
two opening flags (reported as training + 16 bits), as documented in
`docs/mode-0-2-4-7-12-14.md`. The result is reported read-only at
`0x0303` (default 50 ms gives 32 bits / 53.3 ms mode 9, 180 bits / 50 ms
mode 5, 120 bits / 50 ms mode 11, 24 bits / 80 ms mode 8, 60 bits /
50 ms mode 10, 480 bits / 50 ms mode 3, 960 bits / 50 ms mode 1, 60 bits
mode 7, 480 bits modes 0 and 2, 240 bits mode 4, 24 bits mode 12 and
16 bits mode 14). Values are 0..2550 ms.
A `SET_CONFIG` request is atomic:
all items are validated before any are applied. `SEND` deliberately has
no timing fields, and host retry/reply timing stays driven by
`TRANSMITTED` and channel events, not by a host-known lead-in.
`SEND_RESPONSE` acceptance does not pre-compute the preamble plus
datagram bit length against the 768-byte bit buffer; such a datagram is
dropped with `NoLongerFits` at kickoff if packing fails.

Key-up lead and `tx_tail_ms` are not audio airtime. The transmitter is
keyed for key-up plus audio plus `tx_tail_ms`; own `CHANNEL_BUSY` and
occupancy remain asserted for the longer of that PTT tail and the fixed
100 ms own-busy tail after `TRANSMITTED`. The `TRANSMITTED` event is
raised at the last audio sample; the PTT tail runs afterwards before
`TX_IDLE` and the next burst can key. A `SEND` accepted under a very
large `tx_preamble_ms` can still later fail bit-buffer packing at
kickoff for a long datagram and be dropped with `NoLongerFits`; see the
C4FSK, PSK and GFSK/AFSK mode sections.

### Host payload boundary and OFDM-FM direction

The host-facing interface is payload-agnostic: host datagrams are
opaque bytes, `LinkAddress` values are opaque, and the
`LinkProtocol`/protocol byte is carried unchanged without modem parsing
or filtering. v0.4.0 implements this through the host queue and mode
boundary. The NinoTNC stock-compatible mode profiles still carry
AX.25-shaped payloads for protocol 0 (`Ax25Frame`: AX.25 HDLC/FCS for the
mule, modes 0 and 12 AX.25 HDLC/FCS, IL2P+CRC carrying a whole AX.25
frame for modes 1, 2, 3, 4, 5, 7, 8, 9, 10, 11 and 14); non-zero
protocols use the NinoTNC profile's `0xFF`, protocol, datagram wrapper
and are unwrapped on receive. That wrapper is a mode-profile detail, not
a host-layer AX.25 assumption. A future OFDM-FM mode must not inherit
AX.25 coupling: its host interface accepts opaque datagrams and carries
the protocol byte natively, with OFDM framing/coding owned by the mode
layer. ADR 0006 and `docs/ofdm-fm-subset-plan.md` define the
reduced-subset plan and gates; see also the timing mapping below.

### OFDM-FM timing mapping

For a future adaptive OFDM-FM image, `tx_keyup_ms` and `tx_tail_ms` stay
common radio/audio-chain settings. The NinoTNC `tx_preamble_ms`
millisecond-to-all-zero-bits formula must not be imposed on OFDM-FM:
each OFDM-FM burst format owns its acquisition preamble, openings, header
and sync structure. Report the actual burst preamble/header duration
through metadata or link state; if extra guard time is needed for a
radio, use the key-up lead (or a future separate minimum-lead extension),
not a host-chosen fixed preamble substituted for the format's header.

### OFDM-FM adaptive format selection (v0.6.1 on 256GP, v0.7.2 on 512GP)

The OFDM image keeps a small learned peer table (`m0_adapt.c`) keyed
by 6-bit station number and host link-address CRC-32 key, learning the
key from the From item of each decoded burst. The receiver estimates a
linear SNR in Q8 from the variance of the six training symbols about
their per-carrier channel estimate (computed in the existing channel
finalization pass) and recommends formats 192-198 using fixed
thresholds, immediate step-down and a one-rung failure cap cleared by
two good bursts; faster rises wait for a second burst after the first
three measurements. The sender chooses the format per destination from
the last report or prelude recommendation, ages it one rung per 30 s
with two-rung caution when only its own measurement exists, asks for
reports with the prelude `report_wanted` flag, and falls back toward
192 after silences. Failed data bursts whose header was read invoke a
failure callback and queue a failed report; decoded bursts addressed to
this station with `report_wanted` or a recommendation drop queue a
report. Reports and data preludes use the standard M0LTE header/payload
fields already in `m0_ofdm.c`.

On the host identity the station picks a random 6-bit number unseen as a
sender in the last ten minutes and a nonzero 32-bit station id, and picks
a new number/id at once on hearing its number used by another station or
a Clash naming its number and id. Identification bursts carry the
callsign, capability word and Station id item; a changed id on a known
number resets that peer, marks its host addresses Gone and schedules a
delayed Clash identification item (0..10 s) unless cancelled by a heard
Clash for the same number. Identification bursts are due before a
host-data or announcement transmission when never sent or after 15
minutes; a report that ends queues a due identification after it.
Broadcast bursts whose For key matches a host address the host has sent
from queue an announcement data burst (no datagrams, From run count 0)
to the sender station, riding the chosen format and prelude.
Unknown destinations use the first-contact to-everyone plus For-item
burst at format 192.

Query state per peer: a data burst with `report_wanted` waits 3 s plus
twice its airtime for any header from that neighbour, then owes a query
report header (recommendation or 192, `report_wanted` set), repeated
after 2, 4, 8, 16, 32 and 60 s with up to 1 s spread until answered or
given up after the sixth; host datagrams to that station are held while a
query is owed or outstanding. Internal reports, identifications and
announcements bypass the host queue and emit no `TRANSMITTED` event.
Host datagrams to a known station use a to-one burst with the selected
format and prelude, clamped to the RV2 maximum format ceiling (0x0109);
`TRANSMITTED` carries the actual chosen format and raw wire rate
(1273 bit/s BPSK, 2545 bit/s QPSK), while metadata describes adaptive
192-198 and `max_datagram` 31.

Host adaptive contract: `Adaptive` is set for the OFDM image, with real
per-address `LinkState` updates and `SNAPSHOT` entries. An address not
yet located has `located=false`, no format or rate, FirstContact
knowledge, the to-everyone For room (23 datagram bytes, 25 burst bytes
on 256GP; 169/171 on 512GP) and no path state unless it was forgotten
after peer expiry or an id change (Gone, PathState Gone). A located
address reports the selected format and raw rate, datagram and burst
rooms for that format's maximum symbols (256GP examples 27/29 at format
192 and 31/33 at format 195; 512GP 171/173 at format 192 and 159/161 at
format 195), knowledge OwnEstimate or Report with the age of the
measurement, the recommended rate last told to the peer when one exists,
and path state Up, BeingQueried while a query is owed or in flight, or
Gone after a give-up until that station is heard again. Room changes
drive `SEND` `TooLarge` checks per destination: on 256GP 23 bytes for an
unlocated address, 29 to Everyone and up to 31 to a located peer at
format 195; on 512GP 169 for an unlocated For burst, 175 to Everyone,
and up to 171 to a located peer at format 192. The metadata
`max_datagram` and `HELLO_ACK` limit are 31 on 256GP and 175 on 512GP.
MHI `ReplyWait`, `PathReport` and `BurstNotDecoded` capabilities stay
clear because those v2 events or measured turn-round figures are not
implemented; no adaptive event is emitted for a value that did not come
from real traffic. RV2 on AN1 is sampled through short ADC channel
switches only while transmitting or idle-quiet, with discarded settling
samples, eight-sample averaging and band hysteresis.

OFDM CFO and capacity: the receiver's cyclic-prefix search keeps the
complex quarter-wave correlation, gates attempts with a four-sample
above-threshold run and estimates the fractional carrier offset across
512 samples. The first training-symbol matched filter is the cheap
coherent gate for small offsets; on failure, a strong cyclic-prefix
candidate is derotated by the fractional estimate and its 132-point
product is split into 12 equal chunks whose 12-point DFT recovers the
coherent training correlation for integer FFT bin shifts -5..5. This
extends acquisition through about +/-125 Hz (host fixtures and sweep
through +/-120 Hz, and hardware injections at +100 and -120 Hz), with
the same phase-step tracking for header and payload. In each payload symbol the receiver fits a common residual phase and a
linear timing slope from hard decisions, applies an affine correction to
the LLRs, and moves the FFT window by an integer timing shift when needed.
The common phase estimate is fed back into the carrier rotator after the
timing-window rotation so residual phase error cannot accumulate towards
the +/-90 degree BPSK ambiguity point over long bursts; the host test
suite includes a phase-ramped noisy format-192 burst that fails without
this feedback. The bounded Z=16
formats remain single-block: formats 192-198 at their maximum symbols
already use up to 384 information bits (the next +4 symbols needs a Z=32
lifting, doubling the 7728-byte check-message array to 15456 bytes and
adding larger LLR and permutation buffers), which does not fit the 32 KB
part alongside the host rings and 3538-byte stack headroom. Multi-block
or longer bursts therefore remain out of scope for this image, while the
host-visible datagram capacity to a located peer is raised from 23 to 31
bytes (format 195, 24 symbols, 44 payload bytes).

512GP extended single-block extension (v0.7.2, offline): the 512GP OFDM build uses
`firmware/src/modem/m0_ofdm_z32.c` with the extended per-format table
(caps 136/120/104/88/80/72/64 symbols) and selects Z=16 up to 384
information bits, Z=32 up to 768, Z=48 up to 1152 and Z=64 up to 1536,
matching M0LTE.OfdmFm `LinkLdpcTables.SelectLifting`. All formats stay
single-block; for Z=48 and Z=64 the payload check messages are packed as
signed four-bit nibbles scaled by 16 into the existing 16192-byte check
buffer instead of int8 bytes. Maximum payload is 186 bytes (format 192);
located datagram room is 171 bytes at format 192 (159 at format 195),
to-everyone room is 175 bytes without For (169 with For), and
`APP_MAX_DATAGRAM`/`MAX_DATAGRAM`/`HELLO_ACK` are 175. `CHIP=256` compiles
the Z=16 `m0_ofdm.c` with the original tables and caps; both receivers
use the same per-symbol common-phase feedback.

The 512GP build has 48 KB RAM but only 28 KB directly addressable
(0x1000..0x7FFF) with the normal data model; the rest is EDS paged. The
OFDM work union is 29442 bytes, so it carries an allocation-only `eds`
attribute and the linker may place it across 0x8000..0xD000.
`board_init_clock()` sets `DSRPAG = DSWPAG = 1` once before any
work-union access, mapping the upper 32 KB window to the upper RAM page.
Because the build still uses `-mconst-in-data` for small app constants,
the OFDM read-only tables are declared `space(prog)` in `m0_prog.h` and
read through table-read helpers built on `__builtin_tblpage`,
`__builtin_tbloffset`, `__builtin_tblrdl` and `__builtin_tblrdlb`, with
the table page set per access and no PSV upper-window conflict. The linker map is 45142 bytes of data memory use and 4010
bytes of stack headroom. The 512GP OFDM boot phase uses the stock v4.44
bootloader at PC `0x054400` and `CHIP=512`.

The payload LDPC decoder is capped at eight iterations and runs as
check-row slices: the last payload symbol enters a decode state,
`m0_rx_service()` advances eight rows per main-loop call, and the ADC
ring is drained while the decode is pending. On the sim30
dsPIC33EP512GP502 layout the first eight-row slice measures 14.11 ms for
Z=32 and 26.29 ms for Z=64 against the 85.3 ms 1024-entry 12 kHz ring;
the capped worst-case bad block is 288.3 ms (Z=32) or 700.2 ms (Z=64)
in total rather than blocking the ring. The tiny Z=9 header decoder keeps
its 30-iteration limit.

The 512GP image carries capability word revision 0 in report-wanted
data preludes and tuning bit 1 (`0x0002`) in identification bursts, and
a six-byte Transmit item in identification, announcements and to-one
data bursts when it fits without displacing a datagram: band 6 (1.5 kHz)
is marked usable to total drive 9 dB (the formats' 6 dB drive plus 3 dB
of adaptive offset), all other bands not used, and the calibrated
deviation is unknown. Received Transmit items are parsed and retained
per peer. The channel finalization pass keeps per-carrier linear SNR
values for all 56 carriers (`m0_rx_carrier_snr_q8`) and derives the
effective path SNR (`m0_rx_path_snr_q8`, lower of aggregate and carrier
mean) used by adaptation and MHI RECEIVED quality (`0.01 dB`, `Quality`
capability `0x170f`).

Adaptive drive on 512GP implements the M0LTE Tune item (tag 6, one
byte: low nibble used offset 0..3, high nibble advice 0..3, 4..7 for
same advice with no trials, or 15 none): the receiver derives advice 0
after first decoding data addressed to it, pairs a trial at advice+1
with the following decoded burst at the advised offset using opening
path SNR in 0.01 dB, raises after two gains of at least 0.5 dB up to the
peer's announced band-6 total-drive limit, bars an offset after two
misses for 10 minutes doubling to 24 hours, and takes one decibel back
on an opening-healthy failure within five bursts of a rise. The sender
tries a trial after the format has held ten bursts at pace one in four
for the first twenty then one in twenty, only after receiving advice and
within an eight-symbol no-datagram trial burst (formats 196-198 fit;
lower formats fall back to the advised burst), backs off Tune items
after three unanswered offers (60 s doubling to one hour), and bars a
drive after sixteen unraised trials. Offset 0 remains byte-identical to
the original renderer. Offsets 1..3 apply a bounded one-pass per-symbol
clip at the 1410-unit peak limit, scaled forward FFT, keep the 56 occupied
carrier bins, scaled inverse FFT and cyclic-prefix copy, then a fixed
conservative Q15 peak scale; the reference renderer uses four passes on
a prebuilt buffer, while the single pass keeps the sim30 TX symbol under
the 44 ms real-time budget. Multi-block bursts and MHI v2 PathReport or
BurstNotDecoded events remain out of scope for this image.
## Mule: 1200 baud AFSK AX.25 (v0.4.0)

TX path: `tx_kickoff()` takes the next queue slot, appends the two
CRC-16/X.25 FCS bytes, and calls `hdlc_encode()` to emit 16 opening
`0x7E` flags, the bit-stuffed frame (zero after five 1 bits) and two
closing flags into a 768-byte bit buffer. It then releases the queue
slot, resets the DDS, waits `tx_keyup_ms` samples with PWM at mid-scale
and PTT high, transmits each bit at 48 samples per bit using 32-bit
phase accumulators into a 256-entry signed sine table with NRZI tone
changes (`mark 1200 Hz`, `space 2200 Hz`), and holds PTT for
`tx_tail_ms` before dropping it. PWM is
`pwm_duty_scaled(sample, 32252)` on RB10 (the +/-127 sine table mapped to
the common +/-125-count peak deviation around `BOARD_PWM_MID` = 128) and
passes through the stock 4th-order 8.16 kHz Bessel filter. There is no
CSMA.

The audio start and end ticks are captured around the bit stream; the
main loop raises `TRANSMITTED` when `TX_BITS` ends (during `TX_TAIL`)
with end tick and airtime = packed bit samples. If the event ring cannot
accept the outcome yet, the completed burst is held and retried.

RX path: Timer3 period match triggers the ADC on AN0. `_AD1Interrupt`
runs the integer AFSK demodulator:

1. DC tracker `dc += (sample - dc) >> 7`, `y = sample - dc`.
2. Quadrature mixers at 1200 Hz and 2200 Hz with two 32-bit phase
   accumulators (cos from sine index + 64).
3. Four 48-sample boxcar correlators for I/Q at both tones (nulls every
   1200 Hz offset from each local oscillator; the 3400 Hz image of a
   1200 Hz tone is nulled in the 2200 Hz correlator), giving about 21 dB
   rejection of the opposite tone.
4. Energy comparison chooses mark or space; smoothed total energy feeds
   DCD.
5. A DPLL resets its 0..47 counter on tone changes and samples at
   position 24; HDLC transitions at least every six bits keep lock.
6. NRZI decoding and `hdlc_rx_bit()` flag detection/de-stuffing write into
   one of four 516-byte RX slots (or scratch if all are full).

The main loop validates the FCS on each 3..516 byte frame, strips the FCS
and optional two-byte protocol wrapper, and queues a `RECEIVED` event
for a datagram of 1..512 bytes. HDLC waits for the final zero of the
closing flag to distinguish it from an abort. Only complete data bytes
count against the buffer limit. If the event ring has no room above the
outcome reserve, the slot is retained and retried. After a completed
frame the ISR rebinds the HDLC buffer with `hdlc_rx_rebind()`, preserving
flag state so back-to-back frames can share a closing/opening flag.
Valid frames pulse the PKT LED; bad FCS increments the error counter and
pulses CRC. Host simulation (`make host-test`) runs the identical C code
with random frames, 6 dB SNR, +/-500 ppm clock error, +/-50 Hz tone offset
and +/-300 count DC offset; `make wav direwolf-test` independently
decodes the generated AFSK hello WAV with Dire Wolf.

## C4FSK images: modes 3 and 1 (v0.4.0)

C4FSK images use the same host layer, queue, IL2P+CRC and timing
configuration, with fixed-point 4-level FSK instead of PSK.
`docs/mode-1-3.md` defines the waveform, preamble, sync, receiver and
limits; the firmware integration is:

TX:

1. `tx_kickoff()` takes the host datagram (with the 2-byte profile protocol
   wrapper when `protocol != 0`) and encodes it with
   `il2p_encode_frame()`, as for PSK.
2. `c4fsk_tx_pack_stream()` fills the 768-byte `g_tx_bits` buffer with
   `0x77` preamble bytes for `tx_preamble_ms`, the 4-byte sync
   `5D 57 DF 7F`, and IL2P wire bytes. `c4fsk_tx_init()` initialises the
   sample and symbol counters. At the 50 ms default the hello stream is
   126 bytes / 504 symbols in mode 3 and 186 bytes / 744 symbols in mode 1.
   The shared buffer makes long full-size frames fail packing at large
   preambles (first failing settings: 155 ms mode 3 and 78 ms mode 1 for
   protocol 0; 154 ms and 77 ms with the profile wrapper), dropped with
   `NoLongerFits` at kickoff.
3. The Timer3 ISR calls `c4fsk_tx_next()` each tick. It uses a
   division-free sample/byte counter, a symmetric 57-tap FIR with 16x16
   products and the pulse-shaping table for the selected mode, then maps
   the sample through `pwm_duty_scaled(sample, 128)`. The engine emits
   `symbols * samples_per_symbol + 57` samples (57-zero FIR flush);
   `TRANSMITTED` airtime is that sample count (6105 ticks mode 3, 4521
   ticks mode 1 for the hello burst).
4. `TX_TAIL` holds PTT for `tx_tail_ms` after the last sample.

RX:

1. The ADC ISR pushes converted samples into the same 1024-entry ring used
   by PSK. `service_c4fsk_rx()` feeds up to 256 samples per pass to
   `c4fsk_rx_push_sample()`.
2. `c4fsk_rx.c` runs the 57-tap receive low-pass, 20 ms energy gate, single
   timing-phase interpolator, peak/decision-directed envelope tracker,
   5-tap decision-directed NLMS equaliser and shared IL2P deframer. C4FSK
   images compile `il2p.c` with `-DIL2P_SYNC_WORD=0x57DF7FUL`; PSK images
   keep the IL2P default sync and byte-identical builds.
3. The shared `psk_rx_frame_cb()` copies decoded whole AX.25 frames into RX
   slots; `service_rx_frames()` unwraps non-zero-protocol profiles and
   emits `RECEIVED`. RS/CRC/format failures increment the error counter and
   pulse the CRC LED.
4. The energy gate's `energy_busy` drives DCD, `CHANNEL_BUSY`, occupancy
   and the DCD LED; the receiver has no carrier-offset tracker, so C4FSK
   metadata omits `0x0200 rx_freq_offset`.
5. Metadata reports mode parameters (format/mode 3 or 1, rates, carrier 0,
   bandwidth limit 10000 or 20000 Hz), timing settings at
   `0x0300..0x0303`, and 21 items total (the shared set plus
   `tx_preamble_ms` and `tx_preamble_bits`). Tests, host WAV generation and
   pdn fixtures are covered by `tests/test_c4fsk.c`, `tools/gen_c4fsk_wav.c`
   and `tools/c4fsk_rx_decode.c`.

## PSK images: modes 5, 8, 9, 10 and 11 (v0.4.0)

PSK images use the same host layer, queue and timing configuration, but
replace the AFSK/HDLC modem with IL2P+CRC and fixed-point PSK. Modes 5
and 9 use QPSK; modes 8 and 10 use BPSK; mode 11 uses 1200-baud QPSK.
`docs/mode-5-9.md` and `docs/mode-8-10-11.md` define the waveforms,
IL2P framing and fixed-point engines; the firmware integration is:

TX:

1. `tx_kickoff()` takes the host datagram (with the 2-byte profile protocol
   wrapper when `protocol != 0`) and encodes it with
   `il2p_encode_frame()` (Type 0 header, RESERVED/max-FEC bit set, RS
   parity blocks, Hamming-encoded CRC-16/X.25 trailer).
2. `qpsk_tx_pack_frame_bits()` (QPSK modes) or
   `bpsk_tx_pack_frame_bits()` (BPSK modes) builds the bit stream:
   all-zero preamble from `tx_preamble_ms`, 24-bit sync `0xF15E48`, IL2P
   wire bytes, MSB first, into the 768-byte `g_tx_bits` buffer (6144
   bits). At the 50 ms default a 512-byte mode 5 frame needs 605 bytes
   (586 bytes mode 9; the BPSK frames use the same wire length with the
   BPSK preamble rules). The buffer is fixed, so a sufficiently large
   `tx_preamble_ms` makes packing fail at kickoff for a long datagram and
   the datagram is dropped with `NoLongerFits`: for a full 512-byte
   protocol-0 frame the first failing settings are 414 ms mode 5, 2482 ms
   mode 9, 1241 ms mode 10 and 621 ms mode 11; a non-zero protocol adds
   the 2-byte profile wrapper, first failing at 410 ms mode 5, 2455 ms
   mode 9, 1228 ms mode 10 and 614 ms mode 11. Mode 8 fits all configured
   preambles up to 2550 ms.
3. `qpsk_tx_init()` (QPSK) or `bpsk_tx_init()` (BPSK) loads the modulator
   state and maps its int16 output to PWM with
   `pwm_duty_scaled(sample, 156)`, putting the worst-case 0.8-full-scale
   shaped envelope (26214 counts) at the common +/-125 peak deviation.
   After the configured silent `tx_keyup_ms` lead, the Timer3 ISR calls
   `qpsk_tx_next()` or `bpsk_tx_next()` once per 57.604 kHz tick.
   `TX_TAIL` holds PTT for `tx_tail_ms`.
4. `TRANSMITTED` is raised at the last audio sample; airtime ticks equal
   the engine's sample count (QPSK includes the flushed 16-symbol RRC
   tail; BPSK emits exactly `nbits * samples_per_symbol`).

RX:

1. The ADC ISR converts the 12-bit sample to signed audio
   `(ADC1BUF0 - 2048) << 4` and pushes it into `g_psk_adc_ring`
   (1024 samples; new samples are dropped if the main loop falls behind).
2. `service_psk_rx()` feeds up to 256 samples per pass to
   `qpsk_rx_push_sample()`. The shared receiver supports QPSK modes 5, 9
   and 11 and BPSK modes 8 and 10, produces IL2P bits, runs the shared
   streaming deframer and calls back with whole AX.25 frames without FCS.
3. The callback copies each frame into a free RX slot. `service_rx_frames()`
   unwraps a non-zero-protocol profile header when present and emits
   `RECEIVED` with the protocol byte and opaque payload (or the stock
   protocol-0 AX.25-shaped frame); event-ring backpressure retains slots.
   RS/CRC/format failure counters pulse the CRC LED and increment the
   error counter.
4. DCD from the receiver drives the DCD LED and `CHANNEL_BUSY`; DCD or
   in-band energy drives occupancy `unreadable`. This avoids energy
   detector chatter on idle noise producing busy-edge floods.
5. Metadata reports mode parameters (format 5, 8, 9, 10 or 11, rates,
   carrier, occupied bandwidth limit), tracked RX carrier offset at
   `0x0200` in 0.01 Hz units, and TX timing settings at `0x0300..0x0303`.

## GFSK and AFSK images: modes 0, 2, 4, 7, 12 and 14 (v0.4.0)

These six single-mode images use the same host layer, queue, metadata,
config, RX slots and bootloader entry as the other v0.4.0 images, with
mode-layer fixed-point GFSK and AFSK engines. The waveform and engine
detail is in `docs/mode-0-2-4-7-12-14.md`; the integration is:

TX:

1. `tx_kickoff()` wraps a non-zero protocol with the 2-byte `0xFF,
   protocol` profile header as for the other stock-compatible modes.
   AX.25 modes 0 and 12 append FCS through `ax25_append_fcs()` and pack
   HDLC (flags/stuffing/NRZI; mode 0 also G3RUH scrambles) with
   `gfsk_tx_pack_hdlc_bits()` or `afsk_tx_pack_hdlc_bits()`. IL2P modes
   2, 4, 7 and 14 encode with `il2p_encode_frame()` and pack preamble,
   sync and wire bits with the GFSK or AFSK helper.
2. `gfsk_tx_init()` or `afsk_tx_init()` loads the modulator state. The
   Timer3 ISR calls `gfsk_tx_next()` (57-tap shaping FIR, 57-zero flush)
   or `afsk_tx_next()` (mode 7 Q15 sine synthesis; modes 12/14 complex
   baseband FIR plus 16-phase polyphase interpolation and 1700 Hz
   carrier mix) once per tick and maps samples to PWM with gain 156
   (mode 7 uses gain 125 for its full-scale sine).
3. Packing failure or an insufficient 768-byte `g_tx_bits` capacity
   drops the queued datagram with `NoLongerFits` at kickoff; successful
   bursts release the queue slot before keying and raise `TRANSMITTED`
   with the sample-derived airtime as usual.

RX:

1. The ADC ISR converts to signed audio and pushes into the shared
   1024-entry ring. `service_gfsk_rx()` or `service_afsk_rx()` feeds up
   to 256 samples per main-loop pass to `gfsk_rx_push_sample()` or
   `afsk_rx_push_sample()`.
2. GFSK modes filter at 57 taps, interpolate 9600 baud 2x, envelope
   slice, DPLL at 12 points/symbol, then descramble/NRZI/HDLC (mode 0)
   or IL2P+CRC (modes 2/4). New AFSK modes use the 1200 baud correlator
   (mode 7) or the 300 baud complex CIC/FIR/discriminator with 12
   samples/symbol (modes 12/14). Modes 0 and 12 reserve 516 bytes
   for a 512-byte datagram, optional two-byte wrapper and two-byte FCS.
   The frame callback passes up to 514 bytes after FCS removal.
3. The receiver's energy gate supplies DCD/energy busy for channel
   status, `CHANNEL_BUSY` and occupancy. RS/CRC/format failures use the
   same error counter and CRC LED path as the other modes. All six emit
   21 metadata items (no `rx_freq_offset`) and accept `tx_keyup_ms`,
   `tx_preamble_ms` and `tx_tail_ms`.

## Bootloader escape and handoff

The linker reserves the stock bootloader and configuration region from
PC `0x029400` on 256GP or `0x054400` on 512GP. Both targets support
two entry paths.

- Native: reliable `ENTER_BOOTLOADER` (0x2b, empty payload). The firmware
  emits the transport ACK, waits for the UART TX ring and shift register
  to drain (`TRMT`) while clearing the watchdog, then calls
  `board_enter_stock_bootloader()`.
- Legacy recovery: while idle outside a native frame, `host_rx_byte()`
  scans non-zero bytes for literal `C0 0D 37 C0`. Native frames start and
  end with `0x00`, and COBS output contains no zero, so the scanner never
  sees frame payload bytes. A match calls the same handoff. Stock
  `flashtnc.py` GETALL/R probes are ignored harmlessly.

`board_enter_stock_bootloader()` disables GIE, Timer3, ADC and UART
interrupts, drops PTT and LEDs, returns OC1 to mid-scale, clears the
watchdog, loads `w0 = 0x2000`, and calls the target's bootloader entry.
The bootloader then answers `K`, accepts
`V` (returns `d` for 256GP or `D` for 512GP), Intel HEX lines and `R` reset. The native
flasher uses this path, and falls back to probing `V` if the bootloader's
ready `K` is missed. See `docs/bootloader.md`.

## LEDs and controls

| LED | Pin | Behaviour |
|---|---|---|
| D1 TX | PTT net (RB0) | on whenever PTT is keyed |
| D3 DCD | RB14 | on for receiver carrier detect; in OFDM on for locked search state or in-band energy above the busy floor |
| D4 PKT | RB12 | 80 ms pulse on each valid received frame emitted to the host (OFDM: double pulse for decoded report, identification or announcement); 250 ms blink at boot |
| D5 CRC | RB13 | 120 ms pulse on AFSK FCS failure or PSK/C4FSK/AFSK/GFSK IL2P RS/CRC/format failure; in OFDM header/payload decode failure, with a second pulse after a failure report is queued |
| D6 TX QUEUE | RB7 | on while a frame is active or queued; OFDM blinks at 2 Hz while a report/query/announcement is held |

SW1 MODE is read only for metadata `0x0202`; SW2 TEST TX is unused; the
level switch is not sampled. RV2 is sampled only in the OFDM image as the
maximum TX format ceiling (seven bands 192..198, averaged and
hysteretic; reported at `0x0109`).

## Timing and watchdog

Config word FWDT = 0xFFF9 leaves the watchdog enabled. The main loop
clears it every pass; the PLL wait and bootloader handoff clear it while
waiting. All other loops are bounded by sample counts, message lengths or
buffers. `handle_enter_bootloader()` waits for the UART drain with
`ClrWdt()`.

The millisecond tick used for retries, lease, occupancy, own-busy tail
and LED pulses is 58 Timer3 samples (1.0069 ms, about 0.7% slow) for cheap
wrap-safe 16-bit comparisons. The main loop checks the lease before
dispatching work. It polls each LED and own-busy pulse every pass,
including during transmission. Equal start and end ticks mark a disarmed
pulse. An end tick of zero is valid, and an expired pulse stays disarmed
through subsequent wraps. The
64-bit modem clock counts Timer3 ticks at 57.604 kHz; event timestamps
and airtime use it.

## File map

| File | Role |
|---|---|
| `firmware/src/main.c` | init order, main loop |
| `firmware/src/board.c/.h` | clock, GPIO/PPS, OC1 PWM, UART1, Timer3, ADC, bootloader entry |
| `firmware/src/app.c/.h` | ISRs, TX/RX integration, native host session, queue, events, config, LEDs |
| `firmware/src/host/wire.c/.h` | COBS, CRC-16/X.25 wire frames, message and metadata key constants |
| `firmware/src/modem/ax25.c/.h` | CRC-16/X.25, AX.25 UI builder, hello frame |
| `firmware/src/modem/hdlc.c/.h` | HDLC bit stuffing, flag detection, packed bits, buffer rebind |
| `firmware/src/modem/afsk.c/.h` | mule Bell 202 AFSK modulator, quadrature demodulator, sine table |
| `firmware/src/modem/afsk_tx.c/.h`, `afsk_rx.c/.h`, `afsk_tables.inc` | fixed-point modes 7/12/14 AFSK TX/RX, mode 7 correlator, linear-phase 300 baud TX/RX front end, tables |
| `firmware/src/modem/gfsk_tx.c/.h`, `gfsk_rx.c/.h`, `gfsk_tables.inc` | fixed-point modes 0/2/4 GFSK TX/RX, G3RUH/NRZI/HDLC and IL2P integration, 57-tap low-pass tables |
| `firmware/src/modem/kiss.c/.h` | legacy KISS codec retained for host tests only |
| `firmware/src/modem/il2p.c/.h` | portable IL2P+CRC encoder/decoder, RS, scrambler, Hamming trailer, streaming deframer |
| `firmware/src/modem/ofdm.c/.h`, `ofdm_tables.inc`, `m0_ofdm.c/.h` (256GP), `m0_ofdm_z32.c` (512GP), `m0_adapt.c/.h`, `m0_format_table.inc`, `m0_format_table_z32.inc`, `m0_header_*.inc`, `m0_payload_base_tables.inc`, `m0_payload_base_tables_z32.inc`, `m0_prog.h` | fixed-point 512-point Q15 FFT plus M0LTE.OfdmFm bounded formats 192-198 OFDM-FM codec (56 carriers; BPSK 192-197, QPSK 198; 256GP Z=16 caps 32/28/24/24/20/16/16; 512GP single-block Z=16/32/48/64 caps 136/120/104/88/80/72/64; runtime shortening, info-position and interleaver/permutation generation from the shared LDPC base tables; header/payload LDPC, scrambler, CRC, complex cyclic-prefix timing search, carrier-offset tracking, training-SNR measurement, streaming TX/RX, report/prelude/identification/failure callbacks, Tune-item adaptive drive with bounded clip-filter rendering) and bounded adaptive format-selection rules; integrated in the experimental `MODE=ofdm` v0.6.1 256GP image and the offline-prepared `CHIP=512 MODE=ofdm` v0.7.2 512GP image with first-contact format 192 and adaptive TX over 192-198 |
| `firmware/src/modem/c4fsk_tx.c/.h`, `c4fsk_tables.inc` | fixed-point C4FSK TX modulator for modes 3 and 1, 57-tap shaping tables |
| `firmware/src/modem/c4fsk_rx.c/.h` | fixed-point C4FSK RX for modes 3 and 1, energy gate, envelope tracker, NLMS equaliser and IL2P integration |
| `firmware/src/modem/qpsk_tx.c/.h`, `qpsk_tx_tables.inc` | fixed-point QPSK TX modulator for modes 5, 9 and 11, RRC and carrier tables |
| `firmware/src/modem/bpsk_tx.c/.h`, `bpsk_tx_tables.inc` | fixed-point BPSK TX modulator for modes 8 and 10, RRC and carrier tables |
| `firmware/src/modem/qpsk_rx.c/.h`, `qpsk_rx_tables.inc` | shared fixed-point PSK RX demodulator for modes 5, 8, 9, 10 and 11, full matched-filter and sine tables and IL2P integration |
| `firmware/src/modem/dsp_fir.s` | dsPIC33E integer MAC helper for PSK/C4FSK/AFSK/GFSK FIR filtering (XC16 build; host builds use portable C loops) |
| `firmware/linker/p33EP256GP502_app.gld` | 256GP application region capped below PC 0x029400 |
| `firmware/linker/p33EP512GP502_app.gld` | 512GP application region capped below PC 0x054400 |
| `tools/` | image build/verify for 256GP/512GP, native host library/CLI, native/legacy flasher, bench exercise, WAV generators, C4FSK/PSK/AFSK/GFSK RX decoders and fixture runner, deterministic sim30 cycle benchmarks (`sim_perf.py`, `sim_perf_ofdm.py`) |
| `tests/` | C tests for modem, wire, IL2P, C4FSK TX/RX, QPSK/BPSK TX, PSK RX, AFSK modes, GFSK modes, OFDM Z=16 and extended 512GP Z=16/32/48/64 codecs, adaptive format selection and adaptive drive; image/tools tests; Python host/flasher tests |
