/*
 * Fixed-point AFSK transmitters for NinoTNC modes 7, 12 and 14.
 */
#include "afsk_tx.h"

#include "afsk_tables.inc"

/* 32-bit phase increments at 57600 Hz. */
#define AFSK_TX_INC_1200 0x05555555ul
#define AFSK_TX_INC_2200 0x09C71C72ul
#define AFSK_TX_INC_1700 126761188ul

/* Complex baseband offset: +100 Hz at 3600 Hz = 1/36 cycle per sample. */
#define AFSK300_BB_STEP 119304647ul
#define AFSK300_BB_LPF_TAPS 97u

#ifdef __XC16__
extern int32_t dsp_fir_i32_asm(const int16_t *samples, const int16_t *coeff,
                               uint16_t count);
#endif

static int32_t clamp_i32_afsk_tx(int32_t v)
{
    if (v > 32767) {
        return 32767;
    }
    if (v < -32768) {
        return -32768;
    }
    return v;
}

uint32_t afsk_tx_total_samples(uint8_t mode, uint32_t nbits)
{
    if (nbits == 0ul) {
        return 0ul;
    }
    if (mode == AFSK_TX_MODE7) {
        if (nbits > 0xFFFFFFFFul / 48ul) {
            return 0ul;
        }
        return nbits * 48ul;
    }
    if (mode == AFSK_TX_MODE12 || mode == AFSK_TX_MODE14) {
        uint64_t ticks = (uint64_t)nbits * (uint64_t)AFSK300_BASE_PER_BIT +
                         (uint64_t)AFSK300_FLUSH_TICKS;
        uint64_t samples = ticks * (uint64_t)AFSK300_INTERP;

        if (samples > 0xFFFFFFFFull) {
            return 0ul;
        }
        return (uint32_t)samples;
    }
    return 0ul;
}

uint32_t afsk_tx_preamble_bits(uint8_t mode, uint32_t txdelay_ms)
{
    uint64_t bits;
    uint32_t bit_rate;

    if (mode == AFSK_TX_MODE7) {
        bit_rate = 1200ul;
    } else if (mode == AFSK_TX_MODE14) {
        bit_rate = 300ul;
    } else if (mode == AFSK_TX_MODE12) {
        uint64_t raw = ((uint64_t)txdelay_ms * 300ull) / 1000ull;
        uint64_t training;

        if (raw < 16ull) {
            training = 8ull;
        } else {
            training = raw - 16ull;
            if (training < 8ull) {
                training = 8ull;
            }
        }
        if (training > 0xFFFFFFF0ull) {
            return 0xFFFFFFF0ul;
        }
        /* Training zeros plus the two opening flags. */
        return (uint32_t)training + 16ul;
    } else {
        return 0ul;
    }
    bits = ((uint64_t)txdelay_ms * (uint64_t)bit_rate) / 1000ull;
    if (bits < 16ull) {
        bits = 16ull;
    }
    if (bits > 0xFFFFFFFEul) {
        bits = 0xFFFFFFFEul;
    }
    return (uint32_t)bits;
}

static void set_bit_msb(uint8_t *out, uint32_t pos, uint8_t bit)
{
    if (bit != 0u) {
        out[pos >> 3] |= (uint8_t)(1u << (7u - (pos & 7u)));
    }
}

