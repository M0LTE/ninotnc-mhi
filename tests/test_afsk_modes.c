/* Host tests for AFSK modes 7, 12 and 14. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "modem/afsk_rx.h"
#include "modem/afsk_tx.h"
#include "modem/ax25.h"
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

typedef struct {
    uint8_t data[768];
    uint8_t wire[IL2P_MAX_WIRE_BYTES];
} pack_ctx_t;

static uint32_t pack_mode(uint8_t mode, const uint8_t *frame, uint16_t flen,
                          uint32_t txdelay, uint8_t *bits, uint16_t *wire_len_out)
{
    pack_ctx_t *p = malloc(sizeof(*p));
    uint32_t nbits;
    uint16_t flen_fcs;

    if (mode == AFSK_TX_MODE12) {
        memcpy(p->data, frame, flen);
        flen_fcs = ax25_append_fcs(p->data, flen, sizeof(p->data));
        nbits = afsk_tx_pack_hdlc_bits(bits, 768ul * 8ul, mode, txdelay,
                                       p->data, flen_fcs);
        if (wire_len_out != 0) {
            *wire_len_out = flen_fcs;
        }
    } else {
        if (il2p_encode_frame(frame, flen, p->wire, sizeof(p->wire),
                              wire_len_out) != IL2P_OK) {
            free(p);
            return 0;
        }
        nbits = afsk_tx_pack_il2p_bits(bits, 768ul * 8ul, mode, txdelay,
                                       p->wire, *wire_len_out);
    }
    free(p);
    return nbits;
}

static int loopback(uint8_t mode, const uint8_t *frame, uint16_t flen,
                    uint32_t txdelay, int scale_permille, int dc_offset,
                    capture_t *cap, int16_t *peak_out)
{
    uint8_t bits[768];
    uint16_t wlen = 0u;
    uint32_t nbits = pack_mode(mode, frame, flen, txdelay, bits, &wlen);
    afsk_tx_t tx;
    afsk_rx_t rx;
    int16_t s;
    int16_t peak = 0;
    uint32_t i;
    int16_t silence[1024];

    memset(cap, 0, sizeof(*cap));
    if (nbits == 0ul || afsk_tx_init(&tx, mode, bits, nbits) != AFSK_TX_OK) {
        return 0;
    }
    if (afsk_rx_init(&rx, mode, cap_cb, cap) != AFSK_RX_OK) {
        return 0;
    }
    memset(silence, 0, sizeof(silence));
    for (i = 0ul; i < 4ul; i++) {
        afsk_rx_push_block(&rx, silence, 1024u);
    }
    while (afsk_tx_next(&tx, &s) == 1) {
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
        (void)afsk_rx_push_sample(&rx, out);
    }
    for (i = 0ul; i < 8ul; i++) {
        afsk_rx_push_block(&rx, silence, 1024u);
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
    uint8_t sync[24];

    flen = ax25_build_hello(frame, sizeof(frame));
    CHECK(flen == 29u, "hello frame len %u", flen);
    flen = (uint16_t)(flen - 2u);

    CHECK(afsk_tx_preamble_bits(AFSK_TX_MODE7, 50u) == 60u,
          "mode7 50 ms preamble bits");
    CHECK(afsk_tx_preamble_bits(AFSK_TX_MODE14, 50u) == 16u,
          "mode14 50 ms preamble bits");
    CHECK(afsk_tx_preamble_bits(AFSK_TX_MODE12, 50u) == 24u,
          "mode12 50 ms preamble bits");
    CHECK(afsk_tx_preamble_bits(AFSK_TX_MODE7, 0u) == 16u,
          "mode7 minimum preamble bits");
    CHECK(afsk_tx_preamble_bits(AFSK_TX_MODE12, 0u) == 24u,
          "mode12 minimum preamble flags + training");

    if (il2p_encode_frame(frame, flen, wire, sizeof(wire), &wlen) != IL2P_OK) {
        CHECK(0, "il2p encode");
        return;
    }
    nbits = afsk_tx_pack_il2p_bits(bits, sizeof(bits) * 8ul,
                                   AFSK_TX_MODE7, 50u, wire, wlen);
    CHECK(nbits == 60u + 24u + (uint32_t)wlen * 8u, "mode7 nbits %lu",
          (unsigned long)nbits);
    for (i = 0ul; i < 60ul; i++) {
        uint8_t b = (uint8_t)((bits[i >> 3] >> (7u - (i & 7u))) & 1u);

        CHECK(b == (uint8_t)(i & 1ul), "mode7 preamble bit %lu", (unsigned long)i);
    }
    for (i = 0ul; i < 24ul; i++) {
        sync[i] = (uint8_t)((bits[(60u + i) >> 3] >>
                             (7u - ((60u + i) & 7u))) & 1u);
    }
    for (i = 0ul; i < 24ul; i++) {
        CHECK(sync[i] == (uint8_t)((AFSK_TX_IL2P_SYNC >> (23u - i)) & 1ul),
              "mode7 sync bit %lu", (unsigned long)i);
    }
    CHECK(afsk_tx_pack_il2p_bits(bits, 100u, AFSK_TX_MODE7, 50u,
                                 wire, wlen) == 0ul,
          "mode7 capacity refusal");
    CHECK(afsk_tx_pack_il2p_bits(bits, sizeof(bits) * 8ul,
                                 AFSK_TX_MODE12, 50u, wire, wlen) == 0ul,
          "mode12 rejects IL2P pack");

    {
        uint8_t fcs_frame[64];
        uint16_t flen_fcs;

        memcpy(fcs_frame, frame, flen);
        flen_fcs = ax25_append_fcs(fcs_frame, flen, sizeof(fcs_frame));
        nbits = afsk_tx_pack_hdlc_bits(bits, sizeof(bits) * 8ul,
                                       AFSK_TX_MODE12, 50u,
                                       fcs_frame, flen_fcs);
        CHECK(nbits > 0ul && nbits < 400ul, "mode12 hdlc nbits %lu",
              (unsigned long)nbits);
        /* First 24 leading bits are the NRZI-encoded training zeros plus
         * opening flag: NRZI starts at level 0, a 0 toggles; flags share
         * the flag pattern. */
        CHECK((bits[0] & 0x80u) != 0u, "mode12 first NRZI level after 0");
        CHECK(afsk_tx_pack_hdlc_bits(bits, 100u, AFSK_TX_MODE12, 50u,
                                     fcs_frame, flen_fcs) == 0ul,
              "mode12 hdlc capacity refusal");
    }
}

