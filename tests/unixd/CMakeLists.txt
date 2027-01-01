find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_executable(libliui_unix_client_test test_unix_client.cpp)
    target_link_libraries(libliui_unix_client_test PRIVATE libliui_unix)
    libliui_add_test(NAME unixd.protocol
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_unixd.py
            $<TARGET_FILE:libliui_unixd>
            $<TARGET_FILE:libliui_unix_client_test>)
    set_tests_properties(unixd.protocol PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME unixd.multiclient
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_unixd_multiclient.py
            $<TARGET_FILE:libliui_unixd>)
    set_tests_properties(unixd.multiclient PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME unixd.r7_stability
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_unixd_r7.py
            $<TARGET_FILE:libliui_unixd>)
    set_tests_properties(unixd.r7_stability PROPERTIES TIMEOUT 120)
    libliui_add_test(NAME unixd.r8_mux
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_unixd_r8.py
            $<TARGET_FILE:libliui_unixd>
            $<TARGET_FILE:libliui_unix>)
    set_tests_properties(unixd.r8_mux PROPERTIES TIMEOUT 90)
endif()
