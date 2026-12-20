/*
 * Host test suite for the portable IL2P+CRC framing core.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "modem/il2p.h"
#include "modem/ax25.h"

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

#define TEST_AX_CAP 1200u
#define TEST_WIRE_CAP 1400u

static uint32_t rng_state = 0x12345678ul;

static uint32_t rng_next(void)
{
    uint32_t x = rng_state;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static void fill_random(uint8_t *buf, uint16_t len)
{
    uint16_t i;

    for (i = 0u; i < len; i++) {
        buf[i] = (uint8_t)rng_next();
    }
}

static uint8_t hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return (uint8_t)(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return (uint8_t)(c - 'a' + 10);
    }
    if (c >= 'A' && c <= 'F') {
        return (uint8_t)(c - 'A' + 10);
    }
    return 0u;
}

static uint16_t parse_hex(const char *hex, uint8_t *out, uint16_t cap)
{
    uint16_t len = (uint16_t)(strlen(hex) / 2u);
    uint16_t i;

    if (len > cap) {
        return 0u;
    }
    for (i = 0u; i < len; i++) {
        out[i] = (uint8_t)((hex_nibble(hex[i * 2u]) << 4) |
                           hex_nibble(hex[i * 2u + 1u]));
    }
    return len;
}

static void make_address(uint8_t *out, const char *call, uint8_t ssid,
                         uint8_t last, uint8_t cbit)
{
    uint8_t i;
    size_t call_len = strlen(call);

    for (i = 0u; i < 6u; i++) {
        uint8_t ch = (uint8_t)' ';
        if ((size_t)i < call_len) {
            ch = (uint8_t)call[i];
        }
        out[i] = (uint8_t)(ch << 1);
    }
    out[6] = (uint8_t)((cbit ? 0x80u : 0u) | 0x60u |
                       ((ssid & 0x0Fu) << 1) | (last ? 1u : 0u));
}

static uint16_t make_ui_frame(uint8_t *out, const uint8_t *info,
                              uint16_t info_len)
{
    make_address(out, "KA2DEW", 2u, 0u, 1u);
    make_address(out + 7u, "KK4HEJ", 7u, 1u, 0u);
    out[14] = 0x03u;
    out[15] = 0xF0u;
    if (info_len > 0u) {
        memcpy(out + 16u, info, info_len);
    }
    return (uint16_t)(16u + info_len);
}

typedef struct {
    uint8_t frames[4][IL2P_MAX_FRAME_BYTES];
    uint16_t lens[4];
    uint16_t calls;
} capture_t;

static void capture_cb(void *user, const uint8_t *frame, uint16_t len)
{
    capture_t *c = (capture_t *)user;

    if (c->calls < 4u && len <= IL2P_MAX_FRAME_BYTES) {
        memcpy(c->frames[c->calls], frame, len);
        c->lens[c->calls] = len;
    }
    c->calls++;
}

static void push_sync_bits(il2p_deframer_t *st, int flip_bit, int invert)
{
    int i;

    for (i = 0; i < 24; i++) {
        uint8_t b = (uint8_t)((IL2P_SYNC_WORD >> (23 - i)) & 1ul);

        if (i == flip_bit) {
            b ^= 1u;
        }
        if (invert) {
            b ^= 1u;
        }
        il2p_deframer_push_bit(st, b);
    }
}

static void push_wire_bits(il2p_deframer_t *st, const uint8_t *wire,
                           uint16_t len, int invert)
{
    uint16_t i;
    uint8_t mask;

    for (i = 0u; i < len; i++) {
        uint8_t b = wire[i];

        for (mask = 0x80u; mask != 0u; mask >>= 1) {
            uint8_t bit = (uint8_t)((b & mask) ? 1u : 0u);

            if (invert) {
                bit ^= 1u;
            }
            il2p_deframer_push_bit(st, bit);
        }
    }
}

/* ------------------------------------------------------------------ */

static void test_crc_hamming_and_scrambler(void)
{
    static const uint8_t text[] = "123456789";
    static const uint8_t enc_table[16] = {
        0x0u, 0x71u, 0x62u, 0x13u, 0x54u, 0x25u, 0x36u, 0x47u,
        0x38u, 0x49u, 0x5Au, 0x2Bu, 0x6Cu, 0x1Du, 0x0Eu, 0x7Fu
    };
    static const uint8_t wire13[13] = {
        0x26u, 0x57u, 0x4Du, 0x57u, 0xF1u, 0xD2u, 0xA8u,
        0xF0u, 0x6Au, 0xF2u, 0x7Bu, 0xADu, 0x23u
    };
    uint8_t desc[13];
    uint8_t re[13];
    uint8_t input[300];
    uint8_t scr[300];
    uint8_t out[300];
    uint8_t buf[300];
    uint8_t nibble;
    uint8_t code;
    uint16_t i;
    uint16_t len;

    CHECK(ax25_fcs(text, 9u) == 0x906Eu,
          "CRC-16/X.25 check value expected 0x906E got 0x%04X",
          (unsigned)ax25_fcs(text, 9u));

    for (i = 0u; i < 16u; i++) {
        nibble = (uint8_t)i;
        code = il2p_hamming74_encode(nibble);
        CHECK(code == enc_table[nibble], "hamming encode %u", (unsigned)nibble);
        CHECK(il2p_hamming74_decode(code) == nibble,
              "hamming decode clean %u", (unsigned)nibble);
        {
            uint8_t b;
            for (b = 0u; b < 7u; b++) {
                CHECK(il2p_hamming74_decode((uint8_t)(code ^ (1u << b))) == nibble,
                      "hamming decode single bit %u nibble %u",
                      (unsigned)b, (unsigned)nibble);
            }
        }
    }
    CHECK(il2p_hamming74_encode(0x7u) == 0x47u, "hamming example encode");
    CHECK(il2p_hamming74_decode(0x6u) == 0x0Eu, "hamming example decode");

    /* Spec S-frame first 13 wire bytes: descramble then scramble. */
    il2p_descramble_block(wire13, desc, 13u);
    il2p_scramble_block(desc, re, 13u);
    CHECK(memcmp(re, wire13, 13u) == 0,
          "scrambler pinned to spec S-frame header");

    for (len = 1u; len <= 250u; len++) {
        fill_random(input, len);
        il2p_scramble_block(input, scr, len);
        il2p_descramble_block(scr, out, len);
        CHECK(memcmp(out, input, len) == 0,
              "scramble/descramble identity len %u", (unsigned)len);

        memcpy(buf, input, len);
        il2p_scramble_block(buf, buf, len);
        il2p_descramble_block(buf, buf, len);
        CHECK(memcmp(buf, input, len) == 0,
              "in-place scramble/descramble len %u", (unsigned)len);
    }

    memset(input, 0, 239u);
    il2p_scramble_block(input, scr, 239u);
    CHECK(memcmp(input, scr, 239u) != 0, "zero block scrambles non-zero");
}

