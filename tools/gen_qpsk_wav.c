/*
 * Generate a 57600 Hz 16-bit mono WAV using the portable fixed-point PSK
 * transmit modulators (qpsk_tx.c for modes 5, 9 and 11; bpsk_tx.c for modes
 * 8 and 10).
 *
 * Usage:
 *   gen_qpsk_wav <5|8|9|10|11> <hello|q0aaa|hexfile> <out.wav>
 *                [--txdelay-ms N] [--rate 57600]
 *                [--lead-ms N] [--tail-ms N]
 *
 * The bit stream is all-zero preamble bits, sync word 0xF15E48 (MSB first),
 * then the IL2P+CRC wire bytes (Type 0 header, CRC trailer included). The
 * hexfile contains the whole AX.25 frame without its 2-byte FCS, in hex.
 * Defaults: TXDELAY 300 ms, 500 ms lead-in silence, 20 ms silence tail.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "modem/ax25.h"
#include "modem/bpsk_tx.h"
#include "modem/il2p.h"
#include "modem/qpsk_tx.h"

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

static void print_hex(const uint8_t *data, uint16_t len)
{
    uint16_t i;

    for (i = 0u; i < len; i++) {
        printf("%02X", data[i]);
    }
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

    if (f == NULL) {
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
    static const char text[] = "NinoTNC QPSK mode 5/9 fixed-point TX";
    uint16_t total;

    total = ax25_build_ui(out, cap, "TEST", 0u, "Q0AAA", 0u,
                          (const uint8_t *)text,
                          (uint16_t)(sizeof(text) - 1u));
    if (total < 18u || !ax25_check_frame(out, total)) {
        return 0u;
    }
    return (uint16_t)(total - 2u);
}

typedef union {
    qpsk_tx_t qpsk;
    bpsk_tx_t bpsk;
} tx_state;

static int mode_is_bpsk(uint8_t mode)
{
    return mode == BPSK_TX_MODE8 || mode == BPSK_TX_MODE10;
}

static uint32_t mode_preamble_bits(uint8_t mode, uint32_t txdelay_ms)
{
    if (mode_is_bpsk(mode)) {
        return bpsk_tx_preamble_bits(mode, txdelay_ms);
    }
    return qpsk_tx_preamble_bits(mode, txdelay_ms);
}

static uint32_t mode_pack_frame_bits(uint8_t *out, uint32_t cap_bits,
                                     uint8_t mode, uint32_t txdelay_ms,
                                     const uint8_t *wire, uint16_t wire_len)
{
    if (mode_is_bpsk(mode)) {
        return bpsk_tx_pack_frame_bits(out, cap_bits, mode, txdelay_ms,
                                       wire, wire_len);
    }
    return qpsk_tx_pack_frame_bits(out, cap_bits, mode, txdelay_ms, wire,
                                   wire_len);
}

static uint32_t mode_total_samples(uint8_t mode, uint32_t nbits)
{
    if (mode_is_bpsk(mode)) {
        return bpsk_tx_total_samples(mode, nbits);
    }
    return qpsk_tx_total_samples(mode, nbits);
}

static uint32_t mode_samples_per_symbol(uint8_t mode)
{
    if (mode_is_bpsk(mode)) {
        return bpsk_tx_samples_per_symbol(mode);
    }
    return qpsk_tx_samples_per_symbol(mode);
}

static int mode_init(tx_state *tx, uint8_t mode, const uint8_t *bits,
                     uint32_t nbits)
{
    if (mode_is_bpsk(mode)) {
        return bpsk_tx_init(&tx->bpsk, mode, bits, nbits);
    }
    return qpsk_tx_init(&tx->qpsk, mode, bits, nbits);
}

static int mode_next(tx_state *tx, uint8_t mode, int16_t *sample)
{
    if (mode_is_bpsk(mode)) {
        return bpsk_tx_next(&tx->bpsk, sample);
    }
    return qpsk_tx_next(&tx->qpsk, sample);
}

static void usage(const char *prog)
{
    fprintf(stderr,
            "usage: %s <5|8|9|10|11> <hello|q0aaa|hexfile> <out.wav> "
            "[--txdelay-ms N] [--rate 57600] [--lead-ms N] [--tail-ms N]\n",
            prog);
}

static int parse_u32(const char *s, uint32_t *out)
{
    unsigned long v;
    char *end = NULL;

    if (s == NULL || *s == '\0') {
        return 0;
    }
    v = strtoul(s, &end, 10);
    if (end == s || *end != '\0' || v > 0xFFFFFFFFul) {
        return 0;
    }
    *out = (uint32_t)v;
    return 1;
}

int main(int argc, char **argv)
{
    uint8_t frame[IL2P_MAX_FRAME_BYTES];
    uint8_t wire[IL2P_MAX_WIRE_BYTES];
    uint16_t frame_len = 0u;
    uint16_t wire_len = 0u;
    uint8_t mode;
    const char *src;
    const char *out_path;
    uint32_t txdelay_ms = 50ul;
    uint32_t rate = 57600ul;
    uint32_t lead_ms = 500ul;
    uint32_t tail_ms = 20ul;
    uint32_t preamble_bits;
    uint64_t total_bits;
    uint64_t bit_bytes;
    uint8_t *bits = NULL;
    uint64_t lead_samples;
    uint64_t audio_samples;
    uint64_t tail_samples;
    uint64_t total_samples;
    uint64_t data_bytes;
    tx_state tx;
    FILE *f;
    int i;
    uint32_t nsamp;
    uint32_t n;
    int16_t peak = 0;
    il2p_err_t err;

    if (argc < 4) {
        usage(argv[0]);
        return 2;
    }
    if (strcmp(argv[1], "5") == 0) {
        mode = QPSK_TX_MODE5;
    } else if (strcmp(argv[1], "8") == 0) {
        mode = BPSK_TX_MODE8;
    } else if (strcmp(argv[1], "9") == 0) {
        mode = QPSK_TX_MODE9;
    } else if (strcmp(argv[1], "10") == 0) {
        mode = BPSK_TX_MODE10;
    } else if (strcmp(argv[1], "11") == 0) {
        mode = QPSK_TX_MODE11;
    } else {
        fprintf(stderr, "mode must be 5, 8, 9, 10 or 11\n");
        return 2;
    }
    src = argv[2];
    out_path = argv[3];

    for (i = 4; i < argc; i++) {
        if (strcmp(argv[i], "--txdelay-ms") == 0 && i + 1 < argc) {
            if (!parse_u32(argv[++i], &txdelay_ms)) {
                fprintf(stderr, "bad --txdelay-ms value\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--rate") == 0 && i + 1 < argc) {
            if (!parse_u32(argv[++i], &rate) || rate != QPSK_TX_SAMPLE_RATE) {
                fprintf(stderr, "--rate must be %lu\n",
                        (unsigned long)QPSK_TX_SAMPLE_RATE);
                return 2;
            }
        } else if (strcmp(argv[i], "--lead-ms") == 0 && i + 1 < argc) {
            if (!parse_u32(argv[++i], &lead_ms)) {
                fprintf(stderr, "bad --lead-ms value\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--tail-ms") == 0 && i + 1 < argc) {
            if (!parse_u32(argv[++i], &tail_ms)) {
                fprintf(stderr, "bad --tail-ms value\n");
                return 2;
            }
        } else {
            usage(argv[0]);
            return 2;
        }
    }

    if (strcmp(src, "hello") == 0) {
        frame_len = build_hello_no_fcs(frame, sizeof(frame));
    } else if (strcmp(src, "q0aaa") == 0) {
        frame_len = build_q0aaa_no_fcs(frame, sizeof(frame));
    } else {
        if (!read_hex_file(src, frame, sizeof(frame), &frame_len)) {
            fprintf(stderr, "cannot read hex frame '%s' (or bad hex)\n", src);
            return 1;
        }
    }
    if (frame_len == 0u) {
        fprintf(stderr, "frame build failed\n");
        return 1;
    }

    err = il2p_encode_frame(frame, frame_len, wire, sizeof(wire), &wire_len);
    if (err != IL2P_OK) {
        fprintf(stderr, "il2p_encode_frame failed: %d\n", (int)err);
        return 1;
    }

    preamble_bits = mode_preamble_bits(mode, txdelay_ms);
    total_bits = (uint64_t)preamble_bits + 24ull + (uint64_t)wire_len * 8ull;
    bit_bytes = (total_bits + 7ull) >> 3;
    bits = (uint8_t *)malloc((size_t)bit_bytes);
    if (bits == NULL) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }
    if (mode_pack_frame_bits(bits, (uint32_t)total_bits, mode, txdelay_ms,
                             wire, wire_len) != (uint32_t)total_bits) {
        fprintf(stderr, "bit packing failed\n");
        free(bits);
        return 1;
    }

    audio_samples = mode_total_samples(mode, (uint32_t)total_bits);
    if (audio_samples == 0ul) {
        fprintf(stderr, "invalid sample count\n");
        free(bits);
        return 1;
    }
    lead_samples = ((uint64_t)lead_ms * QPSK_TX_SAMPLE_RATE) / 1000ull;
    tail_samples = ((uint64_t)tail_ms * QPSK_TX_SAMPLE_RATE) / 1000ull;
    total_samples = lead_samples + audio_samples + tail_samples;
    data_bytes = total_samples * 2ull;
    if (total_samples > 0x7FFFFF00ull || data_bytes > 0xFFFF0000ull) {
        fprintf(stderr, "output too large for WAV\n");
        free(bits);
        return 1;
    }

    if (mode_init(&tx, mode, bits, (uint32_t)total_bits) != QPSK_TX_OK) {
        fprintf(stderr, "modulator init failed\n");
        free(bits);
        return 1;
    }

    f = fopen(out_path, "wb");
    if (f == NULL) {
        perror(out_path);
        free(bits);
        return 1;
    }
    put32(f, 0x46464952ul); /* "RIFF" */
    put32(f, (uint32_t)(36ull + data_bytes));
    put32(f, 0x45564157ul); /* "WAVE" */
    put32(f, 0x20746d66ul); /* "fmt " */
    put32(f, 16ul);
    put16(f, 1u);           /* PCM */
    put16(f, 1u);           /* mono */
    put32(f, QPSK_TX_SAMPLE_RATE);
    put32(f, QPSK_TX_SAMPLE_RATE * 2ul);
    put16(f, 2u);           /* block align */
    put16(f, 16u);          /* bits per sample */
    put32(f, 0x61746164ul); /* "data" */
    put32(f, (uint32_t)data_bytes);

    for (n = 0ul; n < (uint32_t)lead_samples; n++) {
        put16(f, 0u);
    }
    nsamp = (uint32_t)audio_samples;
    for (n = 0ul; n < nsamp; n++) {
        int16_t s = 0;
        if (mode_next(&tx, mode, &s) != 1) {
            fprintf(stderr, "modulator ended early at sample %lu\n",
                    (unsigned long)n);
            fclose(f);
            free(bits);
            return 1;
        }
        if (s > peak) {
            peak = s;
        } else if (s < -peak) {
            peak = (int16_t)(-s);
        }
        put16(f, (uint16_t)s);
    }
    for (n = 0ul; n < (uint32_t)tail_samples; n++) {
        put16(f, 0u);
    }
    fclose(f);
    free(bits);

    printf("mode %u: %lu symbols/s, %lu samples/symbol, %lu Hz sample rate\n",
           (unsigned)mode,
           (unsigned long)(mode_samples_per_symbol(mode) == 192ul ? 300ul
                           : mode_samples_per_symbol(mode) == 48ul ? 1200ul
                           : mode_samples_per_symbol(mode) == 32ul ? 1800ul
                                                                   : 0ul),
           (unsigned long)mode_samples_per_symbol(mode),
           (unsigned long)QPSK_TX_SAMPLE_RATE);
    printf("ax25 frame (%u bytes): ", (unsigned)frame_len);
    print_hex(frame, frame_len);
    printf("\nil2p wire (%u bytes): ", (unsigned)wire_len);
    print_hex(wire, wire_len);
    printf("\npreamble %lu bits (TXDELAY %lu ms), total %lu bits = %lu symbols\n",
           (unsigned long)preamble_bits, (unsigned long)txdelay_ms,
           (unsigned long)total_bits, (unsigned long)(total_bits / 2ull));
    printf("audio %lu samples (%.3f s airtime), "
           "WAV %lu samples (%.3f s incl. %lu ms lead + %lu ms tail)\n",
           (unsigned long)audio_samples,
           (double)audio_samples / (double)QPSK_TX_SAMPLE_RATE,
           (unsigned long)total_samples,
           (double)total_samples / (double)QPSK_TX_SAMPLE_RATE,
           (unsigned long)lead_ms, (unsigned long)tail_ms);
    printf("peak %d (%.3f FS)\n", (int)peak, (double)peak / 32767.0);
    printf("wrote %s\n", out_path);
    return 0;
}
