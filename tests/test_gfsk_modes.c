/* Host tests for GFSK modes 0, 2 and 4. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "modem/ax25.h"
#include "modem/gfsk_rx.h"
#include "modem/gfsk_tx.h"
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

typedef struct {
    int count;
    uint16_t lens[4];
    uint8_t frames[4][600];
} capture_t;

static void cap_cb(void *user, const uint8_t *frame, uint16_t len)
{
    capture_t *c = (capture_t *)user;

    if (c->count < 4 && len <= sizeof(c->frames[0])) {
        memcpy(c->frames[c->count], frame, len);
        c->lens[c->count] = len;
    }
    c->count++;
}

static uint32_t pack_mode(uint8_t mode, const uint8_t *frame, uint16_t flen,
                          uint32_t txdelay, uint8_t *bits)
{
    if (mode == GFSK_TX_MODE0) {
        uint8_t f[600];
        uint16_t flen_fcs;

        memcpy(f, frame, flen);
        flen_fcs = ax25_append_fcs(f, flen, sizeof(f));
        return gfsk_tx_pack_hdlc_bits(bits, 768ul * 8ul, mode, txdelay,
                                      f, flen_fcs);
    }
    {
        uint8_t wire[IL2P_MAX_WIRE_BYTES];
        uint16_t wire_len = 0u;

        if (il2p_encode_frame(frame, flen, wire, sizeof(wire),
                              &wire_len) != IL2P_OK) {
            return 0ul;
        }
        return gfsk_tx_pack_il2p_bits(bits, 768ul * 8ul, mode, txdelay,
                                      wire, wire_len);
    }
}

static int loopback(uint8_t mode, const uint8_t *frame, uint16_t flen,
                    uint32_t txdelay, int scale_permille, int dc_offset,
                    capture_t *cap, int16_t *peak_out)
{
    uint8_t bits[768];
    uint32_t nbits = pack_mode(mode, frame, flen, txdelay, bits);
    gfsk_tx_t tx;
    gfsk_rx_t rx;
    int16_t s;
    int16_t peak = 0;
    uint32_t i;
    int16_t silence[1024];

    memset(cap, 0, sizeof(*cap));
    if (nbits == 0ul || gfsk_tx_init(&tx, mode, bits, nbits) != GFSK_TX_OK) {
        return 0;
    }
    if (gfsk_rx_init(&rx, mode, cap_cb, cap) != GFSK_RX_OK) {
        return 0;
    }
    memset(silence, 0, sizeof(silence));
    for (i = 0ul; i < 4ul; i++) {
        gfsk_rx_push_block(&rx, silence, 1024u);
    }
    while (gfsk_tx_next(&tx, &s) == 1) {
        int32_t scaled = ((int32_t)s * scale_permille) / 1000;
        int32_t v = scaled + dc_offset;
        int16_t out;

        if (v > 32767) {
            v = 32767;
        } else if (v < -32768) {
            v = -32768;
        }
        if (s > peak) {
            peak = s;
        }
        if (-s > peak) {
            peak = -s;
        }
        out = (int16_t)v;
        (void)gfsk_rx_push_sample(&rx, out);
    }
    for (i = 0ul; i < 8ul; i++) {
        gfsk_rx_push_block(&rx, silence, 1024u);
    }
    if (peak_out != 0) {
        *peak_out = peak;
    }
    return cap->count;
}

static int read_raw(const char *path, int16_t **out, uint32_t *count)
{
    FILE *f = fopen(path, "rb");
    long sz;

    if (f == 0) {
        return 0;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || (sz & 1) != 0) {
        fclose(f);
        return 0;
    }
    *count = (uint32_t)(sz / 2);
    *out = (int16_t *)malloc((size_t)sz);
    if (*out == 0) {
        fclose(f);
        return 0;
    }
    if (fread(*out, 1, (size_t)sz, f) != (size_t)sz) {
        free(*out);
        fclose(f);
        return 0;
    }
    fclose(f);
    return 1;
}

static void test_packing(void)
{
    uint8_t frame[600];
    uint8_t bits[768];
    uint8_t wire[IL2P_MAX_WIRE_BYTES];
    uint16_t flen;
    uint16_t wlen = 0u;
    uint32_t nbits;
    uint32_t i;
    uint8_t f[600];
    uint16_t flen_fcs;

    flen = ax25_build_hello(frame, sizeof(frame));
    flen = (uint16_t)(flen - 2u);
    memcpy(f, frame, flen);
    flen_fcs = ax25_append_fcs(f, flen, sizeof(f));

    CHECK(gfsk_tx_preamble_bits(GFSK_TX_MODE0, 50u) == 60u * 8u,
          "mode0 50 ms preamble bits");
    CHECK(gfsk_tx_preamble_bits(GFSK_TX_MODE2, 50u) == 480u,
          "mode2 50 ms preamble bits");
    CHECK(gfsk_tx_preamble_bits(GFSK_TX_MODE4, 50u) == 240u,
          "mode4 50 ms preamble bits");
    CHECK(gfsk_tx_preamble_bits(GFSK_TX_MODE2, 0u) == 16u,
          "mode2 minimum preamble bits");
    CHECK(gfsk_tx_preamble_bits(GFSK_TX_MODE0, 0u) == 16u,
          "mode0 minimum two flags");

    if (il2p_encode_frame(frame, flen, wire, sizeof(wire), &wlen) != IL2P_OK) {
        CHECK(0, "il2p encode");
        return;
    }
    nbits = gfsk_tx_pack_il2p_bits(bits, sizeof(bits) * 8ul,
                                   GFSK_TX_MODE2, 50u, wire, wlen);
    CHECK(nbits == 480u + 24u + (uint32_t)wlen * 8u, "mode2 nbits %lu",
          (unsigned long)nbits);
    for (i = 0ul; i < 480ul; i++) {
        uint8_t b = (uint8_t)((bits[i >> 3] >> (7u - (i & 7u))) & 1u);

        CHECK(b == (uint8_t)(i & 1ul), "mode2 preamble bit %lu",
              (unsigned long)i);
    }
    CHECK(gfsk_tx_pack_il2p_bits(bits, 100u, GFSK_TX_MODE2, 50u,
                                 wire, wlen) == 0ul,
          "mode2 capacity refusal");
    CHECK(gfsk_tx_pack_il2p_bits(bits, sizeof(bits) * 8ul,
                                 GFSK_TX_MODE0, 50u, wire, wlen) == 0ul,
          "mode0 rejects IL2P pack");

    nbits = gfsk_tx_pack_hdlc_bits(bits, sizeof(bits) * 8ul,
                                   GFSK_TX_MODE0, 50u, f, flen_fcs);
    CHECK(nbits > 480ul, "mode0 hdlc nbits %lu", (unsigned long)nbits);
    /* First flag bit 0 passes NRZI (level 1), scrambler state 0 -> 1. */
    CHECK((bits[0] & 0x80u) != 0u, "mode0 first scrambled NRZI bit");
    CHECK(gfsk_tx_pack_hdlc_bits(bits, 100u, GFSK_TX_MODE0, 50u,
                                 f, flen_fcs) == 0ul,
          "mode0 hdlc capacity refusal");

    CHECK(gfsk_tx_total_samples(GFSK_TX_MODE2, 100u) == 600u + 57u,
          "mode2 total samples");
    CHECK(gfsk_tx_total_samples(GFSK_TX_MODE4, 100u) == 1200u + 57u,
          "mode4 total samples");
}

