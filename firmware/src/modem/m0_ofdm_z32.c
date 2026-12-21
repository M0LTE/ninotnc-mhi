#include "modem/m0_ofdm.h"
#include "modem/ofdm.h"

#include <string.h>

#include "m0_training_prefilter.inc"
#if M0_OFDM_ENABLE_Z32
#include "m0_payload_base_tables_z32.inc"
#include "m0_format_table_z32.inc"
#else
#include "m0_payload_base_tables.inc"
#include "m0_format_table.inc"
#endif
#include "m0_header_gen.inc"
#include "m0_header_decode.inc"

#define M0_Q15_QPSK 23170
#define M0_Q15_BPSK 32767

/* Header LDPC is tiny (Z=9) and keeps the reference iteration limit. The
 * payload decoder is capped and issued one check row at a time from the
 * main loop, so a bad Z=32 block cannot block the 12 kHz ring for hundreds
 * of milliseconds. Eight iterations measured at the format-192 payload
 * threshold recovers almost all of the 30-iteration performance while the
 * header/training floor is more than 10 dB above that threshold. */
#define M0_LDPC_HEADER_ITERATIONS 30u
#ifndef M0_LDPC_PAYLOAD_ITERATIONS
#define M0_LDPC_PAYLOAD_ITERATIONS 8u
#endif

#if M0_OFDM_ENABLE_Z32
static uint8_t m0_lifting_for(uint16_t info_bits)
{
    if (info_bits <= 384u) {
        return 16u;
    }
    if (info_bits <= 768u) {
        return 32u;
    }
    if (info_bits <= 1152u) {
        return 48u;
    }
    return 64u;
}

static uint8_t m0_rows_limit(uint8_t z)
{
    return (z == 16u) ? M0_PAYLOAD_Z16_ROWS : M0_PAYLOAD_MAX_ROWS;
}


/* The extended single-block symbol caps still fit one M0LTE LDPC block
 * because M0LTE selects larger liftings (Z=48 and Z=64 here) before it
 * ever splits a payload into multiple blocks. */
static uint8_t m0_block_count(uint16_t info_bits)
{
    (void)info_bits;
    return 1u;
}

static uint16_t m0_block_info(uint16_t info_bits)
{
    return info_bits;
}

static uint16_t m0_block_coded(uint16_t info_bits, uint16_t coded_bits)
{
    (void)info_bits;
    return coded_bits;
}
#else
#define m0_lifting_for(info_bits) ((uint8_t)16u)
#define m0_rows_limit(z) M0_PAYLOAD_ROWS
#define m0_edge_shifts_for(z) m0_payload_edge_shift
#define m0_block_count(info_bits) ((uint8_t)1u)
#define m0_block_info(info_bits) (info_bits)
#define m0_block_coded(info_bits, coded_bits) (coded_bits)
#endif

static uint32_t m0_scrambler_next(uint32_t *state);

/* Shortened positions at lifting size z: like M0LTE.OfdmFm
 * LinkLdpcCodeBlock, spread the shortened bits first over the last bits of
 * each sent information column (columns 2..23), then over the two punctured
 * columns. */
static void m0_shortened_counts(uint16_t info_bits, uint8_t z,
                                uint8_t per[M0_PAYLOAD_KB])
{
    uint16_t k_bits = (uint16_t)(M0_PAYLOAD_KB * z);
    uint16_t n_short = (uint16_t)(k_bits - info_bits);
    uint16_t cap = (uint16_t)((M0_PAYLOAD_KB - 2u) * z);
    uint16_t main_short = (n_short < cap) ? n_short : cap;
    uint16_t q = main_short / 22u;
    uint16_t rem = main_short % 22u;
    uint8_t c;

    for (c = 0u; c < M0_PAYLOAD_KB; c++) {
        per[c] = 0u;
    }
    for (c = 0u; c < 22u; c++) {
        per[c + 2u] = (uint8_t)(q + ((uint16_t)c < rem ? 1u : 0u));
    }
    if (n_short > cap) {
        uint16_t extra = (uint16_t)(n_short - cap);
        uint16_t q2 = extra / 2u;
        uint16_t rem2 = extra % 2u;
        per[0] = (uint8_t)(q2 + (rem2 > 0u ? 1u : 0u));
        per[1] = (uint8_t)q2;
    }
}

static uint16_t m0_sent_info(uint16_t info_bits, uint8_t z,
                             const uint8_t per[M0_PAYLOAD_KB])
{
    uint16_t shortened = 0u;
    uint8_t c;
    (void)info_bits;
    for (c = 2u; c < M0_PAYLOAD_KB; c++) {
        shortened = (uint16_t)(shortened + per[c]);
    }
    return (uint16_t)((M0_PAYLOAD_KB - 2u) * z - shortened);
}

static uint16_t m0_candidate_at(uint16_t info_bits, uint8_t z, uint16_t k,
                                const uint8_t per[M0_PAYLOAD_KB])
{
    uint16_t sent = m0_sent_info(info_bits, z, per);
    uint8_t c;

    if (k >= sent) {
        return (uint16_t)((uint16_t)M0_PAYLOAD_KB * z + (k - sent));
    }
    for (c = 2u; c < M0_PAYLOAD_KB; c++) {
        uint16_t avail = (uint16_t)(z - per[c]);
        if (k < avail) {
            return (uint16_t)((uint16_t)c * z + k);
        }
        k = (uint16_t)(k - avail);
    }
    return 0u;
}

/* Check rows needed for the first coded_bits of the transmit order. The
 * bounded builds stay inside one block with no repetition wrap: Z=16 only
 * on 256GP, or Z=16/32/48/64 selected from info_bits on 512GP. */
static uint8_t m0_rows_for(uint16_t info_bits, uint16_t coded_bits)
{
    uint8_t per[M0_PAYLOAD_KB];
    uint16_t b_info = m0_block_info(info_bits);
    uint16_t b_coded = m0_block_coded(info_bits, coded_bits);
    uint8_t z = m0_lifting_for(b_info);
    uint8_t max_rows = m0_rows_limit(z);
    uint16_t k_bits = (uint16_t)(M0_PAYLOAD_KB * z);
    uint16_t sent;
    uint16_t last;
    uint16_t columns;
    uint16_t rows;

    m0_shortened_counts(b_info, z, per);
    sent = m0_sent_info(b_info, z, per);
    if (b_coded <= sent) {
        last = m0_candidate_at(b_info, z, (uint16_t)(b_coded - 1u), per);
    } else {
        last = (uint16_t)(k_bits + (uint16_t)(b_coded - 1u - sent));
    }
    columns = (uint16_t)((last + z) / z);
    rows = (columns > M0_PAYLOAD_KB) ?
           (uint16_t)(columns - M0_PAYLOAD_KB) : 0u;
    if (rows < 4u) {
        rows = 4u;
    }
    if (rows > max_rows) {
        rows = max_rows;
    }
    return (uint8_t)rows;
}

static int m0_format_entry(uint8_t format, uint8_t symbols,
                           uint16_t *info_bits, uint16_t *coded_bits,
                           uint8_t *rows, uint8_t *bits_per_carrier)
{
    int fi;
    uint8_t slot;
    uint16_t ib;
    uint8_t b;
    uint16_t cb;

    if (format < M0_OFDM_FORMAT_FIRST || format > M0_OFDM_FORMAT_LAST) {
        return -1;
    }
    fi = (int)(format - M0_OFDM_FORMAT_FIRST);
    if (symbols < M0_OFDM_MIN_PAYLOAD_SYMBOLS || (symbols & 3u) != 0u ||
        symbols > M0_PRD_U8(m0_format_symbol_max, fi)) {
        return -1;
    }
    slot = (uint8_t)(symbols / 4u - 1u);
    ib = M0_PRD_U16(m0_format_info_table,
                        M0_PRD_U16(m0_format_info_off, fi) + slot);
    b = M0_PRD_U8(m0_format_bits, fi);
    cb = (uint16_t)((uint16_t)OFDM_CARRIERS * (uint16_t)b * symbols);
    if (ib > M0_OFDM_MAX_INFO_BITS || cb > M0_OFDM_MAX_CODED_BITS) {
        return -1;
    }
    if (info_bits != NULL) {
        *info_bits = ib;
    }
    if (coded_bits != NULL) {
        *coded_bits = cb;
    }
    if (bits_per_carrier != NULL) {
        *bits_per_carrier = b;
    }
    if (rows != NULL) {
        *rows = m0_rows_for(ib, cb);
    }
    return 0;
}

uint8_t m0_format_supported(uint8_t format)
{
    return (uint8_t)((format >= M0_OFDM_FORMAT_FIRST &&
                      format <= M0_OFDM_FORMAT_LAST) ? 1u : 0u);
}

uint8_t m0_format_max_symbols(uint8_t format)
{
    if (!m0_format_supported(format)) {
        return 0u;
    }
    return M0_PRD_U8(m0_format_symbol_max, format - M0_OFDM_FORMAT_FIRST);
}

uint8_t m0_format_constellation_bits(uint8_t format)
{
    if (!m0_format_supported(format)) {
        return 0u;
    }
    return M0_PRD_U8(m0_format_bits, format - M0_OFDM_FORMAT_FIRST);
}

uint16_t m0_format_info_bits(uint8_t format, uint8_t symbols)
{
    uint16_t ib = 0u;
    if (m0_format_entry(format, symbols, &ib, NULL, NULL, NULL) != 0) {
        return 0u;
    }
    return ib;
}

uint16_t m0_format_rate_bps(uint8_t format)
{
    if (!m0_format_supported(format)) {
        return 0u;
    }
    return M0_PRD_U16(m0_format_rate_bps_table, format - M0_OFDM_FORMAT_FIRST);
}

uint16_t m0_format_capacity(uint8_t format)
{
    uint8_t max_symbols = m0_format_max_symbols(format);
    uint16_t info_bits;
    if (max_symbols == 0u) {
        return 0u;
    }
    info_bits = m0_format_info_bits(format, max_symbols);
    if (info_bits <= 32u) {
        return 0u;
    }
    return (uint16_t)((info_bits - 32u) / 8u);
}

uint16_t m0_link_datagram_room(uint8_t format, uint8_t located,
                               uint8_t with_for)
{
    uint16_t cap = m0_format_capacity(format);
    /* A located burst reserves the four-byte prelude (capability word
     * included when report-wanted is set). The optional Transmit item is
     * omitted rather than dropping a datagram that fits. */
    uint16_t overhead = located ? 15u :
                        (uint16_t)(11u + (with_for != 0u ? 6u : 0u));
    if (cap <= overhead) {
        return 0u;
    }
    return (uint16_t)(cap - overhead);
}

uint16_t m0_link_burst_room(uint8_t format, uint8_t located,
                            uint8_t with_for)
{
    uint16_t cap = m0_format_capacity(format);
    uint16_t overhead = located ? 13u :
                        (uint16_t)(9u + (with_for != 0u ? 6u : 0u));
    if (cap <= overhead) {
        return 0u;
    }
    return (uint16_t)(cap - overhead);
}

static uint8_t m0_bit_length(uint16_t v)
{
    uint8_t n = 0u;
    while (v != 0u) {
        n++;
        v >>= 1;
    }
    return n;
}

/* Builds the interleaved transmit-order-to-codeword index from the M0LTE
 * Fisher-Yates interleaver (x^31 + x^28 + 1, seed 2^30 | E) and the Link
 * LDPC block's transmit order in one bounded buffer. */
static void m0_build_perm(uint16_t *perm, uint16_t info_bits,
                          uint16_t coded_bits)
{
    uint16_t e = coded_bits;
    uint32_t state = (1ul << 30) | (uint32_t)e;
    uint16_t i;
    uint8_t blocks = m0_block_count(info_bits);
    uint16_t b_info = m0_block_info(info_bits);
    uint16_t b_coded = m0_block_coded(info_bits, coded_bits);
    uint8_t z = m0_lifting_for(b_info);
    uint8_t rows = m0_rows_for(info_bits, coded_bits);
    uint16_t cw_bits = (uint16_t)(M0_PAYLOAD_KB + rows) * z;
    uint8_t per[M0_PAYLOAD_KB];

    for (i = 0u; i < e; i++) {
        perm[i] = i;
    }
    for (i = (uint16_t)(e - 1u); i > 0u; i--) {
        uint8_t n = m0_bit_length(i);
        uint16_t j;
        uint8_t b;
        do {
            j = 0u;
            for (b = 0u; b < n; b++) {
                j = (uint16_t)((j << 1) |
                               (uint16_t)m0_scrambler_next(&state));
            }
        } while (j > i);
        {
            uint16_t t = perm[i];
            perm[i] = perm[j];
            perm[j] = t;
        }
    }
    /* Invert the permutation in place using bit 15 as a visited marker. */
    for (i = 0u; i < e; i++) {
        uint16_t start;
        uint16_t cur;
        uint16_t next;
        if ((perm[i] & 0x8000u) != 0u) {
            continue;
        }
        start = i;
        cur = start;
        next = perm[cur];
        while (next != start) {
            uint16_t nextnext = perm[next];
            perm[next] = (uint16_t)(0x8000u | cur);
            cur = next;
            next = nextnext;
        }
        perm[start] = (uint16_t)(0x8000u | cur);
    }
    m0_shortened_counts(b_info, z, per);
    for (i = 0u; i < e; i++) {
        uint16_t k = (uint16_t)(perm[i] & 0x7FFFu);
        uint16_t pos;
        if (blocks == 2u && k >= b_coded) {
            pos = (uint16_t)(cw_bits +
                             m0_candidate_at(b_info, z,
                                             (uint16_t)(k - b_coded), per));
        } else {
            pos = m0_candidate_at(b_info, z, k, per);
        }
        perm[i] = pos;
    }
}

/* CORDIC angle units: 2^32 is a full turn. 16 iterations give better
 * than 0.01 degree, used once per burst for carrier frequency offset. */
static const M0_OFDM_PROG_CONST int32_t m0_cordic_atan[16] = {
    536870912l, 316933406l, 167458907l, 85004756l,
    42667331l, 21354465l, 10679838l, 5340245l,
    2670163l, 1335087l, 667544l, 333772l,
    166886l, 83443l, 41722l, 20861l
};

static int32_t m0_cordic_atan2(int32_t y, int32_t x)
{
    /* Accumulate modulo one turn, including crossings of +/-pi. */
    uint32_t angle = 0u;
    uint8_t i;
    if (x == 0 && y == 0) {
        return 0;
    }
    if (x < 0) {
        x = -x;
        y = -y;
        angle = 0x80000000ul;
    }
    if (x == 0) {
        x = 1;
    }
    for (i = 0u; i < 16u; i++) {
        int32_t xn;
        int32_t yn;
        if (y > 0) {
            xn = x + (y >> i);
            yn = y - (x >> i);
            angle += M0_PRD_I32(m0_cordic_atan, i);
        } else {
            xn = x - (y >> i);
            yn = y + (x >> i);
            angle -= M0_PRD_I32(m0_cordic_atan, i);
        }
        x = xn;
        y = yn;
    }
    return (int32_t)angle;
}

static void m0_cordic_sincos(int32_t angle, int16_t *cos_q15, int16_t *sin_q15)
{
    int32_t x = 19898;
    int32_t y = 0;
    int32_t z = angle;
    uint8_t i;
    uint8_t neg = 0u;
    if (z > 0x40000000l || z < -0x40000000l) {
        /* Rotate by half a turn without overflowing signed arithmetic. */
        z = (int32_t)((uint32_t)z ^ 0x80000000ul);
        neg = 1u;
    }
    for (i = 0u; i < 16u; i++) {
        int32_t xn;
        int32_t yn;
        if (z > 0) {
            xn = x - (y >> i);
            yn = y + (x >> i);
            z -= M0_PRD_I32(m0_cordic_atan, i);
        } else {
            xn = x + (y >> i);
            yn = y - (x >> i);
            z += M0_PRD_I32(m0_cordic_atan, i);
        }
        x = xn;
        y = yn;
    }
    if (neg != 0u) {
        x = -x;
        y = -y;
    }
    if (x > 32767) x = 32767;
    if (x < -32767) x = -32767;
    if (y > 32767) y = 32767;
    if (y < -32767) y = -32767;
    *cos_q15 = (int16_t)x;
    *sin_q15 = (int16_t)y;
}


static uint32_t m0_crc_step(uint32_t reg, uint8_t bit)
{
    uint32_t top = (reg >> 31) & 1ul;
    reg <<= 1;
    if ((top ^ (uint32_t)(bit & 1u)) != 0ul) {
        reg ^= 0x04C11DB7ul;
    }
    return reg;
}

uint32_t m0_crc32_key(const uint8_t *data, uint16_t len)
{
    uint32_t reg = 0xFFFFFFFFul;
    uint16_t i;
    uint8_t b;

    if (len > 64u) {
        return 0ul;
    }
    for (i = 0u; i < len; i++) {
        uint8_t v = data[i];
        for (b = 0u; b < 8u; b++) {
            reg = m0_crc_step(reg, (uint8_t)((v >> (7u - b)) & 1u));
        }
    }
    return reg;
}

static void m0_bit_put(uint8_t *bits, uint16_t at, uint8_t v)
{
    bits[at] = (uint8_t)(v & 1u);
}

static void m0_put_field(uint8_t *bits, uint16_t *pos, uint32_t v, uint8_t width)
{
    uint8_t i;
    for (i = 0u; i < width; i++) {
        m0_bit_put(bits, (uint16_t)(*pos), (uint8_t)((v >> (width - 1u - i)) & 1u));
        (*pos)++;
    }
}

static uint32_t m0_scrambler_next(uint32_t *state)
{
    uint32_t next = ((*state >> 27) ^ (*state >> 30)) & 1ul;
    *state = ((*state << 1) | next) & 0x7FFFFFFFul;
    return next;
}

static uint32_t m0_scrambler_seed(uint8_t sender, uint8_t destination, uint8_t burst)
{
    return (1ul << 30) | ((uint32_t)sender << 24) |
           ((uint32_t)destination << 18) | ((uint32_t)burst << 14) | 0x2A5Bul;
}

static uint16_t m0_crc16_bits(const uint8_t *bits, uint16_t nbits)
{
    uint16_t reg = 0xFFFFu;
    uint16_t i;

    for (i = 0u; i < nbits; i++) {
        uint16_t top = (uint16_t)((reg >> 15) & 1u);
        reg = (uint16_t)(reg << 1);
        if ((top ^ (uint16_t)(bits[i] & 1u)) != 0u) {
            reg ^= 0x1021u;
        }
    }
    return reg;
}

