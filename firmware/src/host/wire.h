/*
 * Native host wire protocol: framing, message constants and metadata keys.
 *
 * Framing: 0x00 + COBS(payload) + 0x00. The decoded payload is a 9-byte
 * header, the message payload, and a CRC-16/X.25 appended low byte first.
 * See packet-net/modem-host docs/wire-format.md.
 */
#ifndef NINO_WIRE_H
#define NINO_WIRE_H

#include <stdint.h>

#define WIRE_VERSION 2u
#define WIRE_HEADER_LEN 9u
#define WIRE_CRC_LEN 2u
#define WIRE_MAX_DECODED 640u
#define WIRE_MAX_ENCODED (WIRE_MAX_DECODED + 8u)

/* Message types. */
#define MSG_HELLO             0x01u
#define MSG_HELLO_ACK         0x02u
#define MSG_ACK               0x03u
#define MSG_PING              0x04u
#define MSG_PONG              0x05u
#define MSG_ERROR             0x06u

#define MSG_META_GET          0x10u
#define MSG_META_LIST         0x11u

#define MSG_SET_IDENTITY      0x20u
#define MSG_IDENTITY_RESPONSE 0x21u
#define MSG_SEND              0x22u
#define MSG_SEND_RESPONSE     0x23u
#define MSG_CANCEL_TAG        0x24u
#define MSG_CANCEL_RESPONSE   0x25u
#define MSG_CANCEL_ADDRESS    0x26u
#define MSG_SNAPSHOT          0x28u
#define MSG_SNAPSHOT_RESPONSE 0x29u
#define MSG_CLOSE             0x2Au
#define MSG_ENTER_BOOTLOADER  0x2Bu
#define MSG_SET_CONFIG        0x2Cu
#define MSG_CONFIG_RESPONSE   0x2Du

#define MSG_TRANSMITTED       0x80u
#define MSG_DROPPED           0x81u
#define MSG_RECEIVED          0x82u
#define MSG_LINK_STATE        0x83u
#define MSG_CHANNEL_BUSY      0x84u
#define MSG_CONGESTION        0x85u
#define MSG_OCCUPANCY         0x86u
#define MSG_CLOSED            0x87u

/* Capability bits in HELLO_ACK. */
#define CAP_ADAPTIVE          (1ul << 0)
#define CAP_EXACT_TRANSMITTED (1ul << 1)
#define CAP_CANCEL            (1ul << 2)
#define CAP_CHANNEL_BUSY      (1ul << 3)
#define CAP_RECEIVING_BRACKET (1ul << 4)
#define CAP_REPLY_WAIT        (1ul << 5)
#define CAP_PATH_REPORT       (1ul << 6)
#define CAP_BURST_NOT_DECODED (1ul << 7)
#define CAP_CONGESTION        (1ul << 8)
#define CAP_OCCUPANCY         (1ul << 9)
#define CAP_EXPEDITED_SLOT    (1ul << 10)
#define CAP_SENDER_ADDRESS    (1ul << 11)
#define CAP_QUALITY           (1ul << 12)

/* Protocol feature bits negotiated in HELLO/HELLO_ACK. These are separate
 * from Packet.ModemHost ModemCapabilities. */
#define FEAT_METADATA          (1ul << 0)
#define FEAT_MANAGEMENT_CONFIG (1ul << 1)
#define FEAT_PROFILE_EXTENSIONS (1ul << 2)
#define FEAT_SUPPORTED (FEAT_METADATA | FEAT_MANAGEMENT_CONFIG | FEAT_PROFILE_EXTENSIONS)

/* NinoTNC profile encapsulation for non-AX.25 host protocols. The first
 * byte 0xFF cannot begin an AX.25 address field. */
#define HOST_PROTO_MAGIC 0xFFu

/* Address encoding tags. */
#define ADDR_KIND_EVERYONE 0xFFu
#define ADDR_KIND_KEYONLY  0xFEu

