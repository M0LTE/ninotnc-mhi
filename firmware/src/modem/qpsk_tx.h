/*
 * Portable fixed-point QPSK transmit modulator for NinoTNC modes 9, 5 and 11.
 *
 * Mode 9:  300 symbols/s, 600 bit/s, 1500 Hz carrier, RRC roll-off 0.35,
 *          192 samples/symbol at 57600 Hz.
 * Mode 5:  1800 symbols/s, 3600 bit/s, 1650 Hz carrier, RRC roll-off 0.25,
 *          32 samples/symbol at 57600 Hz.
 * Mode 11: 1200 symbols/s, 2400 bit/s, 1500 Hz carrier, RRC roll-off 0.35,
 *          48 samples/symbol at 57600 Hz.
 *
 * IL2P differential QPSK symbol map, bits taken MSB first in dibits
 * (first bit, second bit):
 *   11 -> 0 deg, 10 -> +90 deg, 01 -> +270 deg, 00 -> +180 deg.
 * The modulator starts with cumulative carrier phase 0 and adds the phase
 * change for each symbol before pulse shaping. I and Q are shaped separately
 * by a root-raised-cosine pulse truncated to +/-16 symbols (matching pdn's
 * PulseSpan = 16), then mixed as:
 *   s[n] = i[n] * sin(carrierPhase[n]) + q[n] * cos(carrierPhase[n]).
 *
 * Input bits are packed MSB first: bit i is
 *   (bits[i >> 3] >> (7 - (i & 7))) & 1.
 * The bit stream is explicit: the caller includes preamble, sync word and
 * IL2P wire bytes. qpsk_tx_pack_frame_bits() is a convenience helper for the
 * standard all-zero preamble + 0xF15E48 sync + wire byte layout.
 *
 * Fixed-point format and output scaling:
 *   - RRC coefficients are Q14: 1.0 = 16384, stored in flash.
 *   - Symbol amplitudes are +/-(8096) mode 9, +/-(7184) mode 5 and
 *     +/-(8096) mode 11. These
 *     amplitudes make the worst-case QPSK envelope (all symbols aligned to
 *     one axis with signs following the RRC taps) peak at 0.8 of int16 full
 *     scale, so no input sequence clips. Typical framed bursts peak around
 *     0.75 to 0.8 full scale.
 *   - Baseband I/Q accumulators are int32 and shift right 14 with rounding
 *     to int16. Carrier sine/cosine is a 1024-entry Q15 table (32767 = 1.0)
 *     addressed by the top 10 bits of a 32-bit phase accumulator.
 *   - The final int32 mix shifts right 14 with rounding to int16, where
 *     32767 = 1.0 full scale. The engine emits audio only; it does not add
 *     lead-in silence, a post-burst silence tail or keying ramps.
 *
 * The RRC pulse is flushed for 16 symbols after the last symbol centre.
 * For N symbols (nbits = 2*N) total_samples is:
 *   (N + QPSK_TX_RRC_SPAN - 1) * samples_per_symbol + 1.
 * Sampling starts at the first symbol centre and ends on the exact +16
 * symbol tap of the last symbol. No tail samples are truncated.
 *
 * No dynamic allocation and no floating point. The state is fixed size.
 */
#ifndef HELLO_QPSK_TX_H
#define HELLO_QPSK_TX_H

#include <stdint.h>

#define QPSK_TX_SAMPLE_RATE 57600ul
#define QPSK_TX_RRC_SPAN 16u

#define QPSK_TX_MODE9 9u
#define QPSK_TX_MODE5 5u
#define QPSK_TX_MODE11 11u

/* IL2P sync word, sent MSB first by qpsk_tx_pack_frame_bits(). */
#define QPSK_TX_IL2P_SYNC 0xF15E48ul

/* Window of symbols contributing at one sample, and its duplicated history
 * length used for contiguous circular access. */
#define QPSK_TX_HIST_WINDOW (2u * QPSK_TX_RRC_SPAN + 1u)
#define QPSK_TX_HIST_LEN (2u * QPSK_TX_HIST_WINDOW)

