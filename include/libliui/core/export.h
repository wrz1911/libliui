#pragma once

#if defined(_WIN32)
#    if defined(LIBLIUI_CORE_BUILD)
#        define LIBLIUI_API __declspec(dllexport)
#    else
#        define LIBLIUI_API __declspec(dllimport)
#    endif
#    define LIBLIUI_CALL __cdecl
#else
#    define LIBLIUI_API __attribute__((visibility("default")))
#    define LIBLIUI_CALL
#endif
