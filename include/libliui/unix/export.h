#pragma once

#if defined(_WIN32)
#    if defined(LIBLIUI_UNIX_BUILD)
#        define LIBLIUI_UNIX_API __declspec(dllexport)
#    else
#        define LIBLIUI_UNIX_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_UNIX_API __attribute__((visibility("default")))
#endif
