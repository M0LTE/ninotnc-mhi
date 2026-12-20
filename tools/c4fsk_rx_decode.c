/*
 * Host decoder for the portable fixed-point C4FSK receiver.
 *
 * Usage:
 *   c4fsk_rx_decode <1|3> <pcm.raw>
 *
 * <pcm.raw> is 16-bit little-endian mono PCM at 57600 Hz. Decoded AX.25
 * frames (without FCS) are printed as hex and printable text, then
 * summary counters.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#include "modem/c4fsk_rx.h"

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
    uint8_t mode;
    FILE *f;
    c4fsk_rx_t rx;
    decode_ctx_t ctx;
    int16_t buf[1024];
    size_t got;
    c4fsk_rx_stats_t st;

    if (argc != 3) {
        fprintf(stderr, "usage: %s <1|3> <pcm.raw>\n", argv[0]);
        return 2;
    }
    if (argv[1][0] == '3') {
        mode = C4FSK_RX_MODE3;
    } else if (argv[1][0] == '1') {
        mode = C4FSK_RX_MODE1;
    } else {
        fprintf(stderr, "bad mode '%s': use 1 or 3\n", argv[1]);
        return 2;
    }
    f = fopen(argv[2], "rb");
    if (f == 0) {
        fprintf(stderr, "cannot open %s\n", argv[2]);
        return 2;
    }
    ctx.frame_no = 0u;
    if (c4fsk_rx_init(&rx, mode, print_frame, &ctx) != C4FSK_RX_OK) {
        fprintf(stderr, "receiver init failed\n");
        fclose(f);
        return 2;
    }
    while ((got = fread(buf, sizeof(int16_t), sizeof(buf) / sizeof(buf[0]),
                        f)) > 0u) {
        c4fsk_rx_push_block(&rx, buf, (uint32_t)got);
    }
    fclose(f);
    c4fsk_rx_get_stats(&rx, &st);
    printf("mode %u samples %lu symbols %lu frames %lu "
           "rs_fail %lu crc_fail %lu fmt_fail %lu energy %u dcd %u\n",
           (unsigned)mode, (unsigned long)st.samples,
           (unsigned long)st.symbols, (unsigned long)st.frames,
           (unsigned long)st.rs_failures, (unsigned long)st.crc_failures,
           (unsigned long)st.format_failures, (unsigned)st.energy_busy,
           (unsigned)st.dcd);
    return 0;
}
