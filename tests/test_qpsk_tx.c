/*
 * Host test suite for the portable fixed-point QPSK transmit modulator.
 *
 * Build: gcc -O2 -Wall -Wextra -std=c99 -Ifirmware/src \
 *            tests/test_qpsk_tx.c firmware/src/modem/qpsk_tx.c \
 *            firmware/src/modem/il2p.c firmware/src/modem/ax25.c
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "modem/ax25.h"
#include "modem/il2p.h"
#include "modem/qpsk_tx.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond, ...) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        printf("FAIL %s:%d: ", __FILE__, __LINE__); \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } \
} while (0)

#define TEST_MAX_SAMPLES 130000u
static int16_t samples[TEST_MAX_SAMPLES];

static uint32_t rng_state = 0x9E3779B9ul;

static uint32_t rng_next(void)
{
    uint32_t x = rng_state;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static uint8_t bits_get(const uint8_t *bits, uint32_t pos)
{
    return (uint8_t)((bits[pos >> 3] >> (7u - (pos & 7u))) & 1u);
}

static uint32_t run_stream(uint8_t mode, const uint8_t *bits, uint32_t nbits,
                           int16_t *out, uint32_t cap)
{
    qpsk_tx_t tx;
    int rc;
    uint32_t count = 0ul;

    rc = qpsk_tx_init(&tx, mode, bits, nbits);
    CHECK(rc == QPSK_TX_OK, "init mode %u nbits %lu failed: %d",
          (unsigned)mode, (unsigned long)nbits, rc);
    if (rc != QPSK_TX_OK) {
        return 0ul;
    }
    while (count < cap) {
        int16_t s = 0;
        rc = qpsk_tx_next(&tx, &s);
        if (rc != 1) {
            break;
        }
        out[count++] = s;
    }
    CHECK(rc == 0, "modulator did not finish cleanly: %d", rc);
    CHECK(qpsk_tx_next(&tx, &samples[0]) == 0,
          "next after finish should return 0");
    CHECK(qpsk_tx_remaining(&tx) == 0ul, "remaining after finish");
    return count;
}

static void test_mode_parameters(void)
{
    CHECK(qpsk_tx_samples_per_symbol(QPSK_TX_MODE9) == 192ul, "mode 9 sps");
    CHECK(qpsk_tx_samples_per_symbol(QPSK_TX_MODE5) == 32ul, "mode 5 sps");
    CHECK(qpsk_tx_samples_per_symbol(QPSK_TX_MODE11) == 48ul, "mode 11 sps");
    CHECK(qpsk_tx_samples_per_symbol(0u) == 0ul, "mode 0 invalid");
    CHECK(qpsk_tx_samples_per_symbol(10u) == 0ul, "mode 10 invalid");

    CHECK(qpsk_tx_preamble_bits(QPSK_TX_MODE9, 300ul) == 180ul,
          "mode 9 300 ms preamble");
    CHECK(qpsk_tx_preamble_bits(QPSK_TX_MODE5, 300ul) == 1080ul,
          "mode 5 300 ms preamble");
    CHECK(qpsk_tx_preamble_bits(QPSK_TX_MODE9, 0ul) == 32ul,
          "mode 9 minimum preamble");
    CHECK(qpsk_tx_preamble_bits(QPSK_TX_MODE5, 0ul) == 32ul,
          "mode 5 minimum preamble");
    CHECK(qpsk_tx_preamble_bits(QPSK_TX_MODE9, 20ul) == 32ul,
          "mode 9 20 ms clamped to 32");
    CHECK(qpsk_tx_preamble_bits(QPSK_TX_MODE5, 20ul) == 72ul,
          "mode 5 20 ms preamble");
    CHECK(qpsk_tx_preamble_bits(QPSK_TX_MODE9, 100ul) == 60ul,
          "mode 9 100 ms preamble");
    CHECK(qpsk_tx_preamble_bits(QPSK_TX_MODE5, 100ul) == 360ul,
          "mode 5 100 ms preamble");
    CHECK(qpsk_tx_preamble_bits(QPSK_TX_MODE9, 85ul) == 52ul,
          "mode 9 odd preamble rounded up to even");
    CHECK(qpsk_tx_preamble_bits(QPSK_TX_MODE5, 21ul) == 76ul,
          "mode 5 odd preamble rounded up to even");
    CHECK(qpsk_tx_preamble_bits(QPSK_TX_MODE11, 50ul) == 120ul,
          "mode 11 50 ms preamble");
    CHECK(qpsk_tx_preamble_bits(QPSK_TX_MODE11, 0ul) == 32ul,
          "mode 11 minimum preamble");
    CHECK(qpsk_tx_preamble_bits(QPSK_TX_MODE11, 13ul) == 32ul,
          "mode 11 odd preamble rounded up to even");
    CHECK(qpsk_tx_preamble_bits(7u, 100ul) == 0ul,
          "invalid mode preamble");

    CHECK(qpsk_tx_symbol_count(700ul) == 350ul, "symbol count 700 bits");
    CHECK(qpsk_tx_symbol_count(2ul) == 1ul, "symbol count 2 bits");
    CHECK(qpsk_tx_symbol_count(1ul) == 0ul, "symbol count odd bits");
    CHECK(qpsk_tx_symbol_count(0ul) == 0ul, "symbol count zero bits");
    CHECK(qpsk_tx_total_samples(QPSK_TX_MODE9, 700ul) == 70081ul,
          "mode 9 700 bits total samples");
    CHECK(qpsk_tx_total_samples(QPSK_TX_MODE5, 1800ul) == 29281ul,
          "mode 5 1800 bits total samples");
    CHECK(qpsk_tx_total_samples(QPSK_TX_MODE9, 2ul) == 3073ul,
          "mode 9 one symbol samples");
    CHECK(qpsk_tx_total_samples(QPSK_TX_MODE5, 2ul) == 513ul,
          "mode 5 one symbol samples");
    CHECK(qpsk_tx_total_samples(QPSK_TX_MODE11, 32ul) == 1489ul,
          "mode 11 32 bit samples");
    CHECK(qpsk_tx_total_samples(QPSK_TX_MODE11, 640ul) == 16081ul,
          "mode 11 hello samples");
    CHECK(qpsk_tx_total_samples(QPSK_TX_MODE9, 0ul) == 0ul,
          "zero bits invalid");
    CHECK(qpsk_tx_total_samples(QPSK_TX_MODE9, 3ul) == 0ul,
          "odd bits invalid");
    CHECK(qpsk_tx_total_samples(3u, 10ul) == 0ul, "bad mode samples");
    CHECK(qpsk_tx_total_samples(QPSK_TX_MODE9, 0xFFFFFFFEul) == 0ul,
          "sample count overflow rejected");

    /* One symbol adds exactly samples_per_symbol to the total. */
    CHECK(qpsk_tx_total_samples(QPSK_TX_MODE9, 1000ul) -
          qpsk_tx_total_samples(QPSK_TX_MODE9, 998ul) == 192ul,
          "mode 9 symbol stride");
    CHECK(qpsk_tx_total_samples(QPSK_TX_MODE5, 1000ul) -
          qpsk_tx_total_samples(QPSK_TX_MODE5, 998ul) == 32ul,
          "mode 5 symbol stride");
    CHECK(qpsk_tx_total_samples(QPSK_TX_MODE11, 1000ul) -
          qpsk_tx_total_samples(QPSK_TX_MODE11, 998ul) == 48ul,
          "mode 11 symbol stride");

    CHECK(qpsk_tx_airtime_us(QPSK_TX_MODE9, 700ul) == 1216684ul,
          "mode 9 airtime");
    CHECK(qpsk_tx_airtime_us(QPSK_TX_MODE5, 1800ul) == 508350ul,
          "mode 5 airtime");
    CHECK(qpsk_tx_airtime_us(QPSK_TX_MODE11, 640ul) == 279184ul,
          "mode 11 airtime");
    CHECK(qpsk_tx_airtime_us(QPSK_TX_MODE9, 0ul) == 0ul,
          "airtime invalid bits");
}

