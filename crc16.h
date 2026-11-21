#ifndef CRC16_H
#define CRC16_H

#include <stdint.h>
#include <stddef.h>

/*
 * CRC-16/CCITT (FCS-16) as per ISO 13239 / HDLC
 * Polynomial: x^16 + x^12 + x^5 + 1 (0x1021)
 * Initial value: 0xFFFF
 * Result: complemented (XOR 0xFFFF)
 */

/* Compute CRC-16 over data buffer. Returns the complemented FCS. */
uint16_t crc16_ccitt(const uint8_t *data, size_t len);

/* Check FCS: returns non-zero if the CRC over data (including 2-byte FCS) == 0xF0B8 (good FCS) */
int crc16_check(const uint8_t *data, size_t len);

#endif /* CRC16_H */
