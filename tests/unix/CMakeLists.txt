add_executable(libliui_unix_test test_unix.cpp)
target_link_libraries(libliui_unix_test PRIVATE libliui_unix)
add_test(NAME unix.shell COMMAND libliui_unix_test)
set_tests_properties(unix.shell PROPERTIES TIMEOUT 30)

add_test(NAME unix.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_unix>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_unix_abi.txt
        -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
set_tests_properties(unix.abi_symbols PROPERTIES TIMEOUT 10)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME unix.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface unix
            --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_unix_abi_headers.txt)
    set_tests_properties(unix.abi_headers PROPERTIES TIMEOUT 20)
endif()
libliui_mark_skippable_tests()
