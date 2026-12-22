add_executable(libliui_ui_file_picker_test file_picker.cpp)
target_link_libraries(libliui_ui_file_picker_test PRIVATE
    libliui_ui_file_picker libliui_core_internal)
target_include_directories(libliui_ui_file_picker_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_ui_file_picker_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
add_test(NAME ui.file_picker COMMAND libliui_ui_file_picker_test)
set_tests_properties(ui.file_picker PROPERTIES TIMEOUT 30)

add_test(NAME ui_file_picker.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_ui_file_picker>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_ui_file_picker_abi.txt
        -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
set_tests_properties(ui_file_picker.abi_symbols PROPERTIES TIMEOUT 10)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME ui_file_picker.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface ui
            --check ${PROJECT_SOURCE_DIR}/tests/ui/expected_ui_abi_headers.txt)
    set_tests_properties(ui_file_picker.abi_headers PROPERTIES TIMEOUT 20)
endif()
libliui_mark_skippable_tests()
