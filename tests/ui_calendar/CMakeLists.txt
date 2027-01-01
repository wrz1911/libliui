add_executable(libliui_ui_calendar_test calendar.cpp)
target_link_libraries(libliui_ui_calendar_test PRIVATE libliui_ui_calendar)
libliui_add_test(NAME ui_calendar.core COMMAND libliui_ui_calendar_test)
set_tests_properties(ui_calendar.core PROPERTIES TIMEOUT 30)

add_executable(libliui_ui_calendar_wayland_test wayland.cpp)
target_link_libraries(libliui_ui_calendar_wayland_test PRIVATE
    libliui_ui_calendar Threads::Threads)
libliui_add_test(NAME ui_calendar.wayland
    COMMAND libliui_ui_calendar_wayland_test)
set_tests_properties(ui_calendar.wayland PROPERTIES TIMEOUT 30)

if(LIBLIUI_BUILD_STATIC)
    add_executable(libliui_ui_calendar_static_test calendar.cpp)
    target_link_libraries(libliui_ui_calendar_static_test PRIVATE
        libliui_ui_calendar_static)
    libliui_add_test(NAME ui_calendar.static_core
        COMMAND libliui_ui_calendar_static_test)
    set_tests_properties(ui_calendar.static_core PROPERTIES TIMEOUT 30)
    add_executable(libliui_ui_calendar_static_wayland_test wayland.cpp)
    target_link_libraries(libliui_ui_calendar_static_wayland_test PRIVATE
        libliui_ui_calendar_static Threads::Threads)
    libliui_add_test(NAME ui_calendar.static_wayland
        COMMAND libliui_ui_calendar_static_wayland_test)
    set_tests_properties(ui_calendar.static_wayland PROPERTIES TIMEOUT 30)
endif()

libliui_add_test(NAME ui_calendar.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_ui_calendar>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_ui_calendar_abi.txt
        -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
set_tests_properties(ui_calendar.abi_symbols PROPERTIES TIMEOUT 10)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    libliui_add_test(NAME ui_calendar.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface ui
            --check ${PROJECT_SOURCE_DIR}/tests/ui/expected_ui_abi_headers.txt)
    set_tests_properties(ui_calendar.abi_headers PROPERTIES TIMEOUT 20)
endif()