uint32_t afsk_tx_pack_il2p_bits(uint8_t *out, uint32_t cap_bits,
                                uint8_t mode, uint32_t txdelay_ms,
                                const uint8_t *wire, uint16_t wire_len)
{
    uint32_t pre;
    uint64_t total64;
    uint32_t total;
    uint32_t nbytes;
    uint32_t i;
    uint32_t pos;

    if (out == 0 || (wire == 0 && wire_len != 0u)) {
        return 0ul;
    }
    if (mode != AFSK_TX_MODE7 && mode != AFSK_TX_MODE14) {
        return 0ul;
    }
    pre = afsk_tx_preamble_bits(mode, txdelay_ms);
    total64 = (uint64_t)pre + 24ull + (uint64_t)wire_len * 8ull;
    if (total64 > (uint64_t)cap_bits || total64 > 0xFFFFFFFFull) {
        return 0ul;
    }
    total = (uint32_t)total64;
    nbytes = (total + 7ul) >> 3;
    for (i = 0ul; i < nbytes; i++) {
        out[i] = 0u;
    }
    /* Alternating preamble, bit i = i & 1 (starts with 0), as pdn's
     * Il2pFramer.Alternating. */
    for (i = 0ul; i < pre; i++) {
        set_bit_msb(out, i, (uint8_t)(i & 1ul));
    }
    pos = pre;
    for (i = 0ul; i < 24ul; i++) {
        set_bit_msb(out, pos + i,
                    (uint8_t)((AFSK_TX_IL2P_SYNC >> (23u - i)) & 1ul));
    }
    pos += 24ul;
    for (i = 0ul; i < (uint32_t)wire_len; i++) {
        uint8_t v = wire[i];
        uint32_t b;

        for (b = 0ul; b < 8ul; b++) {
            set_bit_msb(out, pos + i * 8ul + b,
                        (uint8_t)((v >> (7u - b)) & 1u));
        }
    }
    return total;
}

typedef struct {
    uint8_t *out;
    uint32_t cap_bits;
    uint32_t pos;
} msb_writer_t;

static uint8_t writer_put(msb_writer_t *w, uint8_t bit)
{
    if (w->pos >= w->cap_bits) {
        return 0u;
    }
    set_bit_msb(w->out, w->pos, bit);
    w->pos++;
    return 1u;
}

static uint8_t writer_flag(msb_writer_t *w)
{
    uint8_t i;

    /* 0x7E sent LSB first: 0 1 1 1 1 1 1 0. */
    for (i = 0u; i < 8u; i++) {
        if (!writer_put(w, (uint8_t)((0x7Eu >> i) & 1u))) {
            return 0u;
        }
    }
    return 1u;
}

uint32_t afsk_tx_pack_hdlc_bits(uint8_t *out, uint32_t cap_bits,
                                uint8_t mode, uint32_t txdelay_ms,
                                const uint8_t *frame, uint16_t frame_len)
{
    msb_writer_t w;
    uint32_t pre;
    uint32_t training;
    uint32_t i;
    uint8_t ones = 0u;
    uint32_t nbytes;

    if (out == 0 || frame == 0 || frame_len == 0u ||
        mode != AFSK_TX_MODE12) {
        return 0ul;
    }
    pre = afsk_tx_preamble_bits(mode, txdelay_ms);
    training = pre - 16ul;
    if ((uint64_t)training + 16ull + (uint64_t)frame_len * 10ull + 16ull >
        (uint64_t)cap_bits) {
        return 0ul;
    }
    /* Clear the worst-case byte count so unwritten bits are zero. */
    nbytes = (cap_bits + 7ul) >> 3;
    for (i = 0ul; i < nbytes; i++) {
        out[i] = 0u;
    }
    w.out = out;
    w.cap_bits = cap_bits;
    w.pos = training; /* training zero bits */
    if (!writer_flag(&w) || !writer_flag(&w)) {
        return 0ul;
    }
    for (i = 0ul; i < (uint32_t)frame_len; i++) {
        uint8_t v = frame[i];
        uint8_t b;

        for (b = 0u; b < 8u; b++) {
            uint8_t bit = (uint8_t)((v >> b) & 1u);

            if (!writer_put(&w, bit)) {
                return 0ul;
            }
            if (bit != 0u) {
                ones++;
                if (ones == 5u) {
                    if (!writer_put(&w, 0u)) {
                        return 0ul;
                    }
                    ones = 0u;
                }
            } else {
                ones = 0u;
            }
        }
    }
    if (!writer_flag(&w) || !writer_flag(&w)) {
        return 0ul;
    }
    /* NRZI line coding over the whole stream (training zeros, flags and
     * data): a logical 0 toggles the tone, a logical 1 holds it. The tone
     * mapping is mark 1600 Hz for level 1, space 1800 Hz for level 0. */
    {
        uint8_t level = 0u;
        uint32_t p;

        for (p = 0ul; p < w.pos; p++) {
            uint8_t logical = (uint8_t)((out[p >> 3] >>
                                         (7u - (p & 7u))) & 1u);
            uint8_t mask = (uint8_t)(1u << (7u - (p & 7u)));

            if (logical == 0u) {
                level ^= 1u;
            }
            if (level != 0u) {
                out[p >> 3] |= mask;
            } else {
                out[p >> 3] &= (uint8_t)(~mask);
            }
        }
    }
    return w.pos;
}

