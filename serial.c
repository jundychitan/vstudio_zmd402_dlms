#include "serial.h"
#include "util.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <termios.h>
#include <sys/select.h>
#include <sys/time.h>

static speed_t baud_to_speed(int baud)
{
    switch (baud) {
        case 300:    return B300;
        case 1200:   return B1200;
        case 2400:   return B2400;
        case 4800:   return B4800;
        case 9600:   return B9600;
        case 19200:  return B19200;
        case 38400:  return B38400;
        case 57600:  return B57600;
        case 115200: return B115200;
        default:     return B9600;
    }
}

int serial_open(const char *port, int baud)
{
    int fd;
    struct termios tty;
    speed_t spd;

    fd = open(port, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        log_msg("serial_open: cannot open %s: %s", port, strerror(errno));
        return -1;
    }

    /* Clear O_NONBLOCK after open */
    fcntl(fd, F_SETFL, 0);

    memset(&tty, 0, sizeof(tty));
    if (tcgetattr(fd, &tty) != 0) {
        log_msg("serial_open: tcgetattr failed: %s", strerror(errno));
        close(fd);
        return -1;
    }

    spd = baud_to_speed(baud);
    cfsetispeed(&tty, spd);
    cfsetospeed(&tty, spd);

    /* 8N1, no flow control, raw mode */
    tty.c_cflag &= ~(PARENB | CSTOPB | CSIZE | CRTSCTS);
    tty.c_cflag |= CS8 | CLOCAL | CREAD;

    /* Raw input: no echo, no canonical, no signals */
    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);

    /* No software flow control, no special input processing */
    tty.c_iflag &= ~(IXON | IXOFF | IXANY | IGNBRK | BRKINT |
                      PARMRK | ISTRIP | INLCR | IGNCR | ICRNL);

    /* Raw output */
    tty.c_oflag &= ~OPOST;

    /* Read returns immediately with whatever is available */
    tty.c_cc[VMIN] = 0;
    tty.c_cc[VTIME] = 1; /* 100ms inter-character timeout */

    tcflush(fd, TCIOFLUSH);

    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        log_msg("serial_open: tcsetattr failed: %s", strerror(errno));
        close(fd);
        return -1;
    }

    log_verbose("Serial port %s opened at %d baud", port, baud);
    return fd;
}

int serial_write(int fd, const uint8_t *buf, size_t len)
{
    ssize_t n;
    size_t written = 0;

    hex_dump("TX", buf, len);

    while (written < len) {
        n = write(fd, buf + written, len - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            log_msg("serial_write: %s", strerror(errno));
            return -1;
        }
        if (n == 0) {
            log_msg("serial_write: no data written");
            return -1;
        }
        written += (size_t)n;
    }

    tcdrain(fd);
    return 0;
}

int serial_read(int fd, uint8_t *buf, size_t max, int timeout_ms)
{
    fd_set rfds;
    struct timeval tv;
    ssize_t n;
    size_t total = 0;
    int ret;

    while (total < max) {
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;

        ret = select(fd + 1, &rfds, NULL, NULL, &tv);
        if (ret < 0) {
            if (errno == EINTR) continue;
            log_msg("serial_read: select error: %s", strerror(errno));
            return -1;
        }
        if (ret == 0) break; /* timeout */

        n = read(fd, buf + total, max - total);
        if (n < 0) {
            if (errno == EINTR) continue;
            log_msg("serial_read: %s", strerror(errno));
            return -1;
        }
        if (n == 0) break;
        total += (size_t)n;
    }

    return (int)total;
}

/*
 * Persistent read-ahead buffer for frame assembly.
 * Data read from the fd is accumulated here; frames are extracted
 * using the HDLC format-field length (length-based framing).
 */
static uint8_t  s_rxbuf[4096];
static size_t   s_rxpos = 0;   /* next write position */
static size_t   s_rxcon = 0;   /* next consume position */

/* Compact the ring buffer when the consumed portion is large */
static void rxbuf_compact(void)
{
    if (s_rxcon == 0) return;
    if (s_rxpos > s_rxcon)
        memmove(s_rxbuf, s_rxbuf + s_rxcon, s_rxpos - s_rxcon);
    s_rxpos -= s_rxcon;
    s_rxcon = 0;
}

/* Number of unconsumed bytes in the buffer */
static inline size_t rxbuf_avail(void) { return s_rxpos - s_rxcon; }

/* Fill the buffer with more data from fd (single select+read, no loop).
 * Returns bytes read, 0 on timeout, -1 on error. */