static void test_api_validation(void)
{
    qpsk_tx_t tx;
    int16_t s = 0;
    uint8_t bits[4] = { 0xE4u, 0xD8u, 0x39u, 0x63u };
    uint8_t out[8];

    CHECK(qpsk_tx_init(0, QPSK_TX_MODE9, bits, 32ul) == QPSK_TX_ERR_ARG,
          "init null tx");
    CHECK(qpsk_tx_init(&tx, QPSK_TX_MODE9, 0, 32ul) == QPSK_TX_ERR_ARG,
          "init null bits");
    CHECK(qpsk_tx_init(&tx, 4u, bits, 32ul) == QPSK_TX_ERR_MODE,
          "init bad mode");
    CHECK(qpsk_tx_init(&tx, QPSK_TX_MODE9, bits, 0ul) == QPSK_TX_ERR_BITS,
          "init zero bits");
    CHECK(qpsk_tx_init(&tx, QPSK_TX_MODE9, bits, 31ul) == QPSK_TX_ERR_BITS,
          "init odd bits");
    CHECK(qpsk_tx_next(0, &s) == -1, "next null tx");
    CHECK(qpsk_tx_init(&tx, QPSK_TX_MODE9, bits, 32ul) == QPSK_TX_OK,
          "init valid");
    CHECK(qpsk_tx_next(&tx, 0) == -1, "next null sample");
    CHECK(qpsk_tx_remaining(0) == 0ul, "remaining null");
    CHECK(qpsk_tx_remaining(&tx) == qpsk_tx_total_samples(QPSK_TX_MODE9, 32ul),
          "remaining initial");
    CHECK(qpsk_tx_next(&tx, &s) == 1, "one sample");
    CHECK(qpsk_tx_remaining(&tx) ==
          qpsk_tx_total_samples(QPSK_TX_MODE9, 32ul) - 1ul,
          "remaining decrements");

    CHECK(qpsk_tx_pack_frame_bits(0, 100ul, QPSK_TX_MODE9, 300ul, bits, 4u) == 0ul,
          "pack null out");
    CHECK(qpsk_tx_pack_frame_bits(out, 0ul, QPSK_TX_MODE9, 300ul, bits, 4u) == 0ul,
          "pack zero cap");
    CHECK(qpsk_tx_pack_frame_bits(out, 1000ul, 8u, 300ul, bits, 4u) == 0ul,
          "pack bad mode");
    CHECK(qpsk_tx_pack_frame_bits(out, 1000ul, QPSK_TX_MODE9, 300ul, 0, 4u) == 0ul,
          "pack null wire");
}

