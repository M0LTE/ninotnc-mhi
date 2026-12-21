/* Host test suite for the portable modem stack. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "../firmware/src/modem/ax25.h"
#include "../firmware/src/modem/hdlc.h"
#include "../firmware/src/modem/kiss.h"
#include "../firmware/src/modem/afsk.h"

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

static double rng_uniform(void)
{
    return ((double)(rng_next() & 0xFFFFFFu) + 0.5) / 16777216.0;
}

static double rng_gauss(void)
{
    double u1 = rng_uniform();
    double u2 = rng_uniform();
    return sqrt(-2.0 * log(u1)) * cos(2.0 * M_PI * u2);
}

static void test_ax25(void)
{
    static const uint8_t text[] = "123456789";
    uint16_t fcs;
    uint8_t frame[128];
    uint16_t len;
    static const uint8_t hello_info[] = "hello world";
    static const uint8_t hello_no_fcs[] = {
        0x86, 0xA2, 0x40, 0x40, 0x40, 0x40, 0xE0,
        0x90, 0x8A, 0x98, 0x98, 0x9E, 0x40, 0x61,
        0x03, 0xF0
    };

    fcs = ax25_fcs(text, 9u);
    CHECK(fcs == 0x906Eu, "CRC-16/X.25 check value expected 0x906E, got 0x%04X", fcs);

    len = ax25_append_fcs(frame, 9u, sizeof(frame));
    CHECK(len == 11u, "append length");
    CHECK(ax25_check_frame(frame, len), "valid frame check");
    frame[3] ^= 0x01u;
    CHECK(!ax25_check_frame(frame, len), "corrupted frame must fail");
    frame[3] ^= 0x01u;

    len = ax25_build_hello(frame, sizeof(frame));
    CHECK(len == 29u, "hello frame length expected 29, got %u", len);
    CHECK(memcmp(frame, hello_no_fcs, sizeof(hello_no_fcs)) == 0, "hello header");
    CHECK(memcmp(frame + 16u, hello_info, sizeof(hello_info) - 1u) == 0, "hello info");
    CHECK(ax25_check_frame(frame, len), "hello FCS");

    /* Odd callsign padding and SSID encoding. */
    len = ax25_build_ui(frame, sizeof(frame), "A", 3u, "B2", 15u,
                        (const uint8_t *)"x", 1u);
    CHECK(len == 19u, "short UI length");
    CHECK(frame[0] == (uint8_t)('A' << 1), "dest char A");
    CHECK(frame[1] == (uint8_t)(' ' << 1), "dest padding");
    CHECK(frame[6] == (uint8_t)(0x60u | 0x80u | (3u << 1)), "dest SSID byte");
    CHECK(frame[7] == (uint8_t)('B' << 1), "src char B");
    CHECK(frame[13] == (uint8_t)(0x60u | (15u << 1) | 1u), "src SSID byte");
    CHECK(ax25_check_frame(frame, len), "short UI FCS");
}

static void test_kiss(void)
{
    uint8_t payload[300];
    uint8_t wire[700];
    uint16_t i;
    uint16_t wlen;

    for (i = 0; i < sizeof(payload); i++) {
        payload[i] = (uint8_t)(i * 37u);
    }
    payload[0] = KISS_FEND;
    payload[1] = KISS_FESC;
    payload[2] = 0x00u;

    wlen = kiss_encode(0x00u, payload, sizeof(payload), wire, sizeof(wire));
    CHECK(wlen > 0u, "kiss_encode");
    CHECK(wire[0] == KISS_FEND && wire[wlen - 1u] == KISS_FEND, "FEND boundaries");
    CHECK(wire[1] == 0x00u, "type byte");
    CHECK(wire[2] == KISS_FESC && wire[3] == KISS_TFEND, "FEND escape");
    CHECK(wire[4] == KISS_FESC && wire[5] == KISS_TFESC, "FESC escape");
    CHECK(kiss_encode(0x00u, payload, sizeof(payload), wire, 20u) == 0u,
          "kiss_encode must reject short buffer");
}

struct kiss_capture {
    uint8_t type;
    uint8_t payload[600];
    uint16_t len;
    int calls;
    int overflow;
};