static void test_loopback(void)
{
    {
        uint8_t wrapped[AX25_MAX_PAYLOAD + 2u];
        capture_t full;
        uint16_t j;
        for (j = 0u; j < sizeof(wrapped); j++) wrapped[j] = (uint8_t)j;
        wrapped[0] = 0xffu;
        CHECK(loopback(AFSK_TX_MODE12, wrapped, sizeof(wrapped), 50u, 1000, 0,
                       &full, 0) == 1 && full.lens[0] == sizeof(wrapped) &&
              !memcmp(full.frames[0], wrapped, sizeof(wrapped)),
              "maximum wrapped datagram with FCS");
    }

    uint8_t frame[600];
    uint8_t expected[600];
    uint16_t flen;
    uint16_t nofcs;
    uint8_t modes[3] = {7u, 12u, 14u};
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
        if (mode == 7u) {
            CHECK(peak == 32767, "mode7 full-scale sine peak %d", peak);
        } else {
            CHECK(peak > 24000 && peak <= 27000,
                  "mode %u shaped peak %d", mode, peak);
        }

        /* Gain invariance and DC rejection. */
        ok = loopback(mode, frame, nofcs, 50u, 50, 0, &cap, &peak);
        CHECK(ok == 1, "mode %u 5%% amplitude count %d", mode, ok);
        ok = loopback(mode, frame, nofcs, 50u, 300, 0, &cap, &peak);
        CHECK(ok == 1, "mode %u 30%% amplitude count %d", mode, ok);
        ok = loopback(mode, frame, nofcs, 50u, 1000, 300, &cap, &peak);
        CHECK(ok == 1, "mode %u DC +300 count %d", mode, ok);
        ok = loopback(mode, frame, nofcs, 50u, 1000, -300, &cap, &peak);
        CHECK(ok == 1, "mode %u DC -300 count %d", mode, ok);

        /* Short and zero TXDELAY paths. */
        ok = loopback(mode, frame, nofcs, 0u, 1000, 0, &cap, &peak);
        CHECK(ok == 1, "mode %u TXDELAY 0 count %d", mode, ok);
    }

    /* Long AX.25 frame through mode 12 and multi-block IL2P through mode 14. */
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
        CHECK(total > 300u, "long frame built");
        nofcs = (uint16_t)(total - 2u);
        memcpy(expected, f, nofcs);
        CHECK(loopback(AFSK_TX_MODE12, f, nofcs, 50u, 1000, 0, &cap, 0) == 1,
              "mode12 long frame");
        CHECK(cap.count == 1 && cap.lens[0] == nofcs &&
              memcmp(cap.frames[0], expected, nofcs) == 0,
              "mode12 long frame bytes");
        CHECK(loopback(AFSK_TX_MODE14, f, nofcs, 50u, 1000, 0, &cap, 0) == 1,
              "mode14 long frame");
        CHECK(cap.count == 1 && cap.lens[0] == nofcs &&
              memcmp(cap.frames[0], expected, nofcs) == 0,
              "mode14 long frame bytes");
    }

    /* Two bursts with a gap decode as two independent frames. */
    for (m = 0; m < 3; m++) {
        uint8_t mode = modes[m];
        uint8_t bits[768];
        uint16_t wlen = 0u;
        uint32_t nbits = pack_mode(mode, frame, nofcs, 50u, bits, &wlen);
        afsk_tx_t tx;
        afsk_rx_t rx;
        int16_t s;
        uint32_t i;
        int16_t silence[1024];

        memset(&cap, 0, sizeof(cap));
        memset(silence, 0, sizeof(silence));
        (void)afsk_rx_init(&rx, mode, cap_cb, &cap);
        for (i = 0ul; i < 4ul; i++) {
            afsk_rx_push_block(&rx, silence, 1024u);
        }
        for (i = 0ul; i < 2ul; i++) {
            uint32_t k;

            CHECK(afsk_tx_init(&tx, mode, bits, nbits) == AFSK_TX_OK,
                  "two-burst tx init mode %u", mode);
            while (afsk_tx_next(&tx, &s) == 1) {
                (void)afsk_rx_push_sample(&rx, s);
            }
            for (k = 0ul; k < 12ul; k++) {
                afsk_rx_push_block(&rx, silence, 1024u);
            }
        }
        CHECK(cap.count == 2, "mode %u two bursts count %d", mode, cap.count);
    }
}

