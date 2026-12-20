/*
 * Portable fixed-point BPSK transmit modulator for NinoTNC modes 8 and 10.
 *
 * Matches pdn's BpskModulator waveform conventions: differential BPSK
 * (1 = phase hold, 0 = reversal), RRC pulse shaping on I alone with roll-off
 * 0.35 and span +/-6 symbols, and s[n] = i[n] * sin(carrierPhase) with the
 * carrier phase advanced before mixing.
 */
#include "bpsk_tx.h"

#include "bpsk_tx_tables.inc"

/* Carrier phase increment: round(2^32 * 1500 / 57600) = 5/192 cycles/sample. */
#define BPSK_INC_1500HZ 111848107ul

/* Fixed symbol amplitude: 8200 gives a worst-case shaped envelope near 0.8
 * of int16 full scale with the +/-6 symbol RRC rows in bpsk_tx_tables.inc. */
#define BPSK_AMP ((int16_t)8200)

uint32_t bpsk_tx_samples_per_symbol(uint8_t mode)
{
    if (mode == BPSK_TX_MODE8) {
        return 192ul;
    }
    if (mode == BPSK_TX_MODE10) {
        return 48ul;
    }
    return 0ul;
}

uint32_t bpsk_tx_total_samples(uint8_t mode, uint32_t nbits)
{
    uint32_t sps = bpsk_tx_samples_per_symbol(mode);

    if (sps == 0ul || nbits == 0ul) {
        return 0ul;
    }
    if (nbits > 0xFFFFFFFFul / sps) {
        return 0ul;
    }
    return nbits * sps;
}

uint32_t bpsk_tx_preamble_bits(uint8_t mode, uint32_t txdelay_ms)
{
    uint64_t bits;
    uint32_t bit_rate;

    if (mode == BPSK_TX_MODE8) {
        bit_rate = 300ul;
    } else if (mode == BPSK_TX_MODE10) {
        bit_rate = 1200ul;
    } else {
        return 0ul;
    }
    bits = ((uint64_t)txdelay_ms * (uint64_t)bit_rate) / 1000ull;
    if (bits < 24ull) {
        bits = 24ull;
    }
    if (bits > 0xFFFFFFFEull) {
        bits = 0xFFFFFFFEul;
    }
    return (uint32_t)bits;
}

uint32_t bpsk_tx_airtime_us(uint8_t mode, uint32_t nbits)
{
    uint32_t samples = bpsk_tx_total_samples(mode, nbits);
    uint64_t us;

    if (samples == 0ul) {
        return 0ul;
    }
    us = ((uint64_t)samples * 1000000ull) / (uint64_t)BPSK_TX_SAMPLE_RATE;
    if (us > 0xFFFFFFFFull) {
        return 0xFFFFFFFFul;
    }
    return (uint32_t)us;
}

uint32_t bpsk_tx_remaining(const bpsk_tx_t *tx)
{
    if (tx == 0 || tx->sample_index >= tx->total_samples) {
        return 0ul;
    }
    return tx->total_samples - tx->sample_index;
}

