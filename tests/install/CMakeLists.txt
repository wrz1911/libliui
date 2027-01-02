cmake_minimum_required(VERSION 4.0)
project(libliui_install_smoke LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(CTest)
if(NOT COMMAND libliui_add_test)
    # Standalone external consumer configure (scripts/install_smoke.sh).
    function(libliui_add_test)
        cmake_parse_arguments(ARG "" "NAME" "COMMAND" ${ARGN})
        add_test(NAME ${ARG_NAME} COMMAND ${ARG_COMMAND})
    endfunction()
endif()
find_package(libliui CONFIG REQUIRED)

# Guard against component _FOUND flags drifting from exported targets.
foreach(comp IN ITEMS core ui log agency agency_atspi agency_host ui_agency
        canvas_agency image net unix desktop tray clipboard icons ui_calendar
        ui_file_picker)
    if(TARGET libliui::${comp} AND NOT libliui_${comp}_FOUND)
        message(FATAL_ERROR "target libliui::${comp} exists but libliui_${comp}_FOUND is false")
    endif()
    if(libliui_${comp}_FOUND AND NOT TARGET libliui::${comp})
        message(FATAL_ERROR "libliui_${comp}_FOUND is true but target libliui::${comp} missing")
    endif()
endforeach()

add_executable(smoke_core_c core_c.c)
set_target_properties(smoke_core_c PROPERTIES C_STANDARD 11)
target_link_libraries(smoke_core_c PRIVATE libliui::core)
libliui_add_test(NAME smoke_core_c COMMAND smoke_core_c)

add_executable(smoke_core_cpp_shared core_cpp.cpp)
target_link_libraries(smoke_core_cpp_shared PRIVATE libliui::core)
libliui_add_test(NAME smoke_core_cpp_shared COMMAND smoke_core_cpp_shared)

if(TARGET libliui::ui)
    add_executable(smoke_ui_cpp_shared ui_cpp.cpp)
    target_link_libraries(smoke_ui_cpp_shared PRIVATE libliui::ui)
    libliui_add_test(NAME smoke_ui_cpp_shared COMMAND smoke_ui_cpp_shared)
endif()

if(TARGET libliui::unix)
    add_executable(smoke_unix_cpp_shared unix_cpp.cpp)
    target_link_libraries(smoke_unix_cpp_shared PRIVATE libliui::unix)
    libliui_add_test(NAME smoke_unix_cpp_shared COMMAND smoke_unix_cpp_shared)
endif()

if(TARGET libliui::ui_file_picker)
    if(NOT libliui_ui_file_picker_FOUND)
        message(FATAL_ERROR
            "libliuiConfig did not mark libliui_ui_file_picker_FOUND")
    endif()
    add_executable(smoke_ui_file_picker_cpp_shared ui_file_picker_cpp.cpp)
    target_link_libraries(smoke_ui_file_picker_cpp_shared PRIVATE
        libliui::ui_file_picker)
    libliui_add_test(NAME smoke_ui_file_picker_cpp_shared
        COMMAND smoke_ui_file_picker_cpp_shared)
endif()

if(TARGET libliui::media_metadata)
    add_executable(smoke_media_cpp_shared media_cpp.cpp)
    target_link_libraries(smoke_media_cpp_shared PRIVATE
        libliui::media_metadata)
    libliui_add_test(NAME smoke_media_cpp_shared COMMAND smoke_media_cpp_shared)
endif()

if(LIBLIUI_SMOKE_STATIC AND TARGET libliui::core_static)
    add_executable(smoke_core_cpp_static core_cpp.cpp)
    target_link_libraries(smoke_core_cpp_static PRIVATE
        libliui::core_static)
    libliui_add_test(NAME smoke_core_cpp_static COMMAND smoke_core_cpp_static)
endif()

if(LIBLIUI_SMOKE_STATIC AND TARGET libliui::ui_static)
    add_executable(smoke_ui_cpp_static ui_cpp.cpp)
    target_link_libraries(smoke_ui_cpp_static PRIVATE libliui::ui_static)
    libliui_add_test(NAME smoke_ui_cpp_static COMMAND smoke_ui_cpp_static)
endif()

if(LIBLIUI_SMOKE_STATIC AND TARGET libliui::ui_file_picker_static)
    if(NOT libliui_ui_file_picker_static_FOUND)
        message(FATAL_ERROR
            "libliuiConfig did not mark libliui_ui_file_picker_static_FOUND")
    endif()
    add_executable(smoke_ui_file_picker_cpp_static ui_file_picker_cpp.cpp)
    target_link_libraries(smoke_ui_file_picker_cpp_static PRIVATE
        libliui::ui_file_picker_static)
    libliui_add_test(NAME smoke_ui_file_picker_cpp_static
        COMMAND smoke_ui_file_picker_cpp_static)
endif()

if(LIBLIUI_SMOKE_STATIC AND TARGET libliui::media_metadata_static)
    add_executable(smoke_media_cpp_static media_cpp.cpp)
    target_link_libraries(smoke_media_cpp_static PRIVATE
        libliui::media_metadata_static)
    libliui_add_test(NAME smoke_media_cpp_static COMMAND smoke_media_cpp_static)
endif()

if(LIBLIUI_SMOKE_STATIC AND TARGET libliui::agency_static AND
   TARGET libliui::agency_atspi_static AND
   TARGET libliui::agency_host_static AND
   TARGET libliui::ui_agency_static AND
   TARGET libliui::canvas_agency_static)
    add_executable(smoke_agency_static agency_static.cpp)
    target_link_libraries(smoke_agency_static PRIVATE
        libliui::agency_static libliui::agency_atspi_static
        libliui::agency_host_static libliui::ui_agency_static
        libliui::canvas_agency_static)
    libliui_add_test(NAME smoke_agency_static COMMAND smoke_agency_static)
endif()

if(LIBLIUI_SMOKE_STATIC AND TARGET libliui::unix_static)
    add_executable(smoke_unix_static unix_static.cpp)
    target_link_libraries(smoke_unix_static PRIVATE libliui::unix_static)
    libliui_add_test(NAME smoke_unix_static COMMAND smoke_unix_static)
endif()

if(LIBLIUI_SMOKE_STATIC AND TARGET libliui::desktop_static)
    add_executable(smoke_desktop_static desktop_static.cpp)
    target_link_libraries(smoke_desktop_static PRIVATE
        libliui::desktop_static)
    libliui_add_test(NAME smoke_desktop_static COMMAND smoke_desktop_static)
endif()

if(LIBLIUI_SMOKE_STATIC AND TARGET libliui::tray_static)
    add_executable(smoke_tray_static tray_static.cpp)
    target_link_libraries(smoke_tray_static PRIVATE libliui::tray_static)
    libliui_add_test(NAME smoke_tray_static COMMAND smoke_tray_static)
endif()
