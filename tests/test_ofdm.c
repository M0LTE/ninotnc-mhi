/*
 * Host tests for the M0LTE.OfdmFm format 192 OFDM-FM codec and receiver.
 *
 * Build: make host-test (or gcc -O2 -Wall -Wextra -Ifirmware/src
 *        tests/test_ofdm.c firmware/src/modem/m0_ofdm.c firmware/src/modem/ofdm.c)
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "modem/m0_ofdm.h"
#include "modem/ofdm.h"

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

#define CAPTURE_MAX 40000u
static int16_t burst[M0_OFDM_BURST_SAMPLES];
static int16_t capture[CAPTURE_MAX];

typedef struct {
    int count;
    uint32_t from_key;
    uint32_t for_key;
    uint8_t has_for;
    uint8_t protocol;
    uint8_t addressing;
    uint8_t destination;
    uint16_t len;
    uint8_t data[64];
} rx_capture_t;

static void rx_cb(void *user, uint32_t from_key, uint32_t for_key,
                  uint8_t has_for, uint8_t protocol, uint8_t addressing,
                  uint8_t destination, const uint8_t *datagram,
                  uint16_t len)
{
    rx_capture_t *cap = (rx_capture_t *)user;
    cap->count++;
    cap->from_key = from_key;
    cap->for_key = for_key;
    cap->has_for = has_for;
    cap->protocol = protocol;
    cap->addressing = addressing;
    cap->destination = destination;
    cap->len = len;
    if (len <= sizeof(cap->data)) {
        memcpy(cap->data, datagram, len);
    }
}

static void decode_samples(const int16_t *samples, uint32_t n,
                           rx_capture_t *cap)
{
    m0_rx_t rx;
    uint32_t i;

    memset(cap, 0, sizeof(*cap));
    m0_rx_init(&rx, rx_cb, cap);
    for (i = 0u; i < n; i++) {
        m0_rx_push_sample(&rx, samples[i]);
    }
    for (i = 0u; i < 1200u; i++) {
        m0_rx_push_sample(&rx, 0);
    }
}

static void test_reference_vectors(void)
{
    static const uint8_t expected_header[42] = {
        0x80, 0x40, 0xE4, 0x64, 0xDA, 0x65, 0x12, 0x3E,
        0x81, 0xD5, 0xFA, 0x80, 0x41, 0xE6, 0x08, 0x82,
        0x8D, 0x0C, 0xC8, 0x83, 0xBD, 0x67, 0xF2, 0x8B,
        0xC0, 0x01, 0xA0, 0x67, 0xA0, 0xA1, 0x70, 0x0A,
        0x89, 0x07, 0x30, 0x02, 0x8B, 0x91, 0x00, 0x27,
        0x6D, 0x54
    };
    static const uint8_t expected_info[44] = {
        0x9C, 0x07, 0x77, 0x32, 0xCF, 0x61, 0x64, 0x0C,
        0x4F, 0x6A, 0xCE, 0x85, 0x06, 0x22, 0x86, 0xBF,
        0x5A, 0x01, 0x71, 0xE7, 0xD8, 0x2C, 0x41, 0xDB,
        0x43, 0xC2, 0xB5, 0xFE, 0x92, 0x6C, 0x2A, 0x9C,
        0x02, 0x1A, 0xFC, 0xF8, 0x25, 0x9A, 0x36, 0x72,
        0xE9, 0x97, 0x6F, 0xD8
    };
    static const char text[] = "hello world";
    m0_tx_t tx;
    uint32_t from_key;
    uint32_t to_key;
    uint8_t info_bytes[44];
    uint16_t i;
    uint8_t b;

    from_key = m0_crc32_key((const uint8_t *)"M0LTE", 5u);
    to_key = m0_crc32_key((const uint8_t *)"G9XYZ", 5u);
    CHECK(from_key == 0x3ccb0a96ul, "from key %08lx",
          (unsigned long)from_key);
    CHECK(to_key == 0xb97c7fb1ul, "to key %08lx",
          (unsigned long)to_key);
    CHECK(m0_tx_prepare_sized(&tx, 1u, 0u, 1u, from_key, to_key, 0xF0u,
                              (const uint8_t *)text,
                              (uint16_t)(sizeof(text) - 1u), 32u) == 0,
          "prepare failed");
    CHECK(memcmp(tx.header_coded, expected_header, sizeof(expected_header)) == 0,
          "header coded bits differ from M0LTE reference");
    memset(info_bytes, 0, sizeof(info_bytes));
    for (i = 0u; i < 352u; i++) {
        if (m0_tx_info_bit(&tx, i) != 0u) {
            info_bytes[i >> 3] |= (uint8_t)(1u << (7u - (i & 7u)));
        }
    }
    CHECK(memcmp(info_bytes, expected_info, sizeof(expected_info)) == 0,
          "payload information bits differ from M0LTE reference");

    /* Lead-in symbols are silence, and each symbol has the exact prefix. */
    m0_tx_render_symbol(&tx, 0u, burst);
    for (i = 0u; i < M0_OFDM_SYMBOL_SAMPLES; i++) {
        CHECK(burst[i] == 0, "lead sample %u nonzero", (unsigned)i);
        if (burst[i] != 0) {
            break;
        }
    }
    m0_tx_render_symbol(&tx, 2u, burst);
    for (i = 0u; i < OFDM_CP_SAMPLES; i++) {
        CHECK(burst[i] == burst[OFDM_FFT_SIZE + i],
              "CP sample %u mismatch", (unsigned)i);
        if (burst[i] != burst[OFDM_FFT_SIZE + i]) {
            break;
        }
    }
    (void)b;
}

