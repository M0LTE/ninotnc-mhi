/*
 * Portable fixed-point QPSK transmit modulator for NinoTNC modes 9, 5 and 11.
 *
 * Matches pdn's QpskModulator waveform conventions: IL2P differential QPSK
 * map, RRC pulse shaping of I and Q separately with roll-off 0.35 (modes 9
 * and 11) or 0.25 (mode 5), span +/-16 symbols, and
 * s[n] = i[n]*sin(carrierPhase) + q[n]*cos(carrierPhase) with the carrier
 * phase advanced before mixing. The RRC tail is flushed rather than
 * truncated.
 */
#include "qpsk_tx.h"

#include "qpsk_tx_tables.inc"

/* Quarter turns per dibit (index = dibit value, bits left then right):
 * 00 -> +180, 01 -> +270, 10 -> +90, 11 -> 0 degrees. */
static const uint8_t dibit_turn[4] = { 2u, 3u, 1u, 0u };

/* Carrier phase increments: round(2^32 * fc / 57600).
 * Modes 9 and 11: 1500 Hz = 5/192 cycles per sample.
 * Mode 5: 1650 Hz = 11/384 cycles per sample. */
#define QPSK_INC_1500HZ 111848107ul
#define QPSK_INC_1650HZ 123032917ul

/* Symbol amplitudes chosen so the worst-case shaped envelope maps to 0.8 of
 * int16 full scale (26214 counts); see the table sum of |RRC| coefficients.
 * Mode 9/11: max sum |C| = 26478 Q14, bound = S * 26478 * 32767 / 2^28.
 * Mode 5: max sum |C| = 29852 Q14, bound = S * 29852 * 32767 / 2^28. */
#define QPSK_AMP_MODE9 ((int16_t)8096)
#define QPSK_AMP_MODE5 ((int16_t)7184)
#define QPSK_AMP_MODE11 ((int16_t)8096)

uint32_t qpsk_tx_samples_per_symbol(uint8_t mode)
{
    if (mode == QPSK_TX_MODE9) {
        return 192ul;
    }
    if (mode == QPSK_TX_MODE5) {
        return 32ul;
    }
    if (mode == QPSK_TX_MODE11) {
        return 48ul;
    }
    return 0ul;
}

uint32_t qpsk_tx_symbol_count(uint32_t nbits)
{
    if (nbits == 0ul || (nbits & 1ul) != 0ul) {
        return 0ul;
    }
    return nbits >> 1;
}

uint32_t qpsk_tx_total_samples(uint8_t mode, uint32_t nbits)
{
    uint32_t sps = qpsk_tx_samples_per_symbol(mode);
    uint32_t nsym;
    uint32_t base;

    if (sps == 0ul || nbits == 0ul || (nbits & 1ul) != 0ul) {
        return 0ul;
    }
    nsym = nbits >> 1;
    base = nsym + (QPSK_TX_RRC_SPAN - 1u);
    if (base > (0xFFFFFFFFul - 1ul) / sps) {
        return 0ul;
    }
    return base * sps + 1ul;
}

uint32_t qpsk_tx_preamble_bits(uint8_t mode, uint32_t txdelay_ms)
{
    uint64_t bits;
    uint32_t bit_rate;

    if (mode == QPSK_TX_MODE9) {
        bit_rate = 600ul;
    } else if (mode == QPSK_TX_MODE5) {
        bit_rate = 3600ul;
    } else if (mode == QPSK_TX_MODE11) {
        bit_rate = 2400ul;
    } else {
        return 0ul;
    }
    bits = ((uint64_t)txdelay_ms * (uint64_t)bit_rate) / 1000ull;
    if (bits < 32ull) {
        bits = 32ull;
    }
    if ((bits & 1ull) != 0ull) {
        bits++;
    }
    if (bits > 0xFFFFFFFEull) {
        bits = 0xFFFFFFFEull;
    }
    return (uint32_t)bits;
}

uint32_t qpsk_tx_airtime_us(uint8_t mode, uint32_t nbits)
{
    uint32_t samples = qpsk_tx_total_samples(mode, nbits);
    uint64_t us;

    if (samples == 0ul) {
        return 0ul;
    }
    us = ((uint64_t)samples * 1000000ull) / (uint64_t)QPSK_TX_SAMPLE_RATE;
    if (us > 0xFFFFFFFFull) {
        return 0xFFFFFFFFul;
    }
    return (uint32_t)us;
}

uint32_t qpsk_tx_remaining(const qpsk_tx_t *tx)
{
    if (tx == 0 || tx->sample_index >= tx->total_samples) {
        return 0ul;
    }
    return tx->total_samples - tx->sample_index;
}