int afsk_tx_init(afsk_tx_t *tx, uint8_t mode, const uint8_t *bits,
                 uint32_t nbits)
{
    uint32_t total;
    uint32_t i;

    if (tx == 0 || bits == 0) {
        return AFSK_TX_ERR_ARG;
    }
    if (mode != AFSK_TX_MODE7 && mode != AFSK_TX_MODE12 &&
        mode != AFSK_TX_MODE14) {
        return AFSK_TX_ERR_MODE;
    }
    total = afsk_tx_total_samples(mode, nbits);
    if (nbits == 0ul || total == 0ul) {
        return AFSK_TX_ERR_ARG;
    }
    tx->bits = bits;
    tx->nbits = nbits;
    tx->bit_index = 0ul;
    tx->sample_index = 0ul;
    tx->total_samples = total;
    tx->phase = 0ul;
    tx->carrier_phase = 0ul;
    tx->sample_in_bit = 0u;
    tx->mode = mode;
    tx->samples_per_bit = (uint8_t)(mode == AFSK_TX_MODE7 ? 48u : 12u);
    tx->bb_fir_head = 0u;
    for (i = 0ul; i < 2u * AFSK300_BB_LPF_TAPS; i++) {
        tx->bb_fir_i[i] = 0;
        tx->bb_fir_q[i] = 0;
    }
    for (i = 0ul; i < 7u; i++) {
        tx->bb_hist_i[i] = 0;
        tx->bb_hist_q[i] = 0;
    }
    return AFSK_TX_OK;
}

static int32_t filter_u16_step(const int16_t *samples, const int16_t *coeff,
                               uint16_t count)
{
#ifdef __XC16__
    return dsp_fir_i32_asm(samples, coeff, count);
#else
    int32_t acc = 0;
    uint16_t i;

    for (i = 0u; i < count; i++) {
        acc += (int32_t)samples[i] * (int32_t)coeff[i];
    }
    return acc;
#endif
}