static void kiss_capture_cb(void *ctx, uint8_t type, const uint8_t *payload,
                            uint16_t len)
{
    struct kiss_capture *cap = (struct kiss_capture *)ctx;
    cap->type = type;
    cap->len = len;
    if (len > sizeof(cap->payload)) {
        cap->overflow = 1;
        return;
    }
    memcpy(cap->payload, payload, len);
    cap->calls++;
}

static void test_kiss_stream(void)
{
    uint8_t payload[300];
    uint8_t wire[700];
    uint16_t i;
    uint16_t wlen;
    kiss_rx_t rx;
    struct kiss_capture cap;

    memset(&cap, 0, sizeof(cap));
    kiss_rx_init(&rx, kiss_capture_cb, &cap);

    for (i = 0; i < sizeof(payload); i++) {
        payload[i] = (uint8_t)(i * 37u + 5u);
    }
    payload[0] = KISS_FEND;
    payload[1] = KISS_FESC;
    payload[2] = 0x00u;
    payload[200] = KISS_FEND;
    payload[201] = KISS_FESC;

    wlen = kiss_encode(0x0Du, payload, sizeof(payload), wire, sizeof(wire));
    CHECK(wlen > 0u, "kiss_encode stream");

    /* Leading FENDs must not confuse it. */
    kiss_rx_byte(&rx, KISS_FEND);
    kiss_rx_byte(&rx, KISS_FEND);
    for (i = 0; i < wlen; i++) {
        kiss_rx_byte(&rx, wire[i]);
    }
    CHECK(cap.calls == 1, "one frame decoded");
    CHECK(cap.type == 0x0Du, "type preserved");
    CHECK(cap.len == sizeof(payload), "payload length preserved");
    CHECK(!cap.overflow && memcmp(cap.payload, payload, sizeof(payload)) == 0,
          "payload preserved through escaping");

    /* Invalid escape drops the frame up to the next FEND. */
    {
        uint8_t bad[] = {KISS_FEND, 0x00u, 0x41u, KISS_FESC, 0x11u, 0x42u, KISS_FEND,
                         KISS_FEND, 0x0Bu, 0x37u, KISS_FEND};
        for (i = 0; i < sizeof(bad); i++) {
            kiss_rx_byte(&rx, bad[i]);
        }
        CHECK(cap.calls == 2, "only good frame after invalid escape");
        CHECK(cap.type == 0x0Bu && cap.len == 1u && cap.payload[0] == 0x37u,
              "bootloader frame decoded");
    }

    /* Oversized frame is dropped, next frame works. */
    {
        uint8_t fend = KISS_FEND;
        uint16_t n;
        kiss_rx_byte(&rx, fend);
        kiss_rx_byte(&rx, 0x00u);
        for (n = 0; n < KISS_MAX_FRAME + 10u; n++) {
            kiss_rx_byte(&rx, 0x41u);
        }
        kiss_rx_byte(&rx, fend);
        CHECK(cap.calls == 2, "oversized frame dropped");
        kiss_rx_byte(&rx, fend);
        kiss_rx_byte(&rx, 0x0Bu);
        kiss_rx_byte(&rx, fend);
        CHECK(cap.calls == 3 && cap.type == 0x0Bu && cap.len == 0u,
              "empty-payload frame decoded after overflow");
    }
}

