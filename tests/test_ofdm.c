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

#define CAPTURE_MAX (M0_OFDM_BURST_SAMPLES + 2000u)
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
    uint8_t data[192];
    int report_count;
    uint8_t report_sender;
    uint8_t report_destination;
    uint8_t report_recommended;
    uint8_t report_failed;
    uint8_t report_wanted;
    uint8_t report_not_held;
    int link_count;
    uint8_t link_sender;
    uint8_t link_destination;
    uint8_t link_flags;
    uint8_t link_recommended;
    uint16_t link_capability;
    int ident_count;
    uint8_t ident_sender;
    uint8_t ident_len;
    uint8_t ident_callsign[16];
    uint16_t ident_capability;
    uint8_t ident_id_valid;
    uint32_t ident_id;
    uint8_t ident_clash_valid;
    uint8_t ident_clash_number;
    uint32_t ident_clash_id;
#if M0_OFDM_ENABLE_Z32
    m0_rx_t *rx;
    uint8_t has_tune;
    uint8_t tune_item;
#endif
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

static void report_cb(void *user, uint8_t sender, uint8_t destination,
                      uint8_t recommended_format, uint8_t failed,
                      uint8_t report_wanted, uint8_t not_held)
{
    rx_capture_t *cap = (rx_capture_t *)user;
    cap->report_count++;
    cap->report_sender = sender;
    cap->report_destination = destination;
    cap->report_recommended = recommended_format;
    cap->report_failed = failed;
    cap->report_wanted = report_wanted;
    cap->report_not_held = not_held;
}

static void link_cb(void *user, uint8_t sender, uint8_t destination,
                    uint8_t flags, uint8_t recommended_format,
                    uint16_t capability)
{
    rx_capture_t *cap = (rx_capture_t *)user;
    cap->link_count++;
    cap->link_sender = sender;
    cap->link_destination = destination;
    cap->link_flags = flags;
    cap->link_recommended = recommended_format;
    cap->link_capability = capability;
#if M0_OFDM_ENABLE_Z32
    cap->has_tune = m0_rx_has_tune_item(cap->rx);
    cap->tune_item = m0_rx_tune_item(cap->rx);
#endif
}

static void ident_cb(void *user, uint8_t sender, const uint8_t *callsign,
                     uint8_t callsign_len, uint16_t capability,
                     uint8_t station_id_valid, uint32_t station_id,
                     uint8_t clash_valid, uint8_t clash_number,
                     uint32_t clash_id)
{
    rx_capture_t *cap = (rx_capture_t *)user;
    cap->ident_count++;
    cap->ident_sender = sender;
    cap->ident_len = callsign_len;
    cap->ident_capability = capability;
    cap->ident_id_valid = station_id_valid;
    cap->ident_id = station_id;
    cap->ident_clash_valid = clash_valid;
    cap->ident_clash_number = clash_number;
    cap->ident_clash_id = clash_id;
#if M0_OFDM_ENABLE_Z32
    cap->has_tune = m0_rx_has_tune_item(cap->rx);
    cap->tune_item = m0_rx_tune_item(cap->rx);
#endif
    if (callsign_len <= sizeof(cap->ident_callsign)) {
        memcpy(cap->ident_callsign, callsign, callsign_len);
    }
}

