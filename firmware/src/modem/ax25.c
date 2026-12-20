/*
 * AX.25 framing and Frame Check Sequence (CRC-16/X.25).
 */
#include "ax25.h"

uint16_t ax25_crc16(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xFFFFu;
    uint16_t i;

    while (len--) {
        crc ^= (uint16_t)*data++;
        for (i = 0; i < 8u; i++) {
            if (crc & 1u) {
                crc = (uint16_t)((crc >> 1) ^ 0x8408u);
            } else {
                crc = (uint16_t)(crc >> 1);
            }
        }
    }
    return crc;
}

uint16_t ax25_fcs(const uint8_t *data, uint16_t len)
{
    return (uint16_t)(~ax25_crc16(data, len));
}

uint8_t ax25_check_frame(const uint8_t *frame, uint16_t len)
{
    if (len < 2u) {
        return 0u;
    }
    return (uint8_t)(ax25_crc16(frame, len) == AX25_GOOD_RESIDUE);
}

uint16_t ax25_append_fcs(uint8_t *frame, uint16_t payload_len, uint16_t cap)
{
    uint16_t fcs;

    if ((uint32_t)payload_len + 2u > (uint32_t)cap) {
        return 0u;
    }
    fcs = ax25_fcs(frame, payload_len);
    frame[payload_len] = (uint8_t)(fcs & 0xFFu);
    frame[payload_len + 1u] = (uint8_t)(fcs >> 8);
    return (uint16_t)(payload_len + 2u);
}

static uint8_t upper_ascii(uint8_t c)
{
    if (c >= (uint8_t)'a' && c <= (uint8_t)'z') {
        return (uint8_t)(c - 32u);
    }
    return c;
}

static void encode_address(uint8_t *out, const char *call, uint8_t ssid,
                           uint8_t command_bit, uint8_t last)
{
    uint8_t i;
    uint8_t c;
    uint8_t ended = 0u;

    for (i = 0; i < 6u; i++) {
        if (!ended && call[i] != '\0') {
            c = (uint8_t)call[i];
        } else {
            ended = 1u;
            c = (uint8_t)' ';
        }
        out[i] = (uint8_t)(upper_ascii(c) << 1);
    }
    out[6] = (uint8_t)(0x60u | ((ssid & 0x0Fu) << 1));
    if (command_bit) {
        out[6] |= 0x80u;
    }
    if (last) {
        out[6] |= 0x01u;
    }
}

uint16_t ax25_build_ui(uint8_t *out, uint16_t cap,
                       const char *dest, uint8_t dest_ssid,
                       const char *src, uint8_t src_ssid,
                       const uint8_t *info, uint16_t info_len)
{
    uint16_t pos;
    uint16_t i;
    uint16_t total;

    if (dest == 0 || src == 0 || cap < 18u) {
        return 0u;
    }
    if (dest_ssid > 15u || src_ssid > 15u) {
        return 0u;
    }
    total = (uint16_t)(16u + info_len + 2u);
    if (total > cap || info_len > AX25_MAX_PAYLOAD) {
        return 0u;
    }

    /* Destination: C bit set, extension bit clear. */
    encode_address(out, dest, dest_ssid, 1u, 0u);
    /* Source: C bit clear, extension bit set (last address). */
    encode_address(out + 7u, src, src_ssid, 0u, 1u);

    pos = 14u;
    out[pos++] = 0x03u; /* UI, poll/final clear */
    out[pos++] = 0xF0u; /* no layer 3 */
    for (i = 0; i < info_len; i++) {
        out[pos++] = info[i];
    }
    return ax25_append_fcs(out, pos, cap);
}

uint16_t ax25_build_hello(uint8_t *out, uint16_t cap)
{
    static const char text[] = "hello world";

    return ax25_build_ui(out, cap, "CQ", 0u, "HELLO", 0u,
                         (const uint8_t *)text, (uint16_t)(sizeof(text) - 1u));
}
