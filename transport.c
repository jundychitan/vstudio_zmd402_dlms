#include "transport.h"
#include "serial.h"
#include "util.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>

/* ------------------------------------------------------------------ */
/* Internal state                                                       */
/* ------------------------------------------------------------------ */

typedef enum { MODE_SERIAL, MODE_TCP } transport_mode_t;
static transport_mode_t s_mode = MODE_SERIAL;

/* ------------------------------------------------------------------ */
/* Open                                                                 */
/* ------------------------------------------------------------------ */

int transport_open_serial(const char *port, int baud)
{
    s_mode = MODE_SERIAL;
    return serial_open(port, baud);
}

int transport_open_tcp(const char *host, int tcp_port)
{
    int fd, flag;
    struct sockaddr_in addr;

    s_mode = MODE_TCP;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        log_msg("transport_open_tcp: socket: %s", strerror(errno));
        return -1;
    }

    /* Disable Nagle — HDLC frames must go out promptly */
    flag = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag));

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)tcp_port);

    /* Try numeric IP first, then DNS lookup */
    if (inet_pton(AF_INET, host, &addr.sin_addr) <= 0) {
        struct hostent *he = gethostbyname(host);
        if (!he) {
            log_msg("transport_open_tcp: cannot resolve '%s'", host);
            close(fd);
            return -1;
        }
        memcpy(&addr.sin_addr, he->h_addr_list[0], (size_t)he->h_length);
    }

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        log_msg("transport_open_tcp: connect %s:%d: %s",
                host, tcp_port, strerror(errno));
        close(fd);
        return -1;
    }

    log_msg("TCP connected to %s:%d", host, tcp_port);
    return fd;
}

/* ------------------------------------------------------------------ */
/* Write                                                                */
/* ------------------------------------------------------------------ */

int transport_write(int fd, const uint8_t *buf, size_t len)
{
    ssize_t n;
    size_t written = 0;

    if (s_mode == MODE_SERIAL)
        return serial_write(fd, buf, len);

    /* TCP write */
    hex_dump("TX", buf, len);

    while (written < len) {
        n = write(fd, buf + written, len - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            log_msg("transport_write: %s", strerror(errno));
            return -1;
        }
        if (n == 0) {
            log_msg("transport_write: no data written");
            return -1;
        }
        written += (size_t)n;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Read — select()+read() works on both serial fds and TCP sockets      */
/* ------------------------------------------------------------------ */

int transport_read(int fd, uint8_t *buf, size_t max, int timeout_ms)
{
    return serial_read(fd, buf, max, timeout_ms);
}

/* ------------------------------------------------------------------ */
/* Read HDLC frame — uses transport_read internally via serial_read     */
/* ------------------------------------------------------------------ */

int transport_read_frame(int fd, uint8_t *buf, size_t max, int timeout_ms)
{
    return serial_read_frame(fd, buf, max, timeout_ms);
}

/* ------------------------------------------------------------------ */
/* Close                                                                */
/* ------------------------------------------------------------------ */

void transport_close(int fd)
{
    if (fd < 0) return;

    if (s_mode == MODE_SERIAL) {
        serial_close(fd);
    } else {
        close(fd);
        log_verbose("TCP connection closed");
    }
}