static void test_layout_and_rs(void)
{
    static const struct {
        uint16_t payload;
        uint16_t blocks;
        uint16_t small;
        uint16_t large_count;
        uint16_t small_count;
    } cases[] = {
        {0u, 0u, 0u, 0u, 0u},
        {1u, 1u, 1u, 0u, 1u},
        {9u, 1u, 9u, 0u, 1u},
        {239u, 1u, 239u, 0u, 1u},
        {240u, 2u, 120u, 0u, 2u},
        {241u, 2u, 120u, 1u, 1u},
        {478u, 2u, 239u, 0u, 2u},
        {479u, 3u, 159u, 2u, 1u},
        {512u, 3u, 170u, 2u, 1u},
        {1023u, 5u, 204u, 3u, 2u}
    };
    il2p_layout_t layout;
    uint16_t p;
    uint16_t i;
    uint8_t data[240];
    uint8_t parity[16];
    uint8_t cw[255];
    uint8_t orig[255];
    int rc;

    for (i = 0u; i < (uint16_t)(sizeof(cases) / sizeof(cases[0])); i++) {
        CHECK(il2p_block_layout(cases[i].payload, &layout) == 1u,
              "layout valid %u", (unsigned)cases[i].payload);
        CHECK(layout.block_count == cases[i].blocks,
              "layout blocks %u", (unsigned)cases[i].payload);
        CHECK(layout.small_size == cases[i].small,
              "layout small %u", (unsigned)cases[i].payload);
        CHECK(layout.large_count == cases[i].large_count,
              "layout large count %u", (unsigned)cases[i].payload);
        CHECK(layout.small_count == cases[i].small_count,
              "layout small count %u", (unsigned)cases[i].payload);
        CHECK(layout.wire_length ==
              (uint16_t)(cases[i].payload + cases[i].blocks * 16u),
              "layout wire length %u", (unsigned)cases[i].payload);
        CHECK(il2p_wire_length(cases[i].payload) ==
              (uint16_t)(15u + layout.wire_length + 4u),
              "wire length %u", (unsigned)cases[i].payload);
    }
    for (p = 0u; p <= 1023u; p++) {
        uint16_t total;

        CHECK(il2p_block_layout(p, &layout) == 1u, "layout p=%u", (unsigned)p);
        total = (uint16_t)(layout.large_count * layout.large_size +
                           layout.small_count * layout.small_size);
        CHECK(total == p, "layout sum p=%u got %u", (unsigned)p, (unsigned)total);
        if (layout.block_count > 0u) {
            CHECK(layout.small_size > 0u, "layout small > 0 p=%u", (unsigned)p);
        }
        if (layout.large_count > 0u) {
            CHECK(layout.large_size <= 239u, "layout large <= 239 p=%u",
                  (unsigned)p);
        }
    }
    CHECK(il2p_wire_length(0u) == 19u, "wire length payload 0");
    CHECK(il2p_wire_length(512u) == 579u, "wire length payload 512");
    CHECK(il2p_wire_length(1023u) == 1122u, "wire length payload 1023");
    CHECK(il2p_wire_length(1024u) == 0u, "wire length payload 1024 invalid");
    CHECK(il2p_block_layout(1024u, &layout) == 0u, "layout 1024 invalid");
#if IL2P_MAX_FRAME_BYTES == 512
    CHECK(IL2P_MAX_WIRE_BYTES == 579u, "default max wire bytes");
#endif

    /* RS header code: 13 data + 2 parity, corrects one byte. */
    fill_random(data, 13u);
    CHECK(il2p_rs_encode(data, 13u, parity, 2u) == IL2P_OK, "rs2 encode");
    memcpy(cw, data, 13u);
    memcpy(cw + 13u, parity, 2u);
    CHECK(il2p_rs_decode(cw, 15u, 2u) == 0, "rs2 clean");
    CHECK(memcmp(cw, data, 13u) == 0 && memcmp(cw + 13u, parity, 2u) == 0,
          "rs2 systematic");
    memcpy(orig, cw, 15u);
    cw[4] ^= 0x5Au;
    rc = il2p_rs_decode(cw, 15u, 2u);
    CHECK(rc == 1, "rs2 one error corrected count %d", rc);
    CHECK(memcmp(cw, orig, 15u) == 0, "rs2 one error restored");

    /* RS payload code: up to 239 data + 16 parity, corrects eight bytes. */
    for (i = 0u; i < (uint16_t)(sizeof(cases) / sizeof(cases[0])); i++) {
        uint16_t dlen = cases[i].payload;
        uint16_t total = (uint16_t)(dlen + 16u);
        uint16_t k;
        uint16_t pos;
        int err;

        if (dlen == 0u || dlen > 239u) {
            continue;
        }
        fill_random(data, dlen);
        CHECK(il2p_rs_encode(data, dlen, parity, 16u) == IL2P_OK,
              "rs16 encode dlen %u", (unsigned)dlen);
        memcpy(cw, data, dlen);
        memcpy(cw + dlen, parity, 16u);
        CHECK(il2p_rs_decode(cw, total, 16u) == 0,
              "rs16 clean dlen %u", (unsigned)dlen);
        CHECK(memcmp(cw, data, dlen) == 0 &&
              memcmp(cw + dlen, parity, 16u) == 0,
              "rs16 systematic dlen %u", (unsigned)dlen);

        memcpy(orig, cw, total);
        for (k = 0u; k < 8u; k++) {
            pos = (uint16_t)(((uint32_t)k * total) / 8u);
            cw[pos] ^= (uint8_t)(0x11u + k);
        }
        rc = il2p_rs_decode(cw, total, 16u);
        CHECK(rc == 8, "rs16 eight errors count %d dlen %u", rc,
              (unsigned)dlen);
        CHECK(memcmp(cw, orig, total) == 0,
              "rs16 eight errors restored dlen %u", (unsigned)dlen);

        memcpy(orig, cw, total);
        for (k = 0u; k < 9u; k++) {
            pos = (uint16_t)(((uint32_t)k * total) / 9u);
            cw[pos] ^= (uint8_t)(0x80u + k);
        }
        err = il2p_rs_decode(cw, total, 16u);
        CHECK(err < 0, "rs16 nine errors rejected dlen %u got %d",
              (unsigned)dlen, err);
    }
    fill_random(data, 239u);
    CHECK(il2p_rs_encode(data, 239u, parity, 16u) == IL2P_OK,
          "rs16 max block encode");
    CHECK(il2p_rs_encode(data, 240u, parity, 16u) == IL2P_ERR_TOO_LARGE,
          "rs16 oversized encode rejected");
    CHECK(il2p_rs_encode(data, 10u, parity, 3u) == IL2P_ERR_ARG,
          "rs odd parity rejected");
    CHECK(il2p_rs_decode(cw, 16u, 16u) == -1,
          "rs decode too short rejected");
}

/* ------------------------------------------------------------------ */

