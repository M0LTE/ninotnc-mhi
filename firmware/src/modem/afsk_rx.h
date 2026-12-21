/*
 * Fixed-point AFSK receivers for NinoTNC modes 7, 12 and 14 at 57600 Hz.
 *
 * Mode 7:  1200 baud Bell 202 quadrature correlator demodulator (same
 *          front end as the mule) emitting raw tone levels into the
 *          IL2P+CRC deframer.
 * Mode 12: 300 baud 1600/1800 Hz AFSK. Complex mix to 1700 Hz baseband,
 *          order-4 CIC decimation by 8, 97-tap low-pass at 300 Hz,
 *          decimation by 2 to 3600 Hz (12 samples/symbol), envelope-
 *          midpoint frequency discriminator, DPLL, NRZI and HDLC with FCS
 *          validation.
 * Mode 14: same 300 baud receiver, raw levels into IL2P+CRC.
 *
 * The 300 baud front end is gain-invariant: the discriminator threshold
 * follows the mark/space envelope, and the channel-busy detector uses an
 * adaptive noise floor rather than a fixed level.
 */
#ifndef HELLO_AFSK_RX_H
#define HELLO_AFSK_RX_H

#include <stdint.h>

#include "ax25.h"
#include "hdlc.h"
#include "il2p.h"

#define AFSK_RX_MODE7 7u
#define AFSK_RX_MODE12 12u
#define AFSK_RX_MODE14 14u
#define AFSK_RX_LPF_TAPS 97u
#define AFSK_RX_MAX_FRAME (AX25_MAX_FRAME + 2u) /* optional protocol wrapper */

typedef enum {
    AFSK_RX_OK = 0,
    AFSK_RX_ERR_ARG = -1,
    AFSK_RX_ERR_MODE = -2
} afsk_rx_err_t;

typedef void (*afsk_rx_frame_cb_t)(void *user, const uint8_t *frame,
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
} afsk_rx_stats_t;

typedef struct {
    uint8_t mode;
    uint8_t have_prev;
    afsk_rx_frame_cb_t callback;
    void *user;
    uint32_t samples;
    uint32_t symbols;
    uint32_t frames;
    uint32_t crc_failures;

    int32_t dc_q8;

    /* Mode 7 1200 baud correlator and DPLL. */
    uint32_t phase_mark;
    uint32_t phase_space;
    int16_t mix_mark[48][2];
    int16_t mix_space[48][2];
    uint8_t mix_idx;
    int32_t sum_mi;
    int32_t sum_mq;
    int32_t sum_si;
    int32_t sum_sq;
    int32_t energy_avg;
    uint8_t tone_prev;
    uint8_t have_prev_tone;
    uint8_t last_tone;
    uint8_t have_last_tone;
    uint8_t bit_phase;
    uint8_t dcd;
    uint8_t energy_busy;

    /* Modes 12/14 300 baud front end. */
    uint32_t nco_phase;
    uint32_t cic_int_i[4];
    uint32_t cic_int_q[4];
    uint32_t cic_comb_i[4];
    uint32_t cic_comb_q[4];
    uint8_t cic_count;
    int16_t fir_i[2u * AFSK_RX_LPF_TAPS];
    int16_t fir_q[2u * AFSK_RX_LPF_TAPS];
    uint8_t fir_head;
    uint8_t fir_decim;
    int32_t prev_i;
    int32_t prev_q;
    uint8_t have_prev_iq;
    int32_t peak_high;
    int32_t peak_low;
    int32_t phase_q24;
    uint8_t last_level;
    uint32_t energy_sum;
    uint16_t energy_count;
    int32_t energy_floor;
    uint8_t energy_seed;
    uint8_t energy_hold;

    /* Mode 12 HDLC. */
    hdlc_rx_t hdlc;
    uint8_t frame[AFSK_RX_MAX_FRAME];
    uint8_t nrzi_prev;

    /* Modes 7/14 IL2P+CRC. */
    il2p_deframer_t il2p;
} afsk_rx_t;

int afsk_rx_init(afsk_rx_t *rx, uint8_t mode, afsk_rx_frame_cb_t callback,
                 void *user);
int afsk_rx_push_sample(afsk_rx_t *rx, int16_t sample);
void afsk_rx_push_block(afsk_rx_t *rx, const int16_t *samples, uint32_t count);
void afsk_rx_reset(afsk_rx_t *rx);
void afsk_rx_get_stats(const afsk_rx_t *rx, afsk_rx_stats_t *out);

#endif /* HELLO_AFSK_RX_H */
