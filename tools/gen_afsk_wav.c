/*
 * Generate a 57600 Hz 16-bit mono WAV using the portable fixed-point AFSK
 * transmitters for NinoTNC modes 7, 12 and 14.
 *
 * Usage:
 *   gen_afsk_wav <7|12|14> <hello|hexfile> <out.wav>
 *                [--txdelay-ms N] [--lead-ms N] [--tail-ms N]
 *
 * The hexfile contains the whole AX.25 frame without its 2-byte FCS, in hex.
 * Defaults: TXDELAY 50 ms, 500 ms lead-in silence, 20 ms silence tail.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "modem/afsk_tx.h"
#include "modem/ax25.h"
#include "modem/il2p.h"

static void put16(FILE *f, uint16_t v)
{
    fputc((int)(v & 0xFFu), f);
    fputc((int)((v >> 8) & 0xFFu), f);
}

static void put32(FILE *f, uint32_t v)
{
    put16(f, (uint16_t)(v & 0xFFFFu));
    put16(f, (uint16_t)(v >> 16));
}

static uint8_t hex_nibble(int c)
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
    return 0xFFu;
}

static int read_hex_file(const char *path, uint8_t *out, uint16_t cap,
                         uint16_t *out_len)
{
    FILE *f = fopen(path, "rb");
    uint16_t len = 0u;
    uint8_t hi = 0u;
    uint8_t have_hi = 0u;
    int c;

    if (f == 0) {
        return 0;
    }
    while ((c = fgetc(f)) != EOF) {
        uint8_t n;

        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            continue;
        }
        if (c == '#') {
            while ((c = fgetc(f)) != EOF && c != '\n') {
            }
            continue;
        }
        n = hex_nibble(c);
        if (n == 0xFFu) {
            fclose(f);
            return 0;
        }
        if (!have_hi) {
            hi = n;
            have_hi = 1u;
        } else {
            if (len >= cap) {
                fclose(f);
                return 0;
            }
            out[len++] = (uint8_t)((hi << 4) | n);
            have_hi = 0u;
        }
    }
    fclose(f);
    if (have_hi || len == 0u) {
        return 0;
    }
    *out_len = len;
    return 1;
}

static int parse_u32(const char *s, uint32_t *out)
{
    unsigned long v;
    char *end = 0;

    if (s == 0 || *s == '\0') {
        return 0;
    }
    v = strtoul(s, &end, 10);
    if (end == s || *end != '\0' || v > 0xFFFFFFFFul) {
        return 0;
    }
    *out = (uint32_t)v;
    return 1;
}

static uint16_t build_hello_no_fcs(uint8_t *out, uint16_t cap)
{
    uint16_t total = ax25_build_hello(out, cap);

    if (total < 18u || !ax25_check_frame(out, total)) {
        return 0u;
    }
    return (uint16_t)(total - 2u);
}

int main(int argc, char **argv)
{
    uint8_t frame[IL2P_MAX_FRAME_BYTES];
    uint8_t wire[IL2P_MAX_WIRE_BYTES];
    uint8_t bits[768];
    uint16_t frame_len;
    uint16_t wire_len = 0u;
    uint32_t txdelay_ms = 50ul;
    uint32_t lead_ms = 500ul;
    uint32_t tail_ms = 20ul;
    uint8_t mode;
    const char *src;
    const char *out_path;
    afsk_tx_t tx;
    FILE *f;
    uint32_t nbits;
    uint32_t lead_samples;
    uint32_t tail_samples;
    uint32_t total_samples;
    uint32_t total_bytes;
    uint32_t i;
    int16_t s;
    int argi;

    if (argc < 4) {
        fprintf(stderr,
                "usage: %s <7|12|14> <hello|hexfile> <out.wav> "
                "[--txdelay-ms N] [--lead-ms N] [--tail-ms N]\n", argv[0]);
        return 2;
    }
    if (strcmp(argv[1], "7") == 0) {
        mode = AFSK_TX_MODE7;
    } else if (strcmp(argv[1], "12") == 0) {
        mode = AFSK_TX_MODE12;
    } else if (strcmp(argv[1], "14") == 0) {
        mode = AFSK_TX_MODE14;
    } else {
        fprintf(stderr, "mode must be 7, 12 or 14\n");
        return 2;
    }
    src = argv[2];
    out_path = argv[3];
    for (argi = 4; argi < argc; argi++) {
        if (strcmp(argv[argi], "--txdelay-ms") == 0 && argi + 1 < argc) {
            if (!parse_u32(argv[++argi], &txdelay_ms)) {
                fprintf(stderr, "bad --txdelay-ms\n");
                return 2;
            }
        } else if (strcmp(argv[argi], "--lead-ms") == 0 && argi + 1 < argc) {
            if (!parse_u32(argv[++argi], &lead_ms)) {
                fprintf(stderr, "bad --lead-ms\n");
                return 2;
            }
        } else if (strcmp(argv[argi], "--tail-ms") == 0 && argi + 1 < argc) {
            if (!parse_u32(argv[++argi], &tail_ms)) {
                fprintf(stderr, "bad --tail-ms\n");
                return 2;
            }
        } else {
            fprintf(stderr, "unknown argument %s\n", argv[argi]);
            return 2;
        }
    }
    if (strcmp(src, "hello") == 0) {
        frame_len = build_hello_no_fcs(frame, sizeof(frame));
    } else if (!read_hex_file(src, frame, sizeof(frame), &frame_len)) {
        fprintf(stderr, "cannot read frame %s\n", src);
        return 1;
    }
    if (frame_len == 0u) {
        fprintf(stderr, "frame build failed\n");
        return 1;
    }
    if (mode == AFSK_TX_MODE12) {
        uint16_t flen = ax25_append_fcs(frame, frame_len, sizeof(frame));

        if (flen == 0u) {
            fprintf(stderr, "FCS append failed\n");
            return 1;
        }
        nbits = afsk_tx_pack_hdlc_bits(bits, sizeof(bits) * 8ul, mode,
                                       txdelay_ms, frame, flen);
    } else {
        if (il2p_encode_frame(frame, frame_len, wire, sizeof(wire),
                              &wire_len) != IL2P_OK) {
            fprintf(stderr, "IL2P encode failed\n");
            return 1;
        }
        nbits = afsk_tx_pack_il2p_bits(bits, sizeof(bits) * 8ul, mode,
                                       txdelay_ms, wire, wire_len);
    }
    if (nbits == 0ul || afsk_tx_init(&tx, mode, bits, nbits) != AFSK_TX_OK) {
        fprintf(stderr, "bit packing failed (preamble %lu ms)\n",
                (unsigned long)txdelay_ms);
        return 1;
    }
    lead_samples = lead_ms * 576ul / 10ul;
    tail_samples = tail_ms * 576ul / 10ul;
    total_samples = lead_samples + tx.total_samples + tail_samples;
    total_bytes = total_samples * 2ul;
    if (total_bytes > 0xFFFF0000ul) {
        fprintf(stderr, "output too large\n");
        return 1;
    }
    f = fopen(out_path, "wb");
    if (f == 0) {
        perror(out_path);
        return 1;
    }
    put32(f, 0x46464952ul);
    put32(f, 36ul + total_bytes);
    put32(f, 0x45564157ul);
    put32(f, 0x20746d66ul);
    put32(f, 16ul);
    put16(f, 1u);
    put16(f, 1u);
    put32(f, 57600ul);
    put32(f, 57600ul * 2ul);
    put16(f, 2u);
    put16(f, 16u);
    put32(f, 0x61746164ul);
    put32(f, total_bytes);
    for (i = 0ul; i < lead_samples; i++) {
        put16(f, 0u);
    }
    for (i = 0ul; i < tx.total_samples; i++) {
        if (afsk_tx_next(&tx, &s) != 1) {
            fprintf(stderr, "transmitter ended early\n");
            fclose(f);
            return 1;
        }
        put16(f, (uint16_t)s);
    }
    for (i = 0ul; i < tail_samples; i++) {
        put16(f, 0u);
    }
    fclose(f);
    return 0;
}
