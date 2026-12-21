/*
 * Portable fixed-point C4FSK receiver for NinoTNC modes 3 and 1 at 57600 Hz.
 * See c4fsk_rx.h for the chain and API.
 */
#include "c4fsk_rx.h"

#include <string.h>

#include "c4fsk_tables.inc"

#define C4FSK_RX_ENERGY_BLOCK 1152u /* 20 ms at 57600 Hz */
#define C4FSK_RX_ACQUIRE_SYMBOLS 32u
#define C4FSK_RX_MIN_HALF_Q8 1
#define C4FSK_RX_FFE_MU_Q8 205l /* 204.8 in tap update formula */

static int32_t clamp_i32_c4(int32_t v, int32_t lo, int32_t hi)
{
    if (v > hi) {
        return hi;
    }
    if (v < lo) {
        return lo;
    }
    return v;
}

static int32_t abs_i32_c4(int32_t v)
{
    return (v < 0) ? -v : v;
}

#ifdef __XC16__
extern int32_t dsp_fir_i32_asm(const int16_t *samples, const int16_t *coeff,
                               uint16_t count);
#endif

/* Unsigned 32-bit divided by 16-bit, returning the full 32-bit quotient.
 * XC16 uses two 18-cycle hardware divide steps. */
static uint32_t div_u32_u16_full(uint32_t num, uint16_t den)
{
    if (den == 0u) {
        return 0ul;
    }
#ifdef __XC16__
    {
        uint32_t hi = num >> 16;
        uint16_t q_hi = __builtin_divud(hi, den);
        uint32_t rem = hi - (uint32_t)q_hi * (uint32_t)den;
        uint32_t lo = (rem << 16) | (num & 0xFFFFul);
        uint16_t q_lo = __builtin_divud(lo, den);

        return ((uint32_t)q_hi << 16) | (uint32_t)q_lo;
    }
#else
    return num / (uint32_t)den;
#endif
}

/* Signed numerator divided by positive denominator, with both scaled into
 * 16 bits first. Used for the normaliser and equaliser step sizes. */
static int32_t div_scaled_signed(int32_t num, int32_t den)
{
    uint32_t an;
    uint32_t ad;
    uint32_t q;

    if (den <= 0) {
        return 0;
    }
    an = (num < 0) ? (uint32_t)(-(num + 1)) + 1u : (uint32_t)num;
    ad = (uint32_t)den;
    while (ad > 65535ul) {
        ad >>= 1;
        an >>= 1;
    }
    if (ad == 0ul) {
        ad = 1ul;
    }
    q = div_u32_u16_full(an, (uint16_t)ad);
    return (num < 0) ? -(int32_t)q : (int32_t)q;
}

static void c4fsk_rx_ffe_reset(c4fsk_rx_t *rx)
{
    uint8_t i;

    for (i = 0u; i < C4FSK_RX_FFE_TAPS; i++) {
        rx->ffe_taps[i] = 0;
        rx->ffe_hist[i] = 0;
    }
    rx->ffe_taps[C4FSK_RX_FFE_TAPS / 2u] = 4096l; /* 1.0 Q12 */
    rx->ffe_count = 0u;
    rx->prev_level = 0u;
    rx->alt_run = 0u;
    rx->nonalt_run = 0u;
    rx->frozen = 0u;
}

static void c4fsk_rx_gate_reset(c4fsk_rx_t *rx)
{
    il2p_deframer_reset(&rx->deframer);
    c4fsk_rx_ffe_reset(rx);
    rx->symbols_since_gate = 0u;
    rx->clock_phase_q16 = 0;
    rx->last_sign = 0u;
}

static void c4fsk_rx_deframer_cb(void *user, const uint8_t *frame,
                                 uint16_t len)
{
    c4fsk_rx_t *rx = (c4fsk_rx_t *)user;

    if (rx != 0 && rx->callback != 0) {
        rx->callback(rx->user, frame, len);
    }
}

