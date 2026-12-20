# Hardware bench log

## 2026-12-20: first v0.2.0 native firmware bring-up

Board: NinoTNC N9600A4r2 on `pi@radio3`, `/dev/ttyACM0` (MCP2221A
USB-UART). Before flashing it ran stock firmware 3.44 (`GETVER` returned
`c0 e0 33 2e 34 34 c0`; `GETALL` reported `BrdSwchMod:040F0002`,
`FirmwareVr:3.44`), confirming the 256GP dsPIC33EP256GP502 and board
revision 04. The unrelated `/dev/ttyUSB0` CP2102 was not touched.

Final image exercised: `prebuilt/N9600A-native-v0.2.0.hex`, 2315 hex
lines, application 22632 bytes at hex addresses `0x0..0x59e3`, SHA-256
`bf6fe6af17907ffb6a7e42d45d7ea4bbfdbaa971b8d09501cd5b28cdfdb664f5`.
Stock v3.44 restore image cached at `/tmp/opencode/N9600A-v3-44.hex`
and `/tmp/ninotnc-bench/stock-v3.44.hex` on radio3, SHA-256
`2df3405029bc349689d6ac91199b5ccc3ba80fca10a3a293f946c726f0fb94a9`.

### Flashing

- Stock firmware to v0.2.0: `ninotnc_flash.py --legacy` (drain, GETALL
  flush, `C0 0D 37 C0`, bootloader `K`, `V` -> `d`, 2252 lines in 21.7 s)
  succeeded.
- First v0.2.0 boot exposed a UART TX stall: the transport ACK/interrupt
  flag had been cleared at shutdown and the TX ISR never primed `U1TXREG`,
  so the modem received requests but sent no native frames. Fixed by
  writing the first queued byte to `U1TXREG` when enabling the TX
  interrupt from idle. Legacy magic entry still worked during this state
  and was used to reflash.
- After protocol review fixes, the native flasher path was verified:
  `ninotnc_flash.py N9600A-native-v0.2.0.hex /dev/ttyACM0` handshook,
  sent `ENTER_BOOTLOADER`, received the transport ACK, waited for the
  bootloader `K`, then `V` -> `d`, wrote 2315 lines in 22.3 s and saw `Z`.
- The legacy escape from running v0.2.0 was re-verified the same day:
  `ninotnc_flash.py ... --legacy` entered the stock bootloader via the
  idle `C0 0D 37 C0` scanner, read `d`, wrote 2315 lines in 22.3 s and
  succeeded.

### Protocol checks

`ninotnc_host.py --port /dev/ttyACM0 --timeout 2 info`:

```
protocol: 1
modem: N9600A native modem
firmware: 0.2.0
max frame: 640 bytes
max datagram: 512 bytes
clock: 57604 Hz
lease: 5000 ms
ack timeout: 400 ms
capabilities: 0x0000670e (exact_transmitted, cancel, channel_busy, congestion, occupancy, expedited_first_slot, closed, metadata)
```

`status` returned 17 metadata items: firmware name `N9600A native modem`,
version `0.2.0`, board `N9600A4r2`, MCU `dsPIC33EP256GP502`, Fcy
66360000 Hz, mode `1200 AFSK AX.25 (native mule)`, modulation
`AFSK Bell 202`, framing `AX.25 HDLC`, bit and symbol rate 1200, carrier
0, occupied bandwidth 0, max datagram 512, NinoTNC mode number 6, DIP
switch nibble 15 on the bench board, PTT state 0 and a rising 64-bit
modem clock.

`send-hello --identity M0LTE`:

```
identity M0LTE: Accepted
send result: Accepted
sent 27 byte AX.25 UI frame: HELLO>CQ: hello world
TRANSMITTED tag=0x00000001 to=everyone burst=6 format=6 rate_bps=1200 time_ticks=1076615 airtime_ticks=18048
```

The 27-byte frame becomes 29 bytes with the AX.25 FCS and 376 HDLC bits
with flags; 376 * 48 samples = 18048 ticks at 57604 Hz = 0.3133 s of
audio, which is the reported airtime (excluding the 300 ms TXDELAY and
20 ms PTT tail).

`tools/bench_exercise.py /dev/ttyACM0` passed end to end:

```
INFO N9600A native modem 0.2.0 0x670e
IDENTITY same Accepted
IDENTITY different Different
SNAPSHOT empty ok
LINK_STATE/SNAPSHOT Bob ok 1200 6 512 Configured
KEY-ONLY send maps to Bob, transmitted address G9XYZ (473958595a)
EVERYONE send ok, snapshot still 1 entry
TOO LARGE result TooLarge
BIG send accepted, airtime about 4.3 s; filling queue
  send tag 0x202 -> Accepted
  send tag 0x203 -> Accepted
  send tag 0x204 -> Accepted
  send tag 0x205 -> Accepted
  send tag 0x206 -> QueueFull
events so far: link_state 2 congestion [('M0ABC (4d30414243)', False)] dropped 0
CANCEL_TAG 0x202 count 1
DROPPED events [('0x202', 'Cancelled')]
CANCEL_ADDRESS Bob count 1
SNAPSHOT addresses ['G9XYZ (473958595a)', 'M0ABC (4d30414243)']
CLOSED received True
events after CLOSED 0
summary: transmitted 5 dropped 4 dropped reasons ['Cancelled', 'LinkClosed']
accepted datagram outcome invariant ok
```

