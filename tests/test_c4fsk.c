/*
 * Host tests for the portable fixed-point C4FSK transmit modulator and
 * receiver (NinoTNC modes 3 and 1) plus reference recordings made by
 * pdn-soundmodem's C4fskModem.
 *
 * Build: make host-test (or gcc -O2 -Wall -Wextra -std=c99 -Ifirmware/src
 *        tests/test_c4fsk.c firmware/src/modem/c4fsk_tx.c
 *        firmware/src/modem/c4fsk_rx.c firmware/src/modem/il2p.c
 *        firmware/src/modem/ax25.c)
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "modem/ax25.h"
#include "modem/c4fsk_rx.h"
#include "modem/c4fsk_tx.h"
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

#define TEST_MAX_SAMPLES 400000u
static int16_t tx_buf[TEST_MAX_SAMPLES];
static int16_t work_buf[TEST_MAX_SAMPLES];
static uint8_t stream_buf[C4FSK_TX_MAX_STREAM];
static uint8_t max_stream_buf[C4FSK_TX_MAX_STREAM];
static uint8_t wire_buf[IL2P_MAX_WIRE_BYTES];

typedef struct {
    uint16_t count;
    uint16_t lens[4];
    uint8_t frames[4][IL2P_MAX_FRAME_BYTES];
} rx_ctx_t;

static void rx_cb(void *user, const uint8_t *frame, uint16_t len)
{
    rx_ctx_t *ctx = (rx_ctx_t *)user;

    if (ctx->count < 4u && len <= IL2P_MAX_FRAME_BYTES) {
        memcpy(ctx->frames[ctx->count], frame, len);
        ctx->lens[ctx->count] = len;
        ctx->count++;
    }
}

static uint16_t build_hello_frame(uint8_t *out, uint16_t cap)
{
    uint16_t total = ax25_build_hello(out, cap);

    if (total < 18u || !ax25_check_frame(out, total)) {
        return 0u;
    }
    return (uint16_t)(total - 2u);
}

static uint16_t build_info_frame(uint8_t *out, uint16_t info_len, uint8_t seed)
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

static uint32_t build_audio(uint8_t mode, uint32_t txdelay_ms,
                            const uint8_t *frame, uint16_t frame_len,
                            int16_t *out, uint32_t cap, uint32_t lead,
                            uint32_t tail)
{
    uint16_t wire_len = 0u;
    uint16_t stream_len;
    c4fsk_tx_t tx;
    uint32_t pos = 0ul;
    uint32_t i;
    int16_t s;

    if (il2p_encode_frame(frame, frame_len, wire_buf, sizeof(wire_buf),
                          &wire_len) != IL2P_OK) {
        return 0ul;
    }
    stream_len = (uint16_t)c4fsk_tx_pack_stream(stream_buf,
                                                sizeof(stream_buf), mode,
                                                txdelay_ms, wire_buf,
                                                wire_len);
    if (stream_len == 0u ||
        c4fsk_tx_init(&tx, mode, stream_buf, stream_len) != C4FSK_TX_OK) {
        return 0ul;
    }
    if ((uint64_t)lead + tx.total_samples + tail > (uint64_t)cap) {
        return 0ul;
    }
    for (i = 0ul; i < lead; i++) {
        out[pos++] = 0;
    }
    while (c4fsk_tx_next(&tx, &s) == 1) {
        out[pos++] = s;
    }
    for (i = 0ul; i < tail; i++) {
        out[pos++] = 0;
    }
    return pos;
}

static void feed_decode(uint8_t mode, const int16_t *samples, uint32_t n,
                        rx_ctx_t *ctx, c4fsk_rx_stats_t *st)
{
    c4fsk_rx_t rx;

    memset(ctx, 0, sizeof(*ctx));
    CHECK(c4fsk_rx_init(&rx, mode, rx_cb, ctx) == C4FSK_RX_OK,
          "rx init mode %u", (unsigned)mode);
    c4fsk_rx_push_block(&rx, samples, n);
    c4fsk_rx_get_stats(&rx, st);
}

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

static uint32_t stretch(const int16_t *in, uint32_t n_in, int32_t ppm,
                        int16_t *out, uint32_t cap)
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

static void test_tx_parameters_and_stream(void)
{
    static const uint8_t wire[4] = { 0x11u, 0x22u, 0x33u, 0x44u };
    uint16_t n;
    uint16_t i;

    CHECK(c4fsk_tx_sps(C4FSK_TX_MODE3) == 12u, "mode 3 sps");
    CHECK(c4fsk_tx_sps(C4FSK_TX_MODE1) == 6u, "mode 1 sps");
    CHECK(c4fsk_tx_sps(5u) == 0u, "bad mode sps");

    CHECK(c4fsk_tx_preamble_bytes(C4FSK_TX_MODE3, 50ul) == 60ul,
          "mode3 50ms preamble bytes");
    CHECK(c4fsk_tx_preamble_bytes(C4FSK_TX_MODE3, 0ul) == 24ul,
          "mode3 minimum preamble bytes");
    CHECK(c4fsk_tx_preamble_bytes(C4FSK_TX_MODE3, 300ul) == 360ul,
          "mode3 300ms preamble bytes");
    CHECK(c4fsk_tx_preamble_bytes(C4FSK_TX_MODE1, 50ul) == 120ul,
          "mode1 50ms preamble bytes");
    CHECK(c4fsk_tx_preamble_bytes(C4FSK_TX_MODE1, 0ul) == 48ul,
          "mode1 minimum preamble bytes");
    CHECK(c4fsk_tx_preamble_bytes(C4FSK_TX_MODE1, 300ul) == 720ul,
          "mode1 300ms preamble bytes");
    CHECK(c4fsk_tx_preamble_bits(C4FSK_TX_MODE3, 50ul) == 480ul,
          "mode3 preamble bits");
    CHECK(c4fsk_tx_preamble_bits(C4FSK_TX_MODE1, 50ul) == 960ul,
          "mode1 preamble bits");
    CHECK(c4fsk_tx_preamble_bytes(5u, 50ul) == 0ul, "bad mode preamble");

    n = (uint16_t)c4fsk_tx_pack_stream(stream_buf, sizeof(stream_buf),
                                       C4FSK_TX_MODE3, 50ul, wire, 4u);
    CHECK(n == 68u, "stream length %u", (unsigned)n);
    for (i = 0u; i < 60u; i++) {
        CHECK(stream_buf[i] == 0x77u, "preamble byte %u", (unsigned)i);
    }
    CHECK(stream_buf[60] == 0x5Du && stream_buf[61] == 0x57u &&
          stream_buf[62] == 0xDFu && stream_buf[63] == 0x7Fu,
          "sync bytes");
    CHECK(memcmp(&stream_buf[64], wire, 4u) == 0, "wire bytes");
    CHECK(c4fsk_tx_pack_stream(stream_buf, 67u, C4FSK_TX_MODE3, 50ul,
                               wire, 4u) == 0ul, "stream cap enforced");
    CHECK(c4fsk_tx_pack_stream(stream_buf, sizeof(stream_buf), 5u, 50ul,
                               wire, 4u) == 0ul, "invalid mode stream");
}

static void test_tx_reference_waveform(void)
{
    static const uint8_t stream[8] = {
        0x5Du, 0x57u, 0xDFu, 0x7Fu, 0x12u, 0x34u, 0x56u, 0x78u
    };
    static const int16_t m3_first[12] = {
        0, 1, 4, 9, 9, -4, -38, -93, -156, -205, -205, -128
    };
    static const int16_t m3_last[8] = { -13, -1, 3, 3, 1, 0, 0, 0 };
    static const int16_t m1_first[12] = {
        0, 0, 3, 11, 11, -12, -45, -45, 18, 102, 102, -32
    };
    static const int16_t m1_last[8] = { -15, -4, 4, 4, 1, 0, 0, 0 };
    c4fsk_tx_t tx;
    uint32_t n;
    uint32_t i;
    int16_t s;
    int16_t peak;
    uint8_t modes[2] = { C4FSK_TX_MODE3, C4FSK_TX_MODE1 };
    int m;

    for (m = 0; m < 2; m++) {
        uint8_t mode = modes[m];
        uint32_t want = (mode == C4FSK_TX_MODE3) ? 441ul : 249ul;
        const int16_t *first = (mode == C4FSK_TX_MODE3) ? m3_first
                                                        : m1_first;
        const int16_t *last = (mode == C4FSK_TX_MODE3) ? m3_last : m1_last;

        CHECK(c4fsk_tx_init(&tx, mode, stream, sizeof(stream)) ==
              C4FSK_TX_OK, "tx init mode %u", (unsigned)mode);
        CHECK(tx.total_samples == want, "tx total samples mode %u: %lu",
              (unsigned)mode, (unsigned long)tx.total_samples);
        n = 0ul;
        peak = 0;
        while (c4fsk_tx_next(&tx, &s) == 1) {
            int32_t v = s;
            if (v < 0) {
                v = -v;
            }
            if (v > peak) {
                peak = (int16_t)v;
            }
            tx_buf[n++] = s;
        }
        CHECK(n == want, "tx samples mode %u: %lu", (unsigned)mode,
              (unsigned long)n);
        CHECK(peak > 31000,
              "tx peak mode %u: %d", (unsigned)mode, (int)peak);
        for (i = 0ul; i < 12ul; i++) {
            int32_t diff = (int32_t)tx_buf[i] - (int32_t)first[i];
            if (diff < 0) {
                diff = -diff;
            }
            CHECK(diff <= 4, "tx first mode %u [%lu] = %d ref %d",
                  (unsigned)mode, (unsigned long)i, (int)tx_buf[i],
                  (int)first[i]);
        }
        for (i = 0ul; i < 8ul; i++) {
            int32_t diff = (int32_t)tx_buf[n - 8ul + i] - (int32_t)last[i];
            if (diff < 0) {
                diff = -diff;
            }
            CHECK(diff <= 4, "tx last mode %u [%lu] = %d ref %d",
                  (unsigned)mode, (unsigned long)i,
                  (int)tx_buf[n - 8ul + i], (int)last[i]);
        }
    }

    CHECK(c4fsk_tx_init(0, C4FSK_TX_MODE3, stream, 8u) == C4FSK_TX_ERR_ARG,
          "tx init null");
    CHECK(c4fsk_tx_init(&tx, C4FSK_TX_MODE3, 0, 8u) == C4FSK_TX_ERR_ARG,
          "tx init null stream");
    CHECK(c4fsk_tx_init(&tx, 5u, stream, 8u) == C4FSK_TX_ERR_MODE,
          "tx init bad mode");
    CHECK(c4fsk_tx_init(&tx, C4FSK_TX_MODE3, stream, 0u) ==
          C4FSK_TX_ERR_RANGE, "tx init zero bytes");
    CHECK(c4fsk_tx_init(&tx, C4FSK_TX_MODE3, max_stream_buf,
                        C4FSK_TX_MAX_STREAM) == C4FSK_TX_OK,
          "tx init max stream");
    CHECK(tx.total_samples ==
          (uint32_t)C4FSK_TX_MAX_STREAM * 4ul * 12ul + 57ul,
          "tx max stream samples");
    CHECK(c4fsk_tx_init(&tx, C4FSK_TX_MODE3, max_stream_buf,
                        C4FSK_TX_MAX_STREAM + 1u) == C4FSK_TX_ERR_RANGE,
          "tx init oversized stream");
    CHECK(c4fsk_tx_next(0, &s) == -1, "tx next null tx");
    CHECK(c4fsk_tx_init(&tx, C4FSK_TX_MODE3, stream, 8u) == C4FSK_TX_OK,
          "tx init valid");
    CHECK(c4fsk_tx_next(&tx, 0) == -1, "tx next null sample");
}

static void test_loopback_and_framing(void)
{
    uint8_t frame[IL2P_MAX_FRAME_BYTES];
    uint16_t flen = build_hello_frame(frame, sizeof(frame));
    uint8_t modes[2] = { C4FSK_TX_MODE3, C4FSK_TX_MODE1 };
    uint32_t delays[3] = { 0ul, 50ul, 200ul };
    int m;
    int d;

    CHECK(flen == 27u, "hello frame len %u", (unsigned)flen);
    for (m = 0; m < 2; m++) {
        uint8_t mode = modes[m];
        for (d = 0; d < 3; d++) {
            uint32_t n;
            rx_ctx_t ctx;
            c4fsk_rx_stats_t st;
            char tag[48];

            n = build_audio(mode, delays[d], frame, flen, tx_buf,
                            TEST_MAX_SAMPLES, 28800u, 2880u);
            CHECK(n > 0ul, "audio mod %u delay %lu", (unsigned)mode,
                  (unsigned long)delays[d]);
            feed_decode(mode, tx_buf, n, &ctx, &st);
            snprintf(tag, sizeof(tag), "loop mode %u delay %lu",
                     (unsigned)mode, (unsigned long)delays[d]);
            CHECK(ctx.count == 1u, "%s frame count %u", tag,
                  (unsigned)ctx.count);
            CHECK(ctx.count == 1u && ctx.lens[0] == flen &&
                  memcmp(ctx.frames[0], frame, flen) == 0,
                  "%s contents", tag);
            CHECK(st.frames == 1ul && st.rs_failures == 0ul &&
                  st.crc_failures == 0ul && st.format_failures == 0ul,
                  "%s counters", tag);
        }
    }
}

static void test_levels_dc_clock_noise(void)
{
    uint8_t frame[IL2P_MAX_FRAME_BYTES];
    uint16_t flen = build_hello_frame(frame, sizeof(frame));
    uint8_t modes[2] = { C4FSK_TX_MODE3, C4FSK_TX_MODE1 };
    int m;
    int i;

    for (m = 0; m < 2; m++) {
        uint8_t mode = modes[m];
        uint32_t n;
        rx_ctx_t ctx;
        c4fsk_rx_stats_t st;

        n = build_audio(mode, 50ul, frame, flen, tx_buf, TEST_MAX_SAMPLES,
                        28800u, 2880u);
        CHECK(n > 0ul, "base audio mode %u", (unsigned)mode);

        /* Attenuation from 0.05 to full scale, and DC offsets. */
        {
            static const int32_t gains[4] = { 50, 100, 500, 1000 };
            for (i = 0; i < 4; i++) {
                uint32_t k;

                for (k = 0ul; k < n; k++) {
                    work_buf[k] = clamp16(((int32_t)tx_buf[k] * gains[i]) /
                                          1000);
                }
                feed_decode(mode, work_buf, n, &ctx, &st);
                CHECK(ctx.count == 1u && st.frames == 1ul,
                      "gain mode %u %ld failed", (unsigned)mode,
                      (long)gains[i]);
            }
        }
        {
            static const int32_t dcs[2] = { 2000, -3000 };
            for (i = 0; i < 2; i++) {
                uint32_t k;

                for (k = 0ul; k < n; k++) {
                    work_buf[k] = clamp16((int32_t)tx_buf[k] + dcs[i]);
                }
                feed_decode(mode, work_buf, n, &ctx, &st);
                CHECK(ctx.count == 1u && st.frames == 1ul,
                      "dc mode %u %ld failed", (unsigned)mode, (long)dcs[i]);
            }
        }
        /* Sample-clock error. */
        {
            static const int32_t ppms[4] = { -1000, -500, 500, 1000 };
            for (i = 0; i < 4; i++) {
                uint32_t n2 = stretch(tx_buf, n, ppms[i], work_buf,
                                      TEST_MAX_SAMPLES);

                feed_decode(mode, work_buf, n2, &ctx, &st);
                CHECK(ctx.count == 1u && st.frames == 1ul,
                      "clock mode %u ppm %ld failed", (unsigned)mode,
                      (long)ppms[i]);
            }
        }
        /* Additive noise at 0.2 FS. */
        {
            uint32_t k;

            test_rng_state = 0x12345678ul + (uint32_t)mode;
            for (k = 0ul; k < n; k++) {
                int32_t v = ((int32_t)tx_buf[k] * 200) / 1000;

                v += test_noise_sample(500);
                work_buf[k] = clamp16(v);
            }
            feed_decode(mode, work_buf, n, &ctx, &st);
            CHECK(ctx.count == 1u && st.frames == 1ul,
                  "noise mode %u failed", (unsigned)mode);
        }
    }
}