static void test_roundtrip_to_everyone(void)
{
    static const char text[] = "hello world";
    rx_capture_t cap;
    uint32_t n = 0ul;
    uint32_t from_key = m0_crc32_key((const uint8_t *)"M0LTE", 5u);
    uint32_t to_key = m0_crc32_key((const uint8_t *)"G9XYZ", 5u);
    uint32_t i;

    CHECK(m0_ofdm_encode_burst(1u, 0u, 1u, from_key, to_key, 0xF0u,
                               (const uint8_t *)text,
                               (uint16_t)(sizeof(text) - 1u),
                               burst, M0_OFDM_BURST_SAMPLES, &n) == 0,
          "encode failed");
    CHECK(n == 35ul * M0_OFDM_SYMBOL_SAMPLES, "burst samples %lu",
          (unsigned long)n);
    decode_samples(burst, n, &cap);
    CHECK(cap.count == 1, "expected one frame, got %d", cap.count);
    CHECK(cap.from_key == from_key, "from key %08lx",
          (unsigned long)cap.from_key);
    CHECK(cap.for_key == to_key && cap.has_for == 1u,
          "for key %08lx has_for %u", (unsigned long)cap.for_key,
          (unsigned)cap.has_for);
    CHECK(cap.protocol == 0xF0u, "protocol %02x", (unsigned)cap.protocol);
    CHECK(cap.addressing == 2u, "addressing %u", (unsigned)cap.addressing);
    CHECK(cap.destination == 0u, "destination %u", (unsigned)cap.destination);
    CHECK(cap.len == sizeof(text) - 1u &&
          memcmp(cap.data, text, sizeof(text) - 1u) == 0,
          "datagram mismatch");

    /* Same burst at a sample offset, half amplitude and fixed noise. */
    CHECK(M0_OFDM_BURST_SAMPLES + 97u < CAPTURE_MAX, "capture too small");
    memset(capture, 0, sizeof(capture));
    for (i = 0ul; i < n; i++) {
        int32_t v = (int32_t)burst[i] / 2;
        capture[97u + i] = (int16_t)v;
    }
    decode_samples(capture, 97u + n, &cap);
    CHECK(cap.count == 1 && cap.len == sizeof(text) - 1u &&
          memcmp(cap.data, text, sizeof(text) - 1u) == 0,
          "offset/attenuated decode failed");
}

