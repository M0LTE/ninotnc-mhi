/*
 * Host decoder for the portable fixed-point AFSK receiver.
 *
 * Usage:
 *   afsk_rx_decode <7|12|14> <pcm.raw> [--quiet]
 *
 * <pcm.raw> is 16-bit little-endian mono PCM at 57600 Hz. Decoded AX.25
 * frames (without FCS) are printed as hex and printable text, followed by
 * summary counters.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "modem/afsk_rx.h"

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

int main(int argc, char **argv)
{
    const char *path;
    uint8_t mode;
    FILE *f;
    afsk_rx_t rx;
    decode_ctx_t ctx;
    int16_t buf[1024];
    size_t got;
    afsk_rx_stats_t st;
    int quiet = 0;
    int i;

    if (argc < 3) {
        fprintf(stderr,
                "usage: %s <7|12|14> <pcm.raw> [--quiet]\n", argv[0]);
        return 2;
    }
    if (strcmp(argv[1], "7") == 0) {
        mode = AFSK_RX_MODE7;
    } else if (strcmp(argv[1], "12") == 0) {
        mode = AFSK_RX_MODE12;
    } else if (strcmp(argv[1], "14") == 0) {
        mode = AFSK_RX_MODE14;
    } else {
        fprintf(stderr, "bad mode '%s': use 7, 12 or 14\n", argv[1]);
        return 2;
    }
    path = argv[2];
    for (i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--quiet") == 0) {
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
    if (f == 0) {
        fprintf(stderr, "cannot open '%s'\n", path);
        return 2;
    }
    ctx.frame_no = 0u;
    if (afsk_rx_init(&rx, mode, print_frame, &ctx) != AFSK_RX_OK) {
        fprintf(stderr, "afsk_rx_init failed\n");
        fclose(f);
        return 2;
    }
    while ((got = fread(buf, sizeof(int16_t), sizeof(buf) / sizeof(buf[0]),
                        f)) > 0u) {
        afsk_rx_push_block(&rx, buf, (uint32_t)got);
    }
    fclose(f);
    afsk_rx_get_stats(&rx, &st);
    printf("mode %u samples %lu symbols %lu frames %lu "
           "rs_fail %lu crc_fail %lu fmt_fail %lu dcd %u energy %u\n",
           (unsigned)mode, (unsigned long)st.samples,
           (unsigned long)st.symbols, (unsigned long)st.frames,
           (unsigned long)st.rs_failures, (unsigned long)st.crc_failures,
           (unsigned long)st.format_failures, (unsigned)st.dcd,
           (unsigned)st.energy_busy);
    return 0;
}
