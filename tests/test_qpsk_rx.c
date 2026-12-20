/*
 * Host tests for the portable fixed-point PSK receiver (QPSK and BPSK).
 *
 * Build:
 *   gcc -O2 -Wall -Wextra -std=c99 -Ifirmware/src \
 *       -o build/test_qpsk_rx tests/test_qpsk_rx.c \
 *       firmware/src/modem/qpsk_rx.c firmware/src/modem/qpsk_tx.c \
 *       firmware/src/modem/bpsk_tx.c firmware/src/modem/il2p.c \
 *       firmware/src/modem/ax25.c
 *
 * No floating point is used here either, so no libm link is required.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "modem/ax25.h"
#include "modem/bpsk_tx.h"
#include "modem/il2p.h"
#include "modem/qpsk_rx.h"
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

#define TEST_MAX_SAMPLES 800000u
static int16_t tx_buf[TEST_MAX_SAMPLES];
static int16_t work_buf[TEST_MAX_SAMPLES];
static uint8_t bits_buf[4096];

/* ------------------------------------------------------------------ */
/* Test waveform helpers: PSK TX audio, analytic frequency shift,     */
/* fractional sample-rate stretch, deterministic noise.               */
/* ------------------------------------------------------------------ */

static const int16_t test_sine_q15[65] = {
    0, 804, 1608, 2410, 3212, 4011, 4808, 5602, 6393, 7179,
    7962, 8739, 9512, 10278, 11039, 11793, 12539, 13279, 14010, 14732,
    15446, 16151, 16846, 17530, 18204, 18868, 19519, 20159, 20787, 21403,
    22005, 22594, 23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790,
    27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571,
    30852, 31113, 31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521,
    32609, 32678, 32728, 32757, 32767
};

static const int32_t test_hilbert_q15[63] = {
    0, 0, -7, 0, -31, 0, -75, 0,
    -141, 0, -234, 0, -358, 0, -521, 0,
    -731, 0, -1003, 0, -1366, 0, -1868, 0,
    -2621, 0, -3910, 0, -6794, 0, -20807, 0,
    20807, 0, 6794, 0, 3910, 0, 2621, 0,
    1868, 0, 1366, 0, 1003, 0, 731, 0,
    521, 0, 358, 0, 234, 0, 141, 0,
    75, 0, 31, 0, 7, 0, 0
};

static int16_t clamp16(int32_t v)
{
    if (v > 32767) {
        return (int16_t)32767;
    }
    if (v < -32768) {
        return (int16_t)-32768;
    }
    return (int16_t)v;
}

static int32_t test_sin8_q15(uint8_t idx)
{
    uint8_t q = (uint8_t)(idx >> 6);
    uint8_t sub = (uint8_t)(idx & 63u);

    switch (q) {
    case 0u:
        return (int32_t)test_sine_q15[sub];
    case 1u:
        return (int32_t)test_sine_q15[64u - sub];
    case 2u:
        return -(int32_t)test_sine_q15[sub];
    default:
        return -(int32_t)test_sine_q15[64u - sub];
    }
}

static int32_t test_sin_phase(uint32_t phase)
{
    uint8_t idx = (uint8_t)(phase >> 24);
    int32_t frac = (int32_t)((phase >> 16) & 255ul);
    int32_t v0 = test_sin8_q15(idx);
    int32_t v1 = test_sin8_q15((uint8_t)(idx + 1u));

    return v0 + (((v1 - v0) * frac) >> 8);
}

typedef struct {
    int16_t hist[63];
    int head;
    uint32_t phase;
    uint32_t inc;
} test_shifter_t;

static void test_shifter_init(test_shifter_t *sh, int32_t shift_hz)
{
    memset(sh, 0, sizeof(*sh));
    sh->inc = (uint32_t)(((int64_t)shift_hz * 4294967296LL) / 57600LL);
}

static int16_t test_shifter_step(test_shifter_t *sh, int16_t sample)
{
    int64_t acc = 0;
    int32_t hilb;
    int32_t center;
    int32_t sn;
    int32_t cs;
    int32_t v;
    int k;

    sh->head++;
    if (sh->head >= 63) {
        sh->head = 0;
    }
    sh->hist[sh->head] = sample;
    for (k = 0; k < 63; k++) {
        int idx = sh->head - k;

        if (idx < 0) {
            idx += 63;
        }
        acc += (int64_t)test_hilbert_q15[k] * (int64_t)sh->hist[idx];
    }
    hilb = (int32_t)(acc >> 15);
    center = (int32_t)sh->hist[(sh->head - 31 + 63) % 63];
    sn = test_sin_phase(sh->phase);
    cs = test_sin_phase(sh->phase + 0x40000000ul);
    sh->phase += sh->inc;
    v = (int32_t)(((int64_t)center * (int64_t)cs -
                   (int64_t)hilb * (int64_t)sn + 16384LL) >> 15);
    return clamp16(v);
}