static void test_spec_vectors(void)
{
    static const struct {
        const char *name;
        const char *ax_hex;
        const char *wire_hex;
        const char *wire_bit7_hex;
        const char *wire_type0_hex;
    } vectors[] = {
        {
            "S",
            "968264888AAEE4969668908A946F81",
            "26574D57F1D2A8F06AF27BAD23BDC07F001D2B",
            "AE9FA78F1386C409882EDFBE19A8377F001D2B",
            "87B859B7A1CC2457D60B367CF17CD5904EA948A4B7C34307927E50B74023615FCF1801CBB269D0680F7A2B1C99587F001D2B"
        },
        {
            "UI",
            "86A24040404060969668908A94FF03F0",
            "6AEA9CC20111FC141FDA6EF25391BD476C5454",
            "E222761AE34590EDFD06CAE169844A476C5454",
            "87B859B7A1CC24DF96A144ECBD64018175A09995D7F42E67299D9D821FF33A9394A99A31ACB97171D4D10DAECA2211476C5454"
        },
        {
            "I",
            "968264888AAEE4969668908A9465B8CF303132333435363738",
            "26136D028CFEFBE8AA942D6A3443353C699F0C755A38A17FA5DAD8F6EA57373DB12AB0DE44A820D01D5A2B38",
            "AEDB87DA6EAA9711484889790E56C23C699F0C755A38A17FA5DAD8F6EA57373DB12AB0DE44A820D01D5A2B38",
            "87B859B7A1CC24DF1E69AEBC975BEE904EA948A4B7C34307927E50B74AB6FBF2E6231385AD33978BF84E614F71B5116B77C2526C1FB9BC331D5A2B38"
        }
    };
    uint16_t v;

    for (v = 0u; v < (uint16_t)(sizeof(vectors) / sizeof(vectors[0])); v++) {
        uint8_t ax[128];
        uint8_t wire[256];
        uint8_t expected[256];
        uint8_t out[128];
        uint8_t header[IL2P_HEADER_BYTES];
        uint8_t header_dec[IL2P_HEADER_BYTES];
        uint8_t header_tmp[IL2P_HEADER_BYTES];
        uint8_t header_type = 0u;
        uint16_t ax_len;
        uint16_t wire_len;
        uint16_t expected_len;
        uint16_t out_len;
        uint16_t off = 0u;
        uint16_t count = 0u;
        uint16_t enc_len = 0u;
        il2p_err_t err;
        capture_t cap;
        il2p_deframer_t st;

        ax_len = parse_hex(vectors[v].ax_hex, ax, sizeof(ax));
        wire_len = parse_hex(vectors[v].wire_hex, wire, sizeof(wire));
        expected_len = parse_hex(vectors[v].wire_bit7_hex, expected,
                                 sizeof(expected));
        CHECK(expected_len != 0u, "%s type1 bit7 hex", vectors[v].name);

        /* Spec v0.6 exact vector with legacyMaxFecBit = false (Type 1). */
        CHECK(il2p_header_encode_type1(ax, ax_len, 0u, header, &off) == 1u,
              "%s type1 header encode", vectors[v].name);
        err = il2p_encode_with_header(ax, ax_len, header, off, out,
                                      sizeof(out), &enc_len);
        CHECK(err == IL2P_OK && enc_len == wire_len &&
              memcmp(out, wire, wire_len) == 0,
              "%s spec encode exact (err %d len %u)", vectors[v].name,
              (int)err, (unsigned)enc_len);

        err = il2p_decode_wire(wire, wire_len, out, sizeof(out), &out_len);
        CHECK(err == IL2P_OK && out_len == ax_len &&
              memcmp(out, ax, ax_len) == 0,
              "%s spec decode exact (err %d len %u)", vectors[v].name,
              (int)err, (unsigned)out_len);

        err = il2p_decode_header(wire, wire_len, header_dec, &header_type,
                                 &count);
        CHECK(err == IL2P_OK && header_type == 1u &&
              count == (uint16_t)(ax_len - off),
              "%s header decode type %u count %u", vectors[v].name,
              (unsigned)header_type, (unsigned)count);
        CHECK(memcmp(header_dec, header, IL2P_HEADER_BYTES) == 0,
              "%s header decode exact", vectors[v].name);

        /* pdn default Type 1 with RESERVED/max-FEC bit 7 set. */
        CHECK(il2p_header_encode_type1(ax, ax_len, 1u, header, &off) == 1u,
              "%s type1 bit7 header encode", vectors[v].name);
        err = il2p_encode_with_header(ax, ax_len, header, off, out,
                                      sizeof(out), &enc_len);
        CHECK(err == IL2P_OK && enc_len == expected_len &&
              memcmp(out, expected, expected_len) == 0,
              "%s type1 bit7 encode exact (err %d len %u)", vectors[v].name,
              (int)err, (unsigned)enc_len);
        {
            uint8_t dec[128];
            err = il2p_decode_wire(out, enc_len, dec, sizeof(dec), &out_len);
            CHECK(err == IL2P_OK && out_len == ax_len &&
                  memcmp(dec, ax, ax_len) == 0,
                  "%s type1 bit7 decode exact", vectors[v].name);
        }

        /* Type 0 with bit 7 set: what il2p_encode_frame transmits. */
        {
            uint8_t wire_t0[256];
            uint8_t wire_t0_expected[256];
            uint16_t t0_len = 0u;
            uint16_t t0_expected_len;

            err = il2p_encode_frame(ax, ax_len, wire_t0, sizeof(wire_t0),
                                    &t0_len);
            CHECK(err == IL2P_OK, "%s type0 encode err %d",
                  vectors[v].name, (int)err);
            t0_expected_len = parse_hex(vectors[v].wire_type0_hex,
                                        wire_t0_expected,
                                        sizeof(wire_t0_expected));
            CHECK(t0_len == t0_expected_len &&
                  memcmp(wire_t0, wire_t0_expected, t0_len) == 0,
                  "%s type0 bit7 encode exact", vectors[v].name);
            err = il2p_decode_wire(wire_t0, t0_len, out, sizeof(out),
                                   &out_len);
            CHECK(err == IL2P_OK && out_len == ax_len &&
                  memcmp(out, ax, ax_len) == 0,
                  "%s type0 decode exact", vectors[v].name);

            err = il2p_decode_header(wire_t0, t0_len, header_tmp,
                                     &header_type, &count);
            CHECK(err == IL2P_OK && header_type == 0u &&
                  (header_tmp[0] & 0x80u) != 0u && count == ax_len,
                  "%s type0 header bit7 and count", vectors[v].name);
        }

        /* RESERVED bit clear on RX is accepted too. */
        {
            uint8_t header0[IL2P_HEADER_BYTES];
            uint8_t wire0[256];
            uint16_t wire0_len = 0u;

            CHECK(il2p_header_encode_type0(ax_len, 0u, header0) == 1u,
                  "%s type0 bit0 header", vectors[v].name);
            err = il2p_encode_with_header(ax, ax_len, header0, 0u, wire0,
                                          sizeof(wire0), &wire0_len);
            CHECK(err == IL2P_OK, "%s type0 bit0 encode", vectors[v].name);
            err = il2p_decode_wire(wire0, wire0_len, out, sizeof(out),
                                   &out_len);
            CHECK(err == IL2P_OK && out_len == ax_len &&
                  memcmp(out, ax, ax_len) == 0,
                  "%s type0 reserved clear decode", vectors[v].name);
        }

        /* Streaming decode of the exact spec Type 1 vector. */
        memset(&cap, 0, sizeof(cap));
        il2p_deframer_init(&st, capture_cb, &cap);
        push_sync_bits(&st, -1, 0);
        il2p_deframer_push_bytes(&st, wire, wire_len);
        CHECK(cap.calls == 1u && cap.lens[0] == ax_len &&
              memcmp(cap.frames[0], ax, ax_len) == 0,
              "%s streaming Type 1 decode", vectors[v].name);
        CHECK(st.frames_ok == 1u, "%s streaming frames_ok", vectors[v].name);
    }
}

/* ------------------------------------------------------------------ */

