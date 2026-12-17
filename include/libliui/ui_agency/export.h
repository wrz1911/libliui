#pragma once

#if defined(_WIN32)
#    if defined(LIBLIUI_UI_AGENCY_BUILD)
#        define LIBLIUI_UI_AGENCY_API __declspec(dllexport)
#    else
#        define LIBLIUI_UI_AGENCY_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_UI_AGENCY_API __attribute__((visibility("default")))
#endif