static void m0_build_header(m0_tx_t *tx, uint8_t kind, uint8_t format,
                            uint8_t sender, uint8_t destination,
                            uint8_t burst, uint8_t payload_symbols)
{
    uint8_t bits[51];
    uint16_t pos = 0u;
    uint16_t crc;
    uint8_t i;
    uint8_t b;

    memset(bits, 0, sizeof(bits));
    m0_put_field(bits, &pos, 0u, 2u); /* version */
    m0_put_field(bits, &pos, kind, 3u);
    m0_put_field(bits, &pos, sender, 6u);
    m0_put_field(bits, &pos, destination, 6u);
    m0_put_field(bits, &pos, format, 8u);
    m0_put_field(bits, &pos, payload_symbols / 4u, 6u);
    m0_put_field(bits, &pos, burst, 4u);
    crc = m0_crc16_bits(bits, 35u);
    m0_put_field(bits, &pos, crc, 16u);

    memset(tx->header_coded, 0, sizeof(tx->header_coded));
    for (i = 0u; i < 51u; i++) {
        if (bits[i] != 0u) {
            for (b = 0u; b < M0_OFDM_HEADER_PACKED_BYTES; b++) {
                tx->header_coded[b] ^=
                    M0_PRD_U8_2(m0_header_gen, i, b, 42u);
            }
        }
    }
}

static void m0_store_shifted(uint8_t *dst, const uint8_t *src, uint8_t z, uint8_t s)
{
    uint8_t i;
    uint8_t head = (uint8_t)(z - s);
    for (i = 0u; i < head; i++) {
        dst[i + s] = src[i];
    }
    for (i = head; i < z; i++) {
        dst[i - head] = src[i];
    }
}

static void m0_xor_shifted(uint8_t *dst, const uint8_t *src, uint8_t z, uint8_t s)
{
    uint8_t i;
    uint8_t head = (uint8_t)(z - s);
    for (i = 0u; i < head; i++) {
        dst[i] ^= src[i + s];
    }
    for (i = head; i < z; i++) {
        dst[i] ^= src[i - head];
    }
}

static uint8_t m0_payload_shift_at(uint8_t z, uint16_t e)
{
    if (z == 16u) {
        return M0_PRD_U8(m0_payload_edge_shift_z16, e);
    }
    if (z == 32u) {
        return M0_PRD_U8(m0_payload_edge_shift_z32, e);
    }
    if (z == 48u) {
        return M0_PRD_U8(m0_payload_edge_shift_z48, e);
    }
    return M0_PRD_U8(m0_payload_edge_shift_z64, e);
}

static void m0_row_lam(const uint8_t *cw, uint16_t row, uint8_t z,
                       uint8_t out[M0_OFDM_PAYLOAD_MAX_Z])
{
    uint16_t e;
    uint16_t e1 = M0_PRD_U16(m0_payload_row_start, row + 1u);
    memset(out, 0, z);
    for (e = M0_PRD_U16(m0_payload_row_start, row); e < e1; e++) {
        uint8_t c = M0_PRD_U8(m0_payload_edge_col, e);
        if (c < M0_PAYLOAD_KB) {
            m0_xor_shifted(out, &cw[(uint16_t)c * z], z,
                           m0_payload_shift_at(z, e));
        }
    }
}

static void m0_ldpc_encode_payload(uint8_t *cw, uint8_t rows,
                                   uint8_t z)
{
    uint8_t v[M0_OFDM_PAYLOAD_MAX_Z];
    uint8_t tmp[M0_OFDM_PAYLOAD_MAX_Z];
    uint16_t i;
    uint16_t e;

    for (i = 0u; i < (uint16_t)rows; i++) {
        uint8_t kind = M0_PRD_U8(m0_payload_step_kind, i);
        uint8_t step_rows = M0_PRD_U8(m0_payload_step_rows, i);
        uint8_t step_row = M0_PRD_U8(m0_payload_step_row, i);
        uint8_t step_col = M0_PRD_U8(m0_payload_step_col, i);
        uint8_t step_shift = M0_PRD_U8(m0_payload_step_shift, i);
        memset(v, 0, sizeof(v));
        if (kind == 0u) { /* sum of core rows */
            uint8_t r;
            uint8_t j;
            for (r = 0u; r < step_rows; r++) {
                m0_row_lam(cw, r, z, tmp);
                for (j = 0u; j < z; j++) {
                    v[j] ^= tmp[j];
                }
            }
        } else {
            uint16_t se1 = M0_PRD_U16(m0_payload_row_start,
                                      (uint16_t)step_row + 1u);
            m0_row_lam(cw, step_row, z, v);
            for (e = M0_PRD_U16(m0_payload_row_start, step_row);
                 e < se1; e++) {
                uint8_t c = M0_PRD_U8(m0_payload_edge_col, e);
                if (c >= M0_PAYLOAD_KB && c != step_col) {
                    m0_xor_shifted(v, &cw[(uint16_t)c * z], z,
                                   m0_payload_shift_at(z, e));
                }
            }
        }
        m0_store_shifted(&cw[(uint16_t)step_col * z], v, z, step_shift);
    }
}

static uint16_t m0_prelude_overhead(const m0_prelude_t *prelude,
                                     uint8_t destination)
{
    if (destination == 0u) {
        return 0u;
    }
    return (uint16_t)((prelude != NULL && prelude->has_capability != 0u) ?
                      4u : 2u);
}

static uint16_t m0_payload_need(uint8_t destination, uint32_t to_key,
                                uint16_t len, const m0_prelude_t *prelude)
{
    if (destination == 0u) {
        return (uint16_t)((9u + ((to_key != 0ul) ? 6u : 0u)) + 2u + len);
    }
    return (uint16_t)(m0_prelude_overhead(prelude, destination) +
                      1u + 8u + 2u + len);
}

static int m0_build_payload(uint8_t destination, uint32_t from_key,
                            uint32_t to_key, uint8_t protocol,
                            const m0_prelude_t *prelude,
                            const uint8_t *datagram, uint16_t len,
                            uint8_t capacity,
                            uint8_t payload[M0_OFDM_PAYLOAD_BYTES],
                            uint8_t *tune_included)
{
    uint16_t p = 0u;
    uint16_t extra = 0u;
    uint8_t items;
    uint8_t include_transmit = 0u;
    uint8_t include_tune = 0u;
    uint16_t i;
    uint16_t need;

    if (tune_included != NULL) {
        *tune_included = 0u;
    }
    if (len == 0u || datagram == NULL) {
        return -1;
    }
    need = m0_payload_need(destination, to_key, len, prelude);
    if (need > (uint16_t)capacity) {
        return -1;
    }
#if M0_OFDM_ENABLE_Z32
    if (destination != 0u && prelude != NULL) {
        if (prelude->has_tune != 0u &&
            need + extra + 3u <= (uint16_t)capacity) {
            include_tune = 1u;
            extra = (uint16_t)(extra + 3u);
        }
        if (prelude->has_transmit != 0u &&
            need + extra + 8u <= (uint16_t)capacity) {
            include_transmit = 1u;
            extra = (uint16_t)(extra + 8u);
        }
    }
#endif
    if (tune_included != NULL) {
        *tune_included = include_tune;
    }
    items = (uint8_t)(8u + ((destination == 0u && to_key != 0ul) ? 6u : 0u) +
                      extra);
    if (destination == 0u) {
        payload[p++] = items;
        payload[p++] = 1u; /* From tag */
        payload[p++] = 6u;
    } else {
        uint8_t flags = 0x08u; /* HasExtension */
        uint8_t recommended = 0u;
        uint16_t capability = 0u;

        if (prelude != NULL) {
            if (prelude->report_wanted != 0u) {
                flags |= 0x80u;
            }
            if (prelude->has_recommended != 0u) {
                flags |= 0x20u;
                recommended = prelude->recommended_format;
            }
            if (prelude->has_capability != 0u) {
                flags |= 0x40u;
                capability = prelude->capability;
            }
            if (prelude->failed != 0u) {
                flags |= 0x10u;
            }
        }
        payload[p++] = flags;
        payload[p++] = recommended;
        if ((flags & 0x40u) != 0u) {
            payload[p++] = (uint8_t)(capability >> 8);
            payload[p++] = (uint8_t)capability;
        }
        payload[p++] = items;
        payload[p++] = 1u; /* From tag */
        payload[p++] = 6u;
    }
    payload[p++] = (uint8_t)(from_key >> 24);
    payload[p++] = (uint8_t)(from_key >> 16);
    payload[p++] = (uint8_t)(from_key >> 8);
    payload[p++] = (uint8_t)from_key;
    payload[p++] = protocol;
    payload[p++] = 1u; /* count */
    if (destination == 0u && to_key != 0ul) {
        payload[p++] = 2u; /* For tag */
        payload[p++] = 4u;
        payload[p++] = (uint8_t)(to_key >> 24);
        payload[p++] = (uint8_t)(to_key >> 16);
        payload[p++] = (uint8_t)(to_key >> 8);
        payload[p++] = (uint8_t)to_key;
    }
#if M0_OFDM_ENABLE_Z32
    if (include_transmit != 0u) {
        payload[p++] = 4u; /* Transmit tag */
        payload[p++] = 6u;
        for (i = 0u; i < 6u; i++) {
            payload[p++] = prelude->transmit_item[i];
        }
    }
    if (include_tune != 0u) {
        payload[p++] = 6u; /* Tune tag */
        payload[p++] = 1u;
        payload[p++] = prelude->tune_item;
    }
#endif
    payload[p++] = (uint8_t)(len >> 8);
    payload[p++] = (uint8_t)len;
    for (i = 0u; i < len; i++) {
        payload[p++] = datagram[i];
    }
    while (p < (uint16_t)capacity) {
        payload[p++] = 0u;
    }
    return 0;
}

static uint8_t m0_pick_symbols(uint8_t format, uint16_t need)
{
    uint8_t maxsym = m0_format_max_symbols(format);
    uint8_t sym;

    for (sym = M0_OFDM_MIN_PAYLOAD_SYMBOLS; sym <= maxsym;
         sym = (uint8_t)(sym + 4u)) {
        uint16_t ib;
        if (m0_format_entry(format, sym, &ib, NULL, NULL, NULL) != 0) {
            break;
        }
        if ((uint16_t)((ib - 32u) / 8u) >= need) {
            return sym;
        }
    }
    return 0u;
}

static int m0_encode_block(m0_tx_t *tx, uint8_t kind, uint8_t format,
                           uint8_t sender, uint8_t destination,
                           uint8_t burst_number, const uint8_t *payload,
                           uint8_t payload_symbols)
{
    uint32_t scrambler;
    uint32_t crc;
    uint16_t info_bits = 0u;
    uint16_t coded_bits = 0u;
    uint8_t rows = 0u;
    uint8_t bits_per_carrier = 0u;
    uint8_t per[M0_PAYLOAD_KB];
    uint8_t blocks;
    uint16_t b_info;
    uint16_t b_coded;
    uint16_t cw_bits;
    uint8_t z;
    uint16_t k_bits;
    uint16_t data_bits;
    uint16_t info_i;
    uint8_t capacity;
    uint16_t p;
    uint8_t b;

    if (m0_format_entry(format, payload_symbols, &info_bits, &coded_bits,
                        &rows, &bits_per_carrier) != 0) {
        return -1;
    }
    blocks = m0_block_count(info_bits);
    b_info = m0_block_info(info_bits);
    b_coded = m0_block_coded(info_bits, coded_bits);
    z = m0_lifting_for(b_info);
    cw_bits = (uint16_t)(M0_PAYLOAD_KB + rows) * z;
    if ((uint16_t)(blocks * cw_bits) > M0_OFDM_CW_BITS ||
        (uint16_t)(blocks * b_coded) > M0_OFDM_MAX_CODED_BITS) {
        return -1;
    }
    k_bits = (uint16_t)(M0_PAYLOAD_KB * z);
    capacity = (uint8_t)((info_bits - 32u) / 8u);
    tx->payload_symbols = payload_symbols;
    tx->format = format;
    tx->constellation_bits = bits_per_carrier;
    tx->kind = kind;
    tx->info_bits = info_bits;
    tx->coded_bits = coded_bits;
    tx->rows = rows;
    tx->pad = 0u;
#if M0_OFDM_ENABLE_Z32
    tx->drive_offset = 0u;
#endif

    memset(tx->cw, 0, sizeof(tx->cw));
    m0_shortened_counts(b_info, z, per);
    data_bits = (uint16_t)(info_bits - 32u);
    scrambler = m0_scrambler_seed(sender, destination, burst_number);
    crc = 0xFFFFFFFFul;
    info_i = 0u;
    for (b = 0u; b < blocks; b++) {
        uint8_t *cw = &tx->cw[(uint16_t)b * cw_bits];
        for (p = 0u; p < k_bits; p++) {
            uint8_t c = (uint8_t)(p / z);
            uint8_t off = (uint8_t)(p % z);
            if (off >= (uint8_t)(z - per[c])) {
                continue; /* shortened */
            }
            if (info_i < data_bits) {
                uint8_t byte_index = (uint8_t)(info_i >> 3);
                uint8_t bit = 0u;
                if (byte_index < capacity) {
                    bit = (uint8_t)((payload[byte_index] >>
                                     (7u - (info_i & 7u))) & 1u);
                }
                bit = (uint8_t)(bit ^
                                (uint8_t)m0_scrambler_next(&scrambler));
                cw[p] = bit;
                crc = m0_crc_step(crc, bit);
            } else {
                cw[p] = (uint8_t)((crc >>
                                   (31u - (info_i - data_bits))) & 1ul);
            }
            info_i++;
        }
        m0_ldpc_encode_payload(cw, rows, z);
    }
    m0_build_header(tx, kind, format, sender, destination, burst_number,
                    payload_symbols);
    m0_build_perm(tx->perm, info_bits, coded_bits);
    return 0;
}

int m0_tx_prepare_ex(m0_tx_t *tx, uint8_t format, uint8_t sender,
                     uint8_t destination, uint8_t burst_number,
                     uint32_t from_key, uint32_t to_key, uint8_t protocol,
                     const m0_prelude_t *prelude, const uint8_t *datagram,
                     uint16_t datagram_len, uint8_t payload_symbols)
{
    uint8_t payload[M0_OFDM_PAYLOAD_BYTES];
    uint16_t info_bits = 0u;
    uint16_t need;
    uint16_t need_with;
    uint8_t capacity;
    uint8_t tune_included = 0u;

    if (tx == NULL || sender > 63u || destination > 63u ||
        burst_number > 15u || datagram_len == 0u || datagram == NULL ||
        !m0_format_supported(format)) {
        return -1;
    }
    need = m0_payload_need(destination, to_key, datagram_len, prelude);
    need_with = need;
#if M0_OFDM_ENABLE_Z32
    if (destination != 0u && prelude != NULL) {
        if (prelude->has_tune != 0u) {
            need_with = (uint16_t)(need_with + 3u);
        }
        if (prelude->has_transmit != 0u) {
            need_with = (uint16_t)(need_with + 8u);
        }
    }
#endif
    if (payload_symbols == 0u) {
        if (need_with > need) {
            payload_symbols = m0_pick_symbols(format, need_with);
            if (payload_symbols == 0u) {
                payload_symbols = m0_pick_symbols(format, need);
            }
        } else {
            payload_symbols = m0_pick_symbols(format, need);
        }
        if (payload_symbols == 0u) {
            return -1;
        }
    }
    if (m0_format_entry(format, payload_symbols, &info_bits, NULL,
                        NULL, NULL) != 0) {
        return -1;
    }
    capacity = (uint8_t)((info_bits - 32u) / 8u);
    if (m0_build_payload(destination, from_key, to_key, protocol, prelude,
                         datagram, datagram_len, capacity, payload,
                         &tune_included) != 0) {
        return -1;
    }
    tx->tune_included = tune_included;
    return m0_encode_block(tx, 0u, format, sender, destination,
                           burst_number, payload, payload_symbols);
}

static int m0_tx_prepare_identification_impl(m0_tx_t *tx, uint8_t sender,
                                             uint8_t burst_number,
                                             const uint8_t *callsign,
                                             uint8_t callsign_len,
                                             uint16_t capability,
                                             uint8_t has_station_id,
                                             uint32_t station_id,
                                             uint8_t clash_valid,
                                             uint8_t clash_number,
                                             uint32_t clash_id,
                                             const uint8_t *transmit_item)
{
    uint8_t payload[M0_OFDM_PAYLOAD_BYTES];
    uint16_t need;
    uint16_t p = 0u;
    uint8_t symbols;
    uint8_t i;

    if (tx == NULL || sender > 63u || burst_number > 15u ||
        callsign == NULL || callsign_len < 1u || callsign_len > 16u ||
        (clash_valid != 0u && (clash_number < 1u || clash_number > 63u))) {
        return -1;
    }
    need = (uint16_t)(1u + callsign_len + 2u);
    if (has_station_id != 0u) {
        need = (uint16_t)(need + 6u);
    }
    if (transmit_item != NULL) {
        need = (uint16_t)(need + 8u);
    }
    if (clash_valid != 0u) {
        need = (uint16_t)(need + 7u);
    }
    if (need > M0_OFDM_PAYLOAD_BYTES) {
        return -1;
    }
    symbols = m0_pick_symbols(M0_OFDM_FORMAT, need);
    if (symbols == 0u) {
        return -1;
    }
    memset(payload, 0, sizeof(payload));
    payload[p++] = callsign_len;
    memcpy(&payload[p], callsign, callsign_len);
    p = (uint16_t)(p + callsign_len);
    payload[p++] = (uint8_t)(capability >> 8);
    payload[p++] = (uint8_t)capability;
    if (has_station_id != 0u) {
        payload[p++] = 1u;
        payload[p++] = 4u;
        payload[p++] = (uint8_t)(station_id >> 24);
        payload[p++] = (uint8_t)(station_id >> 16);
        payload[p++] = (uint8_t)(station_id >> 8);
        payload[p++] = (uint8_t)station_id;
    }
    if (transmit_item != NULL) {
        payload[p++] = 4u;
        payload[p++] = 6u;
        for (i = 0u; i < 6u; i++) {
            payload[p++] = transmit_item[i];
        }
    }
    (void)i;
    if (clash_valid != 0u) {
        payload[p++] = 2u;
        payload[p++] = 5u;
        payload[p++] = clash_number;
        payload[p++] = (uint8_t)(clash_id >> 24);
        payload[p++] = (uint8_t)(clash_id >> 16);
        payload[p++] = (uint8_t)(clash_id >> 8);
        payload[p++] = (uint8_t)clash_id;
    }
#if M0_OFDM_ENABLE_Z32
    tx->tune_included = 0u;
#endif
    return m0_encode_block(tx, 2u, M0_OFDM_FORMAT, sender, 0u,
                           burst_number, payload, symbols);
}