static void test_roundtrips(void)
{
    uint8_t ax[IL2P_MAX_FRAME_BYTES];
    uint8_t wire[IL2P_MAX_WIRE_BYTES];
    uint8_t out[IL2P_MAX_FRAME_BYTES];
    uint8_t info[IL2P_MAX_FRAME_BYTES];
    uint8_t ui[IL2P_MAX_FRAME_BYTES];
    uint16_t len;
    uint16_t wlen;
    uint16_t olen;
    uint16_t i;
    static const uint16_t boundaries[] = {
        1u, 15u, 16u, 238u, 239u, 240u, 477u, 478u, 479u, 512u
    };

    /* Every frame length from 1 through the configured maximum. */
    for (len = 1u; len <= IL2P_MAX_FRAME_BYTES; len++) {
        il2p_err_t err;

        fill_random(ax, len);
        err = il2p_encode_frame(ax, len, wire, sizeof(wire), &wlen);
        if (err != IL2P_OK || wlen != il2p_wire_length(len) ||
            wlen > sizeof(wire)) {
            CHECK(0, "encode len %u err %d wlen %u", (unsigned)len,
                  (int)err, (unsigned)wlen);
            continue;
        }
        err = il2p_decode_wire(wire, wlen, out, sizeof(out), &olen);
        if (err != IL2P_OK || olen != len ||
            memcmp(out, ax, len) != 0) {
            CHECK(0, "decode len %u err %d olen %u", (unsigned)len,
                  (int)err, (unsigned)olen);
        } else {
            checks++;
        }
    }

    /* Block boundary lengths with streaming deframer too. */
    for (i = 0u; i < (uint16_t)(sizeof(boundaries) / sizeof(boundaries[0])); i++) {
        il2p_layout_t layout;
        capture_t cap;
        il2p_deframer_t st;
        il2p_err_t err;

        len = boundaries[i];
        if (len > IL2P_MAX_FRAME_BYTES) {
            continue;
        }
        fill_random(ax, len);
        err = il2p_encode_frame(ax, len, wire, sizeof(wire), &wlen);
        CHECK(err == IL2P_OK, "boundary encode %u", (unsigned)len);
        err = il2p_decode_wire(wire, wlen, out, sizeof(out), &olen);
        CHECK(err == IL2P_OK && olen == len &&
              memcmp(out, ax, len) == 0,
              "boundary decode %u", (unsigned)len);
        CHECK(il2p_block_layout(len, &layout) == 1u,
              "boundary layout %u", (unsigned)len);
        CHECK(layout.block_count ==
              (uint16_t)((len + 238u) / 239u),
              "boundary block count %u", (unsigned)len);

        memset(&cap, 0, sizeof(cap));
        il2p_deframer_init(&st, capture_cb, &cap);
        push_sync_bits(&st, -1, 0);
        il2p_deframer_push_bytes(&st, wire, wlen);
        CHECK(cap.calls == 1u && cap.lens[0] == len &&
              memcmp(cap.frames[0], ax, len) == 0,
              "boundary streaming %u", (unsigned)len);
    }

    /* AX.25 UI frames with information lengths around block boundaries. */
    {
        static const uint16_t info_lens[] = {
            0u, 1u, 100u, 238u, 239u, 240u, 477u, 478u, 479u, 496u
        };
        for (i = 0u; i < (uint16_t)(sizeof(info_lens) / sizeof(info_lens[0]));
             i++) {
            uint16_t ilen = info_lens[i];
            uint16_t flen;
            il2p_err_t err;

            fill_random(info, ilen);
            flen = make_ui_frame(ui, info, ilen);
            if (flen > IL2P_MAX_FRAME_BYTES) {
                CHECK(il2p_encode_frame(ui, flen, wire, sizeof(wire), &wlen) ==
                      IL2P_ERR_TOO_LARGE, "UI info %u oversized",
                      (unsigned)ilen);
                continue;
            }
            err = il2p_encode_frame(ui, flen, wire, sizeof(wire), &wlen);
            CHECK(err == IL2P_OK, "UI info %u encode err %d",
                  (unsigned)ilen, (int)err);
            err = il2p_decode_wire(wire, wlen, out, sizeof(out), &olen);
            CHECK(err == IL2P_OK && olen == flen &&
                  memcmp(out, ui, flen) == 0,
                  "UI info %u roundtrip", (unsigned)ilen);
        }
    }
}

/* ------------------------------------------------------------------ */

static void test_error_correction(void)
{
    static const char *i_ax_hex =
        "968264888AAEE4969668908A9465B8CF303132333435363738";
    static const char *i_wire_hex =
        "26136D028CFEFBE8AA942D6A3443353C699F0C755A38A17FA5DAD8F6EA57373DB12AB0DE44A820D01D5A2B38";
    static const char *s_wire_hex =
        "26574D57F1D2A8F06AF27BAD23BDC07F001D2B";
    uint8_t ax[128];
    uint8_t wire[128];
    uint8_t bad[128];
    uint8_t out[128];
    uint16_t ax_len;
    uint16_t wire_len;
    uint16_t out_len;
    uint16_t i;

    ax_len = parse_hex(i_ax_hex, ax, sizeof(ax));
    wire_len = parse_hex(i_wire_hex, wire, sizeof(wire));

    /* One corrupted header byte is repaired. */
    memcpy(bad, wire, wire_len);
    bad[4] ^= 0x5Au;
    CHECK(il2p_decode_wire(bad, wire_len, out, sizeof(out), &out_len) ==
          IL2P_OK && out_len == ax_len && memcmp(out, ax, ax_len) == 0,
          "header one byte correction");
    memcpy(bad, wire, wire_len);
    bad[14] ^= 0x01u;
    CHECK(il2p_decode_wire(bad, wire_len, out, sizeof(out), &out_len) ==
          IL2P_OK && out_len == ax_len && memcmp(out, ax, ax_len) == 0,
          "header parity byte correction");

    /* Three header byte errors must be rejected (any path). */
    memcpy(bad, wire, wire_len);
    bad[1] ^= 0xFFu;
    bad[5] ^= 0xFFu;
    bad[9] ^= 0xFFu;
    CHECK(il2p_decode_wire(bad, wire_len, out, sizeof(out), &out_len) !=
          IL2P_OK, "three header errors rejected");

    /* Eight corrupted payload block bytes are repaired. */
    memcpy(bad, wire, wire_len);
    for (i = 0u; i < 8u; i++) {
        bad[15u + i * 3u] ^= (uint8_t)(0x11u + i);
    }
    CHECK(il2p_decode_wire(bad, wire_len, out, sizeof(out), &out_len) ==
          IL2P_OK && out_len == ax_len && memcmp(out, ax, ax_len) == 0,
          "payload eight byte correction");

    /* Nine payload errors exceed the 16-parity budget. */
    memcpy(bad, wire, wire_len);
    for (i = 0u; i < 9u; i++) {
        bad[15u + i * 2u] ^= (uint8_t)(0x41u + i);
    }
    CHECK(il2p_decode_wire(bad, wire_len, out, sizeof(out), &out_len) !=
          IL2P_OK, "payload nine errors rejected");

    /* Multi-block frame: eight errors per block repaired, nine rejected. */
    {
        uint8_t big_ax[512];
        uint8_t big_orig[512];
        uint8_t big_dec[512];
        uint8_t big_wire[579];
        uint8_t big_bad[600];
        uint16_t big_wlen;
        uint16_t starts[3];
        uint16_t b;
        il2p_layout_t layout;
        il2p_err_t err;

        fill_random(big_ax, sizeof(big_ax));
        memcpy(big_orig, big_ax, sizeof(big_ax));
        err = il2p_encode_frame(big_ax, sizeof(big_ax), big_wire,
                                sizeof(big_wire), &big_wlen);
        CHECK(err == IL2P_OK && big_wlen == 579u,
              "512 frame encode err %d len %u", (int)err,
              (unsigned)big_wlen);
        CHECK(il2p_block_layout(512u, &layout) == 1u &&
              layout.block_count == 3u &&
              layout.large_count == 2u &&
              layout.large_size == 171u &&
              layout.small_size == 170u,
              "512 block layout");

        starts[0] = 15u;
        starts[1] = (uint16_t)(starts[0] + 171u + 16u);
        starts[2] = (uint16_t)(starts[1] + 171u + 16u);

        memcpy(big_bad, big_wire, big_wlen);
        for (b = 0u; b < 3u; b++) {
            for (i = 0u; i < 8u; i++) {
                uint16_t pos = (uint16_t)(starts[b] + i * 7u);
                big_bad[pos] ^= (uint8_t)(0x21u + b + i);
            }
        }
        err = il2p_decode_wire(big_bad, big_wlen, out, sizeof(out),
                               &out_len);
        CHECK(err == IL2P_ERR_CAPACITY, "multi-block small out rejected");
        err = il2p_decode_wire(big_bad, big_wlen, big_dec, sizeof(big_dec),
                               &out_len);
        CHECK(err == IL2P_OK && out_len == 512u &&
              memcmp(big_dec, big_orig, 512u) == 0,
              "multi-block eight errors each (err %d)", (int)err);
        memcpy(big_bad, big_wire, big_wlen);
        for (i = 0u; i < 9u; i++) {
            uint16_t pos = (uint16_t)(starts[1] + i * 5u);
            big_bad[pos] ^= (uint8_t)(0x61u + i);
        }
        err = il2p_decode_wire(big_bad, big_wlen, big_dec, sizeof(big_dec),
                               &out_len);
        CHECK(err == IL2P_ERR_RS, "multi-block nine errors rejected (err %d)",
              (int)err);
    }

    /* Trailer Hamming absorbs one bit error in each of the four bytes. */
    {
        uint8_t s_wire[64];
        uint8_t s_ax[32];
        uint16_t s_len;
        uint16_t s_ax_len;
        il2p_err_t err;

        s_ax_len = parse_hex("968264888AAEE4969668908A946F81", s_ax,
                             sizeof(s_ax));
        s_len = parse_hex(s_wire_hex, s_wire, sizeof(s_wire));
        memcpy(bad, s_wire, s_len);
        for (i = 0u; i < 4u; i++) {
            bad[s_len - 4u + i] ^= (uint8_t)(1u << i);
        }
        err = il2p_decode_wire(bad, s_len, out, sizeof(out), &out_len);
        CHECK(err == IL2P_OK && out_len == s_ax_len &&
              memcmp(out, s_ax, s_ax_len) == 0,
              "trailer single bit per byte corrected (err %d)", (int)err);

        /* Wrong but valid Hamming codeword in trailer is a CRC failure. */
        memcpy(bad, s_wire, s_len);
        {
            uint8_t nib = il2p_hamming74_decode(bad[s_len - 4u]);
            bad[s_len - 4u] = il2p_hamming74_encode((uint8_t)(nib ^ 1u));
        }
        err = il2p_decode_wire(bad, s_len, out, sizeof(out), &out_len);
        CHECK(err == IL2P_ERR_CRC, "wrong CRC rejected as CRC error got %d",
              (int)err);

        CHECK(il2p_decode_wire(s_wire, (uint16_t)(s_len - 1u), out,
                               sizeof(out), &out_len) == IL2P_ERR_LENGTH,
              "truncated wire rejected");
        memcpy(bad, s_wire, s_len);
        bad[s_len] = 0x00u;
        CHECK(il2p_decode_wire(bad, (uint16_t)(s_len + 1u), out,
                               sizeof(out), &out_len) == IL2P_ERR_LENGTH,
              "overlong wire rejected");
        CHECK(il2p_decode_wire(s_wire, 15u, out, sizeof(out), &out_len) ==
              IL2P_ERR_LENGTH, "header without body or trailer rejected");
        CHECK(il2p_decode_wire(s_wire, 0u, out, sizeof(out), &out_len) ==
              IL2P_ERR_LENGTH, "empty wire rejected");
    }
}