static int rxbuf_fill(int fd, int timeout_ms)
{
    fd_set rfds;
    struct timeval tv;
    ssize_t n;
    int ret;

    rxbuf_compact();
    if (s_rxpos >= sizeof(s_rxbuf)) return 0;  /* full */

    FD_ZERO(&rfds);
    FD_SET(fd, &rfds);
    tv.tv_sec  = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    ret = select(fd + 1, &rfds, NULL, NULL, &tv);
    if (ret < 0)  return (errno == EINTR) ? 0 : -1;
    if (ret == 0) return 0;   /* timeout — no data available */

    n = read(fd, s_rxbuf + s_rxpos, sizeof(s_rxbuf) - s_rxpos);
    if (n < 0)  return (errno == EINTR) ? 0 : -1;
    if (n == 0) return 0;

    s_rxpos += (size_t)n;
    return (int)n;
}

int serial_read_frame(int fd, uint8_t *buf, size_t max, int timeout_ms)
{
    /*
     * Length-based HDLC framing:
     *   [7E] [Format 2B] [payload: frame_len-2 bytes] [7E]
     *   Format bits 10-0 = frame_len (bytes between the two flags).
     *
     * Strategy: read data in bulk into s_rxbuf, then parse the frame
     * from the buffer.  No byte-at-a-time scanning.
     */
    struct timeval tv_start, tv_now;
    int elapsed, remaining;
    size_t flag_off, fmt_off;
    uint16_t fmt;
    size_t frame_len, total_need;

    gettimeofday(&tv_start, NULL);

    /* ---- Step 1: accumulate data until we can locate a complete frame ---- */
    for (;;) {
        gettimeofday(&tv_now, NULL);
        elapsed = (int)((tv_now.tv_sec - tv_start.tv_sec) * 1000 +
                        (tv_now.tv_usec - tv_start.tv_usec) / 1000);
        if (elapsed >= timeout_ms) {
            log_msg("serial_read_frame: timeout waiting for frame");
            return -1;
        }
        remaining = timeout_ms - elapsed;

        /* 1a. Find opening flag (0x7E) in the buffer */
        flag_off = s_rxcon;
        while (flag_off < s_rxpos && s_rxbuf[flag_off] != 0x7E)
            flag_off++;
        if (flag_off >= s_rxpos) {
            /* No flag yet — discard everything, read more */
            s_rxcon = s_rxpos;
            if (rxbuf_fill(fd, remaining) < 0) return -1;
            continue;
        }

        /* Skip consecutive 0x7E flags (inter-frame fill) */
        while (flag_off + 1 < s_rxpos && s_rxbuf[flag_off + 1] == 0x7E)
            flag_off++;

        /* flag_off now points at the last 0x7E before the format field.
         * Discard everything before it. */
        s_rxcon = flag_off;

        /* 1b. Need at least flag + format(2 bytes) = 3 bytes */
        if (rxbuf_avail() < 3) {
            if (rxbuf_fill(fd, remaining) <= 0 && rxbuf_avail() < 3)
                continue;
            if (rxbuf_avail() < 3) continue;
        }

        /* 1c. Parse format field to get frame length */
        fmt_off = s_rxcon + 1;  /* first byte after the opening 0x7E */
        fmt = (uint16_t)((s_rxbuf[fmt_off] << 8) | s_rxbuf[fmt_off + 1]);

        /* Validate: upper nibble should be 0xA (type A) */
        if ((fmt & 0xF000) != 0xA000) {
            /* Not a valid format field — skip this 0x7E and retry */
            s_rxcon++;
            continue;
        }

        frame_len = fmt & 0x07FF;
        if (frame_len < 5 || frame_len + 2 > max) {
            log_msg("serial_read_frame: invalid frame_len %zu", frame_len);
            s_rxcon++;
            continue;
        }

        /* 1d. Total bytes needed: flag(1) + frame_len + closing_flag(1) */
        total_need = 1 + frame_len + 1;

        /* 1e. Read until we have enough bytes */
        while (rxbuf_avail() < total_need) {
            gettimeofday(&tv_now, NULL);
            elapsed = (int)((tv_now.tv_sec - tv_start.tv_sec) * 1000 +
                            (tv_now.tv_usec - tv_start.tv_usec) / 1000);
            if (elapsed >= timeout_ms) {
                log_msg("serial_read_frame: timeout after %zu of %zu bytes",
                        rxbuf_avail(), total_need);
                return -1;
            }
            remaining = timeout_ms - elapsed;
            if (rxbuf_fill(fd, remaining) < 0) return -1;
        }

        /* ---- Step 2: Copy the complete frame into caller's buffer ---- */
        if (total_need > max) {
            log_msg("serial_read_frame: frame too large (%zu)", total_need);
            s_rxcon += total_need;
            return -1;
        }
        memcpy(buf, s_rxbuf + s_rxcon, total_need);
        s_rxcon += total_need;

        hex_dump("RX", buf, total_need);
        return (int)total_need;
    }
}

void serial_close(int fd)
{
    if (fd >= 0) {
        tcdrain(fd);
        close(fd);
        log_verbose("Serial port closed");
    }
}
