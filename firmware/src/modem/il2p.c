/*
 * IL2P+CRC framing core for NinoTNC modes 5 and 9.
 *
 * Clean-room C99 implementation from the IL2P v0.6 specification and the
 * M0LTE.Il2p / M0LTE.Fec conformance vectors. No dynamic allocation, no
 * recursion, fixed buffers.
 */
#include "il2p.h"
#include "ax25.h"

#include <string.h>

/* ------------------------------------------------------------------ */
/* GF(256) arithmetic, primitive polynomial 0x11D, alpha = 2.         */
/* ------------------------------------------------------------------ */

static const uint8_t gf_exp[510] = {
    0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1D, 0x3A, 0x74, 0xE8, 0xCD, 0x87, 0x13, 0x26,
    0x4C, 0x98, 0x2D, 0x5A, 0xB4, 0x75, 0xEA, 0xC9, 0x8F, 0x03, 0x06, 0x0C, 0x18, 0x30, 0x60, 0xC0,
    0x9D, 0x27, 0x4E, 0x9C, 0x25, 0x4A, 0x94, 0x35, 0x6A, 0xD4, 0xB5, 0x77, 0xEE, 0xC1, 0x9F, 0x23,
    0x46, 0x8C, 0x05, 0x0A, 0x14, 0x28, 0x50, 0xA0, 0x5D, 0xBA, 0x69, 0xD2, 0xB9, 0x6F, 0xDE, 0xA1,
    0x5F, 0xBE, 0x61, 0xC2, 0x99, 0x2F, 0x5E, 0xBC, 0x65, 0xCA, 0x89, 0x0F, 0x1E, 0x3C, 0x78, 0xF0,
    0xFD, 0xE7, 0xD3, 0xBB, 0x6B, 0xD6, 0xB1, 0x7F, 0xFE, 0xE1, 0xDF, 0xA3, 0x5B, 0xB6, 0x71, 0xE2,
    0xD9, 0xAF, 0x43, 0x86, 0x11, 0x22, 0x44, 0x88, 0x0D, 0x1A, 0x34, 0x68, 0xD0, 0xBD, 0x67, 0xCE,
    0x81, 0x1F, 0x3E, 0x7C, 0xF8, 0xED, 0xC7, 0x93, 0x3B, 0x76, 0xEC, 0xC5, 0x97, 0x33, 0x66, 0xCC,
    0x85, 0x17, 0x2E, 0x5C, 0xB8, 0x6D, 0xDA, 0xA9, 0x4F, 0x9E, 0x21, 0x42, 0x84, 0x15, 0x2A, 0x54,
    0xA8, 0x4D, 0x9A, 0x29, 0x52, 0xA4, 0x55, 0xAA, 0x49, 0x92, 0x39, 0x72, 0xE4, 0xD5, 0xB7, 0x73,
    0xE6, 0xD1, 0xBF, 0x63, 0xC6, 0x91, 0x3F, 0x7E, 0xFC, 0xE5, 0xD7, 0xB3, 0x7B, 0xF6, 0xF1, 0xFF,
    0xE3, 0xDB, 0xAB, 0x4B, 0x96, 0x31, 0x62, 0xC4, 0x95, 0x37, 0x6E, 0xDC, 0xA5, 0x57, 0xAE, 0x41,
    0x82, 0x19, 0x32, 0x64, 0xC8, 0x8D, 0x07, 0x0E, 0x1C, 0x38, 0x70, 0xE0, 0xDD, 0xA7, 0x53, 0xA6,
    0x51, 0xA2, 0x59, 0xB2, 0x79, 0xF2, 0xF9, 0xEF, 0xC3, 0x9B, 0x2B, 0x56, 0xAC, 0x45, 0x8A, 0x09,
    0x12, 0x24, 0x48, 0x90, 0x3D, 0x7A, 0xF4, 0xF5, 0xF7, 0xF3, 0xFB, 0xEB, 0xCB, 0x8B, 0x0B, 0x16,
    0x2C, 0x58, 0xB0, 0x7D, 0xFA, 0xE9, 0xCF, 0x83, 0x1B, 0x36, 0x6C, 0xD8, 0xAD, 0x47, 0x8E, 0x01,
    0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1D, 0x3A, 0x74, 0xE8, 0xCD, 0x87, 0x13, 0x26, 0x4C,
    0x98, 0x2D, 0x5A, 0xB4, 0x75, 0xEA, 0xC9, 0x8F, 0x03, 0x06, 0x0C, 0x18, 0x30, 0x60, 0xC0, 0x9D,
    0x27, 0x4E, 0x9C, 0x25, 0x4A, 0x94, 0x35, 0x6A, 0xD4, 0xB5, 0x77, 0xEE, 0xC1, 0x9F, 0x23, 0x46,
    0x8C, 0x05, 0x0A, 0x14, 0x28, 0x50, 0xA0, 0x5D, 0xBA, 0x69, 0xD2, 0xB9, 0x6F, 0xDE, 0xA1, 0x5F,
    0xBE, 0x61, 0xC2, 0x99, 0x2F, 0x5E, 0xBC, 0x65, 0xCA, 0x89, 0x0F, 0x1E, 0x3C, 0x78, 0xF0, 0xFD,
    0xE7, 0xD3, 0xBB, 0x6B, 0xD6, 0xB1, 0x7F, 0xFE, 0xE1, 0xDF, 0xA3, 0x5B, 0xB6, 0x71, 0xE2, 0xD9,
    0xAF, 0x43, 0x86, 0x11, 0x22, 0x44, 0x88, 0x0D, 0x1A, 0x34, 0x68, 0xD0, 0xBD, 0x67, 0xCE, 0x81,
    0x1F, 0x3E, 0x7C, 0xF8, 0xED, 0xC7, 0x93, 0x3B, 0x76, 0xEC, 0xC5, 0x97, 0x33, 0x66, 0xCC, 0x85,
    0x17, 0x2E, 0x5C, 0xB8, 0x6D, 0xDA, 0xA9, 0x4F, 0x9E, 0x21, 0x42, 0x84, 0x15, 0x2A, 0x54, 0xA8,
    0x4D, 0x9A, 0x29, 0x52, 0xA4, 0x55, 0xAA, 0x49, 0x92, 0x39, 0x72, 0xE4, 0xD5, 0xB7, 0x73, 0xE6,
    0xD1, 0xBF, 0x63, 0xC6, 0x91, 0x3F, 0x7E, 0xFC, 0xE5, 0xD7, 0xB3, 0x7B, 0xF6, 0xF1, 0xFF, 0xE3,
    0xDB, 0xAB, 0x4B, 0x96, 0x31, 0x62, 0xC4, 0x95, 0x37, 0x6E, 0xDC, 0xA5, 0x57, 0xAE, 0x41, 0x82,
    0x19, 0x32, 0x64, 0xC8, 0x8D, 0x07, 0x0E, 0x1C, 0x38, 0x70, 0xE0, 0xDD, 0xA7, 0x53, 0xA6, 0x51,
    0xA2, 0x59, 0xB2, 0x79, 0xF2, 0xF9, 0xEF, 0xC3, 0x9B, 0x2B, 0x56, 0xAC, 0x45, 0x8A, 0x09, 0x12,
    0x24, 0x48, 0x90, 0x3D, 0x7A, 0xF4, 0xF5, 0xF7, 0xF3, 0xFB, 0xEB, 0xCB, 0x8B, 0x0B, 0x16, 0x2C,
    0x58, 0xB0, 0x7D, 0xFA, 0xE9, 0xCF, 0x83, 0x1B, 0x36, 0x6C, 0xD8, 0xAD, 0x47, 0x8E
};

