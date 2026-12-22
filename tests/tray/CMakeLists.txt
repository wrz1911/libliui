add_executable(libliui_tray_test test_tray.cpp)
target_link_libraries(libliui_tray_test PRIVATE libliui_tray)

find_program(DBUS_RUN_SESSION dbus-run-session)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(DBUS_RUN_SESSION AND Python3_Interpreter_FOUND)
    add_test(NAME tray.sni
        COMMAND ${DBUS_RUN_SESSION} --
            ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_tray.py
            $<TARGET_FILE:libliui_tray_test>)
    set_tests_properties(tray.sni PROPERTIES TIMEOUT 20)
endif()

add_test(NAME tray.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_tray>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_tray_abi.txt
        -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
set_tests_properties(tray.abi_symbols PROPERTIES TIMEOUT 10)

if(Python3_Interpreter_FOUND)
    add_test(NAME tray.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface tray
            --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_tray_abi_headers.txt)
    set_tests_properties(tray.abi_headers PROPERTIES TIMEOUT 20)
endif()
libliui_mark_skippable_tests()
