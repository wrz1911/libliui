#pragma once

#if defined(_WIN32)
#    if defined(LIBLIUI_CLIPBOARD_BUILD)
#        define LIBLIUI_CLIPBOARD_API __declspec(dllexport)
#    else
#        define LIBLIUI_CLIPBOARD_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_CLIPBOARD_API __attribute__((visibility("default")))
#endif