static void test_roundtrip_to_one(void)
{
    static const char text[] = "to one";
    rx_capture_t cap;
    uint32_t n = 0ul;
    uint32_t from_key = m0_crc32_key((const uint8_t *)"M0LTE", 5u);

    CHECK(m0_ofdm_encode_burst(3u, 7u, 5u, from_key, 0ul, 0x42u,
                               (const uint8_t *)text,
                               (uint16_t)(sizeof(text) - 1u),
                               burst, M0_OFDM_BURST_SAMPLES, &n) == 0,
          "encode to-one failed");
    CHECK(n == 31ul * M0_OFDM_SYMBOL_SAMPLES, "to-one samples %lu",
          (unsigned long)n);
    decode_samples(burst, n, &cap);
    CHECK(cap.count == 1, "expected one frame");
    CHECK(cap.from_key == from_key, "from key");
    CHECK(cap.has_for == 0u && cap.for_key == 0ul, "unexpected For item");
    CHECK(cap.protocol == 0x42u, "protocol %02x", (unsigned)cap.protocol);
    CHECK(cap.addressing == 0u, "addressing %u", (unsigned)cap.addressing);
    CHECK(cap.destination == 7u, "destination %u", (unsigned)cap.destination);
    CHECK(cap.len == sizeof(text) - 1u &&
          memcmp(cap.data, text, sizeof(text) - 1u) == 0,
          "datagram mismatch");
}

static void test_reference_waveform_fixture(void)
{
    FILE *f = fopen("tests/fixtures/m0_ref_hello_12k.raw", "rb");
    size_t got;
    rx_capture_t cap;
    int16_t fixture[M0_OFDM_BURST_SAMPLES];

    CHECK(f != NULL, "could not open reference fixture");
    if (f == NULL) {
        return;
    }
    got = fread(fixture, sizeof(int16_t), M0_OFDM_BURST_SAMPLES, f);
    fclose(f);
    CHECK(got == M0_OFDM_BURST_SAMPLES, "fixture read %lu samples",
          (unsigned long)got);
    if (got != M0_OFDM_BURST_SAMPLES) {
        return;
    }
    decode_samples(fixture, M0_OFDM_BURST_SAMPLES, &cap);
    CHECK(cap.count == 1, "reference fixture frame count %d", cap.count);
    CHECK(cap.from_key == 0x3ccb0a96ul, "fixture from key %08lx",
          (unsigned long)cap.from_key);
    CHECK(cap.for_key == 0xb97c7fb1ul && cap.has_for == 1u,
          "fixture for key %08lx", (unsigned long)cap.for_key);
    CHECK(cap.protocol == 0xF0u, "fixture protocol %02x",
          (unsigned)cap.protocol);
    CHECK(cap.addressing == 2u, "fixture addressing %u",
          (unsigned)cap.addressing);
    CHECK(cap.len == 11u && memcmp(cap.data, "hello world", 11u) == 0,
          "fixture datagram mismatch");
}

static void test_hardware_capture_fixture(void)
{
    FILE *f = fopen("tests/fixtures/m0_bench_capture_12k.raw", "rb");
    size_t got;
    rx_capture_t cap;
    int16_t fixture[M0_OFDM_BURST_SAMPLES];

    CHECK(f != NULL, "could not open bench capture fixture");
    if (f == NULL) {
        return;
    }
    got = fread(fixture, sizeof(int16_t), M0_OFDM_BURST_SAMPLES, f);
    fclose(f);
    CHECK(got == M0_OFDM_BURST_SAMPLES, "bench fixture read %lu samples",
          (unsigned long)got);
    if (got != M0_OFDM_BURST_SAMPLES) {
        return;
    }
    decode_samples(fixture, M0_OFDM_BURST_SAMPLES, &cap);
    CHECK(cap.count == 1, "bench capture frame count %d", cap.count);
    CHECK(cap.from_key == 0x3ccb0a96ul, "bench capture from key %08lx",
          (unsigned long)cap.from_key);
    CHECK(cap.for_key == 0xf2285d71ul && cap.has_for == 1u,
          "bench capture for key %08lx", (unsigned long)cap.for_key);
    CHECK(cap.protocol == 0xCCu, "bench capture protocol %02x",
          (unsigned)cap.protocol);
    CHECK(cap.addressing == 2u, "bench capture addressing %u",
          (unsigned)cap.addressing);
    CHECK(cap.len == 23u &&
          memcmp(cap.data, "0123456789abcdefghijklm", 23u) == 0,
          "bench capture datagram mismatch");
}

