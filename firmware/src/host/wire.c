/*
 * Native host wire protocol framing and frame codec.
 */
#include "wire.h"
#include "../modem/ax25.h"

uint16_t wire_cobs_encode(const uint8_t *in, uint16_t len,
                          uint8_t *out, uint16_t cap)
{
    uint16_t read_index = 0u;
    uint16_t write_index = 1u;
    uint16_t code_index = 0u;
    uint8_t code = 1u;

    if (out == 0 || cap < 2u) {
        return 0u;
    }
    while (read_index < len) {
        if (in[read_index] == 0u) {
            if (code_index >= cap) {
                return 0u;
            }
            out[code_index] = code;
            code = 1u;
            code_index = write_index;
            if (write_index >= cap) {
                return 0u;
            }
            write_index++;
            read_index++;
        } else {
            if (write_index >= cap) {
                return 0u;
            }
            out[write_index++] = in[read_index++];
            code++;
            if (code == 0xFFu) {
                if (code_index >= cap) {
                    return 0u;
                }
                out[code_index] = code;
                code = 1u;
                code_index = write_index;
                if (write_index >= cap) {
                    return 0u;
                }
                write_index++;
            }
        }
    }
    if (code_index >= cap) {
        return 0u;
    }
    out[code_index] = code;
    return write_index;
}

int16_t wire_cobs_decode(const uint8_t *in, uint16_t len,
                         uint8_t *out, uint16_t cap)
{
    uint16_t read_index = 0u;
    uint16_t write_index = 0u;

    if (in == 0 || out == 0 || len == 0u) {
        return -1;
    }
    while (read_index < len) {
        uint8_t code = in[read_index++];
        uint8_t i;
        if (code == 0u) {
            return -1;
        }
        for (i = 1u; i < code; i++) {
            if (read_index >= len || write_index >= cap) {
                return -1;
            }
            out[write_index++] = in[read_index++];
        }
        if (code < 0xFFu && read_index < len) {
            if (write_index >= cap) {
                return -1;
            }
            out[write_index++] = 0u;
        }
    }
    return (int16_t)write_index;
}

uint16_t wire_build(uint8_t type, uint16_t seq, uint16_t ack,
                    const uint8_t *payload, uint16_t len,
                    uint8_t *out, uint16_t cap)
{
    uint16_t total;
    uint16_t with_crc;

    if (out == 0 || (uint32_t)WIRE_HEADER_LEN + len + WIRE_CRC_LEN > cap) {
        return 0u;
    }
    total = (uint16_t)(WIRE_HEADER_LEN + len);
    out[0] = WIRE_VERSION;
    out[1] = type;
    wr_u16(out + 2, seq);
    wr_u16(out + 4, ack);
    out[6] = 0u;
    wr_u16(out + 7, len);
    if (len > 0u) {
        uint16_t i;
        if (payload == 0) {
            return 0u;
        }
        for (i = 0u; i < len; i++) {
            out[WIRE_HEADER_LEN + i] = payload[i];
        }
    }
    with_crc = ax25_append_fcs(out, total, cap);
    return with_crc;
}

uint8_t wire_parse(const uint8_t *frame, uint16_t frame_len, wire_msg_t *msg)
{
    uint16_t len;

    if (frame == 0 || msg == 0 || frame_len < WIRE_HEADER_LEN + WIRE_CRC_LEN) {
        return 0u;
    }
    if (frame[0] != WIRE_VERSION) {
        return 0u;
    }
    len = rd_u16(frame + 7);
    if ((uint32_t)WIRE_HEADER_LEN + len + WIRE_CRC_LEN != frame_len) {
        return 0u;
    }
    if (!ax25_check_frame(frame, frame_len)) {
        return 0u;
    }
    msg->version = frame[0];
    msg->type = frame[1];
    msg->seq = rd_u16(frame + 2);
    msg->ack = rd_u16(frame + 4);
    msg->flags = frame[6];
    msg->len = len;
    msg->payload = frame + WIRE_HEADER_LEN;
    return 1u;
}
