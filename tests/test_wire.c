/*
 * Host-side tests for the native wire framing code (firmware/src/host/).
 * Pure C, builds with gcc alongside the dsPIC sources.
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "../firmware/src/host/wire.h"
#include "../firmware/src/modem/ax25.h"

static int failures;

static void check(int cond, const char *what)
{
    if (!cond) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static void test_crc_vector(void)
{
    const uint8_t v[] = "123456789";
    check(ax25_fcs(v, 9u) == 0x906Eu, "CRC-16/X.25 check value");
}

static void test_mhi_v2_ping_vector(void)
{
    const uint8_t payload[] = {0x78u, 0x56u, 0x34u, 0x12u};
    const uint8_t expected[] = {
        0x03u, 0x02u, 0x04u, 0x01u, 0x01u, 0x01u, 0x01u, 0x02u,
        0x04u, 0x07u, 0x78u, 0x56u, 0x34u, 0x12u, 0x9du, 0xd9u
    };
    uint8_t decoded[32];
    uint8_t encoded[32];
    uint16_t decoded_len = wire_build(MSG_PING, 0u, 0u, payload,
                                      sizeof(payload), decoded, sizeof(decoded));
    uint16_t encoded_len = wire_cobs_encode(decoded, decoded_len,
                                            encoded, sizeof(encoded));
    check(encoded_len == sizeof(expected) &&
          memcmp(encoded, expected, sizeof(expected)) == 0, "MHI v2 PING vector");
}

static void test_cobs_roundtrip(void)
{
    uint8_t plain[600] = { 0u };
    uint8_t enc[640];
    uint8_t dec[640];
    uint16_t i;
    uint16_t elen;
    int16_t dlen;

    /* Empty input encodes to a single 0x01 code byte. */
    elen = wire_cobs_encode(plain, 0u, enc, sizeof(enc));
    check(elen == 1u && enc[0] == 0x01u, "COBS empty");
    dlen = wire_cobs_decode(enc, elen, dec, sizeof(dec));
    check(dlen == 0, "COBS empty decode");

    for (i = 0u; i < sizeof(plain); i++) {
        plain[i] = (uint8_t)((i * 7u) % 5u == 0u ? 0u : (uint8_t)(i | 1u));
    }
    plain[0] = 0u;
    plain[1] = 0u;
    plain[2] = 0u;
    plain[253] = 0u;
    for (i = 0u; i < 300u; i++) {
        plain[i] = (uint8_t)((i % 17u) ? 0x5Au : 0x00u);
    }
    elen = wire_cobs_encode(plain, sizeof(plain), enc, sizeof(enc));
    check(elen > 0u, "COBS encode 600 bytes");
    for (i = 0u; i < elen; i++) {
        check(enc[i] != 0u, "COBS output has no zero");
    }
    dlen = wire_cobs_decode(enc, elen, dec, sizeof(dec));
    check(dlen == (int16_t)sizeof(plain), "COBS decode length");
    check(memcmp(plain, dec, sizeof(plain)) == 0, "COBS roundtrip bytes");

    /* Long run of nonzero bytes exercises the 0xFF code path. */
    for (i = 0u; i < 510u; i++) {
        plain[i] = 0x41u;
    }
    plain[510] = 0u;
    plain[511] = 0x42u;
    elen = wire_cobs_encode(plain, 512u, enc, sizeof(enc));
    check(elen > 0u, "COBS encode long run");
    dlen = wire_cobs_decode(enc, elen, dec, sizeof(dec));
    check(dlen == 512 && memcmp(plain, dec, 512u) == 0,
          "COBS long run roundtrip");

    /* Rejects an embedded zero and oversized output. */
    enc[0] = 0u;
    check(wire_cobs_decode(enc, 1u, dec, sizeof(dec)) < 0,
          "COBS rejects zero code");
    enc[0] = 5u;
    enc[1] = 1u;
    check(wire_cobs_decode(enc, 2u, dec, sizeof(dec)) < 0,
          "COBS rejects short frame");
}

static void test_wire_build_parse(void)
{
    uint8_t payload[4] = { 1u, 2u, 3u, 4u };
    uint8_t frame[64];
    uint8_t bad[64];
    wire_msg_t msg;
    uint16_t len;

    len = wire_build(MSG_SEND, 0x1234u, 0x0000u, payload, sizeof(payload),
                     frame, sizeof(frame));
    check(len == 9u + 4u + 2u, "wire_build length");
    check(wire_parse(frame, len, &msg) == 1u, "wire_parse accepts");
    check(msg.version == 2u && msg.type == MSG_SEND, "wire_parse header");
    check(msg.seq == 0x1234u && msg.ack == 0u, "wire_parse seq/ack");
    check(msg.len == 4u && msg.payload[3] == 4u, "wire_parse payload");

    memcpy(bad, frame, len);
    bad[9] ^= 0x01u;
    check(wire_parse(bad, len, &msg) == 0u, "wire_parse rejects bad CRC");
    check(wire_parse(frame, (uint16_t)(len - 1u), &msg) == 0u,
          "wire_parse rejects truncated");
    check(wire_parse(frame, (uint16_t)(len + 1u), &msg) == 0u,
          "wire_parse rejects extra byte");

    /* Empty payload round trip. */
    len = wire_build(MSG_PING, 0u, 0u, 0, 0u, frame, sizeof(frame));
    check(len == 11u && wire_parse(frame, len, &msg) == 1u &&
          msg.len == 0u, "wire empty payload");
}

static void test_wire_limits(void)
{
    uint8_t payload[700];
    uint8_t frame[700];
    uint16_t len;

    memset(payload, 0x55, sizeof(payload));
    len = wire_build(MSG_RECEIVED, 1u, 0u, payload, 630u, frame, 640u);
    check(len == 0u, "wire_build rejects over capacity");
    len = wire_build(MSG_RECEIVED, 1u, 0u, payload, 629u, frame, 640u);
    check(len == 640u, "wire_build fills 640 exactly");
}

int main(void)
{
    test_crc_vector();
    test_mhi_v2_ping_vector();
    test_cobs_roundtrip();
    test_wire_build_parse();
    test_wire_limits();
    if (failures) {
        printf("%d wire test(s) failed\n", failures);
        return 1;
    }
    printf("wire tests passed\n");
    return 0;
}
