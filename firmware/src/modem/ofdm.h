/*
 * Fixed-point 512-point FFT and OFDM symbol helpers for the 12 kHz
 * representation of the M0LTE.OfdmFm low 1.5 kHz band.
 *
 * A 12 kHz symbol of 528 samples (16-sample cyclic prefix plus 512-point
 * transform) is mathematically equivalent to the 48 kHz 2112-sample
 * symbol (64-sample prefix plus 2048-point transform): 23.4375 Hz carrier
 * spacing, 56 carriers on bins 9..64 (210.94 to 1500 Hz).
 */
#ifndef HELLO_OFDM_H
#define HELLO_OFDM_H

#include <stdint.h>

#include "modem/m0_prog.h"

#define OFDM_FFT_SIZE 512u
#define OFDM_CP_SAMPLES 16u
#define OFDM_SYMBOL_SAMPLES (OFDM_FFT_SIZE + OFDM_CP_SAMPLES)
#define OFDM_FIRST_BIN 9u
#define OFDM_CARRIERS 56u

/* In-place 512-point complex FFT, Q15 twiddles, int16 data. inverse = 1
 * uses conjugate twiddles for the inverse DFT without an N divisor. */
void ofdm_fft512(int16_t *re, int16_t *im, int inverse);

/* Builds one 12 kHz symbol from 56 complex carrier values (Q15) on bins
 * 9..64 with Hermitian symmetry. The caller supplies the 512-point
 * workspace so no shared scratch is kept here. */
void ofdm_tx_complex_symbol(const int16_t grid_re[OFDM_CARRIERS],
                            const int16_t grid_im[OFDM_CARRIERS],
                            int16_t out[OFDM_SYMBOL_SAMPLES],
                            int16_t fft_re[OFDM_FFT_SIZE],
                            int16_t fft_im[OFDM_FFT_SIZE]);
#if defined(M0_OFDM_ENABLE_Z32) && M0_OFDM_ENABLE_Z32
void ofdm_fft512_drive_filter(int16_t *re, int16_t *im, uint8_t inverse);
#endif

#endif /* HELLO_OFDM_H */
