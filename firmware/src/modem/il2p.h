/*
 * IL2P+CRC framing core for NinoTNC modes 5 and 9.
 *
 * Portable C99: no dynamic allocation, no floating point, no recursion,
 * fixed buffers. Suitable for the dsPIC33EP256GP502 and host tests.
 *
 * Wire bytes exclude preamble and sync word unless explicitly stated.
 * All bytes and bits on the wire are sent most-significant bit first.
 */
#ifndef HELLO_IL2P_H
#define HELLO_IL2P_H

#include <stdint.h>

#ifndef IL2P_SYNC_WORD
/* Build-time override is used by the single-mode C4FSK images (0x57DF7F);
 * PSK modes keep the IL2P default. */
#define IL2P_SYNC_WORD 0xF15E48UL
#endif
#define IL2P_SYNC_BITS 24u

/* Maximum AX.25 frame accepted by the encoder and produced by the decoder.
 * Override at compile time if a larger host datagram buffer is wanted. */
#ifndef IL2P_MAX_FRAME_BYTES
#define IL2P_MAX_FRAME_BYTES 512u
#endif

#define IL2P_HEADER_BYTES 13u
#define IL2P_HEADER_PARITY_BYTES 2u
#define IL2P_HEADER_WIRE_BYTES 15u
#define IL2P_TRAILER_BYTES 4u
#define IL2P_BLOCK_MAX_DATA_BYTES 239u
#define IL2P_BLOCK_PARITY_BYTES 16u
#define IL2P_BLOCK_MAX_WIRE_BYTES 255u
#define IL2P_MAX_PAYLOAD_BYTES 1023u
#define IL2P_MAX_BLOCKS 5u

/* GF(2^8) reduction polynomial x^8 + x^4 + x^3 + x^2 + 1. */
#define IL2P_GF_POLY 0x11Du

/* Total wire length including the Hamming-encoded CRC trailer. */
#define IL2P_WIRE_BYTES_FOR_PAYLOAD(payload) \
    (IL2P_HEADER_WIRE_BYTES + (payload) + \
     IL2P_BLOCK_PARITY_BYTES * (((payload) + 238u) / 239u) + \
     IL2P_TRAILER_BYTES)

/* The largest payload the 10-bit header count can describe. If the frame
 * limit is lower, the frame limit bounds a Type 0 payload. */
#if IL2P_MAX_FRAME_BYTES > 1023
#define IL2P_MAX_WIRE_PAYLOAD 1023u
#else
#define IL2P_MAX_WIRE_PAYLOAD ((IL2P_MAX_FRAME_BYTES) + 0u)
#endif

/* 15 header + payload + 16 * ceil(payload / 239) + 4 CRC. Default: 579. */
#define IL2P_MAX_WIRE_BYTES \
    (IL2P_HEADER_WIRE_BYTES + IL2P_MAX_WIRE_PAYLOAD + \
     IL2P_BLOCK_PARITY_BYTES * ((IL2P_MAX_WIRE_PAYLOAD + 238u) / 239u) + \
     IL2P_TRAILER_BYTES)

typedef enum {
    IL2P_OK = 0,
    IL2P_ERR_ARG = -1,
    IL2P_ERR_EMPTY = -2,
    IL2P_ERR_TOO_LARGE = -3,
    IL2P_ERR_CAPACITY = -4,
    IL2P_ERR_LENGTH = -5,
    IL2P_ERR_RS = -6,
    IL2P_ERR_HEADER = -7,
    IL2P_ERR_TYPE1 = -8,
    IL2P_ERR_CRC = -9,
    IL2P_ERR_TRAILER = -10
} il2p_err_t;

/* Payload block segmentation per IL2P v0.6. */
typedef struct {
    uint16_t payload_count;
    uint16_t block_count;
    uint16_t small_size;
    uint16_t large_size;
    uint16_t large_count;
    uint16_t small_count;
    uint16_t wire_length; /* payload bytes plus 16 parity bytes per block */
} il2p_layout_t;

/* Computes block layout for payload_count 0..1023. Returns 1 on success. */
uint8_t il2p_block_layout(uint16_t payload_count, il2p_layout_t *out);

/* Wire length for payload_count 0..1023 including header and CRC trailer,
 * or 0 if payload_count is out of range. */
uint16_t il2p_wire_length(uint16_t payload_count);

/* Scrambler polynomial x^9 + x^4 + 1, Galois configuration, MSB first.
 * Each call restarts from the standard initial state. Input and output
 * may be the same buffer. */
void il2p_scramble_block(const uint8_t *in, uint8_t *out, uint16_t len);
void il2p_descramble_block(const uint8_t *in, uint8_t *out, uint16_t len);

/* Systematic RS over GF(256), roots alpha^0 .. alpha^(parity_len-1).
 * Parity lengths 2 (header) and 16 (payload blocks), up to 255 total bytes.
 * il2p_rs_decode() corrects up to parity_len/2 byte errors in place and
 * returns the number of bytes corrected, or -1 if uncorrectable. */
