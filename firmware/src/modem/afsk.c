/*
 * Bell 202 AFSK modulator and demodulator.
 */
#include "afsk.h"

/* 127 * sin(2*pi*i/256), rounded to nearest, clamped to [-127, 127]. */
int8_t afsk_sine_table[256] = {
       0,    3,    6,    9,   12,   16,   19,   22,   25,   28,   31,   34,   37,   40,   43,   46,
      49,   51,   54,   57,   60,   63,   65,   68,   71,   73,   76,   78,   81,   83,   85,   88,
      90,   92,   94,   96,   98,  100,  102,  104,  106,  107,  109,  111,  112,  113,  115,  116,
     117,  118,  120,  121,  122,  122,  123,  124,  125,  125,  126,  126,  126,  127,  127,  127,
     127,  127,  127,  127,  126,  126,  126,  125,  125,  124,  123,  122,  122,  121,  120,  118,
     117,  116,  115,  113,  112,  111,  109,  107,  106,  104,  102,  100,   98,   96,   94,   92,
      90,   88,   85,   83,   81,   78,   76,   73,   71,   68,   65,   63,   60,   57,   54,   51,
      49,   46,   43,   40,   37,   34,   31,   28,   25,   22,   19,   16,   12,    9,    6,    3,
       0,   -3,   -6,   -9,  -12,  -16,  -19,  -22,  -25,  -28,  -31,  -34,  -37,  -40,  -43,  -46,
     -49,  -51,  -54,  -57,  -60,  -63,  -65,  -68,  -71,  -73,  -76,  -78,  -81,  -83,  -85,  -88,
     -90,  -92,  -94,  -96,  -98, -100, -102, -104, -106, -107, -109, -111, -112, -113, -115, -116,
    -117, -118, -120, -121, -122, -122, -123, -124, -125, -125, -126, -126, -126, -127, -127, -127,
    -127, -127, -127, -127, -126, -126, -126, -125, -125, -124, -123, -122, -122, -121, -120, -118,
    -117, -116, -115, -113, -112, -111, -109, -107, -106, -104, -102, -100,  -98,  -96,  -94,  -92,
     -90,  -88,  -85,  -83,  -81,  -78,  -76,  -73,  -71,  -68,  -65,  -63,  -60,  -57,  -54,  -51,
     -49,  -46,  -43,  -40,  -37,  -34,  -31,  -28,  -25,  -22,  -19,  -16,  -12,   -9,   -6,   -3,
};

void afsk_mod_init(afsk_mod_t *m)
{
    m->phase = 0ul;
}

int8_t afsk_mod_sample(afsk_mod_t *m, uint8_t mark)
{
    m->phase += mark ? AFSK_INC_MARK : AFSK_INC_SPACE;
    return afsk_sine_table[(uint8_t)(m->phase >> 24)];
}

void afsk_demod_init(afsk_demod_t *d)
{
    uint8_t i;
    uint8_t j;

    d->dc = 2048;
    d->phase_mark = 0x40000000ul;
    d->phase_space = 0x40000000ul;
    for (i = 0; i < AFSK_MIX_LEN; i++) {
        for (j = 0; j < 2u; j++) {
            d->mix_mark[i][j] = 0;
            d->mix_space[i][j] = 0;
        }
    }
    d->mix_idx = 0u;
    d->sum_mi = 0;
    d->sum_mq = 0;
    d->sum_si = 0;
    d->sum_sq = 0;
    d->energy_avg = 0;
    d->tone_prev = 0u;
    d->have_prev = 0u;
    d->last_tone = 0u;
    d->have_last_tone = 0u;
    d->bit_phase = 0u;
}

int8_t afsk_demod_sample(afsk_demod_t *d, int16_t adc_sample)
{
    int32_t x;
    int32_t y;
    int16_t c_m;
    int16_t s_m;
    int16_t c_s;
    int16_t s_s;
    int16_t nm0;
    int16_t nm1;
    int16_t ns0;
    int16_t ns1;
    uint8_t k;
    uint8_t im;
    uint8_t is;
    int32_t mi;
    int32_t mq;
    int32_t si;
    int32_t sq;
    int32_t em;
    int32_t es;
    uint8_t tone;

    /* Remove DC and any slow baseline wander (time constant about 1 ms). */
    x = (int32_t)adc_sample;
    d->dc += (x - d->dc) >> 7;
    y = x - d->dc;

    /* Quadrature mixers at mark and space. */
    d->phase_mark += AFSK_INC_MARK;
    d->phase_space += AFSK_INC_SPACE;
    im = (uint8_t)(d->phase_mark >> 24);
    is = (uint8_t)(d->phase_space >> 24);
    c_m = afsk_sine_table[(uint8_t)(im + 64u)];
    s_m = afsk_sine_table[im];
    c_s = afsk_sine_table[(uint8_t)(is + 64u)];
    s_s = afsk_sine_table[is];

    nm0 = (int16_t)((y * c_m) >> 4);
    nm1 = (int16_t)((y * s_m) >> 4);
    ns0 = (int16_t)((y * c_s) >> 4);
    ns1 = (int16_t)((y * s_s) >> 4);

    /* 48-sample boxcar integrators: a running sum updated with a ring. */
    k = d->mix_idx;
    d->sum_mi += (int32_t)nm0 - (int32_t)d->mix_mark[k][0];
    d->sum_mq += (int32_t)nm1 - (int32_t)d->mix_mark[k][1];
    d->sum_si += (int32_t)ns0 - (int32_t)d->mix_space[k][0];
    d->sum_sq += (int32_t)ns1 - (int32_t)d->mix_space[k][1];
    d->mix_mark[k][0] = nm0;
    d->mix_mark[k][1] = nm1;
    d->mix_space[k][0] = ns0;
    d->mix_space[k][1] = ns1;
    k++;
    if (k == AFSK_MIX_LEN) {
        k = 0u;
    }
    d->mix_idx = k;

    /* Scaled energies fit comfortably in signed 32-bit. */
    mi = d->sum_mi >> 8;
    mq = d->sum_mq >> 8;
    si = d->sum_si >> 8;
    sq = d->sum_sq >> 8;
    em = mi * mi + mq * mq;
    es = si * si + sq * sq;
    tone = (uint8_t)(em > es);

    d->energy_avg += ((em + es) - d->energy_avg) >> 5;

    /* Digital PLL: a tone change marks the start of a new bit. Samples are
     * taken 24 samples later, at the centre of the eye. Without a
     * transition the 48-sample bit clock free-runs. */
    if (!d->have_prev) {
        d->have_prev = 1u;
        d->bit_phase = 0u;
    } else if (tone != d->tone_prev) {
        d->bit_phase = 0u;
    } else {
        d->bit_phase++;
        if (d->bit_phase >= AFSK_SAMPLES_PER_BIT) {
            d->bit_phase = 0u;
        }
    }
    d->tone_prev = tone;

    if (d->bit_phase == (AFSK_SAMPLES_PER_BIT / 2u)) {
        uint8_t emit = d->have_last_tone;
        uint8_t bit = (uint8_t)(tone == d->last_tone);
        d->last_tone = tone;
        d->have_last_tone = 1u;
        if (emit) {
            /* NRZI: no tone change = 1, tone change = 0. */
            return (int8_t)bit;
        }
    }
    return -1;
}