int m0_tx_prepare_identification(m0_tx_t *tx, uint8_t sender,
                                 uint8_t burst_number,
                                 const uint8_t *callsign,
                                 uint8_t callsign_len, uint16_t capability,
                                 uint8_t has_station_id,
                                 uint32_t station_id, uint8_t clash_valid,
                                 uint8_t clash_number, uint32_t clash_id)
{
    return m0_tx_prepare_identification_impl(tx, sender, burst_number,
                                             callsign, callsign_len,
                                             capability, has_station_id,
                                             station_id, clash_valid,
                                             clash_number, clash_id, NULL);
}
#if M0_OFDM_ENABLE_Z32
int m0_tx_prepare_identification_ex(m0_tx_t *tx, uint8_t sender,
                                    uint8_t burst_number,
                                    const uint8_t *callsign,
                                    uint8_t callsign_len,
                                    uint16_t capability,
                                    uint8_t has_station_id,
                                    uint32_t station_id,
                                    uint8_t clash_valid,
                                    uint8_t clash_number,
                                    uint32_t clash_id,
                                    const uint8_t *transmit_item)
{
    return m0_tx_prepare_identification_impl(tx, sender, burst_number,
                                             callsign, callsign_len,
                                             capability, has_station_id,
                                             station_id, clash_valid,
                                             clash_number, clash_id,
                                             transmit_item);
}
#endif

int m0_tx_prepare_announcement(m0_tx_t *tx, uint8_t format, uint8_t sender,
                               uint8_t destination, uint8_t burst_number,
                               uint32_t from_key,
                               const m0_prelude_t *prelude,
                               uint8_t payload_symbols)
{
    uint8_t payload[M0_OFDM_PAYLOAD_BYTES];
    uint8_t flags = 0x08u;
    uint8_t recommended = 0u;
    uint8_t include_transmit = 0u;
    uint8_t include_tune = 0u;
    uint16_t capability = 0u;
    uint16_t need;
    uint16_t need_with;
    uint16_t p = 0u;
    uint8_t i;

    if (tx == NULL || !m0_format_supported(format) || sender > 63u ||
        destination == 0u || destination > 63u || burst_number > 15u) {
        return -1;
    }
    if (prelude != NULL) {
        if (prelude->report_wanted != 0u) {
            flags |= 0x80u;
        }
        if (prelude->has_recommended != 0u) {
            flags |= 0x20u;
            recommended = prelude->recommended_format;
        }
        if (prelude->has_capability != 0u) {
            flags |= 0x40u;
            capability = prelude->capability;
        }
        if (prelude->failed != 0u) {
            flags |= 0x10u;
        }
    }
    need = (uint16_t)(2u + (((flags & 0x40u) != 0u) ? 2u : 0u) +
                      1u + 8u);
    need_with = need;
#if M0_OFDM_ENABLE_Z32
    if (prelude != NULL) {
        if (prelude->has_tune != 0u) {
            need_with = (uint16_t)(need_with + 3u);
        }
        if (prelude->has_transmit != 0u) {
            need_with = (uint16_t)(need_with + 8u);
        }
    }
#endif
    if (need_with > M0_OFDM_PAYLOAD_BYTES) {
        need_with = need;
    }
    if (payload_symbols == 0u) {
        if (need_with > need) {
            payload_symbols = m0_pick_symbols(format, need_with);
            if (payload_symbols != 0u) {
#if M0_OFDM_ENABLE_Z32
                include_tune = (prelude != NULL &&
                                prelude->has_tune != 0u) ? 1u : 0u;
                include_transmit = (prelude != NULL &&
                                    prelude->has_transmit != 0u) ? 1u : 0u;
#endif
            } else {
                payload_symbols = m0_pick_symbols(format, need);
            }
        } else {
            payload_symbols = m0_pick_symbols(format, need);
        }
        if (payload_symbols == 0u) {
            return -1;
        }
    } else if (need_with > need) {
        uint16_t info_bits = 0u;
        if (m0_format_entry(format, payload_symbols, &info_bits, NULL,
                            NULL, NULL) == 0) {
            uint16_t cap_bytes = (uint16_t)((info_bits - 32u) / 8u);
#if M0_OFDM_ENABLE_Z32
            if (prelude != NULL && prelude->has_tune != 0u &&
                need + 3u <= cap_bytes) {
                include_tune = 1u;
                if (prelude->has_transmit != 0u &&
                    need + 3u + 8u <= cap_bytes) {
                    include_transmit = 1u;
                }
            } else if (prelude != NULL && prelude->has_transmit != 0u &&
                       need + 8u <= cap_bytes) {
                include_transmit = 1u;
            }
#endif
        }
    }
    memset(payload, 0, sizeof(payload));
    payload[p++] = flags;
    payload[p++] = recommended;
    if ((flags & 0x40u) != 0u) {
        payload[p++] = (uint8_t)(capability >> 8);
        payload[p++] = (uint8_t)capability;
    }
    payload[p++] = (uint8_t)(8u + (include_transmit != 0u ? 8u : 0u) +
                              (include_tune != 0u ? 3u : 0u));
    payload[p++] = 1u; /* From */
    payload[p++] = 6u;
    payload[p++] = (uint8_t)(from_key >> 24);
    payload[p++] = (uint8_t)(from_key >> 16);
    payload[p++] = (uint8_t)(from_key >> 8);
    payload[p++] = (uint8_t)from_key;
    payload[p++] = 0u; /* protocol */
    payload[p++] = 0u; /* count 0: announcement */
#if M0_OFDM_ENABLE_Z32
    if (include_transmit != 0u) {
        payload[p++] = 4u; /* Transmit */
        payload[p++] = 6u;
        for (i = 0u; i < 6u; i++) {
            payload[p++] = prelude->transmit_item[i];
        }
    }
    if (include_tune != 0u) {
        payload[p++] = 6u; /* Tune */
        payload[p++] = 1u;
        payload[p++] = prelude->tune_item;
    }
    tx->tune_included = include_tune;
#endif
    (void)i;
    return m0_encode_block(tx, 0u, format, sender, destination,
                           burst_number, payload, payload_symbols);
}

int m0_tx_prepare_format(m0_tx_t *tx, uint8_t format, uint8_t sender,
                         uint8_t destination, uint8_t burst_number,
                         uint32_t from_key, uint32_t to_key, uint8_t protocol,
                         const uint8_t *datagram, uint16_t datagram_len)
{
    return m0_tx_prepare_ex(tx, format, sender, destination, burst_number,
                            from_key, to_key, protocol, NULL, datagram,
                            datagram_len, 0u);
}

int m0_tx_prepare_format_sized(m0_tx_t *tx, uint8_t format, uint8_t sender,
                               uint8_t destination, uint8_t burst_number,
                               uint32_t from_key, uint32_t to_key,
                               uint8_t protocol, const uint8_t *datagram,
                               uint16_t datagram_len,
                               uint8_t payload_symbols)
{
    return m0_tx_prepare_ex(tx, format, sender, destination, burst_number,
                            from_key, to_key, protocol, NULL, datagram,
                            datagram_len, payload_symbols);
}

int m0_tx_prepare_sized(m0_tx_t *tx, uint8_t sender, uint8_t destination,
                        uint8_t burst_number, uint32_t from_key,
                        uint32_t to_key, uint8_t protocol,
                        const uint8_t *datagram, uint16_t datagram_len,
                        uint8_t payload_symbols)
{
    return m0_tx_prepare_ex(tx, M0_OFDM_FORMAT, sender, destination,
                            burst_number, from_key, to_key, protocol, NULL,
                            datagram, datagram_len, payload_symbols);
}

int m0_tx_prepare(m0_tx_t *tx, uint8_t sender, uint8_t destination,
                  uint8_t burst_number, uint32_t from_key, uint32_t to_key,
                  uint8_t protocol, const uint8_t *datagram,
                  uint16_t datagram_len)
{
    return m0_tx_prepare_ex(tx, M0_OFDM_FORMAT, sender, destination,
                            burst_number, from_key, to_key, protocol, NULL,
                            datagram, datagram_len, 0u);
}

int m0_tx_prepare_report(m0_tx_t *tx, uint8_t sender, uint8_t destination,
                         uint8_t recommended_format, uint8_t failed,
                         uint8_t report_wanted, uint8_t not_held)
{
    uint8_t burst_number = 0u;

    if (tx == NULL || sender > 63u || destination > 63u) {
        return -1;
    }
    if (failed != 0u) {
        burst_number |= 8u;
    }
    if (report_wanted != 0u) {
        burst_number |= 4u;
    }
    if (not_held != 0u) {
        burst_number |= 2u;
    }
    tx->payload_symbols = 0u;
    tx->format = recommended_format;
    tx->constellation_bits = 0u;
    tx->kind = 1u;
    tx->info_bits = 0u;
    tx->coded_bits = 0u;
    tx->rows = 0u;
#if M0_OFDM_ENABLE_Z32
    tx->drive_offset = 0u;
    tx->tune_included = 0u;
#endif
    m0_build_header(tx, 1u, recommended_format, sender, destination,
                    burst_number, 0u);
    return 0;
}

#if M0_OFDM_ENABLE_Z32
/* Peak limit of the 512GP transmit path in codec sample units: the PWM
 * gain maps 1410 to the common 125-count peak deviation. */
#define M0_OFDM_DRIVE_PEAK 1410
/* One clip/filter pass fits the 96 MIPS-class main loop's 44 ms
 * symbol budget alongside the output ISR and host service. The reference
 * implementation uses four passes over a prebuilt audio buffer. */
#ifndef M0_OFDM_DRIVE_FILTER_PASSES
#define M0_OFDM_DRIVE_FILTER_PASSES 1u
#endif
/* Gain Q15 of the format's 6 dB drive for 1..3 dB offsets. */
static const M0_OFDM_PROG_CONST int32_t m0_drive_gain_q15[4] = {
    32768l, 36766l, 41246l, 46341l
};
/* Bounded final Q15 scale of the clip-filtered body, chosen so the
 * worst-case filtered peak over formats 192..198 stays within the limit.
 * M0LTE.OfdmFm scales the whole body to the peak limit; streaming the
 * burst symbol by symbol cannot know that peak first. */
static const M0_OFDM_PROG_CONST int16_t m0_drive_scale_q15[4] = {
    32768, 19800, 18700, 17800
};

static void m0_apply_drive_clip_filter(m0_tx_t *tx,
                                       int16_t out[M0_OFDM_SYMBOL_SAMPLES],
                                       uint8_t offset_db)
{
    uint16_t i;
    uint8_t iter;
    int32_t gain = M0_PRD_I32(m0_drive_gain_q15, offset_db);
    int32_t scale = M0_PRD_I16(m0_drive_scale_q15, offset_db);

    for (i = 0u; i < M0_OFDM_SYMBOL_SAMPLES; i++) {
        int32_t v = ((int32_t)out[i] * gain + 16384l) >> 15;
        if (v > 32767l) v = 32767l;
        else if (v < -32768l) v = -32768l;
        out[i] = (int16_t)v;
    }
    for (iter = 0u; iter < M0_OFDM_DRIVE_FILTER_PASSES; iter++) {
        for (i = 0u; i < OFDM_FFT_SIZE; i++) {
            int32_t v = out[OFDM_CP_SAMPLES + i];
            if (v > M0_OFDM_DRIVE_PEAK) v = M0_OFDM_DRIVE_PEAK;
            else if (v < -M0_OFDM_DRIVE_PEAK) v = -M0_OFDM_DRIVE_PEAK;
            tx->fft_re[i] = (int16_t)v;
            tx->fft_im[i] = 0;
        }
        ofdm_fft512_drive_filter(tx->fft_re, tx->fft_im, 0u);
        for (i = 0u; i < OFDM_FFT_SIZE; i++) {
            uint16_t folded = (i <= OFDM_FFT_SIZE / 2u) ?
                              i : (uint16_t)(OFDM_FFT_SIZE - i);
            if (folded < OFDM_FIRST_BIN ||
                folded >= (uint16_t)(OFDM_FIRST_BIN + OFDM_CARRIERS)) {
                tx->fft_re[i] = 0;
                tx->fft_im[i] = 0;
            }
        }
        ofdm_fft512_drive_filter(tx->fft_re, tx->fft_im, 1u);
        for (i = 0u; i < OFDM_FFT_SIZE; i++) {
            out[OFDM_CP_SAMPLES + i] = tx->fft_re[i];
        }
    }
    for (i = 0u; i < OFDM_CP_SAMPLES; i++) {
        out[i] = out[OFDM_FFT_SIZE + i];
    }
    for (i = 0u; i < M0_OFDM_SYMBOL_SAMPLES; i++) {
        int32_t v = ((int32_t)out[i] * scale + 16384l) >> 15;
        if (v > 32767l) v = 32767l;
        else if (v < -32768l) v = -32768l;
        out[i] = (int16_t)v;
    }
}

void m0_tx_set_drive_offset(m0_tx_t *tx, uint8_t offset_db)
{
    if (tx == NULL || tx->kind != 0u || offset_db > 3u) {
        if (tx != NULL) {
            tx->drive_offset = 0u;
        }
        return;
    }
    tx->drive_offset = offset_db;
}
#endif

void m0_tx_render_symbol(m0_tx_t *tx, uint16_t symbol_index,
                         int16_t out[M0_OFDM_SYMBOL_SAMPLES])
{
    int16_t grid_re[OFDM_CARRIERS];
    int16_t grid_im[OFDM_CARRIERS];
    uint16_t c;
    uint16_t s;

    if (symbol_index < M0_OFDM_LEAD_SYMBOLS) {
        memset(out, 0, M0_OFDM_SYMBOL_SAMPLES * sizeof(int16_t));
        return;
    }
    if (symbol_index < M0_OFDM_LEAD_SYMBOLS + M0_OFDM_TRAINING_SYMBOLS) {
        s = (uint16_t)(symbol_index - M0_OFDM_LEAD_SYMBOLS);
        for (c = 0u; c < OFDM_CARRIERS; c++) {
            uint8_t q = M0_PRD_U8_2(m0_training_quadrants, s, c, 56u);
            grid_re[c] = (int16_t)((q == 1u || q == 2u) ? -M0_Q15_QPSK : M0_Q15_QPSK);
            grid_im[c] = (int16_t)((q == 2u || q == 3u) ? -M0_Q15_QPSK : M0_Q15_QPSK);
        }
    } else if (symbol_index < M0_OFDM_LEAD_SYMBOLS + M0_OFDM_TRAINING_SYMBOLS + M0_OFDM_HEADER_SYMBOLS) {
        s = (uint16_t)(symbol_index - M0_OFDM_LEAD_SYMBOLS - M0_OFDM_TRAINING_SYMBOLS);
        for (c = 0u; c < OFDM_CARRIERS; c++) {
            uint16_t bpos = (uint16_t)(s * 112u + c * 2u);
            uint8_t p0 = (uint8_t)((tx->header_coded[bpos >> 3] >> (7u - (bpos & 7u))) & 1u);
            uint8_t p1 = (uint8_t)((tx->header_coded[(bpos + 1u) >> 3] >> (7u - ((bpos + 1u) & 7u))) & 1u);
            grid_re[c] = (int16_t)(p0 != 0u ? M0_Q15_QPSK : -M0_Q15_QPSK);
            grid_im[c] = (int16_t)(p1 != 0u ? M0_Q15_QPSK : -M0_Q15_QPSK);
        }
    } else {
        uint16_t base;
        uint8_t bits = tx->constellation_bits;
        s = (uint16_t)(symbol_index - M0_OFDM_LEAD_SYMBOLS - M0_OFDM_TRAINING_SYMBOLS - M0_OFDM_HEADER_SYMBOLS);
        if (bits == 0u || s >= tx->payload_symbols ||
            !m0_format_supported(tx->format)) {
            memset(out, 0, M0_OFDM_SYMBOL_SAMPLES * sizeof(int16_t));
            return;
        }
        base = (uint16_t)(s * OFDM_CARRIERS * (uint16_t)bits);
        for (c = 0u; c < OFDM_CARRIERS; c++) {
            if (bits == 1u) {
                uint8_t bit = tx->cw[tx->perm[base + c]];
                grid_re[c] = (int16_t)(bit != 0u ? M0_Q15_BPSK : -M0_Q15_BPSK);
                grid_im[c] = 0;
            } else {
                uint16_t pos = (uint16_t)(base + c * 2u);
                uint8_t p0 = tx->cw[tx->perm[pos]];
                uint8_t p1 = tx->cw[tx->perm[pos + 1u]];
                grid_re[c] = (int16_t)(p0 != 0u ? M0_Q15_QPSK : -M0_Q15_QPSK);
                grid_im[c] = (int16_t)(p1 != 0u ? M0_Q15_QPSK : -M0_Q15_QPSK);
            }
        }
    }
    ofdm_tx_complex_symbol(grid_re, grid_im, out, tx->fft_re, tx->fft_im);
#if M0_OFDM_ENABLE_Z32
    if (tx->kind == 0u && tx->drive_offset > 0u &&
        symbol_index >= M0_OFDM_LEAD_SYMBOLS) {
        m0_apply_drive_clip_filter(tx, out, tx->drive_offset);
    }
#endif
}

static int m0_encode_prepared(m0_tx_t *tx, int16_t *out_samples,
                              uint32_t capacity_samples,
                              uint32_t *out_samples_count)
{
    uint16_t sym;
    uint16_t total = (uint16_t)(M0_OFDM_LEAD_SYMBOLS +
                                M0_OFDM_TRAINING_SYMBOLS +
                                M0_OFDM_HEADER_SYMBOLS +
                                tx->payload_symbols);
    if (capacity_samples < (uint32_t)total * M0_OFDM_SYMBOL_SAMPLES) {
        return -1;
    }
    for (sym = 0u; sym < total; sym++) {
        m0_tx_render_symbol(tx, sym, &out_samples[sym * M0_OFDM_SYMBOL_SAMPLES]);
    }
    *out_samples_count = (uint32_t)total * M0_OFDM_SYMBOL_SAMPLES;
    return 0;
}

