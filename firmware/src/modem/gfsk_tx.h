/*
 * Fixed-point direct-FSK (GFSK / RUH) transmitters for NinoTNC modes 0, 2
 * and 4 at 57600 Hz.
 *
 * Mode 0: 9600 baud AX.25 HDLC with NRZI, G3RUH x^17+x^12+1 scrambling
 *         and two closing flags. Opening flags fill tx_preamble_ms.
 * Mode 2: 9600 baud IL2P+CRC, alternating preamble, sync 0xF15E48, raw
 *         levels.
 * Mode 4: 4800 baud IL2P+CRC, same framing and preamble rule.
 *
 * Logical wire bits (1 = positive deviation) drive a +/-1 NRZ pulse train
 * through a 57-tap Hann-windowed sinc low-pass at 0.55 * baud, followed by
 * a 57-sample zero flush. Symbol amplitudes are chosen so the theoretical
 * worst-case shaped peak is at most 0.8 int16 full scale, mapping through
 * PWM gain 156 to the common 125-count peak deviation.
 */
#ifndef HELLO_GFSK_TX_H
#define HELLO_GFSK_TX_H

#include <stdint.h>

#define GFSK_TX_SAMPLE_RATE 57600ul
#define GFSK_TX_MODE0 0u
#define GFSK_TX_MODE2 2u
#define GFSK_TX_MODE4 4u
#define GFSK_TX_FILTER_TAPS 57u
#define GFSK_TX_IL2P_SYNC 0xF15E48UL

typedef enum {
    GFSK_TX_OK = 0,
    GFSK_TX_ERR_ARG = -1,
    GFSK_TX_ERR_MODE = -2
} gfsk_tx_err_t;

typedef struct {
    const uint8_t *bits;
    uint32_t nbits;
    uint32_t bit_index;
    uint32_t sample_index;
    uint32_t total_samples;
    const int16_t *coeff;
    int16_t hist[2u * GFSK_TX_FILTER_TAPS];
    uint16_t sample_in_bit;
    uint8_t hist_pos;
    uint8_t mode;
    uint8_t samples_per_bit;
    int16_t amp;
} gfsk_tx_t;

uint32_t gfsk_tx_total_samples(uint8_t mode, uint32_t nbits);
uint32_t gfsk_tx_preamble_bits(uint8_t mode, uint32_t txdelay_ms);

/* Preamble + sync + IL2P wire bytes for modes 2 and 4. */
uint32_t gfsk_tx_pack_il2p_bits(uint8_t *out, uint32_t cap_bits,
                                uint8_t mode, uint32_t txdelay_ms,
                                const uint8_t *wire, uint16_t wire_len);

/* Mode 0 AX.25 HDLC bits: opening flags, bit-stuffed frame (including FCS),
 * two closing flags, NRZI and G3RUH scrambled. */
uint32_t gfsk_tx_pack_hdlc_bits(uint8_t *out, uint32_t cap_bits,
                                uint8_t mode, uint32_t txdelay_ms,
                                const uint8_t *frame, uint16_t frame_len);

int gfsk_tx_init(gfsk_tx_t *tx, uint8_t mode, const uint8_t *bits,
                 uint32_t nbits);
int gfsk_tx_next(gfsk_tx_t *tx, int16_t *sample);

#endif /* HELLO_GFSK_TX_H */
