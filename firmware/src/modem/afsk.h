/*
 * Bell 202 AFSK modulator and demodulator (1200 baud, mark 1200 Hz,
 * space 2200 Hz) sampled at 57600 Hz.
 *
 * 57600 / 1200 = 48 samples per bit exactly.  The same integer arithmetic
 * runs in the dsPIC33EP256GP502 ADC and timer interrupts and in the host
 * simulation tests.
 */
#ifndef HELLO_AFSK_H
#define HELLO_AFSK_H

#include <stdint.h>

#define AFSK_SAMPLE_RATE 57600u
#define AFSK_BAUD        1200u
#define AFSK_SAMPLES_PER_BIT 48u

#define AFSK_FREQ_MARK  1200u
#define AFSK_FREQ_SPACE 2200u

/* 2^32 * frequency / sample rate, rounded. */
#define AFSK_INC_MARK  0x05555555ul  /* 1200 Hz */
#define AFSK_INC_SPACE 0x09C71C72ul  /* 2200 Hz */

/* 256-entry signed sine table, 127 * sin(2*pi*i/256). Kept in data RAM
 * (not const) deliberately: the firmware copies it at startup so the ISR
 * can index it directly without PSV table reads. */
extern int8_t afsk_sine_table[256];

typedef struct {
    uint32_t phase;
} afsk_mod_t;

void afsk_mod_init(afsk_mod_t *m);

/* Generate the next 8-bit signed sample for one tone:
 * mark != 0 -> 1200 Hz, mark == 0 -> 2200 Hz. Phase is continuous. */
int8_t afsk_mod_sample(afsk_mod_t *m, uint8_t mark);

/* Demodulator state. */
#define AFSK_MIX_LEN 48u

typedef struct {
    int32_t dc;                    /* slow DC tracker, starts at ADC midscale */
    uint32_t phase_mark;
    uint32_t phase_space;
    int16_t mix_mark[AFSK_MIX_LEN][2];
    int16_t mix_space[AFSK_MIX_LEN][2];
    uint8_t mix_idx;
    int32_t sum_mi;
    int32_t sum_mq;
    int32_t sum_si;
    int32_t sum_sq;
    int32_t energy_avg;            /* smoothed total tone energy (for DCD) */
    uint8_t tone_prev;
    uint8_t have_prev;
    uint8_t last_tone;
    uint8_t have_last_tone;
    uint8_t bit_phase;             /* 0..47 sample position inside bit */
} afsk_demod_t;

void afsk_demod_init(afsk_demod_t *d);

/* Feed one raw ADC sample (0..4095). Returns -1 when no bit is ready,
 * otherwise the demodulated, NRZI-decoded data bit (0 or 1). */
int8_t afsk_demod_sample(afsk_demod_t *d, int16_t adc_sample);

#endif /* HELLO_AFSK_H */
