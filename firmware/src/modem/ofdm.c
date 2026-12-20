#include "modem/ofdm.h"
#include "modem/il2p.h"

#include <string.h>

#include "ofdm_tables.inc"

#define OFDM_TX_BIN_AMP 32767
#define OFDM_TX_GAIN_SHIFT 3
#define OFDM_HEADER_VERSION 1u
#define OFDM_HEADER_FORMAT 0u
#define OFDM_TAG0 0xA5u
#define OFDM_TAG1 0x5Au
#define OFDM_MAX_PAYLOAD_SYMBOLS 128u

/* Shared scratch for the non-reentrant firmware/main-loop path; avoids
 * multi-kilobyte stack arrays on the dsPIC. */
static int16_t ofdm_tx_fft_re[OFDM_FFT_SIZE];
static int16_t ofdm_tx_fft_im[OFDM_FFT_SIZE];
static uint8_t ofdm_prepare_raw[OFDM_MAX_HOST_FRAME];

const uint8_t ofdm_training_bits[OFDM_HEADER_BYTES] = {
    0x6Du, 0xB6u, 0xDBu, 0x6Du, 0xB6u, 0xDBu, 0x6Du
};

static uint16_t crc16_x25(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xFFFFu;
    uint16_t i;
    uint8_t bit;

    for (i = 0u; i < len; i++) {
        crc ^= (uint16_t)data[i];
        for (bit = 0u; bit < 8u; bit++) {
            if ((crc & 1u) != 0u) {
                crc = (uint16_t)((crc >> 1) ^ 0x8408u);
            } else {
                crc = (uint16_t)(crc >> 1);
            }
        }
    }
    return (uint16_t)(crc ^ 0xFFFFu);
}

static int16_t sat16(int32_t v)
{
    if (v > 32767) {
        return 32767;
    }
    if (v < -32768) {
        return -32768;
    }
    return (int16_t)v;
}

static int16_t half_round(int32_t v)
{
    if (v >= 0) {
        return (int16_t)((v + 1) >> 1);
    }
    return (int16_t)((v - 1) >> 1);
}

static uint8_t bit_get(const uint8_t *bytes, uint16_t bit)
{
    return (uint8_t)((bytes[bit >> 3] >> (7u - (bit & 7u))) & 1u);
}

static void bit_put(uint8_t *bytes, uint16_t bit, uint8_t value)
{
    if (value != 0u) {
        bytes[bit >> 3] |= (uint8_t)(1u << (7u - (bit & 7u)));
    } else {
        bytes[bit >> 3] &= (uint8_t)~(1u << (7u - (bit & 7u)));
    }
}

