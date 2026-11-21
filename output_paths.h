#ifndef ZMD402_OUTPUT_PATHS_H
#define ZMD402_OUTPUT_PATHS_H

#include "dlms.h"
#include <time.h>

int zmd_report_path(char *out, size_t capacity, const char *custom,
                    const char *directory, const char *serial, const struct tm *now);
int zmd_lp_path(char *out, size_t capacity, const char *custom,
                const char *directory, const char *serial, int profile,
                const dlms_datetime_t *end);

#endif
