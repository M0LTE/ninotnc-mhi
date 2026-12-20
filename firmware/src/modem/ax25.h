/*
 * AX.25 framing and Frame Check Sequence (CRC-16/X.25).
 *
 * Portable C: compiled for the dsPIC33EP256GP502 firmware and for the host
 * test suite. No XC16-specific types or headers.
 */
#ifndef HELLO_AX25_H
#define HELLO_AX25_H

#include <stdint.h>

/* KISS carries the AX.25 frame without its FCS. This proof-of-concept caps
 * the payload (frame without FCS) at 512 bytes, comfortably above the 330
 * bytes used by IP-over-AX.25 and the usual 256-byte TNC N1 limit. */
#define AX25_MAX_PAYLOAD 512u
#define AX25_MAX_FRAME   (AX25_MAX_PAYLOAD + 2u) /* including 2-byte FCS */

/* FCS residue left in the CRC register when a valid frame (data + FCS,
 * FCS low byte first) is shifted through the reflected CRC-16/X.25
 * algorithm without the final complement. */
#define AX25_GOOD_RESIDUE 0xF0B8u

/* Raw CRC-16/X.25 register: polynomial 0x1021 reflected (0x8408),
 * initial value 0xFFFF, no final XOR. */
uint16_t ax25_crc16(const uint8_t *data, uint16_t len);

/* CRC-16/X.25 FCS (complement of ax25_crc16). Check value for "123456789"
 * is 0x906E. Append low byte first on the wire. */
uint16_t ax25_fcs(const uint8_t *data, uint16_t len);

/* Returns 1 if frame[0..len) is a complete AX.25 frame plus valid FCS. */
uint8_t ax25_check_frame(const uint8_t *frame, uint16_t len);

/* Appends the two FCS bytes to frame[0..payload_len). Returns the new total
 * length (payload_len + 2), or 0 if it does not fit in cap. */
uint16_t ax25_append_fcs(uint8_t *frame, uint16_t payload_len, uint16_t cap);

/* Builds an AX.25 UI frame with the FCS appended. dest/src are ASCII
 * callsigns of 0..6 characters (padded with spaces); SSIDs are 0..15.
 * dest is a command (C bit set), src a response/command pair as required
 * for a UI command frame; dest is not the last address, src is.
 * Returns total frame length including FCS, or 0 on bad arguments/capacity. */
uint16_t ax25_build_ui(uint8_t *out, uint16_t cap,
                       const char *dest, uint8_t dest_ssid,
                       const char *src, uint8_t src_ssid,
                       const uint8_t *info, uint16_t info_len);

/* The built-in "hello world" frame: source HELLO, destination CQ, UI, PID 0xF0,
 * information "hello world". Returns total frame length including FCS. */
uint16_t ax25_build_hello(uint8_t *out, uint16_t cap);

#endif /* HELLO_AX25_H */