static void test_shift(const int16_t *in, uint32_t n, int32_t hz,
                       int16_t *out)
{
    test_shifter_t sh;
    uint32_t i;

    test_shifter_init(&sh, hz);
    for (i = 0ul; i < n; i++) {
        out[i] = test_shifter_step(&sh, in[i]);
    }
}

static uint32_t test_stretch(const int16_t *in, uint32_t n_in,
                             int32_t ppm, int16_t *out, uint32_t cap)
{
    int64_t pos = 0;
    int64_t step = 4294967296LL +
                   ((int64_t)ppm * 4294967296LL) / 1000000LL;
    uint32_t count = 0ul;

    while (count < cap) {
        uint32_t idx = (uint32_t)(pos >> 32);
        int32_t frac;
        int32_t diff;
        int32_t v;

        if ((int64_t)idx + 1 >= (int64_t)n_in) {
            break;
        }
        frac = (int32_t)((pos >> 16) & 65535LL);
        diff = (int32_t)in[idx + 1u] - (int32_t)in[idx];
        v = (int32_t)in[idx] + ((diff * frac) >> 16);
        out[count++] = clamp16(v);
        pos += step;
    }
    return count;
}

static uint32_t test_rng_state = 0x9E3779B9ul;

static uint32_t test_rng_next(void)
{
    uint32_t x = test_rng_state;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    test_rng_state = x;
    return x;
}

/* Sum of 12 uniform bytes, zero mean, standard deviation about 256. */
static int32_t test_noise_sample(int32_t sigma)
{
    int32_t sum = 0;
    int i;

    for (i = 0; i < 3; i++) {
        uint32_t r = test_rng_next();

        sum += (int32_t)(r & 255u);
        sum += (int32_t)((r >> 8) & 255u);
        sum += (int32_t)((r >> 16) & 255u);
        sum += (int32_t)((r >> 24) & 255u);
    }
    sum -= 1536;
    return (sum * sigma) / 256;
}

typedef union {
    qpsk_tx_t qpsk;
    bpsk_tx_t bpsk;
} test_tx_state_t;

static int test_mode_is_bpsk(uint8_t mode)
{
    return mode == BPSK_TX_MODE8 || mode == BPSK_TX_MODE10;
}

static uint32_t test_pack_frame_bits(uint8_t *out, uint32_t cap_bits,
                                     uint8_t mode, uint32_t txdelay_ms,
                                     const uint8_t *wire, uint16_t wire_len)
{
    if (test_mode_is_bpsk(mode)) {
        return bpsk_tx_pack_frame_bits(out, cap_bits, mode, txdelay_ms,
                                       wire, wire_len);
    }
    return qpsk_tx_pack_frame_bits(out, cap_bits, mode, txdelay_ms, wire,
                                   wire_len);
}

static int test_tx_init(test_tx_state_t *tx, uint8_t mode,
                        const uint8_t *bits, uint32_t nbits)
{
    if (test_mode_is_bpsk(mode)) {
        return bpsk_tx_init(&tx->bpsk, mode, bits, nbits);
    }
    return qpsk_tx_init(&tx->qpsk, mode, bits, nbits);
}

static int test_tx_next(test_tx_state_t *tx, uint8_t mode, int16_t *sample)
{
    if (test_mode_is_bpsk(mode)) {
        return bpsk_tx_next(&tx->bpsk, sample);
    }
    return qpsk_tx_next(&tx->qpsk, sample);
}