static void test_stock_fixtures(void)
{
    static const struct {
        uint8_t mode;
        const char *path;
        uint16_t expected_len;
        const char *text;
    } fixtures[3] = {
        {7u, "tests/fixtures/afsk_mode7_stock_57k6.raw", 56u,
         "BENCH afsk1200-il2p"},
        {12u, "tests/fixtures/afsk_mode12_stock_57k6.raw", 56u,
         "BENCH afsk300"},
        {14u, "tests/fixtures/afsk_mode14_stock_57k6.raw", 56u,
         "BENCH afsk300-il2pc"}
    };
    int k;

    for (k = 0; k < 3; k++) {
        int16_t *pcm = 0;
        uint32_t count = 0ul;
        afsk_rx_t rx;
        capture_t cap;
        afsk_rx_stats_t st;
        char text[80];
        size_t j;

        memset(&cap, 0, sizeof(cap));
        CHECK(read_raw(fixtures[k].path, &pcm, &count),
              "read fixture %s", fixtures[k].path);
        if (pcm == 0) {
            continue;
        }
        CHECK(afsk_rx_init(&rx, fixtures[k].mode, cap_cb, &cap) ==
              AFSK_RX_OK, "fixture rx init %u", fixtures[k].mode);
        afsk_rx_push_block(&rx, pcm, count);
        afsk_rx_get_stats(&rx, &st);
        CHECK(cap.count == 1, "fixture mode %u frames %d",
              fixtures[k].mode, cap.count);
        CHECK(cap.lens[0] == fixtures[k].expected_len,
              "fixture mode %u len %u", fixtures[k].mode, cap.lens[0]);
        if (cap.count >= 1) {
            memset(text, 0, sizeof(text));
            for (j = 0u; j < 16u && j < cap.lens[0]; j++) {
                text[j] = (char)cap.frames[0][j];
            }
            /* The frame text starts after the 16-byte AX.25 header. */
            memset(text, 0, sizeof(text));
            for (j = 0u; j < cap.lens[0] - 16u && j < sizeof(text) - 1u; j++) {
                text[j] = (char)cap.frames[0][16u + j];
            }
            CHECK(strstr(text, fixtures[k].text) != 0,
                  "fixture mode %u text '%s'", fixtures[k].mode, text);
        }
        CHECK(st.samples == count, "fixture mode %u sample count",
              fixtures[k].mode);
        free(pcm);
    }
}

int main(void)
{
    printf("AFSK rx state %lu bytes, tx state %lu bytes\n",
           (unsigned long)sizeof(afsk_rx_t), (unsigned long)sizeof(afsk_tx_t));
    test_packing();
    test_loopback();
    test_stock_fixtures();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
