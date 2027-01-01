add_executable(libliui_media_ui_test now_playing.cpp)
target_link_libraries(libliui_media_ui_test PRIVATE libliui_media_ui)
libliui_add_test(NAME media_ui.now_playing COMMAND libliui_media_ui_test)
set_tests_properties(media_ui.now_playing PROPERTIES TIMEOUT 30)

if(LIBLIUI_BUILD_STATIC)
    add_executable(libliui_media_ui_static_test now_playing.cpp)
    target_link_libraries(libliui_media_ui_static_test PRIVATE
        libliui_media_ui_static)
    libliui_add_test(NAME media_ui.static_now_playing
        COMMAND libliui_media_ui_static_test)
    set_tests_properties(media_ui.static_now_playing PROPERTIES TIMEOUT 30)
endif()

libliui_add_test(NAME media_ui.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_media_ui>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_media_ui_abi.txt
        -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
set_tests_properties(media_ui.abi_symbols PROPERTIES TIMEOUT 10)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    libliui_add_test(NAME media_ui.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface media
            --check ${PROJECT_SOURCE_DIR}/tests/media/expected_media_core_abi_headers.txt)
    set_tests_properties(media_ui.abi_headers PROPERTIES TIMEOUT 20)
endif()