/* ------------------------------------------------------------------ */

static void test_deframer(void)
{
    static const char *s_ax_hex = "968264888AAEE4969668908A946F81";
    static const char *i_ax_hex =
        "968264888AAEE4969668908A9465B8CF303132333435363738";
    uint8_t ax1[128];
    uint8_t ax2[128];
    uint8_t wire1[512];
    uint8_t wire2[512];
    uint8_t bad[600];
    uint16_t ax1_len;
    uint16_t ax2_len;
    uint16_t wire1_len;
    uint16_t wire2_len;
    capture_t cap;
    il2p_deframer_t st;
    uint16_t i;

    ax1_len = parse_hex(s_ax_hex, ax1, sizeof(ax1));
    ax2_len = parse_hex(i_ax_hex, ax2, sizeof(ax2));
    CHECK(il2p_encode_frame(ax1, ax1_len, wire1, sizeof(wire1),
                            &wire1_len) == IL2P_OK, "deframer frame1 encode");
    CHECK(il2p_encode_frame(ax2, ax2_len, wire2, sizeof(wire2),
                            &wire2_len) == IL2P_OK, "deframer frame2 encode");

    /* Preamble, sync with one flipped bit, MSB-first bit stream. */
    memset(&cap, 0, sizeof(cap));
    il2p_deframer_init(&st, capture_cb, &cap);
    for (i = 0u; i < 32u; i++) {
        il2p_deframer_push_bit(&st, (uint8_t)(i & 1u));
    }
    push_sync_bits(&st, 11, 0);
    push_wire_bits(&st, wire1, wire1_len, 0);
    CHECK(cap.calls == 1u && cap.lens[0] == ax1_len &&
          memcmp(cap.frames[0], ax1, ax1_len) == 0,
          "sync one bit tolerance and preamble");
    CHECK(st.frames_ok == 1u && st.frame_ready == 1u &&
          st.frame_len == ax1_len, "deframer status fields");

    /* push_bytes is MSB first. */
    memset(&cap, 0, sizeof(cap));
    il2p_deframer_init(&st, capture_cb, &cap);
    push_sync_bits(&st, -1, 0);
    il2p_deframer_push_bytes(&st, wire1, wire1_len);
    CHECK(cap.calls == 1u && cap.lens[0] == ax1_len &&
          memcmp(cap.frames[0], ax1, ax1_len) == 0,
          "push_bytes MSB first");

    /* Two sync bit errors do not match; a following good sync still does. */
    memset(&cap, 0, sizeof(cap));
    il2p_deframer_init(&st, capture_cb, &cap);
    for (i = 0u; i < 24u; i++) {
        uint8_t b = (uint8_t)((IL2P_SYNC_WORD >> (23 - (int)i)) & 1ul);
        if (i == 3u || i == 17u) {
            b ^= 1u;
        }
        il2p_deframer_push_bit(&st, b);
    }
    push_wire_bits(&st, wire1, wire1_len, 0);
    CHECK(cap.calls == 0u, "two sync bit errors rejected");
    push_sync_bits(&st, -1, 0);
    push_wire_bits(&st, wire1, wire1_len, 0);
    CHECK(cap.calls == 1u && memcmp(cap.frames[0], ax1, ax1_len) == 0,
          "good sync after failed sync decodes");

    /* Complemented sync, inverted stream. */
    memset(&cap, 0, sizeof(cap));
    il2p_deframer_init(&st, capture_cb, &cap);
    push_sync_bits(&st, -1, 1);
    push_wire_bits(&st, wire1, wire1_len, 1);
    CHECK(cap.calls == 1u && cap.lens[0] == ax1_len &&
          memcmp(cap.frames[0], ax1, ax1_len) == 0,
          "complement sync and inverted stream");

    /* Back-to-back frames with no preamble between them. */
    memset(&cap, 0, sizeof(cap));
    il2p_deframer_init(&st, capture_cb, &cap);
    push_sync_bits(&st, -1, 0);
    il2p_deframer_push_bytes(&st, wire1, wire1_len);
    push_sync_bits(&st, -1, 0);
    il2p_deframer_push_bytes(&st, wire2, wire2_len);
    CHECK(cap.calls == 2u && cap.lens[0] == ax1_len &&
          cap.lens[1] == ax2_len &&
          memcmp(cap.frames[0], ax1, ax1_len) == 0 &&
          memcmp(cap.frames[1], ax2, ax2_len) == 0,
          "back-to-back frames");

    /* Resync after a failed header collection. */
    {
        uint8_t garbage[15];
        uint8_t header_tmp[IL2P_HEADER_BYTES];
        uint8_t htype = 0u;
        uint16_t count = 0u;
        int found = 0;
        unsigned cand;

        for (cand = 0u; cand < 256u && !found; cand++) {
            memset(garbage, 0, sizeof(garbage));
            garbage[0] = (uint8_t)cand;
            garbage[7] = 0x5Au;
            garbage[8] = 0xA5u;
            if (il2p_decode_header(garbage, 15u, header_tmp, &htype,
                                   &count) != IL2P_OK) {
                found = 1;
            }
        }
        CHECK(found, "found garbage header failing RS");
        memset(&cap, 0, sizeof(cap));
        il2p_deframer_init(&st, capture_cb, &cap);
        push_sync_bits(&st, -1, 0);
        push_wire_bits(&st, garbage, 15u, 0);
        CHECK(cap.calls == 0u && st.format_failures + st.rs_failures > 0u,
              "garbage header rejected");
        push_sync_bits(&st, -1, 0);
        push_wire_bits(&st, wire1, wire1_len, 0);
        CHECK(cap.calls == 1u && memcmp(cap.frames[0], ax1, ax1_len) == 0,
              "resync after failed header");
    }

    /* Resync after an uncorrectable payload block. */
    {
        uint8_t frame100[100];
        uint8_t wire100[200];
        uint16_t wlen100;
        il2p_err_t err;

        fill_random(frame100, sizeof(frame100));
        err = il2p_encode_frame(frame100, sizeof(frame100), wire100,
                                sizeof(wire100), &wlen100);
        CHECK(err == IL2P_OK, "payload fail frame encode");
        memcpy(bad, wire100, wlen100);
        for (i = 0u; i < 9u; i++) {
            bad[15u + i * 10u] ^= (uint8_t)(0x33u + i);
        }
        memset(&cap, 0, sizeof(cap));
        il2p_deframer_init(&st, capture_cb, &cap);
        push_sync_bits(&st, -1, 0);
        push_wire_bits(&st, bad, wlen100, 0);
        push_sync_bits(&st, -1, 0);
        push_wire_bits(&st, wire1, wire1_len, 0);
        CHECK(cap.calls == 1u && memcmp(cap.frames[0], ax1, ax1_len) == 0 &&
              st.rs_failures >= 1u && st.crc_failures == 0u,
              "resync after payload RS failure");
    }

    /* Resync after a CRC failure. */
    {
        uint8_t bad_crc[512];
        uint8_t nib;

        memcpy(bad_crc, wire2, wire2_len);
        nib = il2p_hamming74_decode(bad_crc[wire2_len - 4u]);
        bad_crc[wire2_len - 4u] =
            il2p_hamming74_encode((uint8_t)(nib ^ 1u));
        memset(&cap, 0, sizeof(cap));
        il2p_deframer_init(&st, capture_cb, &cap);
        push_sync_bits(&st, -1, 0);
        push_wire_bits(&st, bad_crc, wire2_len, 0);
        push_sync_bits(&st, -1, 0);
        push_wire_bits(&st, wire1, wire1_len, 0);
        CHECK(cap.calls == 1u && memcmp(cap.frames[0], ax1, ax1_len) == 0 &&
              st.crc_failures >= 1u,
              "resync after CRC failure");
    }

    /* Oversized Type 1 frame rejected at header, then next frame decodes. */
    {
        uint8_t big_ax[600];
        uint8_t big_wire[1200];
        uint8_t header[IL2P_HEADER_BYTES];
        uint8_t info[500];
        uint16_t big_len;
        uint16_t off = 0u;
        uint16_t big_wlen = 0u;
        il2p_err_t err;

        fill_random(info, sizeof(info));
        big_len = make_ui_frame(big_ax, info, sizeof(info));
        CHECK(big_len == 516u, "oversized Type1 frame length %u",
              (unsigned)big_len);
        CHECK(il2p_header_encode_type1(big_ax, big_len, 1u, header, &off) ==
              1u && off == 16u, "oversized Type1 header encodes");
        err = il2p_encode_with_header(big_ax, big_len, header, off, big_wire,
                                      sizeof(big_wire), &big_wlen);
        CHECK(err == IL2P_OK, "oversized Type1 wire encodes");
        err = il2p_decode_wire(big_wire, big_wlen, big_ax, sizeof(big_ax),
                               &big_len);
        CHECK(err == IL2P_ERR_TOO_LARGE,
              "decode_wire rejects frame over max (err %d)", (int)err);

        memset(&cap, 0, sizeof(cap));
        il2p_deframer_init(&st, capture_cb, &cap);
        push_sync_bits(&st, -1, 0);
        push_wire_bits(&st, big_wire, 15u, 0);
        CHECK(cap.calls == 0u && st.format_failures >= 1u,
              "deframer rejects oversized Type1 at header");
        push_sync_bits(&st, -1, 0);
        push_wire_bits(&st, wire1, wire1_len, 0);
        CHECK(cap.calls == 1u && memcmp(cap.frames[0], ax1, ax1_len) == 0,
              "deframer resync after oversized header");
    }

    /* Random noise yields no frames. */
    memset(&cap, 0, sizeof(cap));
    il2p_deframer_init(&st, capture_cb, &cap);
    for (i = 0u; i < 20000u; i++) {
        il2p_deframer_push_bit(&st, (uint8_t)(rng_next() & 1u));
    }
    CHECK(cap.calls == 0u, "random noise yields no frames");
}