static void test_loopback(void)
{
    {
        uint8_t wrapped[AX25_MAX_PAYLOAD + 2u];
        capture_t full;
        uint16_t j;
        for (j = 0u; j < sizeof(wrapped); j++) wrapped[j] = (uint8_t)j;
        wrapped[0] = 0xffu;
        CHECK(loopback(GFSK_TX_MODE0, wrapped, sizeof(wrapped), 50u, 1000, 0,
                       &full, 0) == 1 && full.lens[0] == sizeof(wrapped) &&
              !memcmp(full.frames[0], wrapped, sizeof(wrapped)),
              "maximum wrapped datagram with FCS");
    }

    uint8_t frame[600];
    uint8_t expected[600];
    uint16_t flen;
    uint16_t nofcs;
    uint8_t modes[3] = {0u, 2u, 4u};
    int m;
    capture_t cap;
    int16_t peak = 0;

    flen = ax25_build_hello(frame, sizeof(frame));
    nofcs = (uint16_t)(flen - 2u);
    memcpy(expected, frame, nofcs);

    for (m = 0; m < 3; m++) {
        uint8_t mode = modes[m];
        int ok = loopback(mode, frame, nofcs, 50u, 1000, 0, &cap, &peak);

        CHECK(ok == 1, "mode %u clean loopback count %d", mode, ok);
        CHECK(cap.count == 1 && cap.lens[0] == nofcs &&
              memcmp(cap.frames[0], expected, nofcs) == 0,
              "mode %u frame bytes", mode);
        CHECK(peak > 22000 && peak <= 26214,
              "mode %u peak within 0.8 FS bound: %d", mode, peak);

        ok = loopback(mode, frame, nofcs, 50u, 50, 0, &cap, &peak);
        CHECK(ok == 1, "mode %u 5%% amplitude count %d", mode, ok);
        ok = loopback(mode, frame, nofcs, 50u, 300, 0, &cap, &peak);
        CHECK(ok == 1, "mode %u 30%% amplitude count %d", mode, ok);
        ok = loopback(mode, frame, nofcs, 50u, 1000, 500, &cap, &peak);
        CHECK(ok == 1, "mode %u DC +500 count %d", mode, ok);
        ok = loopback(mode, frame, nofcs, 50u, 1000, -500, &cap, &peak);
        CHECK(ok == 1, "mode %u DC -500 count %d", mode, ok);
        if (mode != GFSK_TX_MODE0) {
            ok = loopback(mode, frame, nofcs, 0u, 1000, 0, &cap, &peak);
            CHECK(ok == 1, "mode %u TXDELAY 0 count %d", mode, ok);
        }
    }

    /* 10 ms flags for mode 0, as pdn's NinoTNC parity floor. */
    CHECK(loopback(GFSK_TX_MODE0, frame, nofcs, 10u, 1000, 0, &cap, 0) == 1,
          "mode0 10 ms preamble");

    {
        uint8_t info[300];
        uint8_t f[AX25_MAX_FRAME];
        uint16_t total;
        uint16_t i;

        for (i = 0u; i < sizeof(info); i++) {
            info[i] = (uint8_t)('A' + (i % 26u));
        }
        total = ax25_build_ui(f, sizeof(f), "TEST", 0u, "Q0AAA", 0u,
                              info, sizeof(info));
        nofcs = (uint16_t)(total - 2u);
        memcpy(expected, f, nofcs);
        CHECK(loopback(GFSK_TX_MODE0, f, nofcs, 50u, 1000, 0, &cap, 0) == 1,
              "mode0 long frame");
        CHECK(cap.count == 1 && cap.lens[0] == nofcs &&
              memcmp(cap.frames[0], expected, nofcs) == 0,
              "mode0 long frame bytes");
        CHECK(loopback(GFSK_TX_MODE2, f, nofcs, 50u, 1000, 0, &cap, 0) == 1,
              "mode2 long frame");
        CHECK(cap.count == 1 && cap.lens[0] == nofcs &&
              memcmp(cap.frames[0], expected, nofcs) == 0,
              "mode2 long frame bytes");
        CHECK(loopback(GFSK_TX_MODE4, f, nofcs, 50u, 1000, 0, &cap, 0) == 1,
              "mode4 long frame");
        CHECK(cap.count == 1 && cap.lens[0] == nofcs &&
              memcmp(cap.frames[0], expected, nofcs) == 0,
              "mode4 long frame bytes");
    }

    for (m = 0; m < 3; m++) {
        uint8_t mode = modes[m];
        uint8_t bits[768];
        uint32_t nbits = pack_mode(mode, frame, nofcs, 50u, bits);
        gfsk_tx_t tx;
        gfsk_rx_t rx;
        int16_t s;
        uint32_t i;
        int16_t silence[1024];

        memset(&cap, 0, sizeof(cap));
        memset(silence, 0, sizeof(silence));
        (void)gfsk_rx_init(&rx, mode, cap_cb, &cap);
        for (i = 0ul; i < 4ul; i++) {
            gfsk_rx_push_block(&rx, silence, 1024u);
        }
        for (i = 0ul; i < 2ul; i++) {
            uint32_t k;

            CHECK(gfsk_tx_init(&tx, mode, bits, nbits) == GFSK_TX_OK,
                  "two-burst tx init mode %u", mode);
            while (gfsk_tx_next(&tx, &s) == 1) {
                (void)gfsk_rx_push_sample(&rx, s);
            }
            for (k = 0ul; k < 12ul; k++) {
                gfsk_rx_push_block(&rx, silence, 1024u);
            }
        }
        CHECK(cap.count == 2, "mode %u two bursts count %d", mode, cap.count);
    }
}