static void test_hdlc_codec(void)
{
    uint8_t frame[AX25_MAX_FRAME];
    uint8_t bits[HDLC_TX_BITS_CAP_BYTES];
    uint8_t out[AX25_MAX_FRAME];
    uint16_t nbits;
    uint16_t len;
    hdlc_rx_t rx;
    int trial;
    int got;
    uint16_t got_len = 0;
    uint16_t i;

    for (trial = 0; trial < 200; trial++) {
        uint16_t payload_len = (uint16_t)(1u + (rng_next() % 120u));
        for (i = 0; i < payload_len; i++) {
            uint8_t v = (uint8_t)rng_next();
            /* Stress stuffing patterns regularly. */
            if ((trial & 3) == 0 && (i % 5u) == 0u) {
                v = 0xFFu;
            }
            if ((trial & 3) == 1 && (i % 7u) == 0u) {
                v = 0x00u;
            }
            if ((trial & 3) == 2 && (i % 3u) == 0u) {
                v = 0x7Eu;
            }
            frame[i] = v;
        }
        len = ax25_append_fcs(frame, payload_len, sizeof(frame));
        CHECK(len == payload_len + 2u, "append fcs");
        nbits = (uint16_t)hdlc_encode(frame, len, bits, sizeof(bits), 4u, 2u);
        CHECK(nbits > 0u, "hdlc_encode trial %d", trial);
        hdlc_rx_init(&rx, out, sizeof(out));
        got = 0;
        for (i = 0; i < nbits; i++) {
            uint8_t b = (uint8_t)((bits[i >> 3] >> (i & 7u)) & 1u);
            if (hdlc_rx_bit(&rx, b)) {
                got = 1;
                got_len = rx.frame_len;
                break;
            }
        }
        CHECK(got, "hdlc frame decoded trial %d", trial);
        if (got) {
            CHECK(got_len == len, "hdlc decoded length trial %d (%u vs %u)",
                  trial, got_len, len);
            CHECK(memcmp(out, frame, len) == 0, "hdlc decoded bytes trial %d", trial);
        }
    }

    /* At capacity, the six speculative bits of a closing flag do not
     * belong to the data buffer. Wait for its zero to rule out abort. */
    memset(frame, 0xff, sizeof(frame));
    nbits = (uint16_t)hdlc_encode(frame, sizeof(frame), bits, sizeof(bits), 1u, 1u);
    for (trial = 0; trial < 3; trial++) {
        hdlc_rx_init(&rx, out, (uint16_t)(sizeof(out) - (trial == 1)));
        got = 0;
        for (i = 0; i < nbits; i++) {
            uint8_t b = (uint8_t)((bits[i >> 3] >> (i & 7u)) & 1u);
            if (trial == 2 && i == nbits - 1u) b = 1u;
            got += hdlc_rx_bit(&rx, b);
        }
        CHECK(got == (trial == 0), "HDLC capacity/abort trial %d", trial);
        if (got) {
            CHECK(rx.frame_len == sizeof(frame) && !memcmp(out, frame, sizeof(frame)),
                  "full HDLC buffer round trip");
        }
    }

    /* Back-to-back frames sharing one closing/opening flag. */
    {
        uint8_t f1[32];
        uint8_t f2[32];
        uint8_t out1[AX25_MAX_FRAME];
        uint8_t out2[AX25_MAX_FRAME];
        uint16_t l1;
        uint16_t l2;
        uint8_t bits2[HDLC_TX_BITS_CAP_BYTES];
        uint16_t n1, n2;
        uint16_t total;
        int got1 = 0;
        int got2 = 0;
        uint16_t len1 = 0;
        uint16_t len2 = 0;
        for (i = 0; i < 8u; i++) {
            f1[i] = (uint8_t)(0x10u + i);
            f2[i] = (uint8_t)(0x80u + i);
        }
        l1 = ax25_append_fcs(f1, 8u, sizeof(f1));
        l2 = ax25_append_fcs(f2, 8u, sizeof(f2));
        n1 = (uint16_t)hdlc_encode(f1, l1, bits, sizeof(bits), 1u, 1u);
        n2 = (uint16_t)hdlc_encode(f2, l2, bits2, sizeof(bits2), 1u, 1u);
        CHECK(n1 > 0u, "enc f1");
        CHECK(n2 > 0u, "enc f2");
        /* f1's stream ends with the shared flag; skip f2's leading flag. */
        total = (uint16_t)(n1 + n2 - 8u);
        hdlc_rx_init(&rx, out1, sizeof(out1));
        for (i = 0; i < total; i++) {
            uint8_t b;
            if (i < n1) {
                b = (uint8_t)((bits[i >> 3] >> (i & 7u)) & 1u);
            } else {
                uint16_t j = (uint16_t)(i - (uint16_t)(n1 - 8u));
                b = (uint8_t)((bits2[j >> 3] >> (j & 7u)) & 1u);
            }
            if (hdlc_rx_bit(&rx, b)) {
                if (!got1) {
                    got1 = 1;
                    len1 = rx.frame_len;
                    hdlc_rx_rebind(&rx, out2, sizeof(out2));
                } else {
                    got2 = 1;
                    len2 = rx.frame_len;
                }
            }
        }
        CHECK(got1 && len1 == l1 && memcmp(out1, f1, l1) == 0,
              "shared-flag frame 1");
        CHECK(got2 && len2 == l2 && memcmp(out2, f2, l2) == 0,
              "shared-flag frame 2 after rebind");
    }

    /* Capacity refusal. */
    {
        uint8_t tiny[4];
        memset(frame, 0xA5, sizeof(frame));
        CHECK(hdlc_encode(frame, 64u, tiny, sizeof(tiny), 1u, 1u) < 0,
              "hdlc_encode must refuse undersized output");
    }
}