static void test_reference_waveform(void)
{
    static const uint8_t pattern[4] = { 0xE4u, 0xD8u, 0x39u, 0x63u };
    static const int16_t m9_first[12] = {
        1864, 5001, 7993, 10755, 13210, 15288,
        16932, 18095, 18747, 18870, 18462, 17536
    };
    static const int16_t m9_last[8] = { 2, 2, 2, 2, 1, 1, 0, -1 };
    static const int16_t m5_first[12] = {
        1974, 5185, 8082, 10508, 12331, 13452,
        13816, 13407, 12258, 10444, 8079, 5311
    };
    static const int16_t m5_last[8] = { -11, -13, -14, -14, -13, -11, -9, -6 };
    static const int16_t m11_first[12] = {
        1864, 5173, 8289, 11091, 13473, 15344,
        16632, 17289, 17294, 16651, 15394, 13579
    };
    static const int16_t m11_last[8] = { -2, -2, -1, 0, 1, 3, 4, 5 };
    uint32_t n;
    uint32_t total;
    uint32_t i;
    int16_t diff;

    /* 16 symbols covering all four dibits; reference values are a pdn-style
     * floating-point RRC modulator scaled by the mode's fixed output gain. */
    memset(samples, 0, sizeof(samples));
    total = qpsk_tx_total_samples(QPSK_TX_MODE9, 32ul);
    n = run_stream(QPSK_TX_MODE9, pattern, 32ul, samples, TEST_MAX_SAMPLES);
    CHECK(n == 5953ul && total == 5953ul, "mode 9 reference length %lu",
          (unsigned long)n);
    for (i = 0ul; i < 12ul; i++) {
        diff = (int16_t)(samples[i] - m9_first[i]);
        if (diff < 0) {
            diff = (int16_t)(-diff);
        }
        CHECK(diff <= 220, "mode 9 first[%lu] = %d, ref %d", (unsigned long)i,
              (int)samples[i], (int)m9_first[i]);
    }
    for (i = 0ul; i < 8ul; i++) {
        diff = (int16_t)(samples[n - 8ul + i] - m9_last[i]);
        if (diff < 0) {
            diff = (int16_t)(-diff);
        }
        CHECK(diff <= 220, "mode 9 last[%lu] = %d, ref %d", (unsigned long)i,
              (int)samples[n - 8ul + i], (int)m9_last[i]);
    }

    memset(samples, 0, sizeof(samples));
    n = run_stream(QPSK_TX_MODE5, pattern, 32ul, samples, TEST_MAX_SAMPLES);
    CHECK(n == 993ul, "mode 5 reference length %lu", (unsigned long)n);
    for (i = 0ul; i < 12ul; i++) {
        diff = (int16_t)(samples[i] - m5_first[i]);
        if (diff < 0) {
            diff = (int16_t)(-diff);
        }
        CHECK(diff <= 220, "mode 5 first[%lu] = %d, ref %d", (unsigned long)i,
              (int)samples[i], (int)m5_first[i]);
    }
    for (i = 0ul; i < 8ul; i++) {
        diff = (int16_t)(samples[n - 8ul + i] - m5_last[i]);
        if (diff < 0) {
            diff = (int16_t)(-diff);
        }
        CHECK(diff <= 220, "mode 5 last[%lu] = %d, ref %d", (unsigned long)i,
              (int)samples[n - 8ul + i], (int)m5_last[i]);
    }

    memset(samples, 0, sizeof(samples));
    n = run_stream(QPSK_TX_MODE11, pattern, 32ul, samples, TEST_MAX_SAMPLES);
    CHECK(n == 1489ul, "mode 11 reference length %lu", (unsigned long)n);
    for (i = 0ul; i < 12ul; i++) {
        diff = (int16_t)(samples[i] - m11_first[i]);
        if (diff < 0) {
            diff = (int16_t)(-diff);
        }
        CHECK(diff <= 220, "mode 11 first[%lu] = %d, ref %d",
              (unsigned long)i, (int)samples[i], (int)m11_first[i]);
    }
    for (i = 0ul; i < 8ul; i++) {
        diff = (int16_t)(samples[n - 8ul + i] - m11_last[i]);
        if (diff < 0) {
            diff = (int16_t)(-diff);
        }
        CHECK(diff <= 220, "mode 11 last[%lu] = %d, ref %d",
              (unsigned long)i, (int)samples[n - 8ul + i],
              (int)m11_last[i]);
    }

    /* Deterministic: a second run is bit-identical. */
    {
        static int16_t first_copy[64];
        uint32_t keep = n < 64ul ? n : 64ul;
        memcpy(first_copy, samples, keep * sizeof(int16_t));
        n = run_stream(QPSK_TX_MODE11, pattern, 32ul, samples, TEST_MAX_SAMPLES);
        CHECK(memcmp(first_copy, samples, keep * sizeof(int16_t)) == 0,
              "mode 11 deterministic samples");
    }
}