/* ------------------------------------------------------------------ */

static uint16_t make_addressed(uint8_t *out, uint8_t command,
                               uint8_t control)
{
    make_address(out, "TEST", 0u, 0u, command ? 1u : 0u);
    make_address(out + 7u, "M0LTE", 1u, 1u, command ? 0u : 1u);
    out[14] = control;
    return 15u;
}

static uint8_t roundtrip_type1(const uint8_t *ax, uint16_t len)
{
    uint8_t header[IL2P_HEADER_BYTES];
    uint8_t header_dec[IL2P_HEADER_BYTES];
    uint8_t wire[TEST_WIRE_CAP];
    uint8_t out[TEST_AX_CAP];
    uint8_t htype = 0u;
    uint16_t off = 0u;
    uint16_t wlen = 0u;
    uint16_t olen = 0u;
    uint16_t count = 0u;

    if (!il2p_header_encode_type1(ax, len, 1u, header, &off)) {
        return 0u;
    }
    if (il2p_encode_with_header(ax, len, header, off, wire, sizeof(wire),
                                &wlen) != IL2P_OK) {
        return 0u;
    }
    if (il2p_decode_header(wire, wlen, header_dec, &htype, &count) !=
        IL2P_OK || htype != 1u || count != (uint16_t)(len - off)) {
        return 0u;
    }
    if (il2p_decode_wire(wire, wlen, out, sizeof(out), &olen) != IL2P_OK) {
        return 0u;
    }
    if (olen != len || memcmp(out, ax, len) != 0) {
        return 0u;
    }
    return 1u;
}

