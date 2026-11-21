#ifndef TRANSPORT_H
#define TRANSPORT_H

#include <stdint.h>
#include <stddef.h>

#define TRANSPORT_DEFAULT_TIMEOUT  5000  /* ms */

/*
 * Open serial transport.
 * Returns file descriptor on success, -1 on error.
 */
int transport_open_serial(const char *port, int baud);

/*
 * Open TCP transport.
 * Returns file descriptor on success, -1 on error.
 */
int transport_open_tcp(const char *host, int tcp_port);

/*
 * Write data to transport (serial or TCP).
 * For serial, waits for TX drain. Both modes produce hex dump when verbose.
 * Returns 0 on success, -1 on error.
 */
int transport_write(int fd, const uint8_t *buf, size_t len);

/*
 * Read up to max bytes with timeout.
 * Returns number of bytes read, or -1 on error.
 */
int transport_read(int fd, uint8_t *buf, size_t max, int timeout_ms);

/*
 * Read a complete HDLC frame (7E ... 7E) using format-field length.
 * Returns frame length including flags, or -1 on error/timeout.
 */
int transport_read_frame(int fd, uint8_t *buf, size_t max, int timeout_ms);

/*
 * Close the transport (serial or TCP).
 */
void transport_close(int fd);

#endif /* TRANSPORT_H */