static void test_carrier_frequency(void)
{
    static uint8_t ones[225];
    uint32_t bits_count;
    uint32_t sps;
    uint32_t total;
    uint32_t start;
    uint32_t end;
    uint32_t i;
    uint32_t crossings = 0ul;
    uint32_t hz;
    uint8_t mode;

    mode = QPSK_TX_MODE9;
    bits_count = 600ul; /* 300 symbols, about 1.05 s including the tail */
    sps = 192ul;
    memset(ones, 0xFF, sizeof(ones));
    total = run_stream(mode, ones, bits_count, samples, TEST_MAX_SAMPLES);
    start = 2ul * sps;
    end = total - 2ul * sps;
    for (i = start + 1ul; i < end; i++) {
        if (samples[i - 1ul] <= 0 && samples[i] > 0) {
            crossings++;
        }
    }
    hz = (uint32_t)(((uint64_t)crossings * QPSK_TX_SAMPLE_RATE +
                     (end - start) / 2ul) / (end - start));
    CHECK(hz >= 1475ul && hz <= 1525ul, "mode 9 carrier estimate %lu Hz",
          (unsigned long)hz);

    mode = QPSK_TX_MODE5;
    bits_count = 1800ul; /* 900 symbols, about 0.51 s including the tail */
    sps = 32ul;
    total = run_stream(mode, ones, bits_count, samples, TEST_MAX_SAMPLES);
    start = 2ul * sps;
    end = total - 2ul * sps;
    crossings = 0ul;
    for (i = start + 1ul; i < end; i++) {
        if (samples[i - 1ul] <= 0 && samples[i] > 0) {
            crossings++;
        }
    }
    hz = (uint32_t)(((uint64_t)crossings * QPSK_TX_SAMPLE_RATE +
                     (end - start) / 2ul) / (end - start));
    CHECK(hz >= 1625ul && hz <= 1675ul, "mode 5 carrier estimate %lu Hz",
          (unsigned long)hz);

    mode = QPSK_TX_MODE11;
    bits_count = 600ul;
    sps = 48ul;
    total = run_stream(mode, ones, bits_count, samples, TEST_MAX_SAMPLES);
    start = 2ul * sps;
    end = (bits_count / 2ul) * sps - 2ul * sps;
    crossings = 0ul;
    for (i = start + 1ul; i < end; i++) {
        if (samples[i - 1ul] <= 0 && samples[i] > 0) {
            crossings++;
        }
    }
    hz = (uint32_t)(((uint64_t)crossings * QPSK_TX_SAMPLE_RATE +
                     (end - start) / 2ul) / (end - start));
    CHECK(hz >= 1475ul && hz <= 1525ul, "mode 11 carrier estimate %lu Hz",
          (unsigned long)hz);
}