/* Metadata value types. */
#define META_TYPE_U8     1u
#define META_TYPE_U16    2u
#define META_TYPE_U32    3u
#define META_TYPE_U64    4u
#define META_TYPE_I32    5u
#define META_TYPE_STRING 6u
#define META_TYPE_BYTES  7u

/* Metadata keys. */
#define META_FW_NAME        0x0001u
#define META_FW_VERSION     0x0002u
#define META_HW_BOARD       0x0003u
#define META_HW_MCU         0x0004u
#define META_HW_FCY_HZ      0x0005u
#define META_MODE_NAME      0x0100u
#define META_MODULATION     0x0101u
#define META_FRAMING        0x0102u
#define META_BIT_RATE       0x0103u
#define META_SYMBOL_RATE    0x0104u
#define META_CARRIER_HZ     0x0105u
#define META_OCC_BW_HZ      0x0106u
#define META_MAX_DATAGRAM   0x0107u
#define META_NINO_MODE      0x0108u
#define META_TX_FORMAT_CAP  0x0109u
#define META_RX_FREQ_OFFSET 0x0200u
#define META_RX_QUALITY     0x0201u
#define META_SWITCHES       0x0202u
#define META_TX_PTT         0x0203u
#define META_UPTIME_TICKS   0x0204u
#define META_TX_KEYUP_MS    0x0300u
#define META_TX_PREAMBLE_MS 0x0301u
#define META_TX_TAIL_MS     0x0302u
#define META_TX_PREAMBLE_BITS 0x0303u

/* Configuration result codes. */
#define CONFIG_ACCEPTED    0u
#define CONFIG_INVALID     1u
#define CONFIG_UNSUPPORTED 2u
#define TX_TIMING_MAX_MS   2550u

/* Result codes. */
#define SEND_ACCEPTED   0u
#define SEND_TOO_LARGE  1u
#define SEND_QUEUE_FULL 2u
#define SEND_NO_IDENTITY 3u

#define IDENTITY_ACCEPTED  0u
#define IDENTITY_INVALID   1u
#define IDENTITY_DIFFERENT 2u

#define DROP_CANCELLED    0u
#define DROP_EXPIRED      1u
#define DROP_NO_LONGER_FITS 2u
#define DROP_LINK_CLOSED  3u

#define KNOWLEDGE_FIRST_CONTACT 0u
#define KNOWLEDGE_OWN_ESTIMATE  1u
#define KNOWLEDGE_REPORT        2u
#define KNOWLEDGE_CONFIGURED    3u

typedef struct {
    uint8_t version;
    uint8_t type;
    uint16_t seq;
    uint16_t ack;
    uint8_t flags;
    uint16_t len;
    const uint8_t *payload;
} wire_msg_t;

uint16_t wire_cobs_encode(const uint8_t *in, uint16_t len,
                          uint8_t *out, uint16_t cap);
int16_t wire_cobs_decode(const uint8_t *in, uint16_t len,
                         uint8_t *out, uint16_t cap);

/* Build a decoded frame (header + payload + CRC) into out. Returns total
 * decoded length, or 0 if it does not fit cap. */
uint16_t wire_build(uint8_t type, uint16_t seq, uint16_t ack,
                    const uint8_t *payload, uint16_t len,
                    uint8_t *out, uint16_t cap);

/* Parse a decoded frame in place. Returns 1 if valid version 2 frame with
 * consistent length and CRC, filling msg; payload points into frame. */
uint8_t wire_parse(const uint8_t *frame, uint16_t frame_len, wire_msg_t *msg);

/* Little-endian helpers. */
static inline uint16_t rd_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t rd_u64(const uint8_t *p)
{
    return (uint64_t)rd_u32(p) | ((uint64_t)rd_u32(p + 4) << 32);
}

static inline void wr_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

static inline void wr_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)(v >> 24);
}

static inline void wr_u64(uint8_t *p, uint64_t v)
{
    wr_u32(p, (uint32_t)(v & 0xFFFFFFFFul));
    wr_u32(p + 4, (uint32_t)(v >> 32));
}

#endif /* NINO_WIRE_H */
