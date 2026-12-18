#pragma once

#if defined(_WIN32)
#    if defined(LIBLIUI_UI_BUILD)
#        define LIBLIUI_UI_API __declspec(dllexport)
#    else
#        define LIBLIUI_UI_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_UI_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_UI_CALENDAR_BUILD)
#        define LIBLIUI_UI_CALENDAR_API __declspec(dllexport)
#    else
#        define LIBLIUI_UI_CALENDAR_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_UI_CALENDAR_API __attribute__((visibility("default")))
#endif

#if defined(_WIN32)
#    if defined(LIBLIUI_UI_FILE_PICKER_BUILD)
#        define LIBLIUI_UI_FILE_PICKER_API __declspec(dllexport)
#    else
#        define LIBLIUI_UI_FILE_PICKER_API __declspec(dllimport)
#    endif
#else
#    define LIBLIUI_UI_FILE_PICKER_API __attribute__((visibility("default")))
#endif
