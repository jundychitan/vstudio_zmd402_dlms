#ifndef UTIL_H
#define UTIL_H

#include <stdint.h>
#include <stddef.h>

/* Global verbose flag — set from CLI */
extern int g_verbose;

/* Log a message to stderr (always) */
void log_msg(const char *fmt, ...);

/* Log a message to stderr only when g_verbose is set */
void log_verbose(const char *fmt, ...);

/* Hex dump a buffer to stderr with a label (only when verbose) */
void hex_dump(const char *label, const uint8_t *data, size_t len);

/* Convert a hex string (e.g. "7EA01E03...") to binary. Returns byte count. */
size_t hex_to_bin(const char *hex, uint8_t *out, size_t max_out);

/* Convert binary to hex string. Returns number of chars written (excl NUL). */
size_t bin_to_hex(const uint8_t *data, size_t len, char *out, size_t max_out);

/*
 * Flush accumulated log buffer to a file.
 * Opens the file, writes all buffered log messages, and closes it.
 * Returns 0 on success, -1 on error.
 */
int log_flush_to_file(const char *path);

/* Free the log buffer memory. Call at program exit. */
void log_buf_free(void);

#endif /* UTIL_H */
