#include "libliui/core/error.h"

#include <cstdint>

static_assert(sizeof(libliui_result) == sizeof(std::uint32_t),
              "libliui_result must stay a 32-bit C enum ABI");

extern "C" const char *libliui_core_result_message(std::uint32_t result) {
    switch (result) {
    case LIBLIUI_RESULT_OK:
        return "ok";
    case LIBLIUI_RESULT_INVALID_ARGUMENT:
        return "invalid argument";
    case LIBLIUI_RESULT_UNSUPPORTED:
        return "unsupported";
    case LIBLIUI_RESULT_INVALID_STATE:
        return "invalid state";
    case LIBLIUI_RESULT_OUT_OF_MEMORY:
        return "out of memory";
    case LIBLIUI_RESULT_PLATFORM:
        return "platform error";
    case LIBLIUI_RESULT_INTERNAL:
        return "internal error";
    case LIBLIUI_RESULT_PERMISSION_DENIED:
        return "permission denied";
    case LIBLIUI_RESULT_LIMIT_EXCEEDED:
        return "limit exceeded";
    case LIBLIUI_RESULT_TIMEOUT:
        return "timeout";
    }
    return "unknown result";
}
