/*
 * Generate a 57600 Hz 16-bit mono WAV using the portable fixed-point
 * C4FSK transmit modulator (firmware/src/modem/c4fsk_tx.c) for NinoTNC
 * mode 3 (9600 bit/s) or mode 1 (19200 bit/s).
 *
 * Usage:
 *   gen_c4fsk_wav <1|3> <hello|q0aaa|hexfile> <out.wav>
 *                 [--txdelay-ms N] [--lead-ms N] [--tail-ms N]
 *
 * The wire stream is empty-preamble 0x77 bytes, sync 5D 57 DF 7F and
 * IL2P+CRC wire bytes. Defaults: TXDELAY 50 ms, 500 ms lead, 20 ms tail.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "modem/ax25.h"
#include "modem/c4fsk_tx.h"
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
    if (c >= '0' && c <= '9') return (uint8_t)(c - '0');
    if (c >= 'a' && c <= 'f') return (uint8_t)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (uint8_t)(c - 'A' + 10);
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
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '#') {
            if (c == '#') {
                while ((c = fgetc(f)) != EOF && c != '\n') {
                }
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

static uint16_t build_q0aaa_no_fcs(uint8_t *out, uint16_t cap)
{
    static const char text[] = "NinoTNC C4FSK fixed-point TX";
    uint16_t total = ax25_build_ui(out, cap, "TEST", 0u, "Q0AAA", 0u,
                                   (const uint8_t *)text,
                                   (uint16_t)(sizeof(text) - 1u));
    if (total < 18u || !ax25_check_frame(out, total)) {
        return 0u;
    }
    return (uint16_t)(total - 2u);
}

int main(int argc, char **argv)
{
    uint8_t frame[IL2P_MAX_FRAME_BYTES];
    uint8_t wire[IL2P_MAX_WIRE_BYTES];
    uint8_t stream[C4FSK_TX_MAX_STREAM];
    uint16_t frame_len;
    uint16_t wire_len;
    uint16_t stream_len;
    uint32_t txdelay_ms = 50ul;
    uint32_t lead_ms = 500ul;
    uint32_t tail_ms = 20ul;
    uint8_t mode;
    const char *src;
    const char *out_path;
    c4fsk_tx_t tx;
    FILE *f;
    uint32_t lead_samples, tail_samples, total_samples, total_bytes;
    uint32_t i;
    int16_t s;
    int16_t peak = 0;
    int argi;
    il2p_err_t err;

    if (argc < 4) {
        fprintf(stderr,
                "usage: %s <1|3> <hello|q0aaa|hexfile> <out.wav> "
                "[--txdelay-ms N] [--lead-ms N] [--tail-ms N]\n", argv[0]);
        return 2;
    }
    if (strcmp(argv[1], "3") == 0) {
        mode = C4FSK_TX_MODE3;
    } else if (strcmp(argv[1], "1") == 0) {
        mode = C4FSK_TX_MODE1;
    } else {
        fprintf(stderr, "mode must be 1 or 3\n");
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
    } else if (strcmp(src, "q0aaa") == 0) {
        frame_len = build_q0aaa_no_fcs(frame, sizeof(frame));
    } else if (!read_hex_file(src, frame, sizeof(frame), &frame_len)) {
        fprintf(stderr, "cannot read frame %s\n", src);
        return 1;
    }
    if (frame_len == 0u) {
        fprintf(stderr, "frame build failed\n");
        return 1;
    }
    err = il2p_encode_frame(frame, frame_len, wire, sizeof(wire), &wire_len);
    if (err != IL2P_OK) {
        fprintf(stderr, "il2p encode failed: %d\n", (int)err);
        return 1;
    }
    stream_len = (uint16_t)c4fsk_tx_pack_stream(stream, sizeof(stream), mode,
                                                txdelay_ms, wire, wire_len);
    if (stream_len == 0u ||
        c4fsk_tx_init(&tx, mode, stream, stream_len) != C4FSK_TX_OK) {
        fprintf(stderr, "stream packing failed (preamble %u bytes)\n",
                (unsigned)c4fsk_tx_preamble_bytes(mode, txdelay_ms));
        return 1;
    }
    lead_samples = lead_ms * 57600ul / 1000ul;
    tail_samples = tail_ms * 57600ul / 1000ul;
    total_samples = lead_samples + tx.total_samples + tail_samples;
    total_bytes = total_samples * 2ul;
    if (total_samples > 0x7FFFFF00ul || total_bytes > 0xFFFF0000ul) {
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
        if (c4fsk_tx_next(&tx, &s) != 1) {
            fprintf(stderr, "modulator ended early\n");
            fclose(f);
            return 1;
        }
        if (s > peak) {
            peak = s;
        } else if (s < -peak) {
            peak = (int16_t)(-s);
        }
        put16(f, (uint16_t)s);
    }
    for (i = 0ul; i < tail_samples; i++) {
        put16(f, 0u);
    }
    fclose(f);
    printf("mode %u: %u bit/s, %u symbols/s, %u samples/symbol, %lu Hz sample rate\n",
           (unsigned)mode, (unsigned)((mode == 3u) ? 9600u : 19200u),
           (unsigned)((mode == 3u) ? 4800u : 9600u),
           (unsigned)c4fsk_tx_sps(mode), (unsigned long)C4FSK_TX_SAMPLE_RATE);
    printf("stream %u bytes, %u symbols, preamble %u bytes (%u bits), "
           "TXDELAY %lu ms\n",
           (unsigned)stream_len, (unsigned)tx.total_symbols,
           (unsigned)c4fsk_tx_preamble_bytes(mode, txdelay_ms),
           (unsigned)c4fsk_tx_preamble_bits(mode, txdelay_ms),
           (unsigned long)txdelay_ms);
    printf("audio %lu samples (%.3f s), peak %d (%.3f FS)\n",
           (unsigned long)tx.total_samples,
           (double)tx.total_samples / (double)C4FSK_TX_SAMPLE_RATE,
           (int)peak, (double)peak / 32767.0);
    printf("wrote %s\n", out_path);
    return 0;
}