static const uint8_t gf_log[256] = {
    0x00, 0x00, 0x01, 0x19, 0x02, 0x32, 0x1A, 0xC6, 0x03, 0xDF, 0x33, 0xEE, 0x1B, 0x68, 0xC7, 0x4B,
    0x04, 0x64, 0xE0, 0x0E, 0x34, 0x8D, 0xEF, 0x81, 0x1C, 0xC1, 0x69, 0xF8, 0xC8, 0x08, 0x4C, 0x71,
    0x05, 0x8A, 0x65, 0x2F, 0xE1, 0x24, 0x0F, 0x21, 0x35, 0x93, 0x8E, 0xDA, 0xF0, 0x12, 0x82, 0x45,
    0x1D, 0xB5, 0xC2, 0x7D, 0x6A, 0x27, 0xF9, 0xB9, 0xC9, 0x9A, 0x09, 0x78, 0x4D, 0xE4, 0x72, 0xA6,
    0x06, 0xBF, 0x8B, 0x62, 0x66, 0xDD, 0x30, 0xFD, 0xE2, 0x98, 0x25, 0xB3, 0x10, 0x91, 0x22, 0x88,
    0x36, 0xD0, 0x94, 0xCE, 0x8F, 0x96, 0xDB, 0xBD, 0xF1, 0xD2, 0x13, 0x5C, 0x83, 0x38, 0x46, 0x40,
    0x1E, 0x42, 0xB6, 0xA3, 0xC3, 0x48, 0x7E, 0x6E, 0x6B, 0x3A, 0x28, 0x54, 0xFA, 0x85, 0xBA, 0x3D,
    0xCA, 0x5E, 0x9B, 0x9F, 0x0A, 0x15, 0x79, 0x2B, 0x4E, 0xD4, 0xE5, 0xAC, 0x73, 0xF3, 0xA7, 0x57,
    0x07, 0x70, 0xC0, 0xF7, 0x8C, 0x80, 0x63, 0x0D, 0x67, 0x4A, 0xDE, 0xED, 0x31, 0xC5, 0xFE, 0x18,
    0xE3, 0xA5, 0x99, 0x77, 0x26, 0xB8, 0xB4, 0x7C, 0x11, 0x44, 0x92, 0xD9, 0x23, 0x20, 0x89, 0x2E,
    0x37, 0x3F, 0xD1, 0x5B, 0x95, 0xBC, 0xCF, 0xCD, 0x90, 0x87, 0x97, 0xB2, 0xDC, 0xFC, 0xBE, 0x61,
    0xF2, 0x56, 0xD3, 0xAB, 0x14, 0x2A, 0x5D, 0x9E, 0x84, 0x3C, 0x39, 0x53, 0x47, 0x6D, 0x41, 0xA2,
    0x1F, 0x2D, 0x43, 0xD8, 0xB7, 0x7B, 0xA4, 0x76, 0xC4, 0x17, 0x49, 0xEC, 0x7F, 0x0C, 0x6F, 0xF6,
    0x6C, 0xA1, 0x3B, 0x52, 0x29, 0x9D, 0x55, 0xAA, 0xFB, 0x60, 0x86, 0xB1, 0xBB, 0xCC, 0x3E, 0x5A,
    0xCB, 0x59, 0x5F, 0xB0, 0x9C, 0xA9, 0xA0, 0x51, 0x0B, 0xF5, 0x16, 0xEB, 0x7A, 0x75, 0x2C, 0xD7,
    0x4F, 0xAE, 0xD5, 0xE9, 0xE6, 0xE7, 0xAD, 0xE8, 0x74, 0xD6, 0xF4, 0xEA, 0xA8, 0x50, 0x58, 0xAF
};

static uint8_t gf_mul(uint8_t a, uint8_t b)
{
    if (a == 0u || b == 0u) {
        return 0u;
    }
    return gf_exp[(uint16_t)gf_log[a] + (uint16_t)gf_log[b]];
}

static uint8_t gf_div(uint8_t a, uint8_t b)
{
    uint16_t idx;

    if (a == 0u) {
        return 0u;
    }
    idx = (uint16_t)((uint16_t)gf_log[a] + 255u - (uint16_t)gf_log[b]);
    if (idx >= 255u) {
        idx = (uint16_t)(idx - 255u);
    }
    return gf_exp[idx];
}

/* ------------------------------------------------------------------ */
/* Reed-Solomon codec.                                                 */
/* ------------------------------------------------------------------ */

/* Builds g(x) = product (x + alpha^i) for i = 0..parity_len-1,
 * ascending coefficients g[0..parity_len], leading coefficient 1. */
static void rs_make_generator(uint8_t parity_len, uint8_t *g)
{
    uint8_t next[17];
    uint8_t root;
    uint16_t i;
    uint16_t j;

    for (i = 0u; i <= 16u; i++) {
        g[i] = 0u;
    }
    g[0] = 1u;

    for (i = 0u; i < (uint16_t)parity_len; i++) {
        root = gf_exp[i];
        for (j = 0u; j <= (uint16_t)parity_len; j++) {
            next[j] = 0u;
        }
        for (j = 0u; j <= i; j++) {
            next[j + 1u] ^= g[j];
            next[j] ^= gf_mul(g[j], root);
        }
        for (j = 0u; j <= i + 1u; j++) {
            g[j] = next[j];
        }
    }
}

il2p_err_t il2p_rs_encode(const uint8_t *data, uint16_t data_len,
                          uint8_t *parity, uint8_t parity_len)
{
    uint8_t gen[17];
    uint8_t rem[16];
    uint16_t i;
    uint16_t j;
    uint16_t nroots;

    if (data == 0 || parity == 0) {
        return IL2P_ERR_ARG;
    }
    if (parity_len < 2u || parity_len > 16u || (parity_len & 1u) != 0u) {
        return IL2P_ERR_ARG;
    }
    nroots = (uint16_t)parity_len;
    if ((uint32_t)data_len + (uint32_t)nroots > 255u) {
        return IL2P_ERR_TOO_LARGE;
    }

    rs_make_generator(parity_len, gen);
    for (i = 0u; i < nroots; i++) {
        rem[i] = 0u;
    }

    for (i = 0u; i < data_len; i++) {
        uint8_t feedback = (uint8_t)(data[i] ^ rem[nroots - 1u]);

        for (j = nroots - 1u; j > 0u; j--) {
            rem[j] = rem[j - 1u];
        }
        rem[0] = 0u;

        if (feedback != 0u) {
            uint16_t lf = (uint16_t)gf_log[feedback];

            for (j = 0u; j < nroots; j++) {
                if (gen[j] != 0u) {
                    rem[j] ^= gf_exp[lf + (uint16_t)gf_log[gen[j]]];
                }
            }
        }
    }

    for (j = 0u; j < nroots; j++) {
        parity[j] = rem[nroots - 1u - j];
    }
    return IL2P_OK;
}

