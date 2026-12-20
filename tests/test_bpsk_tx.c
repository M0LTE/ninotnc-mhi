/*
 * Host test suite for the portable fixed-point BPSK transmit modulator.
 *
 * Build: gcc -O2 -Wall -Wextra -std=c99 -Ifirmware/src \
 *            tests/test_bpsk_tx.c firmware/src/modem/bpsk_tx.c \
 *            firmware/src/modem/il2p.c firmware/src/modem/ax25.c
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "modem/ax25.h"
#include "modem/bpsk_tx.h"
#include "modem/il2p.h"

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

#define TEST_MAX_SAMPLES 250000u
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
    bpsk_tx_t tx;
    int rc;
    uint32_t count = 0ul;

    rc = bpsk_tx_init(&tx, mode, bits, nbits);
    CHECK(rc == BPSK_TX_OK, "init mode %u nbits %lu failed: %d",
          (unsigned)mode, (unsigned long)nbits, rc);
    if (rc != BPSK_TX_OK) {
        return 0ul;
    }
    while (count < cap) {
        int16_t s = 0;
        rc = bpsk_tx_next(&tx, &s);
        if (rc != 1) {
            break;
        }
        out[count++] = s;
    }
    CHECK(rc == 0, "modulator did not finish cleanly: %d", rc);
    CHECK(bpsk_tx_next(&tx, &samples[0]) == 0,
          "next after finish should return 0");
    CHECK(bpsk_tx_remaining(&tx) == 0ul, "remaining after finish");
    return count;
}

static void test_mode_parameters(void)
{
    CHECK(bpsk_tx_samples_per_symbol(BPSK_TX_MODE8) == 192ul, "mode 8 sps");
    CHECK(bpsk_tx_samples_per_symbol(BPSK_TX_MODE10) == 48ul, "mode 10 sps");
    CHECK(bpsk_tx_samples_per_symbol(9u) == 0ul, "mode 9 invalid");
    CHECK(bpsk_tx_samples_per_symbol(0u) == 0ul, "mode 0 invalid");

    CHECK(bpsk_tx_preamble_bits(BPSK_TX_MODE8, 50ul) == 24ul,
          "mode 8 50 ms minimum preamble");
    CHECK(bpsk_tx_preamble_bits(BPSK_TX_MODE10, 50ul) == 60ul,
          "mode 10 50 ms preamble");
    CHECK(bpsk_tx_preamble_bits(BPSK_TX_MODE8, 300ul) == 90ul,
          "mode 8 300 ms preamble");
    CHECK(bpsk_tx_preamble_bits(BPSK_TX_MODE10, 300ul) == 360ul,
          "mode 10 300 ms preamble");
    CHECK(bpsk_tx_preamble_bits(BPSK_TX_MODE8, 0ul) == 24ul,
          "mode 8 minimum preamble");
    CHECK(bpsk_tx_preamble_bits(BPSK_TX_MODE10, 0ul) == 24ul,
          "mode 10 minimum preamble");
    CHECK(bpsk_tx_preamble_bits(BPSK_TX_MODE8, 100ul) == 30ul,
          "mode 8 100 ms preamble");
    CHECK(bpsk_tx_preamble_bits(BPSK_TX_MODE10, 85ul) == 102ul,
          "mode 10 odd preamble not rounded");
    CHECK(bpsk_tx_preamble_bits(9u, 100ul) == 0ul,
          "invalid mode preamble");

    CHECK(bpsk_tx_total_samples(BPSK_TX_MODE8, 544ul) == 104448ul,
          "mode 8 total samples");
    CHECK(bpsk_tx_total_samples(BPSK_TX_MODE10, 580ul) == 27840ul,
          "mode 10 total samples");
    CHECK(bpsk_tx_total_samples(BPSK_TX_MODE8, 0ul) == 0ul,
          "zero bits invalid");
    CHECK(bpsk_tx_total_samples(9u, 10ul) == 0ul, "bad mode samples");
    CHECK(bpsk_tx_total_samples(BPSK_TX_MODE8, 0xFFFFFFFFul) == 0ul,
          "sample count overflow rejected");

    CHECK(bpsk_tx_airtime_us(BPSK_TX_MODE8, 544ul) == 1813333ul,
          "mode 8 airtime");
    CHECK(bpsk_tx_airtime_us(BPSK_TX_MODE10, 580ul) == 483333ul,
          "mode 10 airtime");
    CHECK(bpsk_tx_airtime_us(BPSK_TX_MODE8, 0ul) == 0ul,
          "airtime invalid bits");
}

static void test_api_validation(void)
{
    bpsk_tx_t tx;
    int16_t s = 0;
    uint8_t bits[4] = { 0xE4u, 0xD8u, 0x39u, 0x63u };
    uint8_t out[8];

    CHECK(bpsk_tx_init(0, BPSK_TX_MODE8, bits, 32ul) == BPSK_TX_ERR_ARG,
          "init null tx");
    CHECK(bpsk_tx_init(&tx, BPSK_TX_MODE8, 0, 32ul) == BPSK_TX_ERR_ARG,
          "init null bits");
    CHECK(bpsk_tx_init(&tx, 9u, bits, 32ul) == BPSK_TX_ERR_MODE,
          "init bad mode");
    CHECK(bpsk_tx_init(&tx, BPSK_TX_MODE8, bits, 0ul) == BPSK_TX_ERR_BITS,
          "init zero bits");
    CHECK(bpsk_tx_next(0, &s) == -1, "next null tx");
    CHECK(bpsk_tx_init(&tx, BPSK_TX_MODE8, bits, 32ul) == BPSK_TX_OK,
          "init valid");
    CHECK(bpsk_tx_next(&tx, 0) == -1, "next null sample");
    CHECK(bpsk_tx_remaining(0) == 0ul, "remaining null");
    CHECK(bpsk_tx_remaining(&tx) == bpsk_tx_total_samples(BPSK_TX_MODE8, 32ul),
          "remaining initial");
    CHECK(bpsk_tx_next(&tx, &s) == 1, "one sample");
    CHECK(bpsk_tx_remaining(&tx) ==
          bpsk_tx_total_samples(BPSK_TX_MODE8, 32ul) - 1ul,
          "remaining decrements");

    CHECK(bpsk_tx_pack_frame_bits(0, 100ul, BPSK_TX_MODE8, 50ul, bits, 4u) == 0ul,
          "pack null out");
    CHECK(bpsk_tx_pack_frame_bits(out, 0ul, BPSK_TX_MODE8, 50ul, bits, 4u) == 0ul,
          "pack zero cap");
    CHECK(bpsk_tx_pack_frame_bits(out, 1000ul, 9u, 50ul, bits, 4u) == 0ul,
          "pack bad mode");
    CHECK(bpsk_tx_pack_frame_bits(out, 1000ul, BPSK_TX_MODE8, 50ul, 0, 4u) == 0ul,
          "pack null wire");
}

static void test_reference_waveform(void)
{
    static const uint8_t pattern[4] = { 0xE4u, 0xD8u, 0x39u, 0x63u };
    static const int16_t m8_first[12] = {
        2962, 5864, 8628, 11174, 13438, 15352, 16864, 17930, 18520, 18616, 18212, 17316
    };
    static const int16_t m8_last[8] = {264, 286, 288, 272, 234, 174, 96, 0};
    static const int16_t m10_first[12] = {
        2962, 5918, 8772, 11436, 13818, 15846, 17448, 18574, 19184, 19258, 18794, 17804
    };
    static const int16_t m10_last[8] = {-1152, -804, -500, -254, -78, 22, 48, 0};
    uint32_t n;
    uint32_t i;
    int16_t diff;

    memset(samples, 0, sizeof(samples));
    n = run_stream(BPSK_TX_MODE8, pattern, 32ul, samples, TEST_MAX_SAMPLES);
    CHECK(n == 6144ul, "mode 8 reference length %lu", (unsigned long)n);
    for (i = 0ul; i < 12ul; i++) {
        diff = (int16_t)(samples[i] - m8_first[i]);
        if (diff < 0) {
            diff = (int16_t)(-diff);
        }
        CHECK(diff <= 300, "mode 8 first[%lu] = %d, ref %d",
              (unsigned long)i, (int)samples[i], (int)m8_first[i]);
    }
    for (i = 0ul; i < 8ul; i++) {
        diff = (int16_t)(samples[n - 8ul + i] - m8_last[i]);
        if (diff < 0) {
            diff = (int16_t)(-diff);
        }
        CHECK(diff <= 300, "mode 8 last[%lu] = %d, ref %d",
              (unsigned long)i, (int)samples[n - 8ul + i], (int)m8_last[i]);
    }

    memset(samples, 0, sizeof(samples));
    n = run_stream(BPSK_TX_MODE10, pattern, 32ul, samples, TEST_MAX_SAMPLES);
    CHECK(n == 1536ul, "mode 10 reference length %lu", (unsigned long)n);
    for (i = 0ul; i < 12ul; i++) {
        diff = (int16_t)(samples[i] - m10_first[i]);
        if (diff < 0) {
            diff = (int16_t)(-diff);
        }
        CHECK(diff <= 300, "mode 10 first[%lu] = %d, ref %d",
              (unsigned long)i, (int)samples[i], (int)m10_first[i]);
    }
    for (i = 0ul; i < 8ul; i++) {
        diff = (int16_t)(samples[n - 8ul + i] - m10_last[i]);
        if (diff < 0) {
            diff = (int16_t)(-diff);
        }
        CHECK(diff <= 300, "mode 10 last[%lu] = %d, ref %d",
              (unsigned long)i, (int)samples[n - 8ul + i], (int)m10_last[i]);
    }

    {
        static int16_t first_copy[64];
        uint32_t keep = n < 64ul ? n : 64ul;
        memcpy(first_copy, samples, keep * sizeof(int16_t));
        n = run_stream(BPSK_TX_MODE10, pattern, 32ul, samples, TEST_MAX_SAMPLES);
        CHECK(memcmp(first_copy, samples, keep * sizeof(int16_t)) == 0,
              "mode 10 deterministic samples");
    }
}

static void test_carrier_frequency(void)
{
    static uint8_t ones[128];
    uint32_t bits_count;
    uint32_t sps;
    uint32_t total;
    uint32_t start;
    uint32_t end;
    uint32_t i;
    uint32_t crossings;
    uint32_t hz;
    uint8_t modes[2] = { BPSK_TX_MODE8, BPSK_TX_MODE10 };
    uint32_t spss[2] = { 192ul, 48ul };
    int m;

    memset(ones, 0xFF, sizeof(ones));
    for (m = 0; m < 2; m++) {
        bits_count = 600ul;
        sps = spss[m];
        total = run_stream(modes[m], ones, bits_count, samples, TEST_MAX_SAMPLES);
        start = 2ul * sps;
        end = total - 2ul * sps;
        crossings = 0ul;
        for (i = start + 1ul; i < end; i++) {
            if (samples[i - 1ul] <= 0 && samples[i] > 0) {
                crossings++;
            }
        }
        hz = (uint32_t)(((uint64_t)crossings * BPSK_TX_SAMPLE_RATE +
                         (end - start) / 2ul) / (end - start));
        CHECK(hz >= 1475ul && hz <= 1525ul, "mode %u carrier estimate %lu Hz",
              (unsigned)modes[m], (unsigned long)hz);
    }
}

static void test_frame_integration(void)
{
    uint8_t full[64];
    uint8_t frame[64];
    uint8_t wire[128];
    uint8_t bits[512];
    uint16_t full_len;
    uint16_t frame_len;
    uint16_t wire_len;
    uint32_t preamble;
    uint32_t total_bits;
    uint32_t n;
    uint32_t total;
    uint32_t i;

    full_len = ax25_build_hello(full, sizeof(full));
    CHECK(full_len == 29u && ax25_check_frame(full, full_len),
          "hello frame built with FCS");
    frame_len = (uint16_t)(full_len - 2u);
    memcpy(frame, full, frame_len);
    CHECK(il2p_encode_frame(frame, frame_len, wire, sizeof(wire), &wire_len) ==
          IL2P_OK, "IL2P+CRC encode");

    preamble = bpsk_tx_preamble_bits(BPSK_TX_MODE8, 50ul);
    CHECK(preamble == 24ul, "mode 8 preamble bits");
    total_bits = bpsk_tx_pack_frame_bits(bits, sizeof(bits) * 8ul,
                                         BPSK_TX_MODE8, 50ul, wire, wire_len);
    CHECK(total_bits == 24ul + 24ul + (uint32_t)wire_len * 8ul,
          "mode 8 packed bits %lu", (unsigned long)total_bits);
    CHECK(total_bits == 544ul, "mode 8 hello total bits");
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
    CHECK(bpsk_tx_pack_frame_bits(bits, total_bits - 1ul, BPSK_TX_MODE8,
                                  50ul, wire, wire_len) == 0ul,
          "pack capacity check");

    total = bpsk_tx_total_samples(BPSK_TX_MODE8, total_bits);
    CHECK(total == 104448ul, "mode 8 hello samples %lu", (unsigned long)total);
    n = run_stream(BPSK_TX_MODE8, bits, total_bits, samples, TEST_MAX_SAMPLES);
    CHECK(n == total, "mode 8 hello stream length %lu", (unsigned long)n);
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
        CHECK(peak > 18000 && peak <= 26214, "mode 8 hello peak %d", (int)peak);
        CHECK(peak < 32767, "mode 8 no clipping");
        CHECK(sumsq * 1000ull / ((uint64_t)n * (uint64_t)peak * (uint64_t)peak) >= 100ull &&
              sumsq * 1000ull / ((uint64_t)n * (uint64_t)peak * (uint64_t)peak) <= 360ull,
              "mode 8 crest range");
    }

    preamble = bpsk_tx_preamble_bits(BPSK_TX_MODE10, 50ul);
    CHECK(preamble == 60ul, "mode 10 preamble bits");
    total_bits = bpsk_tx_pack_frame_bits(bits, sizeof(bits) * 8ul,
                                         BPSK_TX_MODE10, 50ul, wire, wire_len);
    CHECK(total_bits == 60ul + 24ul + (uint32_t)wire_len * 8ul,
          "mode 10 packed bits %lu", (unsigned long)total_bits);
    CHECK(total_bits == 580ul, "mode 10 hello total bits");
    total = bpsk_tx_total_samples(BPSK_TX_MODE10, total_bits);
    CHECK(total == 27840ul, "mode 10 hello samples %lu", (unsigned long)total);
    n = run_stream(BPSK_TX_MODE10, bits, total_bits, samples, TEST_MAX_SAMPLES);
    CHECK(n == total, "mode 10 hello stream length %lu", (unsigned long)n);
}

static void test_random_peak_bound(void)
{
    static uint8_t bits[300];
    uint32_t nbits = 1200ul;
    uint32_t i;
    uint8_t modes[2] = { BPSK_TX_MODE8, BPSK_TX_MODE10 };
    int m;

    memset(bits, 0, sizeof(bits));
    for (i = 0ul; i < nbits; i++) {
        if ((rng_next() & 1ul) != 0ul) {
            bits[i >> 3] |= (uint8_t)(1u << (7u - (i & 7u)));
        }
    }
    for (m = 0; m < 2; m++) {
        uint32_t n = run_stream(modes[m], bits, nbits, samples,
                                TEST_MAX_SAMPLES);
        int32_t peak = 0;
        uint64_t sumsq = 0;

        CHECK(n == bpsk_tx_total_samples(modes[m], nbits),
              "mode %u random stream length", (unsigned)modes[m]);
        for (i = 0ul; i < n; i++) {
            int32_t v = samples[i];
            int32_t av = v < 0 ? -v : v;
            if (av > peak) {
                peak = av;
            }
            CHECK(v >= -32767 && v <= 32767, "sample range mode %u",
                  (unsigned)modes[m]);
            sumsq += (uint64_t)(v * v);
        }
        CHECK(peak <= 26214, "mode %u random peak within 0.8 FS (%d)",
              (unsigned)modes[m], (int)peak);
        CHECK(peak > 18000, "mode %u random peak present (%d)",
              (unsigned)modes[m], (int)peak);
        CHECK(sumsq > 0ull, "mode %u random energy", (unsigned)modes[m]);
    }
}

int main(void)
{
    test_mode_parameters();
    test_api_validation();
    test_reference_waveform();
    test_carrier_frequency();
    test_frame_integration();
    test_random_peak_bound();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
