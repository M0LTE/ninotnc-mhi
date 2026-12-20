/*
 * Fixed-point GFSK transmitters for NinoTNC modes 0, 2 and 4.
 */
#include "gfsk_tx.h"

#include "gfsk_tables.inc"

#define GFSK_AMP_9600 ((int16_t)17400)
#define GFSK_AMP_4800 ((int16_t)21500)

#ifdef __XC16__
extern int32_t dsp_fir_i32_asm(const int16_t *samples, const int16_t *coeff,
                               uint16_t count);
#endif

static int32_t clamp_i32_gfsk_tx(int32_t v)
{
    if (v > 32767) {
        return 32767;
    }
    if (v < -32768) {
        return -32768;
    }
    return v;
}

uint32_t gfsk_tx_total_samples(uint8_t mode, uint32_t nbits)
{
    uint32_t sps;

    if (nbits == 0ul) {
        return 0ul;
    }
    if (mode == GFSK_TX_MODE0 || mode == GFSK_TX_MODE2) {
        sps = 6ul;
    } else if (mode == GFSK_TX_MODE4) {
        sps = 12ul;
    } else {
        return 0ul;
    }
    if (nbits > (0xFFFFFFFFul - GFSK_TX_FILTER_TAPS) / sps) {
        return 0ul;
    }
    return nbits * sps + GFSK_TX_FILTER_TAPS;
}

