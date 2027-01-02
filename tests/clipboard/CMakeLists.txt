add_executable(libliui_clipboard_test test_clipboard.cpp)
target_link_libraries(libliui_clipboard_test PRIVATE libliui_clipboard)
libliui_add_test(NAME clipboard.logic COMMAND libliui_clipboard_test)
set_tests_properties(clipboard.logic PROPERTIES TIMEOUT 20)

libliui_add_test(NAME clipboard.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_clipboard>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_clipboard_abi.txt
        -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
set_tests_properties(clipboard.abi_symbols PROPERTIES TIMEOUT 10)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    libliui_add_test(NAME clipboard.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface clipboard
            --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_clipboard_abi_headers.txt)
    set_tests_properties(clipboard.abi_headers PROPERTIES TIMEOUT 20)
endif()