static uint32_t make_audio_wire(uint8_t mode, uint32_t txdelay_ms,
                                const uint8_t *wire, uint16_t wire_len,
                                int16_t *out, uint32_t cap,
                                uint32_t lead_samples, uint32_t tail_samples)
{
    test_tx_state_t tx;
    uint32_t nbits;
    uint32_t pos = 0ul;
    uint32_t i;

    memset(out, 0, (size_t)cap * sizeof(int16_t));
    nbits = test_pack_frame_bits(bits_buf, sizeof(bits_buf) * 8u, mode,
                                 txdelay_ms, wire, wire_len);
    if (nbits == 0ul) {
        return 0ul;
    }
    if (test_tx_init(&tx, mode, bits_buf, nbits) != QPSK_TX_OK) {
        return 0ul;
    }
    if (lead_samples > cap) {
        return 0ul;
    }
    pos = lead_samples;
    while (pos < cap) {
        int16_t s = 0;

        if (test_tx_next(&tx, mode, &s) != 1) {
            break;
        }
        out[pos++] = s;
    }
    for (i = 0ul; i < tail_samples && pos < cap; i++) {
        out[pos++] = 0;
    }
    return pos;
}

static uint32_t make_audio_frame(uint8_t mode, uint32_t txdelay_ms,
                                 const uint8_t *frame, uint16_t frame_len,
                                 int16_t *out, uint32_t cap,
                                 uint32_t lead_samples, uint32_t tail_samples)
{
    uint8_t wire[IL2P_MAX_WIRE_BYTES];
    uint16_t wire_len = 0u;

    if (il2p_encode_frame(frame, frame_len, wire, sizeof(wire),
                          &wire_len) != IL2P_OK) {
        return 0ul;
    }
    return make_audio_wire(mode, txdelay_ms, wire, wire_len, out, cap,
                           lead_samples, tail_samples);
}

static uint16_t build_test_frame(uint8_t *out, uint16_t info_len,
                                 uint8_t seed)
{
    uint8_t info[320];
    uint16_t total;
    uint16_t i;

    for (i = 0u; i < info_len && i < sizeof(info); i++) {
        info[i] = (uint8_t)(0x20u + (uint8_t)((i * 7u + seed * 13u) % 95u));
    }
    total = ax25_build_ui(out, IL2P_MAX_FRAME_BYTES, "Q0AAA", 0u, "TEST",
                          0u, info, info_len);
    if (total < 18u) {
        return 0u;
    }
    return (uint16_t)(total - 2u);
}

static const uint8_t test_modes[5] = {
    QPSK_RX_MODE9, QPSK_RX_MODE5, QPSK_RX_MODE11,
    QPSK_RX_MODE8, QPSK_RX_MODE10
};

typedef struct {
    uint16_t count;
    uint16_t lens[4];
    uint8_t frames[4][IL2P_MAX_FRAME_BYTES];
    int32_t offset_centihz;
    int32_t quality_q15;
    uint8_t dcd_seen;
    uint8_t busy_seen;
    qpsk_rx_t *rx;
} test_ctx_t;

static void test_frame_cb(void *user, const uint8_t *frame, uint16_t len)
{
    test_ctx_t *ctx = (test_ctx_t *)user;
    qpsk_rx_stats_t st;

    if (ctx->count < 4u) {
        if (len <= IL2P_MAX_FRAME_BYTES) {
            memcpy(ctx->frames[ctx->count], frame, len);
        }
        ctx->lens[ctx->count] = len;
        ctx->count++;
    }
    if (ctx->rx != 0) {
        qpsk_rx_get_stats(ctx->rx, &st);
        ctx->offset_centihz = qpsk_rx_frequency_offset_centihz(ctx->rx);
        ctx->quality_q15 = st.quality_q15;
    }
}

static int32_t abs_i32_test(int32_t v)
{
    return v < 0 ? -v : v;
}