int qpsk_tx_init(qpsk_tx_t *tx, uint8_t mode, const uint8_t *bits,
                 uint32_t nbits)
{
    uint32_t total;
    uint32_t nsym;
    uint32_t k;
    uint32_t limit;
    uint32_t i;
    uint16_t sps;
    int16_t amp;
    uint32_t inc;
    const int16_t *rrc;
    uint8_t quadrant = 0u;

    if (tx == 0 || bits == 0) {
        return QPSK_TX_ERR_ARG;
    }
    if (mode == QPSK_TX_MODE9) {
        sps = 192u;
        amp = QPSK_AMP_MODE9;
        inc = QPSK_INC_1500HZ;
        rrc = qpsk_rrc_mode9;
    } else if (mode == QPSK_TX_MODE5) {
        sps = 32u;
        amp = QPSK_AMP_MODE5;
        inc = QPSK_INC_1650HZ;
        rrc = qpsk_rrc_mode5;
    } else if (mode == QPSK_TX_MODE11) {
        sps = 48u;
        amp = QPSK_AMP_MODE11;
        inc = QPSK_INC_1500HZ;
        rrc = qpsk_rrc_mode11;
    } else {
        return QPSK_TX_ERR_MODE;
    }
    if (nbits == 0ul || (nbits & 1ul) != 0ul) {
        return QPSK_TX_ERR_BITS;
    }
    total = qpsk_tx_total_samples(mode, nbits);
    if (total == 0ul) {
        return QPSK_TX_ERR_RANGE;
    }

    nsym = nbits >> 1;
    tx->bits = bits;
    tx->rrc = rrc;
    tx->nbits = nbits;
    tx->nsymbols = nsym;
    tx->total_samples = total;
    tx->sample_index = 0ul;
    tx->next_symbol = QPSK_TX_RRC_SPAN + 1u;
    tx->carrier_phase = 0ul;
    tx->carrier_inc = inc;
    tx->samples_per_symbol = sps;
    tx->phase = 0u;
    tx->symbol_amp = amp;
    tx->mode = mode;
    tx->quadrant = 0u;
    tx->hist_base = 0u;
    for (i = 0ul; i < QPSK_TX_HIST_LEN; i++) {
        tx->hist_i[i] = 0;
        tx->hist_q[i] = 0;
    }

    /* Build the initial 33-symbol window k = -16 .. +16. Symbols before 0
     * are zero; symbols 0 .. min(nsymbols-1, 16) are encoded in order. */
    limit = nsym < (QPSK_TX_RRC_SPAN + 1u) ? nsym : (QPSK_TX_RRC_SPAN + 1u);
    for (k = 0ul; k < limit; k++) {
        uint8_t byte = bits[k >> 2];
        uint8_t dibit = (uint8_t)((byte >> (6u - 2u * (k & 3ul))) & 3u);
        uint32_t j = k + QPSK_TX_RRC_SPAN;
        int16_t iv = 0;
        int16_t qv = 0;

        quadrant = (uint8_t)((quadrant + dibit_turn[dibit]) & 3u);
        if (quadrant == 0u) {
            iv = amp;
        } else if (quadrant == 1u) {
            qv = amp;
        } else if (quadrant == 2u) {
            iv = (int16_t)(-amp);
        } else {
            qv = (int16_t)(-amp);
        }
        tx->hist_i[j] = iv;
        tx->hist_q[j] = qv;
    }
    tx->quadrant = quadrant;
    for (i = QPSK_TX_HIST_WINDOW; i < QPSK_TX_HIST_LEN; i++) {
        tx->hist_i[i] = tx->hist_i[i - QPSK_TX_HIST_WINDOW];
        tx->hist_q[i] = tx->hist_q[i - QPSK_TX_HIST_WINDOW];
    }
    return QPSK_TX_OK;
}

