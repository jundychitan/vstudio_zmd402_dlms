#ifndef SERIAL_H
#define SERIAL_H

#include <stdint.h>
#include <stddef.h>

#define SERIAL_DEFAULT_PORT     "/dev/ttyS2"
#define SERIAL_DEFAULT_BAUD     9600
#define SERIAL_DEFAULT_TIMEOUT  5000  /* ms */

/*
 * Open and configure serial port.
 * Returns file descriptor on success, -1 on error.
 */
int serial_open(const char *port, int baud);

/*
 * Write data to serial port with drain (waits for TX complete).
 * Returns 0 on success, -1 on error.
 */
int serial_write(int fd, const uint8_t *buf, size_t len);

/*
 * Read data from serial port with timeout.
 * Reads until 'max' bytes received or timeout expires.
 * Returns number of bytes read, or -1 on error.
 */
int serial_read(int fd, uint8_t *buf, size_t max, int timeout_ms);

/*
 * Read a complete HDLC frame (7E ... 7E) from serial port.
 * Returns frame length including flags, or -1 on error/timeout.
 */
int serial_read_frame(int fd, uint8_t *buf, size_t max, int timeout_ms);

/*
 * Close serial port.
 */
void serial_close(int fd);

#endif /* SERIAL_H */
