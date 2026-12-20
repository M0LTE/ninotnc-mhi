/*
 * M0LTE.OfdmFm-compatible fixed-format 192 OFDM-FM codec.
 *
 * Fixed standard format 192 (band 6, rung 0): 1500 Hz top, 56 carriers,
 * BPSK payload, rate 0.2, UpTo1500Hz opening (6 training plus 3 header
 * symbols, QPSK), 528-sample symbols at 12 kHz (equivalent to 2112 at
 * 48 kHz), payload bursts of 4 to 32 symbols in steps of four (up to 40
 * payload bytes before framing overhead; up to 352 info bits, Z=16).
 * Header CRC-16 0x1021 and LDPC header code; payload scrambler seed,
 * CRC-32 0x04C11DB7, M0LTE link QC-LDPC block (Z=16), Fisher-Yates
 * interleaver.
 *
 * Transmit state is a codeword plus packed header bits (about 1.9 KB);
 * symbols are rendered on demand so firmware can stream them.
 */
#ifndef HELLO_M0_OFDM_H
#define HELLO_M0_OFDM_H

#include <stdint.h>

#include "modem/ofdm.h"

#define M0_OFDM_FORMAT 192u
#define M0_OFDM_MIN_PAYLOAD_SYMBOLS 4u
#define M0_OFDM_MAX_PAYLOAD_SYMBOLS 32u
#define M0_OFDM_PAYLOAD_BYTES 40u
#define M0_OFDM_MAX_DATAGRAM 29u
#define M0_OFDM_LEAD_SYMBOLS 2u
#define M0_OFDM_TRAINING_SYMBOLS 6u
#define M0_OFDM_HEADER_SYMBOLS 3u
#define M0_OFDM_TOTAL_SYMBOLS 43u
#define M0_OFDM_MAX_TOTAL_SYMBOLS 43u
#define M0_OFDM_SYMBOL_SAMPLES 528u
#define M0_OFDM_MAX_BURST_SAMPLES (M0_OFDM_MAX_TOTAL_SYMBOLS * M0_OFDM_SYMBOL_SAMPLES)
#define M0_OFDM_BURST_SAMPLES M0_OFDM_MAX_BURST_SAMPLES
#define M0_OFDM_CW_BITS 1856u
#define M0_OFDM_HEADER_PACKED_BYTES 42u

typedef struct {
    uint8_t cw[M0_OFDM_CW_BITS];
    uint8_t header_coded[M0_OFDM_HEADER_PACKED_BYTES];
    uint8_t payload_symbols;
    int16_t fft_re[512];
    int16_t fft_im[512];
} m0_tx_t;

/* Prepares one data burst in tx using the shortest payload size from 4 to
 * 32 symbols that fits the payload. sender and destination are 6-bit M0LTE
 * station numbers (destination 0 is everyone); burst_number is 0..15.
 * from_key is the sender's link address key; to_key is included as a For
 * item when destination is 0 and to_key is nonzero. When destination is
 * nonzero the payload is a prelude plus extension block rather than a
 * to-everyone leading block. Returns 0, or negative when the datagram does
 * not fit. m0_tx_prepare_sized selects an explicit payload symbol count
 * (4..32, multiple of four). */
int m0_tx_prepare(m0_tx_t *tx, uint8_t sender, uint8_t destination,
                  uint8_t burst_number, uint32_t from_key, uint32_t to_key,
                  uint8_t protocol, const uint8_t *datagram,
                  uint16_t datagram_len);
int m0_tx_prepare_sized(m0_tx_t *tx, uint8_t sender, uint8_t destination,
                        uint8_t burst_number, uint32_t from_key,
                        uint32_t to_key, uint8_t protocol,
                        const uint8_t *datagram, uint16_t datagram_len,
                        uint8_t payload_symbols);