static void test_long_frame_and_two_bursts(void)
{
    uint8_t frame[IL2P_MAX_FRAME_BYTES];
    uint8_t frame2[IL2P_MAX_FRAME_BYTES];
    uint16_t flen = build_info_frame(frame, 300u, 3u);
    uint16_t flen2 = build_hello_frame(frame2, sizeof(frame2));
    uint8_t modes[2] = { C4FSK_TX_MODE3, C4FSK_TX_MODE1 };
    int m;

    CHECK(flen == 316u, "long frame len %u", (unsigned)flen);
    for (m = 0; m < 2; m++) {
        uint8_t mode = modes[m];
        uint32_t n;
        uint32_t gap = 17280u; /* 300 ms */
        rx_ctx_t ctx;
        c4fsk_rx_stats_t st;

        n = build_audio(mode, 50ul, frame, flen, tx_buf, TEST_MAX_SAMPLES,
                        28800u, 2880u);
        CHECK(n > 0ul, "long audio mode %u", (unsigned)mode);
        feed_decode(mode, tx_buf, n, &ctx, &st);
        CHECK(ctx.count == 1u && ctx.lens[0] == flen &&
              memcmp(ctx.frames[0], frame, flen) == 0 && st.frames == 1ul,
              "long frame mode %u", (unsigned)mode);

        /* Two bursts with a 300 ms gap, same receiver instance. */
        {
            c4fsk_rx_t rx;
            uint32_t n3;

            n = build_audio(mode, 50ul, frame2, flen2, tx_buf,
                            TEST_MAX_SAMPLES, 14400u, 0u);
            n3 = build_audio(mode, 50ul, frame2, flen2,
                             tx_buf + n + gap, TEST_MAX_SAMPLES - n - gap,
                             0u, 2880u);
            CHECK(n > 0ul && n3 > 0ul, "two burst audio mode %u",
                  (unsigned)mode);
            memset(tx_buf + n, 0, (size_t)gap * sizeof(int16_t));
            memset(&ctx, 0, sizeof(ctx));
            CHECK(c4fsk_rx_init(&rx, mode, rx_cb, &ctx) == C4FSK_RX_OK,
                  "two burst init");
            c4fsk_rx_push_block(&rx, tx_buf, n + gap + n3);
            c4fsk_rx_get_stats(&rx, &st);
            CHECK(ctx.count == 2u && st.frames == 2ul,
                  "two bursts mode %u count %u", (unsigned)mode,
                  (unsigned)ctx.count);
            CHECK(ctx.count >= 2u && ctx.lens[0] == flen2 &&
                  ctx.lens[1] == flen2 &&
                  memcmp(ctx.frames[0], frame2, flen2) == 0 &&
                  memcmp(ctx.frames[1], frame2, flen2) == 0,
                  "two bursts contents mode %u", (unsigned)mode);
        }
    }
}

