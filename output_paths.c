#include "output_paths.h"

#include <ctype.h>
#include <stdio.h>

static const char *numeric_serial(const char *serial)
{
    if (!serial) return "UNKNOWN";
    while (*serial && isalpha((unsigned char)*serial)) serial++;
    return *serial ? serial : "UNKNOWN";
}

static int finish_path(char *out, size_t capacity, const char *custom,
                        const char *directory, const char *basename)
{
    if (!out || capacity == 0) return -1;
    int length;
    if (custom)
        length = snprintf(out, capacity, "%s", custom);
    else if (directory && directory[0])
        length = snprintf(out, capacity, "%s/%s", directory, basename);
    else
        length = snprintf(out, capacity, "%s", basename);
    if (length < 0 || (size_t)length >= capacity) {
        out[0] = '\0';
        return -1;
    }
    return 0;
}

int zmd_report_path(char *out, size_t capacity, const char *custom,
                    const char *directory, const char *serial, const struct tm *now)
{
    if (custom) return finish_path(out, capacity, custom, NULL, NULL);
    char timestamp[32] = "time", basename[256];
    if (now && strftime(timestamp, sizeof(timestamp), "%Y-%m-%d_%H-%M-%S", now) == 0)
        return -1;
    int length = snprintf(basename, sizeof(basename), "%s_%s.csv",
                          numeric_serial(serial), timestamp);
    if (length < 0 || (size_t)length >= sizeof(basename)) return -1;
    return finish_path(out, capacity, NULL, directory, basename);
}

int zmd_lp_path(char *out, size_t capacity, const char *custom,
                const char *directory, const char *serial, int profile,
                const dlms_datetime_t *end)
{
    if (custom) return finish_path(out, capacity, custom, NULL, NULL);
    if (!end) return -1;
    char basename[256];
    int length = snprintf(basename, sizeof(basename), "%s_lp%d_%04u-%02u-%02u.csv",
                          numeric_serial(serial), profile,
                          (unsigned)end->year, (unsigned)end->month, (unsigned)end->day);
    if (length < 0 || (size_t)length >= sizeof(basename)) return -1;
    return finish_path(out, capacity, NULL, directory, basename);
}