/* Emit AFSK audio for an HDLC frame and run it through the demodulator.
 * If analog_ppm != 0, tone frequencies are scaled directly with sin() to
 * emulate a remote sample-clock error. Returns 1 when the original frame
 * is received intact. */
static int afsk_roundtrip(const uint8_t *frame, uint16_t frame_len,
                          double amplitude, double snr_db,
                          double freq_offset_hz, double analog_ppm,
                          double dc_offset)
{
    uint8_t bits[HDLC_TX_BITS_CAP_BYTES];
    uint16_t nbits = 0;
    uint32_t idle_bits = 40u;
    uint32_t total_bits;
    uint32_t nsamp;
    uint16_t *audio;
    uint32_t n;
    uint32_t bitpos;
    uint32_t prev_bitpos = 0xFFFFFFFFul;
    uint8_t tone = 1u;
    double sig_power = 0.0;
    double sig_rms;
    double noise_rms;
    afsk_mod_t mod;
    afsk_demod_t demod;
    double phase = 0.0;
    hdlc_rx_t rx;
    uint8_t out[AX25_MAX_FRAME];
    uint16_t i;
    int result = 0;

    nbits = (uint16_t)hdlc_encode(frame, frame_len, bits, sizeof(bits), 4u, 2u);
    if (nbits == 0u || (int16_t)nbits < 0) {
        return 0;
    }
    total_bits = idle_bits + (uint32_t)nbits + 12u;
    nsamp = total_bits * AFSK_SAMPLES_PER_BIT;
    audio = (uint16_t *)malloc((size_t)nsamp * sizeof(uint16_t));
    if (audio == 0) {
        return 0;
    }

    afsk_mod_init(&mod);
    for (n = 0; n < nsamp; n++) {
        double s;
        bitpos = n / AFSK_SAMPLES_PER_BIT;
        if (bitpos != prev_bitpos) {
            prev_bitpos = bitpos;
            if (bitpos >= idle_bits && bitpos < idle_bits + nbits) {
                uint32_t bi = bitpos - idle_bits;
                uint8_t data_bit = (uint8_t)((bits[bi >> 3] >> (bi & 7u)) & 1u);
                /* NRZI: 0 changes tone, 1 leaves it unchanged. */
                if (data_bit == 0u) {
                    tone ^= 1u;
                }
            }
        }
        if (freq_offset_hz == 0.0 && analog_ppm == 0.0) {
            s = (double)afsk_mod_sample(&mod, tone) * (amplitude / 127.0);
        } else {
            double fm = (AFSK_FREQ_MARK + freq_offset_hz) * (1.0 + analog_ppm * 1e-6);
            double fs = (AFSK_FREQ_SPACE + freq_offset_hz) * (1.0 + analog_ppm * 1e-6);
            phase += 2.0 * M_PI * (tone ? fm : fs) / (double)AFSK_SAMPLE_RATE;
            s = sin(phase) * amplitude;
        }
        sig_power += s * s;
        audio[n] = (uint16_t)((int)s + 2048);
    }

    sig_rms = sqrt(sig_power / (double)nsamp);
    noise_rms = (snr_db >= 90.0) ? 0.0 : sig_rms / pow(10.0, snr_db / 20.0);
    for (n = 0; n < nsamp; n++) {
        double v = (double)((int)audio[n] - 2048) + dc_offset;
        if (noise_rms > 0.0) {
            v += rng_gauss() * noise_rms;
        }
        v += 2048.0;
        if (v < 0.0) v = 0.0;
        if (v > 4095.0) v = 4095.0;
        audio[n] = (uint16_t)((int)(v + 0.5));
    }

    afsk_demod_init(&demod);
    hdlc_rx_init(&rx, out, sizeof(out));
    for (n = 0; n < nsamp; n++) {
        int8_t bit = afsk_demod_sample(&demod, (int16_t)audio[n]);
        if (bit >= 0) {
            if (hdlc_rx_bit(&rx, (uint8_t)bit)) {
                if (rx.frame_len == frame_len && !rx.overflow &&
                    memcmp(out, frame, frame_len) == 0) {
                    result = 1;
                    break;
                }
                /* False/partial frame: keep going. */
            }
        }
    }

    /* Keep the static phase local semantics sane across calls. */
    (void)i;
    free(audio);
    return result;
}