static void test_pdn_reference_fixtures(void)
{
    static const struct {
        uint8_t mode;
        const char *path;
        uint16_t samples;
    } fixtures[2] = {
        { C4FSK_RX_MODE3, "tests/fixtures/c4fsk_mode3_pdn_57k6.raw", 19161u },
        { C4FSK_RX_MODE1, "tests/fixtures/c4fsk_mode1_pdn_57k6.raw", 17961u }
    };
    uint8_t hello[64];
    uint16_t flen = build_hello_frame(hello, sizeof(hello));
    int i;

    for (i = 0; i < 2; i++) {
        FILE *f = fopen(fixtures[i].path, "rb");
        size_t got;
        rx_ctx_t ctx;
        c4fsk_rx_stats_t st;

        CHECK(f != NULL, "open %s", fixtures[i].path);
        if (f == NULL) {
            continue;
        }
        got = fread(tx_buf, sizeof(int16_t), fixtures[i].samples, f);
        fclose(f);
        CHECK(got == fixtures[i].samples, "%s samples %lu",
              fixtures[i].path, (unsigned long)got);
        if (got != fixtures[i].samples) {
            continue;
        }
        feed_decode(fixtures[i].mode, tx_buf, fixtures[i].samples, &ctx, &st);
        CHECK(ctx.count == 1u, "reference mode %u count %u",
              (unsigned)fixtures[i].mode, (unsigned)ctx.count);
        CHECK(ctx.count == 1u && ctx.lens[0] == flen &&
              memcmp(ctx.frames[0], hello, flen) == 0,
              "reference mode %u contents", (unsigned)fixtures[i].mode);
        CHECK(st.frames == 1ul && st.rs_failures == 0ul &&
              st.crc_failures == 0ul && st.format_failures == 0ul,
              "reference mode %u counters", (unsigned)fixtures[i].mode);
    }
}

