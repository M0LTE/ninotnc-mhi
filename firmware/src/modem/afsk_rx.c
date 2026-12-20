/*
 * Fixed-point AFSK receivers for NinoTNC modes 7, 12 and 14.
 */
#include "afsk_rx.h"

#include <string.h>

#include "afsk_tables.inc"

#define AFSK_RX_INC_1200 0x05555555ul
#define AFSK_RX_INC_2200 0x09C71C72ul
#define AFSK_RX_NCO_1700 126761188ul
#define AFSK_RX_DPLL_INC 1398101L /* 2^24 / 12 samples per symbol */
#define AFSK_RX_DPLL_ONE 16777216L
#define AFSK_RX_DPLL_HALF 8388608L
#define AFSK_RX_DPLL_INERTIA 24248L /* 0.74 Q15 */
#define AFSK_RX_ENVELOPE_ATTACK 2185L /* 0.08 * 10/12 Q15 */
#define AFSK_RX_ENVELOPE_DECAY 22L /* 0.0008 * 10/12 Q15 */
#define AFSK_RX_ENERGY_BLOCK 128u
#define AFSK_RX_MODE7_DCD_THRESHOLD 6000

#ifdef __XC16__
extern int32_t dsp_fir_i32_asm(const int16_t *samples, const int16_t *coeff,
                               uint16_t count);
#endif

static int32_t clamp_i32_afsk(int32_t v, int32_t lo, int32_t hi)
{
    if (v > hi) {
        return hi;
    }
    if (v < lo) {
        return lo;
    }
    return v;
}

/* Multiply by a Q15 constant with symmetric rounding toward zero. This
 * keeps small envelope updates proportional instead of turning tiny
 * negative deltas into a -1 creep on every sample. */
static int32_t scale_q15_sym(int32_t v, int32_t k)
{
    if (v >= 0) {
        return (v * k + 16384) >> 15;
    }
    return -(((-v) * k + 16384) >> 15);
}

static int32_t u32_to_i32_afsk(uint32_t v)
{
    if (v <= 0x7FFFFFFFul) {
        return (int32_t)v;
    }
    return -(int32_t)(~v) - 1;
}

static void afsk_rx_il2p_cb(void *user, const uint8_t *frame, uint16_t len)
{
    afsk_rx_t *rx = (afsk_rx_t *)user;

    if (rx == 0) {
        return;
    }
    rx->frames++;
    if (rx->callback != 0) {
        rx->callback(rx->user, frame, len);
    }
}