int bpsk_tx_init(bpsk_tx_t *tx, uint8_t mode, const uint8_t *bits,
                 uint32_t nbits)
{
    uint32_t total;
    uint32_t k;
    uint32_t limit;
    uint32_t i;
    uint16_t sps;
    const int16_t *rrc;
    uint8_t polarity = 1u;

    if (tx == 0 || bits == 0) {
        return BPSK_TX_ERR_ARG;
    }
    if (mode == BPSK_TX_MODE8) {
        sps = 192u;
        rrc = bpsk_rrc_mode8;
    } else if (mode == BPSK_TX_MODE10) {
        sps = 48u;
        rrc = bpsk_rrc_mode10;
    } else {
        return BPSK_TX_ERR_MODE;
    }
    if (nbits == 0ul) {
        return BPSK_TX_ERR_BITS;
    }
    total = bpsk_tx_total_samples(mode, nbits);
    if (total == 0ul) {
        return BPSK_TX_ERR_RANGE;
    }

    tx->bits = bits;
    tx->rrc = rrc;
    tx->nbits = nbits;
    tx->nsymbols = nbits;
    tx->total_samples = total;
    tx->sample_index = 0ul;
    tx->next_symbol = BPSK_TX_RRC_SPAN + 1u;
    tx->carrier_phase = 0ul;
    tx->carrier_inc = BPSK_INC_1500HZ;
    tx->samples_per_symbol = sps;
    tx->phase = 0u;
    tx->symbol_amp = BPSK_AMP;
    tx->mode = mode;
    tx->hist_base = 0u;
    for (i = 0ul; i < BPSK_TX_HIST_LEN; i++) {
        tx->hist[i] = 0;
    }

    /* Build the initial 13-symbol window k = -6 .. +6. Symbols before 0
     * are zero; symbols 0 .. min(nsymbols-1, 6) are encoded in order. */
    limit = nbits < (BPSK_TX_RRC_SPAN + 1u) ? nbits
                                            : (BPSK_TX_RRC_SPAN + 1u);
    for (k = 0ul; k < limit; k++) {
        uint8_t bit = (uint8_t)((bits[k >> 3] >> (7u - (k & 7ul))) & 1u);
        uint32_t j = k + BPSK_TX_RRC_SPAN;

        if (bit == 0u) {
            polarity ^= 1u;
        }
        tx->hist[j] = (polarity != 0u) ? tx->symbol_amp
                                       : (int16_t)(-tx->symbol_amp);
    }
    tx->polarity = polarity;
    for (i = BPSK_TX_HIST_WINDOW; i < BPSK_TX_HIST_LEN; i++) {
        tx->hist[i] = tx->hist[i - BPSK_TX_HIST_WINDOW];
    }
    return BPSK_TX_OK;
}

int bpsk_tx_next(bpsk_tx_t *tx, int16_t *sample)
{
    uint16_t p;
    uint16_t sps;
    uint32_t base;
    const int16_t *row;
    const int16_t *h;
    int32_t ai = 0;
    int32_t i16;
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
        int16_t v = 0;

        base_next = (uint16_t)(tx->hist_base + 1u);
        if (base_next == BPSK_TX_HIST_WINDOW) {
            base_next = 0u;
        }
        tx->hist_base = (uint8_t)base_next;

        k = tx->next_symbol++;
        if (k < tx->nsymbols) {
            uint8_t bit = (uint8_t)((tx->bits[k >> 3] >>
                                     (7u - (k & 7ul))) & 1u);

            if (bit == 0u) {
                tx->polarity ^= 1u;
            }
            v = (tx->polarity != 0u) ? tx->symbol_amp
                                     : (int16_t)(-tx->symbol_amp);
        }
        wi = (uint16_t)(base_next + (BPSK_TX_HIST_WINDOW - 1u));
        if (wi >= BPSK_TX_HIST_WINDOW) {
            dup = (uint16_t)(wi - BPSK_TX_HIST_WINDOW);
        } else {
            dup = (uint16_t)(wi + BPSK_TX_HIST_WINDOW);
        }
        tx->hist[wi] = v;
        tx->hist[dup] = v;
    }

    base = tx->hist_base;
    if (p <= (uint16_t)(sps >> 1)) {
        row = tx->rrc + (uint32_t)p * BPSK_TX_HIST_WINDOW;
        h = tx->hist + base;
        for (j = 0u; j < BPSK_TX_HIST_WINDOW; j++) {
            ai += (int32_t)h[j] * (int32_t)row[j];
        }
    } else {
        uint16_t p2 = (uint16_t)(sps - p);
        row = tx->rrc + (uint32_t)p2 * BPSK_TX_HIST_WINDOW;
        h = tx->hist + base + (BPSK_TX_HIST_WINDOW - 1u);
        for (j = 1u; j < BPSK_TX_HIST_WINDOW; j++) {
            int16_t c = row[j];
            ai += (int32_t)(*h) * (int32_t)c;
            h--;
        }
    }

    i16 = (ai + 8192l) >> 14;

    carrier = tx->carrier_phase + tx->carrier_inc;
    tx->carrier_phase = carrier;
    idx = (carrier >> 22) & 1023ul;
    mix = i16 * (int32_t)bpsk_sine_q15[idx];
    val = (mix + 8192l) >> 14;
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

uint32_t bpsk_tx_pack_frame_bits(uint8_t *out, uint32_t cap_bits,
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
    pre = bpsk_tx_preamble_bits(mode, txdelay_ms);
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
        uint8_t b = (uint8_t)((BPSK_TX_IL2P_SYNC >> (23u - i)) & 1ul);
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
