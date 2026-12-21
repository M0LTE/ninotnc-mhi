/*
 * HDLC bit stuffing, flag framing and packed bitstream encoding.
 */
#include "hdlc.h"

typedef struct {
    uint8_t *buf;
    uint16_t cap_bits;
    uint16_t nbits;
} bit_writer_t;

static uint8_t put_bit(bit_writer_t *w, uint8_t bit)
{
    if (w->nbits >= w->cap_bits) {
        return 0u;
    }
    if (bit) {
        w->buf[w->nbits >> 3] |= (uint8_t)(1u << (w->nbits & 7u));
    }
    w->nbits++;
    return 1u;
}

static uint8_t put_flag(bit_writer_t *w)
{
    static const uint8_t flag = 0x7Eu;
    uint8_t i;

    for (i = 0; i < 8u; i++) {
        if (!put_bit(w, (uint8_t)((flag >> i) & 1u))) {
            return 0u;
        }
    }
    return 1u;
}

int16_t hdlc_encode(const uint8_t *frame, uint16_t frame_len,
                    uint8_t *out_bits, uint16_t out_cap_bytes,
                    uint8_t preamble_flags, uint8_t tail_flags)
{
    bit_writer_t w;
    uint16_t i;
    uint8_t b;
    uint8_t ones = 0u;
    uint8_t bit;

    if (frame == 0 || out_bits == 0 ||
        frame_len == 0u || preamble_flags == 0u || tail_flags == 0u ||
        (uint32_t)out_cap_bytes * 8u > 32767u) {
        return -1;
    }

    for (i = 0; i < out_cap_bytes; i++) {
        out_bits[i] = 0u;
    }
    w.buf = out_bits;
    w.cap_bits = (uint16_t)((uint32_t)out_cap_bytes * 8u);
    w.nbits = 0u;

    for (i = 0; i < preamble_flags; i++) {
        if (!put_flag(&w)) {
            return -1;
        }
    }

    /* Frame bytes are sent LSB first with a 0 inserted after every run of
     * five 1 bits. */
    for (i = 0; i < frame_len; i++) {
        b = frame[i];
        for (bit = 0; bit < 8u; bit++) {
            uint8_t v = (uint8_t)((b >> bit) & 1u);
            if (!put_bit(&w, v)) {
                return -1;
            }
            if (v) {
                ones++;
                if (ones == 5u) {
                    if (!put_bit(&w, 0u)) {
                        return -1;
                    }
                    ones = 0u;
                }
            } else {
                ones = 0u;
            }
        }
    }

    /* Flags are not subject to bit stuffing. */
    for (i = 0; i < tail_flags; i++) {
        if (!put_flag(&w)) {
            return -1;
        }
    }

    return (int16_t)w.nbits;
}

void hdlc_rx_init(hdlc_rx_t *rx, uint8_t *buf, uint16_t cap)
{
    rx->buf = buf;
    rx->cap = cap;
    rx->len = 0u;
    rx->frame_len = 0u;
    rx->cur = 0u;
    rx->fbits = 0u;
    rx->ones = 0u;
    rx->in_frame = 0u;
    rx->overflow = 0u;
}

void hdlc_rx_rebind(hdlc_rx_t *rx, uint8_t *buf, uint16_t cap)
{
    rx->buf = buf;
    rx->cap = cap;
    rx->len = 0u;
    rx->frame_len = 0u;
    rx->cur = 0u;
    rx->fbits = 0u;
    rx->overflow = 0u;
}

static void push_data_bit(hdlc_rx_t *rx, uint8_t bit)
{
    if (!rx->in_frame || rx->overflow) {
        return;
    }
    if (bit) {
        rx->cur |= (uint8_t)(1u << rx->fbits);
    }
    rx->fbits++;
    if (rx->fbits == 8u) {
        /* Only complete bytes consume capacity. Six speculative flag
         * bits may follow the very last byte of a full buffer. */
        if (rx->buf == 0 || rx->len >= rx->cap) {
            rx->overflow = 1u;
        } else {
            rx->buf[rx->len++] = rx->cur;
        }
        rx->cur = 0u;
        rx->fbits = 0u;
    }
}

static void reset_accumulator(hdlc_rx_t *rx)
{
    rx->len = 0u;
    rx->cur = 0u;
    rx->fbits = 0u;
    rx->overflow = 0u;
}

uint8_t hdlc_rx_bit(hdlc_rx_t *rx, uint8_t bit)
{
    if (bit) {
        if (rx->ones < 7u) {
            rx->ones++;
        }
        if (rx->ones == 6u) {
            /* The next bit distinguishes a flag from an abort. */
            return 0u;
        }
        if (rx->ones >= 7u) {
            /* Seven or more 1 bits: abort/idle, not a valid flag. */
            reset_accumulator(rx);
            rx->in_frame = 0u;
            return 0u;
        }
        push_data_bit(rx, 1u);
    } else {
        if (rx->ones == 6u) {
            /* The leading zero and five ones of 01111110 are still in
             * cur. A valid frame ends on a byte boundary before them. */
            uint8_t complete = (uint8_t)(rx->len > 0u && !rx->overflow &&
                                         rx->fbits == 6u && rx->cur == 0x3eu);
            if (complete) {
                rx->frame_len = rx->len;
            }
            reset_accumulator(rx);
            rx->in_frame = 1u;
            rx->ones = 0u;
            return complete;
        }
        if (rx->ones >= 7u) {
            /* First zero after an idle/abort run of ones: resynchronise. */
            rx->ones = 0u;
            return 0u;
        }
        if (rx->ones == 5u) {
            /* Stuffed zero: discard. */
            rx->ones = 0u;
            return 0u;
        }
        rx->ones = 0u;
        push_data_bit(rx, 0u);
    }
    return 0u;
}