static void test_frame_integration_and_tail(void)
{
    uint8_t full[64];
    uint8_t frame[64];
    uint8_t wire[128];
    uint8_t bits[256];
    uint16_t full_len;
    uint16_t frame_len;
    uint16_t wire_len;
    uint32_t preamble;
    uint32_t total_bits;
    uint32_t n;
    uint32_t total;
    uint32_t i;
    uint8_t mode;

    full_len = ax25_build_hello(full, sizeof(full));
    CHECK(full_len == 29u && ax25_check_frame(full, full_len),
          "hello frame built with FCS");
    frame_len = (uint16_t)(full_len - 2u);
    memcpy(frame, full, frame_len);
    CHECK(il2p_encode_frame(frame, frame_len, wire, sizeof(wire), &wire_len) ==
          IL2P_OK, "IL2P+CRC encode");
    CHECK(wire_len == IL2P_WIRE_BYTES_FOR_PAYLOAD(frame_len),
          "wire length %u", (unsigned)wire_len);

    preamble = qpsk_tx_preamble_bits(QPSK_TX_MODE9, 300ul);
    CHECK(preamble == 180ul, "mode 9 preamble bits");
    total_bits = qpsk_tx_pack_frame_bits(bits, sizeof(bits) * 8ul,
                                         QPSK_TX_MODE9, 300ul, wire, wire_len);
    CHECK(total_bits == 180ul + 24ul + (uint32_t)wire_len * 8ul,
          "mode 9 packed bits %lu", (unsigned long)total_bits);
    CHECK(total_bits == 700ul, "mode 9 hello total bits");
    for (i = 0ul; i < preamble; i++) {
        CHECK(bits_get(bits, i) == 0u, "preamble bit %lu", (unsigned long)i);
    }
    for (i = 0ul; i < 24ul; i++) {
        uint8_t want = (uint8_t)((IL2P_SYNC_WORD >> (23u - i)) & 1ul);
        CHECK(bits_get(bits, preamble + i) == want, "sync bit %lu",
              (unsigned long)i);
    }
    for (i = 0ul; i < (uint32_t)wire_len * 8ul; i++) {
        uint8_t want = (uint8_t)((wire[i >> 3] >> (7u - (i & 7u))) & 1u);
        CHECK(bits_get(bits, preamble + 24ul + i) == want, "wire bit %lu",
              (unsigned long)i);
    }

    /* Capacity one bit short must fail cleanly. */
    CHECK(qpsk_tx_pack_frame_bits(bits, total_bits - 1ul, QPSK_TX_MODE9,
                                  300ul, wire, wire_len) == 0ul,
          "pack capacity check");

    mode = QPSK_TX_MODE9;
    total = qpsk_tx_total_samples(mode, total_bits);
    CHECK(total == 70081ul, "mode 9 hello samples %lu", (unsigned long)total);
    n = run_stream(mode, bits, total_bits, samples, TEST_MAX_SAMPLES);
    CHECK(n == total, "mode 9 hello stream length %lu", (unsigned long)n);
    {
        int16_t peak = 0;
        uint64_t sumsq = 0;
        uint32_t tail_max = 0;
        uint32_t pdn_cut = (total_bits / 2ul) * 192ul;
        uint32_t tail_i;

        for (i = 0ul; i < n; i++) {
            int32_t v = samples[i];
            int32_t av = v < 0 ? -v : v;
            if (av > peak) {
                peak = (int16_t)av;
            }
            sumsq += (uint64_t)(v * v);
        }
        CHECK(peak > 18000 && peak <= 26214, "mode 9 hello peak %d", (int)peak);
        CHECK(peak < 32767, "mode 9 no clipping");
        CHECK(sumsq * 1000ull / ((uint64_t)n * (uint64_t)peak * (uint64_t)peak) >= 120ull &&
              sumsq * 1000ull / ((uint64_t)n * (uint64_t)peak * (uint64_t)peak) <= 340ull,
              "mode 9 crest range");
        for (tail_i = pdn_cut; tail_i < n; tail_i++) {
            int32_t v = samples[tail_i];
            uint32_t av = (uint32_t)(v < 0 ? -v : v);
            if (av > tail_max) {
                tail_max = av;
            }
        }
        CHECK(tail_max > (uint32_t)peak / 50u,
              "mode 9 flushed tail has signal (%lu)", (unsigned long)tail_max);
        CHECK(tail_max < (uint32_t)peak / 3u,
              "mode 9 flushed tail decays (%lu)", (unsigned long)tail_max);
        {
            int32_t last = samples[n - 1ul];
            CHECK(last >= -80 && last <= 80, "mode 9 last sample %d", (int)last);
        }
    }

    /* Same frame in mode 5 with its longer 300 ms preamble. */
    preamble = qpsk_tx_preamble_bits(QPSK_TX_MODE5, 300ul);
    CHECK(preamble == 1080ul, "mode 5 preamble bits");
    total_bits = qpsk_tx_pack_frame_bits(bits, sizeof(bits) * 8ul,
                                         QPSK_TX_MODE5, 300ul, wire, wire_len);
    CHECK(total_bits == 1080ul + 24ul + (uint32_t)wire_len * 8ul,
          "mode 5 packed bits %lu", (unsigned long)total_bits);
    CHECK(total_bits == 1600ul, "mode 5 hello total bits");
    total = qpsk_tx_total_samples(QPSK_TX_MODE5, total_bits);
    CHECK(total == 26081ul, "mode 5 hello samples %lu", (unsigned long)total);
    n = run_stream(QPSK_TX_MODE5, bits, total_bits, samples, TEST_MAX_SAMPLES);
    CHECK(n == total, "mode 5 hello stream length %lu", (unsigned long)n);
    {
        int16_t peak = 0;
        uint64_t sumsq = 0;
        uint32_t tail_max = 0;
        uint32_t pdn_cut = (total_bits / 2ul) * 32ul;

        for (i = 0ul; i < n; i++) {
            int32_t v = samples[i];
            int32_t av = v < 0 ? -v : v;
            if (av > peak) {
                peak = (int16_t)av;
            }
            sumsq += (uint64_t)(v * v);
        }
        CHECK(peak > 18000 && peak <= 26214, "mode 5 hello peak %d", (int)peak);
        CHECK(peak < 32767, "mode 5 no clipping");
        CHECK(sumsq * 1000ull / ((uint64_t)n * (uint64_t)peak * (uint64_t)peak) >= 120ull &&
              sumsq * 1000ull / ((uint64_t)n * (uint64_t)peak * (uint64_t)peak) <= 340ull,
              "mode 5 crest range");
        for (i = pdn_cut; i < n; i++) {
            int32_t v = samples[i];
            uint32_t av = (uint32_t)(v < 0 ? -v : v);
            if (av > tail_max) {
                tail_max = av;
            }
        }
        CHECK(tail_max > (uint32_t)peak / 50u,
              "mode 5 flushed tail has signal (%lu)", (unsigned long)tail_max);
        CHECK(tail_max < (uint32_t)peak / 3u,
              "mode 5 flushed tail decays (%lu)", (unsigned long)tail_max);
        {
            int32_t last = samples[n - 1ul];
            CHECK(last >= -120 && last <= 120, "mode 5 last sample %d",
                  (int)last);
        }
    }
    /* Same frame in mode 11, the 1200-baud QPSK mode. */
    preamble = qpsk_tx_preamble_bits(QPSK_TX_MODE11, 50ul);
    CHECK(preamble == 120ul, "mode 11 preamble bits");
    total_bits = qpsk_tx_pack_frame_bits(bits, sizeof(bits) * 8ul,
                                         QPSK_TX_MODE11, 50ul, wire, wire_len);
    CHECK(total_bits == 120ul + 24ul + (uint32_t)wire_len * 8ul,
          "mode 11 packed bits %lu", (unsigned long)total_bits);
    CHECK(total_bits == 640ul, "mode 11 hello total bits");
    total = qpsk_tx_total_samples(QPSK_TX_MODE11, total_bits);
    CHECK(total == 16081ul, "mode 11 hello samples %lu", (unsigned long)total);
    n = run_stream(QPSK_TX_MODE11, bits, total_bits, samples, TEST_MAX_SAMPLES);
    CHECK(n == total, "mode 11 hello stream length %lu", (unsigned long)n);
    {
        int16_t peak = 0;
        uint64_t sumsq = 0;

        for (i = 0ul; i < n; i++) {
            int32_t v = samples[i];
            int32_t av = v < 0 ? -v : v;
            if (av > peak) {
                peak = (int16_t)av;
            }
            sumsq += (uint64_t)(v * v);
        }
        CHECK(peak > 18000 && peak <= 26214, "mode 11 hello peak %d",
              (int)peak);
        CHECK(peak < 32767, "mode 11 no clipping");
        CHECK(sumsq * 1000ull / ((uint64_t)n * (uint64_t)peak * (uint64_t)peak) >= 120ull &&
              sumsq * 1000ull / ((uint64_t)n * (uint64_t)peak * (uint64_t)peak) <= 340ull,
              "mode 11 crest range");
    }
}