int m0_ofdm_encode_burst_sized(uint8_t sender, uint8_t destination,
                               uint8_t burst_number, uint32_t from_key,
                               uint32_t to_key, uint8_t protocol,
                               const uint8_t *datagram, uint16_t datagram_len,
                               uint8_t payload_symbols,
                               int16_t *out_samples, uint32_t capacity_samples,
                               uint32_t *out_samples_count)
{
    m0_tx_t tx;

    if (out_samples == NULL || out_samples_count == NULL) {
        return -1;
    }
    if (m0_tx_prepare_sized(&tx, sender, destination, burst_number, from_key,
                            to_key, protocol, datagram, datagram_len,
                            payload_symbols) != 0) {
        return -1;
    }
    return m0_encode_prepared(&tx, out_samples, capacity_samples,
                              out_samples_count);
}

int m0_ofdm_encode_burst(uint8_t sender, uint8_t destination,
                         uint8_t burst_number, uint32_t from_key,
                         uint32_t to_key, uint8_t protocol,
                         const uint8_t *datagram, uint16_t datagram_len,
                         int16_t *out_samples, uint32_t capacity_samples,
                         uint32_t *out_samples_count)
{
    m0_tx_t tx;

    if (out_samples == NULL || out_samples_count == NULL) {
        return -1;
    }
    if (m0_tx_prepare(&tx, sender, destination, burst_number, from_key,
                      to_key, protocol, datagram, datagram_len) != 0) {
        return -1;
    }
    return m0_encode_prepared(&tx, out_samples, capacity_samples,
                              out_samples_count);
}

int m0_ofdm_encode_burst_format(uint8_t format, uint8_t sender,
                                uint8_t destination, uint8_t burst_number,
                                uint32_t from_key, uint32_t to_key,
                                uint8_t protocol, const uint8_t *datagram,
                                uint16_t datagram_len, int16_t *out_samples,
                                uint32_t capacity_samples,
                                uint32_t *out_samples_count)
{
    return m0_ofdm_encode_burst_format_ex(format, sender, destination,
                                          burst_number, from_key, to_key,
                                          protocol, NULL, datagram,
                                          datagram_len, 0u, out_samples,
                                          capacity_samples,
                                          out_samples_count);
}

int m0_ofdm_encode_burst_format_ex(uint8_t format, uint8_t sender,
                                   uint8_t destination, uint8_t burst_number,
                                   uint32_t from_key, uint32_t to_key,
                                   uint8_t protocol,
                                   const m0_prelude_t *prelude,
                                   const uint8_t *datagram,
                                   uint16_t datagram_len,
                                   uint8_t payload_symbols,
                                   int16_t *out_samples,
                                   uint32_t capacity_samples,
                                   uint32_t *out_samples_count)
{
    m0_tx_t tx;

    if (out_samples == NULL || out_samples_count == NULL) {
        return -1;
    }
    if (m0_tx_prepare_ex(&tx, format, sender, destination, burst_number,
                         from_key, to_key, protocol, prelude, datagram,
                         datagram_len, payload_symbols) != 0) {
        return -1;
    }
    return m0_encode_prepared(&tx, out_samples, capacity_samples,
                              out_samples_count);
}

int m0_ofdm_encode_report(uint8_t sender, uint8_t destination,
                          uint8_t recommended_format, uint8_t failed,
                          uint8_t report_wanted, uint8_t not_held,
                          int16_t *out_samples, uint32_t capacity_samples,
                          uint32_t *out_samples_count)
{
    m0_tx_t tx;

    if (out_samples == NULL || out_samples_count == NULL) {
        return -1;
    }
    if (m0_tx_prepare_report(&tx, sender, destination, recommended_format,
                             failed, report_wanted, not_held) != 0) {
        return -1;
    }
    return m0_encode_prepared(&tx, out_samples, capacity_samples,
                              out_samples_count);
}

int m0_ofdm_encode_identification(uint8_t sender, uint8_t burst_number,
                                  const uint8_t *callsign,
                                  uint8_t callsign_len,
                                  uint16_t capability,
                                  uint8_t has_station_id,
                                  uint32_t station_id,
                                  uint8_t clash_valid,
                                  uint8_t clash_number, uint32_t clash_id,
                                  int16_t *out_samples,
                                  uint32_t capacity_samples,
                                  uint32_t *out_samples_count)
{
    m0_tx_t tx;

    if (out_samples == NULL || out_samples_count == NULL) {
        return -1;
    }
    if (m0_tx_prepare_identification(&tx, sender, burst_number, callsign,
                                     callsign_len, capability,
                                     has_station_id, station_id,
                                     clash_valid, clash_number,
                                     clash_id) != 0) {
        return -1;
    }
    return m0_encode_prepared(&tx, out_samples, capacity_samples,
                              out_samples_count);
}

#if M0_OFDM_ENABLE_Z32
int m0_ofdm_encode_identification_ex(uint8_t sender, uint8_t burst_number,
                                     const uint8_t *callsign,
                                     uint8_t callsign_len,
                                     uint16_t capability,
                                     uint8_t has_station_id,
                                     uint32_t station_id,
                                     uint8_t clash_valid,
                                     uint8_t clash_number,
                                     uint32_t clash_id,
                                     const uint8_t *transmit_item,
                                     int16_t *out_samples,
                                     uint32_t capacity_samples,
                                     uint32_t *out_samples_count)
{
    m0_tx_t tx;

    if (out_samples == NULL || out_samples_count == NULL) {
        return -1;
    }
    if (m0_tx_prepare_identification_ex(&tx, sender, burst_number,
                                        callsign, callsign_len, capability,
                                        has_station_id, station_id,
                                        clash_valid, clash_number, clash_id,
                                        transmit_item) != 0) {
        return -1;
    }
    return m0_encode_prepared(&tx, out_samples, capacity_samples,
                              out_samples_count);
}
#endif

int m0_ofdm_encode_announcement(uint8_t format, uint8_t sender,
                                uint8_t destination, uint8_t burst_number,
                                uint32_t from_key,
                                const m0_prelude_t *prelude,
                                int16_t *out_samples, uint32_t capacity_samples,
                                uint32_t *out_samples_count)
{
    m0_tx_t tx;

    if (out_samples == NULL || out_samples_count == NULL) {
        return -1;
    }
    if (m0_tx_prepare_announcement(&tx, format, sender, destination,
                                   burst_number, from_key, prelude,
                                   0u) != 0) {
        return -1;
    }
    return m0_encode_prepared(&tx, out_samples, capacity_samples,
                              out_samples_count);
}


/* ------------------------------------------------------------------ */
/* Fixed format 192 receiver                                           */
/* ------------------------------------------------------------------ */

enum {
    M0_RX_SEARCH = 0,
    M0_RX_COLLECT = 1,
    M0_RX_DECODE = 2
};

#define M0_RX_CP_THRESHOLD 8192
/* Fallback acquisition needs a strong cyclic-prefix candidate; the
 * search also requires a short above-threshold run to reject noise. */
#define M0_RX_CP_FALLBACK_MIN 12000
#define M0_RX_CP_MIN_RUN 4u
#define M0_RX_CFO_CHUNKS 12u
#define M0_RX_CFO_MAX_BIN 5
#define M0_RX_CFO_MAX_BIN 5

typedef struct {
    uint8_t rows;
    uint8_t cols;
    uint8_t z;
    uint8_t kb;
    uint16_t cw_bits;
    uint16_t edges;
    uint8_t header;
    uint16_t known_start;
    uint16_t known_end;
    const uint8_t *short_per;
} m0_ldpc_desc_t;

static inline __attribute__((always_inline)) uint16_t
m0_desc_row_start(const m0_ldpc_desc_t *d, uint16_t row)
{
    if (d->header != 0u) {
        return M0_PRD_U16(m0_header_row_start, row);
    }
    return M0_PRD_U16(m0_payload_row_start, row);
}

static inline __attribute__((always_inline)) uint8_t
m0_desc_edge_col(const m0_ldpc_desc_t *d, uint16_t e)
{
    if (d->header != 0u) {
        return M0_PRD_U8(m0_header_edge_col, e);
    }
    return M0_PRD_U8(m0_payload_edge_col, e);
}

static inline __attribute__((always_inline)) uint8_t
m0_desc_edge_shift(const m0_ldpc_desc_t *d, uint16_t e)
{
    if (d->header != 0u) {
        return M0_PRD_U8(m0_header_edge_shift, e);
    }
    return m0_payload_shift_at(d->z, e);
}

static int8_t m0_clamp_i8(int32_t v)
{
    if (v > 127) {
        return 127;
    }
    if (v < -127) {
        return -127;
    }
    return (int8_t)v;
}

/* Payload check messages are int8 for Z<=32. Larger liftings pack each
 * message as a signed four-bit nibble scaled by 16 so the same 16192-byte
 * check-message buffer covers Z=48 and Z=64. */
static uint32_t m0_chk_bytes(const m0_ldpc_desc_t *d)
{
    uint32_t n = (uint32_t)d->edges * d->z;
    return (d->z > 32u) ? ((n + 1u) >> 1) : n;
}

static int8_t m0_chk_get(const int8_t *chk, uint16_t e, uint8_t z, uint8_t i)
{
    uint32_t idx = (uint32_t)e * z + i;
    uint8_t b;
    uint8_t v;
    if (z <= 32u) {
        return chk[idx];
    }
    b = (uint8_t)chk[idx >> 1];
    v = (uint8_t)((idx & 1u) ? (b >> 4) : (b & 0x0Fu));
    if (v >= 8u) {
        v = (uint8_t)(v - 16u);
    }
    return (int8_t)((int8_t)v * 16);
}

static void m0_chk_set(int8_t *chk, uint16_t e, uint8_t z, uint8_t i,
                       int8_t ms)
{
    uint32_t idx = (uint32_t)e * z + i;
    if (z <= 32u) {
        chk[idx] = ms;
    } else {
        int32_t q = (int32_t)ms / 16;
        uint8_t nib;
        uint32_t bi;
        if (q > 7) {
            q = 7;
        } else if (q < -7) {
            q = -7;
        }
        nib = (uint8_t)(q & 0x0F);
        bi = idx >> 1;
        if (idx & 1u) {
            chk[bi] = (int8_t)(((uint8_t)chk[bi] & 0x0Fu) |
                               (uint8_t)(nib << 4));
        } else {
            chk[bi] = (int8_t)(((uint8_t)chk[bi] & 0xF0u) | nib);
        }
    }
}

static uint16_t m0_ring_index(uint16_t i)
{
    while (i >= M0_OFDM_RX_RING_SAMPLES) {
        i = (uint16_t)(i - M0_OFDM_RX_RING_SAMPLES);
    }
    return i;
}

static uint8_t m0_training_sign_re(uint8_t q)
{
    return (uint8_t)((q == 1u || q == 2u) ? 0u : 1u);
}

static uint8_t m0_training_sign_im(uint8_t q)
{
    return (uint8_t)((q == 2u || q == 3u) ? 0u : 1u);
}

static void m0_rx_reset(m0_rx_t *rx)
{
    rx->state = M0_RX_SEARCH;
    rx->ring_pos = 0u;
    rx->filled = 0u;
    rx->collect_base = 0u;
    rx->collect_wait = 0u;
    rx->timing_shift = 0;
    rx->cp_sa_re = 0;
    rx->cp_sa_im = 0;
    rx->cp_sb_re = 0;
    rx->cp_sb_im = 0;
    rx->cp_s2a = 0;
    rx->cp_s2b = 0;
    rx->cp_cre = 0;
    rx->cp_cim = 0;
    rx->best_score = 0;
    rx->cp_score = 0;
    rx->snr_q8 = 0u;
    rx->from_key = 0ul;
    rx->for_key = 0ul;
    rx->has_for = 0u;
    rx->is_announcement = 0u;
    rx->symbol_index = 0u;
    rx->cfo_active = 0u;
    rx->cfo_step_re = 32767;
    rx->cfo_step_im = 0;
    rx->cfo_nco_re = 32767;
    rx->cfo_nco_im = 0;
#if M0_OFDM_ENABLE_Z32
    rx->decode_iter = 0u;
    rx->decode_row = 0u;
    rx->has_transmit_item = 0u;
    rx->transmit_item_len = 0u;
    rx->has_tune_item = 0u;
    rx->tune_item = 0u;
#endif
}

static void m0_cfo_advance(m0_rx_t *rx, int16_t samples)
{
    int32_t nr;
    int32_t ni;

    while (samples > 0) {
        nr = ((int32_t)rx->cfo_nco_re * (int32_t)rx->cfo_step_re -
              (int32_t)rx->cfo_nco_im * (int32_t)rx->cfo_step_im +
              16384l) >> 15;
        ni = ((int32_t)rx->cfo_nco_re * (int32_t)rx->cfo_step_im +
              (int32_t)rx->cfo_nco_im * (int32_t)rx->cfo_step_re +
              16384l) >> 15;
        if (nr > 32767) nr = 32767;
        if (nr < -32767) nr = -32767;
        if (ni > 32767) ni = 32767;
        if (ni < -32767) ni = -32767;
        rx->cfo_nco_re = (int16_t)nr;
        rx->cfo_nco_im = (int16_t)ni;
        samples--;
    }
}

static void m0_cfo_reset_phase(m0_rx_t *rx)
{
    rx->cfo_nco_re = 32767;
    rx->cfo_nco_im = 0;
}

static void m0_rx_fft_circular(m0_rx_t *rx, uint16_t base)
{
    uint16_t i;
    if (rx->cfo_active != 0u) {
        for (i = 0u; i < OFDM_FFT_SIZE; i++) {
            uint16_t p = m0_ring_index((uint16_t)(base + OFDM_CP_SAMPLES + i));
            int32_t y = (int32_t)rx->ring[p];
            int32_t re = (y * (int32_t)rx->cfo_nco_re + 16384l) >> 15;
            int32_t im = (y * (int32_t)rx->cfo_nco_im + 16384l) >> 15;
            int32_t nr;
            int32_t ni;
            if (re > 32767) re = 32767;
            if (re < -32768) re = -32768;
            if (im > 32767) im = 32767;
            if (im < -32768) im = -32768;
            rx->u.demod.fft_re[i] = (int16_t)re;
            rx->u.demod.fft_im[i] = (int16_t)im;
            nr = ((int32_t)rx->cfo_nco_re * (int32_t)rx->cfo_step_re -
                  (int32_t)rx->cfo_nco_im * (int32_t)rx->cfo_step_im +
                  16384l) >> 15;
            ni = ((int32_t)rx->cfo_nco_re * (int32_t)rx->cfo_step_im +
                  (int32_t)rx->cfo_nco_im * (int32_t)rx->cfo_step_re +
                  16384l) >> 15;
            if (nr > 32767) nr = 32767;
            if (nr < -32767) nr = -32767;
            if (ni > 32767) ni = 32767;
            if (ni < -32767) ni = -32767;
            rx->cfo_nco_re = (int16_t)nr;
            rx->cfo_nco_im = (int16_t)ni;
        }
    } else {
        for (i = 0u; i < OFDM_FFT_SIZE; i++) {
            uint16_t p = m0_ring_index((uint16_t)(base + OFDM_CP_SAMPLES + i));
            rx->u.demod.fft_re[i] = rx->ring[p];
            rx->u.demod.fft_im[i] = 0;
        }
    }
    ofdm_fft512(rx->u.demod.fft_re, rx->u.demod.fft_im, 0);
}

/* Estimate the carrier offset from the cyclic-prefix pair at the
 * candidate symbol start. The complex pair correlation angle is the
 * offset phase across 512 samples (modulo one 23.4375 Hz bin); the
 * returned Q31 step is the per-sample NCO phase angle that removes it. */
static int32_t m0_cp_cfo_step_angle(const m0_rx_t *rx, uint16_t base)
{
    int32_t cre = 0;
    int32_t cim = 0;
    uint16_t i;
    int32_t theta;

    for (i = 0u; i < 16u; i++) {
        uint16_t p1 = m0_ring_index((uint16_t)(base + i));
        uint16_t p2 = m0_ring_index((uint16_t)(base + OFDM_FFT_SIZE + i));
        int32_t ar = (int32_t)rx->ring[p1] >> 5;
        int32_t ai = (int32_t)rx->l.search.q[p1] >> 5;
        int32_t br = (int32_t)rx->ring[p2] >> 5;
        int32_t bi = (int32_t)rx->l.search.q[p2] >> 5;
        cre += ar * br + ai * bi;
        cim += ar * bi - ai * br;
    }
    if (cre == 0 && cim == 0) {
        return 0;
    }
    theta = m0_cordic_atan2(cim, cre);
    return -(theta / 512);
}

#define M0_RX_CP_MIN_ENERGY 4

/* Cyclic-prefix search uses sliding sums over the two 16-sample windows
 * (x[n-528..n-513] and x[n-16..n-1]) instead of recomputing sixteen
 * products per sample. A real-only correlation is multiplied by
 * cos(2*pi*f*512/fs) under a carrier offset f and vanishes near
 * +/-5.86 Hz, so each sample also carries a quarter-wave half-difference
 * q[m] = (x[m-1] - x[m+1]) / 2 and the search correlates the complex
 * pairs. With both windows sliding together only the leaving and entering
 * complex products need updating. Samples are shifted down five bits,
 * leaving room for all complex sums in 32-bit ints on the dsPIC; the
 * correlation/energy ratio is unchanged and a minimum-energy gate keeps
 * idle noise from filling the main loop with matched-filter attempts. */
