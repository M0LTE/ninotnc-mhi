#include "modem/ofdm.h"

#include <string.h>

#include "ofdm_tables.inc"

static int16_t half_round(int32_t v)
{
    if (v >= 0) {
        return (int16_t)((v + 1) >> 1);
    }
    return (int16_t)((v - 1) >> 1);
}

void ofdm_fft512(int16_t *re, int16_t *im, int inverse)
{
    uint16_t i;
    uint16_t j = 0u;
    uint16_t len;
    uint16_t half;
    uint16_t step;
    uint16_t start;

    for (i = 1u; i < OFDM_FFT_SIZE; i++) {
        uint16_t bit = OFDM_FFT_SIZE >> 1;
        while ((j & bit) != 0u) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if (i < j) {
            int16_t t = re[i];
            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }

    for (len = 2u; len <= OFDM_FFT_SIZE; len <<= 1) {
        half = (uint16_t)(len >> 1);
        step = (uint16_t)(OFDM_FFT_SIZE / len);
        for (start = 0u; start < OFDM_FFT_SIZE; start = (uint16_t)(start + len)) {
            for (i = 0u; i < half; i++) {
                uint16_t idx = (uint16_t)(i * step);
                int32_t wr = M0_PRD_I16(ofdm_twiddle_re, idx);
                int32_t wi = inverse ? -M0_PRD_I16(ofdm_twiddle_im, idx) :
                            M0_PRD_I16(ofdm_twiddle_im, idx);
                int32_t vr = re[start + i + half];
                int32_t vi = im[start + i + half];
                int32_t tr = (vr * wr - vi * wi + 16384) >> 15;
                int32_t ti = (vr * wi + vi * wr + 16384) >> 15;
                int32_t ur = re[start + i];
                int32_t ui = im[start + i];
                re[start + i] = half_round(ur + tr);
                im[start + i] = half_round(ui + ti);
                re[start + i + half] = half_round(ur - tr);
                im[start + i + half] = half_round(ui - ti);
            }
        }
    }
}

void ofdm_tx_complex_symbol(const int16_t grid_re[OFDM_CARRIERS],
                            const int16_t grid_im[OFDM_CARRIERS],
                            int16_t out[OFDM_SYMBOL_SAMPLES],
                            int16_t fft_re[OFDM_FFT_SIZE],
                            int16_t fft_im[OFDM_FFT_SIZE])
{
    uint16_t i;
    uint16_t k;

    memset(fft_re, 0, OFDM_FFT_SIZE * sizeof(int16_t));
    memset(fft_im, 0, OFDM_FFT_SIZE * sizeof(int16_t));
    for (k = 0u; k < OFDM_CARRIERS; k++) {
        uint16_t bin = (uint16_t)(OFDM_FIRST_BIN + k);
        fft_re[bin] = grid_re[k];
        fft_im[bin] = grid_im[k];
        fft_re[OFDM_FFT_SIZE - bin] = grid_re[k];
        fft_im[OFDM_FFT_SIZE - bin] = (int16_t)-grid_im[k];
    }
    ofdm_fft512(fft_re, fft_im, 1);
    for (i = 0u; i < OFDM_CP_SAMPLES; i++) {
        out[i] = fft_re[OFDM_FFT_SIZE - OFDM_CP_SAMPLES + i];
    }
    for (i = 0u; i < OFDM_FFT_SIZE; i++) {
        out[OFDM_CP_SAMPLES + i] = fft_re[i];
    }
}

#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
/* Fixed-point FFT pair for the 512GP transmit clip and filter. A forward
 * pass shifts the first four butterfly stages by 1/2 and the inverse
 * shifts the first five, so the round trip is unity while each pass keeps
 * more resolution than the streaming ofdm_fft512() pair alone. Values are
 * clamped before narrowing to int16. */
static int16_t ofdm_shift_sample(int32_t v, uint8_t shift)
{
    int32_t out;

    if (shift != 0u) {
        if (v >= 0) {
            out = (v + 1) >> 1;
        } else {
            out = -(((-v) + 1) >> 1);
        }
    } else {
        out = v;
    }
    if (out > 32767) {
        return 32767;
    }
    if (out < -32768) {
        return -32768;
    }
    return (int16_t)out;
}

void ofdm_fft512_drive_filter(int16_t *re, int16_t *im, uint8_t inverse)
{
    uint16_t i;
    uint16_t j = 0u;
    uint16_t len;
    uint16_t half;
    uint16_t step;
    uint16_t start;
    uint8_t stage = 0u;
    uint8_t shifts = (inverse != 0u) ? 5u : 4u;

    for (i = 1u; i < OFDM_FFT_SIZE; i++) {
        uint16_t bit = OFDM_FFT_SIZE >> 1;
        while ((j & bit) != 0u) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if (i < j) {
            int16_t t = re[i];
            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (len = 2u; len <= OFDM_FFT_SIZE; len <<= 1, stage++) {
        uint8_t shift = (stage < shifts) ? 1u : 0u;
        half = (uint16_t)(len >> 1);
        step = (uint16_t)(OFDM_FFT_SIZE / len);
        for (start = 0u; start < OFDM_FFT_SIZE;
             start = (uint16_t)(start + len)) {
            for (i = 0u; i < half; i++) {
                uint16_t idx = (uint16_t)(i * step);
                int32_t wr = M0_PRD_I16(ofdm_twiddle_re, idx);
                int32_t wi = (inverse != 0u) ?
                            -M0_PRD_I16(ofdm_twiddle_im, idx) :
                            M0_PRD_I16(ofdm_twiddle_im, idx);
                int32_t vr = re[start + i + half];
                int32_t vi = im[start + i + half];
                int32_t tr = (vr * wr - vi * wi + 16384) >> 15;
                int32_t ti = (vr * wi + vi * wr + 16384) >> 15;
                int32_t ur = re[start + i];
                int32_t ui = im[start + i];
                int32_t ar = ur + tr;
                int32_t ai = ui + ti;
                int32_t br = ur - tr;
                int32_t bi = ui - ti;
                re[start + i] = ofdm_shift_sample(ar, shift);
                im[start + i] = ofdm_shift_sample(ai, shift);
                re[start + i + half] = ofdm_shift_sample(br, shift);
                im[start + i + half] = ofdm_shift_sample(bi, shift);
            }
        }
    }
}
#endif