static void feed_check(const char *tag, uint8_t mode, const int16_t *samples,
                       uint32_t n, const uint8_t *expect, uint16_t expect_len,
                       int32_t expect_offset_centihz, int32_t offset_tol,
                       int require_dcd, int require_no_failures)
{
    qpsk_rx_t rx;
    test_ctx_t ctx;
    qpsk_rx_stats_t st;
    uint32_t pos = 0ul;

    memset(&ctx, 0, sizeof(ctx));
    CHECK(qpsk_rx_init(&rx, mode, test_frame_cb, &ctx) == QPSK_RX_OK,
          "%s: init", tag);
    ctx.rx = &rx;
    while (pos < n) {
        uint32_t chunk = n - pos;

        if (chunk > 1024u) {
            chunk = 1024u;
        }
        qpsk_rx_push_block(&rx, samples + pos, chunk);
        pos += chunk;
        if (qpsk_rx_dcd(&rx)) {
            ctx.dcd_seen = 1u;
        }
        qpsk_rx_get_stats(&rx, &st);
        if (st.energy_busy) {
            ctx.busy_seen = 1u;
        }
    }
    qpsk_rx_get_stats(&rx, &st);
    CHECK(ctx.count == 1u, "%s: expected 1 frame, got %u", tag,
          (unsigned)ctx.count);
    if (ctx.count >= 1u) {
        CHECK(ctx.lens[0] == expect_len, "%s: len %u expected %u", tag,
              (unsigned)ctx.lens[0], (unsigned)expect_len);
        CHECK(memcmp(ctx.frames[0], expect, expect_len) == 0,
              "%s: frame contents", tag);
    }
    CHECK(st.frames == 1ul, "%s: stats frames %lu", tag,
          (unsigned long)st.frames);
    if (require_no_failures) {
        CHECK(st.rs_failures == 0ul && st.crc_failures == 0ul &&
              st.format_failures == 0ul,
              "%s: failures rs=%lu crc=%lu fmt=%lu", tag,
              (unsigned long)st.rs_failures,
              (unsigned long)st.crc_failures,
              (unsigned long)st.format_failures);
    }
    CHECK(st.samples == n, "%s: samples %lu expected %lu", tag,
          (unsigned long)st.samples, (unsigned long)n);
    CHECK(st.symbols > 0ul, "%s: symbols", tag);
    if (require_dcd) {
        CHECK(ctx.dcd_seen != 0u, "%s: DCD asserted", tag);
    }
    if (expect_offset_centihz != INT32_MIN) {
        CHECK(abs_i32_test(ctx.offset_centihz - expect_offset_centihz) <=
              offset_tol, "%s: offset %ld expected %ld tol %ld", tag,
              (long)ctx.offset_centihz, (long)expect_offset_centihz,
              (long)offset_tol);
    }
    CHECK(ctx.quality_q15 > 0, "%s: positive quality at frame (%ld)", tag,
          (long)ctx.quality_q15);
}

/* ------------------------------------------------------------------ */
/* Tests.                                                             */
/* ------------------------------------------------------------------ */

static void test_api_and_size(void)
{
    qpsk_rx_t rx;
    qpsk_rx_stats_t st;
    int16_t zero = 0;

    CHECK(qpsk_rx_init(0, QPSK_RX_MODE9, 0, 0) == QPSK_RX_ERR_ARG,
          "init null");
    CHECK(qpsk_rx_init(&rx, 7u, 0, 0) == QPSK_RX_ERR_MODE,
          "init bad mode");
    CHECK(qpsk_rx_push_sample(0, 0) == QPSK_RX_ERR_ARG,
          "push null");
    qpsk_rx_push_block(0, &zero, 1u);
    qpsk_rx_reset(0);
    qpsk_rx_get_stats(0, &st);
    qpsk_rx_get_stats(&rx, 0);
    CHECK(qpsk_rx_frequency_offset_centihz(0) == 0, "offset null");
    CHECK(qpsk_rx_dcd(0) == 0u, "dcd null");

    CHECK(qpsk_rx_init(&rx, QPSK_RX_MODE9, 0, 0) == QPSK_RX_OK,
          "init mode9");
    CHECK(qpsk_rx_push_sample(&rx, 0) == QPSK_RX_OK, "push mode9");
    qpsk_rx_get_stats(&rx, &st);
    CHECK(st.samples == 1ul, "samples counted");
    CHECK(st.frames == 0ul && st.symbols <= 1ul, "empty stats");
    qpsk_rx_reset(&rx);
    qpsk_rx_get_stats(&rx, &st);
    CHECK(st.samples == 0ul && st.frames == 0ul && st.symbols == 0ul,
          "reset clears counters");
    CHECK(sizeof(qpsk_rx_t) <= 4096u, "state size %u bytes",
          (unsigned)sizeof(qpsk_rx_t));
    CHECK(qpsk_rx_init(&rx, QPSK_RX_MODE5, 0, 0) == QPSK_RX_OK,
          "init mode5");
    CHECK(qpsk_rx_push_sample(&rx, 0) == QPSK_RX_OK, "push mode5");
    CHECK(qpsk_rx_init(&rx, QPSK_RX_MODE11, 0, 0) == QPSK_RX_OK,
          "init mode11");
    CHECK(qpsk_rx_init(&rx, QPSK_RX_MODE8, 0, 0) == QPSK_RX_OK,
          "init mode8");
    CHECK(qpsk_rx_init(&rx, QPSK_RX_MODE10, 0, 0) == QPSK_RX_OK,
          "init mode10");
}

