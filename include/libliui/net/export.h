#pragma once

#if defined(_WIN32)
#    if defined(LIBLIUI_NET_BUILD)
#        define LIBLIUI_NET_API __declspec(dllexport)
#    else
#        define LIBLIUI_NET_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_NET_API __attribute__((visibility("default")))
#endif
