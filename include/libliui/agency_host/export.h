#pragma once

#if defined(_WIN32)
#    if defined(LIBLIUI_AGENCY_HOST_BUILD)
#        define LIBLIUI_AGENCY_HOST_API __declspec(dllexport)
#    else
#        define LIBLIUI_AGENCY_HOST_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_AGENCY_HOST_API __attribute__((visibility("default")))
#endif
