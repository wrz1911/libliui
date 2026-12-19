#pragma once

#if defined(_WIN32)
#    if defined(LIBLIUI_TRAY_BUILD)
#        define LIBLIUI_TRAY_API __declspec(dllexport)
#    else
#        define LIBLIUI_TRAY_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_TRAY_API __attribute__((visibility("default")))
#endif