static void test_clean_loopback(void)
{
    uint8_t frame[IL2P_MAX_FRAME_BYTES];
    uint16_t flen = build_test_frame(frame, 64u, 1u);
    uint32_t n;
    int m;

    CHECK(flen == 80u, "frame build len %u", (unsigned)flen);
    for (m = 0; m < 5; m++) {
        uint8_t mode = test_modes[m];
        char tag[32];
        qpsk_rx_t rx;
        test_ctx_t ctx;
        qpsk_rx_stats_t st;
        uint32_t pos = 0ul;

        snprintf(tag, sizeof(tag), "clean mode %u", (unsigned)mode);
        n = make_audio_frame(mode, 300ul, frame, flen, tx_buf,
                             TEST_MAX_SAMPLES, 34560u, 2880u);
        CHECK(n > 0ul, "%s: generated audio", tag);
        memset(&ctx, 0, sizeof(ctx));
        CHECK(qpsk_rx_init(&rx, mode, test_frame_cb, &ctx) == QPSK_RX_OK,
              "%s: init", tag);
        ctx.rx = &rx;
        while (pos < n) {
            uint32_t chunk = n - pos;

            if (chunk > 1024u) {
                chunk = 1024u;
            }
            qpsk_rx_push_block(&rx, tx_buf + pos, chunk);
            pos += chunk;
            qpsk_rx_get_stats(&rx, &st);
            if (st.dcd) {
                ctx.dcd_seen = 1u;
            }
            if (st.energy_busy) {
                ctx.busy_seen = 1u;
            }
        }
        qpsk_rx_get_stats(&rx, &st);
        CHECK(ctx.count == 1u, "%s: frame count %u", tag,
              (unsigned)ctx.count);
        CHECK(ctx.count >= 1u && ctx.lens[0] == flen &&
              memcmp(ctx.frames[0], frame, flen) == 0,
              "%s: frame contents", tag);
        CHECK(st.frames == 1ul && st.rs_failures == 0ul &&
              st.crc_failures == 0ul && st.format_failures == 0ul,
              "%s: counters", tag);
        CHECK(ctx.dcd_seen != 0u, "%s: DCD asserted", tag);
        CHECK(ctx.busy_seen != 0u, "%s: energy busy seen", tag);

        /* Short-preamble clean acquisition: 50 ms and TXDELAY 0. */
        n = make_audio_frame(mode, 50ul, frame, flen, tx_buf,
                             TEST_MAX_SAMPLES, 5760u, 2880u);
        CHECK(n > 0ul, "%s 50ms: generated", tag);
        feed_check("clean 50ms mode", mode, tx_buf, n, frame, flen, 0, 250,
                   1, 1);
        n = make_audio_frame(mode, 0ul, frame, flen, tx_buf,
                             TEST_MAX_SAMPLES, 5760u, 2880u);
        CHECK(n > 0ul, "%s 0ms: generated", tag);
        feed_check("clean 0ms mode", mode, tx_buf, n, frame, flen, 0, 250,
                   1, 1);
    }
}

static void test_levels_and_dc(void)
{
    uint8_t frame[IL2P_MAX_FRAME_BYTES];
    uint16_t flen = build_test_frame(frame, 40u, 2u);
    static const int32_t gains[5] = { 1000, 500, 100, 50, 1300 };
    static const int32_t dcs[3] = { 1500, -3000, 0 };
    uint32_t n;
    int m;
    int i;

    for (m = 0; m < 5; m++) {
        uint8_t mode = test_modes[m];
        char tag[48];

        n = make_audio_frame(mode, 100ul, frame, flen, tx_buf,
                             TEST_MAX_SAMPLES, 5760u, 2880u);
        CHECK(n > 0ul, "level mode %u: generated", (unsigned)mode);
        for (i = 0; i < 5; i++) {
            uint32_t k;

            for (k = 0ul; k < n; k++) {
                int32_t v = ((int32_t)tx_buf[k] * gains[i]) / 1000;

                work_buf[k] = clamp16(v);
            }
            snprintf(tag, sizeof(tag), "level mode %u gain %ld",
                     (unsigned)mode, (long)gains[i]);
            feed_check(tag, mode, work_buf, n, frame, flen, INT32_MIN, 0,
                       1, 1);
        }
        for (i = 0; i < 3; i++) {
            uint32_t k;

            for (k = 0ul; k < n; k++) {
                work_buf[k] = clamp16((int32_t)tx_buf[k] + dcs[i]);
            }
            snprintf(tag, sizeof(tag), "dc mode %u dc %ld",
                     (unsigned)mode, (long)dcs[i]);
            feed_check(tag, mode, work_buf, n, frame, flen, INT32_MIN, 0,
                       1, 1);
        }
    }
}

