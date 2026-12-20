/*
 * Portable fixed-point PSK receiver for NinoTNC modes 5, 8, 9, 10 and 11.
 *
 * C99, integer only, fixed state, no allocation, no recursion. See
 * qpsk_rx.h for the processing chain and API.
 */
#include "qpsk_rx.h"

#include <string.h>

#include "qpsk_rx_tables.inc"

/* Angle units: 2^24 units = 2*pi radians. */
#define BRADS_HALF_CIRCLE ((int32_t)8388608L)  /* pi */
#define BRADS_QUARTER_CIRCLE ((int32_t)4194304L) /* pi/2 */
#define BRADS_MAX_SEED ((int32_t)2097152L)      /* pi/4 */
#define BRADS_MAX_TRACK ((int32_t)419430L)      /* pi/20, modes 9/11 */
#define BRADS_MAX_TRACK5 ((int32_t)1048576L)    /* pi/8, mode 5 */
#define BRADS_MAX_TRACK_BPSK ((int32_t)838861L) /* pi/10, modes 8/10 */
#define BRADS_MAX_SEED_BPSK BRADS_QUARTER_CIRCLE /* pi/2, modes 8/10 */

/* NCO increments for 57600 Hz: 1500 Hz and 1650 Hz. */
#define QPSK_RX_NCO_1500 111848107ul
#define QPSK_RX_NCO_1650 123032917ul

/* Decision feedback constants (Q15, matching pdn's deployed path). */
#define REF_MEMORY_NEW 1638L /* 0.05 * 32768 */
#define TRACK_LEAK_Q15 32113L /* 0.98 * 32768 */
#define SEED_DECAY_MODE9 32732L /* exp(-1/900) * 32768 */
#define SEED_DECAY_MODE5 32762L /* exp(-1/5400) * 32768 */
#define SEED_DECAY_1200 32759L /* exp(-1/3600) * 32768 */

/* DCD thresholds in Q15. */
#define DCD_ASSERT_Q15 18022L /* 0.55 */
#define DCD_RELEASE_Q15 3277L /* 0.10 */

/* 4th-power offset window exponential rate: 1/16 per symbol. */
#define OFFSET_WINDOW_SHIFT 4

static int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi)
{
    if (v > hi) {
        return hi;
    }
    if (v < lo) {
        return lo;
    }
    return v;
}

static int32_t abs_i32(int32_t v)
{
    return (v < 0) ? -v : v;
}

static uint8_t is_bpsk_mode(uint8_t mode)
{
    return (uint8_t)(((mode == QPSK_RX_MODE8) ||
                      (mode == QPSK_RX_MODE10)) ? 1u : 0u);
}

static int32_t u32_to_i32(uint32_t v)
{
    if (v <= 0x7FFFFFFFul) {
        return (int32_t)v;
    }
    return -(int32_t)(~v) - 1;
}

