#pragma once

#if defined(_WIN32)
#    if defined(LIBLIUI_ICONS_BUILD)
#        define LIBLIUI_ICONS_API __declspec(dllexport)
#    else
#        define LIBLIUI_ICONS_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_ICONS_API __attribute__((visibility("default")))
#endif