static void test_frequency_offsets(void)
{
    uint8_t frame[IL2P_MAX_FRAME_BYTES];
    uint16_t flen = build_test_frame(frame, 40u, 3u);
    static const int32_t off9[] = { -35, -30, -20, -13, 0, 13, 20, 30, 35 };
    static const int32_t off5[] = { -100, -60, -30, 0, 30, 60, 100 };
    uint32_t n;
    int i;

    n = make_audio_frame(QPSK_RX_MODE9, 50ul, frame, flen, tx_buf,
                         TEST_MAX_SAMPLES, 5760u, 2880u);
    CHECK(n > 0ul, "offset mode9: generated");
    for (i = 0; i < (int)(sizeof(off9) / sizeof(off9[0])); i++) {
        char tag[48];

        snprintf(tag, sizeof(tag), "offset mode9 %ld", (long)off9[i]);
        if (off9[i] == 0) {
            feed_check(tag, QPSK_RX_MODE9, tx_buf, n, frame, flen, 0, 250,
                       1, 1);
        } else {
            test_shift(tx_buf, n, off9[i], work_buf);
            feed_check(tag, QPSK_RX_MODE9, work_buf, n, frame, flen,
                       off9[i] * 100, 300, 1, 1);
        }
    }

    n = make_audio_frame(QPSK_RX_MODE5, 50ul, frame, flen, tx_buf,
                         TEST_MAX_SAMPLES, 5760u, 2880u);
    CHECK(n > 0ul, "offset mode5: generated");
    for (i = 0; i < (int)(sizeof(off5) / sizeof(off5[0])); i++) {
        char tag[48];

        snprintf(tag, sizeof(tag), "offset mode5 %ld", (long)off5[i]);
        if (off5[i] == 0) {
            feed_check(tag, QPSK_RX_MODE5, tx_buf, n, frame, flen, 0, 250,
                       1, 1);
        } else {
            test_shift(tx_buf, n, off5[i], work_buf);
            feed_check(tag, QPSK_RX_MODE5, work_buf, n, frame, flen,
                       off5[i] * 100, 400, 1, 1);
        }
    }

    {
        static const uint8_t modes[3] = {
            QPSK_RX_MODE11, QPSK_RX_MODE8, QPSK_RX_MODE10
        };
        static const int32_t limits[3] = { 100, 50, 150 };
        static const int32_t tol[3] = { 500, 400, 1500 };
        int mi;

        for (mi = 0; mi < 3; mi++) {
            uint8_t mode = modes[mi];
            int32_t lim = limits[mi];

            n = make_audio_frame(mode, 50ul, frame, flen, tx_buf,
                                 TEST_MAX_SAMPLES, 5760u, 2880u);
            CHECK(n > 0ul, "offset mode %u: generated", (unsigned)mode);
            for (i = -5; i <= 5; i++) {
                int32_t hz = (lim * i) / 5;
                char tag[48];

                snprintf(tag, sizeof(tag), "offset mode %u %ld",
                         (unsigned)mode, (long)hz);
                if (hz == 0) {
                    feed_check(tag, mode, tx_buf, n, frame, flen, 0, 250,
                               1, 1);
                } else {
                    test_shift(tx_buf, n, hz, work_buf);
                    feed_check(tag, mode, work_buf, n, frame, flen,
                               hz * 100, tol[mi], 1, 1);
                }
            }
        }
    }
}

