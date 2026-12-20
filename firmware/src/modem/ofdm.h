/*
 * Fixed-format non-adaptive OFDM-FM prototype for a low-band FM channel.
 *
 * This is the first host-side fixed-point slice of the reduced OFDM-FM
 * subset: a 12 kHz real baseband (equivalent to the low 1.5 kHz band of a
 * 48 kHz / 2048-point system, because the same 2112/48000 s symbol is 528
 * samples at 12 kHz and the 512-point transform has the same 23.4375 Hz
 * carrier spacing). The 56 carriers are bins 9..64 (211..1500 Hz), the
 * cyclic prefix is 16 samples, and each symbol is 44 ms (528 samples).
 *
 * The framing is deliberately fixed and non-adaptive:
 *   two known BPSK training symbols, two repeated 7-byte header symbols
 *   (version, format 0, IL2P wire length, CRC-16/X.25 and a fixed tag),
 *   then payload symbols carrying the bytes of an IL2P+CRC Type 0 frame.
 * The IL2P payload is an opaque host frame:
 *   u8 protocol, u8 to_len, to[], u8 from_len, from[], u16 datagram_len,
 *   datagram[].
 * There is no AX.25 parsing and no adaptive format choice. A later format
 * table can add more formats and reports without changing the host frame.
 *
 * No dynamic allocation and no floating point. The host tests link this
 * portable C with the existing IL2P codec; future firmware integration can
 * stream the same symbol engine at the 57.6 kHz board rate.
 */
#ifndef HELLO_OFDM_H
#define HELLO_OFDM_H

#include <stdint.h>

#define OFDM_SAMPLE_RATE_HZ 12000ul
#define OFDM_FFT_SIZE 512u
#define OFDM_CP_SAMPLES 16u
#define OFDM_SYMBOL_SAMPLES (OFDM_FFT_SIZE + OFDM_CP_SAMPLES)
#define OFDM_FIRST_BIN 9u
#define OFDM_CARRIERS 56u
#define OFDM_BITS_PER_SYMBOL OFDM_CARRIERS
#define OFDM_TRAINING_SYMBOLS 2u
#define OFDM_HEADER_SYMBOLS 2u
#define OFDM_HEADER_BYTES 7u
#define OFDM_MAX_HOST_FRAME 512u
#define OFDM_MAX_RAW_WIRE 640u

/* Encodes a host frame into a complete burst of 12 kHz int16 samples.
 * out must have room for ofdm_burst_samples() samples; cap is in samples.
 * Returns 0 on success, negative on error. */
int ofdm_encode_burst(const uint8_t *protocol,
                      const uint8_t *to, uint8_t to_len,
                      const uint8_t *from, uint8_t from_len,
                      const uint8_t *datagram, uint16_t datagram_len,
                      int16_t *out, uint32_t cap, uint32_t *out_samples);

/* Attempts to find and decode one burst in a block of 12 kHz samples.
 * Returns 0 on success and fills the caller's fields; negative otherwise.
 * Output buffers receive copied bytes; *datagram_len is in/out capacity. */
int ofdm_decode_burst(const int16_t *samples, uint32_t sample_count,
                      uint8_t *protocol,
                      uint8_t *to, uint8_t to_cap, uint8_t *to_len,
                      uint8_t *from, uint8_t from_cap, uint8_t *from_len,
                      uint8_t *datagram, uint16_t *datagram_len);

/* Prepares the IL2P wire bytes and repeated 7-byte header for a host frame.
 * Returns 0 on success. */
int ofdm_prepare_host_frame(const uint8_t *protocol,
                            const uint8_t *to, uint8_t to_len,
                            const uint8_t *from, uint8_t from_len,
                            const uint8_t *datagram, uint16_t datagram_len,
                            uint8_t header[OFDM_HEADER_BYTES],
                            uint8_t *wire_out, uint16_t wire_cap,
                            uint16_t *wire_len);

/* Number of payload symbols for an IL2P wire length, or 0 if invalid. */
uint16_t ofdm_payload_symbols(uint16_t wire_bytes);

/* Packs one payload symbol's 56 bits from the wire bytes into 7 bytes. */
void ofdm_make_payload_symbol(const uint8_t *wire, uint16_t wire_len,
                              uint16_t symbol_index,
                              uint8_t bits[OFDM_HEADER_BYTES]);

/* Streaming single-hypothesis receiver fed 12 kHz int16 samples. */
typedef void (*ofdm_rx_frame_cb_t)(void *user,
                                   uint8_t protocol,
                                   const uint8_t *to, uint8_t to_len,
                                   const uint8_t *from, uint8_t from_len,
                                   const uint8_t *datagram, uint16_t datagram_len);

typedef struct {
    ofdm_rx_frame_cb_t callback;
    void *user;
    int16_t samples[OFDM_SYMBOL_SAMPLES + 2u];
    int16_t h_re[OFDM_FFT_SIZE];
    int16_t h_im[OFDM_FFT_SIZE];
    uint8_t wire[OFDM_MAX_RAW_WIRE];
    uint8_t raw[OFDM_MAX_HOST_FRAME];
    uint8_t header[OFDM_HEADER_BYTES];
    uint16_t ring_pos;
    uint16_t filled;
    uint16_t collect_count;
    uint16_t wire_len;
    uint16_t pending_wire_len;
    uint16_t payload_symbols;
    uint16_t payload_index;
    int32_t best_score;
    uint8_t state;
    uint8_t frames;
    uint8_t header_failures;
    uint8_t header_ok;
} ofdm_rx_t;

void ofdm_rx_init(ofdm_rx_t *rx, ofdm_rx_frame_cb_t callback, void *user);
void ofdm_rx_push_sample(ofdm_rx_t *rx, int16_t sample);

/* Burst size in samples for a given IL2P wire byte length (0 if invalid). */
uint32_t ofdm_burst_samples(uint16_t wire_bytes);

/* Symbol-level primitives, exposed for tests and later streaming use. */
void ofdm_fft512(int16_t *re, int16_t *im, int inverse);
void ofdm_tx_symbol(const uint8_t bits[OFDM_HEADER_BYTES],
                    int16_t out[OFDM_SYMBOL_SAMPLES]);
void ofdm_rx_fft(const int16_t samples[OFDM_SYMBOL_SAMPLES],
                 int16_t re[OFDM_FFT_SIZE], int16_t im[OFDM_FFT_SIZE]);

/* The fixed 56-bit training sequence, packed MSB first (7 bytes). */
extern const uint8_t ofdm_training_bits[OFDM_HEADER_BYTES];

#endif /* HELLO_OFDM_H */
