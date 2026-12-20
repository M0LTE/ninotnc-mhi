/*
 * Generate a 57600 Hz 16-bit mono WAV of the built-in hello-world frame,
 * using the exact portable modem code that runs in the firmware (16
 * preamble flags, bit stuffing, CRC-16/X.25, NRZI, 48 samples per bit,
 * 16-bit sine table at full scale scaled to -16000..16000).
 *
 * Usage: gen_hello_wav hello-world.wav
 * Decode with e.g.: direwolf's `atest -B 1200 hello-world.wav`
 * Expected: HELLO>CQ:hello world
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#include "modem/ax25.h"
#include "modem/hdlc.h"
#include "modem/afsk.h"

static void put16(FILE *f, uint16_t v)
{
    fputc(v & 0xFF, f);
    fputc((v >> 8) & 0xFF, f);
}

static void put32(FILE *f, uint32_t v)
{
    put16(f, (uint16_t)(v & 0xFFFFu));
    put16(f, (uint16_t)(v >> 16));
}

int main(int argc, char **argv)
{
    uint8_t frame[64];
    uint8_t bits[HDLC_TX_BITS_CAP_BYTES];
    uint16_t flen;
    int16_t nbits;
    uint32_t idle_bits = 100u;
    uint32_t total_bits;
    uint32_t nsamp;
    uint32_t n;
    uint32_t prev_bitpos = 0xFFFFFFFFul;
    uint8_t tone = 1u;
    afsk_mod_t mod;
    FILE *f;

    if (argc != 2) {
        fprintf(stderr, "usage: %s out.wav\n", argv[0]);
        return 2;
    }
    flen = ax25_build_hello(frame, sizeof(frame));
    nbits = hdlc_encode(frame, flen, bits, sizeof(bits), 16u, 2u);
    if (flen == 0u || nbits <= 0) {
        fprintf(stderr, "frame encoding failed\n");
        return 1;
    }
    total_bits = idle_bits + (uint32_t)nbits + 20u;
    nsamp = total_bits * AFSK_SAMPLES_PER_BIT;

    f = fopen(argv[1], "wb");
    if (f == NULL) {
        perror(argv[1]);
        return 1;
    }
    /* Canonical 44-byte RIFF/WAVE header, 16-bit mono. */
    put32(f, 0x46464952ul); /* "RIFF" */
    put32(f, 36ul + nsamp * 2ul);
    put32(f, 0x45564157ul); /* "WAVE" */
    put32(f, 0x20746d66ul); /* "fmt " */
    put32(f, 16ul);
    put16(f, 1u);           /* PCM */
    put16(f, 1u);           /* mono */
    put32(f, AFSK_SAMPLE_RATE);
    put32(f, AFSK_SAMPLE_RATE * 2ul);
    put16(f, 2u);           /* block align */
    put16(f, 16u);          /* bits per sample */
    put32(f, 0x61746164ul); /* "data" */
    put32(f, nsamp * 2ul);

    afsk_mod_init(&mod);
    for (n = 0; n < nsamp; n++) {
        uint32_t bitpos = n / AFSK_SAMPLES_PER_BIT;
        if (bitpos != prev_bitpos) {
            prev_bitpos = bitpos;
            if (bitpos >= idle_bits && bitpos < idle_bits + (uint32_t)nbits) {
                uint32_t bi = bitpos - idle_bits;
                uint8_t b = (uint8_t)((bits[bi >> 3] >> (bi & 7u)) & 1u);
                if (b == 0u) {
                    tone ^= 1u;
                }
            }
        }
        {
            int8_t s = afsk_mod_sample(&mod, tone);
            int16_t v = (int16_t)((int16_t)s * 160);
            put16(f, (uint16_t)v);
        }
    }
    fclose(f);
    printf("wrote %s: %lu samples at %u Hz (%.3f s)\n", argv[1],
           (unsigned long)nsamp, AFSK_SAMPLE_RATE,
           (double)nsamp / (double)AFSK_SAMPLE_RATE);
    return 0;
}
