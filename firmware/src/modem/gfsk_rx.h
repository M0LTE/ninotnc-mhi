/*
 * Fixed-point direct-FSK (GFSK / RUH) receiver for NinoTNC modes 0, 2 and
 * 4 at 57600 Hz.
 *
 * Signal chain: 57-tap Hann-windowed sinc low-pass at 0.55 * baud (5280 Hz
 * for 9600 baud, 2640 Hz for 4800 baud), optional 2x linear interpolation
 * for 9600 baud so both modes run 12 points per symbol, envelope-midpoint
 * slicer, DPLL (0.74 inertia), then:
 *   - mode 0: G3RUH descrambler, NRZI decode, HDLC deframer and FCS check;
 *   - modes 2/4: IL2P+CRC deframer.
 *
 * Slicing is gain-invariant: the envelope midpoint follows both peaks and
 * the channel-busy floor is adaptive.
 */
#ifndef HELLO_GFSK_RX_H
#define HELLO_GFSK_RX_H

#include <stdint.h>

#include "ax25.h"
#include "hdlc.h"
#include "il2p.h"

#define GFSK_RX_MODE0 0u
#define GFSK_RX_MODE2 2u
#define GFSK_RX_MODE4 4u
#define GFSK_RX_FILTER_TAPS 57u
#define GFSK_RX_MAX_FRAME (AX25_MAX_FRAME + 2u) /* optional protocol wrapper */

typedef enum {
    GFSK_RX_OK = 0,
    GFSK_RX_ERR_ARG = -1,
    GFSK_RX_ERR_MODE = -2
} gfsk_rx_err_t;

typedef void (*gfsk_rx_frame_cb_t)(void *user, const uint8_t *frame,
                                   uint16_t len);

typedef struct {
    uint32_t frames;
    uint32_t samples;
    uint32_t symbols;
    uint32_t rs_failures;
    uint32_t crc_failures;
    uint32_t format_failures;
    uint8_t dcd;
    uint8_t energy_busy;
} gfsk_rx_stats_t;

typedef struct {
    uint8_t mode;
    uint8_t upsample;
    uint8_t samples_per_bit;
    gfsk_rx_frame_cb_t callback;
    void *user;
    const int16_t *coeff;
    uint32_t samples;
    uint32_t symbols;
    uint32_t frames;
    uint32_t crc_failures;

    int16_t hist[2u * GFSK_RX_FILTER_TAPS];
    uint8_t hist_pos;
    int32_t prev_filtered;
    int32_t peak_high;
    int32_t peak_low;
    int32_t phase_q24;
    uint8_t last_level;

    /* Adaptive channel-busy energy estimate over 1024-sample blocks. */
    uint32_t energy_sum;
    uint16_t energy_count;
    int32_t energy_floor;
    uint8_t energy_seed;
    uint8_t energy_hold;
    uint8_t dcd;
    uint8_t energy_busy;

    /* Mode 0 G3RUH/NRZI/HDLC. */
    uint32_t descr_state;
    uint8_t nrzi_prev;
    hdlc_rx_t hdlc;
    uint8_t frame[GFSK_RX_MAX_FRAME];

    /* Modes 2/4 IL2P+CRC. */
    il2p_deframer_t il2p;
} gfsk_rx_t;

int gfsk_rx_init(gfsk_rx_t *rx, uint8_t mode, gfsk_rx_frame_cb_t callback,
                 void *user);
int gfsk_rx_push_sample(gfsk_rx_t *rx, int16_t sample);
void gfsk_rx_push_block(gfsk_rx_t *rx, const int16_t *samples, uint32_t count);
void gfsk_rx_reset(gfsk_rx_t *rx);
void gfsk_rx_get_stats(const gfsk_rx_t *rx, gfsk_rx_stats_t *out);

#endif /* HELLO_GFSK_RX_H */