il2p_err_t il2p_rs_encode(const uint8_t *data, uint16_t data_len,
                          uint8_t *parity, uint8_t parity_len);
int il2p_rs_decode(uint8_t *codeword, uint16_t codeword_len,
                   uint8_t parity_len);

/* Hamming(7,4) for the four CRC nibbles. Decode ignores the zero-padded
 * MSB and corrects one bit error in the seven-bit codeword. */
uint8_t il2p_hamming74_encode(uint8_t nibble);
uint8_t il2p_hamming74_decode(uint8_t codeword);

/* Header helpers. Headers are 13 descrambled bytes. Return 1 on success. */
uint8_t il2p_header_encode_type0(uint16_t payload_count, uint8_t max_fec_bit,
                                 uint8_t header[IL2P_HEADER_BYTES]);
uint8_t il2p_header_encode_type1(const uint8_t *ax25, uint16_t ax25_len,
                                 uint8_t max_fec_bit,
                                 uint8_t header[IL2P_HEADER_BYTES],
                                 uint16_t *payload_offset);
/* Reconstructs the AX.25 header (15 or 16 bytes) from a Type 1 header.
 * Returns 0 if the field combination is not representable. */
uint8_t il2p_header_decode_type1(const uint8_t header[IL2P_HEADER_BYTES],
                                 uint8_t *ax25_header, uint16_t *out_len);

/* Decodes the 15 header wire bytes (RS decode, descramble) and reports the
 * header type and payload byte count. header_wire_len must be at least 15. */
il2p_err_t il2p_decode_header(const uint8_t *header_wire,
                              uint16_t header_wire_len,
                              uint8_t header_out[IL2P_HEADER_BYTES],
                              uint8_t *header_type,
                              uint16_t *payload_count);

/* Normal encoder: always Type 0 transparent header, RESERVED/max-FEC bit 7
 * set, IL2P+CRC trailing CRC-16/X.25 over the original AX.25 frame. */
il2p_err_t il2p_encode_frame(const uint8_t *ax25, uint16_t ax25_len,
                             uint8_t *out_wire, uint16_t cap,
                             uint16_t *out_len);

/* Lower-level encoder using a caller-supplied 13-byte descrambled header.
 * payload_offset is the number of AX.25 header bytes not carried in the
 * payload (0 for Type 0, 15 or 16 for Type 1). The header's payload count
 * must equal ax25_len - payload_offset. CRC is over the whole AX.25 frame. */
il2p_err_t il2p_encode_with_header(const uint8_t *ax25, uint16_t ax25_len,
                                   const uint8_t header[IL2P_HEADER_BYTES],
                                   uint16_t payload_offset,
                                   uint8_t *out_wire, uint16_t cap,
                                   uint16_t *out_len);

/* Decodes a complete IL2P+CRC wire packet (no sync word) into an AX.25
 * frame without FCS. Accepts Type 0 and Type 1 headers, ignores RESERVED.
 * CRC mismatch is rejected. */
il2p_err_t il2p_decode_wire(const uint8_t *wire, uint16_t wire_len,
                            uint8_t *ax25_out, uint16_t cap,
                            uint16_t *out_len);

/* Streaming bit-level deframer. Caller provides the state; it holds one
 * 255-byte RS codeword buffer and one IL2P_MAX_FRAME_BYTES frame buffer.
 * No large ring buffer is used: a failed collection resets and re-hunts. */
typedef void (*il2p_frame_cb_t)(void *user, const uint8_t *frame,
                                uint16_t len);

typedef struct {
    uint32_t sync_shift;
    uint32_t frames_ok;
    uint32_t rs_failures;
    uint32_t crc_failures;
    uint32_t format_failures;

    uint8_t state;
    uint8_t invert;
    uint8_t warmup;
    uint8_t bit_count;
    uint8_t byte_shift;
    uint8_t frame_ready;

    uint16_t payload_count;
    uint16_t expected_frame_len;
    uint16_t payload_pos;
    uint16_t wire_len;
    uint16_t codeword_len;
    uint16_t block_count;
    uint16_t block_index;
    uint16_t small_size;
    uint16_t large_size;
    uint16_t large_count;
    uint16_t frame_len;

    uint8_t codeword[IL2P_BLOCK_MAX_WIRE_BYTES];
    uint8_t frame[IL2P_MAX_FRAME_BYTES];

    il2p_frame_cb_t callback;
    void *user;
} il2p_deframer_t;

void il2p_deframer_init(il2p_deframer_t *st, il2p_frame_cb_t callback,
                        void *user);
void il2p_deframer_reset(il2p_deframer_t *st);
void il2p_deframer_push_bit(il2p_deframer_t *st, uint8_t bit);
/* Pushes bytes most-significant bit first. */
void il2p_deframer_push_bytes(il2p_deframer_t *st, const uint8_t *data,
                              uint16_t len);

#endif /* HELLO_IL2P_H */
