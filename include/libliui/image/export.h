#pragma once

#if defined(_WIN32)
#    if defined(LIBLIUI_IMAGE_BUILD)
#        define LIBLIUI_IMAGE_API __declspec(dllexport)
#    else
#        define LIBLIUI_IMAGE_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_IMAGE_API __attribute__((visibility("default")))
#endif