static void m0_cp_sums_init(m0_rx_t *rx)
{
    uint16_t base = m0_ring_index((uint16_t)(rx->ring_pos + 1u));
    int32_t sa_re = 0;
    int32_t sa_im = 0;
    int32_t sb_re = 0;
    int32_t sb_im = 0;
    int32_t s2a = 0;
    int32_t s2b = 0;
    int32_t cre = 0;
    int32_t cim = 0;
    uint16_t i;

    for (i = 0u; i < OFDM_CP_SAMPLES; i++) {
        uint16_t p1 = m0_ring_index((uint16_t)(base + i));
        uint16_t p2 = m0_ring_index((uint16_t)(base + OFDM_FFT_SIZE + i));
        int32_t ar = (int32_t)rx->ring[p1] >> 5;
        int32_t ai = (int32_t)rx->l.search.q[p1] >> 5;
        int32_t br = (int32_t)rx->ring[p2] >> 5;
        int32_t bi = (int32_t)rx->l.search.q[p2] >> 5;
        sa_re += ar;
        sa_im += ai;
        sb_re += br;
        sb_im += bi;
        s2a += ar * ar + ai * ai;
        s2b += br * br + bi * bi;
        cre += ar * br + ai * bi;
        cim += ar * bi - ai * br;
    }
    rx->cp_sa_re = sa_re;
    rx->cp_sa_im = sa_im;
    rx->cp_sb_re = sb_re;
    rx->cp_sb_im = sb_im;
    rx->cp_s2a = s2a;
    rx->cp_s2b = s2b;
    rx->cp_cre = cre;
    rx->cp_cim = cim;
}

static void m0_cp_sums_update(m0_rx_t *rx)
{
    uint16_t i_ao = rx->ring_pos;
    uint16_t i_an = m0_ring_index((uint16_t)(rx->ring_pos + 16u));
    uint16_t i_bo = m0_ring_index((uint16_t)(rx->ring_pos + 512u));
    uint16_t i_bn = m0_ring_index((uint16_t)(rx->ring_pos + 528u));
    int32_t aor = (int32_t)rx->ring[i_ao] >> 5;
    int32_t aoi = (int32_t)rx->l.search.q[i_ao] >> 5;
    int32_t anr = (int32_t)rx->ring[i_an] >> 5;
    int32_t ani = (int32_t)rx->l.search.q[i_an] >> 5;
    int32_t bor = (int32_t)rx->ring[i_bo] >> 5;
    int32_t boi = (int32_t)rx->l.search.q[i_bo] >> 5;
    int32_t bnr = (int32_t)rx->ring[i_bn] >> 5;
    int32_t bni = (int32_t)rx->l.search.q[i_bn] >> 5;

    rx->cp_sa_re += anr - aor;
    rx->cp_sa_im += ani - aoi;
    rx->cp_sb_re += bnr - bor;
    rx->cp_sb_im += bni - boi;
    rx->cp_s2a += (anr * anr + ani * ani) - (aor * aor + aoi * aoi);
    rx->cp_s2b += (bnr * bnr + bni * bni) - (bor * bor + boi * boi);
    rx->cp_cre += (anr * bnr + ani * bni) - (aor * bor + aoi * boi);
    rx->cp_cim += (anr * bni - ani * bnr) - (aor * boi - aoi * bor);
}

static int32_t m0_cp_score_from_sums(const m0_rx_t *rx)
{
    int32_t sa_re = rx->cp_sa_re;
    int32_t sa_im = rx->cp_sa_im;
    int32_t sb_re = rx->cp_sb_re;
    int32_t sb_im = rx->cp_sb_im;
    int32_t ea = 16 * rx->cp_s2a - (sa_re * sa_re + sa_im * sa_im);
    int32_t eb = 16 * rx->cp_s2b - (sb_re * sb_re + sb_im * sb_im);
    int32_t mr;
    int32_t mi;
    int32_t hi;
    int32_t lo;
    uint32_t c;
    uint32_t d;

    if (ea <= 0 || eb <= 0) {
        return 0;
    }
    mr = 16 * rx->cp_cre - (sa_re * sb_re + sa_im * sb_im);
    mi = 16 * rx->cp_cim - (sa_re * sb_im - sa_im * sb_re);
    if (mr < 0) {
        mr = -mr;
    }
    if (mi < 0) {
        mi = -mi;
    }
    hi = (mr > mi) ? mr : mi;
    lo = (mr > mi) ? mi : mr;
    c = (uint32_t)(hi + ((lo * 3) >> 3));
    d = (uint32_t)((ea + eb) / 2 + 1);
    if (d < M0_RX_CP_MIN_ENERGY) {
        return 0;
    }
    while (c > 32767ul || d > 32767ul) {
        c >>= 1;
        d >>= 1;
    }
    if (d == 0ul) {
        d = 1ul;
    }
    if (c * 32767ul < (uint32_t)M0_RX_CP_THRESHOLD * d) {
        return 0;
    }
    return (int32_t)((c * 32767ul) / d);
}

static void m0_accumulate_training(m0_rx_t *rx, uint8_t row)
{
    uint16_t k;
    for (k = 0u; k < OFDM_CARRIERS; k++) {
        uint16_t bin = (uint16_t)(OFDM_FIRST_BIN + k);
        rx->u.demod.train_re[row][k] = rx->u.demod.fft_re[bin];
        rx->u.demod.train_im[row][k] = rx->u.demod.fft_im[bin];
    }
}

static int m0_training_detect_shift(const m0_rx_t *rx, int16_t shift)
{
    int64_t c_re = 0;
    int64_t c_im = 0;
    int64_t energy = 0;
    uint16_t k;

    for (k = 0u; k < OFDM_CARRIERS; k++) {
        uint16_t bin = (uint16_t)((int32_t)OFDM_FIRST_BIN +
                                  (int32_t)shift + (int32_t)k);
        int32_t yr = rx->u.demod.fft_re[bin];
        int32_t yi = rx->u.demod.fft_im[bin];
        int32_t xr = m0_training_sign_re(M0_PRD_U8_2(m0_training_quadrants, 0u, k, 56u)) ? 1 : -1;
        int32_t xi = m0_training_sign_im(M0_PRD_U8_2(m0_training_quadrants, 0u, k, 56u)) ? 1 : -1;
        c_re += (int64_t)yr * xr + (int64_t)yi * xi;
        c_im += (int64_t)yi * xr - (int64_t)yr * xi;
        energy += (int64_t)yr * yr + (int64_t)yi * yi;
    }
    if (energy == 0) {
        return 0;
    }
    if (2 * (c_re * c_re + c_im * c_im) < 56 * energy) {
        return 0;
    }
    return 1;
}

static int m0_training_detect(m0_rx_t *rx)
{
    return m0_training_detect_shift(rx, 0);
}

/* After fractional time-domain derotation the residual offset is an
 * integer number of 23.4375 Hz FFT bins. Find the bin shift whose
 * training correlation is strongest and passes the detection threshold. */
static int m0_training_find_bin(const m0_rx_t *rx, int16_t *shift_out)
{
    int16_t shift;
    int16_t best = 0;
    int found = 0;
    int64_t best_num = 0;

    for (shift = (int16_t)(-M0_RX_CFO_MAX_BIN);
         shift <= (int16_t)M0_RX_CFO_MAX_BIN;
         shift = (int16_t)(shift + 1)) {
        int64_t c_re = 0;
        int64_t c_im = 0;
        int64_t energy = 0;
        int64_t num;
        uint16_t k;

        for (k = 0u; k < OFDM_CARRIERS; k++) {
            uint16_t bin = (uint16_t)((int32_t)OFDM_FIRST_BIN +
                                      (int32_t)shift + (int32_t)k);
            int32_t yr = rx->u.demod.fft_re[bin];
            int32_t yi = rx->u.demod.fft_im[bin];
            int32_t xr = m0_training_sign_re(M0_PRD_U8_2(m0_training_quadrants, 0u, k, 56u)) ? 1 : -1;
            int32_t xi = m0_training_sign_im(M0_PRD_U8_2(m0_training_quadrants, 0u, k, 56u)) ? 1 : -1;
            c_re += (int64_t)yr * xr + (int64_t)yi * xi;
            c_im += (int64_t)yi * xr - (int64_t)yr * xi;
            energy += (int64_t)yr * yr + (int64_t)yi * yi;
        }
        if (energy == 0) {
            continue;
        }
        num = c_re * c_re + c_im * c_im;
        if (2 * num < 56 * energy) {
            continue;
        }
        if (!found || num > best_num) {
            found = 1;
            best = shift;
            best_num = num;
        }
    }
    if (!found) {
        return 0;
    }
    *shift_out = best;
    return 1;
}

static uint16_t m0_snr_q8_ratio(int32_t mean_pow, int32_t res_pow)
{
    uint32_t num;
    uint32_t den;
    uint32_t q;

    if (mean_pow <= 0 || res_pow < 0) {
        return 0u;
    }
    if (res_pow == 0) {
        return 65535u;
    }
    num = (uint32_t)mean_pow;
    den = (uint32_t)res_pow;
    while (num > 65535ul || den > 65535ul) {
        num >>= 1;
        den >>= 1;
    }
    if (den == 0ul) {
        return 65535u;
    }
    q = (num << 8) / den;
    if (q > 65535ul) {
        q = 65535ul;
    }
    return (uint16_t)q;
}

static void m0_finalize_channel(m0_rx_t *rx)
{
    uint16_t k;
    int32_t total = 0;
    uint8_t bits = 0;
    int32_t tmp;
    int32_t c_re[6];
    int32_t c_im[6];
    int64_t p_re = 0;
    int64_t p_im = 0;
    int64_t mag;
    int8_t s;
    int16_t step_re;
    int16_t step_im;
    int16_t rot_re = 32767;
    int16_t rot_im = 0;
    int16_t row_rot_re[6];
    int16_t row_rot_im[6];
    int32_t max_h = 0;
    int32_t mean_pow = 0;
    int32_t res_pow = 0;
    uint8_t qshift = 0u;

    for (s = 0; s < 6; s++) {
        int32_t sr = 0;
        int32_t si = 0;
        uint8_t row = (uint8_t)s;
        for (k = 0u; k < OFDM_CARRIERS; k++) {
            int32_t yr = rx->u.demod.train_re[row][k];
            int32_t yi = rx->u.demod.train_im[row][k];
            int32_t xr = m0_training_sign_re(M0_PRD_U8_2(m0_training_quadrants, row, k, 56u)) ? 1 : -1;
            int32_t xi = m0_training_sign_im(M0_PRD_U8_2(m0_training_quadrants, row, k, 56u)) ? 1 : -1;
            sr += yr * xr + yi * xi;
            si += yi * xr - yr * xi;
        }
        c_re[row] = sr;
        c_im[row] = si;
    }
    for (s = 0; s < 5; s++) {
        int32_t nr = c_re[s + 1];
        int32_t ni = c_im[s + 1];
        int32_t pr = c_re[s];
        int32_t pi = c_im[s];
        p_re += (int64_t)nr * pr + (int64_t)ni * pi;
        p_im += (int64_t)ni * pr - (int64_t)nr * pi;
    }
    mag = (p_re < 0 ? -p_re : p_re) + (p_im < 0 ? -p_im : p_im);
    while (mag > 400000000ll) {
        p_re >>= 1;
        p_im >>= 1;
        mag >>= 1;
    }
    if (mag > 0) {
        int32_t theta = m0_cordic_atan2((int32_t)p_im, (int32_t)p_re);
        int16_t cq;
        int16_t sq;
        m0_cordic_sincos(theta, &cq, &sq);
        step_re = cq;
        step_im = (int16_t)(-sq);
    } else {
        step_re = 32767;
        step_im = 0;
    }
    rx->step_re = step_re;
    rx->step_im = step_im;

    memset(&rx->l.train, 0, sizeof(rx->l.train));
    for (s = 0; s < 6; s++) {
        uint8_t row = (uint8_t)s;
        for (k = 0u; k < OFDM_CARRIERS; k++) {
            int32_t yr = rx->u.demod.train_re[row][k];
            int32_t yi = rx->u.demod.train_im[row][k];
            int32_t xr = m0_training_sign_re(M0_PRD_U8_2(m0_training_quadrants, row, k, 56u)) ? 1 : -1;
            int32_t xi = m0_training_sign_im(M0_PRD_U8_2(m0_training_quadrants, row, k, 56u)) ? 1 : -1;
            int32_t vr = yr * xr + yi * xi;
            int32_t vi = yi * xr - yr * xi;
            int32_t rr = (vr * rot_re - vi * rot_im + 16384l) >> 15;
            int32_t ri = (vr * rot_im + vi * rot_re + 16384l) >> 15;
            rx->l.train.sum_re[k] += rr;
            rx->l.train.sum_im[k] += ri;
        }
        {
            int32_t nr = ((int32_t)rot_re * step_re -
                          (int32_t)rot_im * step_im + 16384l) >> 15;
            int32_t ni = ((int32_t)rot_re * step_im +
                          (int32_t)rot_im * step_re + 16384l) >> 15;
            if (nr > 32767) nr = 32767;
            if (nr < -32767) nr = -32767;
            if (ni > 32767) ni = 32767;
            if (ni < -32767) ni = -32767;
            rot_re = (int16_t)nr;
            rot_im = (int16_t)ni;
        }
    }
    rx->rot_re = rot_re;
    rx->rot_im = rot_im;

    for (k = 0u; k < OFDM_CARRIERS; k++) {
        int32_t hr = rx->l.train.sum_re[k] / 6;
        int32_t hi = rx->l.train.sum_im[k] / 6;
        if (hr > 32767) hr = 32767;
        if (hr < -32768) hr = -32768;
        if (hi > 32767) hi = 32767;
        if (hi < -32768) hi = -32768;
        rx->u.demod.h_re[k] = (int16_t)hr;
        rx->u.demod.h_im[k] = (int16_t)hi;
        {
            int32_t ah = (hr < 0) ? -hr : hr;
            int32_t ai = (hi < 0) ? -hi : hi;
            if (ah > max_h) {
                max_h = ah;
            }
            if (ai > max_h) {
                max_h = ai;
            }
        }
        total += (int32_t)((int64_t)hr * hr + (int64_t)hi * hi) / 56;
    }
    while ((max_h >> qshift) > 1024) {
        qshift++;
    }
    mean_pow = 0;
    res_pow = 0;
    rot_re = 32767;
    rot_im = 0;
    for (s = 0; s < 6; s++) {
        int32_t nr;
        int32_t ni;
        row_rot_re[s] = rot_re;
        row_rot_im[s] = rot_im;
        nr = ((int32_t)rot_re * step_re -
              (int32_t)rot_im * step_im + 16384l) >> 15;
        ni = ((int32_t)rot_re * step_im +
              (int32_t)rot_im * step_re + 16384l) >> 15;
        if (nr > 32767) nr = 32767;
        if (nr < -32767) nr = -32767;
        if (ni > 32767) ni = 32767;
        if (ni < -32767) ni = -32767;
        rot_re = (int16_t)nr;
        rot_im = (int16_t)ni;
    }
    for (k = 0u; k < OFDM_CARRIERS; k++) {
        int32_t mr = (int32_t)rx->u.demod.h_re[k];
        int32_t mi = (int32_t)rx->u.demod.h_im[k];
        int32_t sr = mr >> qshift;
        int32_t si = mi >> qshift;
        int32_t sp = 6 * (sr * sr + si * si);
        int32_t rp = 0;

        for (s = 0; s < 6; s++) {
            uint8_t row = (uint8_t)s;
            int32_t yr = rx->u.demod.train_re[row][k];
            int32_t yi = rx->u.demod.train_im[row][k];
            int32_t xr = m0_training_sign_re(M0_PRD_U8_2(m0_training_quadrants, row, k, 56u)) ? 1 : -1;
            int32_t xi = m0_training_sign_im(M0_PRD_U8_2(m0_training_quadrants, row, k, 56u)) ? 1 : -1;
            int32_t vr = yr * xr + yi * xi;
            int32_t vi = yi * xr - yr * xi;
            int32_t rr = (vr * row_rot_re[row] -
                          vi * row_rot_im[row] + 16384l) >> 15;
            int32_t ri = (vr * row_rot_im[row] +
                          vi * row_rot_re[row] + 16384l) >> 15;
            int32_t dr = (rr - mr) >> qshift;
            int32_t di = (ri - mi) >> qshift;
            if (dr > 1024) dr = 1024;
            else if (dr < -1024) dr = -1024;
            if (di > 1024) di = 1024;
            else if (di < -1024) di = -1024;
            rp += dr * dr + di * di;
        }
        mean_pow += sp;
        res_pow += rp;
#if M0_OFDM_ENABLE_Z32
        rx->carrier_snr_q8[k] = m0_snr_q8_ratio(sp, rp);
#endif
    }
    rx->snr_q8 = m0_snr_q8_ratio(mean_pow, res_pow);
    tmp = total;
    while (tmp > 0) {
        bits++;
        tmp >>= 1;
    }
    if (bits > 5u) {
        bits = (uint8_t)(bits - 5u);
        if (bits > 24u) bits = 24u;
    } else {
        bits = 0u;
    }
    rx->llr_shift = bits;
    memset(rx->l.llr, 0, M0_OFDM_CW_BITS);
    for (k = 51u; k < 90u; k++) {
        rx->l.llr[k] = 127;
    }
}

static void m0_advance_rot(m0_rx_t *rx)
{
    int32_t nr = ((int32_t)rx->rot_re * rx->step_re -
                  (int32_t)rx->rot_im * rx->step_im + 16384l) >> 15;
    int32_t ni = ((int32_t)rx->rot_re * rx->step_im +
                  (int32_t)rx->rot_im * rx->step_re + 16384l) >> 15;
    if (nr > 32767) nr = 32767;
    if (nr < -32767) nr = -32767;
    if (ni > 32767) ni = 32767;
    if (ni < -32767) ni = -32767;
    rx->rot_re = (int16_t)nr;
    rx->rot_im = (int16_t)ni;
}

static void m0_demap_header_symbol(m0_rx_t *rx, uint8_t sym)
{
    uint16_t c;
    for (c = 0u; c < OFDM_CARRIERS; c++) {
        uint16_t bin = (uint16_t)(OFDM_FIRST_BIN + c);
        int32_t yr = rx->u.demod.fft_re[bin];
        int32_t yi = rx->u.demod.fft_im[bin];
        int32_t hr = rx->u.demod.h_re[c];
        int32_t hi = rx->u.demod.h_im[c];
        int32_t yrr = (yr * rx->rot_re - yi * rx->rot_im + 16384l) >> 15;
        int32_t yri = (yr * rx->rot_im + yi * rx->rot_re + 16384l) >> 15;
        int32_t dr = yrr * hr + yri * hi;
        int32_t di = yri * hr - yrr * hi;
        int32_t v;
        uint16_t j = (uint16_t)(sym * 112u + c * 2u);
        uint16_t pos;
        int32_t nv;

        v = -(dr >> rx->llr_shift);
        pos = M0_PRD_U16(m0_header_rx_order, j);
        nv = (int32_t)rx->l.llr[pos] + m0_clamp_i8(v);
        rx->l.llr[pos] = m0_clamp_i8(nv);

        v = -(di >> rx->llr_shift);
        pos = M0_PRD_U16(m0_header_rx_order, j + 1u);
        nv = (int32_t)rx->l.llr[pos] + m0_clamp_i8(v);
        rx->l.llr[pos] = m0_clamp_i8(nv);
    }
    m0_advance_rot(rx);
}

