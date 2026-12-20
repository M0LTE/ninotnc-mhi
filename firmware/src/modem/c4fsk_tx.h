/*
 * Portable fixed-point C4FSK (coherent 4-level FSK) transmit modulator
 * for NinoTNC modes 3 (9600 bit/s, 4800 symbols/s) and 1 (19200 bit/s,
 * 9600 symbols/s) at 57600 Hz.
 *
 * The wire stream is the MMDVM-TNC "Mode 2" layout: 0x77 preamble
 * bytes, the four-byte sync 0x5D 0x57 0xDF 0x7F, then the IL2P+CRC wire
 * bytes. Bytes are sent MSB first, two bits (one dibit) per symbol:
 *   01 -> +outer, 00 -> +inner, 10 -> -inner, 11 -> -outer
 * with inner = outer / 3. Symbols are shaped by a 57-tap Hann-windowed
 * sinc low-pass at 57600 Hz (cutoff = symbol rate) and flushed with 57
 * zeros, matching pdn-soundmodem's C4fskModem.
 *
 * Levels are int16 full-scale waveform values: outer = 24576 (0.75 FS),
 * inner = 8192 (outer / 3). The shaper's overshoot stays below full
 * scale. No allocation, no floating point, state fixed size.
 */
#ifndef HELLO_C4FSK_TX_H
#define HELLO_C4FSK_TX_H

#include <stdint.h>

#define C4FSK_TX_SAMPLE_RATE 57600ul
#define C4FSK_TX_FIR_TAPS 57u
#define C4FSK_TX_FIR_HALF 29u

#define C4FSK_TX_MODE3 3u
#define C4FSK_TX_MODE1 1u

#define C4FSK_TX_SYNC0 0x5Du
#define C4FSK_TX_SYNC1 0x57u
#define C4FSK_TX_SYNC2 0xDFu
#define C4FSK_TX_SYNC3 0x7Fu

#define C4FSK_TX_MAX_STREAM 768u

typedef enum {
    C4FSK_TX_OK = 0,
    C4FSK_TX_ERR_ARG = -1,
    C4FSK_TX_ERR_MODE = -2,
    C4FSK_TX_ERR_RANGE = -3
} c4fsk_tx_err_t;

typedef struct {
    const uint8_t *stream;    /* preamble, sync and IL2P wire bytes */
    uint16_t stream_bytes;
    uint16_t total_symbols;   /* stream_bytes * 4 */
    uint32_t total_samples;   /* total_symbols * sps + FIR taps */
    uint16_t samples_left;    /* audio plus flushed tail, <= 36921 */
    uint16_t audio_left;      /* stream symbols only */
    uint16_t byte_index;
    uint8_t mode;
    uint8_t samples_per_symbol;
    uint8_t fir_head;
    uint8_t sps_left;
    uint8_t symbol_pos;
    uint8_t pad[3];
    int16_t current_input;
    int16_t fir_buf[2u * C4FSK_TX_FIR_TAPS];
} c4fsk_tx_t;

/* Preamble bytes for a TXDELAY in ms, matching pdn max(symbolRate /
 * 50 / 4, txdelay_ms * bitRate / 1000 / 8). */
uint32_t c4fsk_tx_preamble_bytes(uint8_t mode, uint32_t txdelay_ms);

/* Effective preamble length in bits (bytes * 8). */
uint32_t c4fsk_tx_preamble_bits(uint8_t mode, uint32_t txdelay_ms);

/* Builds preamble + sync + wire bytes into out. cap is the output byte
 * capacity. Returns the stream length, or 0 on error. */
uint32_t c4fsk_tx_pack_stream(uint8_t *out, uint16_t cap, uint8_t mode,
                              uint32_t txdelay_ms, const uint8_t *wire,
                              uint16_t wire_len);

int c4fsk_tx_init(c4fsk_tx_t *tx, uint8_t mode, const uint8_t *stream,
                  uint16_t stream_bytes);

/* Pulls the next shaped sample. Returns 1 while samples remain, 0 when
 * done, -1 on null arguments. */
int c4fsk_tx_next(c4fsk_tx_t *tx, int16_t *sample);

/* Samples per symbol for a mode, or 0 for an invalid mode. */
uint8_t c4fsk_tx_sps(uint8_t mode);

#endif /* HELLO_C4FSK_TX_H */
