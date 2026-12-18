add_executable(libliui_touch_e2e_test touch_e2e.cpp)
target_link_libraries(libliui_touch_e2e_test PRIVATE
    libliui_core Threads::Threads)

add_executable(libliui_pointer_e2e_test pointer_e2e.cpp)
target_link_libraries(libliui_pointer_e2e_test PRIVATE
    libliui_core Threads::Threads)

add_executable(libliui_drag_e2e_test drag_e2e.cpp)
target_link_libraries(libliui_drag_e2e_test PRIVATE
    libliui_core Threads::Threads)

add_executable(libliui_color_e2e_test color_e2e.cpp)
target_link_libraries(libliui_color_e2e_test PRIVATE
    libliui_core Threads::Threads)

add_executable(libliui_hdr_raw_verify_test hdr_raw_verify.cpp)
target_link_libraries(libliui_hdr_raw_verify_test PRIVATE
    libliui_core libliui_core_internal Threads::Threads)
target_include_directories(libliui_hdr_raw_verify_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_hdr_raw_verify_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)

add_executable(libliui_color_output_e2e_test color_output_e2e.cpp)
target_link_libraries(libliui_color_output_e2e_test PRIVATE
    libliui_core Threads::Threads)

add_executable(libliui_preferred_color_e2e_test preferred_color_e2e.cpp)
target_link_libraries(libliui_preferred_color_e2e_test PRIVATE
    libliui_core Threads::Threads)

add_executable(libliui_color_icc_e2e_test color_icc_e2e.cpp)
target_link_libraries(libliui_color_icc_e2e_test PRIVATE
    libliui_core Threads::Threads)

add_executable(libliui_fake_input_injector fake_input_injector.cpp)
add_wayland_protocols(libliui_fake_input_injector
    ${PROJECT_SOURCE_DIR}/protocols/fake-input.xml)
target_link_libraries(libliui_fake_input_injector PRIVATE
    PkgConfig::WAYLAND_CLIENT Threads::Threads)