static void m0_demap_payload_symbol(m0_rx_t *rx, uint8_t sym)
{
    uint16_t c;
    uint8_t bits = m0_format_constellation_bits(rx->format);
    uint16_t base;
    uint8_t est_shift;
    uint8_t out_shift;
    int64_t num = 0;
    int64_t sum_theta = 0;
    int16_t cos_q = 32767;
    int16_t sin_q = 0;
    int16_t step_cos = 32767;
    int16_t step_sin = 0;
    int32_t alpha_fb = 0;

    if (bits == 0u || rx->payload_symbols == 0u) {
        return;
    }
    base = (uint16_t)((uint16_t)sym * OFDM_CARRIERS * (uint16_t)bits);
    est_shift = (rx->llr_shift > 1u) ? (uint8_t)(rx->llr_shift - 1u) : 0u;
    out_shift = (uint8_t)(rx->llr_shift - est_shift);

    /* First pass: equalise each carrier and fit the residual phase error
     * across the band (constant term plus linear timing slope) from hard
     * decisions. A sample-clock offset rotates each carrier in proportion
     * to its frequency; the existing rot step tracks the centre of the
     * band, while this affine correction takes out the residual per symbol
     * and the slope chooses the next FFT window position. */
    for (c = 0u; c < OFDM_CARRIERS; c++) {
        uint16_t bin = (uint16_t)(OFDM_FIRST_BIN + c);
        int32_t yr = rx->u.demod.fft_re[bin];
        int32_t yi = rx->u.demod.fft_im[bin];
        int32_t hr = rx->u.demod.h_re[c];
        int32_t hi = rx->u.demod.h_im[c];
        int32_t yrr = (yr * rx->rot_re - yi * rx->rot_im + 16384l) >> 15;
        int32_t yri = (yr * rx->rot_im + yi * rx->rot_re + 16384l) >> 15;
        int32_t dr = yrr * hr + yri * hi;
        int32_t di = yri * hr - yrr * hi;
        int32_t zr = dr >> est_shift;
        int32_t zi = di >> est_shift;
        int32_t sr;
        int32_t si = 0;
        int32_t re;
        int32_t er;
        int32_t j = (int32_t)(2u * c) - 55;

        if (zr > 512) zr = 512;
        else if (zr < -512) zr = -512;
        if (zi > 512) zi = 512;
        else if (zi < -512) zi = -512;
        rx->u.demod.train_re[0][c] = (int16_t)zr;
        rx->u.demod.train_im[0][c] = (int16_t)zi;
        sr = (zr >= 0) ? 1 : -1;
        if (bits == 2u) {
            si = (zi >= 0) ? 1 : -1;
        }
        re = zr * sr + zi * si;
        er = zi * sr - zr * si;
        {
            int32_t atan_q = m0_cordic_atan2(er, re);
            int32_t a = atan_q >> 16;
            int32_t theta_q15 = (a * 201) >> 6;
            num += (int64_t)(theta_q15 * j);
            sum_theta += (int64_t)theta_q15;
        }
    }
    rx->timing_shift = 0;
    if (sum_theta != 0 || num != 0) {
        int32_t slope_q15 = (int32_t)(num / 58520l);
        int32_t alpha_q15 = (int32_t)(sum_theta / 56l);
        int32_t angle_start;
        int32_t angle_step;
        int32_t shift;

        alpha_fb = alpha_q15;
        shift = (-slope_q15 + (slope_q15 < 0 ? 100 : -100)) / 201;
        if (shift < -3) shift = -3;
        else if (shift > 3) shift = 3;
        rx->timing_shift = (int16_t)shift;
        if (slope_q15 > 8192) slope_q15 = 8192;
        else if (slope_q15 < -8192) slope_q15 = -8192;
        angle_start = (int32_t)(((int64_t)55 * slope_q15 - alpha_q15) * 20860ll);
        angle_step = (int32_t)(-(int64_t)slope_q15 * 41722ll);
        m0_cordic_sincos(angle_start, &cos_q, &sin_q);
        m0_cordic_sincos(angle_step, &step_cos, &step_sin);
    }

    /* Second pass: apply the affine phase correction, form LLRs and
     * advance the carrier-phase step rotation. */
    for (c = 0u; c < OFDM_CARRIERS; c++) {
        int32_t zr = (int32_t)rx->u.demod.train_re[0][c];
        int32_t zi = (int32_t)rx->u.demod.train_im[0][c];
        int32_t rr = (zr * (int32_t)cos_q - zi * (int32_t)sin_q + 16384l) >> 15;
        int32_t ri = (zr * (int32_t)sin_q + zi * (int32_t)cos_q + 16384l) >> 15;
        int32_t v = -(rr >> out_shift);

        if (bits == 1u) {
            uint16_t pos = rx->u.demod.perm[base + c];
            int32_t nv = (int32_t)rx->l.llr[pos] + m0_clamp_i8(v);
            rx->l.llr[pos] = m0_clamp_i8(nv);
        } else {
            int32_t v1 = -(ri >> out_shift);
            uint16_t pos = (uint16_t)(base + c * 2u);
            uint16_t p0 = rx->u.demod.perm[pos];
            uint16_t p1 = rx->u.demod.perm[pos + 1u];
            int32_t nv0 = (int32_t)rx->l.llr[p0] + m0_clamp_i8(v);
            int32_t nv1 = (int32_t)rx->l.llr[p1] + m0_clamp_i8(v1);
            rx->l.llr[p0] = m0_clamp_i8(nv0);
            rx->l.llr[p1] = m0_clamp_i8(nv1);
        }
        {
            int32_t nc = ((int32_t)cos_q * (int32_t)step_cos -
                          (int32_t)sin_q * (int32_t)step_sin + 16384l) >> 15;
            int32_t ns = ((int32_t)sin_q * (int32_t)step_cos +
                          (int32_t)cos_q * (int32_t)step_sin + 16384l) >> 15;
            if (nc > 32767) nc = 32767;
            if (nc < -32767) nc = -32767;
            if (ns > 32767) ns = 32767;
            if (ns < -32767) ns = -32767;
            cos_q = (int16_t)nc;
            sin_q = (int16_t)ns;
        }
    }
    m0_advance_rot(rx);
    if (rx->timing_shift != 0) {
        int16_t cs;
        int16_t sn;
        int32_t nr;
        int32_t ni;
        /* A window move of u samples rotates every carrier by
         * 2*pi*36.5*u/512 at the centre of the band. Apply the opposite
         * rotation to rot so the shift does not leave a standing phase
         * error; the per-symbol affine fit handles only the residual. */
        m0_cordic_sincos((int32_t)(-(int64_t)rx->timing_shift * 306184192ll),
                         &cs, &sn);
        nr = ((int32_t)rx->rot_re * (int32_t)cs -
              (int32_t)rx->rot_im * (int32_t)sn + 16384l) >> 15;
        ni = ((int32_t)rx->rot_re * (int32_t)sn +
              (int32_t)rx->rot_im * (int32_t)cs + 16384l) >> 15;
        if (nr > 32767) nr = 32767;
        if (nr < -32767) nr = -32767;
        if (ni > 32767) ni = 32767;
        if (ni < -32767) ni = -32767;
        rx->rot_re = (int16_t)nr;
        rx->rot_im = (int16_t)ni;
    }
    if (alpha_fb != 0) {
        int16_t ac;
        int16_t as;
        int32_t nr;
        int32_t ni;
        /* Feed the common residual phase back into rot so repeated symbols
         * cannot accumulate towards the +/-90 degree BPSK ambiguity point.
         * The affine fit below still corrects each symbol's LLRs. */
        m0_cordic_sincos((int32_t)(-(int64_t)alpha_fb * 20860ll),
                         &ac, &as);
        nr = ((int32_t)rx->rot_re * (int32_t)ac -
              (int32_t)rx->rot_im * (int32_t)as + 16384l) >> 15;
        ni = ((int32_t)rx->rot_re * (int32_t)as +
              (int32_t)rx->rot_im * (int32_t)ac + 16384l) >> 15;
        if (nr > 32767) nr = 32767;
        if (nr < -32767) nr = -32767;
        if (ni > 32767) ni = 32767;
        if (ni < -32767) ni = -32767;
        rx->rot_re = (int16_t)nr;
        rx->rot_im = (int16_t)ni;
    }
}

static int m0_ldpc_syndrome(const m0_ldpc_desc_t *d, const int8_t *llr)
{
    uint8_t row;
    uint8_t i;
    uint8_t z = d->z;
    for (row = 0u; row < d->rows; row++) {
        uint16_t e;
        uint8_t parity[M0_OFDM_PAYLOAD_MAX_Z];
        for (i = 0u; i < z; i++) {
            parity[i] = 0u;
        }
        for (e = m0_desc_row_start(d, row);
             e < m0_desc_row_start(d, (uint16_t)row + 1u); e++) {
            uint16_t c = m0_desc_edge_col(d, e);
            uint8_t s = m0_desc_edge_shift(d, e);
            const int8_t *col = &llr[(uint16_t)c * z];
            for (i = 0u; i < z; i++) {
                uint8_t j = (uint8_t)(i + s);
                if (j >= z) j = (uint8_t)(j - z);
                if (col[j] < 0) {
                    parity[i] ^= 1u;
                }
            }
        }
        for (i = 0u; i < z; i++) {
            if (parity[i] != 0u) {
                return 0;
            }
        }
    }
    return 1;
}

static void m0_ldpc_restore_known(const m0_ldpc_desc_t *d, int8_t *llr)
{
    uint16_t i;
    if (d->short_per == NULL) {
        for (i = d->known_start; i < d->known_end; i++) {
            llr[i] = 127;
        }
    } else {
        uint8_t c;
        uint8_t z = d->z;
        for (c = 0u; c < M0_PAYLOAD_KB; c++) {
            uint8_t off;
            uint8_t start = (uint8_t)(z - d->short_per[c]);
            for (off = start; off < z; off++) {
                llr[(uint16_t)c * z + off] = 127;
            }
        }
    }
}

static void m0_ldpc_run_row(const m0_ldpc_desc_t *d, int8_t *llr,
                            int8_t *chk, int16_t *tmp, uint8_t row)
{
    uint8_t z = d->z;
    uint16_t e0 = m0_desc_row_start(d, row);
    uint16_t e1 = m0_desc_row_start(d, (uint16_t)row + 1u);
    uint16_t deg = (uint16_t)(e1 - e0);
    uint8_t i;
    uint16_t e;
    int16_t min1[M0_OFDM_PAYLOAD_MAX_Z];
    int16_t min2[M0_OFDM_PAYLOAD_MAX_Z];
    uint8_t neg[M0_OFDM_PAYLOAD_MAX_Z];

    if (deg == 0u) {
        return;
    }
    for (i = 0u; i < z; i++) {
        min1[i] = 32767;
        min2[i] = 32767;
        neg[i] = 0u;
    }
    for (e = e0; e < e1; e++) {
        uint16_t c = m0_desc_edge_col(d, e);
        uint8_t s = m0_desc_edge_shift(d, e);
        const int8_t *col = &llr[(uint16_t)c * z];
        int16_t *qrow = &tmp[(uint16_t)(e - e0) * z];
        for (i = 0u; i < z; i++) {
            uint8_t j = (uint8_t)(i + s);
            int16_t q;
            int16_t mag;
            if (j >= z) j = (uint8_t)(j - z);
            q = (int16_t)((int16_t)col[j] -
                          (int16_t)m0_chk_get(chk, e, z, i));
            qrow[i] = q;
            mag = (int16_t)(q < 0 ? -q : q);
            if (q < 0) {
                neg[i] ^= 1u;
            }
            if (mag < min1[i]) {
                min2[i] = min1[i];
                min1[i] = mag;
            } else if (mag < min2[i]) {
                min2[i] = mag;
            }
        }
    }
    if (deg < 2u) {
        for (i = 0u; i < z; i++) {
            min1[i] = 0;
            min2[i] = 0;
        }
    }
    for (e = e0; e < e1; e++) {
        uint16_t c = m0_desc_edge_col(d, e);
        uint8_t s = m0_desc_edge_shift(d, e);
        int8_t *col = &llr[(uint16_t)c * z];
        int16_t *qrow = &tmp[(uint16_t)(e - e0) * z];
        for (i = 0u; i < z; i++) {
            int16_t q = qrow[i];
            int16_t mag = (int16_t)(q < 0 ? -q : q);
            int16_t m = (mag == min1[i]) ? min2[i] : min1[i];
            int32_t msg = ((int32_t)m * 205) >> 8;
            uint8_t j = (uint8_t)(i + s);
            int8_t ms;
            int32_t nl;
            if (j >= z) j = (uint8_t)(j - z);
            if ((uint8_t)((q < 0) ? 1u : 0u) ^ (uint8_t)(neg[i] & 1u)) {
                msg = -msg;
            }
            ms = m0_clamp_i8(msg);
            m0_chk_set(chk, e, z, i, ms);
            nl = (int32_t)q + (int32_t)ms;
            col[j] = m0_clamp_i8(nl);
        }
    }
    m0_ldpc_restore_known(d, llr);
}

static int m0_ldpc_decode(const m0_ldpc_desc_t *d, int8_t *llr,
                          int8_t *chk, int16_t *tmp, uint8_t max_iterations)
{
    uint8_t it;
    uint8_t row;

    memset(chk, 0, m0_chk_bytes(d));
    if (m0_ldpc_syndrome(d, llr)) {
        return 0;
    }
    for (it = 1u; it <= max_iterations; it++) {
        for (row = 0u; row < d->rows; row++) {
            m0_ldpc_run_row(d, llr, chk, tmp, row);
        }
        if (m0_ldpc_syndrome(d, llr)) {
            return (int)it;
        }
    }
    return -1;
}

static uint16_t m0_get_bits_u16(const uint8_t *bits, uint16_t at, uint8_t width)
{
    uint16_t v = 0u;
    uint8_t i;
    for (i = 0u; i < width; i++) {
        v = (uint16_t)((v << 1) | (uint16_t)(bits[at + i] & 1u));
    }
    return v;
}

/* Returns 0 invalid, 1 data burst, 2 report, 3 identification. */
static uint8_t m0_parse_header(m0_rx_t *rx)
{
    uint8_t bits[51];
    uint8_t i;
    uint16_t crc;
    uint16_t got;
    uint8_t version;
    uint8_t kind;
    uint16_t fmt;
    uint16_t pcode;

    for (i = 0u; i < 51u; i++) {
        bits[i] = (uint8_t)(rx->l.llr[i] < 0 ? 1u : 0u);
    }
    crc = m0_crc16_bits(bits, 35u);
    got = m0_get_bits_u16(bits, 35u, 16u);
    if (crc != got) {
        return 0u;
    }
    version = (uint8_t)m0_get_bits_u16(bits, 0u, 2u);
    kind = (uint8_t)m0_get_bits_u16(bits, 2u, 3u);
    rx->sender = (uint8_t)m0_get_bits_u16(bits, 5u, 6u);
    rx->destination = (uint8_t)m0_get_bits_u16(bits, 11u, 6u);
    fmt = m0_get_bits_u16(bits, 17u, 8u);
    pcode = m0_get_bits_u16(bits, 25u, 6u);
    rx->burst_number = (uint8_t)m0_get_bits_u16(bits, 31u, 4u);
    rx->payload_symbols = (uint8_t)(pcode * 4u);
    if (version != 0u) {
        return 0u;
    }
    rx->kind = kind;
    rx->format = (uint8_t)fmt;
    if (kind == 1u) {
        if (rx->payload_symbols != 0u) {
            return 0u;
        }
        return 2u;
    }
    if (kind == 2u) {
        if (rx->destination != 0u) {
            return 0u;
        }
        if (m0_format_entry(rx->format, rx->payload_symbols, NULL, NULL,
                            NULL, NULL) != 0) {
            return 0u;
        }
        return 3u;
    }
    if (kind != 0u) {
        return 0u;
    }
    if (m0_format_entry(rx->format, rx->payload_symbols, NULL, NULL, NULL,
                        NULL) != 0) {
        return 0u;
    }
    return 1u;
}

static void m0_init_payload_llr(m0_rx_t *rx)
{
    uint16_t info_bits = 0u;
    uint16_t coded_bits = 0u;
    uint8_t rows = 0u;
    uint8_t blocks;
    uint16_t b_info;
    uint16_t cw_bits;
    uint8_t z;
    uint8_t c;
    uint8_t b;

    if (m0_format_entry(rx->format, rx->payload_symbols, &info_bits,
                        &coded_bits, &rows, NULL) != 0) {
        return;
    }
    blocks = m0_block_count(info_bits);
    b_info = m0_block_info(info_bits);
    z = m0_lifting_for(b_info);
    cw_bits = (uint16_t)(M0_PAYLOAD_KB + rows) * z;
    memset(rx->l.llr, 0, M0_OFDM_CW_BITS);
    m0_shortened_counts(b_info, z, rx->short_per);
    for (b = 0u; b < blocks; b++) {
        uint16_t base = (uint16_t)b * cw_bits;
        for (c = 0u; c < M0_PAYLOAD_KB; c++) {
            uint8_t off;
            uint8_t start = (uint8_t)(z - rx->short_per[c]);
            for (off = start; off < z; off++) {
                rx->l.llr[(uint16_t)(base + (uint16_t)c * z + off)] = 127;
            }
        }
    }
    m0_build_perm(rx->u.demod.perm, info_bits, coded_bits);
}

