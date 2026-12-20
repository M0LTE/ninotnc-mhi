/*
 * Host decoder for the portable fixed-point PSK receiver.
 *
 * Usage:
 *   qpsk_rx_decode <5|8|9|10|11> <pcm.raw> [--offset-hz X]
 *
 * <pcm.raw> is 16-bit little-endian mono PCM at 57600 Hz. Optional
 * --offset-hz X mixes the input audio up by X Hz before decoding (simulates
 * a transmitter above the nominal carrier; negative shifts down). Decoded
 * AX.25 frames (without FCS) are printed as hex and printable text, then
 * summary counters and the tracked carrier offset in Hz.
 *
 * Build:
 *   gcc -O2 -Wall -Wextra -std=c99 -Ifirmware/src -o qpsk_rx_decode \
 *       tools/qpsk_rx_decode.c firmware/src/modem/qpsk_rx.c \
 *       firmware/src/modem/il2p.c firmware/src/modem/ax25.c -lm
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "modem/il2p.h"
#include "modem/qpsk_rx.h"

typedef struct {
    unsigned frame_no;
} decode_ctx_t;

static void print_frame(void *user, const uint8_t *frame, uint16_t len)
{
    decode_ctx_t *ctx = (decode_ctx_t *)user;
    uint16_t i;

    ctx->frame_no++;
    printf("frame %u len %u hex ", ctx->frame_no, (unsigned)len);
    for (i = 0u; i < len; i++) {
        printf("%02X", frame[i]);
    }
    printf(" text ");
    for (i = 0u; i < len; i++) {
        uint8_t c = frame[i];
        putchar((c >= 0x20u && c <= 0x7Eu) ? (int)c : '.');
    }
    putchar('\n');
}

#define SHIFT_FIR_LEN 63
#define SHIFT_FIR_HALF 31

/* Analytic (Hilbert) frequency shifter state for --offset-hz. A 63-tap
 * windowed Hilbert FIR converts the real input to analytic form; multiplying
 * by exp(j*2*pi*shift*t) and taking the real part moves the spectrum up by
 * shift Hz without creating a mirror image. */
typedef struct {
    double h[SHIFT_FIR_LEN];
    double hist[SHIFT_FIR_LEN];
    int head;
    double phase;
    double step;
} shifter_t;

static void shifter_init(shifter_t *sh, double shift_hz)
{
    int k;

    for (k = 0; k < SHIFT_FIR_LEN; k++) {
        int m = k - SHIFT_FIR_HALF;
        double w = 0.5 - 0.5 * cos(2.0 * 3.14159265358979323846 * k /
                                   (double)(SHIFT_FIR_LEN - 1));

        sh->h[k] = ((m & 1) != 0) ? (2.0 / (3.14159265358979323846 * (double)m)) * w : 0.0;
        sh->hist[k] = 0.0;
    }
    sh->head = 0;
    sh->phase = 0.0;
    sh->step = 2.0 * 3.14159265358979323846 * shift_hz / 57600.0;
}

static int16_t shifter_process(shifter_t *sh, int16_t sample)
{
    double hilb = 0.0;
    double center;
    double v;
    long q;
    int k;

    sh->head++;
    if (sh->head >= SHIFT_FIR_LEN) {
        sh->head = 0;
    }
    sh->hist[sh->head] = (double)sample;
    for (k = 0; k < SHIFT_FIR_LEN; k++) {
        int idx = sh->head - k;

        if (idx < 0) {
            idx += SHIFT_FIR_LEN;
        }
        hilb += sh->h[k] * sh->hist[idx];
    }
    center = sh->hist[(sh->head - SHIFT_FIR_HALF + SHIFT_FIR_LEN) %
                      SHIFT_FIR_LEN];
    v = center * cos(sh->phase) - hilb * sin(sh->phase);
    sh->phase += sh->step;
    if (sh->phase > 2.0 * 3.14159265358979323846) {
        sh->phase -= 2.0 * 3.14159265358979323846;
    }
    q = lround(v);
    if (q > 32767) {
        q = 32767;
    } else if (q < -32768) {
        q = -32768;
    }
    return (int16_t)q;
}

int main(int argc, char **argv)
{
    const char *path;
    double shift_hz = 0.0;
    uint8_t mode;
    FILE *f;
    qpsk_rx_t rx;
    decode_ctx_t ctx;
    int16_t buf[1024];
    size_t got;
    shifter_t shifter;
    int use_shifter = 0;
    qpsk_rx_stats_t st;
    int quiet = 0;
    int i;

    if (argc < 3) {
        fprintf(stderr, "usage: %s <5|8|9|10|11> <pcm.raw> [--offset-hz X]\n",
                argv[0]);
        return 2;
    }
    if (strcmp(argv[1], "9") == 0) {
        mode = QPSK_RX_MODE9;
    } else if (strcmp(argv[1], "5") == 0) {
        mode = QPSK_RX_MODE5;
    } else if (strcmp(argv[1], "11") == 0) {
        mode = QPSK_RX_MODE11;
    } else if (strcmp(argv[1], "8") == 0) {
        mode = QPSK_RX_MODE8;
    } else if (strcmp(argv[1], "10") == 0) {
        mode = QPSK_RX_MODE10;
    } else {
        fprintf(stderr, "bad mode '%s': use 5, 8, 9, 10 or 11\n", argv[1]);
        return 2;
    }
    path = argv[2];
    for (i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--offset-hz") == 0 && i + 1 < argc) {
            shift_hz = atof(argv[++i]);
        } else if (strcmp(argv[i], "--quiet") == 0) {
            quiet = 1;
        } else {
            fprintf(stderr, "unknown argument '%s'\n", argv[i]);
            return 2;
        }
    }
    if (quiet) {
        setvbuf(stdout, NULL, _IONBF, 0);
    }

    f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "cannot open '%s'\n", path);
        return 2;
    }
    ctx.frame_no = 0u;
    if (qpsk_rx_init(&rx, mode, print_frame, &ctx) != QPSK_RX_OK) {
        fprintf(stderr, "qpsk_rx_init failed\n");
        fclose(f);
        return 2;
    }
    if (shift_hz != 0.0) {
        shifter_init(&shifter, shift_hz);
        use_shifter = 1;
    }
    while ((got = fread(buf, sizeof(int16_t), sizeof(buf) / sizeof(buf[0]),
                        f)) > 0u) {
        size_t n;
        for (n = 0u; n < got; n++) {
            int16_t s = buf[n];
            if (use_shifter) {
                s = shifter_process(&shifter, s);
            }
            (void)qpsk_rx_push_sample(&rx, s);
        }
    }
    fclose(f);
    qpsk_rx_get_stats(&rx, &st);
    printf("mode %u samples %lu symbols %lu frames %lu "
           "rs_fail %lu crc_fail %lu fmt_fail %lu "
           "offset_hz %.2f quality %ld dcd %u\n",
           (unsigned)mode, (unsigned long)st.samples,
           (unsigned long)st.symbols, (unsigned long)st.frames,
           (unsigned long)st.rs_failures, (unsigned long)st.crc_failures,
           (unsigned long)st.format_failures,
           (double)st.freq_offset_centihz / 100.0, (long)st.quality_q15,
           (unsigned)st.dcd);
    return 0;
}
