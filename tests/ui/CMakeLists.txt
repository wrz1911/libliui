add_executable(libliui_ui_core_test test_ui_core.cpp)
target_link_libraries(libliui_ui_core_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_core_test PRIVATE -Wno-keyword-macro)
add_test(NAME ui.core_state COMMAND libliui_ui_core_test)
set_tests_properties(ui.core_state PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_layout_test test_layout.cpp)
target_link_libraries(libliui_ui_layout_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_layout_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
add_test(NAME ui.layout COMMAND libliui_ui_layout_test)
set_tests_properties(ui.layout PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_measure_test test_measure.cpp)
target_link_libraries(libliui_ui_measure_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_measure_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
add_test(NAME ui.measure COMMAND libliui_ui_measure_test)
set_tests_properties(ui.measure PROPERTIES TIMEOUT 30)

add_executable(libliui_ui_focus_test test_focus.cpp)
target_link_libraries(libliui_ui_focus_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_focus_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
add_test(NAME ui.focus COMMAND libliui_ui_focus_test)
set_tests_properties(ui.focus PROPERTIES TIMEOUT 30)

add_executable(libliui_ui_input_test test_input.cpp)
target_link_libraries(libliui_ui_input_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_input_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
add_test(NAME ui.input COMMAND libliui_ui_input_test)
set_tests_properties(ui.input PROPERTIES TIMEOUT 30)