static void test_api_and_reset(void)
{
    c4fsk_rx_t rx;
    c4fsk_rx_stats_t st;
    int16_t zero = 0;

    CHECK(c4fsk_rx_init(0, C4FSK_RX_MODE3, 0, 0) == C4FSK_RX_ERR_ARG,
          "rx init null");
    CHECK(c4fsk_rx_init(&rx, 5u, 0, 0) == C4FSK_RX_ERR_MODE,
          "rx init bad mode");
    CHECK(c4fsk_rx_push_sample(0, 0) == C4FSK_RX_ERR_ARG,
          "rx push null");
    c4fsk_rx_push_block(0, &zero, 1u);
    c4fsk_rx_reset(0);
    c4fsk_rx_get_stats(0, &st);
    c4fsk_rx_get_stats(&rx, 0);
    CHECK(c4fsk_rx_dcd(0) == 0u, "rx dcd null");
    CHECK(c4fsk_rx_init(&rx, C4FSK_RX_MODE3, 0, 0) == C4FSK_RX_OK,
          "rx init mode3");
    CHECK(c4fsk_rx_push_sample(&rx, 0) == C4FSK_RX_OK, "rx push mode3");
    c4fsk_rx_get_stats(&rx, &st);
    CHECK(st.samples == 1ul && st.frames == 0ul, "rx stats");
    c4fsk_rx_reset(&rx);
    c4fsk_rx_get_stats(&rx, &st);
    CHECK(st.samples == 0ul && st.frames == 0ul && st.symbols == 0ul,
          "rx reset clears");
    CHECK(sizeof(c4fsk_rx_t) <= 2048u, "rx state size %u",
          (unsigned)sizeof(c4fsk_rx_t));
    CHECK(c4fsk_rx_init(&rx, C4FSK_RX_MODE1, 0, 0) == C4FSK_RX_OK,
          "rx init mode1");
    CHECK(c4fsk_rx_push_sample(&rx, 0) == C4FSK_RX_OK, "rx push mode1");
}

int main(void)
{
    test_tx_parameters_and_stream();
    test_tx_reference_waveform();
    test_loopback_and_framing();
    test_levels_dc_clock_noise();
    test_long_frame_and_two_bursts();
    test_pdn_reference_fixtures();
    test_api_and_reset();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