int qpsk_tx_next(qpsk_tx_t *tx, int16_t *sample)
{
    uint16_t p;
    uint16_t sps;
    uint32_t base;
    const int16_t *row;
    const int16_t *hi;
    const int16_t *hq;
    int32_t ai = 0;
    int32_t aq = 0;
    int32_t i16;
    int32_t q16;
    int32_t mix;
    int32_t val;
    uint32_t carrier;
    uint32_t idx;
    uint16_t j;

    if (tx == 0 || sample == 0) {
        return -1;
    }
    if (tx->sample_index >= tx->total_samples) {
        return 0;
    }
    sps = tx->samples_per_symbol;
    p = tx->phase;

    if (p == 0u && tx->sample_index != 0ul) {
        uint16_t base_next;
        uint16_t wi;
        uint16_t dup;
        uint32_t k;
        int16_t iv = 0;
        int16_t qv = 0;

        base_next = (uint16_t)(tx->hist_base + 1u);
        if (base_next == QPSK_TX_HIST_WINDOW) {
            base_next = 0u;
        }
        tx->hist_base = (uint8_t)base_next;

        k = tx->next_symbol++;
        if (k < tx->nsymbols) {
            uint8_t byte = tx->bits[k >> 2];
            uint8_t dibit = (uint8_t)((byte >> (6u - 2u * (k & 3ul))) & 3u);
            uint8_t qd = (uint8_t)((tx->quadrant + dibit_turn[dibit]) & 3u);

            tx->quadrant = qd;
            if (qd == 0u) {
                iv = tx->symbol_amp;
            } else if (qd == 1u) {
                qv = tx->symbol_amp;
            } else if (qd == 2u) {
                iv = (int16_t)(-tx->symbol_amp);
            } else {
                qv = (int16_t)(-tx->symbol_amp);
            }
        }
        wi = (uint16_t)(base_next + (QPSK_TX_HIST_WINDOW - 1u));
        if (wi >= QPSK_TX_HIST_WINDOW) {
            dup = (uint16_t)(wi - QPSK_TX_HIST_WINDOW);
        } else {
            dup = (uint16_t)(wi + QPSK_TX_HIST_WINDOW);
        }
        tx->hist_i[wi] = iv;
        tx->hist_i[dup] = iv;
        tx->hist_q[wi] = qv;
        tx->hist_q[dup] = qv;
    }

    base = tx->hist_base;
    if (p <= (uint16_t)(sps >> 1)) {
        row = tx->rrc + (uint32_t)p * QPSK_TX_HIST_WINDOW;
        hi = tx->hist_i + base;
        hq = tx->hist_q + base;
        for (j = 0u; j < QPSK_TX_HIST_WINDOW; j++) {
            int16_t c = row[j];
            ai += (int32_t)hi[j] * (int32_t)c;
            aq += (int32_t)hq[j] * (int32_t)c;
        }
    } else {
        uint16_t p2 = (uint16_t)(sps - p);
        row = tx->rrc + (uint32_t)p2 * QPSK_TX_HIST_WINDOW;
        hi = tx->hist_i + base + (QPSK_TX_HIST_WINDOW - 1u);
        hq = tx->hist_q + base + (QPSK_TX_HIST_WINDOW - 1u);
        for (j = 1u; j < QPSK_TX_HIST_WINDOW; j++) {
            int16_t c = row[j];
            ai += (int32_t)(*hi) * (int32_t)c;
            aq += (int32_t)(*hq) * (int32_t)c;
            hi--;
            hq--;
        }
    }

    i16 = (ai + (1L << 13)) >> 14;
    q16 = (aq + (1L << 13)) >> 14;

    carrier = tx->carrier_phase + tx->carrier_inc;
    tx->carrier_phase = carrier;
    idx = (carrier >> 22) & 1023ul;
    {
        int32_t sv = (int32_t)qpsk_sine_q15[idx];
        int32_t cv = (int32_t)qpsk_sine_q15[(idx + 256ul) & 1023ul];
        mix = i16 * sv + q16 * cv;
    }
    val = (mix + (1L << 13)) >> 14;
    if (val > 32767) {
        val = 32767;
    } else if (val < -32768) {
        val = -32768;
    }
    *sample = (int16_t)val;

    tx->sample_index++;
    p++;
    if (p == sps) {
        p = 0u;
    }
    tx->phase = p;
    return 1;
}

static void set_packed_bit(uint8_t *out, uint32_t pos, uint8_t bit)
{
    if (bit != 0u) {
        out[pos >> 3] |= (uint8_t)(1u << (7u - (pos & 7u)));
    }
}

uint32_t qpsk_tx_pack_frame_bits(uint8_t *out, uint32_t cap_bits,
                                 uint8_t mode, uint32_t txdelay_ms,
                                 const uint8_t *wire, uint16_t wire_len)
{
    uint32_t pre;
    uint64_t total64;
    uint32_t total;
    uint32_t nbytes;
    uint32_t i;
    uint32_t pos;

    if (out == 0 || cap_bits == 0ul) {
        return 0ul;
    }
    if (wire == 0 && wire_len != 0u) {
        return 0ul;
    }
    pre = qpsk_tx_preamble_bits(mode, txdelay_ms);
    if (pre == 0ul) {
        return 0ul;
    }
    total64 = (uint64_t)pre + 24ull + (uint64_t)wire_len * 8ull;
    if (total64 > (uint64_t)cap_bits || total64 > 0xFFFFFFFFull) {
        return 0ul;
    }
    total = (uint32_t)total64;
    nbytes = (total + 7ul) >> 3;
    for (i = 0ul; i < nbytes; i++) {
        out[i] = 0u;
    }
    pos = pre;
    for (i = 0ul; i < 24ul; i++) {
        uint8_t b = (uint8_t)((QPSK_TX_IL2P_SYNC >> (23u - i)) & 1ul);
        set_packed_bit(out, pos + i, b);
    }
    pos += 24ul;
    for (i = 0ul; i < (uint32_t)wire_len; i++) {
        uint8_t v = wire[i];
        uint32_t b;
        for (b = 0ul; b < 8ul; b++) {
            set_packed_bit(out, pos + i * 8ul + b,
                           (uint8_t)((v >> (7u - b)) & 1u));
        }
    }
    return total;
}