static void test_random_peak_bound(void)
{
    static uint8_t bits[300];
    uint32_t nbits = 1200ul;
    uint32_t i;
    uint8_t mode;

    for (i = 0ul; i < nbits; i++) {
        if ((rng_next() & 1ul) != 0ul) {
            bits[i >> 3] |= (uint8_t)(1u << (7u - (i & 7u)));
        }
    }
    for (mode = 0u; mode < 3u; mode++) {
        uint8_t m = mode == 0u ? QPSK_TX_MODE9 :
                    mode == 1u ? QPSK_TX_MODE5 : QPSK_TX_MODE11;
        uint32_t n = run_stream(m, bits, nbits, samples, TEST_MAX_SAMPLES);
        int32_t peak = 0;
        uint64_t sumsq = 0;

        CHECK(n == qpsk_tx_total_samples(m, nbits),
              "mode %u random stream length", (unsigned)m);
        for (i = 0ul; i < n; i++) {
            int32_t v = samples[i];
            int32_t av = v < 0 ? -v : v;
            if (av > peak) {
                peak = av;
            }
            CHECK(v >= -32767 && v <= 32767, "sample range mode %u", m);
            sumsq += (uint64_t)(v * v);
        }
        CHECK(peak <= 26214, "mode %u random peak within 0.8 FS (%d)",
              m, (int)peak);
        CHECK(peak > 18000, "mode %u random peak present (%d)", m, (int)peak);
        CHECK(sumsq > 0ull, "mode %u random energy", m);
    }
}

int main(void)
{
    test_mode_parameters();
    test_api_validation();
    test_reference_waveform();
    test_carrier_frequency();
    test_frame_integration_and_tail();
    test_random_peak_bound();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