static uint32_t isqrt32(uint32_t v)
{
    uint32_t res = 0ul;
    uint32_t bit = 1ul << 30;

    while (bit > v) {
        bit >>= 2;
    }
    while (bit != 0ul) {
        if (v >= res + bit) {
            v -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

/* Normalises (re, im) to an approximately unit Q15 vector. Returns 0 for a
 * zero vector. The common power-of-two prescale keeps the 32-bit squares
 * in range for any input up to +/-2^30. */
static uint8_t normalize_q15(int32_t re, int32_t im, int32_t *ure,
                             int32_t *uim)
{
    int32_t m = abs_i32(re);
    int32_t ami = abs_i32(im);
    int32_t rs;
    int32_t is;
    int32_t sq;
    uint32_t root;
    int shift = 0;

    if (ami > m) {
        m = ami;
    }
    if (m == 0) {
        *ure = 0;
        *uim = 0;
        return 0u;
    }
    while (m > 16384) {
        m >>= 1;
        shift++;
    }
    rs = re >> shift;
    is = im >> shift;
    sq = rs * rs + is * is;
    if (sq <= 0) {
        *ure = 0;
        *uim = 0;
        return 0u;
    }
    root = isqrt32((uint32_t)sq);
    if (root == 0ul) {
        *ure = 0;
        *uim = 0;
        return 0u;
    }
    *ure = clamp_i32((int32_t)(((int32_t)rs * 32767L) / (int32_t)root),
                     -32767, 32767);
    *uim = clamp_i32((int32_t)(((int32_t)is * 32767L) / (int32_t)root),
                     -32767, 32767);
    return 1u;
}

/* Nearest quadrant of (re, im): 0 = +I, 1 = +Q, 2 = -I, 3 = -Q.
 * Matches round(atan2(im, re) / (pi/2)) & 3. */
static uint8_t nearest_quadrant(int32_t re, int32_t im)
{
    if (re >= 0) {
        if (im >= 0) {
            return (im > re) ? 1u : 0u;
        }
        return (-im > re) ? 3u : 0u;
    }
    if (im >= 0) {
        return (im > -re) ? 1u : 2u;
    }
    return (-im > -re) ? 3u : 2u;
}

/* Quarter-wave sine lookup for a 10-bit phase index (0..1023). */
static int32_t sin10_q15(uint16_t idx)
{
    uint8_t quadrant = (uint8_t)((idx >> 8) & 3u);
    uint16_t sub = (uint16_t)(idx & 255u);

    switch (quadrant) {
    case 0u:
        return (int32_t)qpsk_rx_sine_q15[sub];
    case 1u:
        return (int32_t)qpsk_rx_sine_q15[256u - sub];
    case 2u:
        return -(int32_t)qpsk_rx_sine_q15[sub];
    default:
        return -(int32_t)qpsk_rx_sine_q15[256u - sub];
    }
}

/* Sine of a 24-bit brad angle with linear interpolation between the 1024
 * table points. */
static int32_t sin_brads_q15(int32_t brads)
{
    uint32_t p = ((uint32_t)brads) & 0xFFFFFFul;
    uint16_t idx = (uint16_t)(p >> 14);
    int32_t frac = (int32_t)((p >> 6) & 0xFFul);
    int32_t v0 = sin10_q15(idx);
    int32_t v1 = sin10_q15((uint16_t)((idx + 1u) & 1023u));

    return v0 + (((v1 - v0) * frac) >> 8);
}

/* CORDIC vectoring atan2(y, x) for Q15 inputs, output in brads
 * (-2^23..2^23). Inputs are prescaled by 4096 for full internal precision. */
static int32_t cordic_atan2_q15(int32_t x_q15, int32_t y_q15)
{
    int32_t x = x_q15 * 4096L;
    int32_t y = y_q15 * 4096L;
    int32_t angle = 0;
    int i;

    if (x == 0 && y == 0) {
        return 0;
    }
    if (x < 0) {
        x = -x;
        y = -y;
        angle = BRADS_HALF_CIRCLE;
    }
    for (i = 0; i < 16; i++) {
        int32_t dx = x >> i;
        int32_t dy = y >> i;

        if (y > 0) {
            x = x + dy;
            y = y - dx;
            angle += qpsk_rx_atan_brads[i];
        } else if (y < 0) {
            x = x - dy;
            y = y + dx;
            angle -= qpsk_rx_atan_brads[i];
        }
    }
    if (angle > BRADS_HALF_CIRCLE) {
        angle -= (int32_t)16777216L;
    } else if (angle <= -BRADS_HALF_CIRCLE) {
        angle += (int32_t)16777216L;
    }
    return angle;
}

static void qpsk_rx_load_mode(qpsk_rx_t *rx, uint8_t mode)
{
    rx->mode = mode;
    if (mode == QPSK_RX_MODE9 || mode == QPSK_RX_MODE8) {
        rx->baud = 300u;
        rx->nco_inc = QPSK_RX_NCO_1500;
        rx->rrc = qpsk_rx_rrc_mode9;
        rx->energy_block_len = (uint32_t)(96ul); /* 40 ms at 2400 Hz */
    } else if (mode == QPSK_RX_MODE5) {
        rx->baud = 1800u;
        rx->nco_inc = QPSK_RX_NCO_1650;
        rx->rrc = qpsk_rx_rrc_mode5;
        rx->energy_block_len = (uint32_t)(576ul); /* 40 ms at 14400 Hz */
    } else {
        rx->baud = 1200u;
        rx->nco_inc = QPSK_RX_NCO_1500;
        rx->rrc = qpsk_rx_rrc_mode1200;
        rx->energy_block_len = (uint32_t)(384ul); /* 40 ms at 9600 Hz */
    }
}

static void rx_deframer_cb(void *user, const uint8_t *frame, uint16_t len)
{
    qpsk_rx_t *rx = (qpsk_rx_t *)user;

    if (rx != 0 && rx->callback != 0) {
        rx->callback(rx->user, frame, len);
    }
}

int qpsk_rx_init(qpsk_rx_t *rx, uint8_t mode, qpsk_rx_frame_cb_t callback,
                 void *user)
{
    if (rx == 0) {
        return QPSK_RX_ERR_ARG;
    }
    if (mode != QPSK_RX_MODE9 && mode != QPSK_RX_MODE5 &&
        mode != QPSK_RX_MODE11 && mode != QPSK_RX_MODE8 &&
        mode != QPSK_RX_MODE10) {
        return QPSK_RX_ERR_MODE;
    }
    memset(rx, 0, sizeof(*rx));
    qpsk_rx_load_mode(rx, mode);
    rx->callback = callback;
    rx->user = user;
    rx->dc_q8 = 0;
    rx->nco_phase = 0ul;
    rx->rot_cos_q15 = 32767;
    rx->rot_sin_q15 = 0;
    rx->energy_floor = 1;
    rx->energy_seed_blocks = 8u;
    il2p_deframer_init(&rx->deframer, rx_deframer_cb, rx);
    return QPSK_RX_OK;
}

void qpsk_rx_reset(qpsk_rx_t *rx)
{
    uint8_t mode;
    qpsk_rx_frame_cb_t callback;
    void *user;

    if (rx == 0) {
        return;
    }
    mode = rx->mode;
    callback = rx->callback;
    user = rx->user;
    (void)qpsk_rx_init(rx, mode, callback, user);
}

/* Clears burst state after the carrier has gone, and resets the deframer so
 * a partial frame cannot consume the next transmission. */
static void burst_reset(qpsk_rx_t *rx)
{
    il2p_deframer_reset(&rx->deframer);
    rx->off_re = 0;
    rx->off_im = 0;
    rx->avg_diff_mag = 0;
    rx->window_coherent = 0u;
    rx->seed_rot = 0;
    rx->tracked_rot = 0;
    rx->rot_cos_q15 = 32767;
    rx->rot_sin_q15 = 0;
    rx->ref_i = 0;
    rx->ref_q = 0;
    rx->ref_valid = 0u;
    rx->prev_abs = 0u;
    rx->prev_pol = 1u;
    rx->dcd_coh_q15 = 0;
    rx->dcd = 0u;
    rx->dcd_was = 0u;
    rx->prev_busy = 0u;
    rx->tracker_active = 0u;
    rx->quality_q15 = 0;
}

void qpsk_rx_get_stats(const qpsk_rx_t *rx, qpsk_rx_stats_t *out)
{
    if (rx == 0 || out == 0) {
        return;
    }
    out->frames = rx->deframer.frames_ok;
    out->rs_failures = rx->deframer.rs_failures;
    out->crc_failures = rx->deframer.crc_failures;
    out->format_failures = rx->deframer.format_failures;
    out->samples = rx->sample_count;
    out->symbols = rx->symbol_count;
    out->freq_offset_centihz = rx->freq_offset_centihz;
    out->quality_q15 = rx->quality_q15;
    out->dcd = rx->dcd;
    out->energy_busy = rx->energy_busy;
    out->carrier_busy = rx->carrier_busy;
}

int32_t qpsk_rx_frequency_offset_centihz(const qpsk_rx_t *rx)
{
    if (rx == 0) {
        return 0;
    }
    return rx->freq_offset_centihz;
}

uint8_t qpsk_rx_dcd(const qpsk_rx_t *rx)
{
    if (rx == 0) {
        return 0u;
    }
    return rx->dcd;
}

/* ------------------------------------------------------------------ */
/* CIC decimator helpers.                                             */
/* ------------------------------------------------------------------ */

/* CIC comb chain over low-rate samples. All integrator and comb state is
 * modulo 2^32 (unsigned) as required by CIC arithmetic; the final comb
 * output is converted to signed before the normalising shift. */
static void cic_comb4_shift(uint32_t *comb_i, uint32_t *comb_q, uint32_t in_i,
                            uint32_t in_q, uint8_t shift, int32_t limit,
                            int32_t *out_i, int32_t *out_q)
{
    uint32_t vi = in_i;
    uint32_t vq = in_q;
    int32_t add = (int32_t)1L << (shift - 1u);
    int32_t si;
    int32_t sq;
    int i;

    for (i = 0; i < 4; i++) {
        uint32_t ti = vi;
        uint32_t tq = vq;

        vi = ti - comb_i[i];
        vq = tq - comb_q[i];
        comb_i[i] = ti;
        comb_q[i] = tq;
    }
    si = (u32_to_i32(vi) + add) >> shift;
    sq = (u32_to_i32(vq) + add) >> shift;
    *out_i = clamp_i32(si, -limit, limit);
    *out_q = clamp_i32(sq, -limit, limit);
}

/* ------------------------------------------------------------------ */
/* Energy / channel-busy detector (40 ms blocks, QPSK in-band power). */
/* ------------------------------------------------------------------ */

static void energy_process(qpsk_rx_t *rx, int16_t zi, int16_t zq)
{
    int32_t pwr = (int32_t)zi * (int32_t)zi + (int32_t)zq * (int32_t)zq;

    rx->energy_block_sum += (int64_t)pwr;
    rx->energy_block_samples++;
    if (rx->energy_block_samples < rx->energy_block_len) {
        return;
    }
    {
        int32_t block_avg =
            (int32_t)(rx->energy_block_sum / (int64_t)rx->energy_block_len);

        rx->energy_block_sum = 0;
        rx->energy_block_samples = 0u;
        if (rx->energy_seed_blocks > 0u) {
            rx->energy_seed_blocks--;
            if (block_avg > rx->energy_floor) {
                rx->energy_floor = block_avg;
            }
            if (rx->energy_floor < 1) {
                rx->energy_floor = 1;
            }
            return;
        }
        {
            int64_t diff = (int64_t)block_avg - (int64_t)rx->energy_floor;

            if (diff < 0) {
                rx->energy_floor +=
                    (int32_t)((diff * 205) / 1024); /* down ~0.2 */
            } else {
                rx->energy_floor +=
                    (int32_t)((diff * 2) / 1024); /* up ~0.002 */
            }
            if (rx->energy_floor < 1) {
                rx->energy_floor = 1;
            }
            if ((int64_t)block_avg >= ((int64_t)rx->energy_floor << 2)) {
                rx->energy_busy = 1u;
                rx->energy_hold = 3u;
            } else if ((int64_t)block_avg <
                       ((int64_t)rx->energy_floor << 1)) {
                if (rx->energy_busy) {
                    if (rx->energy_hold > 0u) {
                        rx->energy_hold--;
                    }
                    if (rx->energy_hold == 0u) {
                        rx->energy_busy = 0u;
                    }
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* Carrier offset window, DCD, rotation and decision.                 */
/* ------------------------------------------------------------------ */

static void offset_window_update(qpsk_rx_t *rx, int32_t ure, int32_t uim)
{
    int32_t sr = (ure * ure - uim * uim) >> 15;
    int32_t si = (ure * uim) >> 14;
    int32_t fre;
    int32_t fi;
    uint8_t shift = (rx->mode == QPSK_RX_MODE5) ? 6u : 4u;
    int32_t round = (int32_t)1L << (shift - 1u);

    sr = clamp_i32(sr, -32767, 32767);
    si = clamp_i32(si, -32767, 32767);
    if (is_bpsk_mode(rx->mode)) {
        rx->off_re += (sr - rx->off_re + round) >> shift;
        rx->off_im += (si - rx->off_im + round) >> shift;
    } else {
        fre = (sr * sr - si * si) >> 15;
        fi = (sr * si) >> 14;
        fre = clamp_i32(fre, -32767, 32767);
        fi = clamp_i32(fi, -32767, 32767);
        rx->off_re += (fre - rx->off_re + round) >> shift;
        rx->off_im += (fi - rx->off_im + round) >> shift;
    }
    rx->off_re = clamp_i32(rx->off_re, -32767, 32767);
    rx->off_im = clamp_i32(rx->off_im, -32767, 32767);
}

static uint32_t offset_coherence(const qpsk_rx_t *rx)
{
    uint32_t sq = (uint32_t)(rx->off_re * rx->off_re) +
                  (uint32_t)(rx->off_im * rx->off_im);

    return isqrt32(sq);
}

static void dcd_on_decision(qpsk_rx_t *rx, int32_t re, int32_t im)
{
    int32_t ure;
    int32_t uim;
    int32_t c_q15;

    if (!normalize_q15(re, im, &ure, &uim)) {
        c_q15 = -32768;
    } else {
        int32_t re2 = ure * ure;
        int32_t im2 = uim * uim;
        int32_t s = re2 + im2;
        int32_t cos2;

        if (s <= 0) {
            c_q15 = -32768;
        } else {
            int32_t denom = s >> 15;

            if (denom <= 0) {
                denom = 1;
            }
            cos2 = (re2 - im2) / denom;
            cos2 = clamp_i32(cos2, -32767, 32767);
            {
                int32_t sq = (cos2 * cos2) >> 15;
                c_q15 = 2 * sq - 32768;
            }
            c_q15 = clamp_i32(c_q15, -32768, 32767);
        }
    }
    rx->dcd_coh_q15 += (c_q15 - rx->dcd_coh_q15 + 16) >> 5;
    rx->dcd_coh_q15 = clamp_i32(rx->dcd_coh_q15, -32768, 32767);
    if (rx->dcd_coh_q15 >= DCD_ASSERT_Q15) {
        rx->dcd = 1u;
    } else if (rx->dcd_coh_q15 <= DCD_RELEASE_Q15) {
        rx->dcd = 0u;
    }
}

static void dcd_on_bpsk_decision(qpsk_rx_t *rx, int32_t re, int32_t im)
{
    int32_t ure;
    int32_t uim;
    int32_t c_q15;

    if (!normalize_q15(re, im, &ure, &uim)) {
        c_q15 = -32768;
    } else {
        int64_t re2 = (int64_t)ure * (int64_t)ure;
        int64_t im2 = (int64_t)uim * (int64_t)uim;
        int64_t s = re2 + im2;

        if (s <= 0) {
            c_q15 = -32768;
        } else {
            c_q15 = (int32_t)(((re2 - im2) * 32767ll) / s);
            c_q15 = clamp_i32(c_q15, -32768, 32767);
        }
    }
    rx->dcd_coh_q15 += (c_q15 - rx->dcd_coh_q15 + 16) >> 5;
    rx->dcd_coh_q15 = clamp_i32(rx->dcd_coh_q15, -32768, 32767);
    if (rx->dcd_coh_q15 >= DCD_ASSERT_Q15) {
        rx->dcd = 1u;
    } else if (rx->dcd_coh_q15 <= DCD_RELEASE_Q15) {
        rx->dcd = 0u;
    }
}

static void update_burst_state(qpsk_rx_t *rx)
{
    uint32_t coh = offset_coherence(rx);
    uint8_t wc;

    if (rx->window_coherent) {
        wc = (coh >= 8192ul) ? 1u : 0u;
    } else {
        wc = (coh >= 16384ul) ? 1u : 0u;
    }
    if (wc && !rx->window_coherent) {
        uint8_t bpsk = is_bpsk_mode(rx->mode);
        int32_t ang = cordic_atan2_q15(rx->off_re, rx->off_im);
        int32_t seed = bpsk ? (ang / 2) : (ang / 4);
        int32_t limit = bpsk ? BRADS_MAX_SEED_BPSK : BRADS_MAX_SEED;

        seed = clamp_i32(seed, -limit, limit);
        rx->seed_rot = seed;
        rx->tracked_rot = 0;
        if (bpsk) {
            rx->ref_valid = 0u;
            rx->prev_pol = 1u;
        }
    }
    rx->window_coherent = wc;

    if (rx->dcd_was && !rx->dcd) {
        rx->seed_rot = 0;
    }
    rx->dcd_was = rx->dcd;

    if (!rx->dcd) {
        rx->tracked_rot = (int32_t)(((int64_t)rx->tracked_rot *
                                     (int64_t)TRACK_LEAK_Q15) >> 15);
        if (!wc) {
            int32_t decay;

            if (rx->mode == QPSK_RX_MODE9 || rx->mode == QPSK_RX_MODE8) {
                decay = (int32_t)SEED_DECAY_MODE9;
            } else if (rx->mode == QPSK_RX_MODE5) {
                decay = (int32_t)SEED_DECAY_MODE5;
            } else {
                decay = (int32_t)SEED_DECAY_1200;
            }
            rx->seed_rot = (int32_t)(((int64_t)rx->seed_rot *
                                      (int64_t)decay) >> 15);
        }
    }
    if (rx->energy_busy && !rx->energy_was_busy && !rx->dcd && !wc) {
        rx->tracked_rot = 0;
    }
    rx->energy_was_busy = rx->energy_busy;
    rx->tracker_active =
        (uint8_t)((rx->dcd || wc || rx->energy_busy) ? 1u : 0u);

    {
        int32_t rho = rx->seed_rot + rx->tracked_rot;

        rx->rot_sin_q15 = sin_brads_q15(rho);
        rx->rot_cos_q15 = sin_brads_q15(rho + BRADS_QUARTER_CIRCLE);
    }

    if (coh >= 16384ul) {
        int32_t ang = cordic_atan2_q15(rx->off_re, rx->off_im);
        int64_t num = (int64_t)ang * (int64_t)rx->baud * 100LL;
        int64_t den = is_bpsk_mode(rx->mode) ? 33554432ll : 67108864ll;

        rx->freq_offset_centihz = (int32_t)(num / den);
    }
    rx->quality_q15 = rx->dcd_coh_q15;
}

static void emit_symbol(qpsk_rx_t *rx, uint8_t change)
{
    static const uint8_t quadrant_to_dibit[4] = { 3u, 2u, 0u, 1u };
    uint8_t busy = (uint8_t)((rx->dcd || rx->energy_busy) ? 1u : 0u);

    if (rx->prev_busy && !busy) {
        burst_reset(rx);
    }
    rx->prev_busy = busy;
    rx->carrier_busy = busy;
    if (is_bpsk_mode(rx->mode)) {
        il2p_deframer_push_bit(&rx->deframer, (uint8_t)(change & 1u));
    } else {
        uint8_t dibit = quadrant_to_dibit[change & 3u];

        il2p_deframer_push_bit(&rx->deframer, (uint8_t)((dibit >> 1) & 1u));
        il2p_deframer_push_bit(&rx->deframer, (uint8_t)(dibit & 1u));
    }
}

static void tracker_update(qpsk_rx_t *rx, int32_t err)
{
    int32_t gain = rx->dcd ? 41L : 205L;
    int32_t delta = (err >> 12) * gain;
    int32_t max_track;

    if (rx->mode == QPSK_RX_MODE9 || rx->mode == QPSK_RX_MODE11) {
        max_track = BRADS_MAX_TRACK;
    } else if (rx->mode == QPSK_RX_MODE5) {
        max_track = BRADS_MAX_TRACK5;
    } else {
        max_track = BRADS_MAX_TRACK_BPSK;
    }
    int32_t tr = rx->tracked_rot + delta;

    rx->tracked_rot = clamp_i32(tr, -max_track, max_track);
}

static uint8_t decide_dfdd(qpsk_rx_t *rx, int32_t zs_i, int32_t zs_q,
                           int32_t d_ure, int32_t d_uim, uint8_t have_d)
{
    int32_t rr_i = (rx->ref_i * rx->rot_cos_q15 -
                    rx->ref_q * rx->rot_sin_q15) >> 15;
    int32_t rr_q = (rx->ref_i * rx->rot_sin_q15 +
                    rx->ref_q * rx->rot_cos_q15) >> 15;
    int32_t back_i;
    int32_t back_q;
    uint8_t change;

    if (!rx->ref_valid || (rr_i == 0 && rr_q == 0)) {
        uint8_t product_q = 0u;
        uint8_t absolute;

        if (have_d) {
            int32_t dr_re = (d_ure * rx->rot_cos_q15 +
                             d_uim * rx->rot_sin_q15) >> 15;
            int32_t dr_im = (d_uim * rx->rot_cos_q15 -
                             d_ure * rx->rot_sin_q15) >> 15;

            product_q = nearest_quadrant(dr_re, dr_im);
            dcd_on_decision(rx, dr_re, dr_im);
        } else {
            dcd_on_decision(rx, 0, 0);
        }
        absolute = (uint8_t)((rx->prev_abs + product_q) & 3u);
        change = (uint8_t)((absolute - rx->prev_abs) & 3u);
        rx->prev_abs = absolute;
        switch (absolute) {
        case 1u:
            back_i = zs_q;
            back_q = -zs_i;
            break;
        case 2u:
            back_i = -zs_i;
            back_q = -zs_q;
            break;
        case 3u:
            back_i = -zs_q;
            back_q = zs_i;
            break;
        default:
            back_i = zs_i;
            back_q = zs_q;
            break;
        }
        rx->ref_i = back_i;
        rx->ref_q = back_q;
        rx->ref_valid = (uint8_t)((back_i != 0 || back_q != 0) ? 1u : 0u);
        return change;
    }

    {
        int32_t rel_re = zs_i * rr_i + zs_q * rr_q;
        int32_t rel_im = zs_q * rr_i - zs_i * rr_q;
        uint8_t absolute;

        dcd_on_decision(rx, rel_re, rel_im);
        absolute = nearest_quadrant(rel_re, rel_im);
        change = (uint8_t)((absolute - rx->prev_abs) & 3u);
        rx->prev_abs = absolute;
        switch (absolute) {
        case 1u:
            back_i = zs_q;
            back_q = -zs_i;
            break;
        case 2u:
            back_i = -zs_i;
            back_q = -zs_q;
            break;
        case 3u:
            back_i = -zs_q;
            back_q = zs_i;
            break;
        default:
            back_i = zs_i;
            back_q = zs_q;
            break;
        }
        {
            uint32_t ref_sq = (uint32_t)(rr_i * rr_i) +
                              (uint32_t)(rr_q * rr_q);
            int32_t ref_mag = (int32_t)isqrt32(ref_sq);

            if (ref_mag > 0) {
                int32_t al_re = (back_i * rr_i + back_q * rr_q) / ref_mag;
                int32_t al_im = (back_q * rr_i - back_i * rr_q) / ref_mag;

                if (rx->tracker_active) {
                    int32_t ca;
                    int32_t sa;

                    if (normalize_q15(al_re, al_im, &ca, &sa)) {
                        int32_t err = cordic_atan2_q15(ca, sa);

                        err = clamp_i32(err, -BRADS_QUARTER_CIRCLE,
                                        BRADS_QUARTER_CIRCLE);
                        tracker_update(rx, err);
                    }
                }
            }
        }
        /* Reference update blends the rotated reference (rr) with the
         * remodulated sample, matching pdn: the stored reference advances
         * by the rotation estimate each symbol. */
        rx->ref_i = rr_i + (((back_i - rr_i) * REF_MEMORY_NEW) >> 15);
        rx->ref_q = rr_q + (((back_q - rr_q) * REF_MEMORY_NEW) >> 15);
        if (rx->ref_i == 0 && rx->ref_q == 0) {
            rx->ref_valid = 0u;
        }
    }
    return change;
}

static uint8_t decide_plain(qpsk_rx_t *rx, int32_t d_ure, int32_t d_uim,
                            uint8_t have_d)
{
    uint8_t change = 0u;

    if (have_d) {
        int32_t dr_re = (d_ure * rx->rot_cos_q15 +
                         d_uim * rx->rot_sin_q15) >> 15;
        int32_t dr_im = (d_uim * rx->rot_cos_q15 -
                         d_ure * rx->rot_sin_q15) >> 15;

        change = nearest_quadrant(dr_re, dr_im);
        dcd_on_decision(rx, dr_re, dr_im);
        if (rx->tracker_active) {
            int32_t br;
            int32_t bi;
            int32_t ca;
            int32_t sa;

            switch (change) {
            case 1u:
                br = dr_im;
                bi = -dr_re;
                break;
            case 2u:
                br = -dr_re;
                bi = -dr_im;
                break;
            case 3u:
                br = -dr_im;
                bi = dr_re;
                break;
            default:
                br = dr_re;
                bi = dr_im;
                break;
            }
            if (normalize_q15(br, bi, &ca, &sa)) {
                int32_t err = cordic_atan2_q15(ca, sa);

                err = clamp_i32(err, -BRADS_QUARTER_CIRCLE,
                                BRADS_QUARTER_CIRCLE);
                tracker_update(rx, err);
            }
        }
    } else {
        dcd_on_decision(rx, 0, 0);
    }
    return change;
}

static uint8_t decide_bpsk(qpsk_rx_t *rx, int32_t zs_i, int32_t zs_q,
                           int32_t d_ure, int32_t d_uim, uint8_t have_d)
{
    int32_t rr_i;
    int32_t rr_q;
    int32_t proj;
    int32_t cross;
    uint8_t pol;
    uint8_t bit;
    int32_t back_i;
    int32_t back_q;

    if (!rx->ref_valid) {
        uint8_t b = 1u;

        if (have_d) {
            int32_t dr_re = (d_ure * rx->rot_cos_q15 +
                             d_uim * rx->rot_sin_q15) >> 15;
            b = (dr_re >= 0) ? 1u : 0u;
        }
        if (zs_i != 0 || zs_q != 0) {
            rx->ref_i = zs_i;
            rx->ref_q = zs_q;
            rx->ref_valid = 1u;
            rx->prev_pol = 1u;
        }
        return b;
    }

    rr_i = (rx->ref_i * rx->rot_cos_q15 -
            rx->ref_q * rx->rot_sin_q15) >> 15;
    rr_q = (rx->ref_i * rx->rot_sin_q15 +
            rx->ref_q * rx->rot_cos_q15) >> 15;
    if (rr_i == 0 && rr_q == 0) {
        rx->ref_valid = 0u;
        return 1u;
    }

    proj = zs_i * rr_i + zs_q * rr_q;
    cross = zs_q * rr_i - zs_i * rr_q;
    pol = (proj >= 0) ? 1u : 0u;
    bit = (pol == rx->prev_pol) ? 1u : 0u;
    rx->prev_pol = pol;
    dcd_on_bpsk_decision(rx, proj, cross);

    if (pol != 0u) {
        back_i = zs_i;
        back_q = zs_q;
    } else {
        back_i = -zs_i;
        back_q = -zs_q;
    }

    {
        uint32_t ref_sq = (uint32_t)(rr_i * rr_i) +
                          (uint32_t)(rr_q * rr_q);
        int32_t ref_mag = (int32_t)isqrt32(ref_sq);

        if (ref_mag > 0 && rx->tracker_active) {
            int32_t al_re = (back_i * rr_i + back_q * rr_q) / ref_mag;
            int32_t al_im = (back_q * rr_i - back_i * rr_q) / ref_mag;
            int32_t ca;
            int32_t sa;

            if (normalize_q15(al_re, al_im, &ca, &sa)) {
                int32_t err = cordic_atan2_q15(ca, sa);

                err = clamp_i32(err, -BRADS_QUARTER_CIRCLE,
                                BRADS_QUARTER_CIRCLE);
                tracker_update(rx, err);
            }
        }
    }

    rx->ref_i = rr_i + (((back_i - rr_i) * REF_MEMORY_NEW) >> 15);
    rx->ref_q = rr_q + (((back_q - rr_q) * REF_MEMORY_NEW) >> 15);
    if (rx->ref_i == 0 && rx->ref_q == 0) {
        rx->ref_valid = 0u;
    }
    return bit;
}

/* ------------------------------------------------------------------ */
/* Symbol timing and per-symbol processing at 8 samples/symbol.       */
/* ------------------------------------------------------------------ */

static void ring_interp(const qpsk_rx_t *rx, uint32_t offset_q12,
                        int32_t *out_i, int32_t *out_q)
{
    uint32_t idx = offset_q12 >> 12;
    int32_t frac = (int32_t)(offset_q12 & 4095u);
    uint8_t newer = (uint8_t)((rx->z_pos + QPSK_RX_Z_RING -
                               (uint8_t)(idx % QPSK_RX_Z_RING)) %
                              QPSK_RX_Z_RING);
    uint8_t older = (newer == 0u) ? (uint8_t)(QPSK_RX_Z_RING - 1u)
                                  : (uint8_t)(newer - 1u);
    int32_t w = 4096 - frac;
    int32_t di = (int32_t)rx->z_i[newer] - (int32_t)rx->z_i[older];
    int32_t dq = (int32_t)rx->z_q[newer] - (int32_t)rx->z_q[older];

    *out_i = (int32_t)rx->z_i[older] + ((di * w + 2048) >> 12);
    *out_q = (int32_t)rx->z_q[older] + ((dq * w + 2048) >> 12);
}

static void symbol_process(qpsk_rx_t *rx, uint32_t over_q12)
{
    int32_t zs_i;
    int32_t zs_q;

    ring_interp(rx, over_q12, &zs_i, &zs_q);
    rx->symbol_count++;

    if (!rx->have_prev) {
        rx->zprev_i = zs_i;
        rx->zprev_q = zs_q;
        rx->have_prev = 1u;
        return;
    }

    {
        int32_t zm_i;
        int32_t zm_q;

        ring_interp(rx, 16384ul + over_q12, &zm_i, &zm_q);
        {
            int32_t di = zs_i - rx->zprev_i;
            int32_t dq = zs_q - rx->zprev_q;
            int32_t ted = zm_i * di + zm_q * dq;
            int32_t den = zs_i * zs_i + zs_q * zs_q +
                          rx->zprev_i * rx->zprev_i +
                          rx->zprev_q * rx->zprev_q;

            if (den > 0) {
                int32_t e_q15 = (int32_t)(((int64_t)ted * 32768LL) /
                                          (int64_t)den);

                e_q15 = clamp_i32(e_q15, -65536, 65536);
                {
                    int32_t kp_q16 = rx->dcd ? 655L : 3277L;
                    int32_t dphase = (kp_q16 * e_q15) >> 15;

                    rx->phase_q16 += dphase;
                }
            }
        }
    }

    {
        int32_t dre = zs_i * rx->zprev_i + zs_q * rx->zprev_q;
        int32_t dim = zs_q * rx->zprev_i - zs_i * rx->zprev_q;
        int32_t d_ure = 0;
        int32_t d_uim = 0;
        uint8_t have_d = normalize_q15(dre, dim, &d_ure, &d_uim);
        uint8_t change;

        {
            int32_t are = abs_i32(dre);
            int32_t aim = abs_i32(dim);
            int32_t mx = (are > aim) ? are : aim;
            int32_t mn = (are > aim) ? aim : are;
            int32_t mag = mx + ((mn * 3) >> 3);

            if (rx->avg_diff_mag == 0) {
                rx->avg_diff_mag = mag;
            } else if (have_d &&
                       (rx->window_coherent || rx->dcd) &&
                       (int64_t)mag > (int64_t)rx->avg_diff_mag * 16) {
                /* A large jump in differential magnitude marks a new burst
                 * arriving over a much weaker carrier or noise floor (for
                 * example a narrowband audio tone the window had locked on).
                 * Drop the old carrier state and deframer and let the burst
                 * seed and build its own reference. */
                burst_reset(rx);
                rx->avg_diff_mag = mag;
            } else {
                rx->avg_diff_mag += (mag - rx->avg_diff_mag) / 16;
            }
            if (have_d && mag > rx->avg_diff_mag) {
                offset_window_update(rx, d_ure, d_uim);
            }
        }
        update_burst_state(rx);
        if (rx->mode == QPSK_RX_MODE9 || rx->mode == QPSK_RX_MODE11) {
            change = decide_dfdd(rx, zs_i, zs_q, d_ure, d_uim, have_d);
        } else if (rx->mode == QPSK_RX_MODE5) {
            change = decide_plain(rx, d_ure, d_uim, have_d);
        } else {
            change = decide_bpsk(rx, zs_i, zs_q, d_ure, d_uim, have_d);
        }
        emit_symbol(rx, change);
    }

    rx->zprev_i = zs_i;
    rx->zprev_q = zs_q;
}

/* Matched RRC filter output at 8 samples/symbol, then per-sample timing
 * advance and energy accumulation. */
static void sps8_sample(qpsk_rx_t *rx, int32_t in_i, int32_t in_q)
{
    int16_t vi = (int16_t)clamp_i32(in_i, -16384, 16384);
    int16_t vq = (int16_t)clamp_i32(in_q, -16384, 16384);
    uint8_t pos = rx->rrc_pos;
    const int16_t *hi = &rx->rrc_hi[pos + QPSK_RX_RRC_LEN];
    const int16_t *hq = &rx->rrc_hq[pos + QPSK_RX_RRC_LEN];
    const int16_t *coeff = rx->rrc;
    int32_t ai;
    int32_t aq;
    int32_t zi;
    int32_t zq;
    int k;

    rx->rrc_hi[pos] = vi;
    rx->rrc_hi[pos + QPSK_RX_RRC_LEN] = vi;
    rx->rrc_hq[pos] = vq;
    rx->rrc_hq[pos + QPSK_RX_RRC_LEN] = vq;
    pos++;
    if (pos == QPSK_RX_RRC_LEN) {
        pos = 0u;
    }
    rx->rrc_pos = pos;

    ai = (int32_t)hi[-(int32_t)QPSK_RX_RRC_HALF] *
         (int32_t)coeff[QPSK_RX_RRC_HALF];
    aq = (int32_t)hq[-(int32_t)QPSK_RX_RRC_HALF] *
         (int32_t)coeff[QPSK_RX_RRC_HALF];
    for (k = 0; k < (int)QPSK_RX_RRC_HALF; k++) {
        int32_t si =
            (int32_t)hi[-k] + (int32_t)hi[-((int)QPSK_RX_RRC_LEN - 1 - k)];
        int32_t sq =
            (int32_t)hq[-k] + (int32_t)hq[-((int)QPSK_RX_RRC_LEN - 1 - k)];

        ai += si * (int32_t)coeff[k];
        aq += sq * (int32_t)coeff[k];
    }
    zi = clamp_i32((ai + 16384) >> 15, -16384, 16384);
    zq = clamp_i32((aq + 16384) >> 15, -16384, 16384);

    rx->z_pos = (uint8_t)((rx->z_pos + 1u) & (QPSK_RX_Z_RING - 1u));
    rx->z_i[rx->z_pos] = (int16_t)zi;
    rx->z_q[rx->z_pos] = (int16_t)zq;

    energy_process(rx, (int16_t)zi, (int16_t)zq);

    rx->phase_q16 += 8192L;
    if (rx->phase_q16 >= 32768L) {
        uint32_t over_q12 = (uint32_t)((rx->phase_q16 - 32768L) >> 1);

        rx->phase_q16 -= 65536L;
        symbol_process(rx, over_q12);
    }
}

/* ------------------------------------------------------------------ */
/* Per-input-sample front end.                                        */
/* ------------------------------------------------------------------ */

int qpsk_rx_push_sample(qpsk_rx_t *rx, int16_t sample)
{
    int32_t diff;
    int32_t x;
    uint32_t phase;
    int32_t sn;
    int32_t cs;
    int32_t mi;
    int32_t mq;
    uint32_t vi;
    uint32_t vq;
    uint8_t decim;
    uint8_t shift;
    int i;

    if (rx == 0) {
        return QPSK_RX_ERR_ARG;
    }
    if (rx->mode != QPSK_RX_MODE9 && rx->mode != QPSK_RX_MODE5 &&
        rx->mode != QPSK_RX_MODE11 && rx->mode != QPSK_RX_MODE8 &&
        rx->mode != QPSK_RX_MODE10) {
        return QPSK_RX_ERR_ARG;
    }
    rx->sample_count++;

    /* Leaky DC estimate (Q8) removed before the mixer. */
    diff = (int32_t)sample * 256L - rx->dc_q8;
    rx->dc_q8 += diff >> 8;
    x = (int32_t)sample - (rx->dc_q8 >> 8);

    /* NCO and quadrature mixer: I = sin path, Q = cos path. */
    rx->nco_phase += rx->nco_inc;
    phase = rx->nco_phase >> 22;
    sn = sin10_q15((uint16_t)(phase & 1023ul));
    cs = sin10_q15((uint16_t)((phase + 256ul) & 1023ul));
    mi = ((int32_t)x * sn + 16384) >> 15;
    mq = ((int32_t)x * cs + 16384) >> 15;

    /* CIC stage A integrators (always at 57600 Hz), modulo 2^32. */
    vi = (uint32_t)mi;
    vq = (uint32_t)mq;
    for (i = 0; i < 4; i++) {
        rx->cic_a_int_i[i] += vi;
        vi = rx->cic_a_int_i[i];
        rx->cic_a_int_q[i] += vq;
        vq = rx->cic_a_int_q[i];
    }
    rx->cic_a_count++;
    if (rx->mode == QPSK_RX_MODE9 || rx->mode == QPSK_RX_MODE8) {
        decim = 8u;
    } else if (rx->mode == QPSK_RX_MODE5) {
        decim = 4u;
    } else {
        decim = 6u;
    }
    if (rx->cic_a_count < decim) {
        return QPSK_RX_OK;
    }
    rx->cic_a_count = 0u;

    if (rx->mode == QPSK_RX_MODE9 || rx->mode == QPSK_RX_MODE8) {
        shift = 12u;
    } else if (rx->mode == QPSK_RX_MODE5) {
        shift = 8u;
    } else {
        shift = 11u;
    }
    {
        int32_t ai;
        int32_t aq;
        int32_t limit = (rx->mode == QPSK_RX_MODE9 ||
                         rx->mode == QPSK_RX_MODE8) ? 32767 : 16384;

        cic_comb4_shift(rx->cic_a_comb_i, rx->cic_a_comb_q, vi, vq, shift,
                        limit, &ai, &aq);
        if (rx->mode == QPSK_RX_MODE5 || rx->mode == QPSK_RX_MODE10 ||
            rx->mode == QPSK_RX_MODE11) {
            sps8_sample(rx, ai, aq);
        } else {
            /* Modes 8/9 stage B: decimate by 3 from 7200 Hz to 2400 Hz. */
            uint32_t bi = (uint32_t)ai;
            uint32_t bq = (uint32_t)aq;

            for (i = 0; i < 4; i++) {
                rx->cic_b_int_i[i] += bi;
                bi = rx->cic_b_int_i[i];
                rx->cic_b_int_q[i] += bq;
                bq = rx->cic_b_int_q[i];
            }
            rx->cic_b_count++;
            if (rx->cic_b_count >= 3u) {
                int32_t ci;
                int32_t cq;

                rx->cic_b_count = 0u;
                cic_comb4_shift(rx->cic_b_comb_i, rx->cic_b_comb_q, bi, bq,
                                7u, 16384, &ci, &cq);
                sps8_sample(rx, ci, cq);
            }
        }
    }
    return QPSK_RX_OK;
}

void qpsk_rx_push_block(qpsk_rx_t *rx, const int16_t *samples, uint32_t count)
{
    uint32_t i;

    if (rx == 0 || samples == 0) {
        return;
    }
    for (i = 0ul; i < count; i++) {
        (void)qpsk_rx_push_sample(rx, samples[i]);
    }
}
