/*
 * Portable fixed-point C4FSK receiver for NinoTNC modes 3 (9600 bit/s,
 * 4800 symbols/s) and 1 (19200 bit/s, 9600 symbols/s) at 57600 Hz.
 *
 * Input is signed 16-bit mono PCM at 57600 Hz, DC centred. Chain:
 *   57-tap Hann-windowed sinc low-pass (cutoff 1.5 x symbol rate) ->
 *   20 ms energy gate with adaptive noise floor (6 dB assert, 3 dB release,
 *   100 ms hold) -> outer envelope tracker (peak follower for the first
 *   32 symbols, then decision-directed outer tracker) -> 4-PAM slicer and
 *   5-tap decision-directed NLMS equalizer (frozen on the outer-alternating
 *   0x77 preamble) -> shared IL2P+CRC streaming deframer (sync 0x57DF7F).
 *
 * This is a single timing phase rather than pdn's seven-phase diversity
 * receiver; it uses integer arithmetic, no floating point, no allocation,
 * and fixed state of about 1.2 KB (dominated by the IL2P deframer).
 */
#ifndef HELLO_C4FSK_RX_H
#define HELLO_C4FSK_RX_H

#include <stdint.h>

#include "il2p.h"

#define C4FSK_RX_SAMPLE_RATE 57600ul
#define C4FSK_RX_MODE3 3u
#define C4FSK_RX_MODE1 1u
#define C4FSK_RX_FIR_TAPS 57u
#define C4FSK_RX_FIR_HALF 29u
#define C4FSK_RX_FFE_TAPS 5u

typedef enum {
    C4FSK_RX_OK = 0,
    C4FSK_RX_ERR_ARG = -1,
    C4FSK_RX_ERR_MODE = -2
} c4fsk_rx_err_t;

typedef void (*c4fsk_rx_frame_cb_t)(void *user, const uint8_t *frame,
                                    uint16_t len);

typedef struct {
    uint32_t frames;
    uint32_t rs_failures;
    uint32_t crc_failures;
    uint32_t format_failures;
    uint32_t samples;
    uint32_t symbols;
    uint8_t dcd;
    uint8_t energy_busy;
    uint8_t carrier_busy;
} c4fsk_rx_stats_t;

typedef struct {
    uint8_t mode;
    uint8_t pad0;
    uint16_t baud;
    uint32_t inc_q16;          /* symbol clock increment per sample, Q16 */
    const int16_t *fir_coeff;  /* 29 symmetric half coefficients, Q15 */
    c4fsk_rx_frame_cb_t callback;
    void *user;

    uint32_t sample_count;
    uint32_t symbol_count;

    /* Receive low-pass FIR state (duplicated ring). */
    uint8_t fir_head;
    uint8_t pad1;
    int16_t fir_buf[2u * C4FSK_RX_FIR_TAPS];

    /* 20 ms energy gate. */
    int32_t energy_sum;
    int32_t energy_floor;
    uint16_t energy_count;
    uint8_t energy_seed;
    uint8_t energy_hold;
    uint8_t energy_busy;

    /* Burst gate, envelope and clock. */
    uint8_t gate_open;
    uint8_t last_sign;
    uint16_t symbols_since_gate;
    int32_t peak_high;         /* Q8 filtered sample units */
    int32_t peak_low;
    int32_t clock_phase_q16;
    int16_t prev_filtered;
    uint8_t upsample;

    /* 5-tap decision-directed equalizer, Q12 taps and Q8 history. */
    int32_t ffe_taps[C4FSK_RX_FFE_TAPS];
    int16_t ffe_hist[C4FSK_RX_FFE_TAPS];
    uint8_t ffe_count;
    uint8_t prev_level;
    uint8_t alt_run;
    uint8_t nonalt_run;
    uint8_t frozen;
    uint8_t pad2;

    il2p_deframer_t deframer;
} c4fsk_rx_t;

int c4fsk_rx_init(c4fsk_rx_t *rx, uint8_t mode, c4fsk_rx_frame_cb_t callback,
                  void *user);
int c4fsk_rx_push_sample(c4fsk_rx_t *rx, int16_t sample);
void c4fsk_rx_push_block(c4fsk_rx_t *rx, const int16_t *samples, uint32_t count);
void c4fsk_rx_reset(c4fsk_rx_t *rx);
void c4fsk_rx_get_stats(const c4fsk_rx_t *rx, c4fsk_rx_stats_t *out);
uint8_t c4fsk_rx_dcd(const c4fsk_rx_t *rx);

#endif /* HELLO_C4FSK_RX_H */