int il2p_rs_decode(uint8_t *codeword, uint16_t codeword_len,
                   uint8_t parity_len)
{
    uint8_t synd[16];
    uint8_t lambda[17];
    uint8_t prev[17];
    uint8_t saved[17];
    uint8_t omega[16];
    int error_index[16];
    int error_power[16];
    int n;
    int p;
    int i;
    int j;
    int step;
    int errors;
    int m;
    int found;
    int changed;
    uint8_t b;
    int clean = 1;

    if (codeword == 0) {
        return -1;
    }
    if (parity_len < 2u || parity_len > 16u || (parity_len & 1u) != 0u) {
        return -1;
    }
    n = (int)codeword_len;
    p = (int)parity_len;
    if (n <= p || n > 255) {
        return -1;
    }

    for (i = 0; i < p; i++) {
        uint8_t point = gf_exp[i];
        uint8_t s = 0u;

        for (j = 0; j < n; j++) {
            s = (uint8_t)(gf_mul(s, point) ^ codeword[j]);
        }
        synd[i] = s;
        if (s != 0u) {
            clean = 0;
        }
    }
    if (clean) {
        return 0;
    }

    for (i = 0; i <= p; i++) {
        lambda[i] = 0u;
        prev[i] = 0u;
        saved[i] = 0u;
    }
    lambda[0] = 1u;
    prev[0] = 1u;
    errors = 0;
    m = 1;
    b = 1u;

    for (step = 0; step < p; step++) {
        uint8_t delta = synd[step];

        for (i = 1; i <= errors; i++) {
            delta ^= gf_mul(lambda[i], synd[step - i]);
        }
        if (delta == 0u) {
            m++;
            continue;
        }

        for (i = 0; i <= p; i++) {
            saved[i] = lambda[i];
        }
        {
            uint8_t coef = gf_div(delta, b);

            for (i = 0; i + m <= p; i++) {
                lambda[i + m] ^= gf_mul(coef, prev[i]);
            }
        }
        if (2 * errors <= step) {
            errors = step + 1 - errors;
            for (i = 0; i <= p; i++) {
                prev[i] = saved[i];
            }
            b = delta;
            m = 1;
        } else {
            m++;
        }
    }

    if (errors <= 0 || 2 * errors > p) {
        return -1;
    }

    found = 0;
    for (step = 0; step < 255; step++) {
        uint8_t x = gf_exp[(255 - step) % 255];
        uint8_t acc = 0u;

        for (i = errors; i >= 0; i--) {
            acc = (uint8_t)(gf_mul(acc, x) ^ lambda[i]);
        }
        if (acc != 0u) {
            continue;
        }

        if (n - 1 - step < 0) {
            return -1;
        }
        if (found >= errors) {
            return -1;
        }
        error_index[found] = n - 1 - step;
        error_power[found] = step;
        found++;
    }
    if (found != errors) {
        return -1;
    }

    for (i = 0; i < p; i++) {
        omega[i] = 0u;
    }
    for (i = 0; i < p; i++) {
        if (synd[i] == 0u) {
            continue;
        }
        for (j = 0; j <= errors && i + j < p; j++) {
            omega[i + j] ^= gf_mul(synd[i], lambda[j]);
        }
    }

    changed = 0;
    for (j = 0; j < found; j++) {
        int deg = error_power[j];
        uint8_t xinv = gf_exp[(255 - deg) % 255];
        uint8_t num = 0u;
        uint8_t den = 0u;
        uint8_t xpow = 1u;
        uint8_t xinv2 = gf_mul(xinv, xinv);
        uint8_t magnitude;

        for (i = p - 1; i >= 0; i--) {
            num = (uint8_t)(gf_mul(num, xinv) ^ omega[i]);
        }
        for (i = 1; i <= errors; i += 2) {
            den ^= gf_mul(lambda[i], xpow);
            xpow = gf_mul(xpow, xinv2);
        }
        if (den == 0u) {
            return -1;
        }
        magnitude = gf_div(num, den);
        magnitude = gf_mul(magnitude, gf_exp[deg % 255]);
        if (magnitude != 0u) {
            changed++;
        }
        codeword[error_index[j]] ^= magnitude;
    }

    for (i = 0; i < p; i++) {
        uint8_t point = gf_exp[i];
        uint8_t s = 0u;

        for (j = 0; j < n; j++) {
            s = (uint8_t)(gf_mul(s, point) ^ codeword[j]);
        }
        if (s != 0u) {
            return -1;
        }
    }
    return changed;
}

/* ------------------------------------------------------------------ */
/* Scrambler, polynomial x^9 + x^4 + 1, Galois, MSB first.            */
/* ------------------------------------------------------------------ */

static uint8_t scramble_bit(uint8_t in_bit, uint16_t *state)
{
    uint16_t st = *state;
    uint8_t out_bit = (uint8_t)(((st >> 4) ^ st) & 1u);

    st = (uint16_t)(((((uint16_t)(in_bit ^ (uint8_t)st) & 1u) << 9) |
                     (st ^ ((st & 1u) << 4))) >> 1);
    *state = st;
    return out_bit;
}

void il2p_scramble_block(const uint8_t *in, uint8_t *out, uint16_t len)
{
    uint16_t state = 0x00Fu;
    uint16_t out_bit = 0u;
    uint16_t i;
    uint8_t out_byte = 0u;
    uint8_t skipping = 1u;
    uint8_t mask;

    if (in == 0 || out == 0 || len == 0u) {
        return;
    }

    for (i = 0u; i < len; i++) {
        uint8_t b = in[i];

        for (mask = 0x80u; mask != 0u; mask >>= 1) {
            uint8_t s = scramble_bit((uint8_t)((b & mask) ? 1u : 0u), &state);

            if (i == 0u && mask == 0x04u) {
                skipping = 0u;
            }
            if (!skipping) {
                if (s != 0u) {
                    out_byte |= (uint8_t)(0x80u >> (out_bit & 7u));
                }
                out_bit++;
                if ((out_bit & 7u) == 0u) {
                    out[(out_bit >> 3) - 1u] = out_byte;
                    out_byte = 0u;
                }
            }
        }
    }

    for (i = 0u; i < 5u; i++) {
        uint8_t s = scramble_bit(0u, &state);

        if (s != 0u) {
            out_byte |= (uint8_t)(0x80u >> (out_bit & 7u));
        }
        out_bit++;
        if ((out_bit & 7u) == 0u) {
            out[(out_bit >> 3) - 1u] = out_byte;
            out_byte = 0u;
        }
    }
}