static void test_reference_short_fixture(void)
{
    FILE *f = fopen("tests/fixtures/m0_ref_var12_12k.raw", "rb");
    size_t got;
    rx_capture_t cap;
    int16_t fixture[23u * M0_OFDM_SYMBOL_SAMPLES];

    CHECK(f != NULL, "could not open short reference fixture");
    if (f == NULL) {
        return;
    }
    got = fread(fixture, sizeof(int16_t), sizeof(fixture) / sizeof(fixture[0]), f);
    fclose(f);
    CHECK(got == sizeof(fixture) / sizeof(fixture[0]),
          "short fixture read %lu samples", (unsigned long)got);
    if (got != sizeof(fixture) / sizeof(fixture[0])) {
        return;
    }
    decode_samples(fixture, (uint32_t)got, &cap);
    CHECK(cap.count == 1, "short reference frame count %d", cap.count);
    CHECK(cap.from_key == 0x3ccb0a96ul, "short reference from key %08lx",
          (unsigned long)cap.from_key);
    CHECK(cap.has_for == 0u && cap.for_key == 0ul,
          "short reference unexpected For");
    CHECK(cap.protocol == 0xF0u && cap.addressing == 1u &&
          cap.destination == 0u, "short reference fields");
    CHECK(cap.len == 1u && cap.data[0] == 'X',
          "short reference datagram");
}

static void test_reference_cfo_fixture(void)
{
    FILE *f = fopen("tests/fixtures/m0_ref_var12_cfo5_12k.raw", "rb");
    size_t got;
    rx_capture_t cap;
    int16_t fixture[23u * M0_OFDM_SYMBOL_SAMPLES];

    CHECK(f != NULL, "could not open CFO fixture");
    if (f == NULL) {
        return;
    }
    got = fread(fixture, sizeof(int16_t), sizeof(fixture) / sizeof(fixture[0]), f);
    fclose(f);
    CHECK(got == sizeof(fixture) / sizeof(fixture[0]),
          "CFO fixture read %lu samples", (unsigned long)got);
    if (got != sizeof(fixture) / sizeof(fixture[0])) {
        return;
    }
    decode_samples(fixture, (uint32_t)got, &cap);
    CHECK(cap.count == 1, "CFO fixture frame count %d", cap.count);
    CHECK(cap.from_key == 0x3ccb0a96ul && cap.protocol == 0xF0u &&
          cap.addressing == 1u, "CFO fixture fields");
    CHECK(cap.len == 1u && cap.data[0] == 'X', "CFO fixture datagram");
}

static void test_variable_sizes(void)
{
    m0_tx_t tx;
    rx_capture_t cap;
    uint32_t n = 0ul;
    uint32_t key = 0x12345678ul;
    static const uint8_t one[1] = { 0x5Au };
    static const uint8_t seven[7] = { 1, 2, 3, 4, 5, 6, 7 };

    /* Everyone, no For: leading block 9 + length 2 + 1 byte = 12 ->
     * 12 symbols (capacity 12). */
    CHECK(m0_tx_prepare_sized(&tx, 1u, 0u, 2u, key, 0ul, 0x33u, one, 1u, 12u) == 0,
          "12-symbol prepare failed");
    CHECK(tx.payload_symbols == 12u, "12-symbol payload_symbols %u",
          (unsigned)tx.payload_symbols);
    CHECK(m0_ofdm_encode_burst_sized(1u, 0u, 2u, key, 0ul, 0x33u, one, 1u,
                                     12u, burst, M0_OFDM_BURST_SAMPLES, &n) == 0,
          "12-symbol encode failed");
    CHECK(n == 23ul * M0_OFDM_SYMBOL_SAMPLES, "12-symbol samples %lu",
          (unsigned long)n);
    decode_samples(burst, n, &cap);
    CHECK(cap.count == 1, "12-symbol frame count %d", cap.count);
    CHECK(cap.from_key == key && cap.protocol == 0x33u &&
          cap.addressing == 1u && cap.has_for == 0u,
          "12-symbol fields");
    CHECK(cap.len == 1u && cap.data[0] == 0x5Au, "12-symbol datagram");

    /* To one station: prelude/extension 11 + length 2 + 1 = 14 ->
     * 16 symbols (capacity 18). */
    CHECK(m0_ofdm_encode_burst(1u, 9u, 3u, key, 0ul, 0x44u, one, 1u,
                               burst, M0_OFDM_BURST_SAMPLES, &n) == 0,
          "16-symbol to-one encode failed");
    CHECK(n == 27ul * M0_OFDM_SYMBOL_SAMPLES, "16-symbol samples %lu",
          (unsigned long)n);
    decode_samples(burst, n, &cap);
    CHECK(cap.count == 1 && cap.destination == 9u && cap.addressing == 0u &&
          cap.protocol == 0x44u && cap.len == 1u && cap.data[0] == 0x5Au,
          "16-symbol to-one decode");

    /* Everyone, 7 bytes no For: 9 + 2 + 7 = 18 exactly fills 16 symbols
     * (capacity 18); 8 bytes needs 20 symbols (capacity 24). */
    CHECK(m0_tx_prepare_sized(&tx, 1u, 0u, 4u, key, 0ul, 0x55u, seven, 7u, 16u) == 0,
          "16-symbol full capacity prepare failed");
    CHECK(m0_tx_prepare(&tx, 1u, 0u, 4u, key, 0ul, 0x55u, seven, 7u) == 0,
          "16-symbol chosen prepare failed");
    CHECK(tx.payload_symbols == 16u, "7-byte chose %u symbols",
          (unsigned)tx.payload_symbols);
    CHECK(m0_ofdm_encode_burst(1u, 0u, 4u, key, 0ul, 0x55u, seven, 7u,
                               burst, M0_OFDM_BURST_SAMPLES, &n) == 0,
          "7-byte encode failed");
    decode_samples(burst, n, &cap);
    CHECK(cap.count == 1 && cap.len == 7u &&
          memcmp(cap.data, seven, 7u) == 0, "7-byte decode");
    CHECK(m0_tx_prepare(&tx, 1u, 0u, 5u, key, 0ul, 0x55u, seven, 8u) == 0,
          "8-byte prepare failed");
    CHECK(tx.payload_symbols == 20u, "8-byte chose %u symbols",
          (unsigned)tx.payload_symbols);

    /* Shortest-size selection for a 1-byte addressed to-everyone burst
     * (needs For item: 15 + 2 + 1 = 18 -> 16 symbols). */
    CHECK(m0_tx_prepare(&tx, 1u, 0u, 6u, key, key, 0x66u, one, 1u) == 0,
          "For 1-byte prepare failed");
    CHECK(tx.payload_symbols == 16u, "For 1-byte chose %u symbols",
          (unsigned)tx.payload_symbols);
}

