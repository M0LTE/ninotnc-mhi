/*
 * Portable fixed-point PSK receiver for NinoTNC modes 5, 8, 9, 10 and 11.
 *
 * Input: signed 16-bit mono PCM at 57600 Hz (DC centred).
 * Mode 9:  300 symbols/s, 600 bit/s QPSK, 1500 Hz carrier, roll-off 0.35.
 * Mode 5:  1800 symbols/s, 3600 bit/s QPSK, 1650 Hz carrier, roll-off 0.25.
 * Mode 11: 1200 symbols/s, 2400 bit/s QPSK, 1500 Hz carrier, roll-off 0.35.
 * Mode 8:  300 symbols/s, 300 bit/s BPSK, 1500 Hz carrier, roll-off 0.35.
 * Mode 10: 1200 symbols/s, 1200 bit/s BPSK, 1500 Hz carrier, roll-off 0.35.
 *
 * Chain (all integer, no floating point, no dynamic allocation):
 *   DC blocker -> 32-bit NCO quadrature mixer at 57600 Hz -> CIC
 *   decimation to 8 samples/symbol (modes 8/9: /8 then /3; mode 5: /4;
 *   modes 10/11: /6) -> 97-tap (+/-6 symbol) Q15 RRC matched filter ->
 *   Gardner symbol timing loop with linear interpolation -> symbol-rate
 *   differential product -> carrier-offset window and seed (fourth power
 *   for QPSK, square for BPSK), per-symbol rotation tracker,
 *   decision-feedback differential detector (modes 9/10/11), plain conjugate
 *   product (mode 5) or BPSK decision-feedback detector (modes 8/10) ->
 *   IL2P+CRC streaming deframer -> AX.25 frame callback (without FCS).
 *
 * Differential QPSK symbol map (bits left then right, MSB first):
 *   11 -> 0 deg, 10 -> +90 deg, 01 -> +270 deg, 00 -> +180 deg.
 * BPSK: 1 -> hold phase, 0 -> 180 degree reversal.
 * The demodulator emits dibits (QPSK) or single bits (BPSK) in wire order
 * into il2p_deframer_push_bit.
 *
 * Fixed-point details (all integer, no libm):
 *   - Audio DC blocker: one-pole estimator in Q8, corner about 36 Hz.
 *   - NCO/mixer: 32-bit phase accumulator, 257-entry quarter-wave Q15 sine
 *     table, mixer output in int32 and scaled to Q14 baseband (~16384 = 1.0).
 *   - CIC decimators: order 4, modulo-2^32 unsigned integrator/comb state;
 *     mode 9 is /8 then /3 with >>12 and >>7 normalisation plus 128/81
 *     gain folded into its RRC taps; mode 5 is /4 with >>8 normalisation.
 *   - RRC matched filter: 97 taps (+/-6 symbols) at 8 samples/symbol in Q15,
 *     evaluated with symmetric folding; output samples are clamped to
 *     +/-16384 Q14 so all downstream products fit int32.
 *   - Timing: Gardner TED once per symbol, Q16 phase accumulator with
 *     1/8 symbol per 8-sps sample, linear interpolation in a 16-sample ring.
 *     Loop gain is 0.05 acquiring and 0.01 after DCD.
 *   - Carrier/rotation: symbol-rate conjugate product, fourth-power offset
 *     window (1/16 symbol memory mode 9, 1/64 mode 5), CORDIC atan2 seed of
 *     angle/4 clamped to +/-pi/4 (unambiguous +/-baud/8), per-symbol tracked
 *     rotation clamped to +/-pi/20 (mode 9) or +/-pi/8 (mode 5), gains
 *     0.05 / 0.01, leak 0.98 when DCD is low. Angles use 2^24 units = 2*pi.
 *   - Decision: decision-feedback differential detector with reference
 *     memory 0.95 (mode 9); plain de-rotated conjugate product with residual
 *     phase tracker (mode 5). DCD is the fourth-power decision coherence
 *     averaged over 32 symbols (assert 0.55, release 0.10).
 *   - Energy busy: 40 ms in-band power blocks over the RRC output against a
 *     slow noise floor (4x assert, 2x release, 3-block hold).
 *
 * The engine is scale-invariant in its decisions and saturates internal
 * filter state so full-scale and weak inputs both decode without overflow.
 * The state is fixed size (about 2 KB, dominated by the IL2P deframer).
 * The per-sample call is bursty (RRC and symbol work on decimated ticks);
 * on the dsPIC feed signed samples from a ring in the main loop via
 * qpsk_rx_push_sample or qpsk_rx_push_block rather than from the ADC ISR.
 */
#ifndef HELLO_QPSK_RX_H
#define HELLO_QPSK_RX_H

#include <stdint.h>

#include "il2p.h"

#define QPSK_RX_SAMPLE_RATE 57600ul
#define QPSK_RX_MODE9 9u
#define QPSK_RX_MODE5 5u
#define QPSK_RX_MODE11 11u
#define QPSK_RX_MODE8 8u
#define QPSK_RX_MODE10 10u

#define QPSK_RX_RRC_LEN 97u
#define QPSK_RX_RRC_HALF 48u
#define QPSK_RX_RRC_COEFFS (QPSK_RX_RRC_HALF + 1u)
#define QPSK_RX_Z_RING 16u

typedef enum {
    QPSK_RX_OK = 0,
    QPSK_RX_ERR_ARG = -1,
    QPSK_RX_ERR_MODE = -2
} qpsk_rx_err_t;

