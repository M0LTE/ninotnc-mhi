/*
 * Fixed-point GFSK receiver for NinoTNC modes 0, 2 and 4.
 */
#include "gfsk_rx.h"

#include <string.h>

#include "gfsk_tables.inc"

#define GFSK_RX_DPLL_INC 1398101L /* 2^24 / 12 points per symbol */
#define GFSK_RX_DPLL_ONE 16777216L
#define GFSK_RX_DPLL_HALF 8388608L
#define GFSK_RX_DPLL_INERTIA 24248L /* 0.74 Q15 */
#define GFSK_RX_ENVELOPE_ATTACK 2185L /* 0.08 * 10/12 Q15 */
#define GFSK_RX_ENVELOPE_DECAY 6L /* 0.0002 * 10/12 Q15 */
#define GFSK_RX_ENERGY_BLOCK 1024u

#ifdef __XC16__
extern int32_t dsp_fir_i32_asm(const int16_t *samples, const int16_t *coeff,
                               uint16_t count);
#endif

static int32_t scale_q15_sym(int32_t v, int32_t k)
{
    if (v >= 0) {
        return (v * k + 16384) >> 15;
    }
    return -(((-v) * k + 16384) >> 15);
}

static void gfsk_rx_il2p_cb(void *user, const uint8_t *frame, uint16_t len)
{
    gfsk_rx_t *rx = (gfsk_rx_t *)user;

    if (rx == 0) {
        return;
    }
    rx->frames++;
    if (rx->callback != 0) {
        rx->callback(rx->user, frame, len);
    }
}

static void gfsk_rx_energy_block(gfsk_rx_t *rx, int32_t filtered)
{
    uint32_t mag = (filtered < 0) ? (uint32_t)(-filtered) :
                                    (uint32_t)filtered;
    uint32_t block_avg;

    rx->energy_sum += mag;
    rx->energy_count++;
    if (rx->energy_count < (uint16_t)GFSK_RX_ENERGY_BLOCK) {
        return;
    }
    block_avg = rx->energy_sum >> 10; /* /1024 */
    rx->energy_sum = 0ul;
    rx->energy_count = 0u;
    if (rx->energy_seed > 0u) {
        rx->energy_seed--;
        if ((int32_t)block_avg > rx->energy_floor) {
            rx->energy_floor = (int32_t)block_avg;
        }
        if (rx->energy_floor < 1) {
            rx->energy_floor = 1;
        }
        return;
    }
    {
        int32_t diff = (int32_t)block_avg - rx->energy_floor;

        if (diff < 0) {
            rx->energy_floor += (diff * 205) >> 10;
        } else {
            rx->energy_floor += (diff * 2) >> 10;
        }
        if (rx->energy_floor < 1) {
            rx->energy_floor = 1;
        }
    }
    if ((int32_t)block_avg >= rx->energy_floor * 2) {
        rx->energy_busy = 1u;
        rx->energy_hold = 4u;
    } else if ((int32_t)block_avg < rx->energy_floor +
               (rx->energy_floor >> 1)) {
        if (rx->energy_busy != 0u) {
            if (rx->energy_hold > 0u) {
                rx->energy_hold--;
            }
            if (rx->energy_hold == 0u) {
                rx->energy_busy = 0u;
            }
        }
    }
    rx->dcd = rx->energy_busy;
}

static void gfsk_rx_decide_level(gfsk_rx_t *rx, uint8_t level)
{
    rx->symbols++;
    if (rx->mode == GFSK_RX_MODE2 || rx->mode == GFSK_RX_MODE4) {
        il2p_deframer_push_bit(&rx->il2p, level);
        return;
    }
    {
        uint8_t scr = (uint8_t)((level ^ (rx->descr_state >> 16) ^
                                 (rx->descr_state >> 11)) & 1u);
        uint8_t bit;

        rx->descr_state = ((rx->descr_state << 1) | (uint32_t)level) &
                          0x1FFFFul;
        bit = (uint8_t)((scr == rx->nrzi_prev) ? 1u : 0u);
        rx->nrzi_prev = scr;
        if (hdlc_rx_bit(&rx->hdlc, bit)) {
            uint16_t len = rx->hdlc.frame_len;

            if (len >= 3u && len <= (uint16_t)sizeof(rx->frame) &&
                ax25_check_frame(rx->frame, len)) {
                rx->frames++;
                if (rx->callback != 0) {
                    rx->callback(rx->user, rx->frame,
                                 (uint16_t)(len - 2u));
                }
            } else {
                rx->crc_failures++;
            }
            hdlc_rx_rebind(&rx->hdlc, rx->frame,
                           (uint16_t)sizeof(rx->frame));
        }
    }
}

static void gfsk_rx_point(gfsk_rx_t *rx, int32_t value)
{
    int32_t d;
    int32_t excess;
    uint8_t level;

    d = value - rx->peak_high;
    if (value > rx->peak_high) {
        rx->peak_high += scale_q15_sym(d, GFSK_RX_ENVELOPE_ATTACK);
    } else {
        rx->peak_high += scale_q15_sym(d, GFSK_RX_ENVELOPE_DECAY);
    }
    d = value - rx->peak_low;
    if (value < rx->peak_low) {
        rx->peak_low += scale_q15_sym(d, GFSK_RX_ENVELOPE_ATTACK);
    } else {
        rx->peak_low += scale_q15_sym(d, GFSK_RX_ENVELOPE_DECAY);
    }
    excess = value - ((rx->peak_high + rx->peak_low) >> 1);
    level = (excess > 0) ? 1u : 0u;

    rx->phase_q24 += GFSK_RX_DPLL_INC;
    if (rx->phase_q24 >= GFSK_RX_DPLL_HALF) {
        rx->phase_q24 -= GFSK_RX_DPLL_ONE;
        gfsk_rx_decide_level(rx, level);
    }
    if (level != rx->last_level) {
        rx->last_level = level;
        rx->phase_q24 = (int32_t)(((int64_t)rx->phase_q24 *
                                   GFSK_RX_DPLL_INERTIA) >> 15);
    }
}