void il2p_descramble_block(const uint8_t *in, uint8_t *out, uint16_t len)
{
    uint16_t state = 0x1F0u;
    uint16_t i;
    uint8_t mask;

    if (in == 0 || out == 0 || len == 0u) {
        return;
    }

    for (i = 0u; i < len; i++) {
        uint8_t b = in[i];
        uint8_t result = 0u;

        for (mask = 0x80u; mask != 0u; mask >>= 1) {
            uint8_t in_bit = (uint8_t)((b & mask) ? 1u : 0u);
            uint8_t out_bit = (uint8_t)((in_bit ^ (uint8_t)state) & 1u);

            state = (uint16_t)(((state >> 1) | ((uint16_t)in_bit << 8)) ^
                               ((uint16_t)in_bit << 3));
            if (out_bit != 0u) {
                result |= mask;
            }
        }
        out[i] = result;
    }
}

/* ------------------------------------------------------------------ */
/* Hamming(7,4) for CRC trailer.                                      */
/* ------------------------------------------------------------------ */

static const uint8_t hamming74_encode_table[16] = {
    0x00u, 0x71u, 0x62u, 0x13u, 0x54u, 0x25u, 0x36u, 0x47u,
    0x38u, 0x49u, 0x5Au, 0x2Bu, 0x6Cu, 0x1Du, 0x0Eu, 0x7Fu
};

static const uint8_t hamming74_decode_table[128] = {
    0x0u, 0x0u, 0x0u, 0x3u, 0x0u, 0x5u, 0xEu, 0x7u,
    0x0u, 0x9u, 0xEu, 0xBu, 0xEu, 0xDu, 0xEu, 0xEu,
    0x0u, 0x3u, 0x3u, 0x3u, 0x4u, 0xDu, 0x6u, 0x3u,
    0x8u, 0xDu, 0xAu, 0x3u, 0xDu, 0xDu, 0xEu, 0xDu,
    0x0u, 0x5u, 0x2u, 0xBu, 0x5u, 0x5u, 0x6u, 0x5u,
    0x8u, 0xBu, 0xBu, 0xBu, 0xCu, 0x5u, 0xEu, 0xBu,
    0x8u, 0x1u, 0x6u, 0x3u, 0x6u, 0x5u, 0x6u, 0x6u,
    0x8u, 0x8u, 0x8u, 0xBu, 0x8u, 0xDu, 0x6u, 0xFu,
    0x0u, 0x9u, 0x2u, 0x7u, 0x4u, 0x7u, 0x7u, 0x7u,
    0x9u, 0x9u, 0xAu, 0x9u, 0xCu, 0x9u, 0xEu, 0x7u,
    0x4u, 0x1u, 0xAu, 0x3u, 0x4u, 0x4u, 0x4u, 0x7u,
    0xAu, 0x9u, 0xAu, 0xAu, 0x4u, 0xDu, 0xAu, 0xFu,
    0x2u, 0x1u, 0x2u, 0x2u, 0xCu, 0x5u, 0x2u, 0x7u,
    0xCu, 0x9u, 0x2u, 0xBu, 0xCu, 0xCu, 0xCu, 0xFu,
    0x1u, 0x1u, 0x2u, 0x1u, 0x4u, 0x1u, 0x6u, 0xFu,
    0x8u, 0x1u, 0xAu, 0xFu, 0xCu, 0xFu, 0xFu, 0xFu
};

uint8_t il2p_hamming74_encode(uint8_t nibble)
{
    return hamming74_encode_table[nibble & 0x0Fu];
}

uint8_t il2p_hamming74_decode(uint8_t codeword)
{
    return (uint8_t)(hamming74_decode_table[codeword & 0x7Fu] & 0x0Fu);
}

/* ------------------------------------------------------------------ */
/* Header field helpers and Type 1 mapping.                           */
/* ------------------------------------------------------------------ */

static void header_set_field(uint8_t *header, uint8_t bit, uint8_t lsb_byte,
                             uint8_t width, uint16_t value)
{
    while (width > 0u) {
        if ((value & 1u) != 0u) {
            header[lsb_byte] |= (uint8_t)(1u << bit);
        }
        value = (uint16_t)(value >> 1);
        lsb_byte--;
        width--;
    }
}

static uint16_t header_get_field(const uint8_t *header, uint8_t bit,
                                 uint8_t lsb_byte, uint8_t width)
{
    uint16_t result = 0u;
    uint8_t idx;
    uint8_t start = (uint8_t)(lsb_byte - width + 1u);

    for (idx = start;; idx++) {
        result = (uint16_t)((result << 1) |
                            ((header[idx] >> bit) & 1u));
        if (idx == lsb_byte) {
            break;
        }
    }
    return result;
}

/* PID nibble to AX.25 PID. Nibble 2 is the canonical layer-3 value 0x20. */
static const uint8_t pid_nibble_to_ax25[16] = {
    0xF0u, 0xF0u, 0x20u, 0x01u, 0x06u, 0x07u, 0x08u, 0xF0u,
    0xF0u, 0xF0u, 0xF0u, 0xCCu, 0xCDu, 0xCEu, 0xCFu, 0xF0u
};

/* AX.25 U-frame control opcodes with P/F clear, indexed by 3-bit opcode. */
static const uint8_t u_opcode_to_control[8] = {
    0x2Fu, 0x43u, 0x0Fu, 0x63u, 0x87u, 0x03u, 0xAFu, 0xE3u
};

static uint8_t sixbit_from_address(uint8_t address_byte, uint8_t *out)
{
    uint8_t ch = (uint8_t)(address_byte >> 1);

    if ((address_byte & 1u) != 0u || ch < 0x20u || ch > 0x5Fu) {
        return 0u;
    }
    *out = (uint8_t)(ch - 0x20u);
    return 1u;
}

static uint8_t pid_to_nibble(uint8_t pid, uint8_t *nibble)
{
    switch (pid) {
    case 0x01u: *nibble = 0x3u; return 1u;
    case 0x06u: *nibble = 0x4u; return 1u;
    case 0x07u: *nibble = 0x5u; return 1u;
    case 0x08u: *nibble = 0x6u; return 1u;
    case 0xCCu: *nibble = 0xBu; return 1u;
    case 0xCDu: *nibble = 0xCu; return 1u;
    case 0xCEu: *nibble = 0xDu; return 1u;
    case 0xCFu: *nibble = 0xEu; return 1u;
    case 0xF0u: *nibble = 0xFu; return 1u;
    default:
        if ((pid & 0x30u) == 0x10u || (pid & 0x30u) == 0x20u) {
            *nibble = 0x2u;
            return 1u;
        }
        *nibble = 0u;
        return 0u;
    }
}

uint8_t il2p_header_encode_type0(uint16_t payload_count, uint8_t max_fec_bit,
                                 uint8_t header[IL2P_HEADER_BYTES])
{
    uint8_t i;

    if (header == 0 || payload_count == 0u ||
        payload_count > IL2P_MAX_PAYLOAD_BYTES) {
        return 0u;
    }
    for (i = 0u; i < IL2P_HEADER_BYTES; i++) {
        header[i] = 0u;
    }
    header_set_field(header, 7u, 0u, 1u, max_fec_bit ? 1u : 0u);
    header_set_field(header, 7u, 11u, 10u, payload_count);
    return 1u;
}

