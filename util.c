#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>

int g_verbose = 0;

/* ---- In-memory log buffer ----------------------------------------- */
#define LOG_BUF_INIT_CAP  8192

static char  *log_buf     = NULL;
static size_t log_buf_len = 0;
static size_t log_buf_cap = 0;

static void log_buf_append(const char *str, size_t slen)
{
    if (slen == 0) return;

    /* First call — allocate */
    if (!log_buf) {
        log_buf_cap = LOG_BUF_INIT_CAP;
        log_buf = (char *)malloc(log_buf_cap);
        if (!log_buf) { log_buf_cap = 0; return; }
        log_buf_len = 0;
    }

    /* Grow if needed */
    while (log_buf_len + slen > log_buf_cap) {
        size_t new_cap = log_buf_cap * 2;
        char *tmp = (char *)realloc(log_buf, new_cap);
        if (!tmp) return;  /* silently drop on OOM */
        log_buf = tmp;
        log_buf_cap = new_cap;
    }

    memcpy(log_buf + log_buf_len, str, slen);
    log_buf_len += slen;
}

void log_msg(const char *fmt, ...)
{
    char tmp[512];
    int n;
    va_list ap;

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);

    /* Also buffer */
    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n > 0) {
        if ((size_t)n >= sizeof(tmp)) n = (int)(sizeof(tmp) - 1);
        log_buf_append(tmp, (size_t)n);
        log_buf_append("\n", 1);
    }
}

void log_verbose(const char *fmt, ...)
{
    char tmp[512];
    int n;
    va_list ap;

    if (!g_verbose) return;

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);

    /* Also buffer */
    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n > 0) {
        if ((size_t)n >= sizeof(tmp)) n = (int)(sizeof(tmp) - 1);
        log_buf_append(tmp, (size_t)n);
        log_buf_append("\n", 1);
    }
}

void hex_dump(const char *label, const uint8_t *data, size_t len)
{
    size_t i;
    if (!g_verbose) return;

    fprintf(stderr, "%s [%zu bytes]: ", label, len);
    for (i = 0; i < len; i++)
        fprintf(stderr, "%02X", data[i]);
    fputc('\n', stderr);

    /* Also buffer: header + hex + newline */
    {
        char hdr[128];
        int hn = snprintf(hdr, sizeof(hdr), "%s [%zu bytes]: ", label, len);
        if (hn > 0) {
            size_t stored = (size_t)hn < sizeof(hdr) ? (size_t)hn : sizeof(hdr) - 1;
            log_buf_append(hdr, stored);
        }
        for (i = 0; i < len; i++) {
            char hb[3];
            snprintf(hb, sizeof(hb), "%02X", data[i]);
            log_buf_append(hb, 2);
        }
        log_buf_append("\n", 1);
    }
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

size_t hex_to_bin(const char *hex, uint8_t *out, size_t max_out)
{
    size_t count = 0;
    while (*hex && *(hex + 1) && count < max_out) {
        int hi = hex_nibble(*hex);
        int lo = hex_nibble(*(hex + 1));
        if (hi < 0 || lo < 0) break;
        out[count++] = (uint8_t)((hi << 4) | lo);
        hex += 2;
    }
    return count;
}

size_t bin_to_hex(const uint8_t *data, size_t len, char *out, size_t max_out)
{
    size_t i, pos = 0;
    if (max_out > 0) out[0] = '\0';
    for (i = 0; i < len && pos + 2 < max_out; i++) {
        pos += (size_t)snprintf(out + pos, max_out - pos, "%02X", data[i]);
    }
    return pos;
}

/* ---- Log buffer flush / free -------------------------------------- */

int log_flush_to_file(const char *path)
{
    FILE *f;
    if (!path || !log_buf || log_buf_len == 0)
        return 0;  /* nothing to flush */

    f = fopen(path, "w");
    if (!f) {
        fprintf(stderr, "Cannot open log file: %s\n", path);
        return -1;
    }
    int failed = fwrite(log_buf, 1, log_buf_len, f) != log_buf_len;
    if (fclose(f) != 0) failed = 1;
    return failed ? -1 : 0;
}

void log_buf_free(void)
{
    free(log_buf);
    log_buf     = NULL;
    log_buf_len = 0;
    log_buf_cap = 0;
}