/* Called once per FCS/CRC-valid AX.25 frame, without FCS. The frame pointer
 * is owned by the receiver and is valid only during the callback. */
typedef void (*qpsk_rx_frame_cb_t)(void *user, const uint8_t *frame,
                                   uint16_t len);

typedef struct {
    uint32_t frames;
    uint32_t rs_failures;
    uint32_t crc_failures;
    uint32_t format_failures;
    uint32_t samples;
    uint32_t symbols;
    int32_t freq_offset_centihz; /* estimated carrier offset, 0.01 Hz units */
    int32_t quality_q15;         /* decision coherence, -32768..32767 */
    uint8_t dcd;
    uint8_t energy_busy;
    uint8_t carrier_busy;
} qpsk_rx_stats_t;

typedef struct {
    /* Configuration and callback. */
    uint8_t mode;
    uint8_t pad0;
    uint16_t baud;
    uint8_t decim_a;
    uint8_t shift_a;
    uint8_t stage_b;
    uint8_t pad1;
    int32_t limit_a;
    uint32_t nco_inc;
    const int16_t *rrc; /* full 97-tap matched filter, oldest to newest */
    qpsk_rx_frame_cb_t callback;
    void *user;

    /* Counters and measurements. */
    uint32_t sample_count;
    uint32_t symbol_count;
    int32_t freq_offset_centihz;
    int32_t quality_q15;
    uint8_t dcd;
    uint8_t energy_busy;
    uint8_t carrier_busy;

    /* DC blocker and NCO. */
    int32_t dc_q8;
    uint32_t nco_phase;

    /* CIC stage A: decimate by 8 (modes 8/9), 4 (mode 5) or 6 (modes 10/11), order 4. */
    uint32_t cic_a_int_i[4];
    uint32_t cic_a_int_q[4];
    uint32_t cic_a_comb_i[4];
    uint32_t cic_a_comb_q[4];
    uint8_t cic_a_count;

    /* CIC stage B (modes 8/9 only): decimate by 3, order 4. */
    uint32_t cic_b_int_i[4];
    uint32_t cic_b_int_q[4];
    uint32_t cic_b_comb_i[4];
    uint32_t cic_b_comb_q[4];
    uint8_t cic_b_count;

    /* RRC matched filter history, duplicated for contiguous access. */
    int16_t rrc_hi[2u * QPSK_RX_RRC_LEN];
    int16_t rrc_hq[2u * QPSK_RX_RRC_LEN];
    uint8_t rrc_pos;

    /* Matched-filter output ring at 8 samples/symbol, Q14 S16. */
    int16_t z_i[QPSK_RX_Z_RING];
    int16_t z_q[QPSK_RX_Z_RING];
    uint8_t z_pos;

    /* Symbol timing (Q16 fraction of a symbol) and TED state. */
    int32_t phase_q16;
    int32_t zprev_i;
    int32_t zprev_q;
    uint8_t have_prev;

    /* Carrier offset window, rotation seed/tracker and DCD. */
    int32_t off_re;
    int32_t off_im;
    int32_t avg_diff_mag;
    int32_t seed_rot;
    int32_t tracked_rot;
    int32_t rot_cos_q15;
    int32_t rot_sin_q15;
    int32_t dcd_coh_q15;
    uint8_t window_coherent;
    uint8_t dcd_was;
    uint8_t energy_was_busy;
    uint8_t prev_busy;
    uint8_t tracker_active;

    /* Decision-feedback reference (QPSK/BPSK) and quadrant/polarity state. */
    int32_t ref_i;
    int32_t ref_q;
    uint8_t ref_valid;
    uint8_t prev_abs;
    uint8_t prev_pol;

    /* In-band energy (channel busy) detector. */
    int64_t energy_block_sum;
    uint32_t energy_block_samples;
    uint32_t energy_block_len;
    int32_t energy_floor;
    uint8_t energy_seed_blocks;
    uint8_t energy_hold;

    /* IL2P+CRC deframer and frame buffers. */
    il2p_deframer_t deframer;
} qpsk_rx_t;

/* Initialises a receiver for mode 5, 8, 9, 10 or 11. callback may be NULL.
 * Returns QPSK_RX_OK, QPSK_RX_ERR_ARG or QPSK_RX_ERR_MODE. */
int qpsk_rx_init(qpsk_rx_t *rx, uint8_t mode, qpsk_rx_frame_cb_t callback,
                 void *user);

/* Feeds one signed 16-bit sample at 57600 Hz from the main loop or a ring
 * buffer. Returns QPSK_RX_OK or QPSK_RX_ERR_ARG. */
int qpsk_rx_push_sample(qpsk_rx_t *rx, int16_t sample);

/* Feeds a block of samples. */
void qpsk_rx_push_block(qpsk_rx_t *rx, const int16_t *samples, uint32_t count);

/* Clears demodulator, burst state, deframer and counters; keeps mode and
 * callback. */
void qpsk_rx_reset(qpsk_rx_t *rx);

void qpsk_rx_get_stats(const qpsk_rx_t *rx, qpsk_rx_stats_t *out);

/* Last measured carrier offset in 0.01 Hz units (signed; positive is above
 * the nominal carrier). Zero until the offset window is coherent. */
int32_t qpsk_rx_frequency_offset_centihz(const qpsk_rx_t *rx);

uint8_t qpsk_rx_dcd(const qpsk_rx_t *rx);

#endif /* HELLO_QPSK_RX_H */
