add_executable(libliui_net_http_test test_net.cpp)
target_link_libraries(libliui_net_http_test PRIVATE
    libliui_net Threads::Threads)
libliui_add_test(NAME net.http COMMAND libliui_net_http_test)
set_tests_properties(net.http PROPERTIES TIMEOUT 30)

add_executable(libliui_net_http_r10_test test_net_r10.cpp)
target_link_libraries(libliui_net_http_r10_test PRIVATE
    libliui_net Threads::Threads)
libliui_add_test(NAME net.http_r10 COMMAND libliui_net_http_r10_test)
set_tests_properties(net.http_r10 PROPERTIES TIMEOUT 30)

if(LIBLIUI_BUILD_STATIC)
    add_executable(libliui_net_static_http_test test_net.cpp)
    target_link_libraries(libliui_net_static_http_test PRIVATE
        libliui_net_static Threads::Threads)
    libliui_add_test(NAME net.static_http COMMAND libliui_net_static_http_test)
    set_tests_properties(net.static_http PROPERTIES TIMEOUT 30)
endif()

libliui_add_test(NAME net.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_net>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_net_abi.txt
        -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
set_tests_properties(net.abi_symbols PROPERTIES TIMEOUT 10)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    libliui_add_test(NAME net.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface net
            --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_net_abi_headers.txt)
    set_tests_properties(net.abi_headers PROPERTIES TIMEOUT 20)
endif()