uint8_t il2p_header_encode_type1(const uint8_t *ax25, uint16_t ax25_len,
                                 uint8_t max_fec_bit,
                                 uint8_t header[IL2P_HEADER_BYTES],
                                 uint16_t *payload_offset)
{
    uint8_t i;
    uint8_t d;
    uint8_t s;
    uint8_t command;
    uint8_t control;
    uint8_t pf;
    uint8_t pit;
    uint16_t payload_count;
    int opcode = -1;

    if (ax25 == 0 || header == 0 || payload_offset == 0) {
        return 0u;
    }
    if (ax25_len < 15u || (ax25[6] & 0x01u) != 0u ||
        (ax25[13] & 0x01u) == 0u) {
        return 0u;
    }
    for (i = 0u; i < IL2P_HEADER_BYTES; i++) {
        header[i] = 0u;
    }

    for (i = 0u; i < 6u; i++) {
        if (!sixbit_from_address(ax25[i], &d) ||
            !sixbit_from_address(ax25[7u + i], &s)) {
            return 0u;
        }
        header[i] = d;
        header[6u + i] = s;
    }

    header[12] = (uint8_t)((((ax25[6] >> 1) & 0x0Fu) << 4) |
                           ((ax25[13] >> 1) & 0x0Fu));
    command = (uint8_t)(ax25[6] >> 7);
    control = ax25[14];
    pf = (uint8_t)((control >> 4) & 1u);

    if ((control & 0x01u) == 0u) {
        /* I frame. */
        if (ax25_len < 16u || !pid_to_nibble(ax25[15], &pit)) {
            return 0u;
        }
        header_set_field(header, 6u, 4u, 4u, pit);
        header_set_field(header, 6u, 11u, 7u,
                         (uint16_t)(((uint16_t)pf << 6) |
                                    ((uint16_t)(control >> 5) << 3) |
                                    ((control >> 1) & 7u)));
        *payload_offset = 16u;
    } else if ((control & 0x02u) == 0u) {
        /* S frame. */
        header_set_field(header, 6u, 11u, 7u,
                         (uint16_t)(((uint16_t)pf << 6) |
                                    ((uint16_t)(control >> 5) << 3) |
                                    ((uint16_t)command << 2) |
                                    ((control >> 2) & 3u)));
        *payload_offset = 15u;
    } else {
        /* U frame. */
        uint8_t masked = (uint8_t)(control & 0xEFu);

        for (i = 0u; i < 8u; i++) {
            if (u_opcode_to_control[i] == masked) {
                opcode = (int)i;
                break;
            }
        }
        if (opcode < 0) {
            return 0u;
        }
        if (opcode == 5) {
            /* UI carries a PID and sets the UI bit. */
            if (ax25_len < 16u || !pid_to_nibble(ax25[15], &pit)) {
                return 0u;
            }
            header_set_field(header, 6u, 0u, 1u, 1u);
            header_set_field(header, 6u, 4u, 4u, pit);
            *payload_offset = 16u;
        } else {
            header_set_field(header, 6u, 4u, 4u, 1u);
            *payload_offset = 15u;
        }
        header_set_field(header, 6u, 11u, 7u,
                         (uint16_t)(((uint16_t)pf << 6) |
                                    ((uint16_t)opcode << 3) |
                                    ((uint16_t)command << 2)));
    }

    if (ax25_len < *payload_offset) {
        return 0u;
    }
    payload_count = (uint16_t)(ax25_len - *payload_offset);
    if (payload_count > IL2P_MAX_PAYLOAD_BYTES) {
        return 0u;
    }

    header_set_field(header, 7u, 1u, 1u, 1u);
    header_set_field(header, 7u, 0u, 1u, max_fec_bit ? 1u : 0u);
    header_set_field(header, 7u, 11u, 10u, payload_count);
    return 1u;
}

uint8_t il2p_header_decode_type1(const uint8_t header[IL2P_HEADER_BYTES],
                                 uint8_t *ax25_header, uint16_t *out_len)
{
    uint16_t ui;
    uint16_t pid;
    uint16_t control;
    uint8_t pf;
    uint8_t command = 0u;
    uint8_t ax25_control;
    uint8_t ax25_pid = 0u;
    uint8_t has_pid = 0u;
    uint8_t dest_ssid;
    uint8_t src_ssid;
    uint8_t i;

    if (header == 0 || ax25_header == 0 || out_len == 0) {
        return 0u;
    }

    ui = header_get_field(header, 6u, 0u, 1u);
    pid = header_get_field(header, 6u, 4u, 4u);
    control = header_get_field(header, 6u, 11u, 7u);
    pf = (uint8_t)((control >> 6) & 1u);

    if (pid == 0u && ui == 0u) {
        /* S frame. */
        uint8_t nr = (uint8_t)((control >> 3) & 7u);
        uint8_t ss = (uint8_t)(control & 3u);

        command = (uint8_t)((control >> 2) & 1u);
        ax25_control = (uint8_t)((nr << 5) | (pf << 4) | (ss << 2) | 0x01u);
    } else if (pid == 1u && ui == 0u) {
        /* U frame without PID. */
        uint8_t opcode = (uint8_t)((control >> 3) & 7u);

        if (opcode == 5u) {
            return 0u;
        }
        command = (uint8_t)((control >> 2) & 1u);
        ax25_control = (uint8_t)(u_opcode_to_control[opcode] | (pf << 4));
    } else if (ui != 0u) {
        /* UI frame. */
        if (pid < 2u) {
            return 0u;
        }
        command = (uint8_t)((control >> 2) & 1u);
        ax25_control = (uint8_t)(0x03u | (pf << 4));
        ax25_pid = pid_nibble_to_ax25[pid];
        has_pid = 1u;
    } else {
        /* I frame: always a command. */
        uint8_t nr = (uint8_t)((control >> 3) & 7u);
        uint8_t ns = (uint8_t)(control & 7u);

        command = 1u;
        ax25_control = (uint8_t)((nr << 5) | (pf << 4) | (ns << 1));
        ax25_pid = pid_nibble_to_ax25[pid];
        has_pid = 1u;
    }

    for (i = 0u; i < 6u; i++) {
        uint8_t dch = (uint8_t)((header[i] & 0x3Fu) + 0x20u);
        uint8_t sch = (uint8_t)((header[6u + i] & 0x3Fu) + 0x20u);

        ax25_header[i] = (uint8_t)(dch << 1);
        ax25_header[7u + i] = (uint8_t)(sch << 1);
    }
    dest_ssid = (uint8_t)((header[12] >> 4) & 0x0Fu);
    src_ssid = (uint8_t)(header[12] & 0x0Fu);
    ax25_header[6] = (uint8_t)(((command != 0u) ? 0x80u : 0u) |
                               0x60u | (dest_ssid << 1));
    ax25_header[13] = (uint8_t)(((command == 0u) ? 0x80u : 0u) |
                                0x60u | (src_ssid << 1) | 0x01u);
    ax25_header[14] = ax25_control;
    if (has_pid != 0u) {
        ax25_header[15] = ax25_pid;
        *out_len = 16u;
    } else {
        *out_len = 15u;
    }
    return 1u;
}