/* Renders one symbol of a prepared burst into 528 12 kHz int16 samples.
 * Symbols 0 and 1 are the silent lead-in; symbols 2..7 are the six QPSK
 * training symbols; 8..10 are header symbols; then tx->payload_symbols
 * payload symbols follow. */
void m0_tx_render_symbol(m0_tx_t *tx, uint16_t symbol_index,
                         int16_t out[M0_OFDM_SYMBOL_SAMPLES]);

/* Encodes a complete burst into 12 kHz samples (host tests and tools).
 * The convenience form chooses the shortest payload size that fits; the
 * sized form selects an explicit payload symbol count. */
int m0_ofdm_encode_burst(uint8_t sender, uint8_t destination,
                         uint8_t burst_number, uint32_t from_key,
                         uint32_t to_key, uint8_t protocol,
                         const uint8_t *datagram, uint16_t datagram_len,
                         int16_t *out_samples, uint32_t capacity_samples,
                         uint32_t *out_samples_count);
int m0_ofdm_encode_burst_sized(uint8_t sender, uint8_t destination,
                               uint8_t burst_number, uint32_t from_key,
                               uint32_t to_key, uint8_t protocol,
                               const uint8_t *datagram, uint16_t datagram_len,
                               uint8_t payload_symbols,
                               int16_t *out_samples, uint32_t capacity_samples,
                               uint32_t *out_samples_count);


/* Streaming receiver for fixed format 192 data bursts (4 to 32 payload symbols). */
#define M0_OFDM_RX_RING_SAMPLES (M0_OFDM_SYMBOL_SAMPLES + 2u)
#define M0_OFDM_PAYLOAD_Z 16u
#define M0_OFDM_PAYLOAD_EDGES 483u

typedef void (*m0_rx_frame_cb_t)(void *user, uint32_t from_key,
                                 uint32_t for_key, uint8_t has_for,
                                 uint8_t protocol, uint8_t addressing,
                                 uint8_t destination,
                                 const uint8_t *datagram, uint16_t len);

typedef struct {
    int16_t ring[M0_OFDM_RX_RING_SAMPLES];
    union {
        struct {
            int32_t sum_re[OFDM_CARRIERS];
            int32_t sum_im[OFDM_CARRIERS];
        } train;
        int8_t llr[M0_OFDM_CW_BITS];
    } l;
    union {
        struct {
            int16_t fft_re[512];
            int16_t fft_im[512];
            int16_t h_re[OFDM_CARRIERS];
            int16_t h_im[OFDM_CARRIERS];
            int16_t train_re[6][OFDM_CARRIERS];
            int16_t train_im[6][OFDM_CARRIERS];
        } demod;
        int8_t chk[M0_OFDM_PAYLOAD_EDGES * M0_OFDM_PAYLOAD_Z];
    } u;
    m0_rx_frame_cb_t callback;
    void *user;
    uint16_t ring_pos;
    uint16_t filled;
    uint16_t collect_count;
    int32_t best_score;
    int16_t rot_re;
    int16_t rot_im;
    int16_t step_re;
    int16_t step_im;
    uint8_t state;
    uint8_t symbol_index;
    uint8_t llr_shift;
    uint8_t sender;
    uint8_t destination;
    uint8_t burst_number;
    uint8_t payload_symbols;
} m0_rx_t;

void m0_rx_init(m0_rx_t *rx, m0_rx_frame_cb_t callback, void *user);
void m0_rx_push_sample(m0_rx_t *rx, int16_t sample);

/* Accessors for host tests. */
uint8_t m0_tx_codeword_bit(const m0_tx_t *tx, uint16_t pos);
uint8_t m0_tx_info_bit(const m0_tx_t *tx, uint16_t info_index);

/* CRC-32 used by M0LTE LinkAddress keys (poly 0x04C11DB7, init all ones,
 * MSB first, no final invert). */
uint32_t m0_crc32_key(const uint8_t *data, uint16_t len);

#endif