uint32_t gfsk_tx_preamble_bits(uint8_t mode, uint32_t txdelay_ms)
{
    uint64_t bits;
    uint32_t baud;

    if (mode == GFSK_TX_MODE0) {
        uint64_t flags = ((uint64_t)txdelay_ms * 9600ull) / 8000ull;

        if (flags < 2ull) {
            flags = 2ull;
        }
        if (flags > 0x1FFFFFFFull) {
            flags = 0x1FFFFFFFull;
        }
        return (uint32_t)(flags * 8ull);
    }
    if (mode == GFSK_TX_MODE2) {
        baud = 9600ul;
    } else if (mode == GFSK_TX_MODE4) {
        baud = 4800ul;
    } else {
        return 0ul;
    }
    bits = ((uint64_t)txdelay_ms * (uint64_t)baud) / 1000ull;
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

uint32_t gfsk_tx_pack_il2p_bits(uint8_t *out, uint32_t cap_bits,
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
    if (mode != GFSK_TX_MODE2 && mode != GFSK_TX_MODE4) {
        return 0ul;
    }
    pre = gfsk_tx_preamble_bits(mode, txdelay_ms);
    total64 = (uint64_t)pre + 24ull + (uint64_t)wire_len * 8ull;
    if (total64 > (uint64_t)cap_bits || total64 > 0xFFFFFFFFull) {
        return 0ul;
    }
    total = (uint32_t)total64;
    nbytes = (total + 7ul) >> 3;
    for (i = 0ul; i < nbytes; i++) {
        out[i] = 0u;
    }
    for (i = 0ul; i < pre; i++) {
        set_bit_msb(out, i, (uint8_t)(i & 1ul));
    }
    pos = pre;
    for (i = 0ul; i < 24ul; i++) {
        set_bit_msb(out, pos + i,
                    (uint8_t)((GFSK_TX_IL2P_SYNC >> (23u - i)) & 1ul));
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
    uint8_t ok;
    uint8_t level;       /* NRZI line state */
    uint32_t scr_state;  /* G3RUH 17-bit shift state */
} hdlc_phy_writer_t;

static void hdlc_phy_put(hdlc_phy_writer_t *w, uint8_t bit)
{
    uint8_t scr;

    if (bit == 0u) {
        w->level ^= 1u;
    }
    scr = (uint8_t)((w->level ^ (w->scr_state >> 16) ^
                     (w->scr_state >> 11)) & 1u);
    w->scr_state = ((w->scr_state << 1) | (uint32_t)scr) & 0x1FFFFul;
    if (w->pos >= w->cap_bits) {
        w->ok = 0u;
        return;
    }
    set_bit_msb(w->out, w->pos, scr);
    w->pos++;
}

static void hdlc_phy_flag(hdlc_phy_writer_t *w)
{
    uint8_t i;

    for (i = 0u; i < 8u; i++) {
        hdlc_phy_put(w, (uint8_t)((0x7Eu >> i) & 1u));
    }
}

uint32_t gfsk_tx_pack_hdlc_bits(uint8_t *out, uint32_t cap_bits,
                                uint8_t mode, uint32_t txdelay_ms,
                                const uint8_t *frame, uint16_t frame_len)
{
    hdlc_phy_writer_t w;
    uint32_t pre;
    uint32_t flags;
    uint32_t i;
    uint32_t nbytes;
    uint8_t ones = 0u;

    if (out == 0 || frame == 0 || frame_len == 0u ||
        mode != GFSK_TX_MODE0) {
        return 0ul;
    }
    pre = gfsk_tx_preamble_bits(mode, txdelay_ms);
    flags = pre >> 3;
    if ((uint64_t)pre + (uint64_t)frame_len * 10ull + 16ull >
        (uint64_t)cap_bits) {
        return 0ul;
    }
    nbytes = cap_bits >> 3;
    for (i = 0ul; i < nbytes; i++) {
        out[i] = 0u;
    }
    w.out = out;
    w.cap_bits = cap_bits;
    w.pos = 0ul;
    w.ok = 1u;
    w.level = 0u;
    w.scr_state = 0ul;
    for (i = 0ul; i < flags; i++) {
        hdlc_phy_flag(&w);
    }
    for (i = 0ul; i < (uint32_t)frame_len; i++) {
        uint8_t v = frame[i];
        uint8_t b;

        for (b = 0u; b < 8u; b++) {
            uint8_t bit = (uint8_t)((v >> b) & 1u);

            hdlc_phy_put(&w, bit);
            if (bit != 0u) {
                ones++;
                if (ones == 5u) {
                    hdlc_phy_put(&w, 0u);
                    ones = 0u;
                }
            } else {
                ones = 0u;
            }
        }
    }
    hdlc_phy_flag(&w);
    hdlc_phy_flag(&w);
    if (!w.ok) {
        return 0ul;
    }
    return w.pos;
}

int gfsk_tx_init(gfsk_tx_t *tx, uint8_t mode, const uint8_t *bits,
                 uint32_t nbits)
{
    uint32_t total;
    uint32_t i;

    if (tx == 0 || bits == 0) {
        return GFSK_TX_ERR_ARG;
    }
    if (mode == GFSK_TX_MODE0 || mode == GFSK_TX_MODE2) {
        tx->samples_per_bit = 6u;
        tx->coeff = gfsk_lpf_mode9600;
        tx->amp = GFSK_AMP_9600;
    } else if (mode == GFSK_TX_MODE4) {
        tx->samples_per_bit = 12u;
        tx->coeff = gfsk_lpf_mode4800;
        tx->amp = GFSK_AMP_4800;
    } else {
        return GFSK_TX_ERR_MODE;
    }
    total = gfsk_tx_total_samples(mode, nbits);
    if (nbits == 0ul || total == 0ul) {
        return GFSK_TX_ERR_ARG;
    }
    tx->bits = bits;
    tx->nbits = nbits;
    tx->bit_index = 0ul;
    tx->sample_index = 0ul;
    tx->total_samples = total;
    tx->sample_in_bit = 0u;
    tx->hist_pos = 0u;
    tx->mode = mode;
    for (i = 0ul; i < 2u * GFSK_TX_FILTER_TAPS; i++) {
        tx->hist[i] = 0;
    }
    return GFSK_TX_OK;
}

int gfsk_tx_next(gfsk_tx_t *tx, int16_t *sample)
{
    int32_t level = 0;
    uint16_t pos;
    int32_t acc;
    int32_t v;
    uint32_t data_samples;
    uint32_t i;

    if (tx == 0 || sample == 0) {
        return -1;
    }
    if (tx->sample_index >= tx->total_samples) {
        return 0;
    }
    data_samples = tx->nbits * (uint32_t)tx->samples_per_bit;
    if (tx->sample_index < data_samples) {
        uint8_t bit = (uint8_t)((tx->bits[tx->bit_index >> 3] >>
                                 (7u - (tx->bit_index & 7u))) & 1u);

        level = (bit != 0u) ? (int32_t)tx->amp : -(int32_t)tx->amp;
        tx->sample_in_bit++;
        if (tx->sample_in_bit >= tx->samples_per_bit) {
            tx->sample_in_bit = 0u;
            tx->bit_index++;
        }
    }
    pos = tx->hist_pos;
    tx->hist[pos] = (int16_t)level;
    tx->hist[pos + GFSK_TX_FILTER_TAPS] = (int16_t)level;
    pos++;
    if (pos >= GFSK_TX_FILTER_TAPS) {
        pos = 0u;
    }
    tx->hist_pos = (uint8_t)pos;
#ifdef __XC16__
    acc = dsp_fir_i32_asm(&tx->hist[pos], tx->coeff,
                          GFSK_TX_FILTER_TAPS);
#else
    acc = 0;
    for (i = 0ul; i < GFSK_TX_FILTER_TAPS; i++) {
        acc += (int32_t)tx->hist[pos + i] * (int32_t)tx->coeff[i];
    }
#endif
    v = (acc + 16384) >> 15;
    *sample = (int16_t)clamp_i32_gfsk_tx(v);
    tx->sample_index++;
    return 1;
}
