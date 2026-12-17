#pragma once

#if defined(_WIN32)
#    if defined(LIBLIUI_AGENCY_ATSPI_BUILD)
#        define LIBLIUI_AGENCY_ATSPI_API __declspec(dllexport)
#    else
#        define LIBLIUI_AGENCY_ATSPI_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_AGENCY_ATSPI_API __attribute__((visibility("default")))
#endif