static void test_clock_error(void)
{
    uint8_t frame[IL2P_MAX_FRAME_BYTES];
    uint16_t flen = build_test_frame(frame, 40u, 4u);
    static const int32_t ppms[4] = { -500, 500, -1000, 1000 };
    uint32_t n;
    int m;
    int i;

    for (m = 0; m < 5; m++) {
        uint8_t mode = test_modes[m];

        n = make_audio_frame(mode, 100ul, frame, flen, tx_buf,
                             TEST_MAX_SAMPLES, 5760u, 2880u);
        CHECK(n > 0ul, "clock mode %u: generated", (unsigned)mode);
        for (i = 0; i < 4; i++) {
            uint32_t n2 = test_stretch(tx_buf, n, ppms[i], work_buf,
                                       TEST_MAX_SAMPLES);
            char tag[48];

            CHECK(n2 > 0ul, "clock stretch");
            snprintf(tag, sizeof(tag), "clock mode %u ppm %ld",
                     (unsigned)mode, (long)ppms[i]);
            feed_check(tag, mode, work_buf, n2, frame, flen, INT32_MIN, 0,
                       1, 1);
        }
    }
}

static void test_noise(void)
{
    uint8_t frame[IL2P_MAX_FRAME_BYTES];
    uint16_t flen = build_test_frame(frame, 40u, 5u);
    uint32_t n;
    int m;
    int seed;

    for (m = 0; m < 5; m++) {
        uint8_t mode = test_modes[m];

        n = make_audio_frame(mode, 100ul, frame, flen, tx_buf,
                             TEST_MAX_SAMPLES, 5760u, 2880u);
        CHECK(n > 0ul, "noise mode %u: generated", (unsigned)mode);
        for (seed = 1; seed <= 3; seed++) {
            uint32_t k;
            char tag[48];

            test_rng_state = 0x12345678ul + (uint32_t)seed * 2654435761ul;
            for (k = 0ul; k < n; k++) {
                int32_t s = ((int32_t)tx_buf[k] * 200) / 1000;

                s += test_noise_sample(1000);
                work_buf[k] = clamp16(s);
            }
            snprintf(tag, sizeof(tag), "noise mode %u seed %d",
                     (unsigned)mode, seed);
            feed_check(tag, mode, work_buf, n, frame, flen, INT32_MIN, 0,
                       1, 1);
        }
    }
}

static void test_weak_tone_lead(void)
{
    uint8_t frame[IL2P_MAX_FRAME_BYTES];
    uint16_t flen = build_test_frame(frame, 40u, 8u);
    uint32_t n;
    int m;

    for (m = 0; m < 5; m++) {
        uint8_t mode = test_modes[m];
        char tag[48];
        uint32_t k;
        uint32_t phase = 0ul;

        n = make_audio_frame(mode, 50ul, frame, flen, tx_buf,
                             TEST_MAX_SAMPLES, 28800u, 2880u);
        CHECK(n > 0ul, "tone lead mode %u: generated", (unsigned)mode);
        for (k = 0ul; k < n; k++) {
            int32_t burst = ((int32_t)tx_buf[k] * 100) / 1000;
            int32_t tone;

            /* A continuous 2190 Hz tone at about 20 counts peak: well below
             * the weak burst, but a persistent carrier the receiver can lock
             * on before the burst arrives. */
            phase += 163341ul;
            tone = test_sin_phase(phase) / 1638;
            work_buf[k] = clamp16(burst + tone);
        }
        snprintf(tag, sizeof(tag), "tone lead mode %u", (unsigned)mode);
        feed_check(tag, mode, work_buf, n, frame, flen, INT32_MIN, 0, 1, 1);
    }
}

