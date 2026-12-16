#pragma once

#include <stdint.h>

#include "libliui/core/export.h"

/* C ABI and package version. The C ABI major is the compatibility boundary. */
#define LIBLIUI_CORE_ABI_MAJOR 0
#define LIBLIUI_CORE_ABI_MINOR 1
#define LIBLIUI_CORE_VERSION_MAJOR 0
#define LIBLIUI_CORE_VERSION_MINOR 1
#define LIBLIUI_CORE_VERSION_PATCH 0

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_version {
    uint32_t major;
    uint32_t minor;
    uint32_t patch;
} libliui_version;

/* Returns the runtime package version. The result is stable for the process lifetime. */
LIBLIUI_API libliui_version libliui_core_get_version(void);

#ifdef __cplusplus
}
#endif