il2p_err_t il2p_decode_header(const uint8_t *header_wire,
                              uint16_t header_wire_len,
                              uint8_t header_out[IL2P_HEADER_BYTES],
                              uint8_t *header_type,
                              uint16_t *payload_count)
{
    uint8_t block[IL2P_HEADER_WIRE_BYTES];
    uint16_t i;

    if (header_wire == 0 || header_out == 0 || header_type == 0 ||
        payload_count == 0) {
        return IL2P_ERR_ARG;
    }
    if (header_wire_len < IL2P_HEADER_WIRE_BYTES) {
        return IL2P_ERR_LENGTH;
    }
    for (i = 0u; i < IL2P_HEADER_WIRE_BYTES; i++) {
        block[i] = header_wire[i];
    }
    if (il2p_rs_decode(block, IL2P_HEADER_WIRE_BYTES, 2u) < 0) {
        return IL2P_ERR_RS;
    }
    il2p_descramble_block(block, header_out, IL2P_HEADER_BYTES);
    *header_type = (uint8_t)header_get_field(header_out, 7u, 1u, 1u);
    *payload_count = header_get_field(header_out, 7u, 11u, 10u);
    return IL2P_OK;
}

/* ------------------------------------------------------------------ */
/* Block layout.                                                      */
/* ------------------------------------------------------------------ */

uint8_t il2p_block_layout(uint16_t payload_count, il2p_layout_t *out)
{
    uint16_t blocks;
    uint16_t small;
    uint16_t large_count;

    if (out == 0 || payload_count > IL2P_MAX_PAYLOAD_BYTES) {
        return 0u;
    }
    out->payload_count = payload_count;
    if (payload_count == 0u) {
        out->block_count = 0u;
        out->small_size = 0u;
        out->large_size = 0u;
        out->large_count = 0u;
        out->small_count = 0u;
        out->wire_length = 0u;
        return 1u;
    }
    blocks = (uint16_t)((payload_count + IL2P_BLOCK_MAX_DATA_BYTES - 1u) /
                        IL2P_BLOCK_MAX_DATA_BYTES);
    small = (uint16_t)(payload_count / blocks);
    large_count = (uint16_t)(payload_count - blocks * small);
    out->block_count = blocks;
    out->small_size = small;
    out->large_size = (uint16_t)(small + 1u);
    out->large_count = large_count;
    out->small_count = (uint16_t)(blocks - large_count);
    out->wire_length = (uint16_t)(payload_count +
                                  blocks * IL2P_BLOCK_PARITY_BYTES);
    return 1u;
}

uint16_t il2p_wire_length(uint16_t payload_count)
{
    il2p_layout_t layout;

    if (!il2p_block_layout(payload_count, &layout)) {
        return 0u;
    }
    return (uint16_t)(IL2P_HEADER_WIRE_BYTES + layout.wire_length +
                      IL2P_TRAILER_BYTES);
}

/* ------------------------------------------------------------------ */
/* Encoder.                                                           */
/* ------------------------------------------------------------------ */

il2p_err_t il2p_encode_with_header(const uint8_t *ax25, uint16_t ax25_len,
                                   const uint8_t header[IL2P_HEADER_BYTES],
                                   uint16_t payload_offset,
                                   uint8_t *out_wire, uint16_t cap,
                                   uint16_t *out_len)
{
    il2p_layout_t layout;
    uint16_t payload_count;
    uint16_t total;
    uint16_t in_pos;
    uint16_t out_pos;
    uint16_t b;
    uint16_t crc;
    il2p_err_t err;

    if (ax25 == 0 || header == 0 || out_wire == 0 || out_len == 0) {
        return IL2P_ERR_ARG;
    }
    *out_len = 0u;
    if (payload_offset > ax25_len) {
        return IL2P_ERR_LENGTH;
    }
    payload_count = header_get_field(header, 7u, 11u, 10u);
    if (payload_count != (uint16_t)(ax25_len - payload_offset)) {
        return IL2P_ERR_LENGTH;
    }
    if (!il2p_block_layout(payload_count, &layout)) {
        return IL2P_ERR_TOO_LARGE;
    }
    total = (uint16_t)(IL2P_HEADER_WIRE_BYTES + layout.wire_length +
                       IL2P_TRAILER_BYTES);
    if (cap < total) {
        return IL2P_ERR_CAPACITY;
    }

    il2p_scramble_block(header, out_wire, IL2P_HEADER_BYTES);
    err = il2p_rs_encode(out_wire, IL2P_HEADER_BYTES,
                         out_wire + IL2P_HEADER_BYTES,
                         IL2P_HEADER_PARITY_BYTES);
    if (err != IL2P_OK) {
        return err;
    }

    out_pos = IL2P_HEADER_WIRE_BYTES;
    in_pos = payload_offset;
    for (b = 0u; b < layout.block_count; b++) {
        uint16_t size = (b < layout.large_count) ? layout.large_size
                                                  : layout.small_size;

        il2p_scramble_block(ax25 + in_pos, out_wire + out_pos, size);
        err = il2p_rs_encode(out_wire + out_pos, size,
                             out_wire + out_pos + size,
                             IL2P_BLOCK_PARITY_BYTES);
        if (err != IL2P_OK) {
            return err;
        }
        in_pos = (uint16_t)(in_pos + size);
        out_pos = (uint16_t)(out_pos + size + IL2P_BLOCK_PARITY_BYTES);
    }

    crc = ax25_fcs(ax25, ax25_len);
    out_wire[out_pos++] = il2p_hamming74_encode((uint8_t)((crc >> 12) & 0x0Fu));
    out_wire[out_pos++] = il2p_hamming74_encode((uint8_t)((crc >> 8) & 0x0Fu));
    out_wire[out_pos++] = il2p_hamming74_encode((uint8_t)((crc >> 4) & 0x0Fu));
    out_wire[out_pos++] = il2p_hamming74_encode((uint8_t)(crc & 0x0Fu));

    *out_len = out_pos;
    return IL2P_OK;
}

il2p_err_t il2p_encode_frame(const uint8_t *ax25, uint16_t ax25_len,
                             uint8_t *out_wire, uint16_t cap,
                             uint16_t *out_len)
{
    uint8_t header[IL2P_HEADER_BYTES];

    if (ax25 == 0 || out_wire == 0 || out_len == 0) {
        return IL2P_ERR_ARG;
    }
    *out_len = 0u;
    if (ax25_len == 0u) {
        return IL2P_ERR_EMPTY;
    }
    if (ax25_len > IL2P_MAX_FRAME_BYTES ||
        ax25_len > IL2P_MAX_PAYLOAD_BYTES) {
        return IL2P_ERR_TOO_LARGE;
    }
    if (!il2p_header_encode_type0(ax25_len, 1u, header)) {
        return IL2P_ERR_TOO_LARGE;
    }
    return il2p_encode_with_header(ax25, ax25_len, header, 0u,
                                   out_wire, cap, out_len);
}