static void afsk_rx_decide_level(afsk_rx_t *rx, uint8_t level)
{
    if (rx->mode == AFSK_RX_MODE14 || rx->mode == AFSK_RX_MODE7) {
        rx->symbols++;
        il2p_deframer_push_bit(&rx->il2p, level);
        return;
    }
    {
        uint8_t bit = (uint8_t)((level == rx->nrzi_prev) ? 1u : 0u);

        rx->nrzi_prev = level;
        rx->symbols++;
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

static void afsk_rx_energy_block(afsk_rx_t *rx, uint32_t pwr)
{
    uint32_t block_avg;

    rx->energy_sum += (pwr >> 8);
    rx->energy_count++;
    if (rx->energy_count < (uint16_t)AFSK_RX_ENERGY_BLOCK) {
        return;
    }
    block_avg = rx->energy_sum >> 7; /* /128 */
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
    if ((int32_t)block_avg >= rx->energy_floor * 4) {
        rx->energy_busy = 1u;
        rx->energy_hold = 3u;
    } else if ((int32_t)block_avg < rx->energy_floor * 2) {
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

static void afsk_rx_disc_process(afsk_rx_t *rx, int32_t ii, int32_t qq)
{
    uint32_t pwr = (uint32_t)(ii * ii + qq * qq);

    afsk_rx_energy_block(rx, pwr);

    if (rx->have_prev_iq == 0u) {
        rx->prev_i = ii;
        rx->prev_q = qq;
        rx->have_prev_iq = 1u;
        return;
    }
    {
        int32_t cross = rx->prev_i * qq - rx->prev_q * ii;
        int32_t disc = cross >> 12;
        int32_t d;
        int32_t threshold;
        int32_t excess;
        uint8_t level;

        rx->prev_i = ii;
        rx->prev_q = qq;

        d = disc - rx->peak_high;
        if (disc > rx->peak_high) {
            rx->peak_high += scale_q15_sym(d, AFSK_RX_ENVELOPE_ATTACK);
        } else {
            rx->peak_high += scale_q15_sym(d, AFSK_RX_ENVELOPE_DECAY);
        }
        d = disc - rx->peak_low;
        if (disc < rx->peak_low) {
            rx->peak_low += scale_q15_sym(d, AFSK_RX_ENVELOPE_ATTACK);
        } else {
            rx->peak_low += scale_q15_sym(d, AFSK_RX_ENVELOPE_DECAY);
        }
        threshold = (rx->peak_high + rx->peak_low) >> 1;
        excess = disc - threshold;
        level = (excess > 0) ? 1u : 0u;

        rx->phase_q24 += AFSK_RX_DPLL_INC;
        if (rx->phase_q24 >= AFSK_RX_DPLL_HALF) {
            rx->phase_q24 -= AFSK_RX_DPLL_ONE;
            afsk_rx_decide_level(rx, level);
        }
        if (level != rx->last_level) {
            rx->last_level = level;
            rx->phase_q24 = (int32_t)(((int64_t)rx->phase_q24 *
                                       AFSK_RX_DPLL_INERTIA) >> 15);
        }
    }
}

static int afsk_rx_push_mode7(afsk_rx_t *rx, int16_t sample)
{
    int32_t diff = (int32_t)sample * 256L - rx->dc_q8;
    int32_t x;
    uint32_t im;
    uint32_t is;
    int16_t c_m;
    int16_t s_m;
    int16_t c_s;
    int16_t s_s;
    int16_t nm0;
    int16_t nm1;
    int16_t ns0;
    int16_t ns1;
    uint8_t k;
    int32_t mi;
    int32_t mq;
    int32_t si;
    int32_t sq;
    int32_t em;
    int32_t es;
    uint8_t tone;

    rx->dc_q8 += diff >> 8;
    x = (int32_t)sample - (rx->dc_q8 >> 8);

    rx->phase_mark += AFSK_RX_INC_1200;
    rx->phase_space += AFSK_RX_INC_2200;
    im = (rx->phase_mark >> 22) & 1023ul;
    is = (rx->phase_space >> 22) & 1023ul;
    s_m = afsk_sin_q15[im];
    c_m = afsk_sin_q15[(im + 256ul) & 1023ul];
    s_s = afsk_sin_q15[is];
    c_s = afsk_sin_q15[(is + 256ul) & 1023ul];

    nm0 = (int16_t)((x * (int32_t)s_m + 16384) >> 15);
    nm1 = (int16_t)((x * (int32_t)c_m + 16384) >> 15);
    ns0 = (int16_t)((x * (int32_t)s_s + 16384) >> 15);
    ns1 = (int16_t)((x * (int32_t)c_s + 16384) >> 15);

    k = rx->mix_idx;
    rx->sum_mi += (int32_t)nm0 - (int32_t)rx->mix_mark[k][0];
    rx->sum_mq += (int32_t)nm1 - (int32_t)rx->mix_mark[k][1];
    rx->sum_si += (int32_t)ns0 - (int32_t)rx->mix_space[k][0];
    rx->sum_sq += (int32_t)ns1 - (int32_t)rx->mix_space[k][1];
    rx->mix_mark[k][0] = nm0;
    rx->mix_mark[k][1] = nm1;
    rx->mix_space[k][0] = ns0;
    rx->mix_space[k][1] = ns1;
    k++;
    if (k == 48u) {
        k = 0u;
    }
    rx->mix_idx = k;

    mi = rx->sum_mi >> 8;
    mq = rx->sum_mq >> 8;
    si = rx->sum_si >> 8;
    sq = rx->sum_sq >> 8;
    em = mi * mi + mq * mq;
    es = si * si + sq * sq;
    tone = (uint8_t)(em > es);

    rx->energy_avg += ((em + es) - rx->energy_avg) >> 5;
    if (rx->energy_avg > AFSK_RX_MODE7_DCD_THRESHOLD) {
        rx->dcd = 1u;
        rx->energy_busy = 1u;
    } else {
        rx->dcd = 0u;
        rx->energy_busy = 0u;
    }

    if (rx->have_prev_tone == 0u) {
        rx->have_prev_tone = 1u;
        rx->bit_phase = 0u;
    } else if (tone != rx->tone_prev) {
        rx->bit_phase = 0u;
    } else {
        rx->bit_phase++;
        if (rx->bit_phase >= 48u) {
            rx->bit_phase = 0u;
        }
    }
    rx->tone_prev = tone;

    if (rx->bit_phase == 24u) {
        uint8_t emit = rx->have_last_tone;

        rx->last_tone = tone;
        rx->have_last_tone = 1u;
        if (emit != 0u) {
            afsk_rx_decide_level(rx, tone);
        }
    }
    return AFSK_RX_OK;
}

static int afsk_rx_push_300(afsk_rx_t *rx, int16_t sample)
{
    int32_t diff = (int32_t)sample * 256L - rx->dc_q8;
    int32_t x;
    uint32_t idx;
    int32_t sn;
    int32_t cs;
    int32_t mi;
    int32_t mq;
    uint32_t vi;
    uint32_t vq;
    uint32_t t;
    int32_t ai;
    int32_t aq;

    rx->dc_q8 += diff >> 8;
    x = (int32_t)sample - (rx->dc_q8 >> 8);

    rx->nco_phase += AFSK_RX_NCO_1700;
    idx = (rx->nco_phase >> 22) & 1023ul;
    sn = (int32_t)afsk_sin_q15[idx];
    cs = (int32_t)afsk_sin_q15[(idx + 256ul) & 1023ul];
    mi = (x * sn + 16384) >> 15;
    mq = (x * cs + 16384) >> 15;

    /* Order-4 CIC integrators, modulo 2^32. */
    vi = (uint32_t)mi;
    vq = (uint32_t)mq;
    t = rx->cic_int_i[0] + vi;
    rx->cic_int_i[0] = t;
    vi = t;
    t = rx->cic_int_i[1] + vi;
    rx->cic_int_i[1] = t;
    vi = t;
    t = rx->cic_int_i[2] + vi;
    rx->cic_int_i[2] = t;
    vi = t;
    t = rx->cic_int_i[3] + vi;
    rx->cic_int_i[3] = t;
    vi = t;
    t = rx->cic_int_q[0] + vq;
    rx->cic_int_q[0] = t;
    vq = t;
    t = rx->cic_int_q[1] + vq;
    rx->cic_int_q[1] = t;
    vq = t;
    t = rx->cic_int_q[2] + vq;
    rx->cic_int_q[2] = t;
    vq = t;
    t = rx->cic_int_q[3] + vq;
    rx->cic_int_q[3] = t;
    vq = t;

    rx->cic_count++;
    if (rx->cic_count < 8u) {
        return AFSK_RX_OK;
    }
    rx->cic_count = 0u;

    t = vi;
    vi = t - rx->cic_comb_i[0];
    rx->cic_comb_i[0] = t;
    t = vi;
    vi = t - rx->cic_comb_i[1];
    rx->cic_comb_i[1] = t;
    t = vi;
    vi = t - rx->cic_comb_i[2];
    rx->cic_comb_i[2] = t;
    t = vi;
    vi = t - rx->cic_comb_i[3];
    rx->cic_comb_i[3] = t;
    t = vq;
    vq = t - rx->cic_comb_q[0];
    rx->cic_comb_q[0] = t;
    t = vq;
    vq = t - rx->cic_comb_q[1];
    rx->cic_comb_q[1] = t;
    t = vq;
    vq = t - rx->cic_comb_q[2];
    rx->cic_comb_q[2] = t;
    t = vq;
    vq = t - rx->cic_comb_q[3];
    rx->cic_comb_q[3] = t;
    ai = clamp_i32_afsk((u32_to_i32_afsk(vi) + 2048) >> 12,
                        -16384, 16384);
    aq = clamp_i32_afsk((u32_to_i32_afsk(vq) + 2048) >> 12,
                        -16384, 16384);

    {
        uint8_t head = rx->fir_head;

        rx->fir_i[head] = (int16_t)ai;
        rx->fir_i[head + AFSK_RX_LPF_TAPS] = (int16_t)ai;
        rx->fir_q[head] = (int16_t)aq;
        rx->fir_q[head + AFSK_RX_LPF_TAPS] = (int16_t)aq;
        head++;
        if (head >= AFSK_RX_LPF_TAPS) {
            head = 0u;
        }
        rx->fir_head = head;
        rx->fir_decim ^= 1u;
        if (rx->fir_decim == 0u) {
            int32_t fi;
            int32_t fq;

#ifdef __XC16__
            fi = dsp_fir_i32_asm(&rx->fir_i[head], afsk300_rx_lpf,
                                 AFSK_RX_LPF_TAPS);
            fq = dsp_fir_i32_asm(&rx->fir_q[head], afsk300_rx_lpf,
                                 AFSK_RX_LPF_TAPS);
#else
            fi = 0;
            fq = 0;
            {
                uint8_t i;

                for (i = 0u; i < AFSK_RX_LPF_TAPS; i++) {
                    fi += (int32_t)rx->fir_i[head + i] *
                          (int32_t)afsk300_rx_lpf[i];
                    fq += (int32_t)rx->fir_q[head + i] *
                          (int32_t)afsk300_rx_lpf[i];
                }
            }
#endif
            fi = clamp_i32_afsk((fi + 16384) >> 15, -16384, 16384);
            fq = clamp_i32_afsk((fq + 16384) >> 15, -16384, 16384);
            afsk_rx_disc_process(rx, fi, fq);
        }
    }
    return AFSK_RX_OK;
}

int afsk_rx_init(afsk_rx_t *rx, uint8_t mode, afsk_rx_frame_cb_t callback,
                 void *user)
{
    if (rx == 0) {
        return AFSK_RX_ERR_ARG;
    }
    if (mode != AFSK_RX_MODE7 && mode != AFSK_RX_MODE12 &&
        mode != AFSK_RX_MODE14) {
        return AFSK_RX_ERR_MODE;
    }
    memset(rx, 0, sizeof(*rx));
    rx->mode = mode;
    rx->callback = callback;
    rx->user = user;
    rx->dc_q8 = 0;
    rx->phase_mark = 0x40000000ul;
    rx->phase_space = 0x40000000ul;
    rx->energy_floor = 1;
    rx->energy_seed = 8u;
    if (mode == AFSK_RX_MODE7 || mode == AFSK_RX_MODE14) {
        il2p_deframer_init(&rx->il2p, afsk_rx_il2p_cb, rx);
    } else {
        hdlc_rx_init(&rx->hdlc, rx->frame,
                     (uint16_t)sizeof(rx->frame));
        rx->nrzi_prev = 0u;
    }
    return AFSK_RX_OK;
}

void afsk_rx_reset(afsk_rx_t *rx)
{
    uint8_t mode;
    afsk_rx_frame_cb_t callback;
    void *user;

    if (rx == 0) {
        return;
    }
    mode = rx->mode;
    callback = rx->callback;
    user = rx->user;
    (void)afsk_rx_init(rx, mode, callback, user);
}

int afsk_rx_push_sample(afsk_rx_t *rx, int16_t sample)
{
    if (rx == 0) {
        return AFSK_RX_ERR_ARG;
    }
    if (rx->mode != AFSK_RX_MODE7 && rx->mode != AFSK_RX_MODE12 &&
        rx->mode != AFSK_RX_MODE14) {
        return AFSK_RX_ERR_ARG;
    }
    rx->samples++;
    if (rx->mode == AFSK_RX_MODE7) {
        return afsk_rx_push_mode7(rx, sample);
    }
    return afsk_rx_push_300(rx, sample);
}

void afsk_rx_push_block(afsk_rx_t *rx, const int16_t *samples, uint32_t count)
{
    uint32_t i;

    if (rx == 0 || samples == 0) {
        return;
    }
    for (i = 0ul; i < count; i++) {
        (void)afsk_rx_push_sample(rx, samples[i]);
    }
}

void afsk_rx_get_stats(const afsk_rx_t *rx, afsk_rx_stats_t *out)
{
    if (rx == 0 || out == 0) {
        return;
    }
    out->frames = rx->frames;
    out->samples = rx->samples;
    out->symbols = rx->symbols;
    if (rx->mode == AFSK_RX_MODE12) {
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
