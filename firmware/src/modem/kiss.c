/*
 * KISS TNC host serial framing.
 */
#include "kiss.h"

void kiss_rx_init(kiss_rx_t *rx, kiss_frame_cb_t cb, void *ctx)
{
    rx->len = 0u;
    rx->in_frame = 0u;
    rx->escaped = 0u;
    rx->overflow = 0u;
    rx->cb = cb;
    rx->ctx = ctx;
}

static void kiss_reset_frame(kiss_rx_t *rx)
{
    rx->len = 0u;
    rx->in_frame = 0u;
    rx->escaped = 0u;
    rx->overflow = 0u;
}

void kiss_rx_byte(kiss_rx_t *rx, uint8_t b)
{
    if (b == KISS_FEND) {
        if (rx->in_frame && !rx->escaped && !rx->overflow && rx->len > 0u) {
            uint8_t type = rx->buf[0];
            uint16_t payload_len = (uint16_t)(rx->len - 1u);
            if (rx->cb != 0) {
                rx->cb(rx->ctx, type, &rx->buf[1], payload_len);
            }
        }
        kiss_reset_frame(rx);
        return;
    }

    if (!rx->in_frame) {
        rx->in_frame = 1u;
        rx->escaped = 0u;
        rx->overflow = 0u;
        rx->len = 0u;
    }

    if (rx->escaped) {
        rx->escaped = 0u;
        if (b == KISS_TFEND) {
            b = KISS_FEND;
        } else if (b == KISS_TFESC) {
            b = KISS_FESC;
        } else {
            /* Invalid escape sequence: drop this frame up to the next FEND. */
            rx->overflow = 1u;
            return;
        }
    } else if (b == KISS_FESC) {
        rx->escaped = 1u;
        return;
    }

    if (rx->len >= KISS_MAX_FRAME) {
        rx->overflow = 1u;
        return;
    }
    rx->buf[rx->len++] = b;
}

uint16_t kiss_encode(uint8_t type, const uint8_t *payload, uint16_t len,
                     uint8_t *out, uint16_t cap)
{
    uint16_t pos = 0u;
    uint16_t i;

    if (out == 0 || (uint32_t)len * 2u + 4u > (uint32_t)cap) {
        return 0u;
    }
    out[pos++] = KISS_FEND;
    out[pos++] = type;
    for (i = 0; i < len; i++) {
        uint8_t b = payload[i];
        if (b == KISS_FEND) {
            out[pos++] = KISS_FESC;
            out[pos++] = KISS_TFEND;
        } else if (b == KISS_FESC) {
            out[pos++] = KISS_FESC;
            out[pos++] = KISS_TFESC;
        } else {
            out[pos++] = b;
        }
    }
    out[pos++] = KISS_FEND;
    return pos;
}
