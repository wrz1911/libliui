#include "libliui/core/version.h"

extern "C" libliui_version libliui_core_get_version(void) {
    return libliui_version{
        LIBLIUI_CORE_VERSION_MAJOR,
        LIBLIUI_CORE_VERSION_MINOR,
        LIBLIUI_CORE_VERSION_PATCH,
    };
}