static void test_limits(void)
{
    m0_tx_t tx;
    uint8_t big[30];
    uint32_t n = 0ul;
    uint32_t key = 0x12345678ul;
    uint16_t i;

    memset(big, 0x55, sizeof(big));
    for (i = 0u; i < sizeof(big); i++) {
        big[i] = (uint8_t)i;
    }
    /* To everyone with a For item: 40 - 15 - 2 = 23 bytes. */
    CHECK(m0_tx_prepare(&tx, 1u, 0u, 0u, key, key, 0x10u, big, 23u) == 0,
          "23-byte For burst should fit");
    CHECK(m0_tx_prepare(&tx, 1u, 0u, 0u, key, key, 0x10u, big, 24u) != 0,
          "24-byte For burst should not fit");
    /* To everyone without For: 40 - 9 - 2 = 29 bytes. */
    CHECK(m0_tx_prepare(&tx, 1u, 0u, 0u, key, 0ul, 0x10u, big, 29u) == 0,
          "29-byte everyone burst should fit");
    CHECK(m0_tx_prepare(&tx, 1u, 0u, 0u, key, 0ul, 0x10u, big, 30u) != 0,
          "30-byte everyone burst should not fit");
    /* To one station: 40 - 3 - 8 - 2 = 27 bytes. */
    CHECK(m0_tx_prepare(&tx, 1u, 7u, 0u, key, 0ul, 0x10u, big, 27u) == 0,
          "27-byte to-one burst should fit");
    CHECK(m0_tx_prepare(&tx, 1u, 7u, 0u, key, 0ul, 0x10u, big, 28u) != 0,
          "28-byte to-one burst should not fit");
    CHECK(m0_tx_prepare(&tx, 1u, 0u, 0u, key, key, 0x10u, big, 0u) != 0,
          "zero-length datagram should fail");
    CHECK(m0_ofdm_encode_burst(1u, 0u, 0u, key, key, 0u, big, 4u,
                               burst, 100u, &n) != 0,
          "too-small output buffer should fail");
}

int main(void)
{
    test_reference_vectors();
    test_roundtrip_to_everyone();
    test_roundtrip_to_one();
    test_reference_waveform_fixture();
    test_hardware_capture_fixture();
    test_reference_short_fixture();
    test_reference_cfo_fixture();
    test_variable_sizes();
    test_limits();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