typedef enum {
    QPSK_TX_OK = 0,
    QPSK_TX_ERR_ARG = -1,
    QPSK_TX_ERR_MODE = -2,
    QPSK_TX_ERR_BITS = -3,
    QPSK_TX_ERR_RANGE = -4
} qpsk_tx_err_t;

typedef struct {
    const uint8_t *bits;      /* packed MSB-first bit stream */
    const int16_t *rrc;       /* half-phase RRC table rows, 33 taps each */
    uint32_t nbits;           /* bit count, even and nonzero */
    uint32_t nsymbols;        /* nbits / 2 */
    uint32_t total_samples;   /* samples including flushed RRC tail */
    uint32_t sample_index;    /* next sample position to emit */
    uint32_t next_symbol;     /* next symbol index to shift into history */
    uint32_t carrier_phase;   /* 32-bit carrier phase accumulator */
    uint32_t carrier_inc;     /* phase increment per sample */
    uint16_t samples_per_symbol;
    uint16_t phase;           /* sample phase within current symbol */
    int16_t symbol_amp;       /* Q14-axis symbol amplitude for this mode */
    uint8_t mode;             /* QPSK_TX_MODE9, QPSK_TX_MODE5 or QPSK_TX_MODE11 */
    uint8_t quadrant;         /* cumulative differential phase, 0..3 */
    uint8_t hist_base;        /* 0..32, start of 33-symbol window */
    int16_t hist_i[QPSK_TX_HIST_LEN];
    int16_t hist_q[QPSK_TX_HIST_LEN];
} qpsk_tx_t;

/* Initialises a transmit stream. mode is QPSK_TX_MODE9, QPSK_TX_MODE5 or
 * QPSK_TX_MODE11. bits points to packed MSB-first bytes and must remain valid
 * until the stream finishes; nbits must be nonzero and even. Returns
 * QPSK_TX_OK or a negative qpsk_tx_err_t. */
int qpsk_tx_init(qpsk_tx_t *tx, uint8_t mode, const uint8_t *bits,
                 uint32_t nbits);

/* Pulls the next output sample. Returns 1 with *sample set while samples
 * remain, 0 when the burst is finished, or -1 on null arguments. */
int qpsk_tx_next(qpsk_tx_t *tx, int16_t *sample);

/* Samples still to emit. */
uint32_t qpsk_tx_remaining(const qpsk_tx_t *tx);

/* Mode parameter helpers. Return 0 for an invalid mode. */
uint32_t qpsk_tx_samples_per_symbol(uint8_t mode);

/* QPSK symbol count for nbits, or 0 if nbits is zero or odd. */
uint32_t qpsk_tx_symbol_count(uint32_t nbits);

/* Total samples for nbits (even, nonzero), including the RRC tail flush.
 * Returns 0 for invalid mode or bit count, or if the count would overflow. */
uint32_t qpsk_tx_total_samples(uint8_t mode, uint32_t nbits);

/* Preamble length in bits (even) for a TXDELAY in ms, matching pdn:
 * max(32, txdelay_ms * bit_rate / 1000), rounded up to even. 0 for bad mode. */
uint32_t qpsk_tx_preamble_bits(uint8_t mode, uint32_t txdelay_ms);

/* Burst airtime in microseconds for nbits, including the RRC tail flush.
 * Returns 0 for invalid arguments. */
uint32_t qpsk_tx_airtime_us(uint8_t mode, uint32_t nbits);

/* Packs all-zero preamble bits, the 24-bit sync word 0xF15E48 (MSB first)
 * and wire_len wire bytes (MSB first) into out as packed MSB-first bits.
 * cap_bits is the output capacity in bits; out must hold at least
 * ceil(cap_bits / 8) bytes. Returns the total bit count, or 0 on error. */
uint32_t qpsk_tx_pack_frame_bits(uint8_t *out, uint32_t cap_bits,
                                 uint8_t mode, uint32_t txdelay_ms,
                                 const uint8_t *wire, uint16_t wire_len);

#endif /* HELLO_QPSK_TX_H */
