add_executable(libliui_icons_svg_test test_icons.cpp)
target_link_libraries(libliui_icons_svg_test PRIVATE libliui_icons)
libliui_add_test(NAME icons.svg COMMAND libliui_icons_svg_test)
set_tests_properties(icons.svg PROPERTIES TIMEOUT 20)

if(LIBLIUI_BUILD_STATIC)
    add_executable(libliui_icons_static_svg_test test_icons.cpp)
    target_link_libraries(libliui_icons_static_svg_test PRIVATE
        libliui_icons_static)
    libliui_add_test(NAME icons.static_svg COMMAND libliui_icons_static_svg_test)
    set_tests_properties(icons.static_svg PROPERTIES TIMEOUT 20)
endif()

libliui_add_test(NAME icons.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_icons>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_icons_abi.txt
        -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
set_tests_properties(icons.abi_symbols PROPERTIES TIMEOUT 10)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    libliui_add_test(NAME icons.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface icons
            --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_icons_abi_headers.txt)
    set_tests_properties(icons.abi_headers PROPERTIES TIMEOUT 20)
endif()
