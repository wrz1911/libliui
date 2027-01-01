add_executable(libliui_image_c_test test_image_c.c)
target_link_libraries(libliui_image_c_test PRIVATE libliui_image)
target_compile_definitions(libliui_image_c_test PRIVATE
    LIBLIUI_IMAGE_TEST_PNG="${CMAKE_CURRENT_SOURCE_DIR}/png-2x2.png")
libliui_add_test(NAME image.c COMMAND libliui_image_c_test)
set_tests_properties(image.c PROPERTIES TIMEOUT 15)

add_executable(libliui_image_cpp_test test_image_cpp.cpp)
target_link_libraries(libliui_image_cpp_test PRIVATE libliui_image)
target_compile_definitions(libliui_image_cpp_test PRIVATE
    LIBLIUI_IMAGE_TEST_PNG="${CMAKE_CURRENT_SOURCE_DIR}/png-2x2.png")
libliui_add_test(NAME image.cpp COMMAND libliui_image_cpp_test)
set_tests_properties(image.cpp PROPERTIES TIMEOUT 15)

if(LIBLIUI_BUILD_STATIC)
    add_executable(libliui_image_static_c_test test_image_c.c)
    target_link_libraries(libliui_image_static_c_test PRIVATE libliui_image_static)
    target_compile_definitions(libliui_image_static_c_test PRIVATE
        LIBLIUI_IMAGE_TEST_PNG="${CMAKE_CURRENT_SOURCE_DIR}/png-2x2.png")
    set_target_properties(libliui_image_static_c_test PROPERTIES LINKER_LANGUAGE CXX)
    libliui_add_test(NAME image.static_c COMMAND libliui_image_static_c_test)
    set_tests_properties(image.static_c PROPERTIES TIMEOUT 15)

    add_executable(libliui_image_static_cpp_test test_image_cpp.cpp)
    target_link_libraries(libliui_image_static_cpp_test PRIVATE libliui_image_static)
    target_compile_definitions(libliui_image_static_cpp_test PRIVATE
        LIBLIUI_IMAGE_TEST_PNG="${CMAKE_CURRENT_SOURCE_DIR}/png-2x2.png")
    libliui_add_test(NAME image.static_cpp COMMAND libliui_image_static_cpp_test)
    set_tests_properties(image.static_cpp PROPERTIES TIMEOUT 15)
endif()

libliui_add_test(NAME image.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_image>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_image_abi.txt
        -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
set_tests_properties(image.abi_symbols PROPERTIES TIMEOUT 10)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    libliui_add_test(NAME image.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface image
            --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_image_abi_headers.txt)
    set_tests_properties(image.abi_headers PROPERTIES TIMEOUT 20)
endif()