int c4fsk_rx_init(c4fsk_rx_t *rx, uint8_t mode, c4fsk_rx_frame_cb_t callback,
                  void *user)
{
    if (rx == 0) {
        return C4FSK_RX_ERR_ARG;
    }
    if (mode != C4FSK_RX_MODE3 && mode != C4FSK_RX_MODE1) {
        return C4FSK_RX_ERR_MODE;
    }
    memset(rx, 0, sizeof(*rx));
    rx->mode = mode;
    if (mode == C4FSK_RX_MODE3) {
        rx->baud = 4800u;
        rx->upsample = 1u;
        /* 4800/57600 = 1/12, Q16 = 5461. */
        rx->inc_q16 = 5461ul;
        rx->fir_coeff = c4fsk_rx_lpf_mode3;
    } else {
        rx->baud = 9600u;
        /* Six samples per symbol is too coarse for the slicer timing, as in
         * pdn (which upsamples 5 samples/symbol by 2); 2x interpolation gives
         * 12 points per symbol, Q16 increment 9600/(57600*2) = 1/12 = 5461. */
        rx->upsample = 2u;
        rx->inc_q16 = 5461ul;
        rx->fir_coeff = c4fsk_rx_lpf_mode1;
    }
    rx->callback = callback;
    rx->user = user;
    rx->energy_floor = 1;
    rx->energy_seed = 8u;
    il2p_deframer_init(&rx->deframer, c4fsk_rx_deframer_cb, rx);
    c4fsk_rx_ffe_reset(rx);
    return C4FSK_RX_OK;
}

void c4fsk_rx_reset(c4fsk_rx_t *rx)
{
    uint8_t mode;
    c4fsk_rx_frame_cb_t callback;
    void *user;

    if (rx == 0) {
        return;
    }
    mode = rx->mode;
    callback = rx->callback;
    user = rx->user;
    (void)c4fsk_rx_init(rx, mode, callback, user);
}

void c4fsk_rx_get_stats(const c4fsk_rx_t *rx, c4fsk_rx_stats_t *out)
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
    out->energy_busy = rx->energy_busy;
    out->carrier_busy = rx->energy_busy;
    out->dcd = rx->energy_busy;
}

uint8_t c4fsk_rx_dcd(const c4fsk_rx_t *rx)
{
    if (rx == 0) {
        return 0u;
    }
    return rx->energy_busy;
}

static void c4fsk_rx_track_envelope(c4fsk_rx_t *rx, uint8_t level,
                                    int32_t centre_q8)
{
    int32_t swing;
    int32_t half;
    int32_t mid;
    int32_t reading;
    int32_t abs_c;
    int32_t floor_q8;
    int32_t cand;

    rx->symbols_since_gate++;
    if (rx->symbols_since_gate <= C4FSK_RX_ACQUIRE_SYMBOLS ||
        (level != 0u && level != 3u)) {
        return;
    }
    swing = rx->peak_high - rx->peak_low;
    if (swing < 2 * C4FSK_RX_MIN_HALF_Q8) {
        swing = 2 * C4FSK_RX_MIN_HALF_Q8;
    }
    half = swing >> 1;
    mid = (rx->peak_high + rx->peak_low) >> 1;
    abs_c = abs_i32_c4(centre_q8);
    if (abs_c > 768) {
        abs_c = 768; /* 3.0 in Q8 */
    }
    /* 32-bit scaled forms avoid 64-bit helper calls in the symbol loop. */
    reading = ((half >> 3) * abs_c) >> 5;
    floor_q8 = ((swing >> 3) * 243) >> 5;
    if (level == 3u) {
        cand = rx->peak_high +
               (((mid + reading - rx->peak_high) * 13) >> 8);
        if (cand < rx->peak_low + floor_q8) {
            cand = rx->peak_low + floor_q8;
        }
        rx->peak_high = cand;
    } else {
        cand = rx->peak_low +
               (((mid - reading - rx->peak_low) * 13) >> 8);
        if (cand > rx->peak_high - floor_q8) {
            cand = rx->peak_high - floor_q8;
        }
        rx->peak_low = cand;
    }
}

