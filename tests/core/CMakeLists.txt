add_executable(libliui_core_c_abi_test test_c_abi.c)
target_link_libraries(libliui_core_c_abi_test PRIVATE libliui_core)
add_test(NAME core.c_abi COMMAND libliui_core_c_abi_test)
set_tests_properties(core.c_abi PROPERTIES TIMEOUT 15)

add_executable(libliui_core_cpp_test test_cpp_application.cpp)
target_link_libraries(libliui_core_cpp_test PRIVATE libliui_core Threads::Threads)
add_test(NAME core.cpp_application COMMAND libliui_core_cpp_test)
set_tests_properties(core.cpp_application PROPERTIES TIMEOUT 15)