static void test_pdn_fixtures(void)
{
    static const struct {
        uint8_t mode;
        const char *path;
        uint16_t expected_len;
    } fixtures[3] = {
        {0u, "tests/fixtures/gfsk_mode0_pdn_57k6.raw", 26u},
        {2u, "tests/fixtures/gfsk_mode2_pdn_57k6.raw", 26u},
        {4u, "tests/fixtures/gfsk_mode4_pdn_57k6.raw", 26u}
    };
    int k;

    for (k = 0; k < 3; k++) {
        int16_t *pcm = 0;
        uint32_t count = 0ul;
        gfsk_rx_t rx;
        capture_t cap;
        gfsk_rx_stats_t st;

        memset(&cap, 0, sizeof(cap));
        CHECK(read_raw(fixtures[k].path, &pcm, &count),
              "read fixture %s", fixtures[k].path);
        if (pcm == 0) {
            continue;
        }
        CHECK(gfsk_rx_init(&rx, fixtures[k].mode, cap_cb, &cap) ==
              GFSK_RX_OK, "fixture rx init %u", fixtures[k].mode);
        gfsk_rx_push_block(&rx, pcm, count);
        gfsk_rx_get_stats(&rx, &st);
        CHECK(cap.count == 1, "fixture mode %u frames %d",
              fixtures[k].mode, cap.count);
        CHECK(cap.lens[0] == fixtures[k].expected_len,
              "fixture mode %u len %u", fixtures[k].mode, cap.lens[0]);
        CHECK(st.samples == count, "fixture mode %u samples",
              fixtures[k].mode);
        free(pcm);
    }
}

int main(void)
{
    printf("GFSK rx state %lu bytes, tx state %lu bytes\n",
           (unsigned long)sizeof(gfsk_rx_t), (unsigned long)sizeof(gfsk_tx_t));
    test_packing();
    test_loopback();
    test_pdn_fixtures();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
