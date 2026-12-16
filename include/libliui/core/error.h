#pragma once

#include "libliui/core/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_result {
    LIBLIUI_RESULT_OK = 0,
    LIBLIUI_RESULT_INVALID_ARGUMENT = 1,
    LIBLIUI_RESULT_UNSUPPORTED = 2,
    LIBLIUI_RESULT_INVALID_STATE = 3,
    LIBLIUI_RESULT_OUT_OF_MEMORY = 4,
    LIBLIUI_RESULT_PLATFORM = 5,
    LIBLIUI_RESULT_INTERNAL = 6
} libliui_result;

/* Static, human-readable diagnostic; never null. Do not use for program logic. */
LIBLIUI_API const char *libliui_core_result_message(libliui_result result);

#ifdef __cplusplus
}
#endif