static void test_multiblock_and_damaged(void)
{
    uint8_t frame[IL2P_MAX_FRAME_BYTES];
    uint8_t good[IL2P_MAX_FRAME_BYTES];
    uint8_t wire[IL2P_MAX_WIRE_BYTES];
    uint16_t flen = build_test_frame(frame, 300u, 6u);
    uint16_t glen = build_test_frame(good, 40u, 7u);
    uint32_t n;
    int m;

    CHECK(flen == 316u, "multiblock frame len %u", (unsigned)flen);
    for (m = 0; m < 5; m++) {
        uint8_t mode = test_modes[m];
        char tag[48];

        n = make_audio_frame(mode, 50ul, frame, flen, tx_buf,
                             TEST_MAX_SAMPLES, 5760u, 2880u);
        CHECK(n > 0ul, "multiblock mode %u: generated", (unsigned)mode);
        snprintf(tag, sizeof(tag), "multiblock mode %u", (unsigned)mode);
        feed_check(tag, mode, tx_buf, n, frame, flen, 0, 250, 1, 1);
    }

    /* One damaged burst (payload RS exceeds its correction budget), a
     * 500 ms gap to drop carrier and reset the deframer, then a good
     * burst. Only the good frame must be delivered. */
    for (m = 0; m < 5; m++) {
        uint8_t mode = test_modes[m];
        uint8_t wire_good[IL2P_MAX_WIRE_BYTES];
        uint16_t wlen = 0u;
        uint32_t n1;
        uint32_t n2;
        uint32_t gap = 28800ul;
        uint32_t total;
        qpsk_rx_t rx;
        test_ctx_t ctx;
        qpsk_rx_stats_t st;
        char tag[48];
        uint16_t i;

        CHECK(il2p_encode_frame(good, glen, wire_good, sizeof(wire_good),
                                &wlen) == IL2P_OK, "damaged encode");
        memcpy(wire, wire_good, wlen);
        for (i = 16u; i < 28u && i < wlen; i++) {
            wire[i] ^= (uint8_t)0xA5u;
        }
        n1 = make_audio_wire(mode, 100ul, wire, wlen, tx_buf,
                             TEST_MAX_SAMPLES, 5760u, 2880u);
        n2 = make_audio_wire(mode, 100ul, wire_good, wlen, tx_buf + n1,
                             TEST_MAX_SAMPLES - n1, 5760u, 2880u);
        CHECK(n1 > 0ul && n2 > 0ul, "damaged audio generated");
        total = n1 + gap + n2;
        CHECK(total <= TEST_MAX_SAMPLES, "damaged buffer fits");
        memset(work_buf + n1, 0, (size_t)gap * sizeof(int16_t));
        memset(&ctx, 0, sizeof(ctx));
        CHECK(qpsk_rx_init(&rx, mode, test_frame_cb, &ctx) == QPSK_RX_OK,
              "damaged init");
        ctx.rx = &rx;
        qpsk_rx_push_block(&rx, tx_buf, n1);
        qpsk_rx_push_block(&rx, work_buf + n1, gap);
        /* Note: good audio was written into tx_buf+n1; move to work_buf. */
        memcpy(work_buf + n1 + gap, tx_buf + n1,
               (size_t)n2 * sizeof(int16_t));
        qpsk_rx_push_block(&rx, work_buf + n1 + gap, n2);
        qpsk_rx_get_stats(&rx, &st);
        snprintf(tag, sizeof(tag), "damaged mode %u", (unsigned)mode);
        CHECK(ctx.count == 1u, "%s: one good frame, got %u", tag,
              (unsigned)ctx.count);
        CHECK(ctx.count >= 1u && ctx.lens[0] == glen &&
              memcmp(ctx.frames[0], good, glen) == 0,
              "%s: good frame contents", tag);
        CHECK(st.frames == 1ul, "%s: stats frames", tag);
        CHECK(st.rs_failures >= 1ul, "%s: failure counted (%lu)", tag,
              (unsigned long)st.rs_failures);
    }

    /* Explicit qpsk_rx_reset discards partial state and counters. */
    {
        qpsk_rx_t rx;
        test_ctx_t ctx;
        qpsk_rx_stats_t st;
        uint32_t n1;

        n1 = make_audio_frame(QPSK_RX_MODE5, 50ul, good, glen, tx_buf,
                              TEST_MAX_SAMPLES, 5760u, 2880u);
        CHECK(n1 > 0ul, "reset audio");
        memset(&ctx, 0, sizeof(ctx));
        CHECK(qpsk_rx_init(&rx, QPSK_RX_MODE5, test_frame_cb, &ctx) ==
              QPSK_RX_OK, "reset init");
        ctx.rx = &rx;
        qpsk_rx_push_block(&rx, tx_buf, n1 / 2u);
        qpsk_rx_reset(&rx);
        qpsk_rx_get_stats(&rx, &st);
        CHECK(st.samples == 0ul && st.frames == 0ul, "reset stats");
        qpsk_rx_push_block(&rx, tx_buf, n1);
        qpsk_rx_get_stats(&rx, &st);
        CHECK(ctx.count == 1u && st.frames == 1ul, "reset re-decode");
        CHECK(ctx.count >= 1u && ctx.lens[0] == glen &&
              memcmp(ctx.frames[0], good, glen) == 0,
              "reset frame contents");
    }
}

int main(void)
{
    test_api_and_size();
    test_clean_loopback();
    test_levels_and_dc();
    test_frequency_offsets();
    test_clock_error();
    test_noise();
    test_multiblock_and_damaged();
    test_weak_tone_lead();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
