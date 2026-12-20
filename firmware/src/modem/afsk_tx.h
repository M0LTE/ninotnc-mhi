/*
 * Fixed-point AFSK transmitters for NinoTNC modes 7, 12 and 14 at 57600 Hz.
 *
 * Mode 7:  1200 baud Bell 202 (mark 1200 Hz, space 2200 Hz), raw IL2P
 *          levels (no NRZI), alternating preamble, sync 0xF15E48 and
 *          IL2P wire bytes. Unfiltered phase-continuous tones, 48 samples
 *          per bit.
 * Mode 12: 300 baud HF AFSK (mark 1600 Hz, space 1800 Hz), AX.25 HDLC
 *          with NRZI, zero-bit training preamble and two opening flags,
 *          two closing flags. Linear-phase band-limited transmit path:
 *          complex baseband at 3600 Hz (12 samples/bit) shaped by a 97-tap
 *          Hann low-pass (cutoff 190 Hz), interpolated 16x by a 113-tap
 *          linear-phase polyphase filter and mixed onto the 1700 Hz
 *          carrier at 57600 Hz. The 99% occupied bandwidth is about
 *          310-340 Hz, matching the stock TNC.
 * Mode 14: 300 baud HF AFSK with IL2P+CRC, alternating preamble, raw
 *          levels and sync 0xF15E48, same linear-phase pulse shaping.
 *
 * Bits are packed most-significant-bit first. The host and tests call the
 * pack helpers into the shared transmit bit buffer; the Timer3 ISR calls
 * afsk_tx_next() once per output sample.
 */
#ifndef HELLO_AFSK_TX_H
#define HELLO_AFSK_TX_H

#include <stdint.h>

#define AFSK_TX_SAMPLE_RATE 57600ul
#define AFSK_TX_MODE7 7u
#define AFSK_TX_MODE12 12u
#define AFSK_TX_MODE14 14u

#define AFSK_TX_IL2P_SYNC 0xF15E48UL
#define AFSK300_BASE_RATE 3600ul
#define AFSK300_BASE_PER_BIT 12u
#define AFSK300_INTERP 16u
#define AFSK300_FLUSH_TICKS 112u /* baseband filter and interpolation flush */

/* Baseband oscillator amplitude before shaping. The linear-phase path
 * peaks near 26200 counts (0.80 int16 full scale), mapped through PWM
 * gain 156 to about 125 counts of the common 125-count peak deviation. */
#define AFSK300_OSC_AMP 23800

typedef enum {
    AFSK_TX_OK = 0,
    AFSK_TX_ERR_ARG = -1,
    AFSK_TX_ERR_MODE = -2
} afsk_tx_err_t;

typedef struct {
    const uint8_t *bits;
    uint32_t nbits;
    uint32_t bit_index;
    uint32_t sample_index;
    uint32_t total_samples;
    uint32_t phase;          /* mode 7 tone phase / mode 12/14 baseband phase */
    uint32_t carrier_phase;
    uint16_t sample_in_bit;
    uint8_t mode;
    uint8_t samples_per_bit;
    /* Mode 12/14 baseband low-pass and interpolation history. */
    int16_t bb_fir_i[2u * 97u];
    int16_t bb_fir_q[2u * 97u];
    uint8_t bb_fir_head;
    int16_t bb_hist_i[7];
    int16_t bb_hist_q[7];
} afsk_tx_t;

/* Number of samples emitted for a packed bitstream of nbits bits. */
uint32_t afsk_tx_total_samples(uint8_t mode, uint32_t nbits);

/* Effective preamble bits for metadata 0x0303. For IL2P modes this is the
 * alternating preamble length before the sync word. For mode 12 it is the
 * training zero bits plus the two opening flags, i.e. every bit before the
 * first frame data bit. */
uint32_t afsk_tx_preamble_bits(uint8_t mode, uint32_t txdelay_ms);

/* Builds preamble + IL2P sync + wire bytes into a packed bit buffer.
 * Supported for modes 7 and 14. Returns total bits or 0 on error/capacity. */
uint32_t afsk_tx_pack_il2p_bits(uint8_t *out, uint32_t cap_bits,
                                uint8_t mode, uint32_t txdelay_ms,
                                const uint8_t *wire, uint16_t wire_len);

/* Builds mode 12 AX.25 HDLC bits: zero training, two opening flags,
 * bit-stuffed frame (which must already include its two FCS bytes), two
 * closing flags, then NRZI line coding. Returns total bits or 0 on
 * error/capacity. */
uint32_t afsk_tx_pack_hdlc_bits(uint8_t *out, uint32_t cap_bits,
                                uint8_t mode, uint32_t txdelay_ms,
                                const uint8_t *frame, uint16_t frame_len);

int afsk_tx_init(afsk_tx_t *tx, uint8_t mode, const uint8_t *bits,
                 uint32_t nbits);

/* Produces the next sample. Returns 1 with *sample, 0 when finished, or -1
 * on arguments. */
int afsk_tx_next(afsk_tx_t *tx, int16_t *sample);

#endif /* HELLO_AFSK_TX_H */
