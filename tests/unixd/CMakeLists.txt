find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME unixd.protocol
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_unixd.py
            $<TARGET_FILE:libliui_unixd>)
    set_tests_properties(unixd.protocol PROPERTIES TIMEOUT 30)
endif()