### Bugs found and fixed during bring-up

- UART TX interrupt start: `U1TXIF` was cleared after the last frame and
  never set again until `U1TXREG` was written, so enabling `U1TXIE` alone
  stalled the ring. The TX ring now primes `U1TXREG` with the first byte.
- 8-bit copy loop in `handle_send`: datagrams of 256 bytes or more caused
  an endless copy loop and watchdog reset. The loop index is now 16-bit;
  512-byte datagrams work.
- Protocol review fixes applied before the final image: tolerate repeated
  `0x00` delimiters and reset parser state on session teardown; fix
  `CANCEL_ADDRESS` for `Everyone`; reserve 66 event bytes per accepted
  datagram and defer reliable host requests when headroom is missing;
  preserve HDLC flag state across buffer rebind for shared flags; emit
  `TRANSMITTED` when audio ends (before the PTT tail) with exact airtime;
  accept FCS-valid frames from 3 wire bytes; wait for the full ACK drain
  before bootloader handoff; clear RX slots on a new session; do not
  ACK requests while closing; use a 32-bit FIFO order counter; snapshot
  `g_demod_energy` as a 16-bit value; clamp occupancy buckets/PPM;
  suppress channel/occupancy events while closing.

### Not yet verified on hardware

- Receive audio path and AFSK decode: no sound card or radio is connected
  to the bench board, so the RX path is covered only by host simulation.
- Over-the-air decode of the transmitted AFSK by a second receiver.
- Restoring stock v3.44 end to end (stock hex is cached, and the stock
  bootloader handshake and `V` -> `d` were verified).
- PTT electrical timing, PWM spectrum and filtered audio levels were not
  instrumented during this session.


## 2026-12-20: mode 9 and mode 5 single-mode TX images on hardware

Build: `make MODE=mode9 firmware` and `make MODE=mode5 firmware`
(`APP_MODE=9` / `APP_MODE=5`, version 0.3.0). Each image is about 58.8 KB
of application code plus QPSK RRC tables; the native host layer, queue
and event semantics are identical to v0.2.0. At this point RX in these
images is a placeholder until the QPSK receiver is integrated; the TX
path uses IL2P+CRC, all-zero preamble bits carrying the 300 ms TXDELAY,
the 24-bit sync word and the fixed-point QPSK modulator called from the
Timer3 ISR (one sample per 57.604 kHz tick).

- Mode 9 flashed from v0.2.0 through the native `ENTER_BOOTLOADER` path
  (4577 hex lines in 42.6 s). `info` reported firmware 0.3.0; metadata
  reported `600 QPSK IL2P+CRC (NinoTNC mode 9)`, `QPSK 300 Bd`,
  `IL2P+CRC`, bit rate 600, symbol rate 300, carrier 1500 Hz, occupied
  bandwidth 500 Hz, mode number 9.
- Mode 9 `send-hello`: identity M0LTE Accepted, SEND Accepted,
  `TRANSMITTED tag=1 burst=1 format=9 rate_bps=600 time_ticks=... airtime_ticks=70081`.
  The host model predicts (350 symbols + 15 tail symbols) * 192 + 1 =
  70081 samples, so 1.2166 s at 57604 Hz.
- Mode 9 512-byte datagram to G9XYZ: Accepted, then `TRANSMITTED` after
  8.24 s with `airtime_ticks=467137`, matching (2418 + 15) * 192 + 1 for
  the 579-byte IL2P wire frame. The host heartbeat ran throughout and the
  lease stayed alive, showing the main loop still services the UART while
  the Timer3 ISR generates QPSK samples.
- Mode 5 flashed from mode 9 through the native path. On this entry the
  bootloader's ready `K` was not seen within 15 s; the flasher's new V
  probe fallback answered `d` and the transfer completed (4578 lines in
  42.6 s). `info`/metadata reported `3600 QPSK IL2P+CRC (NinoTNC mode 5)`,
  `QPSK 1800 Bd`, bit rate 3600, symbol rate 1800, carrier 1650 Hz,
  occupied bandwidth 3000 Hz, mode number 5.
- Mode 5 `send-hello`: `TRANSMITTED ... format=5 rate_bps=3600 ...
  airtime_ticks=26081`, matching (800 + 15) * 32 + 1 for the 62-byte IL2P
  wire frame with 1080 preamble bits.

