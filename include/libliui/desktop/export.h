#pragma once

#if defined(_WIN32)
#    if defined(LIBLIUI_DESKTOP_BUILD)
#        define LIBLIUI_DESKTOP_API __declspec(dllexport)
#    else
#        define LIBLIUI_DESKTOP_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_DESKTOP_API __attribute__((visibility("default")))
#endif
