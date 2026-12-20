/*
 * Host tests for the fixed-format non-adaptive OFDM-FM prototype.
 *
 * Build: make host-test (or gcc -O2 -Wall -Wextra -Ifirmware/src tests/test_ofdm.c
 *        firmware/src/modem/ofdm.c firmware/src/modem/il2p.c firmware/src/modem/ax25.c)
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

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

static uint8_t get_bit(const uint8_t *bytes, uint16_t bit)
{
    return (uint8_t)((bytes[bit >> 3] >> (7u - (bit & 7u))) & 1u);
}

static void set_bit(uint8_t *bytes, uint16_t bit, uint8_t v)
{
    if (v) {
        bytes[bit >> 3] |= (uint8_t)(1u << (7u - (bit & 7u)));
    } else {
        bytes[bit >> 3] &= (uint8_t)~(1u << (7u - (bit & 7u)));
    }
}

static int16_t burst[120000];
static int16_t capture[130000];

static void test_symbol_primitives(void)
{
    uint8_t bits[OFDM_HEADER_BYTES];
    int16_t re[OFDM_FFT_SIZE];
    int16_t im[OFDM_FFT_SIZE];
    uint16_t k;
    int32_t peak = 0;

    memset(bits, 0, sizeof(bits));
    for (k = 0u; k < OFDM_CARRIERS; k++) {
        set_bit(bits, k, (uint8_t)((k * 7u + 3u) & 1u));
    }
    ofdm_tx_symbol(bits, burst);
    ofdm_rx_fft(burst, re, im);
    for (k = 0u; k < OFDM_CARRIERS; k++) {
        uint16_t bin = (uint16_t)(OFDM_FIRST_BIN + k);
        int negative = re[bin] < 0;
        int expect_negative = get_bit(bits, k) != 0u;
        int32_t mag = re[bin] < 0 ? -(int32_t)re[bin] : (int32_t)re[bin];
        CHECK(negative == expect_negative,
              "carrier %u sign %d expected %d re=%d im=%d",
              (unsigned)k, negative, expect_negative, (int)re[bin], (int)im[bin]);
        CHECK(mag > 100, "carrier %u magnitude too small: %ld", (unsigned)k, (long)mag);
        if (mag > peak) {
            peak = mag;
        }
    }
    CHECK(peak > 300, "symbol bins too small: %ld", (long)peak);

    /* Cyclic prefix is the last 16 samples of the symbol, with the same gain. */
    for (k = 0u; k < OFDM_CP_SAMPLES; k++) {
        CHECK(burst[k] == burst[OFDM_FFT_SIZE + k],
              "CP sample %u %d != %d", (unsigned)k, burst[k], burst[OFDM_FFT_SIZE + k]);
    }
}

static void test_burst_roundtrip(void)
{
    static const uint8_t protocol = 0xCCu;
    static const uint8_t to[] = { 'Q', 'S', 'O' };
    static const uint8_t from[] = { 'M', '0', 'L', 'T', 'E', '-', '7' };
    static const uint8_t message[] = "hello from fixed OFDM";
    uint32_t n = 0ul;
    uint32_t i;
    uint32_t offset = 37ul;
    uint8_t out_protocol = 0u;
    uint8_t out_to[16];
    uint8_t out_from[16];
    uint8_t out_datagram[64];
    uint8_t out_to_len = 0u;
    uint8_t out_from_len = 0u;
    uint16_t out_len = sizeof(out_datagram);
    uint32_t wire_guess = 0ul;

    CHECK(ofdm_encode_burst(&protocol, to, (uint8_t)sizeof(to), from,
                            (uint8_t)sizeof(from), message,
                            (uint16_t)(sizeof(message) - 1u),
                            burst, (uint32_t)(sizeof(burst) / sizeof(burst[0])),
                            &n) == 0,
          "encode failed");
    CHECK(n > 4u * OFDM_SYMBOL_SAMPLES, "burst too short: %lu", (unsigned long)n);
    wire_guess = (n / OFDM_SYMBOL_SAMPLES - 4u) * OFDM_BITS_PER_SYMBOL / 8u;
    CHECK(ofdm_burst_samples((uint16_t)wire_guess) == n
              || ofdm_burst_samples((uint16_t)(wire_guess + 1u)) == n,
          "burst size formula mismatch");

    memset(capture, 0, sizeof(capture));
    for (i = 0ul; i < n; i++) {
        capture[offset + i] = burst[i];
    }
    memset(out_to, 0, sizeof(out_to));
    memset(out_from, 0, sizeof(out_from));
    memset(out_datagram, 0, sizeof(out_datagram));
    CHECK(ofdm_decode_burst(capture, offset + n, &out_protocol,
                            out_to, (uint8_t)sizeof(out_to), &out_to_len,
                            out_from, (uint8_t)sizeof(out_from), &out_from_len,
                            out_datagram, &out_len) == 0,
          "decode failed");
    CHECK(out_protocol == protocol, "protocol %u", (unsigned)out_protocol);
    CHECK(out_to_len == sizeof(to) && memcmp(out_to, to, sizeof(to)) == 0,
          "to address mismatch");
    CHECK(out_from_len == sizeof(from) && memcmp(out_from, from, sizeof(from)) == 0,
          "from address mismatch");
    CHECK(out_len == sizeof(message) - 1u
              && memcmp(out_datagram, message, sizeof(message) - 1u) == 0,
          "datagram mismatch");

    /* Protocol 0 is a valid opaque protocol byte, not a reserved null. */
    {
        static const uint8_t zero = 0u;
        CHECK(ofdm_encode_burst(&zero, to, (uint8_t)sizeof(to), from,
                                (uint8_t)sizeof(from), message,
                                (uint16_t)(sizeof(message) - 1u),
                                burst, (uint32_t)(sizeof(burst) / sizeof(burst[0])),
                                &n) == 0,
              "protocol 0 encode failed");
    }

    /* A reduced amplitude version still decodes (gain invariant channel). */
    memset(capture, 0, sizeof(capture));
    for (i = 0ul; i < n; i++) {
        int32_t v = (int32_t)burst[i] / 4;
        capture[15ul + i] = (int16_t)v;
    }
    out_len = sizeof(out_datagram);
    CHECK(ofdm_decode_burst(capture, 15ul + n, &out_protocol,
                            out_to, (uint8_t)sizeof(out_to), &out_to_len,
                            out_from, (uint8_t)sizeof(out_from), &out_from_len,
                            out_datagram, &out_len) == 0,
          "decode at quarter amplitude failed");
    CHECK(out_len == sizeof(message) - 1u
              && memcmp(out_datagram, message, sizeof(message) - 1u) == 0,
          "low-amplitude datagram mismatch");
}