int gfsk_rx_init(gfsk_rx_t *rx, uint8_t mode, gfsk_rx_frame_cb_t callback,
                 void *user)
{
    if (rx == 0) {
        return GFSK_RX_ERR_ARG;
    }
    if (mode == GFSK_RX_MODE0 || mode == GFSK_RX_MODE2) {
        rx->samples_per_bit = 6u;
        rx->upsample = 2u;
        rx->coeff = gfsk_lpf_mode9600;
    } else if (mode == GFSK_RX_MODE4) {
        rx->samples_per_bit = 12u;
        rx->upsample = 1u;
        rx->coeff = gfsk_lpf_mode4800;
    } else {
        return GFSK_RX_ERR_MODE;
    }
    memset(rx, 0, sizeof(*rx));
    rx->mode = mode;
    rx->callback = callback;
    rx->user = user;
    if (mode == GFSK_RX_MODE0 || mode == GFSK_RX_MODE2) {
        rx->samples_per_bit = 6u;
        rx->upsample = 2u;
        rx->coeff = gfsk_lpf_mode9600;
    } else {
        rx->samples_per_bit = 12u;
        rx->upsample = 1u;
        rx->coeff = gfsk_lpf_mode4800;
    }
    rx->energy_floor = 1;
    rx->energy_seed = 8u;
    if (mode == GFSK_RX_MODE0) {
        hdlc_rx_init(&rx->hdlc, rx->frame,
                     (uint16_t)sizeof(rx->frame));
        rx->descr_state = 0ul;
        rx->nrzi_prev = 0u;
    } else {
        il2p_deframer_init(&rx->il2p, gfsk_rx_il2p_cb, rx);
    }
    return GFSK_RX_OK;
}

void gfsk_rx_reset(gfsk_rx_t *rx)
{
    uint8_t mode;
    gfsk_rx_frame_cb_t callback;
    void *user;

    if (rx == 0) {
        return;
    }
    mode = rx->mode;
    callback = rx->callback;
    user = rx->user;
    (void)gfsk_rx_init(rx, mode, callback, user);
}

int gfsk_rx_push_sample(gfsk_rx_t *rx, int16_t sample)
{
    uint8_t pos;
    int32_t acc;
    int32_t v;
    int32_t filtered;

    if (rx == 0) {
        return GFSK_RX_ERR_ARG;
    }
    if (rx->mode != GFSK_RX_MODE0 && rx->mode != GFSK_RX_MODE2 &&
        rx->mode != GFSK_RX_MODE4) {
        return GFSK_RX_ERR_ARG;
    }
    rx->samples++;

    pos = rx->hist_pos;
    rx->hist[pos] = sample;
    rx->hist[pos + GFSK_RX_FILTER_TAPS] = sample;
    pos++;
    if (pos >= GFSK_RX_FILTER_TAPS) {
        pos = 0u;
    }
    rx->hist_pos = pos;
#ifdef __XC16__
    acc = dsp_fir_i32_asm(&rx->hist[pos], rx->coeff,
                          GFSK_RX_FILTER_TAPS);
#else
    {
        uint16_t i;

        acc = 0;
        for (i = 0u; i < GFSK_RX_FILTER_TAPS; i++) {
            acc += (int32_t)rx->hist[pos + i] *
                   (int32_t)rx->coeff[i];
        }
    }
#endif
    v = (acc + 16384) >> 15;
    filtered = v;
    gfsk_rx_energy_block(rx, filtered);

    if (rx->upsample == 2u) {
        int32_t mid = rx->prev_filtered +
                      ((filtered - rx->prev_filtered) >> 1);

        gfsk_rx_point(rx, mid);
        gfsk_rx_point(rx, filtered);
    } else {
        gfsk_rx_point(rx, filtered);
    }
    rx->prev_filtered = filtered;
    return GFSK_RX_OK;
}

void gfsk_rx_push_block(gfsk_rx_t *rx, const int16_t *samples, uint32_t count)
{
    uint32_t i;

    if (rx == 0 || samples == 0) {
        return;
    }
    for (i = 0ul; i < count; i++) {
        (void)gfsk_rx_push_sample(rx, samples[i]);
    }
}

void gfsk_rx_get_stats(const gfsk_rx_t *rx, gfsk_rx_stats_t *out)
{
    if (rx == 0 || out == 0) {
        return;
    }
    out->frames = rx->frames;
    out->samples = rx->samples;
    out->symbols = rx->symbols;
    if (rx->mode == GFSK_RX_MODE0) {
        out->rs_failures = 0ul;
        out->crc_failures = rx->crc_failures;
        out->format_failures = 0ul;
    } else {
        out->rs_failures = rx->il2p.rs_failures;
        out->crc_failures = rx->il2p.crc_failures;
        out->format_failures = rx->il2p.format_failures;
    }
    out->dcd = rx->dcd;
    out->energy_busy = rx->energy_busy;
}