static int run_batch(const char *name, int trials, double amp, double snr_db,
                     double freq_off, double ppm, double dc_offset,
                     int min_ok)
{
    int ok = 0;
    int t;
    uint8_t frame[AX25_MAX_FRAME];
    uint16_t len;
    uint16_t i;

    for (t = 0; t < trials; t++) {
        uint16_t info_len = (uint16_t)(12u + (rng_next() % 70u));
        for (i = 0; i < info_len; i++) {
            frame[16u + i] = (uint8_t)rng_next();
        }
        len = ax25_build_ui(frame, sizeof(frame), "APRS", 0u, "N0CALL", 0u,
                            frame + 16u, info_len);
        if (len == 0u) {
            continue;
        }
        if (afsk_roundtrip(frame, len, amp, snr_db, freq_off, ppm,
                           dc_offset)) {
            ok++;
        }
    }
    CHECK(ok >= min_ok, "%s: %d/%d decoded (need >= %d)", name, ok, trials, min_ok);
    printf("  %-34s %3d/%3d\n", name, ok, trials);
    return ok;
}

static void test_afsk(void)
{
    uint8_t frame[AX25_MAX_FRAME];
    uint16_t len;

    printf("AFSK loopback batches:\n");
    /* Hello world frame, exact modulator. */
    len = ax25_build_hello(frame, sizeof(frame));
    CHECK(afsk_roundtrip(frame, len, 700.0, 99.0, 0.0, 0.0, 0.0),
          "hello frame clean loopback");

    run_batch("clean amp 1000", 40, 1000.0, 99.0, 0.0, 0.0, 0.0, 40);
    run_batch("clean amp 250", 30, 250.0, 99.0, 0.0, 0.0, 0.0, 30);
    run_batch("clean amp 1400", 20, 1400.0, 99.0, 0.0, 0.0, 0.0, 20);
    run_batch("SNR 10 dB amp 700", 40, 700.0, 10.0, 0.0, 0.0, 0.0, 40);
    run_batch("SNR 6 dB amp 700", 40, 700.0, 6.0, 0.0, 0.0, 0.0, 36);
    run_batch("offset +50 Hz amp 700", 20, 700.0, 20.0, 50.0, 0.0, 0.0, 20);
    run_batch("offset -50 Hz amp 700", 20, 700.0, 20.0, -50.0, 0.0, 0.0, 20);
    run_batch("clock +500 ppm", 20, 700.0, 20.0, 0.0, 500.0, 0.0, 20);
    run_batch("clock -500 ppm", 20, 700.0, 20.0, 0.0, -500.0, 0.0, 20);
    run_batch("DC offset +300", 20, 500.0, 25.0, 0.0, 0.0, 300.0, 20);
    run_batch("DC offset -300", 20, 500.0, 25.0, 0.0, 0.0, -300.0, 20);
}

int main(void)
{
    test_ax25();
    test_hdlc_codec();
    test_kiss();
    test_kiss_stream();
    test_afsk();

    printf("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