static void test_bad_inputs(void)
{
    static const uint8_t msg[] = "x";
    uint32_t n = 0ul;
    uint8_t protocol = 1u;
    uint8_t out_protocol;
    uint8_t out_to[4];
    uint8_t out_from[4];
    uint8_t out_datagram[8];
    uint8_t to_len = 0u;
    uint8_t from_len = 0u;
    uint16_t len = sizeof(out_datagram);

    CHECK(ofdm_encode_burst(&protocol, NULL, 0u, NULL, 0u, msg, 1u,
                            burst, (uint32_t)(sizeof(burst) / sizeof(burst[0])), &n) == 0,
          "empty addresses encode failed");
    CHECK(ofdm_encode_burst(&protocol, NULL, 0u, NULL, 0u, msg, 0u,
                            burst, (uint32_t)(sizeof(burst) / sizeof(burst[0])), &n) != 0,
          "empty datagram accepted");
    CHECK(ofdm_decode_burst(burst, 10u, &out_protocol, out_to, 4u, &to_len,
                            out_from, 4u, &from_len, out_datagram, &len) != 0,
          "short capture decoded");
    CHECK(ofdm_burst_samples(0u) == 0ul, "wire bytes zero");
    CHECK(ofdm_burst_samples(OFDM_MAX_RAW_WIRE + 1u) == 0ul, "wire bytes too large");
}

typedef struct {
    int called;
    uint8_t protocol;
    uint8_t to[32];
    uint8_t from[32];
    uint8_t to_len;
    uint8_t from_len;
    uint8_t datagram[64];
    uint16_t datagram_len;
} rx_capture_t;

static void rx_callback(void *user, uint8_t protocol,
                        const uint8_t *to, uint8_t to_len,
                        const uint8_t *from, uint8_t from_len,
                        const uint8_t *datagram, uint16_t datagram_len)
{
    rx_capture_t *c = (rx_capture_t *)user;
    if (c->called) {
        return;
    }
    c->called = 1;
    c->protocol = protocol;
    c->to_len = to_len < sizeof(c->to) ? to_len : (uint8_t)sizeof(c->to);
    c->from_len = from_len < sizeof(c->from) ? from_len : (uint8_t)sizeof(c->from);
    c->datagram_len = datagram_len < sizeof(c->datagram)
                          ? datagram_len : (uint16_t)sizeof(c->datagram);
    memcpy(c->to, to, c->to_len);
    memcpy(c->from, from, c->from_len);
    memcpy(c->datagram, datagram, c->datagram_len);
}

static void test_streaming_receiver(void)
{
    static const uint8_t protocol = 0x42u;
    static const uint8_t to[] = { 'Q', 'S', 'O' };
    static const uint8_t from[] = { 'M', '0', 'L', 'T', 'E' };
    static const uint8_t message[] = "streaming ofdm receiver";
    static ofdm_rx_t rx;
    rx_capture_t cap;
    uint32_t n = 0ul;
    uint32_t i;
    const uint32_t offset = 123ul;

    memset(&cap, 0, sizeof(cap));
    CHECK(ofdm_encode_burst(&protocol, to, (uint8_t)sizeof(to), from,
                            (uint8_t)sizeof(from), message,
                            (uint16_t)(sizeof(message) - 1u),
                            burst, (uint32_t)(sizeof(burst) / sizeof(burst[0])),
                            &n) == 0,
          "stream encode failed");
    ofdm_rx_init(&rx, rx_callback, &cap);
    for (i = 0ul; i < offset; i++) {
        ofdm_rx_push_sample(&rx, 0);
    }
    for (i = 0ul; i < n; i++) {
        ofdm_rx_push_sample(&rx, burst[i]);
    }
    CHECK(cap.called == 1, "stream callback not called once: %d", cap.called);
    CHECK(cap.protocol == protocol, "stream protocol %u", (unsigned)cap.protocol);
    CHECK(cap.to_len == sizeof(to) && memcmp(cap.to, to, sizeof(to)) == 0,
          "stream to mismatch");
    CHECK(cap.from_len == sizeof(from) && memcmp(cap.from, from, sizeof(from)) == 0,
          "stream from mismatch");
    CHECK(cap.datagram_len == sizeof(message) - 1u
              && memcmp(cap.datagram, message, sizeof(message) - 1u) == 0,
          "stream datagram mismatch");
    CHECK(rx.frames == 1u, "stream frame counter %u", (unsigned)rx.frames);
}

int main(void)
{
    test_symbol_primitives();
    test_burst_roundtrip();
    test_bad_inputs();
    test_streaming_receiver();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