static void c4fsk_rx_decide(c4fsk_rx_t *rx, int32_t value_q8, int32_t mid_q8,
                            int32_t half_q8)
{
    int32_t diff = value_q8 - mid_q8;
    int32_t limit = half_q8 * 3;
    int32_t d;
    int32_t h;
    int32_t norm_q8;
    int32_t eq_q8;
    int32_t power;
    uint8_t level;
    uint8_t dibit;
    uint8_t t;
    uint8_t i;

    if (rx->ffe_count < C4FSK_RX_FFE_TAPS) {
        rx->ffe_count++;
    }
    for (i = 0u; i < (uint8_t)(C4FSK_RX_FFE_TAPS - 1u); i++) {
        rx->ffe_hist[i] = rx->ffe_hist[i + 1u];
    }
    /* Normalise to Q8 relative to the current envelope. */
    if (diff > limit) {
        diff = limit;
    } else if (diff < -limit) {
        diff = -limit;
    }
    d = diff >> 4;
    h = half_q8 >> 4;
    if (h < 1) {
        h = 1;
    }
    norm_q8 = div_scaled_signed(d * 256, h);
    norm_q8 = clamp_i32_c4(norm_q8, -768, 768);
    rx->ffe_hist[C4FSK_RX_FFE_TAPS - 1u] = (int16_t)norm_q8;

    if (rx->ffe_count < (C4FSK_RX_FFE_TAPS / 2u) + 1u) {
        return;
    }

    eq_q8 = 0;
    power = 1;
    for (t = 0u; t < C4FSK_RX_FFE_TAPS; t++) {
        int16_t hist = rx->ffe_hist[t];
        eq_q8 += (rx->ffe_taps[t] * (int32_t)hist) >> 12;
        power += (int32_t)hist * (int32_t)hist;
    }
    eq_q8 = clamp_i32_c4(eq_q8, -1024, 1024);

    if (eq_q8 < -171) {
        level = 0u;
    } else if (eq_q8 < 0) {
        level = 1u;
    } else if (eq_q8 < 171) {
        level = 2u;
    } else {
        level = 3u;
    }

    if ((level == 0u || level == 3u) &&
        level == (uint8_t)(3u - rx->prev_level)) {
        rx->nonalt_run = 0u;
        if (++rx->alt_run >= 8u) {
            rx->frozen = 1u;
        }
    } else {
        rx->alt_run = 0u;
        if (++rx->nonalt_run >= 4u) {
            rx->frozen = 0u;
        }
    }
    rx->prev_level = level;

    if (rx->frozen == 0u) {
        static const int16_t targets[4] = { -256, -85, 85, 256 };
        int16_t err16 = (int16_t)clamp_i32_c4(
            (int32_t)targets[level] - eq_q8, -512, 512);
        int32_t base = div_scaled_signed(
            (int32_t)err16 * (int32_t)C4FSK_RX_FFE_MU_Q8 * 4096L, power);

        for (t = 0u; t < C4FSK_RX_FFE_TAPS; t++) {
            int32_t delta = (base * (int32_t)rx->ffe_hist[t]) >> 12;

            rx->ffe_taps[t] = clamp_i32_c4(rx->ffe_taps[t] + delta,
                                           -8192, 8192);
        }
    }

    /* Level to dibit: inverse of pdn C4fskModem.DibitToLevel [2,3,1,0]. */
    switch (level) {
    case 0u:
        dibit = 3u;
        break;
    case 1u:
        dibit = 2u;
        break;
    case 2u:
        dibit = 0u;
        break;
    default:
        dibit = 1u;
        break;
    }
    il2p_deframer_push_bit(&rx->deframer, (uint8_t)((dibit >> 1) & 1u));
    il2p_deframer_push_bit(&rx->deframer, (uint8_t)(dibit & 1u));
    rx->symbol_count++;
    c4fsk_rx_track_envelope(rx, level, (int32_t)rx->ffe_hist[2]);
}

static void c4fsk_rx_energy_update(c4fsk_rx_t *rx, int16_t filtered)
{
    int32_t sq = (int32_t)filtered * (int32_t)filtered;

    rx->energy_sum += sq >> 10;
    rx->energy_count++;
    if (rx->energy_count < C4FSK_RX_ENERGY_BLOCK) {
        return;
    }
    {
        int32_t block_avg = (int32_t)div_u32_u16_full(
            (uint32_t)rx->energy_sum, (uint16_t)C4FSK_RX_ENERGY_BLOCK);

        rx->energy_sum = 0;
        rx->energy_count = 0u;
        if (rx->energy_seed > 0u) {
            rx->energy_seed--;
            if (block_avg > rx->energy_floor) {
                rx->energy_floor = block_avg;
            }
            if (rx->energy_floor < 1) {
                rx->energy_floor = 1;
            }
            return;
        }
        if (block_avg < rx->energy_floor) {
            rx->energy_floor += ((block_avg - rx->energy_floor) * 205) >> 10;
        } else {
            rx->energy_floor += ((block_avg - rx->energy_floor) * 2) >> 10;
        }
        if (rx->energy_floor < 1) {
            rx->energy_floor = 1;
        }
        if (block_avg >= rx->energy_floor * 4) {
            rx->energy_busy = 1u;
            rx->energy_hold = 5u;
        } else if (block_avg < rx->energy_floor * 2 &&
                   rx->energy_busy != 0u) {
            if (rx->energy_hold > 0u) {
                rx->energy_hold--;
            }
            if (rx->energy_hold == 0u) {
                rx->energy_busy = 0u;
            }
        }
    }
}