static void test_type1(void)
{
    uint8_t frame[TEST_AX_CAP];
    uint8_t header[IL2P_HEADER_BYTES];
    uint8_t wire[TEST_WIRE_CAP];
    uint8_t out[TEST_AX_CAP];
    uint16_t len;
    uint16_t off;
    uint16_t wlen;
    uint16_t olen;
    uint8_t i;
    static const uint8_t s_types[4] = {0x01u, 0x05u, 0x09u, 0x0Du};
    static const uint8_t pids[] = {
        0x01u, 0x06u, 0x07u, 0x08u, 0xCCu, 0xCDu, 0xCEu, 0xCFu,
        0xF0u, 0x20u
    };
    static const uint8_t u_opcodes[] = {
        0x2Fu, 0x43u, 0x0Fu, 0x63u, 0x87u, 0xAFu, 0xE3u
    };

    /* S frames: RR/RNR/REJ/SREJ x N(R) x P/F x command/response. */
    for (i = 0u; i < 4u; i++) {
        uint8_t nr;
        for (nr = 0u; nr < 8u; nr++) {
            uint8_t pf;
            for (pf = 0u; pf < 2u; pf++) {
                uint8_t cmd;
                for (cmd = 0u; cmd < 2u; cmd++) {
                    len = make_addressed(frame, cmd,
                                         (uint8_t)(s_types[i] |
                                                   (nr << 5) | (pf << 4)));
                    CHECK(roundtrip_type1(frame, len) == 1u,
                          "type1 S t=%u nr=%u pf=%u cmd=%u",
                          (unsigned)s_types[i], (unsigned)nr,
                          (unsigned)pf, (unsigned)cmd);
                }
            }
        }
    }

    /* I frames: N(R) x N(S) x P/F with information. */
    {
        uint8_t nr;
        for (nr = 0u; nr < 8u; nr++) {
            uint8_t ns;
            for (ns = 0u; ns < 8u; ns++) {
                uint8_t pf;
                for (pf = 0u; pf < 2u; pf++) {
                    len = make_addressed(frame, 1u,
                                         (uint8_t)((nr << 5) | (pf << 4) |
                                                   (ns << 1)));
                    frame[15] = 0xF0u;
                    memcpy(frame + 16u, "CONNECTED DATA", 14u);
                    len = 30u;
                    CHECK(roundtrip_type1(frame, len) == 1u,
                          "type1 I nr=%u ns=%u pf=%u",
                          (unsigned)nr, (unsigned)ns, (unsigned)pf);
                }
            }
        }
    }

    /* U frames, including those with information but no PID. */
    for (i = 0u; i < (uint8_t)(sizeof(u_opcodes) / sizeof(u_opcodes[0])); i++) {
        uint8_t pf;
        for (pf = 0u; pf < 2u; pf++) {
            uint8_t opcode = u_opcodes[i];
            uint8_t cmd_first;
            uint8_t cmd_last;

            if (opcode == 0x2Fu || opcode == 0x43u) {
                cmd_first = 1u;
                cmd_last = 1u;
            } else if (opcode == 0x0Fu || opcode == 0x63u ||
                       opcode == 0x87u) {
                cmd_first = 0u;
                cmd_last = 0u;
            } else {
                cmd_first = 0u;
                cmd_last = 1u;
            }
            {
                uint8_t cmd;
                for (cmd = cmd_first; cmd <= cmd_last; cmd++) {
                    len = make_addressed(frame, cmd,
                                         (uint8_t)(opcode | (pf << 4)));
                    if (opcode == 0x87u) {
                        frame[15] = 0x01u;
                        frame[16] = 0x2Eu;
                        frame[17] = 0x05u;
                        len = 18u;
                    } else if (opcode == 0xAFu) {
                        memcpy(frame + 15u, "XID DATA", 8u);
                        len = 23u;
                    } else if (opcode == 0xE3u) {
                        memcpy(frame + 15u, "TEST DATA", 9u);
                        len = 24u;
                    }
                    CHECK(roundtrip_type1(frame, len) == 1u,
                          "type1 U opcode 0x%02X pf=%u cmd=%u",
                          (unsigned)opcode, (unsigned)pf, (unsigned)cmd);
                }
            }
        }
    }

    /* UI frames. */
    for (i = 0u; i < 4u; i++) {
        uint8_t pf = (uint8_t)(i & 1u);
        uint8_t cmd = (uint8_t)((i >> 1) & 1u);

        len = make_addressed(frame, cmd, (uint8_t)(0x03u | (pf << 4)));
        frame[15] = 0xF0u;
        memcpy(frame + 16u, "UI PAYLOAD", 10u);
        len = 26u;
        CHECK(roundtrip_type1(frame, len) == 1u,
              "type1 UI pf=%u cmd=%u", (unsigned)pf, (unsigned)cmd);
    }

    /* All mappable PIDs in an I frame. */
    for (i = 0u; i < (uint8_t)(sizeof(pids) / sizeof(pids[0])); i++) {
        len = make_addressed(frame, 1u, 0x00u);
        frame[15] = pids[i];
        frame[16] = (uint8_t)'h';
        frame[17] = (uint8_t)'i';
        len = 18u;
        CHECK(roundtrip_type1(frame, len) == 1u,
              "type1 I pid 0x%02X", (unsigned)pids[i]);
    }

    /* Proper command/response UI frames stay Type 1 under CRC. */
    {
        static const uint8_t dest_c[2] = {1u, 0u};
        static const uint8_t src_c[2] = {0u, 1u};
        uint8_t k;

        for (k = 0u; k < 2u; k++) {
            make_address(frame, "QST", 0u, 0u, dest_c[k]);
            make_address(frame + 7u, "M0LTE", 1u, 1u, src_c[k]);
            frame[14] = 0x03u;
            frame[15] = 0xF0u;
            frame[16] = (uint8_t)'h';
            frame[17] = (uint8_t)'i';
            len = 18u;
            CHECK(roundtrip_type1(frame, len) == 1u,
                  "type1 proper C bits %u/%u",
                  (unsigned)dest_c[k], (unsigned)src_c[k]);
        }
    }

    /* Degenerate equal C bits: Type 1 is lossy, CRC catches it; Type 0 works. */
    {
        static const uint8_t eq[2] = {0u, 1u};
        uint8_t k;

        for (k = 0u; k < 2u; k++) {
            make_address(frame, "QST", 0u, 0u, eq[k]);
            make_address(frame + 7u, "M0LTE", 1u, 1u, eq[k]);
            frame[14] = 0x03u;
            frame[15] = 0xF0u;
            frame[16] = (uint8_t)'h';
            frame[17] = (uint8_t)'i';
            len = 18u;
            CHECK(il2p_header_encode_type1(frame, len, 1u, header, &off) ==
                  1u, "equal C bits Type1 encodes lossily");
            CHECK(il2p_encode_with_header(frame, len, header, off, wire,
                                          sizeof(wire), &wlen) == IL2P_OK,
                  "equal C bits Type1 wire");
            CHECK(il2p_decode_wire(wire, wlen, out, sizeof(out), &olen) ==
                  IL2P_ERR_CRC, "equal C bits Type1 rejected by CRC");
            CHECK(il2p_encode_frame(frame, len, wire, sizeof(wire), &wlen) ==
                  IL2P_OK, "equal C bits Type0 encode");
            CHECK(il2p_decode_wire(wire, wlen, out, sizeof(out), &olen) ==
                  IL2P_OK && olen == len && memcmp(out, frame, len) == 0,
                  "equal C bits Type0 roundtrip");
        }
    }

    /* Layer-3 PID 0x10 canonicalises to 0x20; Type 1 CRC fails, Type 0 works. */
    {
        len = make_addressed(frame, 1u, 0x00u);
        frame[15] = 0x10u;
        frame[16] = (uint8_t)'h';
        frame[17] = (uint8_t)'i';
        len = 18u;
        CHECK(il2p_header_encode_type1(frame, len, 1u, header, &off) == 1u,
              "layer3 pid 0x10 Type1 header");
        CHECK(il2p_encode_with_header(frame, len, header, off, wire,
                                      sizeof(wire), &wlen) == IL2P_OK,
              "layer3 pid 0x10 Type1 wire");
        CHECK(il2p_decode_wire(wire, wlen, out, sizeof(out), &olen) ==
              IL2P_ERR_CRC, "layer3 pid 0x10 Type1 CRC rejected");
        CHECK(il2p_encode_frame(frame, len, wire, sizeof(wire), &wlen) ==
              IL2P_OK, "layer3 pid 0x10 Type0 encode");
        CHECK(il2p_decode_wire(wire, wlen, out, sizeof(out), &olen) ==
              IL2P_OK && olen == len && memcmp(out, frame, len) == 0,
              "layer3 pid 0x10 Type0 roundtrip");
    }

    /* Unrepresentable frames fall back (header encode returns 0). */
    {
        /* Digipeater addressing. */
        make_address(frame, "TEST", 0u, 0u, 1u);
        make_address(frame + 7u, "M0LTE", 1u, 0u, 0u);
        make_address(frame + 14u, "WIDE1", 1u, 1u, 0u);
        frame[21] = 0x03u;
        frame[22] = 0xF0u;
        frame[23] = (uint8_t)'h';
        frame[24] = (uint8_t)'i';
        CHECK(il2p_header_encode_type1(frame, 25u, 1u, header, &off) == 0u,
              "digipeater Type1 rejected");

        /* Non-SIXBIT callsign character. */
        len = make_addressed(frame, 1u, 0x03u);
        frame[15] = 0xF0u;
        frame[0] = (uint8_t)('a' << 1);
        len = 16u;
        CHECK(il2p_header_encode_type1(frame, len, 1u, header, &off) == 0u,
              "lowercase callsign Type1 rejected");

        /* Address byte with LSB set. */
        len = make_addressed(frame, 1u, 0x03u);
        frame[15] = 0xF0u;
        frame[2] |= 0x01u;
        len = 16u;
        CHECK(il2p_header_encode_type1(frame, len, 1u, header, &off) == 0u,
              "odd address byte Type1 rejected");

        /* SABME and unknown U opcodes. */
        len = make_addressed(frame, 1u, 0x6Fu);
        CHECK(il2p_header_encode_type1(frame, len, 1u, header, &off) == 0u,
              "SABME Type1 rejected");
        len = make_addressed(frame, 1u, 0x4Fu);
        CHECK(il2p_header_encode_type1(frame, len, 1u, header, &off) == 0u,
              "unknown U opcode Type1 rejected");

        /* Unmappable PID. */
        len = make_addressed(frame, 1u, 0x03u);
        frame[15] = 0xCAu;
        frame[16] = (uint8_t)'x';
        len = 17u;
        CHECK(il2p_header_encode_type1(frame, len, 1u, header, &off) == 0u,
              "unmappable PID Type1 rejected");
    }

    /* Invalid Type 1 header field combinations rejected by decoder. */
    {
        uint8_t hdr[IL2P_HEADER_BYTES];
        uint8_t axh[16];
        uint16_t hlen = 0u;

        memset(hdr, 0, sizeof(hdr));
        hdr[0] |= 0x40u; /* UI bit set, PID nibble 0 */
        CHECK(il2p_header_decode_type1(hdr, axh, &hlen) == 0u,
              "UI bit with PID 0 rejected");

        memset(hdr, 0, sizeof(hdr));
        hdr[4] |= 0x40u; /* PID nibble 1 */
        hdr[6] |= 0x40u; /* control bit 5 */
        hdr[8] |= 0x40u; /* control bit 3, opcode 5 (UI) without UI bit */
        CHECK(il2p_header_decode_type1(hdr, axh, &hlen) == 0u,
              "UI opcode without UI bit rejected");
    }
}