static void afsk300_baseband_tick(afsk_tx_t *tx)
{
    int32_t bi = 0;
    int32_t bq = 0;
    uint8_t head;
    int32_t ai;
    int32_t aq;
    int32_t fi;
    int32_t fq;
    uint32_t i;

    if (tx->bit_index < tx->nbits) {
        uint8_t bit = (uint8_t)((tx->bits[tx->bit_index >> 3] >>
                                 (7u - (tx->bit_index & 7u))) & 1u);
        uint16_t idx;
        int32_t sn;
        int32_t cs;

        /* Mark 1600 Hz is -100 Hz from the 1700 Hz carrier; space 1800 Hz
         * is +100 Hz. */
        if (bit != 0u) {
            tx->phase -= AFSK300_BB_STEP;
        } else {
            tx->phase += AFSK300_BB_STEP;
        }
        idx = (uint16_t)((tx->phase >> 22) & 1023ul);
        sn = (int32_t)afsk_sin_q15[idx];
        cs = (int32_t)afsk_sin_q15[(idx + 256u) & 1023u];
        bi = (cs * AFSK300_OSC_AMP + 16384) >> 15;
        bq = (sn * AFSK300_OSC_AMP + 16384) >> 15;
        tx->sample_in_bit++;
        if (tx->sample_in_bit >= 12u) {
            tx->sample_in_bit = 0u;
            tx->bit_index++;
        }
    }

    head = tx->bb_fir_head;
    tx->bb_fir_i[head] = (int16_t)bi;
    tx->bb_fir_i[head + AFSK300_BB_LPF_TAPS] = (int16_t)bi;
    tx->bb_fir_q[head] = (int16_t)bq;
    tx->bb_fir_q[head + AFSK300_BB_LPF_TAPS] = (int16_t)bq;
    head++;
    if (head >= AFSK300_BB_LPF_TAPS) {
        head = 0u;
    }
    tx->bb_fir_head = head;
    ai = filter_u16_step(&tx->bb_fir_i[head], afsk300_bb_lpf,
                         AFSK300_BB_LPF_TAPS);
    aq = filter_u16_step(&tx->bb_fir_q[head], afsk300_bb_lpf,
                         AFSK300_BB_LPF_TAPS);
    fi = clamp_i32_afsk_tx((ai + 16384) >> 15);
    fq = clamp_i32_afsk_tx((aq + 16384) >> 15);
    for (i = 6u; i > 0u; i--) {
        tx->bb_hist_i[i] = tx->bb_hist_i[i - 1u];
        tx->bb_hist_q[i] = tx->bb_hist_q[i - 1u];
    }
    tx->bb_hist_i[0] = (int16_t)fi;
    tx->bb_hist_q[0] = (int16_t)fq;
}

int afsk_tx_next(afsk_tx_t *tx, int16_t *sample)
{
    uint32_t inc;

    if (tx == 0 || sample == 0) {
        return -1;
    }
    if (tx->sample_index >= tx->total_samples) {
        return 0;
    }
    if (tx->mode == AFSK_TX_MODE7) {
        uint8_t bit = (uint8_t)((tx->bits[tx->bit_index >> 3] >>
                                 (7u - (tx->bit_index & 7u))) & 1u);
        uint16_t idx;
        int32_t s;

        inc = (bit != 0u) ? AFSK_TX_INC_1200 : AFSK_TX_INC_2200;
        tx->phase += inc;
        idx = (uint16_t)((tx->phase >> 22) & 1023ul);
        s = (int32_t)afsk_sin_q15[idx];
        tx->sample_in_bit++;
        if (tx->sample_in_bit >= tx->samples_per_bit) {
            tx->sample_in_bit = 0u;
            tx->bit_index++;
        }
        tx->sample_index++;
        *sample = (int16_t)s;
        return 1;
    }

    {
        uint32_t p = tx->sample_index & (AFSK300_INTERP - 1ul);
        int32_t si_acc = 0;
        int32_t sq_acc = 0;
        int32_t si;
        int32_t sq;
        uint32_t idx;
        int32_t sc;
        int32_t cc;
        int32_t mix;
        int32_t s;
        uint32_t q;

        if (p == 0u) {
            afsk300_baseband_tick(tx);
        }
        for (q = 0ul; q < 7ul; q++) {
            int32_t c = (int32_t)afsk300_interp[p][q];

            si_acc += (int32_t)tx->bb_hist_i[q] * c;
            sq_acc += (int32_t)tx->bb_hist_q[q] * c;
        }
        si = (si_acc + 16384) >> 15;
        sq = (sq_acc + 16384) >> 15;

        tx->carrier_phase += AFSK_TX_INC_1700;
        idx = (tx->carrier_phase >> 22) & 1023ul;
        sc = (int32_t)afsk_sin_q15[idx];
        cc = (int32_t)afsk_sin_q15[(idx + 256u) & 1023u];
        mix = sc * si + cc * sq;
        s = clamp_i32_afsk_tx((mix + 16384) >> 15);

        tx->sample_index++;
        *sample = (int16_t)s;
        return 1;
    }
}