The audio waveform itself was not captured on hardware (no sound card or
radio attached); host-side pdn-soundmodem decoding and OBW measurements
for the same modulator are recorded in `docs/mode-5-9-validation.md`.


## 2026-12-20: QPSK RX integrated into mode 9 and mode 5 images

After host validation of `qpsk_rx.c` (614 checks and the pdn, stock
NinoTNC, QtSoundModem and demo fixtures), the receiver was wired into the
mode images: the ADC ISR pushes signed 16-bit samples into a 1024-sample
ring, the main loop feeds up to 256 samples per pass to
`qpsk_rx_push_sample`, CRC-valid IL2P frames enter the RX slots and raise
`RECEIVED` events, DCD/energy-busy feed `CHANNEL_BUSY`, occupancy and the
DCD LED, and `META_GET` adds `0x0200 rx_freq_offset` (i32, 0.01 Hz).

- Mode 9 v0.3.0 with RX flashed through the native path (fallback V probe
  because the ready K was missed again; 5669 lines in 52.4 s). `status`
  reported 18 metadata items with mode 9 values and `rx_freq_offset`
  reading 0 while idle. `send-hello` reported format 9 / 600 bps /
  `airtime_ticks=70081`; a 512-byte datagram reported `airtime_ticks=467137`
  after 8.24 s with the heartbeat session alive and a `CHANNEL_BUSY(true)`
  event, showing the RX service loop and Timer3 TX ISR leave the main loop
  responsive.
- Mode 5 v0.3.0 with RX flashed the same way (5670 lines in 52.4 s).
  `status` reported 18 metadata items with mode 5 values and an idle-noise
  `rx_freq_offset` reading (86.68 Hz; the offset estimate is meaningful
  only during a coherent burst). `send-hello` reported format 5 / 3600 bps
  / `airtime_ticks=26081`.
- The bench board was left running the mode 5 v0.3.0 image. No sound card
  or radio is attached, so the ADC audio path and over-the-air decode
  could not be exercised on hardware; RX validation is host-side only for
  now. Prebuilt mode 5 and mode 9 hex files were added.


### Final fixes and final mode 9 v0.3.0 image

Bench monitoring on mode 5 exposed a long-uptime bug in the 16-bit pulse
deadline helper: a zero `g_own_tail_until` deadline was treated as active
whenever `g_ms_ticks` was in the upper half of its 65.536 s wrap, making
idle time count as own busy occupancy. Zero deadlines are now treated as
expired. `CHANNEL_BUSY` and the DCD LED now use receiver DCD only; the
in-band energy detector remains in occupancy `unreadable` so idle noise
does not generate busy-edge floods. The final mode 9 v0.3.0 image
(5680 hex lines, 52.5 s native flash) was monitored for 11 s with no
false `CHANNEL_BUSY` events, one occupancy report (idle unreadable about
1.3% from bench noise), and a clean `send-hello`
(`format=9 rate_bps=600 airtime_ticks=70081`). The bench board is left
running that final mode 9 image. Prebuilt hex files and hashes were
refreshed for mule v0.2.0 and mode 5/9 v0.3.0.


## 2026-12-20: settable NinoTNC TX timing (preamble, key-up, tail)

Added native `SET_CONFIG` (0x2c/0x2d) and metadata keys 0x0300..0x0303.
NinoTNC mode 5/9 defaults changed from a 300 ms preamble to 50 ms (32
effective bits / 53.3 ms in mode 9, 180 bits / 50 ms in mode 5), with
0 ms silent key-up and 20 ms tail. Key-up and tail apply to all images;
the mule keeps its 300 ms key-up and 20 ms tail and reports the preamble
setting as Unsupported.

Hardware check on the mode 9 v0.3.0 image (5737 hex lines after rebuild):

- Default `config` readback: keyup 0 ms, preamble 50 ms, tail 20 ms,
  effective preamble bits 32. `send-hello` airtime ticks 55873, matching
  (276 symbols + 15) * 192 + 1; this is 0.970 s at 57604 Hz versus 1.217 s
  at the old 300 ms default.
- `config --preamble-ms 100 --keyup-ms 100 --tail-ms 250` returned
  `CONFIG_RESPONSE ... Accepted`, metadata reported 100/100/250 ms and
  60 preamble bits, and the next CLI process (new session) still saw the
  settings: `send-hello` airtime ticks 58561.
- Timing probe: key-up 0 -> 100 ms moved `TRANSMITTED` from about 1.023 s
  to 1.121 s after SEND acceptance (about +98 ms); tail 20 -> 250 ms moved
  `CHANNEL_BUSY(false)` from about 95 ms to about 245 ms after
  `TRANSMITTED`. Settings were restored to defaults (0/50/20 ms)
  afterwards.
- The board is left running this final mode 9 image. Host tools fake-modem
  tests cover config accept, Invalid range and Unsupported responses.