/* ------------------------------------------------------------------ */

static void test_limits(void)
{
    uint8_t ax[TEST_AX_CAP];
    uint8_t wire[TEST_WIRE_CAP];
    uint8_t out[TEST_AX_CAP];
    uint16_t wlen = 0u;
    uint16_t olen = 0u;
    uint16_t len;
    il2p_err_t err;

    CHECK(IL2P_MAX_FRAME_BYTES == 512u, "default max frame bytes");
    CHECK(IL2P_MAX_WIRE_BYTES ==
          IL2P_WIRE_BYTES_FOR_PAYLOAD(IL2P_MAX_FRAME_BYTES),
          "max wire bytes derived from max frame");

    /* Empty and oversized frame errors. */
    fill_random(ax, sizeof(ax));
    err = il2p_encode_frame(ax, 0u, wire, sizeof(wire), &wlen);
    CHECK(err == IL2P_ERR_EMPTY && wlen == 0u, "empty frame rejected");
    err = il2p_encode_frame(ax, 513u, wire, sizeof(wire), &wlen);
    CHECK(err == IL2P_ERR_TOO_LARGE && wlen == 0u,
          "513 byte frame rejected");
    err = il2p_encode_frame(ax, 1024u, wire, sizeof(wire), &wlen);
    CHECK(err == IL2P_ERR_TOO_LARGE, "1024 byte frame rejected");

    /* Capacity too small. */
    len = make_ui_frame(ax, 0, 0u);
    CHECK(len == 16u, "minimal UI length");
    {
        uint16_t need = il2p_wire_length(len);
        err = il2p_encode_frame(ax, len, wire, (uint16_t)(need - 1u), &wlen);
        CHECK(err == IL2P_ERR_CAPACITY && wlen == 0u,
              "short output buffer rejected need %u", (unsigned)need);
        err = il2p_encode_frame(ax, len, wire, need, &wlen);
        CHECK(err == IL2P_OK && wlen == need,
              "exact output buffer accepted");
    }

    /* Maximum-sized frame roundtrip and output capacity. */
    fill_random(ax, 512u);
    err = il2p_encode_frame(ax, 512u, wire, sizeof(wire), &wlen);
    CHECK(err == IL2P_OK && wlen == 579u, "max frame encode");
    err = il2p_decode_wire(wire, wlen, out, 511u, &olen);
    CHECK(err == IL2P_ERR_CAPACITY && olen == 0u,
          "decode output buffer too small rejected");
    err = il2p_decode_wire(wire, wlen, out, 512u, &olen);
    CHECK(err == IL2P_OK && olen == 512u &&
          memcmp(out, ax, 512u) == 0, "max frame decode");

    /* Extra wire byte rejected. */
    memcpy(ax, wire, 579u);
    wire[579] = 0xAAu;
    err = il2p_decode_wire(wire, 580u, out, 512u, &olen);
    CHECK(err == IL2P_ERR_LENGTH, "max frame extra byte rejected");

    /* Header write bounds: pass output exactly header+parity only? */
    CHECK(il2p_header_encode_type0(0u, 1u, out) == 0u,
          "type0 payload count 0 rejected");
    CHECK(il2p_header_encode_type0(1024u, 1u, out) == 0u,
          "type0 payload count 1024 rejected");
    CHECK(il2p_encode_with_header(ax, 16u, out, 0u, wire, sizeof(wire),
                                  &wlen) == IL2P_ERR_LENGTH,
          "encode_with_header mismatched count rejected");
}

int main(void)
{
    test_crc_hamming_and_scrambler();
    test_layout_and_rs();
    test_spec_vectors();
    test_roundtrips();
    test_error_correction();
    test_deframer();
    test_type1();
    test_limits();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