void ofdm_fft512(int16_t *re, int16_t *im, int inverse)
{
    uint16_t i;
    uint16_t j = 0u;
    uint16_t len;
    uint16_t half;
    uint16_t step;
    uint16_t start;

    for (i = 1u; i < OFDM_FFT_SIZE; i++) {
        uint16_t bit = OFDM_FFT_SIZE >> 1;
        while ((j & bit) != 0u) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if (i < j) {
            int16_t t = re[i];
            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }

    for (len = 2u; len <= OFDM_FFT_SIZE; len <<= 1) {
        half = (uint16_t)(len >> 1);
        step = (uint16_t)(OFDM_FFT_SIZE / len);
        for (start = 0u; start < OFDM_FFT_SIZE; start = (uint16_t)(start + len)) {
            for (i = 0u; i < half; i++) {
                uint16_t idx = (uint16_t)(i * step);
                int32_t wr = ofdm_twiddle_re[idx];
                int32_t wi = inverse ? -ofdm_twiddle_im[idx] : ofdm_twiddle_im[idx];
                int32_t vr = re[start + i + half];
                int32_t vi = im[start + i + half];
                int32_t tr = (vr * wr - vi * wi + 16384) >> 15;
                int32_t ti = (vr * wi + vi * wr + 16384) >> 15;
                int32_t ur = re[start + i];
                int32_t ui = im[start + i];
                re[start + i] = half_round(ur + tr);
                im[start + i] = half_round(ui + ti);
                re[start + i + half] = half_round(ur - tr);
                im[start + i + half] = half_round(ui - ti);
            }
        }
    }
}

void ofdm_tx_symbol(const uint8_t bits[OFDM_HEADER_BYTES],
                    int16_t out[OFDM_SYMBOL_SAMPLES])
{
    uint16_t i;
    uint16_t k;

    memset(ofdm_tx_fft_re, 0, sizeof(ofdm_tx_fft_re));
    memset(ofdm_tx_fft_im, 0, sizeof(ofdm_tx_fft_im));
    for (k = 0u; k < OFDM_CARRIERS; k++) {
        uint16_t bin = (uint16_t)(OFDM_FIRST_BIN + k);
        int16_t value = bit_get(bits, k) ? (int16_t)-OFDM_TX_BIN_AMP : (int16_t)OFDM_TX_BIN_AMP;
        ofdm_tx_fft_re[bin] = value;
        ofdm_tx_fft_re[OFDM_FFT_SIZE - bin] = value;
    }
    ofdm_fft512(ofdm_tx_fft_re, ofdm_tx_fft_im, 1);
    for (i = 0u; i < OFDM_CP_SAMPLES; i++) {
        out[i] = sat16((int32_t)ofdm_tx_fft_re[OFDM_FFT_SIZE - OFDM_CP_SAMPLES + i] << OFDM_TX_GAIN_SHIFT);
    }
    for (i = 0u; i < OFDM_FFT_SIZE; i++) {
        out[OFDM_CP_SAMPLES + i] = sat16((int32_t)ofdm_tx_fft_re[i] << OFDM_TX_GAIN_SHIFT);
    }
}

void ofdm_rx_fft(const int16_t samples[OFDM_SYMBOL_SAMPLES],
                 int16_t re[OFDM_FFT_SIZE], int16_t im[OFDM_FFT_SIZE])
{
    uint16_t i;

    for (i = 0u; i < OFDM_FFT_SIZE; i++) {
        re[i] = samples[OFDM_CP_SAMPLES + i];
        im[i] = 0;
    }
    ofdm_fft512(re, im, 0);
}

static void build_header(uint16_t wire_len, uint8_t header[OFDM_HEADER_BYTES])
{
    uint8_t crc[2];
    uint16_t c;

    memset(header, 0, OFDM_HEADER_BYTES);
    header[0] = (uint8_t)((OFDM_HEADER_VERSION << 6) | OFDM_HEADER_FORMAT);
    header[1] = (uint8_t)(wire_len >> 8);
    header[2] = (uint8_t)(wire_len & 0xFFu);
    c = crc16_x25(header, 3u);
    crc[0] = (uint8_t)(c & 0xFFu);
    crc[1] = (uint8_t)(c >> 8);
    header[3] = crc[0];
    header[4] = crc[1];
    header[5] = OFDM_TAG0;
    header[6] = OFDM_TAG1;
}

static int parse_header(const uint8_t header[OFDM_HEADER_BYTES], uint16_t *wire_len)
{
    uint16_t c;
    uint16_t want;

    if (header[0] != (uint8_t)((OFDM_HEADER_VERSION << 6) | OFDM_HEADER_FORMAT)
        || header[5] != OFDM_TAG0 || header[6] != OFDM_TAG1) {
        return -1;
    }
    c = crc16_x25(header, 3u);
    want = (uint16_t)((uint16_t)header[3] | ((uint16_t)header[4] << 8));
    if (c != want) {
        return -1;
    }
    *wire_len = (uint16_t)(((uint16_t)header[1] << 8) | header[2]);
    if (*wire_len == 0u || *wire_len > OFDM_MAX_RAW_WIRE) {
        return -1;
    }
    return 0;
}

int ofdm_prepare_host_frame(const uint8_t *protocol,
                            const uint8_t *to, uint8_t to_len,
                            const uint8_t *from, uint8_t from_len,
                            const uint8_t *datagram, uint16_t datagram_len,
                            uint8_t header[OFDM_HEADER_BYTES],
                            uint8_t *wire_out, uint16_t wire_cap,
                            uint16_t *wire_len)
{
    uint8_t *raw = ofdm_prepare_raw;
    uint16_t raw_len;
    uint16_t pos;
    uint16_t wl = 0u;

    if (protocol == NULL || header == NULL || wire_out == NULL || wire_len == NULL
        || to_len > 32u || from_len > 32u || datagram_len == 0u
        || (to_len > 0u && to == NULL) || (from_len > 0u && from == NULL)
        || datagram == NULL) {
        return -1;
    }
    raw_len = (uint16_t)(1u + 1u + to_len + 1u + from_len + 2u + datagram_len);
    if (raw_len > OFDM_MAX_HOST_FRAME) {
        return -1;
    }
    raw[0] = *protocol;
    raw[1] = to_len;
    if (to_len > 0u) {
        memcpy(&raw[2], to, to_len);
    }
    raw[2u + to_len] = from_len;
    if (from_len > 0u) {
        memcpy(&raw[3u + to_len], from, from_len);
    }
    pos = (uint16_t)(3u + to_len + from_len);
    raw[pos] = (uint8_t)(datagram_len >> 8);
    raw[pos + 1u] = (uint8_t)(datagram_len & 0xFFu);
    memcpy(&raw[pos + 2u], datagram, datagram_len);
    if (il2p_encode_frame(raw, raw_len, wire_out, wire_cap, &wl) != IL2P_OK) {
        return -1;
    }
    build_header(wl, header);
    *wire_len = wl;
    return 0;
}

uint16_t ofdm_payload_symbols(uint16_t wire_bytes)
{
    uint32_t bits;
    uint32_t symbols;

    if (wire_bytes == 0u || wire_bytes > OFDM_MAX_RAW_WIRE) {
        return 0u;
    }
    bits = (uint32_t)wire_bytes * 8ul;
    symbols = (bits + OFDM_BITS_PER_SYMBOL - 1ul) / OFDM_BITS_PER_SYMBOL;
    if (symbols > OFDM_MAX_PAYLOAD_SYMBOLS) {
        return 0u;
    }
    return (uint16_t)symbols;
}

void ofdm_make_payload_symbol(const uint8_t *wire, uint16_t wire_len,
                              uint16_t symbol_index,
                              uint8_t bits[OFDM_HEADER_BYTES])
{
    uint16_t k;
    uint16_t payload_bits = (uint16_t)(wire_len * 8u);

    memset(bits, 0, OFDM_HEADER_BYTES);
    if (wire == NULL) {
        return;
    }
    for (k = 0u; k < OFDM_BITS_PER_SYMBOL; k++) {
        uint32_t bitpos = (uint32_t)symbol_index * OFDM_BITS_PER_SYMBOL + k;
        if (bitpos < payload_bits) {
            bit_put(bits, k, bit_get(wire, (uint16_t)bitpos));
        }
    }
}

uint32_t ofdm_burst_samples(uint16_t wire_bytes)
{
    uint32_t bits;
    uint32_t payload_symbols;

    if (wire_bytes == 0u || wire_bytes > OFDM_MAX_RAW_WIRE) {
        return 0ul;
    }
    bits = (uint32_t)wire_bytes * 8ul;
    payload_symbols = (bits + OFDM_BITS_PER_SYMBOL - 1ul) / OFDM_BITS_PER_SYMBOL;
    if (payload_symbols > OFDM_MAX_PAYLOAD_SYMBOLS) {
        return 0ul;
    }
    return (OFDM_TRAINING_SYMBOLS + OFDM_HEADER_SYMBOLS + payload_symbols)
           * OFDM_SYMBOL_SAMPLES;
}

int ofdm_encode_burst(const uint8_t *protocol,
                      const uint8_t *to, uint8_t to_len,
                      const uint8_t *from, uint8_t from_len,
                      const uint8_t *datagram, uint16_t datagram_len,
                      int16_t *out, uint32_t cap, uint32_t *out_samples)
{
    uint8_t wire[OFDM_MAX_RAW_WIRE];
    uint8_t header[OFDM_HEADER_BYTES];
    uint8_t bits[OFDM_HEADER_BYTES];
    uint16_t wire_len = 0u;
    uint32_t total;
    uint32_t at = 0ul;
    uint16_t symbols;
    uint16_t s;

    if (out == NULL || out_samples == NULL) {
        return -1;
    }
    if (ofdm_prepare_host_frame(protocol, to, to_len, from, from_len,
                                datagram, datagram_len, header,
                                wire, sizeof(wire), &wire_len) != 0) {
        return -1;
    }
    total = ofdm_burst_samples(wire_len);
    if (total == 0ul || total > cap) {
        return -1;
    }
    ofdm_tx_symbol(ofdm_training_bits, &out[at]);
    at += OFDM_SYMBOL_SAMPLES;
    ofdm_tx_symbol(ofdm_training_bits, &out[at]);
    at += OFDM_SYMBOL_SAMPLES;
    ofdm_tx_symbol(header, &out[at]);
    at += OFDM_SYMBOL_SAMPLES;
    ofdm_tx_symbol(header, &out[at]);
    at += OFDM_SYMBOL_SAMPLES;

    symbols = ofdm_payload_symbols(wire_len);
    for (s = 0u; s < symbols; s++) {
        ofdm_make_payload_symbol(wire, wire_len, s, bits);
        ofdm_tx_symbol(bits, &out[at]);
        at += OFDM_SYMBOL_SAMPLES;
    }
    *out_samples = total;
    return 0;
}

static void equalize_bits(const int16_t y_re[OFDM_FFT_SIZE],
                          const int16_t y_im[OFDM_FFT_SIZE],
                          const int16_t h_re[OFDM_FFT_SIZE],
                          const int16_t h_im[OFDM_FFT_SIZE],
                          uint8_t out_bits[OFDM_HEADER_BYTES])
{
    uint16_t k;
    memset(out_bits, 0, OFDM_HEADER_BYTES);
    for (k = 0u; k < OFDM_CARRIERS; k++) {
        uint16_t bin = (uint16_t)(OFDM_FIRST_BIN + k);
        int32_t product = (int32_t)y_re[bin] * h_re[bin] + (int32_t)y_im[bin] * h_im[bin];
        bit_put(out_bits, k, product < 0 ? 1u : 0u);
    }
}

static int32_t cp_score(const int16_t *x, uint32_t at)
{
    int64_t corr = 0;
    int64_t e1 = 0;
    int64_t e2 = 0;
    uint16_t i;

    for (i = 0u; i < OFDM_CP_SAMPLES; i++) {
        int32_t a = x[at + i];
        int32_t b = x[at + OFDM_FFT_SIZE + i];
        corr += (int64_t)a * b;
        e1 += (int64_t)a * a;
        e2 += (int64_t)b * b;
    }
    if (e1 == 0 || e2 == 0) {
        return 0;
    }
    /* Normalised score 0..32767, positive correlation only. */
    if (corr <= 0) {
        return 0;
    }
    return (int32_t)((corr * 32767) / ((e1 + e2) / 2 + 1));
}

static int decode_candidate(const int16_t *samples, uint32_t start,
                            uint32_t sample_count,
                            uint8_t *protocol,
                            uint8_t *to, uint8_t to_cap, uint8_t *to_len,
                            uint8_t *from, uint8_t from_cap, uint8_t *from_len,
                            uint8_t *datagram, uint16_t *datagram_len)
{
    int16_t tre[OFDM_FFT_SIZE], tim[OFDM_FFT_SIZE];
    int16_t hre[OFDM_FFT_SIZE], him[OFDM_FFT_SIZE];
    int16_t yre[OFDM_FFT_SIZE], yim[OFDM_FFT_SIZE];
    uint8_t header_bits[OFDM_HEADER_BYTES];
    uint8_t header[OFDM_HEADER_BYTES];
    uint16_t wire_len = 0u;
    uint32_t payload_samples;
    uint32_t symbols;
    uint16_t payload_bits;
    uint8_t wire[OFDM_MAX_RAW_WIRE];
    uint8_t raw[OFDM_MAX_HOST_FRAME];
    uint16_t raw_len = 0u;
    uint16_t pos;
    uint16_t want_dgram;
    uint16_t got_dgram;
    uint32_t s;
    uint16_t k;
    int have_header = 0;

    if (sample_count < start + (OFDM_TRAINING_SYMBOLS + OFDM_HEADER_SYMBOLS) * OFDM_SYMBOL_SAMPLES) {
        return -1;
    }
    ofdm_rx_fft(&samples[start], tre, tim);
    /* Use the first training symbol for the channel estimate. */
    for (k = 0u; k < OFDM_FFT_SIZE; k++) {
        hre[k] = 0;
        him[k] = 0;
    }
    for (k = 0u; k < OFDM_CARRIERS; k++) {
        uint16_t bin = (uint16_t)(OFDM_FIRST_BIN + k);
        int16_t sign = bit_get(ofdm_training_bits, k) ? -1 : 1;
        hre[bin] = (int16_t)(tre[bin] * sign);
        him[bin] = (int16_t)(tim[bin] * sign);
    }
    for (s = 0u; s < OFDM_HEADER_SYMBOLS; s++) {
        uint32_t at = start + (OFDM_TRAINING_SYMBOLS + s) * OFDM_SYMBOL_SAMPLES;
        ofdm_rx_fft(&samples[at], yre, yim);
        equalize_bits(yre, yim, hre, him, header_bits);
        memcpy(header, header_bits, OFDM_HEADER_BYTES);
        if (parse_header(header, &wire_len) == 0) {
            have_header = 1;
            break;
        }
    }
    if (!have_header) {
        return -1;
    }
    payload_bits = (uint16_t)(wire_len * 8u);
    symbols = (uint32_t)((payload_bits + OFDM_BITS_PER_SYMBOL - 1u) / OFDM_BITS_PER_SYMBOL);
    if (symbols > OFDM_MAX_PAYLOAD_SYMBOLS) {
        return -1;
    }
    payload_samples = symbols * OFDM_SYMBOL_SAMPLES;
    if (sample_count - start < (OFDM_TRAINING_SYMBOLS + OFDM_HEADER_SYMBOLS) * OFDM_SYMBOL_SAMPLES + payload_samples) {
        return -1;
    }
    memset(wire, 0, sizeof(wire));
    for (s = 0u; s < symbols; s++) {
        uint32_t at = start + (OFDM_TRAINING_SYMBOLS + OFDM_HEADER_SYMBOLS + s) * OFDM_SYMBOL_SAMPLES;
        uint8_t bits[OFDM_HEADER_BYTES];
        ofdm_rx_fft(&samples[at], yre, yim);
        equalize_bits(yre, yim, hre, him, bits);
        for (k = 0u; k < OFDM_BITS_PER_SYMBOL; k++) {
            uint32_t bitpos = (uint32_t)s * OFDM_BITS_PER_SYMBOL + k;
            if (bitpos < payload_bits) {
                bit_put(wire, (uint16_t)bitpos, bit_get(bits, k));
            }
        }
    }
    if (il2p_decode_wire(wire, wire_len, raw, sizeof(raw), &raw_len) != IL2P_OK) {
        return -1;
    }
    if (raw_len < 5u) {
        return -1;
    }
    pos = 0u;
    *protocol = raw[pos++];
    *to_len = raw[pos++];
    if ((uint16_t)pos + *to_len + 1u > raw_len || *to_len > to_cap) {
        return -1;
    }
    if (*to_len > 0u) {
        memcpy(to, &raw[pos], *to_len);
    }
    pos = (uint16_t)(pos + *to_len);
    *from_len = raw[pos++];
    if ((uint16_t)pos + *from_len + 2u > raw_len || *from_len > from_cap) {
        return -1;
    }
    if (*from_len > 0u) {
        memcpy(from, &raw[pos], *from_len);
    }
    pos = (uint16_t)(pos + *from_len);
    want_dgram = (uint16_t)(((uint16_t)raw[pos] << 8) | raw[pos + 1u]);
    pos = (uint16_t)(pos + 2u);
    if (want_dgram == 0u || pos + want_dgram != raw_len || want_dgram > *datagram_len) {
        return -1;
    }
    got_dgram = want_dgram;
    memcpy(datagram, &raw[pos], got_dgram);
    *datagram_len = got_dgram;
    return 0;
}

int ofdm_decode_burst(const int16_t *samples, uint32_t sample_count,
                      uint8_t *protocol,
                      uint8_t *to, uint8_t to_cap, uint8_t *to_len,
                      uint8_t *from, uint8_t from_cap, uint8_t *from_len,
                      uint8_t *datagram, uint16_t *datagram_len)
{
    uint32_t min_total = (OFDM_TRAINING_SYMBOLS + OFDM_HEADER_SYMBOLS) * OFDM_SYMBOL_SAMPLES;
    uint32_t start;

    if (samples == NULL || protocol == NULL || to == NULL
        || to_len == NULL || from == NULL || from_len == NULL
        || datagram == NULL || datagram_len == NULL) {
        return -1;
    }
    if (sample_count < min_total) {
        return -1;
    }
    for (start = 0ul; start + min_total <= sample_count; start++) {
        if (cp_score(samples, start) >= 8192) {
            if (decode_candidate(samples, start, sample_count, protocol,
                                 to, to_cap, to_len,
                                 from, from_cap, from_len,
                                 datagram, datagram_len) == 0) {
                return 0;
            }
        }
    }
    return -1;
}


/* ------------------------------------------------------------------ */
/* Streaming receiver                                                  */
/* ------------------------------------------------------------------ */

enum {
    OFDM_RX_SEARCH = 0,
    OFDM_RX_TRAIN2_OR_HEADER = 1,
    OFDM_RX_HEADER = 2,
    OFDM_RX_HEADER2 = 3,
    OFDM_RX_PAYLOAD = 4
};

#define OFDM_RX_CP_THRESHOLD 8192

static void rx_fft_from(const int16_t *samples)
{
    uint16_t i;
    for (i = 0u; i < OFDM_FFT_SIZE; i++) {
        ofdm_tx_fft_re[i] = samples[OFDM_CP_SAMPLES + i];
        ofdm_tx_fft_im[i] = 0;
    }
    ofdm_fft512(ofdm_tx_fft_re, ofdm_tx_fft_im, 0);
}

static int training_match(const ofdm_rx_t *rx, int16_t *h_re, int16_t *h_im)
{
    int64_t c_re = 0;
    (void)rx;
    int64_t c_im = 0;
    int64_t energy = 0;
    uint16_t k;

    for (k = 0u; k < OFDM_CARRIERS; k++) {
        uint16_t bin = (uint16_t)(OFDM_FIRST_BIN + k);
        int32_t yr = ofdm_tx_fft_re[bin];
        int32_t yi = ofdm_tx_fft_im[bin];
        int32_t sign = bit_get(ofdm_training_bits, k) ? -1 : 1;
        c_re += (int64_t)yr * sign;
        c_im += (int64_t)yi * sign;
        energy += (int64_t)yr * yr + (int64_t)yi * yi;
    }
    if (energy == 0) {
        return 0;
    }
    /* Cauchy-Schwarz coherence: scalar channel gives ratio N, random data ~1. */
    if (2 * (c_re * c_re + c_im * c_im) < (int64_t)OFDM_CARRIERS * energy) {
        return 0;
    }
    for (k = 0u; k < OFDM_CARRIERS; k++) {
        uint16_t bin = (uint16_t)(OFDM_FIRST_BIN + k);
        int16_t sign = bit_get(ofdm_training_bits, k) ? -1 : 1;
        h_re[bin] = (int16_t)(ofdm_tx_fft_re[bin] * sign);
        h_im[bin] = (int16_t)(ofdm_tx_fft_im[bin] * sign);
    }
    return 1;
}

static void rx_equalize(const ofdm_rx_t *rx,
                        const int16_t *h_re, const int16_t *h_im,
                        uint8_t bits[OFDM_HEADER_BYTES])
{
    uint16_t k;
    (void)rx;
    memset(bits, 0, OFDM_HEADER_BYTES);
    for (k = 0u; k < OFDM_CARRIERS; k++) {
        uint16_t bin = (uint16_t)(OFDM_FIRST_BIN + k);
        int32_t product = (int32_t)ofdm_tx_fft_re[bin] * h_re[bin]
                        + (int32_t)ofdm_tx_fft_im[bin] * h_im[bin];
        bit_put(bits, k, product < 0 ? 1u : 0u);
    }
}

static int rx_start_payload_len(ofdm_rx_t *rx, uint16_t wl)
{
    rx->wire_len = wl;
    rx->payload_symbols = ofdm_payload_symbols(wl);
    if (rx->payload_symbols == 0u) {
        return 0;
    }
    memset(rx->wire, 0, sizeof(rx->wire));
    rx->payload_index = 0u;
    rx->state = OFDM_RX_PAYLOAD;
    return 1;
}

static int rx_locked_symbol(ofdm_rx_t *rx)
{
    uint8_t bits[OFDM_HEADER_BYTES];
    uint8_t header[OFDM_HEADER_BYTES];
    uint16_t k;

    rx_fft_from(rx->samples);
    if (rx->state == OFDM_RX_TRAIN2_OR_HEADER) {
        rx_equalize(rx, rx->h_re, rx->h_im, bits);
        if (memcmp(bits, ofdm_training_bits, OFDM_HEADER_BYTES) == 0) {
            /* The second training symbol is exact here; replace the estimate. */
            (void)training_match(rx, rx->h_re, rx->h_im);
            rx->state = OFDM_RX_HEADER;
            return 0;
        }
        /* The detector may have caught the second training symbol; this is
         * then header copy 1 and copy 2 is still to come. */
        memcpy(header, bits, OFDM_HEADER_BYTES);
        if (parse_header(header, &rx->pending_wire_len) == 0) {
            rx->header_ok = 1u;
        } else {
            rx->header_ok = 0u;
        }
        rx->state = OFDM_RX_HEADER2;
        return 0;
    }
    if (rx->state == OFDM_RX_HEADER) {
        rx_equalize(rx, rx->h_re, rx->h_im, bits);
        memcpy(header, bits, OFDM_HEADER_BYTES);
        if (parse_header(header, &rx->pending_wire_len) == 0) {
            rx->header_ok = 1u;
        } else {
            rx->header_ok = 0u;
        }
        rx->state = OFDM_RX_HEADER2;
        return 0;
    }
    if (rx->state == OFDM_RX_HEADER2) {
        uint16_t wl = 0u;
        uint8_t valid = 0u;
        rx_equalize(rx, rx->h_re, rx->h_im, bits);
        memcpy(header, bits, OFDM_HEADER_BYTES);
        if (parse_header(header, &wl) == 0) {
            valid = 1u;
        } else if (rx->header_ok != 0u) {
            wl = rx->pending_wire_len;
            valid = 1u;
        }
        if (valid && rx_start_payload_len(rx, wl)) {
            return 0;
        }
        rx->header_failures++;
        rx->state = OFDM_RX_SEARCH;
        rx->ring_pos = 0u;
        rx->filled = 0u;
        rx->best_score = 0;
        return 0;
    }
    if (rx->state == OFDM_RX_PAYLOAD) {
        rx_equalize(rx, rx->h_re, rx->h_im, bits);
        for (k = 0u; k < OFDM_BITS_PER_SYMBOL; k++) {
            uint32_t bitpos = (uint32_t)rx->payload_index * OFDM_BITS_PER_SYMBOL + k;
            if (bitpos < (uint32_t)rx->wire_len * 8ul) {
                bit_put(rx->wire, (uint16_t)bitpos, bit_get(bits, k));
            }
        }
        rx->payload_index++;
        if (rx->payload_index >= rx->payload_symbols) {
            uint16_t raw_len = 0u;
            uint16_t pos;
            uint8_t protocol;
            uint8_t to_len;
            uint8_t from_len;
            uint16_t datagram_len;
            if (il2p_decode_wire(rx->wire, rx->wire_len, rx->raw,
                                 sizeof(rx->raw), &raw_len) == IL2P_OK
                && raw_len >= 5u) {
                pos = 0u;
                protocol = rx->raw[pos++];
                to_len = rx->raw[pos++];
                if ((uint16_t)pos + to_len + 1u <= raw_len && to_len <= 32u) {
                    const uint8_t *to = &rx->raw[pos];
                    pos = (uint16_t)(pos + to_len);
                    from_len = rx->raw[pos++];
                    if ((uint16_t)pos + from_len + 2u <= raw_len && from_len <= 32u) {
                        const uint8_t *from = &rx->raw[pos];
                        pos = (uint16_t)(pos + from_len);
                        datagram_len = (uint16_t)(((uint16_t)rx->raw[pos] << 8) | rx->raw[pos + 1u]);
                        pos = (uint16_t)(pos + 2u);
                        if (datagram_len > 0u && (uint32_t)pos + datagram_len == raw_len
                            && rx->callback != NULL) {
                            rx->callback(rx->user, protocol, to, to_len,
                                         from, from_len, &rx->raw[pos], datagram_len);
                            rx->frames++;
                        }
                    }
                }
            }
            rx->state = OFDM_RX_SEARCH;
            rx->ring_pos = 0u;
            rx->filled = 0u;
            rx->best_score = 0;
        }
        return 0;
    }
    return -1;
}

void ofdm_rx_init(ofdm_rx_t *rx, ofdm_rx_frame_cb_t callback, void *user)
{
    if (rx == NULL) {
        return;
    }
    memset(rx, 0, sizeof(*rx));
    rx->callback = callback;
    rx->user = user;
    rx->state = OFDM_RX_SEARCH;
}

#define OFDM_RING_SAMPLES (OFDM_SYMBOL_SAMPLES + 2u)

static uint16_t ring_index(uint16_t i)
{
    while (i >= OFDM_RING_SAMPLES) {
        i = (uint16_t)(i - OFDM_RING_SAMPLES);
    }
    return i;
}

static int32_t ring_cp_score(const ofdm_rx_t *rx, uint16_t base)
{
    int64_t corr = 0;
    int64_t e1 = 0;
    int64_t e2 = 0;
    uint16_t i;

    for (i = 0u; i < OFDM_CP_SAMPLES; i++) {
        uint16_t p1 = ring_index((uint16_t)(base + i));
        uint16_t p2 = ring_index((uint16_t)(base + OFDM_FFT_SIZE + i));
        int32_t a = rx->samples[p1];
        int32_t b = rx->samples[p2];
        corr += (int64_t)a * b;
        e1 += (int64_t)a * a;
        e2 += (int64_t)b * b;
    }
    if (e1 == 0 || e2 == 0 || corr <= 0) {
        return 0;
    }
    return (int32_t)((corr * 32767) / ((e1 + e2) / 2 + 1));
}

static int rx_ring_candidate_is_training(ofdm_rx_t *rx, uint16_t base)
{
    uint16_t i;
    for (i = 0u; i < OFDM_FFT_SIZE; i++) {
        uint16_t p = ring_index((uint16_t)(base + OFDM_CP_SAMPLES + i));
        ofdm_tx_fft_re[i] = rx->samples[p];
        ofdm_tx_fft_im[i] = 0;
    }
    ofdm_fft512(ofdm_tx_fft_re, ofdm_tx_fft_im, 0);
    return training_match(rx, rx->h_re, rx->h_im);
}

void ofdm_rx_push_sample(ofdm_rx_t *rx, int16_t sample)
{
    int32_t score;
    if (rx == NULL) {
        return;
    }
    if (rx->state == OFDM_RX_SEARCH) {
        uint16_t base;
        rx->samples[rx->ring_pos] = sample;
        rx->ring_pos++;
        if (rx->ring_pos >= OFDM_RING_SAMPLES) {
            rx->ring_pos = 0u;
        }
        if (rx->filled < OFDM_RING_SAMPLES) {
            rx->filled++;
            if (rx->filled < OFDM_RING_SAMPLES) {
                return;
            }
        }
        /* Score the 528-sample symbol ending one sample before now. With
         * 530 samples held, that candidate starts at ring_pos + 1. When the
         * score peaks and then drops, the peak candidate has shifted to
         * ring_pos, and the next symbol's first sample is at offset 528. */
        base = ring_index((uint16_t)(rx->ring_pos + 1u));
        score = ring_cp_score(rx, base);
        if (score >= OFDM_RX_CP_THRESHOLD) {
            if (score > rx->best_score) {
                rx->best_score = score;
            } else if (score < rx->best_score) {
                uint16_t peak_base = rx->ring_pos;
                rx->best_score = 0;
                if (rx_ring_candidate_is_training(rx, peak_base)) {
                    rx->state = OFDM_RX_TRAIN2_OR_HEADER;
                    rx->samples[0] = rx->samples[ring_index((uint16_t)(peak_base + OFDM_SYMBOL_SAMPLES))];
                    rx->samples[1] = sample;
                    rx->collect_count = 2u;
                    return;
                }
            }
        } else if (rx->best_score > 0) {
            uint16_t peak_base = rx->ring_pos;
            rx->best_score = 0;
            if (rx_ring_candidate_is_training(rx, peak_base)) {
                rx->state = OFDM_RX_TRAIN2_OR_HEADER;
                rx->samples[0] = rx->samples[ring_index((uint16_t)(peak_base + OFDM_SYMBOL_SAMPLES))];
                rx->samples[1] = sample;
                rx->collect_count = 2u;
                return;
            }
        }
        return;
    }
    rx->samples[rx->collect_count] = sample;
    rx->collect_count++;
    if (rx->collect_count >= OFDM_SYMBOL_SAMPLES) {
        rx->collect_count = 0u;
        (void)rx_locked_symbol(rx);
    }
}
