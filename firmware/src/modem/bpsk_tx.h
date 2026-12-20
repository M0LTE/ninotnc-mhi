/*
 * Portable fixed-point BPSK transmit modulator for NinoTNC modes 8 and 10.
 *
 * Mode 8:  300 symbols/s, 300 bit/s, 1500 Hz carrier, RRC roll-off 0.35,
 *          192 samples/symbol at 57600 Hz.
 * Mode 10: 1200 symbols/s, 1200 bit/s, 1500 Hz carrier, RRC roll-off 0.35,
 *          48 samples/symbol at 57600 Hz.
 *
 * IL2P differential BPSK symbol map: a '1' bit holds the carrier phase and a
 * '0' bit reverses it. The modulator starts with polarity +1 and flips it on
 * every zero bit, so an all-zero preamble alternates polarity each symbol.
 * I is shaped by a root-raised-cosine pulse truncated to +/-6 symbols
 * (matching pdn's BpskModulator PulseSpan = 6), then mixed as
 *   s[n] = i[n] * sin(carrierPhase[n]).
 *
 * Input bits are packed MSB first: bit i is
 *   (bits[i >> 3] >> (7 - (i & 7))) & 1.
 * The bit stream is explicit: the caller includes preamble, sync word and
 * IL2P wire bytes. bpsk_tx_pack_frame_bits() is a convenience helper for the
 * all-zero preamble + 0xF15E48 sync + wire byte layout.
 *
 * Fixed-point format and output scaling:
 *   - RRC coefficients are Q14: 1.0 = 16384, stored in flash.
 *   - Symbol amplitude is +/-8200, giving a worst-case shaped envelope near
 *     0.8 of int16 full scale, so no input sequence clips.
 *   - Baseband I accumulator shifts right 14 with rounding to int16. Carrier
 *     sine is a 1024-entry Q15 table (32767 = 1.0) addressed by the top 10
 *     bits of a 32-bit phase accumulator. The final int32 mix shifts right 14
 *     with rounding to int16, where 32767 = 1.0 full scale.
 *   - The engine emits audio samples only. Unlike the QPSK engine it does not
 *     emit extra tail samples after the last symbol interval; total_samples is
 *     nbits * samples_per_symbol, matching pdn's BpskModulator length.
 *
 * No dynamic allocation and no floating point. The state is fixed size.
 */
#ifndef HELLO_BPSK_TX_H
#define HELLO_BPSK_TX_H

#include <stdint.h>

#define BPSK_TX_SAMPLE_RATE 57600ul
#define BPSK_TX_RRC_SPAN 6u

#define BPSK_TX_MODE8 8u
#define BPSK_TX_MODE10 10u

/* IL2P sync word, sent MSB first by bpsk_tx_pack_frame_bits(). */
#define BPSK_TX_IL2P_SYNC 0xF15E48ul

/* Window of symbols contributing at one sample (13 taps) and its duplicated
 * history length used for contiguous circular access. */
#define BPSK_TX_HIST_WINDOW (2u * BPSK_TX_RRC_SPAN + 1u)
#define BPSK_TX_HIST_LEN (2u * BPSK_TX_HIST_WINDOW)

typedef enum {
    BPSK_TX_OK = 0,
    BPSK_TX_ERR_ARG = -1,
    BPSK_TX_ERR_MODE = -2,
    BPSK_TX_ERR_BITS = -3,
    BPSK_TX_ERR_RANGE = -4
} bpsk_tx_err_t;

typedef struct {
    const uint8_t *bits;      /* packed MSB-first bit stream */
    const int16_t *rrc;       /* half-phase RRC table rows, 13 taps each */
    uint32_t nbits;           /* bit count, nonzero */
    uint32_t nsymbols;        /* equals nbits for BPSK */
    uint32_t total_samples;   /* samples to emit */
    uint32_t sample_index;    /* next sample position to emit */
    uint32_t next_symbol;     /* next symbol index to shift into history */
    uint32_t carrier_phase;   /* 32-bit carrier phase accumulator */
    uint32_t carrier_inc;     /* phase increment per sample */
    uint16_t samples_per_symbol;
    uint16_t phase;           /* sample phase within current symbol */
    int16_t symbol_amp;       /* Q14 symbol amplitude for this mode */
    uint8_t mode;             /* BPSK_TX_MODE8 or BPSK_TX_MODE10 */
    uint8_t polarity;         /* current absolute symbol polarity, 0/1 */
    uint8_t hist_base;        /* 0..12, start of 13-symbol window */
    int16_t hist[BPSK_TX_HIST_LEN];
} bpsk_tx_t;

/* Initialises a transmit stream. mode is BPSK_TX_MODE8 or BPSK_TX_MODE10.
 * bits points to packed MSB-first bytes and must remain valid until the
 * stream finishes; nbits must be nonzero. Returns BPSK_TX_OK or a negative
 * bpsk_tx_err_t. */
int bpsk_tx_init(bpsk_tx_t *tx, uint8_t mode, const uint8_t *bits,
                 uint32_t nbits);

/* Pulls the next output sample. Returns 1 with *sample set while samples
 * remain, 0 when the burst is finished, or -1 on null arguments. */
int bpsk_tx_next(bpsk_tx_t *tx, int16_t *sample);

/* Samples still to emit. */
uint32_t bpsk_tx_remaining(const bpsk_tx_t *tx);

/* Mode parameter helpers. Return 0 for an invalid mode. */
uint32_t bpsk_tx_samples_per_symbol(uint8_t mode);

/* Total samples for nbits (nonzero). Returns 0 for an invalid mode or bit
 * count, or if the count would overflow. */
uint32_t bpsk_tx_total_samples(uint8_t mode, uint32_t nbits);

/* Preamble length in bits for a TXDELAY in ms, matching pdn:
 * max(24, txdelay_ms * bit_rate / 1000). 0 for a bad mode. */
uint32_t bpsk_tx_preamble_bits(uint8_t mode, uint32_t txdelay_ms);

/* Burst airtime in microseconds for nbits. Returns 0 for invalid arguments. */
uint32_t bpsk_tx_airtime_us(uint8_t mode, uint32_t nbits);

/* Packs all-zero preamble bits, the 24-bit sync word 0xF15E48 (MSB first)
 * and wire_len wire bytes (MSB first) into out as packed MSB-first bits.
 * cap_bits is the output capacity in bits; out must hold at least
 * ceil(cap_bits / 8) bytes. Returns the total bit count, or 0 on error. */
uint32_t bpsk_tx_pack_frame_bits(uint8_t *out, uint32_t cap_bits,
                                 uint8_t mode, uint32_t txdelay_ms,
                                 const uint8_t *wire, uint16_t wire_len);

#endif /* HELLO_BPSK_TX_H */