/* ------------------------------------------------------------------ */
/* Whole-frame decoder.                                               */
/* ------------------------------------------------------------------ */

il2p_err_t il2p_decode_wire(const uint8_t *wire, uint16_t wire_len,
                            uint8_t *ax25_out, uint16_t cap,
                            uint16_t *out_len)
{
    uint8_t header[IL2P_HEADER_BYTES];
    uint8_t header_type = 0u;
    uint16_t payload_count = 0u;
    il2p_layout_t layout;
    uint16_t expected_wire;
    uint16_t frame_len;
    uint16_t frame_pos;
    uint16_t in_pos;
    uint16_t b;
    uint16_t i;
    uint16_t crc_rx;
    uint16_t crc_calc;
    il2p_err_t err;

    if (wire == 0 || ax25_out == 0 || out_len == 0) {
        return IL2P_ERR_ARG;
    }
    *out_len = 0u;

    err = il2p_decode_header(wire, wire_len, header, &header_type,
                             &payload_count);
    if (err != IL2P_OK) {
        return err;
    }
    if (!il2p_block_layout(payload_count, &layout)) {
        return IL2P_ERR_TOO_LARGE;
    }
    expected_wire = (uint16_t)(IL2P_HEADER_WIRE_BYTES + layout.wire_length +
                               IL2P_TRAILER_BYTES);
    if (wire_len != expected_wire) {
        return IL2P_ERR_LENGTH;
    }

    if (header_type == 0u) {
        if (payload_count == 0u) {
            return IL2P_ERR_HEADER;
        }
        frame_len = payload_count;
        if (frame_len > IL2P_MAX_FRAME_BYTES) {
            return IL2P_ERR_TOO_LARGE;
        }
        if (frame_len > cap) {
            return IL2P_ERR_CAPACITY;
        }
        frame_pos = 0u;
    } else {
        uint8_t tmp_header[16];
        uint16_t hdr_len = 0u;

        if (!il2p_header_decode_type1(header, tmp_header, &hdr_len)) {
            return IL2P_ERR_TYPE1;
        }
        frame_len = (uint16_t)(hdr_len + payload_count);
        if (frame_len > IL2P_MAX_FRAME_BYTES) {
            return IL2P_ERR_TOO_LARGE;
        }
        if (frame_len > cap) {
            return IL2P_ERR_CAPACITY;
        }
        for (i = 0u; i < hdr_len; i++) {
            ax25_out[i] = tmp_header[i];
        }
        frame_pos = hdr_len;
    }

    in_pos = IL2P_HEADER_WIRE_BYTES;
    for (b = 0u; b < layout.block_count; b++) {
        uint8_t codeword[IL2P_BLOCK_MAX_WIRE_BYTES];
        uint16_t size = (b < layout.large_count) ? layout.large_size
                                                  : layout.small_size;
        uint16_t wire_size = (uint16_t)(size + IL2P_BLOCK_PARITY_BYTES);

        for (i = 0u; i < wire_size; i++) {
            codeword[i] = wire[in_pos + i];
        }
        if (il2p_rs_decode(codeword, wire_size,
                           IL2P_BLOCK_PARITY_BYTES) < 0) {
            return IL2P_ERR_RS;
        }
        il2p_descramble_block(codeword, ax25_out + frame_pos, size);
        in_pos = (uint16_t)(in_pos + wire_size);
        frame_pos = (uint16_t)(frame_pos + size);
    }

    if ((uint16_t)(in_pos + IL2P_TRAILER_BYTES) != wire_len) {
        return IL2P_ERR_LENGTH;
    }
    crc_rx = (uint16_t)(((uint16_t)il2p_hamming74_decode(wire[in_pos]) << 12) |
                        ((uint16_t)il2p_hamming74_decode(wire[in_pos + 1u]) << 8) |
                        ((uint16_t)il2p_hamming74_decode(wire[in_pos + 2u]) << 4) |
                        (uint16_t)il2p_hamming74_decode(wire[in_pos + 3u]));
    crc_calc = ax25_fcs(ax25_out, frame_len);
    if (crc_rx != crc_calc) {
        return IL2P_ERR_CRC;
    }
    *out_len = frame_len;
    return IL2P_OK;
}

/* ------------------------------------------------------------------ */
/* Streaming bit-level deframer.                                      */
/* ------------------------------------------------------------------ */

enum {
    IL2P_DF_HUNT = 0,
    IL2P_DF_HEADER = 1,
    IL2P_DF_PAYLOAD = 2,
    IL2P_DF_TRAILER = 3
};

enum {
    IL2P_REJECT_FORMAT = 0,
    IL2P_REJECT_RS = 1,
    IL2P_REJECT_CRC = 2
};

static uint8_t il2p_popcount24(uint32_t v)
{
    uint8_t count = 0u;

    v &= 0xFFFFFFUL;
    while (v != 0u) {
        v &= (v - 1u);
        count++;
    }
    return count;
}

static void deframer_reject(il2p_deframer_t *st, uint8_t kind)
{
    if (kind == IL2P_REJECT_RS) {
        st->rs_failures++;
    } else if (kind == IL2P_REJECT_CRC) {
        st->crc_failures++;
    } else {
        st->format_failures++;
    }
    st->state = IL2P_DF_HUNT;
    st->invert = 0u;
    st->warmup = 23u;
    st->bit_count = 0u;
    st->byte_shift = 0u;
    st->sync_shift = 0u;
    st->wire_len = 0u;
}

static void deframer_process_header(il2p_deframer_t *st)
{
    uint8_t header[IL2P_HEADER_BYTES];
    uint8_t header_type = 0u;
    uint16_t payload_count = 0u;
    il2p_layout_t layout;
    il2p_err_t err;
    uint16_t i;

    err = il2p_decode_header(st->codeword, IL2P_HEADER_WIRE_BYTES,
                             header, &header_type, &payload_count);
    if (err == IL2P_ERR_RS) {
        deframer_reject(st, IL2P_REJECT_RS);
        return;
    }
    if (err != IL2P_OK) {
        deframer_reject(st, IL2P_REJECT_FORMAT);
        return;
    }
    if (!il2p_block_layout(payload_count, &layout)) {
        deframer_reject(st, IL2P_REJECT_FORMAT);
        return;
    }

    st->payload_count = payload_count;
    if (header_type == 0u) {
        if (payload_count == 0u || payload_count > IL2P_MAX_FRAME_BYTES) {
            deframer_reject(st, IL2P_REJECT_FORMAT);
            return;
        }
        st->expected_frame_len = payload_count;
        st->payload_pos = 0u;
    } else {
        uint8_t tmp_header[16];
        uint16_t hdr_len = 0u;
        uint16_t total;

        if (!il2p_header_decode_type1(header, tmp_header, &hdr_len)) {
            deframer_reject(st, IL2P_REJECT_FORMAT);
            return;
        }
        total = (uint16_t)(hdr_len + payload_count);
        if (total > IL2P_MAX_FRAME_BYTES) {
            deframer_reject(st, IL2P_REJECT_FORMAT);
            return;
        }
        for (i = 0u; i < hdr_len; i++) {
            st->frame[i] = tmp_header[i];
        }
        st->expected_frame_len = total;
        st->payload_pos = hdr_len;
    }

    st->block_count = layout.block_count;
    st->small_size = layout.small_size;
    st->large_size = layout.large_size;
    st->large_count = layout.large_count;
    st->block_index = 0u;
    st->wire_len = 0u;

    if (layout.block_count == 0u) {
        st->state = IL2P_DF_TRAILER;
        st->codeword_len = IL2P_TRAILER_BYTES;
    } else {
        uint16_t size = (st->large_count > 0u) ? st->large_size
                                                : st->small_size;

        st->state = IL2P_DF_PAYLOAD;
        st->codeword_len = (uint16_t)(size + IL2P_BLOCK_PARITY_BYTES);
    }
}