static void c4fsk_rx_point(c4fsk_rx_t *rx, int32_t value_q8)
{
    int32_t mid_q8;
    int32_t half_q8;
    uint8_t sign;

    if (rx->symbols_since_gate < C4FSK_RX_ACQUIRE_SYMBOLS) {
        if (value_q8 > rx->peak_high) {
            rx->peak_high += ((value_q8 - rx->peak_high) * 21) >> 8;
        } else {
            rx->peak_high -= (rx->peak_high - value_q8) >> 16;
        }
        if (value_q8 < rx->peak_low) {
            rx->peak_low += ((value_q8 - rx->peak_low) * 21) >> 8;
        } else {
            rx->peak_low += (value_q8 - rx->peak_low) >> 16;
        }
    }

    mid_q8 = (rx->peak_high + rx->peak_low) >> 1;
    half_q8 = (rx->peak_high - rx->peak_low) >> 1;
    if (half_q8 < C4FSK_RX_MIN_HALF_Q8) {
        half_q8 = C4FSK_RX_MIN_HALF_Q8;
    }

    rx->clock_phase_q16 += (int32_t)rx->inc_q16;
    if (rx->clock_phase_q16 >= 32768) {
        rx->clock_phase_q16 -= 65536;
        c4fsk_rx_decide(rx, value_q8, mid_q8, half_q8);
    }

    sign = (value_q8 > mid_q8) ? 1u : 0u;
    if (sign != rx->last_sign) {
        rx->last_sign = sign;
        /* Dire Wolf's acquiring DPLL inertia 0.74, Q15 = 24248. */
        rx->clock_phase_q16 = (rx->clock_phase_q16 * 24248) >> 15;
    }
}

int c4fsk_rx_push_sample(c4fsk_rx_t *rx, int16_t sample)
{
    uint8_t head;
    int32_t acc;
    int32_t filtered;
    int16_t filtered16;
    int32_t delta;

    if (rx == 0 || (rx->mode != C4FSK_RX_MODE3 && rx->mode != C4FSK_RX_MODE1)) {
        return C4FSK_RX_ERR_ARG;
    }
    rx->sample_count++;

    /* Receive low-pass FIR, 57 taps symmetric, 16x16 products. */
    head = rx->fir_head;
    rx->fir_buf[head] = sample;
    rx->fir_buf[head + C4FSK_RX_FIR_TAPS] = sample;
    head++;
    if (head >= C4FSK_RX_FIR_TAPS) {
        head = 0u;
    }
    rx->fir_head = head;
#ifdef __XC16__
    acc = dsp_fir_i32_asm(&rx->fir_buf[head], rx->fir_coeff,
                          C4FSK_RX_FIR_TAPS);
#else
    {
        uint8_t i;

        acc = 0;
        for (i = 0u; i < C4FSK_RX_FIR_TAPS; i++) {
            acc += (int32_t)rx->fir_buf[head + i] *
                   (int32_t)rx->fir_coeff[i];
        }
    }
#endif
    filtered = (acc + 16384l) >> 15;
    filtered = clamp_i32_c4(filtered, -32768, 32767);
    filtered16 = (int16_t)filtered;

    c4fsk_rx_energy_update(rx, filtered16);

    if (rx->energy_busy == 0u) {
        if (rx->gate_open != 0u) {
            rx->gate_open = 0u;
            c4fsk_rx_gate_reset(rx);
        }
        return C4FSK_RX_OK;
    }
    if (rx->gate_open == 0u) {
        rx->gate_open = 1u;
        rx->symbols_since_gate = 0u;
        rx->peak_high = 0;
        rx->peak_low = 0;
        c4fsk_rx_gate_reset(rx);
    }

    delta = filtered - (int32_t)rx->prev_filtered;
    if (rx->upsample == 1u) {
        c4fsk_rx_point(rx, filtered * 256L);
    } else {
        int32_t half_delta = (delta >= 0) ? (delta >> 1) : -((-delta) >> 1);
        int32_t mid = (int32_t)rx->prev_filtered + half_delta;
        c4fsk_rx_point(rx, mid * 256L);
        c4fsk_rx_point(rx, filtered * 256L);
    }
    rx->prev_filtered = filtered;
    return C4FSK_RX_OK;
}

void c4fsk_rx_push_block(c4fsk_rx_t *rx, const int16_t *samples, uint32_t count)
{
    uint32_t i;

    if (rx == 0 || samples == 0) {
        return;
    }
    for (i = 0ul; i < count; i++) {
        (void)c4fsk_rx_push_sample(rx, samples[i]);
    }
}
