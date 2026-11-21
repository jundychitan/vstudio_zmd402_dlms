#ifndef ZMD402_DLMS_RUNTIME_CONFIG_H
#define ZMD402_DLMS_RUNTIME_CONFIG_H

#include <stddef.h>

#define ZMD402_DLMS_PATH_CAPACITY 1024
#define ZMD402_DLMS_DEFAULT_CONFIG "/etc/zmd402_dlms.cfg"

/* Load only: no chdir. Returns 1 if loaded, 0 if optional and absent,
 * or -1 on error. A missing optional file clears working_directory. */
int zmd402_dlms_runtime_load(const char *filename, int required,
                         char *working_directory, size_t capacity);
int zmd402_dlms_runtime_initialize(void);

#endif
