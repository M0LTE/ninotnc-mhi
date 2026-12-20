/*
 * KISS TNC host serial framing (FEND/FESC escape framing).
 *
 * The NinoTNC host port (MCP2221A USB-UART at 57600 8N1) carries KISS
 * frames. This module is transport-independent: feed it UART bytes and it
 * calls back once per completed frame.
 */
#ifndef HELLO_KISS_H
#define HELLO_KISS_H

#include <stdint.h>

#define KISS_FEND  0xC0u
#define KISS_FESC  0xDBu
#define KISS_TFEND 0xDCu
#define KISS_TFESC 0xDDu

/* KISS command nibbles used by the NinoTNC ecosystem. */
#define KISS_CMD_DATA       0x00u
#define KISS_CMD_TXDELAY    0x01u
#define KISS_CMD_PERSIST    0x02u
#define KISS_CMD_SLOTTIME   0x03u
#define KISS_CMD_TXTAIL     0x04u
#define KISS_CMD_FULLDUPLEX 0x05u
#define KISS_CMD_SETHW      0x06u
#define KISS_CMD_GETVER     0x08u
#define KISS_CMD_EXTENDED   0x09u
#define KISS_CMD_GETALL     0x0Bu
#define KISS_CMD_BOOTLOADER 0x0Du
#define KISS_CMD_RETURN     0x0Fu

/* Non-data replies from NinoTNC firmware use the raw type byte 0xE0. */
#define KISS_REPLY_TYPE     0xE0u

#define KISS_BOOTLOADER_MAGIC 0x37u

/* Largest accepted KISS frame including the type byte. */
#define KISS_MAX_FRAME 600u

typedef void (*kiss_frame_cb_t)(void *ctx, uint8_t type,
                                const uint8_t *payload, uint16_t len);

typedef struct {
    uint8_t buf[KISS_MAX_FRAME];
    uint16_t len;
    uint8_t in_frame;
    uint8_t escaped;
    uint8_t overflow;
    kiss_frame_cb_t cb;
    void *ctx;
} kiss_rx_t;

void kiss_rx_init(kiss_rx_t *rx, kiss_frame_cb_t cb, void *ctx);
void kiss_rx_byte(kiss_rx_t *rx, uint8_t b);

/* Encode a KISS frame: FEND, type, escaped payload, FEND.
 * Returns the encoded length, or 0 if cap is too small. */
uint16_t kiss_encode(uint8_t type, const uint8_t *payload, uint16_t len,
                     uint8_t *out, uint16_t cap);

#endif /* HELLO_KISS_H */