static int m0_deliver_payload(m0_rx_t *rx)
{
    uint8_t bits[M0_OFDM_MAX_INFO_BITS];
    uint8_t payload[M0_OFDM_PAYLOAD_BYTES];
    uint32_t crc;
    uint32_t got_crc;
    uint32_t scrambler;
    uint16_t i;
    uint8_t b;
    uint16_t items_start;
    uint16_t items_len;
    uint16_t dg_pos;
    uint8_t lead;
    uint8_t flags = 0u;
    uint8_t recommended = 0u;
    uint16_t capability = 0u;
    const uint8_t *from_runs = NULL;
    uint16_t from_len = 0u;
    uint32_t for_key = 0ul;
    uint8_t has_for = 0u;
    uint16_t p;
    uint16_t end;
    uint16_t dg_count = 0u;
    uint16_t total = 0u;
    uint16_t run_count;
    uint16_t run = 0u;
    uint16_t left = 0u;
    uint32_t from_key = 0ul;
    uint8_t protocol = 0u;
    uint8_t addressing;
    uint16_t info_bits = 0u;
    uint8_t rows = 0u;
    uint8_t blocks;
    uint16_t b_info;
    uint16_t cw_bits;
    uint8_t bi;
    uint8_t z;
    uint16_t k_bits;
    uint16_t data_bits;
    uint16_t capacity;
    uint16_t info_i = 0u;

    if (m0_format_entry(rx->format, rx->payload_symbols, &info_bits, NULL,
                        &rows, NULL) != 0) {
        return 0;
    }
#if M0_OFDM_ENABLE_Z32
    rx->has_transmit_item = 0u;
    rx->transmit_item_len = 0u;
    rx->has_tune_item = 0u;
    rx->tune_item = 0u;
#endif
    blocks = m0_block_count(info_bits);
    b_info = m0_block_info(info_bits);
    z = m0_lifting_for(b_info);
    cw_bits = (uint16_t)(M0_PAYLOAD_KB + rows) * z;
    k_bits = (uint16_t)(M0_PAYLOAD_KB * z);
    data_bits = (uint16_t)(info_bits - 32u);
    capacity = (uint16_t)(data_bits >> 3);
    for (bi = 0u; bi < blocks; bi++) {
        uint16_t base = (uint16_t)bi * cw_bits;
        for (p = 0u; p < k_bits; p++) {
            uint8_t c = (uint8_t)(p / z);
            uint8_t off = (uint8_t)(p % z);
            if (off >= (uint8_t)(z - rx->short_per[c])) {
                continue;
            }
            bits[info_i] = (uint8_t)(rx->l.llr[base + p] < 0 ? 1u : 0u);
            info_i++;
        }
    }
    crc = 0xFFFFFFFFul;
    for (i = 0u; i < data_bits; i++) {
        crc = m0_crc_step(crc, bits[i]);
    }
    got_crc = 0ul;
    for (i = 0u; i < 32u; i++) {
        got_crc = (got_crc << 1) | (uint32_t)bits[data_bits + i];
    }
    if (crc != got_crc) {
        return 0;
    }
    scrambler = m0_scrambler_seed(rx->sender, rx->destination,
                                  rx->burst_number);
    for (i = 0u; i < capacity; i++) {
        uint8_t v = 0u;
        for (b = 0u; b < 8u; b++) {
            uint8_t bit = bits[i * 8u + b];
            bit = (uint8_t)(bit ^ (uint8_t)m0_scrambler_next(&scrambler));
            v = (uint8_t)((v << 1) | bit);
        }
        payload[i] = v;
    }

    if (rx->kind == 2u) {
        uint8_t clen = payload[0];
        uint16_t capability;
        uint16_t ipos;
        uint8_t id_valid = 0u;
        uint32_t station_id = 0ul;
        uint8_t clash_valid = 0u;
        uint8_t clash_number = 0u;
        uint32_t clash_id = 0ul;
        if (clen < 1u || clen > 16u || (uint16_t)3u + clen > capacity) {
            return 0;
        }
        capability = (uint16_t)(((uint16_t)payload[1u + clen] << 8) |
                                payload[2u + clen]);
        ipos = (uint16_t)(3u + clen);
        while ((uint16_t)(ipos + 2u) <= capacity) {
            uint8_t tag = payload[ipos];
            uint8_t ilen = payload[ipos + 1u];
            if (tag == 0u || (uint32_t)ipos + 2u + ilen > capacity) {
                break;
            }
            if (tag == 1u && ilen == 4u && id_valid == 0u) {
                id_valid = 1u;
                station_id = ((uint32_t)payload[ipos + 2u] << 24) |
                             ((uint32_t)payload[ipos + 3u] << 16) |
                             ((uint32_t)payload[ipos + 4u] << 8) |
                             (uint32_t)payload[ipos + 5u];
            } else if (tag == 2u && ilen == 5u && clash_valid == 0u &&
                       payload[ipos + 2u] >= 1u &&
                       payload[ipos + 2u] <= 63u) {
                clash_valid = 1u;
                clash_number = payload[ipos + 2u];
                clash_id = ((uint32_t)payload[ipos + 3u] << 24) |
                           ((uint32_t)payload[ipos + 4u] << 16) |
                           ((uint32_t)payload[ipos + 5u] << 8) |
                           (uint32_t)payload[ipos + 6u];
#if M0_OFDM_ENABLE_Z32
            } else if (tag == 4u && ilen >= 4u &&
                       rx->has_transmit_item == 0u) {
                uint8_t ti;
                rx->has_transmit_item = 1u;
                rx->transmit_item_len = (ilen > 6u) ? 6u : ilen;
                for (ti = 0u; ti < rx->transmit_item_len; ti++) {
                    rx->transmit_item[ti] = payload[ipos + 2u + ti];
                }
            } else if (tag == 6u && ilen == 1u &&
                       rx->has_tune_item == 0u) {
                rx->has_tune_item = 1u;
                rx->tune_item = payload[ipos + 2u];
#endif
            }
            ipos = (uint16_t)(ipos + 2u + ilen);
        }
        if (rx->identification_callback != NULL) {
            rx->identification_callback(rx->user, rx->sender,
                                        &payload[1], clen, capability,
                                        id_valid, station_id, clash_valid,
                                        clash_number, clash_id);
        }
        return 1;
    }
    if (rx->destination == 0u) {
        lead = payload[0];
        items_start = 1u;
        items_len = lead;
        dg_pos = (uint16_t)(1u + lead);
    } else {
        if (capacity < 2u) {
            return 0;
        }
        flags = payload[0];
        recommended = ((flags & 0x20u) != 0u) ? payload[1] : 0u;
        p = 2u;
        if ((flags & 0x40u) != 0u) {
            if ((uint16_t)(p + 2u) > capacity) {
                return 0;
            }
            capability = (uint16_t)(((uint16_t)payload[p] << 8) |
                                    payload[p + 1u]);
            p = (uint16_t)(p + 2u);
        }
        if ((flags & 0x08u) != 0u) {
            uint8_t n;
            if (p >= capacity) {
                return 0;
            }
            n = payload[p];
            p++;
            if ((uint32_t)p + n > capacity) {
                return 0;
            }
            items_start = p;
            items_len = n;
            p = (uint16_t)(p + n);
        } else {
            items_start = 0u;
            items_len = 0u;
        }
        dg_pos = p;
    }
    if ((uint32_t)dg_pos > capacity ||
        (uint32_t)items_start + items_len > capacity) {
        return 0;
    }
    p = items_start;
    end = (uint16_t)(items_start + items_len);
    while ((uint16_t)(p + 2u) <= end) {
        uint8_t tag = payload[p];
        uint8_t len = payload[p + 1u];
        if ((uint32_t)p + 2u + len > end) {
            break;
        }
        if (tag == 1u && from_len == 0u) {
            from_runs = &payload[p + 2u];
            from_len = len;
        } else if (tag == 2u && len == 4u && has_for == 0u) {
            for_key = ((uint32_t)payload[p + 2u] << 24) |
                      ((uint32_t)payload[p + 3u] << 16) |
                      ((uint32_t)payload[p + 4u] << 8) |
                      (uint32_t)payload[p + 5u];
            has_for = 1u;
#if M0_OFDM_ENABLE_Z32
        } else if (tag == 4u && len >= 4u &&
                   rx->has_transmit_item == 0u) {
            uint8_t ti;
            rx->has_transmit_item = 1u;
            rx->transmit_item_len = (len > 6u) ? 6u : len;
            for (ti = 0u; ti < rx->transmit_item_len; ti++) {
                rx->transmit_item[ti] = payload[p + 2u + ti];
            }
        } else if (tag == 6u && len == 1u &&
                   rx->has_tune_item == 0u) {
            rx->has_tune_item = 1u;
            rx->tune_item = payload[p + 2u];
#endif
        }
        p = (uint16_t)(p + 2u + len);
    }
    if (from_runs == NULL || from_len == 0u || (from_len % 6u) != 0u) {
        return 0;
    }
    p = dg_pos;
    while (p < capacity) {
        uint16_t dl;
        if ((uint16_t)(p + 2u) > capacity) {
            break;
        }
        dl = (uint16_t)(((uint16_t)payload[p] << 8) | payload[p + 1u]);
        if (dl == 0u || (uint32_t)p + 2u + dl > capacity) {
            break;
        }
        dg_count++;
        p = (uint16_t)(p + 2u + dl);
    }
    if (dg_count == 0u && rx->destination == 0u) {
        return 0;
    }
    run_count = (uint16_t)(from_len / 6u);
    for (i = 0u; i < run_count; i++) {
        total = (uint16_t)(total + from_runs[i * 6u + 5u]);
    }
    if (total != dg_count) {
        return 0;
    }
    rx->from_key = ((uint32_t)from_runs[0] << 24) |
                   ((uint32_t)from_runs[1] << 16) |
                   ((uint32_t)from_runs[2] << 8) |
                   (uint32_t)from_runs[3];
    rx->for_key = for_key;
    rx->has_for = has_for;
    rx->is_announcement = (uint8_t)((dg_count == 0u) ? 1u : 0u);
    if (rx->link_callback != NULL) {
        if (rx->destination == 0u) {
            rx->link_callback(rx->user, rx->sender, rx->destination, 0u,
                              0u, 0u);
        } else {
            rx->link_callback(rx->user, rx->sender, rx->destination, flags,
                              recommended, capability);
        }
    }
    addressing = (rx->destination == 0u) ? (uint8_t)(has_for ? 2u : 1u) : 0u;
    p = dg_pos;
    for (i = 0u; i < dg_count; i++) {
        uint16_t dl = (uint16_t)(((uint16_t)payload[p] << 8) | payload[p + 1u]);
        while (left == 0u) {
            const uint8_t *runp = &from_runs[run * 6u];
            from_key = ((uint32_t)runp[0] << 24) | ((uint32_t)runp[1] << 16) |
                       ((uint32_t)runp[2] << 8) | (uint32_t)runp[3];
            protocol = runp[4];
            left = runp[5];
            run++;
        }
        left--;
        if (rx->callback != NULL) {
            rx->callback(rx->user, from_key, for_key, has_for, protocol,
                         addressing, rx->destination, &payload[p + 2u], dl);
        }
        p = (uint16_t)(p + 2u + dl);
    }
    return 1;
}

#if M0_OFDM_ENABLE_Z32
static uint8_t m0_payload_desc(m0_rx_t *rx, m0_ldpc_desc_t *pd,
                               uint8_t *blocks_out)
{
    uint16_t info_bits = 0u;
    uint16_t b_info;
    uint8_t rows = 0u;
    uint8_t z;

    if (m0_format_entry(rx->format, rx->payload_symbols, &info_bits, NULL,
                        &rows, NULL) != 0) {
        return 0u;
    }
    b_info = m0_block_info(info_bits);
    z = m0_lifting_for(b_info);
    pd->rows = rows;
    pd->cols = (uint8_t)(M0_PAYLOAD_KB + rows);
    pd->z = z;
    pd->kb = M0_PAYLOAD_KB;
    pd->cw_bits = (uint16_t)((uint16_t)pd->cols * z);
    pd->edges = M0_PRD_U16(m0_payload_row_start, rows);
    pd->header = 0u;
    pd->known_start = 0u;
    pd->known_end = 0u;
    pd->short_per = rx->short_per;
    *blocks_out = m0_block_count(info_bits);
    return 1u;
}

static void m0_finish_payload_decode(m0_rx_t *rx)
{
    if (!m0_deliver_payload(rx) && rx->kind == 0u &&
        rx->fail_callback != NULL) {
        rx->fail_callback(rx->user, rx->sender, rx->destination,
                          rx->format, rx->payload_symbols);
    }
    m0_rx_reset(rx);
}

static void m0_payload_begin_current(m0_rx_t *rx, const m0_ldpc_desc_t *pd,
                                     uint8_t blocks)
{
    for (;;) {
        int8_t *llr = &rx->l.llr[(uint16_t)rx->decode_block * pd->cw_bits];
        memset(rx->u.decode.chk, 0, m0_chk_bytes(pd));
        rx->decode_iter = 1u;
        rx->decode_row = 0u;
        if (!m0_ldpc_syndrome(pd, llr)) {
            rx->state = M0_RX_DECODE;
            return;
        }
        rx->decode_block++;
        if (rx->decode_block >= blocks) {
            m0_finish_payload_decode(rx);
            return;
        }
    }
}

static void m0_payload_decode_begin(m0_rx_t *rx)
{
    m0_ldpc_desc_t pd;
    uint8_t blocks = 1u;

    if (m0_payload_desc(rx, &pd, &blocks) == 0u) {
        m0_rx_reset(rx);
        return;
    }
    rx->decode_block = 0u;
    m0_payload_begin_current(rx, &pd, blocks);
}

uint8_t m0_rx_busy(const m0_rx_t *rx)
{
    return (uint8_t)((rx != NULL && rx->state == M0_RX_DECODE) ? 1u : 0u);
}

void m0_rx_service(m0_rx_t *rx, uint16_t max_rows)
{
    m0_ldpc_desc_t pd;
    uint8_t blocks = 1u;
    int8_t *llr;
    int16_t *tmp = rx->u.decode.row_tmp;

    if (rx == NULL || rx->state != M0_RX_DECODE) {
        return;
    }
    if (m0_payload_desc(rx, &pd, &blocks) == 0u) {
        m0_rx_reset(rx);
        return;
    }
    for (;;) {
        llr = &rx->l.llr[(uint16_t)rx->decode_block * pd.cw_bits];
        if (rx->decode_row < pd.rows) {
            if (max_rows == 0u) {
                return;
            }
            m0_ldpc_run_row(&pd, llr, rx->u.decode.chk,
                            tmp, rx->decode_row);
            rx->decode_row++;
            max_rows--;
            if (rx->decode_row < pd.rows) {
                continue;
            }
        }
        if (m0_ldpc_syndrome(&pd, llr) ||
            rx->decode_iter >= M0_LDPC_PAYLOAD_ITERATIONS) {
            if (rx->decode_block + 1u < blocks) {
                rx->decode_block++;
                m0_payload_begin_current(rx, &pd, blocks);
                if (rx->state != M0_RX_DECODE) {
                    return;
                }
                if (max_rows == 0u) {
                    return;
                }
                continue;
            }
            m0_finish_payload_decode(rx);
            return;
        }
        rx->decode_iter++;
        rx->decode_row = 0u;
        if (max_rows == 0u) {
            return;
        }
    }
}

uint8_t m0_rx_has_transmit_item(const m0_rx_t *rx)
{
    return (uint8_t)((rx != NULL && rx->has_transmit_item != 0u) ? 1u : 0u);
}

uint8_t m0_rx_has_tune_item(const m0_rx_t *rx)
{
    return (uint8_t)((rx != NULL && rx->has_tune_item != 0u) ? 1u : 0u);
}

uint8_t m0_rx_tune_item(const m0_rx_t *rx)
{
    return (rx == NULL) ? 0u : rx->tune_item;
}

uint8_t m0_rx_transmit_band_limit(const m0_rx_t *rx, uint8_t band)
{
    uint8_t b;
    if (rx == NULL || rx->has_transmit_item == 0u ||
        rx->transmit_item_len < 4u || band > 7u) {
        return 15u;
    }
    b = rx->transmit_item[band >> 1];
    return (uint8_t)((band & 1u) ? (b & 0x0Fu) : (b >> 4));
}

uint16_t m0_rx_carrier_snr_q8(const m0_rx_t *rx, uint8_t carrier)
{
    if (rx == NULL || carrier >= OFDM_CARRIERS) {
        return 0u;
    }
    return rx->carrier_snr_q8[carrier];
}

uint16_t m0_rx_path_snr_q8(const m0_rx_t *rx)
{
    uint32_t sum = 0ul;
    uint16_t avg;
    uint16_t k;

    if (rx == NULL) {
        return 0u;
    }
    for (k = 0u; k < OFDM_CARRIERS; k++) {
        sum += rx->carrier_snr_q8[k];
    }
    avg = (uint16_t)(sum / OFDM_CARRIERS);
    return (avg < rx->snr_q8) ? avg : rx->snr_q8;
}

int16_t m0_snr_q8_to_centidb(uint16_t snr_q8)
{
    uint32_t x;
    int8_t exponent = 0;
    int32_t frac = 0;
    int32_t log2_q8;
    int32_t cdb;
    uint8_t i;

    if (snr_q8 == 0u) {
        return 0;
    }
    x = snr_q8;
    while (x >= 512ul) {
        x >>= 1;
        exponent++;
    }
    while (x < 256ul) {
        x <<= 1;
        exponent--;
    }
    /* Refine log2(x/256) to eight fractional bits by repeated squaring. */
    for (i = 0u; i < 8u; i++) {
        x = (x * x) >> 8;
        frac <<= 1;
        if (x >= 512ul) {
            x >>= 1;
            frac |= 1;
        }
    }
    log2_q8 = (int32_t)exponent * 256 + frac;
    /* centi-dB = 100 * 10 * log10(2) * log2 = 301.03 * log2. */
    cdb = (log2_q8 * 30103l) / 25600l;
    if (cdb > 32767l) {
        cdb = 32767l;
    } else if (cdb < -32768l) {
        cdb = -32768l;
    }
    return (int16_t)cdb;
}
#endif