static void deframer_process_payload(il2p_deframer_t *st)
{
    uint16_t size = (uint16_t)(st->codeword_len - IL2P_BLOCK_PARITY_BYTES);

    if ((uint32_t)st->payload_pos + (uint32_t)size >
        (uint32_t)st->expected_frame_len) {
        deframer_reject(st, IL2P_REJECT_FORMAT);
        return;
    }
    if (il2p_rs_decode(st->codeword, st->codeword_len,
                       IL2P_BLOCK_PARITY_BYTES) < 0) {
        deframer_reject(st, IL2P_REJECT_RS);
        return;
    }
    il2p_descramble_block(st->codeword, st->frame + st->payload_pos, size);
    st->payload_pos = (uint16_t)(st->payload_pos + size);
    st->block_index++;
    st->wire_len = 0u;

    if (st->block_index < st->block_count) {
        uint16_t next_size = (st->block_index < st->large_count)
                                 ? st->large_size : st->small_size;

        st->codeword_len = (uint16_t)(next_size +
                                      IL2P_BLOCK_PARITY_BYTES);
    } else {
        st->state = IL2P_DF_TRAILER;
        st->codeword_len = IL2P_TRAILER_BYTES;
    }
}

static void deframer_process_trailer(il2p_deframer_t *st)
{
    uint16_t crc_rx;
    uint16_t crc_calc;

    crc_rx = (uint16_t)(((uint16_t)il2p_hamming74_decode(st->codeword[0]) << 12) |
                        ((uint16_t)il2p_hamming74_decode(st->codeword[1]) << 8) |
                        ((uint16_t)il2p_hamming74_decode(st->codeword[2]) << 4) |
                        (uint16_t)il2p_hamming74_decode(st->codeword[3]));
    crc_calc = ax25_fcs(st->frame, st->expected_frame_len);
    if (crc_rx != crc_calc) {
        deframer_reject(st, IL2P_REJECT_CRC);
        return;
    }

    st->frame_len = st->expected_frame_len;
    st->frame_ready = 1u;
    st->frames_ok++;
    st->state = IL2P_DF_HUNT;
    st->invert = 0u;
    st->warmup = 23u;
    st->bit_count = 0u;
    st->byte_shift = 0u;
    st->sync_shift = 0u;
    st->wire_len = 0u;
    if (st->callback != 0) {
        st->callback(st->user, st->frame, st->frame_len);
    }
}

void il2p_deframer_init(il2p_deframer_t *st, il2p_frame_cb_t callback,
                        void *user)
{
    if (st == 0) {
        return;
    }
    memset(st, 0, sizeof(*st));
    st->callback = callback;
    st->user = user;
    il2p_deframer_reset(st);
}

void il2p_deframer_reset(il2p_deframer_t *st)
{
    if (st == 0) {
        return;
    }
    st->state = IL2P_DF_HUNT;
    st->invert = 0u;
    st->warmup = 23u;
    st->bit_count = 0u;
    st->byte_shift = 0u;
    st->sync_shift = 0u;
    st->payload_count = 0u;
    st->expected_frame_len = 0u;
    st->payload_pos = 0u;
    st->wire_len = 0u;
    st->codeword_len = 0u;
    st->block_count = 0u;
    st->block_index = 0u;
    st->small_size = 0u;
    st->large_size = 0u;
    st->large_count = 0u;
    st->frame_len = 0u;
    st->frame_ready = 0u;
}

void il2p_deframer_push_bit(il2p_deframer_t *st, uint8_t bit)
{
    uint8_t raw;

    if (st == 0) {
        return;
    }
    raw = (uint8_t)(bit & 1u);

    if (st->state == IL2P_DF_HUNT) {
        uint32_t inverted_sync = (uint32_t)(IL2P_SYNC_WORD ^ 0xFFFFFFUL);

        st->sync_shift = ((st->sync_shift << 1) | raw) & 0xFFFFFFUL;
        if (st->warmup > 0u) {
            st->warmup--;
            return;
        }
        if (il2p_popcount24(st->sync_shift ^ (uint32_t)IL2P_SYNC_WORD) <= 1u) {
            st->invert = 0u;
        } else if (il2p_popcount24(st->sync_shift ^ inverted_sync) <= 1u) {
            st->invert = 1u;
        } else {
            return;
        }
        st->state = IL2P_DF_HEADER;
        st->bit_count = 0u;
        st->byte_shift = 0u;
        st->wire_len = 0u;
        st->codeword_len = IL2P_HEADER_WIRE_BYTES;
        st->frame_ready = 0u;
        return;
    }

    raw ^= st->invert;
    st->byte_shift = (uint8_t)((st->byte_shift << 1) | raw);
    st->bit_count++;
    if (st->bit_count < 8u) {
        return;
    }
    st->bit_count = 0u;
    if (st->wire_len >= IL2P_BLOCK_MAX_WIRE_BYTES) {
        deframer_reject(st, IL2P_REJECT_FORMAT);
        return;
    }
    st->codeword[st->wire_len] = st->byte_shift;
    st->wire_len++;
    st->byte_shift = 0u;

    if (st->state == IL2P_DF_HEADER) {
        if (st->wire_len < IL2P_HEADER_WIRE_BYTES) {
            return;
        }
        deframer_process_header(st);
    } else if (st->state == IL2P_DF_PAYLOAD) {
        if (st->wire_len < st->codeword_len) {
            return;
        }
        deframer_process_payload(st);
    } else {
        if (st->wire_len < IL2P_TRAILER_BYTES) {
            return;
        }
        deframer_process_trailer(st);
    }
}

void il2p_deframer_push_bytes(il2p_deframer_t *st, const uint8_t *data,
                              uint16_t len)
{
    uint16_t i;
    uint8_t mask;

    if (st == 0 || data == 0) {
        return;
    }
    for (i = 0u; i < len; i++) {
        uint8_t b = data[i];

        for (mask = 0x80u; mask != 0u; mask >>= 1) {
            il2p_deframer_push_bit(st, (uint8_t)((b & mask) ? 1u : 0u));
        }
    }
}
