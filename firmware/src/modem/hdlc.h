/*
 * HDLC bit stuffing, flag framing and NRZI-independent bit packing.
 *
 * The modem generates and consumes one data bit per 1200 baud symbol. NRZI
 * line coding (tone changes for 0, stays for 1) lives in the AFSK layer.
 */
#ifndef HELLO_HDLC_H
#define HELLO_HDLC_H

#include <stdint.h>

/* Maximum packed size of one transmitted bitstream. Worst case for a
 * 512-byte payload + 2-byte FCS:
 *   514 bytes * 8 bits = 4112 bits
 *   at most one stuffed bit per 5 data bits = 823
 *   preamble + tail flags (32 flags max) = 256
 *   total = 5191 bits = 649 bytes. 768 bytes leaves ample headroom.
 * The API rejects longer preamble/tail combinations rather than overflow. */
#define HDLC_TX_BITS_CAP_BYTES 768u

/* Decoder state. The caller owns the byte buffer into which completed
 * bytes are assembled. frame_len is valid when hdlc_rx_bit() returns 1. */
typedef struct {
    uint8_t *buf;
    uint16_t cap;
    uint16_t len;          /* complete bytes assembled for current frame */
    uint16_t frame_len;    /* length reported by the last completed frame */
    uint8_t cur;           /* partial byte, LSB first */
    uint8_t fbits;         /* bits in cur, 0..7 */
    uint8_t ones;          /* consecutive 1 bits seen */
    uint8_t flag_wait_zero;
    uint8_t overflow;
} hdlc_rx_t;

/* Encode frame bytes (which must already include the FCS) into a packed
 * bitstream: preamble_flags opening 0x7E flags, bit-stuffed frame bytes,
 * tail_flags closing 0x7E flags. Bits are packed LSB-first: bit n is
 * (out_bits[n >> 3] >> (n & 7)) & 1. out_bits is zeroed up to
 * out_cap_bytes first. Returns the number of packed bits (> 0) on
 * success, or -1 if arguments are invalid or the result would not fit. */
int16_t hdlc_encode(const uint8_t *frame, uint16_t frame_len,
                    uint8_t *out_bits, uint16_t out_cap_bytes,
                    uint8_t preamble_flags, uint8_t tail_flags);

/* Initialise the decoder with a destination buffer. */
void hdlc_rx_init(hdlc_rx_t *rx, uint8_t *buf, uint16_t cap);

/* Switch the destination buffer while preserving frame/flag state. Used
 * after a completed frame so a shared closing/opening flag is not lost. */
void hdlc_rx_rebind(hdlc_rx_t *rx, uint8_t *buf, uint16_t cap);

/* Feed one HDLC data bit (after NRZI decoding). Returns 1 when a flag
 * closed a frame that contained at least one complete byte. The bytes are
 * in rx->buf[0..rx->frame_len), and rx->frame_len is set. The caller should
 * validate the FCS. Partial bits preceding a flag are discarded.
 *
 * The decoder resets automatically for the next frame; to switch buffers
 * call hdlc_rx_init() with the next destination before feeding more bits. */
uint8_t hdlc_rx_bit(hdlc_rx_t *rx, uint8_t bit);

#endif /* HELLO_HDLC_H */