static void m0_rx_process_locked_symbol(m0_rx_t *rx)
{
    uint8_t si = rx->symbol_index;

    if (si >= 1u && si <= 5u) {
        m0_accumulate_training(rx, si);
        if (si == 5u) {
            m0_finalize_channel(rx);
        }
        return;
    }
    if (si >= 6u && si <= 8u) {
        m0_demap_header_symbol(rx, (uint8_t)(si - 6u));
        if (si == 8u) {
            static m0_ldpc_desc_t hd = {
                M0_HEADER_ROWS, M0_HEADER_COLS, M0_HEADER_Z, 10u,
                M0_HEADER_CW_BITS, M0_HEADER_EDGES, 1u,
                51u, 90u, NULL
            };
            uint8_t hstatus;
            (void)m0_ldpc_decode(&hd, rx->l.llr, rx->u.decode.chk,
                                 (int16_t *)rx->ring,
                                 M0_LDPC_HEADER_ITERATIONS);
            hstatus = m0_parse_header(rx);
            if (hstatus == 0u) {
                if (rx->header_fail_callback != NULL) {
                    rx->header_fail_callback(rx->user);
                }
                m0_rx_reset(rx);
                return;
            }
            if (hstatus == 2u) {
                if (rx->report_callback != NULL) {
                    rx->report_callback(rx->user, rx->sender,
                                        rx->destination, rx->format,
                                        (uint8_t)((rx->burst_number & 8u) ? 1u : 0u),
                                        (uint8_t)((rx->burst_number & 4u) ? 1u : 0u),
                                        (uint8_t)((rx->burst_number & 2u) ? 1u : 0u));
                }
                m0_rx_reset(rx);
                return;
            }
            m0_init_payload_llr(rx);
        }
        return;
    }
    if (si >= 9u && si < (uint16_t)(9u + rx->payload_symbols)) {
        m0_demap_payload_symbol(rx, (uint8_t)(si - 9u));
        if (si == (uint8_t)(9u + rx->payload_symbols - 1u)) {
#if M0_OFDM_ENABLE_Z32
            m0_payload_decode_begin(rx);
#else
            m0_ldpc_desc_t pd;
            uint16_t info_bits = 0u;
            uint8_t rows = 0u;
            if (m0_format_entry(rx->format, rx->payload_symbols, &info_bits,
                                NULL, &rows, NULL) == 0) {
                uint8_t z = m0_lifting_for(info_bits);
                pd.rows = rows;
                pd.cols = (uint8_t)(M0_PAYLOAD_KB + rows);
                pd.z = z;
                pd.kb = M0_PAYLOAD_KB;
                pd.cw_bits = (uint16_t)((uint16_t)pd.cols * z);
                pd.edges = M0_PRD_U16(m0_payload_row_start, rows);
                pd.header = 0u;
                pd.known_start = 0u;
                pd.known_end = 0u;
                pd.short_per = rx->short_per;
                (void)m0_ldpc_decode(&pd, rx->l.llr, rx->u.decode.chk,
                                     (int16_t *)rx->ring,
                                     M0_LDPC_HEADER_ITERATIONS);
                if (!m0_deliver_payload(rx) && rx->kind == 0u &&
                    rx->fail_callback != NULL) {
                    rx->fail_callback(rx->user, rx->sender, rx->destination,
                                      rx->format, rx->payload_symbols);
                }
            }
            m0_rx_reset(rx);
#endif
        }
        return;
    }
    m0_rx_reset(rx);
}

/* Cheap matched-filter gate before the 512-point FFT and training
 * detection. The template is the complex analytic first training symbol
 * sampled every fourth sample (132 points over the 528-sample symbol).
 * The coherent gate is cheap and reliable at low levels for small carrier
 * offsets. When it fails and the cyclic-prefix candidate is strong
 * enough, m0_training_prefilter_cfo follows as a CFO-tolerant fallback.
 * A peak-run gate in the cyclic-prefix search requires four consecutive
 * above-threshold samples before attempting a lock, keeping noise from
 * driving repeated fallback work. */
static int m0_training_prefilter(const m0_rx_t *rx, uint16_t base)
{
    int32_t acc_re = 0;
    int32_t acc_im = 0;
    int32_t energy = 0;
    uint16_t p = base;
    uint16_t i;

    for (i = 0u; i < 132u; i++) {
        int32_t y = (int32_t)rx->ring[p];
        int32_t tr = (int32_t)M0_PRD_I16(m0_training_prefilter_re, i);
        int32_t ti = (int32_t)M0_PRD_I16(m0_training_prefilter_im, i);
        acc_re += (y * tr) >> 8;
        acc_im += (y * ti) >> 8;
        energy += (y * y) >> 12;
        p = (uint16_t)(p + 4u);
        if (p >= M0_OFDM_RX_RING_SAMPLES) {
            p = (uint16_t)(p - M0_OFDM_RX_RING_SAMPLES);
        }
    }
    if (energy <= 0) {
        return 0;
    }
    {
        int64_t num = (int64_t)acc_re * acc_re + (int64_t)acc_im * acc_im;
        int64_t den = (int64_t)6931070l * energy;
        if (num * 5 < den) {
            return 0;
        }
    }
    return 1;
}

/* CFO-tolerant fallback gate: derotate the template samples by the
 * cyclic-prefix fractional estimate, sum 12 equal chunks of the product,
 * then take the 12-point DFT over chunk phase. Integer bin shifts appear
 * as distinct DFT bins k = -5..5, recovering the full coherent training
 * correlation for any offset through +/-125 Hz. */
static const M0_OFDM_PROG_CONST int16_t m0_dft12_cos[12] = {
    32767, 28378, 16384, 0, -16384, -28378,
    -32767, -28378, -16384, 0, 16384, 28378
};
static const M0_OFDM_PROG_CONST int16_t m0_dft12_sin[12] = {
    0, 16384, 28378, 32767, 28378, 16384,
    0, -16384, -28378, -32767, -28378, -16384
};

static int __attribute__((noinline)) m0_training_prefilter_cfo(
    const m0_rx_t *rx, uint16_t base, int32_t cfo_step)
{
    int32_t chunk_re[M0_RX_CFO_CHUNKS];
    int32_t chunk_im[M0_RX_CFO_CHUNKS];
    int32_t energy = 0;
    int32_t step4 = cfo_step * 4l;
    int16_t sr;
    int16_t si;
    int16_t nr = 32767;
    int16_t ni = 0;
    uint16_t p = base;
    uint16_t i = 0u;
    uint16_t chunk;
    int16_t shift;

    m0_cordic_sincos(step4, &sr, &si);
    for (chunk = 0u; chunk < M0_RX_CFO_CHUNKS; chunk++) {
        int32_t acc_re = 0;
        int32_t acc_im = 0;
        uint16_t j;

        for (j = 0u; j < 11u; j++, i++) {
            int32_t y = (int32_t)rx->ring[p];
            int32_t tr = (int32_t)M0_PRD_I16(m0_training_prefilter_re, i);
            int32_t ti = (int32_t)M0_PRD_I16(m0_training_prefilter_im, i);
            int32_t yr = (y * (int32_t)nr + 16384l) >> 15;
            int32_t yi = (y * (int32_t)ni + 16384l) >> 15;
            int32_t ar;
            int32_t ai;

            acc_re += (yr * tr - yi * ti) >> 15;
            acc_im += (yr * ti + yi * tr) >> 15;
            energy += (y * y) >> 12;
            ar = ((int32_t)nr * (int32_t)sr -
                  (int32_t)ni * (int32_t)si + 16384l) >> 15;
            ai = ((int32_t)nr * (int32_t)si +
                  (int32_t)ni * (int32_t)sr + 16384l) >> 15;
            if (ar > 32767) ar = 32767;
            if (ar < -32767) ar = -32767;
            if (ai > 32767) ai = 32767;
            if (ai < -32767) ai = -32767;
            nr = (int16_t)ar;
            ni = (int16_t)ai;
            p = (uint16_t)(p + 4u);
            if (p >= M0_OFDM_RX_RING_SAMPLES) {
                p = (uint16_t)(p - M0_OFDM_RX_RING_SAMPLES);
            }
        }
        chunk_re[chunk] = acc_re;
        chunk_im[chunk] = acc_im;
    }
    if (energy <= 0) {
        return 0;
    }
    for (shift = (int16_t)(-5); shift <= (int16_t)5;
         shift = (int16_t)(shift + 1)) {
        int32_t s_re = 0;
        int32_t s_im = 0;
        uint16_t j;
        int16_t sm = shift;

        for (j = 0u; j < M0_RX_CFO_CHUNKS; j++) {
            int32_t m = (int32_t)sm * (int32_t)j;
            int32_t cr;
            int32_t ci;
            int16_t c;
            int16_t sn;
            m %= 12;
            if (m < 0) m += 12;
            c = M0_PRD_I16(m0_dft12_cos, m);
            sn = M0_PRD_I16(m0_dft12_sin, m);
            cr = chunk_re[j];
            ci = chunk_im[j];
            s_re += ((cr * (int32_t)c) >> 15) +
                    ((ci * (int32_t)sn) >> 15);
            s_im += ((ci * (int32_t)c) >> 15) -
                    ((cr * (int32_t)sn) >> 15);
        }
        {
            int64_t num = (int64_t)s_re * s_re + (int64_t)s_im * s_im;
            int64_t den = (int64_t)6931070l * energy;
            /* Sample product is scaled 1/128 of the coherent gate. */
            if (num * 200000 >= den) {
                return 1;
            }
        }
    }
    return 0;
}

static void m0_rx_try_lock(m0_rx_t *rx, uint16_t peak_base,
                           int16_t current_sample)
{
    int32_t step_angle;
    int16_t shift = 0;
    int16_t cq;
    int16_t sq;

    (void)current_sample;

    if (m0_training_prefilter(rx, peak_base)) {
        step_angle = m0_cp_cfo_step_angle(rx, peak_base);
    } else {
        if (rx->cp_score < M0_RX_CP_FALLBACK_MIN) {
            return;
        }
        step_angle = m0_cp_cfo_step_angle(rx, peak_base);
        if (!m0_training_prefilter_cfo(rx, peak_base, step_angle)) {
            return;
        }
    }
    m0_cordic_sincos(step_angle, &cq, &sq);
    rx->cfo_step_re = cq;
    rx->cfo_step_im = sq;
    rx->cfo_active = 1u;
    m0_cfo_reset_phase(rx);
    m0_rx_fft_circular(rx, peak_base);
    if (!m0_training_find_bin(rx, &shift)) {
        return;
    }
    step_angle = step_angle - (int32_t)shift * 0x00800000l;
    m0_cordic_sincos(step_angle, &cq, &sq);
    rx->cfo_step_re = cq;
    rx->cfo_step_im = sq;
    m0_cfo_reset_phase(rx);
    m0_rx_fft_circular(rx, peak_base);
    if (!m0_training_detect(rx)) {
        return;
    }
    m0_accumulate_training(rx, 0u);
    rx->collect_base = m0_ring_index((uint16_t)(peak_base +
                                                M0_OFDM_SYMBOL_SAMPLES));
    rx->collect_wait = 526u;
    rx->state = M0_RX_COLLECT;
    rx->symbol_index = 1u;
    /* The first FFT consumed 512 samples; the next symbol's FFT window
     * starts 16 samples after this one ends. */
    m0_cfo_advance(rx, 16);
}

void m0_rx_init(m0_rx_t *rx, m0_rx_frame_cb_t callback, void *user)
{
    if (rx == NULL) {
        return;
    }
    memset(rx, 0, sizeof(*rx));
    rx->callback = callback;
    rx->user = user;
    rx->state = M0_RX_SEARCH;
}

void m0_rx_set_report_callback(m0_rx_t *rx, m0_rx_report_cb_t callback)
{
    if (rx != NULL) {
        rx->report_callback = callback;
    }
}

void m0_rx_set_link_callback(m0_rx_t *rx, m0_rx_link_cb_t callback)
{
    if (rx != NULL) {
        rx->link_callback = callback;
    }
}

void m0_rx_set_identification_callback(m0_rx_t *rx,
                                       m0_rx_identification_cb_t callback)
{
    if (rx != NULL) {
        rx->identification_callback = callback;
    }
}

void m0_rx_set_fail_callback(m0_rx_t *rx, m0_rx_fail_cb_t callback)
{
    if (rx != NULL) {
        rx->fail_callback = callback;
    }
}

void m0_rx_set_header_fail_callback(m0_rx_t *rx,
                                    m0_rx_header_fail_cb_t callback)
{
    if (rx != NULL) {
        rx->header_fail_callback = callback;
    }
}

uint32_t m0_rx_from_key(const m0_rx_t *rx)
{
    return (rx == NULL) ? 0ul : rx->from_key;
}

uint32_t m0_rx_for_key(const m0_rx_t *rx)
{
    return (rx == NULL) ? 0ul : rx->for_key;
}

uint8_t m0_rx_has_for(const m0_rx_t *rx)
{
    return (rx == NULL) ? 0u : rx->has_for;
}

uint8_t m0_rx_is_announcement(const m0_rx_t *rx)
{
    return (rx == NULL) ? 0u : rx->is_announcement;
}

void m0_rx_push_sample(m0_rx_t *rx, int16_t sample)
{
    int32_t dc_err;
    int32_t s;

    if (rx == NULL) {
        return;
    }
#if M0_OFDM_ENABLE_Z32
    if (rx->state == M0_RX_DECODE) {
        /* Host-test compatibility: a caller that keeps pushing samples
         * advances the row-sliced decode one row per sample and discards
         * the sample, as firmware does with its explicit service budget. */
        m0_rx_service(rx, 1u);
        return;
    }
#endif
    /* Remove slow baseline offset before the ring, cyclic-prefix search,
     * matched prefilter and FFT see it. The time constant is about 21 ms
     * at 12 kHz, below the lowest OFDM carrier (211 Hz), and keeps a
     * constant ADC/sound-card offset from diluting prefilter energy. */
    dc_err = (int32_t)sample - rx->dc_est;
    s = (int32_t)sample - rx->dc_est;
    rx->dc_est += (dc_err >> 8);
    if (s > 32767) s = 32767;
    else if (s < -32768) s = -32768;
    sample = (int16_t)s;
    rx->ring[rx->ring_pos] = sample;
    if (rx->state == M0_RX_SEARCH && rx->filled >= 2u) {
        uint16_t prev = rx->ring_pos;
        uint16_t prev2;
        int32_t d;
        prev = (prev == 0u) ? (uint16_t)(M0_OFDM_RX_RING_SAMPLES - 1u)
                            : (uint16_t)(prev - 1u);
        prev2 = (prev == 0u) ? (uint16_t)(M0_OFDM_RX_RING_SAMPLES - 1u)
                             : (uint16_t)(prev - 1u);
        d = (int32_t)rx->ring[prev2] - (int32_t)sample;
        rx->l.search.q[prev] = (int16_t)((d + (d < 0 ? 1 : 0)) >> 1);
    }
    rx->ring_pos++;
    if (rx->ring_pos >= M0_OFDM_RX_RING_SAMPLES) {
        rx->ring_pos = 0u;
    }
    if (rx->state == M0_RX_SEARCH) {
        int32_t score;
        uint8_t just_filled = 0u;

        if (rx->filled < M0_OFDM_RX_RING_SAMPLES) {
            rx->filled++;
            if (rx->filled < M0_OFDM_RX_RING_SAMPLES) {
                return;
            }
            just_filled = 1u;
        }
        if (just_filled != 0u) {
            m0_cp_sums_init(rx);
        } else {
            m0_cp_sums_update(rx);
        }
        score = m0_cp_score_from_sums(rx);
        if (score >= M0_RX_CP_THRESHOLD) {
            if (rx->cp_armed != 0u) {
                if (rx->cp_run < 255u) {
                    rx->cp_run++;
                }
                if (score > rx->best_score) {
                    rx->best_score = score;
                } else if (rx->cp_run >= M0_RX_CP_MIN_RUN &&
                           rx->best_score > 0) {
                    uint16_t peak_base = rx->ring_pos;
                    rx->cp_score = rx->best_score;
                    rx->best_score = 0;
                    rx->cp_run = 0u;
                    rx->cp_armed = 0u;
                    m0_rx_try_lock(rx, peak_base, sample);
                }
            }
        } else {
            rx->best_score = 0;
            rx->cp_run = 0u;
            rx->cp_armed = 1u;
        }        return;
    }

    if (rx->collect_wait != 0u) {
        rx->collect_wait--;
        if (rx->collect_wait != 0u) {
            return;
        }
    }
    m0_rx_fft_circular(rx, rx->collect_base);
    m0_rx_process_locked_symbol(rx);
    if (rx->state == M0_RX_COLLECT) {
        int16_t shift = rx->timing_shift;
        rx->collect_base = m0_ring_index(
            (uint16_t)((int32_t)rx->collect_base + (int32_t)M0_OFDM_SYMBOL_SAMPLES +
                       (int32_t)shift));
        rx->collect_wait = (uint16_t)((int16_t)M0_OFDM_SYMBOL_SAMPLES + shift);
        rx->symbol_index++;
        if (rx->cfo_active != 0u) {
            m0_cfo_advance(rx, (int16_t)(16 + shift));
        }
    }
}

uint16_t m0_rx_snr_q8(const m0_rx_t *rx)
{
    return (rx == NULL) ? 0u : rx->snr_q8;
}

uint8_t m0_tx_codeword_bit(const m0_tx_t *tx, uint16_t pos)
{
    return tx->cw[pos];
}

uint8_t m0_tx_info_bit(const m0_tx_t *tx, uint16_t info_index)
{
    uint8_t per[M0_PAYLOAD_KB];
    uint8_t blocks;
    uint16_t b_info;
    uint16_t cw_bits;
    uint8_t z;
    uint16_t k_bits;
    uint16_t p;
    uint16_t seen = 0u;
    uint8_t b;

    if (tx == NULL || info_index >= tx->info_bits) {
        return 0u;
    }
    blocks = m0_block_count(tx->info_bits);
    b_info = m0_block_info(tx->info_bits);
    z = m0_lifting_for(b_info);
    cw_bits = (uint16_t)(M0_PAYLOAD_KB + tx->rows) * z;
    k_bits = (uint16_t)(M0_PAYLOAD_KB * z);
    m0_shortened_counts(b_info, z, per);
    for (b = 0u; b < blocks; b++) {
        uint16_t base = (uint16_t)b * cw_bits;
        for (p = 0u; p < k_bits; p++) {
            uint8_t c = (uint8_t)(p / z);
            uint8_t off = (uint8_t)(p % z);
            if (off >= (uint8_t)(z - per[c])) {
                continue;
            }
            if (seen == info_index) {
                return tx->cw[base + p];
            }
            seen++;
        }
    }
    return 0u;
}
