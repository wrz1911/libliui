add_executable(libliui_desktop_test test_desktop_session.cpp)
target_link_libraries(libliui_desktop_test PRIVATE libliui_desktop)
target_compile_options(libliui_desktop_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers)

add_executable(libliui_desktop_eis_fixture test_desktop_eis_fixture.cpp)
target_link_libraries(libliui_desktop_eis_fixture PRIVATE
    PkgConfig::DESKTOP_EIS)
target_compile_options(libliui_desktop_eis_fixture PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers)

add_executable(libliui_desktop_encode_test test_desktop_encode.cpp)
target_link_libraries(libliui_desktop_encode_test PRIVATE
    libliui_desktop PkgConfig::DESKTOP_PNG
    PkgConfig::DESKTOP_TURBOJPEG)
target_compile_options(libliui_desktop_encode_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers)
libliui_add_test(NAME desktop.encode COMMAND libliui_desktop_encode_test)
set_tests_properties(desktop.encode PROPERTIES TIMEOUT 20)

add_executable(libliui_desktop_ocr_test test_desktop_ocr.cpp)
target_link_libraries(libliui_desktop_ocr_test PRIVATE
    libliui_desktop PkgConfig::DESKTOP_PNG)
target_compile_options(libliui_desktop_ocr_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers)
libliui_add_test(NAME desktop.ocr
    COMMAND libliui_desktop_ocr_test
        ${CMAKE_CURRENT_SOURCE_DIR}/ocr-hello.png)
set_tests_properties(desktop.ocr PROPERTIES TIMEOUT 30)

add_executable(libliui_desktop_keys_test test_desktop_keys.cpp)
target_link_libraries(libliui_desktop_keys_test PRIVATE libliui_desktop)
target_compile_options(libliui_desktop_keys_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers)
libliui_add_test(NAME desktop.keys COMMAND libliui_desktop_keys_test)
set_tests_properties(desktop.keys PROPERTIES TIMEOUT 20)

find_program(DBUS_RUN_SESSION dbus-run-session)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(DBUS_RUN_SESSION AND Python3_Interpreter_FOUND)
    foreach(mode success cancel partial closed fd window window_bad text eis)
        libliui_add_test(NAME desktop.portal_${mode}
            COMMAND ${DBUS_RUN_SESSION} --
                ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_desktop_portal.py
                $<TARGET_FILE:libliui_desktop_test>
                ${mode}
                $<TARGET_FILE:libliui_desktop_eis_fixture>)
        set_tests_properties(desktop.portal_${mode} PROPERTIES TIMEOUT 20)
    endforeach()
endif()

libliui_add_test(NAME desktop.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_desktop>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_desktop_abi.txt
        -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
set_tests_properties(desktop.abi_symbols PROPERTIES TIMEOUT 10)

if(Python3_Interpreter_FOUND)
    libliui_add_test(NAME desktop.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface desktop
            --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_desktop_abi_headers.txt)
    set_tests_properties(desktop.abi_headers PROPERTIES TIMEOUT 20)
endif()