static void decode_samples(const int16_t *samples, uint32_t n,
                           rx_capture_t *cap)
{
    m0_rx_t rx;
    uint32_t i;

    memset(cap, 0, sizeof(*cap));
#if M0_OFDM_ENABLE_Z32
    cap->rx = &rx;
#endif
    m0_rx_init(&rx, rx_cb, cap);
    m0_rx_set_report_callback(&rx, report_cb);
    m0_rx_set_link_callback(&rx, link_cb);
    m0_rx_set_identification_callback(&rx, ident_cb);
    for (i = 0u; i < n; i++) {
        m0_rx_push_sample(&rx, samples[i]);
    }
    for (i = 0u; i < 3000u; i++) {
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
    const uint32_t samples = 43u * M0_OFDM_SYMBOL_SAMPLES;
    int16_t fixture[43u * M0_OFDM_SYMBOL_SAMPLES];

    CHECK(f != NULL, "could not open reference fixture");
    if (f == NULL) {
        return;
    }
    got = fread(fixture, sizeof(int16_t), samples, f);
    fclose(f);
    CHECK(got == samples, "fixture read %lu samples",
          (unsigned long)got);
    if (got != samples) {
        return;
    }
    decode_samples(fixture, samples, &cap);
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
    const uint32_t samples = 43u * M0_OFDM_SYMBOL_SAMPLES;
    int16_t fixture[43u * M0_OFDM_SYMBOL_SAMPLES];

    CHECK(f != NULL, "could not open bench capture fixture");
    if (f == NULL) {
        return;
    }
    got = fread(fixture, sizeof(int16_t), samples, f);
    fclose(f);
    CHECK(got == samples, "bench fixture read %lu samples",
          (unsigned long)got);
    if (got != samples) {
        return;
    }
    decode_samples(fixture, samples, &cap);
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
    static const struct {
        const char *path;
        int offset_hz;
    } cases[] = {
        { "tests/fixtures/m0_ref_var12_cfo5_12k.raw", 5 },
        { "tests/fixtures/m0_ref_var12_cfo6_12k.raw", 6 },
        { "tests/fixtures/m0_ref_var12_cfo_m6_12k.raw", -6 },
        { "tests/fixtures/m0_ref_var12_cfo12_12k.raw", 12 },
        { "tests/fixtures/m0_ref_var12_cfo_m12_12k.raw", -12 },
        { "tests/fixtures/m0_ref_var12_cfo25_12k.raw", 25 },
        { "tests/fixtures/m0_ref_var12_cfo_m25_12k.raw", -25 },
        { "tests/fixtures/m0_ref_var12_cfo50_12k.raw", 50 },
        { "tests/fixtures/m0_ref_var12_cfo_m50_12k.raw", -50 },
        { "tests/fixtures/m0_ref_var12_cfo100_12k.raw", 100 },
        { "tests/fixtures/m0_ref_var12_cfo_m100_12k.raw", -100 },
        { "tests/fixtures/m0_ref_var12_cfo120_12k.raw", 120 },
        { "tests/fixtures/m0_ref_var12_cfo_m120_12k.raw", -120 }
    };
    int ci;

    for (ci = 0; ci < (int)(sizeof(cases) / sizeof(cases[0])); ci++) {
        FILE *f = fopen(cases[ci].path, "rb");
        size_t got;
        uint32_t n = 23u * M0_OFDM_SYMBOL_SAMPLES;
        rx_capture_t cap;
        int16_t fixture[23u * M0_OFDM_SYMBOL_SAMPLES];
        char tag[80];

        snprintf(tag, sizeof(tag), "CFO %d Hz", cases[ci].offset_hz);
        CHECK(f != NULL, "%s: could not open fixture", tag);
        if (f == NULL) {
            continue;
        }
        got = fread(fixture, sizeof(int16_t), n, f);
        fclose(f);
        CHECK(got == n, "%s: read %lu samples", tag,
              (unsigned long)got);
        if (got != n) {
            continue;
        }
        decode_samples(fixture, n, &cap);
        CHECK(cap.count == 1, "%s: frame count %d", tag, cap.count);
        CHECK(cap.from_key == 0x3ccb0a96ul && cap.protocol == 0xF0u &&
              cap.addressing == 1u, "%s: fields", tag);
        CHECK(cap.len == 1u && cap.data[0] == 'X',
              "%s: datagram", tag);
    }
}

static void test_reference_cfo_other_formats(void)
{
    static int16_t fmt198[M0_OFDM_BURST_SAMPLES];
    static int16_t hello[M0_OFDM_BURST_SAMPLES];
    rx_capture_t cap;
    FILE *f;
    size_t got;
    int i;
    static const struct {
        const char *path;
        uint32_t samples;
    } cases[2] = {
        { "tests/fixtures/m0_ref_fmt198_8_cfo100_12k.raw",
          19u * M0_OFDM_SYMBOL_SAMPLES },
        { "tests/fixtures/m0_ref_fmt198_8_cfo_m100_12k.raw",
          19u * M0_OFDM_SYMBOL_SAMPLES }
    };

    for (i = 0; i < 2; i++) {
        f = fopen(cases[i].path, "rb");
        CHECK(f != NULL, "open %s", cases[i].path);
        if (f == NULL) {
            continue;
        }
        got = fread(fmt198, sizeof(int16_t), cases[i].samples, f);
        fclose(f);
        CHECK(got == cases[i].samples, "%s samples %lu", cases[i].path,
              (unsigned long)got);
        if (got != cases[i].samples) {
            continue;
        }
        decode_samples(fmt198, (uint32_t)got, &cap);
        CHECK(cap.count == 1, "%s frame count %d", cases[i].path, cap.count);
        CHECK(cap.from_key == 0x01020304ul && cap.protocol == 0xCCu &&
              cap.addressing == 1u && cap.len == 4u &&
              memcmp(cap.data, "QPSK", 4u) == 0,
              "%s payload fields", cases[i].path);
    }

    {
        static const char *paths[2] = {
            "tests/fixtures/m0_ref_hello_cfo100_12k.raw",
            "tests/fixtures/m0_ref_hello_cfo_m100_12k.raw"
        };
        uint32_t samples = 43u * M0_OFDM_SYMBOL_SAMPLES;
        for (i = 0; i < 2; i++) {
            f = fopen(paths[i], "rb");
            CHECK(f != NULL, "open %s", paths[i]);
            if (f == NULL) {
                continue;
            }
            got = fread(hello, sizeof(int16_t), samples, f);
            fclose(f);
            CHECK(got == samples, "%s samples %lu", paths[i],
                  (unsigned long)got);
            if (got != samples) {
                continue;
            }
            decode_samples(hello, (uint32_t)got, &cap);
            CHECK(cap.count == 1, "%s frame count %d", paths[i], cap.count);
            CHECK(cap.from_key == 0x3ccb0a96ul && cap.protocol == 0xF0u &&
                  cap.addressing == 2u && cap.len == 11u &&
                  memcmp(cap.data, "hello world", 11u) == 0,
                  "%s payload fields", paths[i]);
        }
    }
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
    uint8_t big[192];
    uint32_t n = 0ul;
    uint32_t key = 0x12345678ul;
    uint16_t i;

    memset(big, 0x55, sizeof(big));
    for (i = 0u; i < sizeof(big); i++) {
        big[i] = (uint8_t)i;
    }
#if M0_OFDM_ENABLE_Z32
    /* Format 192 at 136 symbols (single Z=64 block) carries 186 payload bytes:
     * the largest to-everyone For room is 169, without For 175, to-one
     * 171 with the worst-case capability prelude. */
    CHECK(m0_link_datagram_room(192u, 0u, 1u) == 169u,
          "Z32 For room");
    CHECK(m0_link_datagram_room(192u, 0u, 0u) == 175u,
          "Z32 everyone room");
    CHECK(m0_link_datagram_room(192u, 1u, 0u) == 171u,
          "Z32 to-one room");
    CHECK(m0_tx_prepare(&tx, 1u, 0u, 0u, key, key, 0x10u, big, 169u) == 0,
          "Z32 169-byte For burst should fit");
    CHECK(m0_tx_prepare(&tx, 1u, 0u, 0u, key, key, 0x10u, big, 170u) != 0,
          "Z32 170-byte For burst should not fit");
    CHECK(m0_tx_prepare(&tx, 1u, 0u, 0u, key, 0ul, 0x10u, big, 175u) == 0,
          "Z32 175-byte everyone burst should fit");
    CHECK(m0_tx_prepare(&tx, 1u, 0u, 0u, key, 0ul, 0x10u, big, 176u) != 0,
          "Z32 176-byte everyone burst should not fit");
    CHECK(m0_tx_prepare(&tx, 1u, 7u, 0u, key, 0ul, 0x10u, big, 173u) == 0,
          "Z32 173-byte to-one burst should fit");
    CHECK(m0_tx_prepare(&tx, 1u, 7u, 0u, key, 0ul, 0x10u, big, 174u) != 0,
          "Z32 174-byte to-one burst should not fit");
#else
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
#endif
    CHECK(m0_tx_prepare(&tx, 1u, 0u, 0u, key, key, 0x10u, big, 0u) != 0,
          "zero-length datagram should fail");
    CHECK(m0_ofdm_encode_burst(1u, 0u, 0u, key, key, 0u, big, 4u,
                               burst, 100u, &n) != 0,
          "too-small output buffer should fail");
}

static void test_reference_multiformat_fixtures(void)
{
    rx_capture_t cap;
    int16_t fixture[48u * M0_OFDM_SYMBOL_SAMPLES];
    static const struct {
        const char *path;
        uint32_t samples;
        uint8_t format;
        uint32_t from_key;
        uint8_t protocol;
        const char *text;
    } cases[2] = {
        { "tests/fixtures/m0_ref_fmt193_12k.raw", 23u * M0_OFDM_SYMBOL_SAMPLES,
          193u, 0x12345678ul, 0x33u, "Hi!" },
        { "tests/fixtures/m0_ref_fmt198_8_12k.raw", 19u * M0_OFDM_SYMBOL_SAMPLES,
          198u, 0x01020304ul, 0xCCu, "QPSK" }
    };
    int i;

    CHECK(m0_format_supported(192u) && m0_format_supported(198u) &&
          !m0_format_supported(191u) && !m0_format_supported(199u),
          "format support table");
#if M0_OFDM_ENABLE_Z32
    CHECK(m0_format_max_symbols(192u) == 136u &&
          m0_format_max_symbols(193u) == 120u &&
          m0_format_max_symbols(194u) == 104u &&
          m0_format_max_symbols(195u) == 88u &&
          m0_format_max_symbols(196u) == 80u &&
          m0_format_max_symbols(197u) == 72u &&
          m0_format_max_symbols(198u) == 64u, "Z32 format symbol maxima");
    CHECK(m0_format_constellation_bits(197u) == 1u &&
          m0_format_constellation_bits(198u) == 2u, "format constellations");
    CHECK(m0_format_info_bits(193u, 12u) == 152u &&
          m0_format_info_bits(198u, 16u) == 376u &&
          m0_format_info_bits(193u, 60u) == 760u &&
          m0_format_info_bits(192u, 68u) == 760u &&
          m0_format_info_bits(198u, 32u) == 752u &&
          m0_format_info_bits(192u, 136u) == 1520u &&
          m0_format_info_bits(198u, 64u) == 1504u &&
          m0_format_info_bits(193u, 124u) == 0u, "Z32 format info bits");
    CHECK(m0_format_capacity(192u) == 186u &&
          m0_format_capacity(192u) == 186u &&
          m0_format_capacity(194u) == 182u &&
          m0_format_capacity(195u) == 174u &&
          m0_format_capacity(197u) == 183u &&
          m0_format_capacity(198u) == 184u &&
          m0_format_capacity(199u) == 0u, "Z32 format capacities");
    CHECK(m0_link_datagram_room(192u, 1u, 0u) == 171u &&
          m0_link_datagram_room(194u, 1u, 0u) == 167u &&
          m0_link_datagram_room(195u, 1u, 0u) == 159u &&
          m0_link_datagram_room(197u, 1u, 0u) == 168u &&
          m0_link_datagram_room(198u, 1u, 0u) == 169u &&
          m0_link_datagram_room(192u, 0u, 1u) == 169u &&
          m0_link_datagram_room(192u, 0u, 0u) == 175u,
          "Z32 datagram rooms");
    CHECK(m0_link_burst_room(192u, 1u, 0u) == 173u &&
          m0_link_burst_room(195u, 1u, 0u) == 161u &&
          m0_link_burst_room(192u, 0u, 1u) == 171u &&
          m0_link_burst_room(192u, 0u, 0u) == 177u,
          "Z32 burst rooms");
#else
    CHECK(m0_format_max_symbols(192u) == 32u &&
          m0_format_max_symbols(195u) == 24u &&
          m0_format_max_symbols(198u) == 16u, "format symbol maxima");
    CHECK(m0_format_constellation_bits(197u) == 1u &&
          m0_format_constellation_bits(198u) == 2u, "format constellations");
    CHECK(m0_format_info_bits(193u, 12u) == 152u &&
          m0_format_info_bits(198u, 16u) == 376u &&
          m0_format_info_bits(193u, 32u) == 0u, "format info bits");
    CHECK(m0_format_capacity(192u) == 40u &&
          m0_format_capacity(194u) == 39u &&
          m0_format_capacity(195u) == 44u &&
          m0_format_capacity(197u) == 37u &&
          m0_format_capacity(198u) == 43u &&
          m0_format_capacity(199u) == 0u, "format capacities");
    CHECK(m0_link_datagram_room(192u, 1u, 0u) == 27u &&
          m0_link_datagram_room(194u, 1u, 0u) == 26u &&
          m0_link_datagram_room(195u, 1u, 0u) == 31u &&
          m0_link_datagram_room(197u, 1u, 0u) == 24u &&
          m0_link_datagram_room(198u, 1u, 0u) == 30u &&
          m0_link_datagram_room(192u, 0u, 1u) == 23u &&
          m0_link_datagram_room(192u, 0u, 0u) == 29u,
          "datagram rooms");
    CHECK(m0_link_burst_room(192u, 1u, 0u) == 29u &&
          m0_link_burst_room(195u, 1u, 0u) == 33u &&
          m0_link_burst_room(192u, 0u, 1u) == 25u &&
          m0_link_burst_room(192u, 0u, 0u) == 31u,
          "burst rooms");
#endif

    for (i = 0; i < 2; i++) {
        FILE *f = fopen(cases[i].path, "rb");
        size_t got;
        uint16_t want_len = (uint16_t)strlen(cases[i].text);

        CHECK(f != NULL, "open %s", cases[i].path);
        if (f == NULL) {
            continue;
        }
        got = fread(fixture, sizeof(int16_t), cases[i].samples, f);
        fclose(f);
        CHECK(got == cases[i].samples, "%s samples %lu",
              cases[i].path, (unsigned long)got);
        if (got != cases[i].samples) {
            continue;
        }
        decode_samples(fixture, (uint32_t)got, &cap);
        CHECK(cap.count == 1, "%s frame count %d", cases[i].path, cap.count);
        CHECK(cap.from_key == cases[i].from_key &&
              cap.protocol == cases[i].protocol &&
              cap.addressing == 1u && cap.destination == 0u &&
              cap.len == want_len &&
              memcmp(cap.data, cases[i].text, want_len) == 0,
              "%s payload fields", cases[i].path);
        CHECK(cap.link_count == 1 && cap.link_sender == 2u + (uint8_t)(i * 2) &&
              cap.link_destination == 0u && cap.link_flags == 0u,
              "%s link callback", cases[i].path);
    }
}

static void test_reference_report_fixture(void)
{
    rx_capture_t cap;
    int16_t fixture[11u * M0_OFDM_SYMBOL_SAMPLES];
    FILE *f = fopen("tests/fixtures/m0_ref_report194_12k.raw", "rb");
    size_t got;

    CHECK(f != NULL, "open report fixture");
    if (f == NULL) {
        return;
    }
    got = fread(fixture, sizeof(int16_t), 11u * M0_OFDM_SYMBOL_SAMPLES, f);
    fclose(f);
    CHECK(got == 11u * M0_OFDM_SYMBOL_SAMPLES, "report fixture samples %lu",
          (unsigned long)got);
    if (got != 11u * M0_OFDM_SYMBOL_SAMPLES) {
        return;
    }
    decode_samples(fixture, (uint32_t)got, &cap);
    CHECK(cap.count == 0, "report produced a data frame");
    CHECK(cap.report_count == 1 && cap.report_sender == 5u &&
          cap.report_destination == 6u &&
          cap.report_recommended == 194u && cap.report_failed == 1u &&
          cap.report_wanted == 1u && cap.report_not_held == 1u,
          "report fields %d s%u d%u r%u f%u w%u n%u", cap.report_count,
          (unsigned)cap.report_sender, (unsigned)cap.report_destination,
          (unsigned)cap.report_recommended, (unsigned)cap.report_failed,
          (unsigned)cap.report_wanted, (unsigned)cap.report_not_held);
}

static void test_reference_prelude_fixture(void)
{
    rx_capture_t cap;
    int16_t fixture[23u * M0_OFDM_SYMBOL_SAMPLES];
    FILE *f = fopen("tests/fixtures/m0_ref_prelude194_12k.raw", "rb");
    size_t got;

    CHECK(f != NULL, "open prelude fixture");
    if (f == NULL) {
        return;
    }
    got = fread(fixture, sizeof(int16_t), 23u * M0_OFDM_SYMBOL_SAMPLES, f);
    fclose(f);
    CHECK(got == 23u * M0_OFDM_SYMBOL_SAMPLES, "prelude fixture samples %lu",
          (unsigned long)got);
    if (got != 23u * M0_OFDM_SYMBOL_SAMPLES) {
        return;
    }
    decode_samples(fixture, (uint32_t)got, &cap);
    CHECK(cap.count == 1 && cap.from_key == 0x3ccb0a96ul &&
          cap.protocol == 0xF0u && cap.addressing == 0u &&
          cap.destination == 9u && cap.len == 3u &&
          memcmp(cap.data, "Hi!", 3u) == 0, "prelude frame");
    CHECK(cap.link_count == 1 && cap.link_sender == 7u &&
          cap.link_destination == 9u &&
          (cap.link_flags & 0xA8u) == 0xA8u &&
          (cap.link_flags & 0x20u) != 0u &&
          cap.link_recommended == 195u && cap.link_capability == 0u,
          "prelude link callback flags %02x rec %u",
          (unsigned)cap.link_flags, (unsigned)cap.link_recommended);
}

static void test_reference_identification_fixture(void)
{
    rx_capture_t cap;
    int16_t fixture[27u * M0_OFDM_SYMBOL_SAMPLES];
    FILE *f = fopen("tests/fixtures/m0_ref_ident192_12k.raw", "rb");
    size_t got;

    CHECK(f != NULL, "open identification fixture");
    if (f == NULL) {
        return;
    }
    got = fread(fixture, sizeof(int16_t), 27u * M0_OFDM_SYMBOL_SAMPLES, f);
    fclose(f);
    CHECK(got == 27u * M0_OFDM_SYMBOL_SAMPLES,
          "identification fixture samples %lu", (unsigned long)got);
    if (got != 27u * M0_OFDM_SYMBOL_SAMPLES) {
        return;
    }
    decode_samples(fixture, (uint32_t)got, &cap);
    CHECK(cap.count == 0 && cap.link_count == 0 && cap.report_count == 0,
          "identification produced data/link/report callbacks");
    CHECK(cap.ident_count == 1 && cap.ident_sender == 8u &&
          cap.ident_len == 7u &&
          memcmp(cap.ident_callsign, "M0LTE-1", 7u) == 0 &&
          cap.ident_capability == 0x0123u,
          "identification fields count %d sender %u len %u cap %04x",
          cap.ident_count, (unsigned)cap.ident_sender,
          (unsigned)cap.ident_len, (unsigned)cap.ident_capability);
}

static void test_all_formats_roundtrip(void)
{
    static const uint8_t formats[7] = { 192u, 193u, 194u, 195u, 196u, 197u, 198u };
    uint32_t key = 0x12345678ul;
    uint8_t msg[40];
    uint16_t i;
    int fi;

    for (i = 0u; i < sizeof(msg); i++) {
        msg[i] = (uint8_t)(0x20u + ((i * 7u) % 90u));
    }
    for (fi = 0; fi < 7; fi++) {
        uint8_t fmt = formats[fi];
        uint8_t maxsym = m0_format_max_symbols(fmt);
        uint8_t sym;
        for (sym = 4u; sym <= maxsym; sym = (uint8_t)(sym + 4u)) {
            uint16_t info = m0_format_info_bits(fmt, sym);
            uint16_t capacity = (uint16_t)((info - 32u) / 8u);
            uint16_t dlen;
            uint32_t n = 0ul;
            rx_capture_t cap;
            char tag[64];

            if (capacity < 12u) {
                continue; /* cannot hold the minimum to-everyone block + datagram */
            }
            dlen = (uint16_t)(capacity - 11u);
            if (dlen > sizeof(msg)) {
                dlen = sizeof(msg);
            }
            if (m0_ofdm_encode_burst_format_ex(fmt, 1u, 0u, 4u, key, 0ul,
                                               0x55u, NULL, msg, dlen, sym,
                                               burst, M0_OFDM_BURST_SAMPLES,
                                               &n) != 0) {
                CHECK(0, "encode fmt %u sym %u", (unsigned)fmt, (unsigned)sym);
                continue;
            }
            CHECK(n == (uint32_t)(11u + sym) * M0_OFDM_SYMBOL_SAMPLES,
                  "encode samples fmt %u sym %u: %lu", (unsigned)fmt,
                  (unsigned)sym, (unsigned long)n);
            decode_samples(burst, n, &cap);
            snprintf(tag, sizeof(tag), "fmt %u sym %u", (unsigned)fmt,
                     (unsigned)sym);
            CHECK(cap.count == 1, "%s count %d", tag, cap.count);
            CHECK(cap.count == 1 && cap.from_key == key &&
                  cap.protocol == 0x55u && cap.addressing == 1u &&
                  cap.len == dlen && memcmp(cap.data, msg, dlen) == 0,
                  "%s payload", tag);
        }
        {
            uint32_t n = 0ul;
            rx_capture_t cap;
            CHECK(m0_ofdm_encode_burst_format(fmt, 2u, 0u, 5u, key, key,
                                              0x77u, msg, 4u, burst,
                                              M0_OFDM_BURST_SAMPLES, &n) == 0,
                  "auto encode fmt %u", (unsigned)fmt);
            decode_samples(burst, n, &cap);
            CHECK(cap.count == 1 && cap.has_for == 1u &&
                  cap.for_key == key && cap.addressing == 2u &&
                  cap.len == 4u && memcmp(cap.data, msg, 4u) == 0,
                  "auto decode fmt %u", (unsigned)fmt);
        }
    }
    CHECK(m0_ofdm_encode_burst_format_ex(191u, 1u, 0u, 0u, key, 0ul, 0u,
                                         NULL, msg, 4u, 0u, burst,
                                         M0_OFDM_BURST_SAMPLES, NULL) != 0,
          "unsupported format rejected");
    CHECK(m0_tx_prepare_format_sized(NULL, 193u, 1u, 0u, 0u, key, 0ul, 0u,
                                     msg, 4u, 8u) != 0, "null tx rejected");
    CHECK(m0_format_rate_bps(192u) == 255u &&
          m0_format_rate_bps(198u) == 535u, "format rates");
}

static void test_report_and_prelude_roundtrip(void)
{
    uint32_t n = 0ul;
    rx_capture_t cap;
    m0_prelude_t pre;
    uint8_t msg[32] = { 0x48u, 0x69u, 0x21u, 0x00u };

    CHECK(m0_ofdm_encode_report(5u, 6u, 194u, 1u, 1u, 1u, burst,
                                M0_OFDM_BURST_SAMPLES, &n) == 0,
          "report encode");
    CHECK(n == 11ul * M0_OFDM_SYMBOL_SAMPLES, "report samples %lu",
          (unsigned long)n);
    decode_samples(burst, n, &cap);
    CHECK(cap.count == 0 && cap.report_count == 1 &&
          cap.report_sender == 5u && cap.report_destination == 6u &&
          cap.report_recommended == 194u && cap.report_failed == 1u &&
          cap.report_wanted == 1u && cap.report_not_held == 1u,
          "report roundtrip");

    memset(&pre, 0, sizeof(pre));
    pre.report_wanted = 1u;
    pre.has_recommended = 1u;
    pre.recommended_format = 196u;
    pre.has_capability = 1u;
    pre.capability = 0x0123u;
    pre.failed = 1u;
    CHECK(m0_ofdm_encode_burst_format_ex(194u, 2u, 9u, 6u, 0x3ccb0a96ul,
                                         0ul, 0xF0u, &pre, msg, 3u, 0u,
                                         burst, M0_OFDM_BURST_SAMPLES, &n) == 0,
          "prelude encode");
    decode_samples(burst, n, &cap);
    CHECK(cap.count == 1 && cap.destination == 9u &&
          cap.addressing == 0u && cap.len == 3u &&
          memcmp(cap.data, msg, 3u) == 0, "prelude frame");
    CHECK(cap.link_count == 1 && cap.link_flags == 0xF8u &&
          cap.link_recommended == 196u && cap.link_capability == 0x0123u &&
          cap.link_sender == 2u && cap.link_destination == 9u,
          "prelude callback flags %02x rec %u cap %04x",
          (unsigned)cap.link_flags, (unsigned)cap.link_recommended,
          (unsigned)cap.link_capability);

    /* Capability word costs two more payload bytes; 27 bytes fits the
     * default to-one layout exactly but not with the extra word. */
    memset(msg, 0x5A, sizeof(msg));
    CHECK(m0_tx_prepare_ex(NULL, 192u, 1u, 9u, 0u, 0x12345678ul, 0ul, 0x44u,
                           NULL, msg, 27u, 32u) != 0, "null prelude tx rejected");
    {
        m0_tx_t tx;
        CHECK(m0_tx_prepare_ex(&tx, 192u, 1u, 9u, 0u, 0x12345678ul, 0ul,
                               0x44u, &pre, msg, 25u, 32u) == 0,
              "25-byte prelude burst fits with cap");
        CHECK(m0_tx_prepare_ex(&tx, 192u, 1u, 9u, 0u, 0x12345678ul, 0ul,
                               0x44u, &pre, msg, 26u, 32u) != 0,
              "26-byte prelude burst overflows with cap");
        CHECK(m0_tx_prepare_ex(&tx, 192u, 1u, 9u, 0u, 0x12345678ul, 0ul,
                               0x44u, NULL, msg, 27u, 32u) == 0,
              "27-byte base prelude burst fits");

        /* Format 195 carries the largest bounded payload (24 symbols,
         * 44 bytes on Z16; 44 symbols, 85 bytes on Z32) and therefore
         * the largest to-one datagram within the bounded Z16 subset. */
#if M0_OFDM_ENABLE_Z32
        CHECK(m0_link_datagram_room(195u, 1u, 0u) == 159u,
              "format 195 room Z32");
#else
        CHECK(m0_link_datagram_room(195u, 1u, 0u) == 31u,
              "format 195 room");
#endif
        CHECK(m0_tx_prepare_ex(&tx, 195u, 1u, 9u, 0u, 0x12345678ul, 0ul,
                               0x44u, NULL, msg, 31u, 0u) == 0,
              "31-byte format 195 fits");
        CHECK(tx.payload_symbols == 24u, "31-byte payload symbols %u",
              (unsigned)tx.payload_symbols);
        CHECK(m0_ofdm_encode_burst_format_ex(195u, 1u, 9u, 0u,
                                             0x12345678ul, 0ul, 0x44u, NULL,
                                             msg, 31u, 0u, burst,
                                             M0_OFDM_BURST_SAMPLES, &n) == 0,
              "31-byte format 195 encode");
        decode_samples(burst, n, &cap);
        CHECK(cap.count == 1 && cap.destination == 9u && cap.len == 31u &&
              memcmp(cap.data, msg, 31u) == 0,
              "31-byte format 195 roundtrip count %d len %u",
              cap.count, (unsigned)cap.len);
#if M0_OFDM_ENABLE_Z32
        CHECK(m0_tx_prepare_ex(&tx, 195u, 1u, 9u, 0u, 0x12345678ul, 0ul,
                               0x44u, NULL, msg, 32u, 0u) == 0,
              "Z32 32-byte format 195 fits");
        CHECK(tx.payload_symbols == 28u,
              "Z32 32-byte payload symbols %u",
              (unsigned)tx.payload_symbols);
#else
        CHECK(m0_tx_prepare_ex(&tx, 195u, 1u, 9u, 0u, 0x12345678ul, 0ul,
                               0x44u, NULL, msg, 32u, 0u) != 0,
              "32-byte format 195 rejected");
#endif
    }
}

#if M0_OFDM_ENABLE_Z32
static void test_reference_z32_max_fixture(void)
{
    rx_capture_t cap;
    size_t got;
    uint16_t i;
    uint8_t want[80];
    FILE *f = fopen("tests/fixtures/m0_ref_fmt192_68_12k.raw", "rb");
    int16_t fixture[79u * M0_OFDM_SYMBOL_SAMPLES];

    CHECK(f != NULL, "open Z32 max reference fixture");
    if (f == NULL) {
        return;
    }
    got = fread(fixture, sizeof(int16_t), 79u * M0_OFDM_SYMBOL_SAMPLES, f);
    fclose(f);
    CHECK(got == 79u * M0_OFDM_SYMBOL_SAMPLES,
          "Z32 max fixture samples %lu", (unsigned long)got);
    if (got != 79u * M0_OFDM_SYMBOL_SAMPLES) {
        return;
    }
    for (i = 0u; i < sizeof(want); i++) {
        want[i] = (uint8_t)(i ^ 0x5Au);
    }
    decode_samples(fixture, (uint32_t)got, &cap);
    CHECK(cap.count == 1 && cap.from_key == 0x3ccb0a96ul &&
          cap.has_for == 0u && cap.protocol == 0x55u &&
          cap.addressing == 1u && cap.destination == 0u &&
          cap.len == 80u && memcmp(cap.data, want, 80u) == 0,
          "Z32 max reference count %d len %u from %08lx proto %02x",
          cap.count, (unsigned)cap.len, (unsigned long)cap.from_key,
          (unsigned)cap.protocol);
}

static void test_z32_capacity_roundtrip(void)
{
    static const uint8_t formats[7] = { 192u, 193u, 194u, 195u, 196u, 197u, 198u };
    uint32_t key = 0x5a17c0deul;
    uint8_t msg[192];
    uint32_t n = 0ul;
    rx_capture_t cap;
    uint16_t i;
    int fi;

    for (i = 0u; i < sizeof(msg); i++) {
        msg[i] = (uint8_t)(0x30u + ((i * 11u) % 70u));
    }
    for (fi = 0; fi < 7; fi++) {
        uint8_t fmt = formats[fi];
        uint8_t maxsym = m0_format_max_symbols(fmt);
        uint16_t cap_bytes = m0_format_capacity(fmt);
        uint16_t room = (uint16_t)(cap_bytes - 11u);
        m0_tx_t tx;
        char tag[64];

        CHECK(room >= 160u, "Z32 fmt %u room %u", (unsigned)fmt,
              (unsigned)room);
        CHECK(m0_tx_prepare_ex(&tx, fmt, 1u, 0u, 4u, key, 0ul, 0x55u,
                               NULL, msg, room, 0u) == 0,
              "Z32 max prepare fmt %u", (unsigned)fmt);
        CHECK(tx.payload_symbols == maxsym,
              "Z32 fmt %u chose %u want %u", (unsigned)fmt,
              (unsigned)tx.payload_symbols, (unsigned)maxsym);
        CHECK(tx.info_bits > 768u && tx.info_bits <= M0_OFDM_MAX_INFO_BITS,
              "Z32 fmt %u info %u", (unsigned)fmt,
              (unsigned)tx.info_bits);
        CHECK(m0_ofdm_encode_burst_format_ex(fmt, 1u, 0u, 4u, key, 0ul,
                                             0x55u, NULL, msg, room, 0u,
                                             burst, M0_OFDM_BURST_SAMPLES,
                                             &n) == 0,
              "Z32 max encode fmt %u", (unsigned)fmt);
        CHECK(n == (uint32_t)(11u + maxsym) * M0_OFDM_SYMBOL_SAMPLES,
              "Z32 fmt %u samples %lu", (unsigned)fmt, (unsigned long)n);
        decode_samples(burst, n, &cap);
        snprintf(tag, sizeof(tag), "Z32 fmt %u max", (unsigned)fmt);
        CHECK(cap.count == 1 && cap.from_key == key &&
              cap.protocol == 0x55u && cap.addressing == 1u &&
              cap.len == room && memcmp(cap.data, msg, room) == 0,
              "%s count %d len %u", tag, cap.count, (unsigned)cap.len);
    }
    {
        static int16_t saved[M0_OFDM_BURST_SAMPLES];
        uint32_t i2;
        CHECK(m0_ofdm_encode_burst_format_ex(192u, 1u, 0u, 7u, key, 0ul,
                                             0x66u, NULL, msg, 175u, 0u,
                                             saved, M0_OFDM_BURST_SAMPLES,
                                             &n) == 0,
              "Z32 175-byte single-block everyone encode");
        CHECK(n == 147ul * M0_OFDM_SYMBOL_SAMPLES,
              "Z32 175-byte samples %lu", (unsigned long)n);
        decode_samples(saved, n, &cap);
        CHECK(cap.count == 1 && cap.addressing == 1u && cap.len == 175u &&
              memcmp(cap.data, msg, 175u) == 0,
              "Z32 175-byte everyone decode count %d len %u",
              cap.count, (unsigned)cap.len);
        memset(capture, 0, sizeof(capture));
        for (i2 = 0u; i2 < n; i2++) {
            capture[97u + i2] = (int16_t)((int32_t)saved[i2] / 2);
        }
        decode_samples(capture, 97u + n, &cap);
        CHECK(cap.count == 1 && cap.addressing == 1u && cap.len == 175u &&
              memcmp(cap.data, msg, 175u) == 0,
              "Z32 175-byte offset/attenuated decode count %d len %u",
              cap.count, (unsigned)cap.len);
    }
    {
        m0_tx_t tx;
        uint8_t pre_msg[192];
        for (i = 0u; i < sizeof(pre_msg); i++) {
            pre_msg[i] = (uint8_t)(i ^ 0xA5u);
        }
        CHECK(m0_link_datagram_room(195u, 1u, 0u) == 159u,
              "Z32 fmt195 room");
        CHECK(m0_tx_prepare_ex(&tx, 195u, 1u, 9u, 0u, key, 0ul, 0x44u,
                               NULL, pre_msg, 159u, 0u) == 0,
              "Z32 159-byte fmt195 fits");
        CHECK(tx.payload_symbols == 88u &&
              tx.info_bits == 1424u,
              "Z32 fmt195 max symbols %u info %u",
              (unsigned)tx.payload_symbols, (unsigned)tx.info_bits);
        CHECK(m0_tx_prepare_ex(&tx, 195u, 1u, 9u, 0u, key, 0ul, 0x44u,
                               NULL, pre_msg, 160u, 0u) == 0 &&
              tx.payload_symbols == 88u,
              "Z32 160-byte fmt195 fits raw layout");
        CHECK(m0_tx_prepare_ex(&tx, 195u, 1u, 9u, 0u, key, 0ul, 0x44u,
                               NULL, pre_msg, 162u, 0u) != 0,
              "Z32 162-byte fmt195 rejected");
        CHECK(m0_ofdm_encode_burst_format_ex(195u, 1u, 9u, 0u, key, 0ul,
                                             0x44u, NULL, pre_msg, 159u, 0u,
                                             burst, M0_OFDM_BURST_SAMPLES,
                                             &n) == 0,
              "Z32 159-byte fmt195 encode");
        decode_samples(burst, n, &cap);
        CHECK(cap.count == 1 && cap.destination == 9u && cap.len == 159u &&
              memcmp(cap.data, pre_msg, 159u) == 0,
              "Z32 159-byte fmt195 decode count %d len %u",
              cap.count, (unsigned)cap.len);
    }
}

typedef struct {
    m0_rx_t *rx;
    int frames;
    int links;
    int idents;
    uint8_t link_flags;
    uint16_t link_cap;
    uint8_t ident_cap;
    uint8_t ident_sender;
    uint8_t has_tx;
    uint8_t tx_len;
    uint8_t tx_item[6];
    uint8_t band6;
    uint8_t band0;
    uint8_t has_tune;
    uint8_t tune_item;
    uint16_t carrier_min;
    uint16_t carrier_max;
    uint32_t carrier_sum;
    uint16_t path_snr;
    uint16_t agg_snr;
    uint8_t carrier_valid;
} txcap_t;

static void txcap_frame_cb(void *user, uint32_t from_key, uint32_t for_key,
                           uint8_t has_for, uint8_t protocol,
                           uint8_t addressing, uint8_t destination,
                           const uint8_t *datagram, uint16_t len)
{
    txcap_t *c = (txcap_t *)user;
    uint8_t i;
    (void)from_key; (void)for_key; (void)has_for; (void)protocol;
    (void)addressing; (void)destination; (void)datagram; (void)len;
    c->frames++;
    c->carrier_min = 65535u;
    c->carrier_max = 0u;
    c->carrier_sum = 0ul;
    c->carrier_valid = 1u;
    for (i = 0u; i < 56u; i++) {
        uint16_t q = m0_rx_carrier_snr_q8(c->rx, i);
        if (q == 0u) {
            c->carrier_valid = 0u;
        }
        if (q < c->carrier_min) {
            c->carrier_min = q;
        }
        if (q > c->carrier_max) {
            c->carrier_max = q;
        }
        c->carrier_sum += q;
    }
    c->agg_snr = m0_rx_snr_q8(c->rx);
    c->path_snr = m0_rx_path_snr_q8(c->rx);
}

static void txcap_link_cb(void *user, uint8_t sender, uint8_t destination,
                          uint8_t flags, uint8_t recommended_format,
                          uint16_t capability)
{
    txcap_t *c = (txcap_t *)user;
    uint8_t i;
    (void)sender; (void)destination; (void)recommended_format;
    c->links++;
    c->link_flags = flags;
    c->link_cap = capability;
    c->has_tx = m0_rx_has_transmit_item(c->rx);
    c->tx_len = c->rx->transmit_item_len;
    for (i = 0u; i < 6u; i++) {
        c->tx_item[i] = c->rx->transmit_item[i];
    }
    c->band6 = m0_rx_transmit_band_limit(c->rx, 6u);
    c->band0 = m0_rx_transmit_band_limit(c->rx, 0u);
    c->has_tune = m0_rx_has_tune_item(c->rx);
    c->tune_item = m0_rx_tune_item(c->rx);
}

static void txcap_ident_cb(void *user, uint8_t sender,
                           const uint8_t *callsign, uint8_t callsign_len,
                           uint16_t capability, uint8_t station_id_valid,
                           uint32_t station_id, uint8_t clash_valid,
                           uint8_t clash_number, uint32_t clash_id)
{
    txcap_t *c = (txcap_t *)user;
    uint8_t i;
    (void)callsign; (void)callsign_len; (void)station_id_valid;
    (void)station_id; (void)clash_valid; (void)clash_number;
    (void)clash_id;
    c->idents++;
    c->ident_sender = sender;
    c->ident_cap = (uint8_t)capability;
    c->has_tx = m0_rx_has_transmit_item(c->rx);
    c->tx_len = c->rx->transmit_item_len;
    for (i = 0u; i < 6u; i++) {
        c->tx_item[i] = c->rx->transmit_item[i];
    }
    c->band6 = m0_rx_transmit_band_limit(c->rx, 6u);
    c->band0 = m0_rx_transmit_band_limit(c->rx, 0u);
}

static void decode_txcap(const int16_t *samples, uint32_t n, txcap_t *c)
{
    m0_rx_t rx;
    uint32_t i;

    memset(c, 0, sizeof(*c));
    c->rx = &rx;
    m0_rx_init(&rx, txcap_frame_cb, c);
    m0_rx_set_link_callback(&rx, txcap_link_cb);
    m0_rx_set_identification_callback(&rx, txcap_ident_cb);
    for (i = 0u; i < n; i++) {
        m0_rx_push_sample(&rx, samples[i]);
    }
    for (i = 0u; i < 3000u; i++) {
        m0_rx_push_sample(&rx, 0);
    }
}

static void test_z32_transmit_items(void)
{
    static const uint8_t item[6] = { 0xFFu, 0xFFu, 0xFFu, 0x6Fu,
                                     0x00u, 0x00u };
    static const uint8_t msg[6] = { 'L', 'I', 'M', 'I', 'T', 'S' };
    static const uint8_t callsign[7] = { 'M', '0', 'L', 'T', 'E', '-', '1' };
    static int16_t coded[M0_OFDM_BURST_SAMPLES];
    static int16_t samples[M0_OFDM_BURST_SAMPLES];
    uint32_t n = 0ul;
    uint32_t i;
    m0_prelude_t pre;
    txcap_t c;

    memset(&pre, 0, sizeof(pre));
    pre.report_wanted = 1u;
    pre.has_capability = 1u;
    pre.capability = M0_OFDM_CAPABILITY_WORD;
    pre.has_transmit = 1u;
    memcpy(pre.transmit_item, item, 6u);
    CHECK(m0_ofdm_encode_burst_format_ex(192u, 5u, 7u, 3u, 0x12345678ul,
                                         0ul, 0x44u, &pre, msg, 6u, 0u,
                                         coded, M0_OFDM_BURST_SAMPLES,
                                         &n) == 0, "Z32 item encode");
    decode_txcap(coded, n, &c);
    CHECK(c.frames == 1 && c.links == 1 &&
          (c.link_flags & 0xC8u) == 0xC8u && c.link_cap == 0u,
          "Z32 item prelude flags %02x cap %04x",
          (unsigned)c.link_flags, (unsigned)c.link_cap);
    CHECK(c.has_tx == 1u && c.tx_len == 6u &&
          memcmp(c.tx_item, item, 6u) == 0 &&
          c.band6 == 6u && c.band0 == 15u,
          "Z32 item rx has %u len %u band6 %u band0 %u",
          (unsigned)c.has_tx, (unsigned)c.tx_len,
          (unsigned)c.band6, (unsigned)c.band0);

    /* A full-size located datagram still fits: the optional Transmit item
     * is omitted rather than dropping the datagram. */
    {
        uint8_t full[192];
        for (i = 0u; i < sizeof(full); i++) {
            full[i] = (uint8_t)(i * 3u);
        }
        CHECK(m0_ofdm_encode_burst_format_ex(192u, 5u, 7u, 4u, 0x12345678ul,
                                             0ul, 0x44u, &pre, full, 171u, 0u,
                                             coded, M0_OFDM_BURST_SAMPLES,
                                             &n) == 0,
              "Z32 full datagram with item encodes");
        decode_txcap(coded, n, &c);
        CHECK(c.frames == 1 && c.links == 1 && c.has_tx == 0u &&
              c.tx_len == 0u && c.band6 == 15u,
              "Z32 full datagram omits item frame %d links %d has %u",
              c.frames, c.links, (unsigned)c.has_tx);
    }

    /* Identification carries capability and the Transmit item. */
    CHECK(m0_ofdm_encode_identification_ex(8u, 2u, callsign, 7u,
                                           M0_OFDM_CAPABILITY_WORD, 1u,
                                           0x11223344ul, 1u, 5u,
                                           0xaabbccddul, item, coded,
                                           M0_OFDM_BURST_SAMPLES,
                                           &n) == 0,
          "Z32 ident ex encode");
    decode_txcap(coded, n, &c);
    CHECK(c.idents == 1 && c.ident_sender == 8u && c.ident_cap == 0u &&
          c.has_tx == 1u && c.tx_len == 6u &&
          memcmp(c.tx_item, item, 6u) == 0 &&
          c.band6 == 6u && c.band0 == 15u,
          "Z32 ident item count %d has %u band6 %u",
          c.idents, (unsigned)c.has_tx, (unsigned)c.band6);

    /* Announcement carries the item too. */
    memset(&pre, 0, sizeof(pre));
    pre.has_recommended = 1u;
    pre.recommended_format = 195u;
    pre.has_transmit = 1u;
    memcpy(pre.transmit_item, item, 6u);
    CHECK(m0_ofdm_encode_announcement(192u, 7u, 34u, 4u, 0xb97c7fb1ul,
                                      &pre, coded, M0_OFDM_BURST_SAMPLES,
                                      &n) == 0, "Z32 announcement item");
    decode_txcap(coded, n, &c);
    CHECK(c.frames == 0 && c.links == 1 && c.has_tx == 1u &&
          c.tx_len == 6u && c.band6 == 6u && c.band0 == 15u,
          "Z32 announcement item links %d has %u band6 %u",
          c.links, (unsigned)c.has_tx, (unsigned)c.band6);
    (void)i;
    (void)samples;
}

static void test_z32_carrier_quality(void)
{
    static const uint8_t msg[6] = { 'P', 'A', 'T', 'H', 'Q', '1' };
    static int16_t coded[M0_OFDM_BURST_SAMPLES];
    uint32_t n = 0ul;
    int16_t cdb;
    txcap_t c;

    CHECK(m0_ofdm_encode_burst_format_ex(192u, 3u, 0u, 1u, 0x12345678ul,
                                         0ul, 0x33u, NULL, msg, 6u, 0u,
                                         coded, M0_OFDM_BURST_SAMPLES,
                                         &n) == 0, "Z32 carrier quality encode");
    decode_txcap(coded, n, &c);
    {
        uint16_t avg = (uint16_t)(c.carrier_sum / 56ul);
        uint16_t agg = c.agg_snr;
        uint16_t want = (avg < agg) ? avg : agg;
        CHECK(c.frames == 1 && c.carrier_valid == 1u &&
              c.carrier_min > 4000u && c.carrier_max >= c.carrier_min &&
              c.carrier_max > 8000u && c.carrier_sum > 56ul * 4000ul &&
              c.path_snr == want && c.path_snr > 4000u &&
              c.path_snr <= agg,
              "Z32 carrier quality frames %d valid %u min %u max %u sum %lu path %u agg %u",
              c.frames, (unsigned)c.carrier_valid,
              (unsigned)c.carrier_min, (unsigned)c.carrier_max,
              (unsigned long)c.carrier_sum,
              (unsigned)c.path_snr, (unsigned)agg);
    }

    CHECK(m0_snr_q8_to_centidb(256u) == 0, "centidb 0 dB");
    cdb = m0_snr_q8_to_centidb(512u);
    CHECK(cdb >= 299 && cdb <= 303, "centidb 3.01 dB got %d", (int)cdb);
    cdb = m0_snr_q8_to_centidb(1024u);
    CHECK(cdb >= 599 && cdb <= 605, "centidb 6.02 dB got %d", (int)cdb);
    cdb = m0_snr_q8_to_centidb(128u);
    CHECK(cdb >= -303 && cdb <= -299, "centidb -3.01 dB got %d", (int)cdb);
    cdb = m0_snr_q8_to_centidb(65535u);
    CHECK(cdb >= 2402 && cdb <= 2412, "centidb 24 dB got %d", (int)cdb);
    CHECK(m0_snr_q8_to_centidb(0u) == 0, "centidb zero");
}

#if M0_OFDM_ENABLE_Z32
static uint32_t render_tx_offset(m0_tx_t *tx, uint8_t offset_db,
                                 int16_t *out)
{
    uint16_t sym;
    uint16_t total = (uint16_t)(M0_OFDM_LEAD_SYMBOLS +
                                M0_OFDM_TRAINING_SYMBOLS +
                                M0_OFDM_HEADER_SYMBOLS +
                                tx->payload_symbols);

    m0_tx_set_drive_offset(tx, offset_db);
    for (sym = 0u; sym < total; sym++) {
        m0_tx_render_symbol(tx, sym,
                            &out[(uint32_t)sym * M0_OFDM_SYMBOL_SAMPLES]);
    }
    return (uint32_t)total * M0_OFDM_SYMBOL_SAMPLES;
}

static void test_z32_drive_and_tune(void)
{
    static const uint8_t msg[12] = {
        'D', 'R', 'I', 'V', 'E', 'T', 'U', 'N', 'E', '0', '1', '2'
    };
    static const uint8_t callsign[7] = { 'M', '0', 'L', 'T', 'E', '-', '2' };
    static const uint8_t item[6] = { 0xFFu, 0xFFu, 0xFFu, 0x9Fu,
                                     0x00u, 0x00u };
    static int16_t coded[M0_OFDM_BURST_SAMPLES];
    static int16_t saved[M0_OFDM_BURST_SAMPLES];
    uint8_t full[192];
    uint8_t data[192];
    uint32_t n = 0ul;
    uint32_t n2 = 0ul;
    uint32_t i;
    m0_prelude_t pre;
    m0_tx_t tx;
    rx_capture_t cap;
    txcap_t tc;

    for (i = 0u; i < sizeof(full); i++) {
        full[i] = (uint8_t)(0x20u + ((i * 13u) % 90u));
        data[i] = (uint8_t)(0x30u + ((i * 7u) % 70u));
    }

    /* Tune item tag 6 travels in a located data burst and in an announcement. */
    memset(&pre, 0, sizeof(pre));
    pre.has_transmit = 1u;
    memcpy(pre.transmit_item, item, 6u);
    pre.has_tune = 1u;
    pre.tune_item = 0x32u;
    CHECK(m0_ofdm_encode_burst_format_ex(192u, 5u, 7u, 3u, 0x12345678ul,
                                         0ul, 0x44u, &pre, msg, 12u, 0u,
                                         coded, M0_OFDM_BURST_SAMPLES,
                                         &n) == 0, "Z32 tune data encode");
    decode_samples(coded, n, &cap);
    CHECK(cap.count == 1 && cap.link_count == 1 &&
          cap.has_tune == 1u && cap.tune_item == 0x32u &&
          cap.link_capability == 0u,
          "Z32 tune data frame %d link %d has %u item %02x cap %04x",
          cap.count, cap.link_count, (unsigned)cap.has_tune,
          (unsigned)cap.tune_item, (unsigned)cap.link_capability);
    memset(&pre, 0, sizeof(pre));
    pre.has_recommended = 1u;
    pre.recommended_format = 195u;
    pre.has_tune = 1u;
    pre.tune_item = 0x40u;
    CHECK(m0_ofdm_encode_announcement(192u, 7u, 34u, 4u, 0xb97c7fb1ul,
                                      &pre, coded, M0_OFDM_BURST_SAMPLES,
                                      &n) == 0, "Z32 tune announcement");
    decode_txcap(coded, n, &tc);
    CHECK(tc.frames == 0 && tc.links == 1 &&
          tc.has_tune == 1u && tc.tune_item == 0x40u,
          "Z32 tune announcement links %d has %u item %02x",
          tc.links, (unsigned)tc.has_tune, (unsigned)tc.tune_item);
    memset(coded, 0, sizeof(coded));

    /* A full located datagram omits the Tune item instead of dropping data. */
    memset(&pre, 0, sizeof(pre));
    pre.has_transmit = 1u;
    memcpy(pre.transmit_item, item, 6u);
    pre.has_tune = 1u;
    pre.tune_item = 0x10u;
    CHECK(m0_tx_prepare_ex(&tx, 192u, 5u, 7u, 4u, 0x12345678ul, 0ul,
                           0x44u, &pre, full, 171u, 0u) == 0,
          "Z32 full datagram with tune prepares");
    CHECK(tx.tune_included == 0u, "Z32 full datagram tunes included %u",
          (unsigned)tx.tune_included);
    CHECK(m0_ofdm_encode_burst_format_ex(192u, 5u, 7u, 5u, 0x12345678ul,
                                         0ul, 0x44u, &pre, full, 171u, 0u,
                                         coded, M0_OFDM_BURST_SAMPLES,
                                         &n) == 0, "Z32 full tune data encode");
    decode_samples(coded, n, &cap);
    CHECK(cap.count == 1 && cap.len == 171u && cap.has_tune == 0u &&
          memcmp(cap.data, full, 171u) == 0,
          "Z32 full datagram tune omitted frame %d len %u has %u",
          cap.count, (unsigned)cap.len, (unsigned)cap.has_tune);

    /* Identification carries capability feature tuning bit 1. */
    CHECK(m0_ofdm_encode_identification_ex(8u, 2u, callsign, 7u,
                                           M0_OFDM_IDENT_CAPABILITY_WORD,
                                           1u, 0x11223344ul, 0u, 0u, 0ul,
                                           item, coded, M0_OFDM_BURST_SAMPLES,
                                           &n) == 0,
          "Z32 ident tuning capability encode");
    decode_samples(coded, n, &cap);
    CHECK(cap.ident_count == 1 && cap.ident_capability == 0x0002u &&
          cap.ident_id_valid == 1u && cap.ident_id == 0x11223344ul,
          "Z32 ident tuning capability count %d cap %04x",
          cap.ident_count, (unsigned)cap.ident_capability);

    /* Offset 0 must stay byte-identical to the original encoder. */
    CHECK(m0_ofdm_encode_burst_format_ex(192u, 1u, 0u, 7u, 0x3ccb0a96ul,
                                         0ul, 0x55u, NULL, data, 175u, 0u,
                                         coded, M0_OFDM_BURST_SAMPLES,
                                         &n2) == 0, "Z32 drive baseline encode");
    CHECK(m0_tx_prepare_ex(&tx, 192u, 1u, 0u, 7u, 0x3ccb0a96ul, 0ul,
                           0x55u, NULL, data, 175u, 0u) == 0,
          "Z32 drive baseline prepare");
    n = render_tx_offset(&tx, 0u, saved);
    CHECK(n == n2 && memcmp(saved, coded, n * sizeof(int16_t)) == 0,
          "Z32 offset 0 differs from baseline");

    /* Offsets 1..3 are clip-filtered, bounded and decode at the largest burst. */
    for (i = 1u; i <= 3u; i++) {
        int32_t peak = 0;
        uint16_t sym;
        uint16_t total;
        CHECK(m0_tx_prepare_ex(&tx, 192u, 1u, 0u, 7u, 0x3ccb0a96ul, 0ul,
                               0x55u, NULL, data, 175u, 0u) == 0,
              "Z32 drive offset prepare %lu", (unsigned long)i);
        n = render_tx_offset(&tx, (uint8_t)i, saved);
        CHECK(n == n2, "Z32 drive offset samples %lu", (unsigned long)i);
        total = (uint16_t)(M0_OFDM_LEAD_SYMBOLS +
                           M0_OFDM_TRAINING_SYMBOLS +
                           M0_OFDM_HEADER_SYMBOLS + tx.payload_symbols);
        for (sym = M0_OFDM_LEAD_SYMBOLS; sym < total; sym++) {
            uint32_t base = (uint32_t)sym * M0_OFDM_SYMBOL_SAMPLES;
            uint16_t j;
            for (j = 0u; j < M0_OFDM_SYMBOL_SAMPLES; j++) {
                int32_t v = saved[base + j];
                if (v < 0) v = -v;
                if (v > peak) peak = v;
            }
            for (j = 0u; j < OFDM_CP_SAMPLES; j++) {
                if (saved[base + j] !=
                    saved[base + OFDM_FFT_SIZE + j]) {
                    CHECK(0, "Z32 offset %lu CP %u sym %u",
                          (unsigned long)i, (unsigned)j, (unsigned)sym);
                    break;
                }
            }
        }
        CHECK(peak <= 1410 && peak > 1200,
              "Z32 offset %lu peak %ld", (unsigned long)i, (long)peak);
        if (i == 3u) {
            decode_samples(saved, n, &cap);
            CHECK(cap.count == 1 && cap.addressing == 1u &&
                  cap.len == 175u && memcmp(cap.data, data, 175u) == 0,
                  "Z32 offset 3 decode count %d len %u",
                  cap.count, (unsigned)cap.len);
        }
    }

    /* Every supported format's longest burst stays within the peak limit. */
    {
        uint8_t fmt;
        for (fmt = 192u; fmt <= 198u; fmt++) {
            uint8_t off;
            uint16_t room = (uint16_t)(m0_format_capacity(fmt) - 11u);
            for (off = 1u; off <= 3u; off++) {
                int32_t peak = 0;
                uint32_t k;
                CHECK(m0_tx_prepare_ex(&tx, fmt, 1u, 0u, 7u,
                                       0x3ccb0a96ul, 0ul, 0x55u, NULL,
                                       data, room, 0u) == 0,
                      "Z32 fmt %u offset %u prepare", (unsigned)fmt,
                      (unsigned)off);
                n = render_tx_offset(&tx, off, saved);
                for (k = (uint32_t)M0_OFDM_LEAD_SYMBOLS *
                         M0_OFDM_SYMBOL_SAMPLES; k < n; k++) {
                    int32_t v = saved[k];
                    if (v < 0) v = -v;
                    if (v > peak) peak = v;
                }
                CHECK(peak <= 1410,
                      "Z32 fmt %u offset %u peak %ld", (unsigned)fmt,
                      (unsigned)off, (long)peak);
            }
        }
    }

    /* A report is not driven above its own drive. */
    CHECK(m0_tx_prepare_report(&tx, 1u, 7u, 195u, 0u, 0u, 0u) == 0,
          "Z32 report prepare");
    m0_tx_set_drive_offset(&tx, 3u);
    CHECK(tx.drive_offset == 0u, "Z32 report drive %u",
          (unsigned)tx.drive_offset);
    CHECK(m0_tx_prepare_ex(&tx, 192u, 1u, 0u, 7u, 0x3ccb0a96ul, 0ul,
                           0x55u, NULL, data, 12u, 0u) == 0,
          "Z32 invalid offset prepare");
    m0_tx_set_drive_offset(&tx, 4u);
    CHECK(tx.drive_offset == 0u, "Z32 offset 4 clamped %u",
          (unsigned)tx.drive_offset);
    (void)n2;
}
#endif

static void test_z32_decode_slicing(void)
{
    FILE *f = fopen("tests/fixtures/m0_ref_fmt192_68_12k.raw", "rb");
    static int16_t fixture[79u * M0_OFDM_SYMBOL_SAMPLES];
    size_t got;
    uint32_t n;
    uint32_t i;
    rx_capture_t cap;
    m0_rx_t rx;
    int calls = 0;

    CHECK(f != NULL, "open Z32 slice fixture");
    if (f == NULL) {
        return;
    }
    n = 79u * M0_OFDM_SYMBOL_SAMPLES;
    got = fread(fixture, sizeof(int16_t), n, f);
    fclose(f);
    CHECK(got == n, "Z32 slice fixture read %lu", (unsigned long)got);
    if (got != n) {
        return;
    }
    memset(&cap, 0, sizeof(cap));
    m0_rx_init(&rx, rx_cb, &cap);
    for (i = 0u; i < n; i++) {
        m0_rx_push_sample(&rx, fixture[i]);
    }
    for (i = 0u; i < 800u && m0_rx_busy(&rx) == 0u && cap.count == 0; i++) {
        m0_rx_push_sample(&rx, 0);
    }
    CHECK(m0_rx_busy(&rx) == 1u, "Z32 decode pending after last symbol");
    while (m0_rx_busy(&rx) != 0u && calls < 400) {
        m0_rx_service(&rx, 8u);
        calls++;
    }
    CHECK(m0_rx_busy(&rx) == 0u && calls > 0 && calls <= 120 &&
          cap.count == 1 && cap.len == 80u,
          "Z32 sliced decode calls %d count %d len %u",
          calls, cap.count, (unsigned)cap.len);
}
#endif

static void test_dc_and_clock_drift(void)
{
    static int16_t fixture[43u * M0_OFDM_SYMBOL_SAMPLES];
    const uint32_t fixture_samples = 43u * M0_OFDM_SYMBOL_SAMPLES;
    rx_capture_t cap;
    FILE *f;
    size_t got;
    uint32_t i;
    static const int ppm_cases[2] = { -500, 500 };
    int ci;

    f = fopen("tests/fixtures/m0_ref_hello_12k.raw", "rb");
    CHECK(f != NULL, "open hello fixture for dc/drift");
    if (f == NULL) {
        return;
    }
    got = fread(fixture, sizeof(int16_t), fixture_samples, f);
    fclose(f);
    CHECK(got == fixture_samples, "hello fixture dc read %lu",
          (unsigned long)got);
    if (got != fixture_samples) {
        return;
    }

    /* Constant sound-card/ADC offset must not stop lock or prefilter. */
    for (i = 0u; i < fixture_samples; i++) {
        capture[i] = (int16_t)(fixture[i] + 1000);
    }
    decode_samples(capture, fixture_samples, &cap);
    CHECK(cap.count == 1 && cap.protocol == 0xF0u &&
          cap.len == 11u && memcmp(cap.data, "hello world", 11u) == 0,
          "dc offset decode count %d", cap.count);

    /* Linear-interpolated sample-clock offsets in both directions. */
    for (ci = 0; ci < 2; ci++) {
        int64_t pos = 0;
        int64_t step = 65536l + ((int64_t)ppm_cases[ci] * 65536l) / 1000000l;
        uint32_t m = 0u;
        int64_t end = (int64_t)(fixture_samples - 1u) << 16;

        while (pos <= end && m + 1000u < CAPTURE_MAX) {
            uint32_t a = (uint32_t)(pos >> 16);
            int32_t frac = (int32_t)(pos & 65535l);
            int32_t v0 = fixture[a];
            int32_t v1 = fixture[a + 1u];
            capture[m++] = (int16_t)(v0 + (((v1 - v0) * frac) >> 16));
            pos += step;
        }
        for (i = 0u; i < 800u; i++) {
            capture[m++] = 0;
        }
        decode_samples(capture, m, &cap);
        CHECK(cap.count == 1 && cap.protocol == 0xF0u &&
              cap.len == 11u && memcmp(cap.data, "hello world", 11u) == 0,
              "clock drift %d ppm decode count %d", ppm_cases[ci], cap.count);
    }

    /* Clock drift and a large carrier offset together. */
    for (ci = 0; ci < 2; ci++) {
        const char *path = (ci == 0) ?
            "tests/fixtures/m0_ref_hello_cfo100_12k.raw" :
            "tests/fixtures/m0_ref_hello_cfo_m100_12k.raw";
        int pi;
        f = fopen(path, "rb");
        CHECK(f != NULL, "open %s for drift", path);
        if (f == NULL) {
            continue;
        }
        got = fread(fixture, sizeof(int16_t), fixture_samples, f);
        fclose(f);
        CHECK(got == fixture_samples, "%s drift read %lu", path,
              (unsigned long)got);
        if (got != fixture_samples) {
            continue;
        }
        for (pi = 0; pi < 2; pi++) {
            int64_t pos = 0;
            int64_t step = 65536l + ((int64_t)ppm_cases[pi] * 65536l) / 1000000l;
            uint32_t m = 0u;
            int64_t end = (int64_t)(fixture_samples - 1u) << 16;

            while (pos <= end && m + 1000u < CAPTURE_MAX) {
                uint32_t a = (uint32_t)(pos >> 16);
                int32_t frac = (int32_t)(pos & 65535l);
                int32_t v0 = fixture[a];
                int32_t v1 = fixture[a + 1u];
                capture[m++] = (int16_t)(v0 + (((v1 - v0) * frac) >> 16));
                pos += step;
            }
            for (i = 0u; i < 800u; i++) {
                capture[m++] = 0;
            }
            decode_samples(capture, m, &cap);
            CHECK(cap.count == 1 && cap.protocol == 0xF0u &&
                  cap.len == 11u &&
                  memcmp(cap.data, "hello world", 11u) == 0,
                  "%s drift %d ppm decode count %d", path,
                  ppm_cases[pi], cap.count);
        }
    }
}

static void test_payload_phase_feedback(void)
{
    m0_tx_t tx;
    rx_capture_t cap;
    uint8_t dg[20];
    uint32_t i;
    uint32_t sym;
    uint32_t total;
    uint32_t n;
    uint32_t rng = 10u;
    int32_t rc = 32687; /* cos(4 deg) Q15 */
    int32_t rs = 2286;  /* sin(4 deg) Q15 */

    for (i = 0u; i < sizeof(dg); i++) {
        dg[i] = (uint8_t)(0x41u + i);
    }
    CHECK(m0_tx_prepare_ex(&tx, 192u, 7u, 0u, 3u, 0x8e586cf7ul, 0ul,
                           0x42u, NULL, dg, 20u, 0u) == 0,
          "phase feedback prepare");
    total = 2u + 6u + 3u + tx.payload_symbols;
    for (sym = 0u; sym < total; sym++) {
        if (sym < 11u) {
            m0_tx_render_symbol(&tx, (uint16_t)sym, &burst[sym * 528u]);
        } else {
            uint16_t s = (uint16_t)(sym - 11u);
            uint16_t base = (uint16_t)(s * OFDM_CARRIERS);
            int16_t gr[OFDM_CARRIERS];
            int16_t gi[OFDM_CARRIERS];
            uint16_t c;
            for (c = 0u; c < OFDM_CARRIERS; c++) {
                int32_t v = tx.cw[tx.perm[base + c]] ? 32767 : -32767;
                gr[c] = (int16_t)((v * rc) / 32768l);
                gi[c] = (int16_t)((v * rs) / 32768l);
            }
            ofdm_tx_complex_symbol(gr, gi, &burst[sym * 528u],
                                   tx.fft_re, tx.fft_im);
            {
                int32_t nc = (rc * 32687l - rs * 2286l + 16384l) >> 15;
                int32_t ns = (rc * 2286l + rs * 32687l + 16384l) >> 15;
                rc = nc;
                rs = ns;
            }
        }
    }
    n = total * 528u;
    for (i = 0u; i < n; i++) {
        int32_t v;
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        v = (int32_t)(rng & 0xFFFFu) - 32768;
        v = (v * 64) / 32768;
        capture[i] = (int16_t)((int32_t)burst[i] + v);
    }
    decode_samples(capture, n, &cap);
    CHECK(cap.count == 1 && cap.protocol == 0x42u &&
          cap.len == 20u && memcmp(cap.data, dg, 20u) == 0,
          "phase feedback decode count %d len %u",
          cap.count, (unsigned)cap.len);
}

typedef struct {
    m0_rx_t *rx;
    int frame_count;
    int link_count;
    uint8_t link_sender;
    uint8_t link_destination;
    uint8_t link_flags;
    uint8_t link_recommended;
    uint16_t link_capability;
    uint32_t link_from_key;
    uint16_t link_snr_q8;
    int fail_count;
    uint8_t fail_sender;
    uint8_t fail_destination;
    uint8_t fail_format;
    uint8_t fail_symbols;
    uint16_t fail_snr_q8;
    int header_fail_count;
    int announcement_flag;
} meta_capture_t;

static void meta_frame_cb(void *user, uint32_t from_key, uint32_t for_key,
                          uint8_t has_for, uint8_t protocol,
                          uint8_t addressing, uint8_t destination,
                          const uint8_t *datagram, uint16_t len)
{
    meta_capture_t *m = (meta_capture_t *)user;
    (void)from_key; (void)for_key; (void)has_for; (void)protocol;
    (void)addressing; (void)destination; (void)datagram; (void)len;
    m->frame_count++;
}

static void meta_link_cb(void *user, uint8_t sender, uint8_t destination,
                         uint8_t flags, uint8_t recommended_format,
                         uint16_t capability)
{
    meta_capture_t *m = (meta_capture_t *)user;
    m->link_count++;
    m->link_sender = sender;
    m->link_destination = destination;
    m->link_flags = flags;
    m->link_recommended = recommended_format;
    m->link_capability = capability;
    m->link_from_key = m0_rx_from_key(m->rx);
    m->link_snr_q8 = m0_rx_snr_q8(m->rx);
    m->announcement_flag = (int)m0_rx_is_announcement(m->rx);
}

static void meta_fail_cb(void *user, uint8_t sender, uint8_t destination,
                         uint8_t format, uint8_t payload_symbols)
{
    meta_capture_t *m = (meta_capture_t *)user;
    m->fail_count++;
    m->fail_sender = sender;
    m->fail_destination = destination;
    m->fail_format = format;
    m->fail_symbols = payload_symbols;
    m->fail_snr_q8 = m0_rx_snr_q8(m->rx);
}

static void meta_header_fail_cb(void *user)
{
    meta_capture_t *m = (meta_capture_t *)user;
    m->header_fail_count++;
}

static void decode_meta(const int16_t *samples, uint32_t n,
                        meta_capture_t *m)
{
    m0_rx_t rx;
    uint32_t i;

    memset(m, 0, sizeof(*m));
    m->rx = &rx;
    m0_rx_init(&rx, meta_frame_cb, m);
    m0_rx_set_link_callback(&rx, meta_link_cb);
    m0_rx_set_fail_callback(&rx, meta_fail_cb);
    m0_rx_set_header_fail_callback(&rx, meta_header_fail_cb);
    for (i = 0u; i < n; i++) {
        m0_rx_push_sample(&rx, samples[i]);
    }
    for (i = 0u; i < 3000u; i++) {
        m0_rx_push_sample(&rx, 0);
    }
}

static void test_codec_adapt_meta(void)
{
    static int16_t coded[M0_OFDM_BURST_SAMPLES];
    static int16_t damaged[M0_OFDM_BURST_SAMPLES];
    static const uint8_t msg[6] = { 'A', 'D', 'A', 'P', 'T', 0x21u };
    uint32_t key = 0x3ccb0a96ul;
    uint32_t n = 0ul;
    uint32_t i;
    uint32_t rng = 0x12345678ul;
    m0_prelude_t pre;
    meta_capture_t m;

    memset(&pre, 0, sizeof(pre));
    pre.report_wanted = 1u;
    pre.has_recommended = 1u;
    pre.recommended_format = 195u;
    CHECK(m0_ofdm_encode_burst_format_ex(198u, 5u, 7u, 3u, key, 0ul,
                                         0x33u, &pre, msg, 6u, 0u,
                                         coded, M0_OFDM_BURST_SAMPLES,
                                         &n) == 0, "meta encode");
    CHECK(n == 19ul * M0_OFDM_SYMBOL_SAMPLES, "meta samples %lu",
          (unsigned long)n);
    decode_meta(coded, n, &m);
    CHECK(m.frame_count == 1 && m.fail_count == 0, "meta frame %d fail %d",
          m.frame_count, m.fail_count);
    CHECK(m.link_count == 1 && m.link_sender == 5u &&
          m.link_destination == 7u &&
          (m.link_flags & 0xA8u) == 0xA8u &&
          m.link_recommended == 195u, "meta link flags %02x rec %u",
          (unsigned)m.link_flags, (unsigned)m.link_recommended);
    CHECK(m.link_from_key == key, "meta from key %08lx",
          (unsigned long)m.link_from_key);
    CHECK(m.link_snr_q8 > 8000u, "meta clean snr %u",
          (unsigned)m.link_snr_q8);

    /* A header-readable burst with corrupted payload reports failure with
     * the training quality still available. */
    CHECK(m0_ofdm_encode_burst_format_ex(192u, 5u, 7u, 4u, key, 0ul,
                                         0x44u, NULL, msg, 6u, 0u,
                                         coded, M0_OFDM_BURST_SAMPLES,
                                         &n) == 0, "fail encode");
    memcpy(damaged, coded, n * sizeof(int16_t));
    for (i = 11ul * M0_OFDM_SYMBOL_SAMPLES; i < n; i++) {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        damaged[i] = (int16_t)((int32_t)(rng & 0x7FFFu) - 16384);
    }
    decode_meta(damaged, n, &m);
    CHECK(m.frame_count == 0 && m.link_count == 0, "fail no frame");
    CHECK(m.fail_count == 1 && m.fail_sender == 5u &&
          m.fail_destination == 7u && m.fail_format == 192u &&
          m.fail_symbols >= 4u, "fail callback fields %d s%u d%u f%u sym%u",
          m.fail_count, (unsigned)m.fail_sender,
          (unsigned)m.fail_destination, (unsigned)m.fail_format,
          (unsigned)m.fail_symbols);
    CHECK(m.fail_snr_q8 > 8000u, "fail snr %u",
          (unsigned)m.fail_snr_q8);
}

static void test_identification_announcement_roundtrip(void)
{
    static int16_t coded[M0_OFDM_BURST_SAMPLES];
    static int16_t damaged[M0_OFDM_BURST_SAMPLES];
    static const uint8_t callsign[7] = { 'M', '0', 'L', 'T', 'E', '-', '1' };
    static const uint8_t msg[4] = { 'A', 'N', 'N', 0x21u };
    uint32_t n = 0ul;
    uint32_t i;
    uint32_t rng = 0x2468ace0ul;
    rx_capture_t cap;
    meta_capture_t m;
    m0_prelude_t pre;

    CHECK(m0_ofdm_encode_identification(8u, 2u, callsign, 7u, 0x1234u,
                                        1u, 0x11223344ul, 1u, 5u,
                                        0xaabbccddul, coded,
                                        M0_OFDM_BURST_SAMPLES, &n) == 0,
          "ident encode");
    CHECK(n > 11ul * M0_OFDM_SYMBOL_SAMPLES, "ident samples %lu",
          (unsigned long)n);
    decode_samples(coded, n, &cap);
    CHECK(cap.ident_count == 1 && cap.ident_sender == 8u &&
          cap.ident_len == 7u &&
          memcmp(cap.ident_callsign, callsign, 7u) == 0 &&
          cap.ident_capability == 0x1234u &&
          cap.ident_id_valid == 1u && cap.ident_id == 0x11223344ul &&
          cap.ident_clash_valid == 1u && cap.ident_clash_number == 5u &&
          cap.ident_clash_id == 0xaabbccddul,
          "ident fields count %d id %08lx clash %u/%08lx",
          cap.ident_count, (unsigned long)cap.ident_id,
          (unsigned)cap.ident_clash_number,
          (unsigned long)cap.ident_clash_id);

    memset(&pre, 0, sizeof(pre));
    pre.has_recommended = 1u;
    pre.recommended_format = 195u;
    CHECK(m0_ofdm_encode_announcement(192u, 7u, 34u, 4u, 0xb97c7fb1ul,
                                      &pre, coded, M0_OFDM_BURST_SAMPLES,
                                      &n) == 0, "announcement encode");
    decode_meta(coded, n, &m);
    CHECK(m.frame_count == 0 && m.link_count == 1 &&
          m.announcement_flag == 1 &&
          m.link_sender == 7u && m.link_destination == 34u &&
          m.link_from_key == 0xb97c7fb1ul &&
          (m.link_flags & 0x20u) != 0u && m.link_recommended == 195u &&
          m.link_snr_q8 > 8000u,
          "announcement decode frame %d link %d ann %d sender %u dest %u",
          m.frame_count, m.link_count, m.announcement_flag,
          (unsigned)m.link_sender, (unsigned)m.link_destination);

    /* Header failure invokes the header-fail callback rather than the
     * payload-failure callback. */
    CHECK(m0_ofdm_encode_burst_format_ex(192u, 5u, 7u, 4u, 0x3ccb0a96ul,
                                         0ul, 0x44u, NULL, msg, 4u, 0u,
                                         coded, M0_OFDM_BURST_SAMPLES,
                                         &n) == 0, "hdr fail encode");
    memcpy(damaged, coded, n * sizeof(int16_t));
    for (i = 8ul * M0_OFDM_SYMBOL_SAMPLES;
         i < 11ul * M0_OFDM_SYMBOL_SAMPLES; i++) {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        damaged[i] = (int16_t)((int32_t)(rng & 0x7FFFu) - 16384);
    }
    decode_meta(damaged, n, &m);
    CHECK(m.header_fail_count == 1 && m.fail_count == 0 &&
          m.frame_count == 0 && m.link_count == 0,
          "header fail counts hdr %d fail %d frame %d link %d",
          m.header_fail_count, m.fail_count, m.frame_count, m.link_count);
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
    test_reference_cfo_other_formats();
    test_variable_sizes();
    test_limits();
#if M0_OFDM_ENABLE_Z32
    test_reference_z32_max_fixture();
    test_z32_capacity_roundtrip();
    test_z32_transmit_items();
    test_z32_drive_and_tune();
    test_z32_carrier_quality();
    test_z32_decode_slicing();
#endif
    test_reference_multiformat_fixtures();
    test_reference_report_fixture();
    test_reference_prelude_fixture();
    test_reference_identification_fixture();
    test_all_formats_roundtrip();
    test_report_and_prelude_roundtrip();
    test_codec_adapt_meta();
    test_identification_announcement_roundtrip();
    test_dc_and_clock_drift();
    test_payload_phase_feedback();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
