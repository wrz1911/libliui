add_executable(libliui_core_c_abi_test test_c_abi.c)
target_link_libraries(libliui_core_c_abi_test PRIVATE libliui_core)
libliui_add_test(NAME core.c_abi COMMAND libliui_core_c_abi_test)
set_tests_properties(core.c_abi PROPERTIES TIMEOUT 15)
set_tests_properties(core.c_abi PROPERTIES ENVIRONMENT
    "WAYLAND_DISPLAY=libliui-unit-test-no-socket;XDG_RUNTIME_DIR=${CMAKE_CURRENT_BINARY_DIR}")

add_executable(libliui_core_base64_test base64_test.cpp)
target_include_directories(libliui_core_base64_test PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_include_directories(libliui_core_base64_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core/detail)
libliui_add_test(NAME core.base64 COMMAND libliui_core_base64_test)
set_tests_properties(core.base64 PROPERTIES TIMEOUT 10)

add_executable(libliui_core_cpp_test test_cpp_application.cpp
    test_text_layout.cpp test_color_pipeline.cpp)
target_link_libraries(libliui_core_cpp_test PRIVATE libliui_core libliui_core_internal Threads::Threads)
target_include_directories(libliui_core_cpp_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_core_cpp_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.cpp_application COMMAND libliui_core_cpp_test)
set_tests_properties(core.cpp_application PROPERTIES TIMEOUT 15)
set_tests_properties(core.cpp_application PROPERTIES ENVIRONMENT
    "WAYLAND_DISPLAY=libliui-unit-test-no-socket;XDG_RUNTIME_DIR=${CMAKE_CURRENT_BINARY_DIR}")

add_executable(libliui_core_gfx_error_test test_gfx_error.cpp)
target_link_libraries(libliui_core_gfx_error_test PRIVATE libliui_core_internal)
target_include_directories(libliui_core_gfx_error_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_core_gfx_error_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.gfx_error COMMAND libliui_core_gfx_error_test)
set_tests_properties(core.gfx_error PROPERTIES TIMEOUT 15)

add_executable(libliui_core_input_wayland_test test_input_wayland.cpp)
target_link_libraries(libliui_core_input_wayland_test PRIVATE libliui_core libliui_core_internal)
target_include_directories(libliui_core_input_wayland_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_core_input_wayland_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.input_wayland COMMAND libliui_core_input_wayland_test)
set_tests_properties(core.input_wayland PROPERTIES TIMEOUT 30)

add_executable(libliui_agency_stdio_fixture agency_stdio_fixture.cpp)
target_link_libraries(libliui_agency_stdio_fixture PRIVATE libliui_agency)
target_compile_options(libliui_agency_stdio_fixture PRIVATE
    -Wno-keyword-macro)

add_executable(libliui_agency_unix_fixture agency_unix_fixture.cpp)
target_link_libraries(libliui_agency_unix_fixture PRIVATE libliui_agency)
target_compile_options(libliui_agency_unix_fixture PRIVATE
    -Wno-keyword-macro)

add_executable(libliui_agency_server_fixture agency_server_fixture.cpp)
target_link_libraries(libliui_agency_server_fixture PRIVATE libliui_agency)
target_compile_options(libliui_agency_server_fixture PRIVATE
    -Wno-keyword-macro)

add_executable(libliui_agency_host_c_abi_test test_agency_host.c)
target_link_libraries(libliui_agency_host_c_abi_test PRIVATE libliui_agency_host)
set_target_properties(libliui_agency_host_c_abi_test PROPERTIES LINKER_LANGUAGE CXX)
libliui_add_test(NAME agency_host.c_abi COMMAND libliui_agency_host_c_abi_test)
set_tests_properties(agency_host.c_abi PROPERTIES TIMEOUT 15)

add_executable(libliui_agency_c_abi_test test_agency_c_abi.c)
target_link_libraries(libliui_agency_c_abi_test PRIVATE libliui_agency)
set_target_properties(libliui_agency_c_abi_test PROPERTIES LINKER_LANGUAGE CXX)
libliui_add_test(NAME agency.c_abi COMMAND libliui_agency_c_abi_test)
set_tests_properties(agency.c_abi PROPERTIES TIMEOUT 15)
add_executable(libliui_agency_03_test agency_03_test.cpp)
target_link_libraries(libliui_agency_03_test PRIVATE libliui_agency libliui_agency_internal Threads::Threads)
target_include_directories(libliui_agency_03_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core/detail
    ${PROJECT_SOURCE_DIR}/src/core)
target_compile_options(libliui_agency_03_test PRIVATE -Wno-missing-field-initializers)
libliui_add_test(NAME agency.v03 COMMAND libliui_agency_03_test)
set_tests_properties(agency.v03 PROPERTIES TIMEOUT 30)

add_executable(libliui_ui_agency_c_abi_test test_ui_agency_c_abi.c)
target_link_libraries(libliui_ui_agency_c_abi_test PRIVATE
    libliui_ui_agency libliui_agency)
set_target_properties(libliui_ui_agency_c_abi_test PROPERTIES
    LINKER_LANGUAGE CXX)
libliui_add_test(NAME ui_agency.c_abi COMMAND libliui_ui_agency_c_abi_test)
set_tests_properties(ui_agency.c_abi PROPERTIES TIMEOUT 15)

add_executable(libliui_canvas_core_offscreen_test test_canvas_core_offscreen.cpp)
target_link_libraries(libliui_canvas_core_offscreen_test PRIVATE
    libliui_core libliui_core_internal libliui_agency libliui_canvas_agency)
target_include_directories(libliui_canvas_core_offscreen_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_canvas_core_offscreen_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
add_shaders(libliui_canvas_core_offscreen_test
    tests/shaders/material_swap.frag
    tests/shaders/material_extra.frag
    tests/shaders/material_texture.frag
    tests/shaders/material_uniform.frag
    tests/shaders/material_mirror.vert
    tests/shaders/material_sample.frag
    tests/shaders/material_ubo.frag
    tests/shaders/material_wrap.frag
    tests/shaders/material_lod.frag
    tests/shaders/material_vertex_ubo.vert)
libliui_add_test(NAME core.canvas_core_offscreen
    COMMAND libliui_canvas_core_offscreen_test)
set_tests_properties(core.canvas_core_offscreen PROPERTIES TIMEOUT 30)

add_executable(libliui_xun_accessibility_test test_xun_accessibility.cpp)
target_link_libraries(libliui_xun_accessibility_test PRIVATE libliui_ui)
if(TARGET libliui_ui_agency)
    target_link_libraries(libliui_xun_accessibility_test PRIVATE libliui_ui_agency)
    target_compile_definitions(libliui_xun_accessibility_test PRIVATE
        LIBLIUI_XUN_TEST_WORLD=1)
endif()
target_compile_options(libliui_xun_accessibility_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.xun_accessibility COMMAND libliui_xun_accessibility_test)
set_tests_properties(core.xun_accessibility PROPERTIES TIMEOUT 15)

add_executable(libliui_xun_interaction_test test_xun_interaction.cpp)
target_link_libraries(libliui_xun_interaction_test PRIVATE libliui_ui)
target_compile_options(libliui_xun_interaction_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.xun_interaction COMMAND libliui_xun_interaction_test)
set_tests_properties(core.xun_interaction PROPERTIES TIMEOUT 15)

add_executable(libliui_xun_test test_xun.cpp test_xun_header_tu.cpp)
target_link_libraries(libliui_xun_test PRIVATE libliui_ui)
target_compile_options(libliui_xun_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.xun COMMAND libliui_xun_test)
set_tests_properties(core.xun PROPERTIES TIMEOUT 30)

add_executable(libliui_xun_draw_test test_xun_draw.cpp)
target_link_libraries(libliui_xun_draw_test PRIVATE
    libliui_core libliui_core_internal libliui_ui)
target_include_directories(libliui_xun_draw_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_xun_draw_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.xun_draw COMMAND libliui_xun_draw_test)
set_tests_properties(core.xun_draw PROPERTIES TIMEOUT 30)

add_executable(libliui_xun_json_test test_xun_json.cpp)
target_link_libraries(libliui_xun_json_test PRIVATE libliui_ui)
target_compile_options(libliui_xun_json_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.xun_json COMMAND libliui_xun_json_test)
set_tests_properties(core.xun_json PROPERTIES TIMEOUT 30)

add_executable(libliui_core_text_object_test test_text_object.cpp)
target_link_libraries(libliui_core_text_object_test PRIVATE libliui_core)
libliui_add_test(NAME core.text_object COMMAND libliui_core_text_object_test)
set_tests_properties(core.text_object PROPERTIES TIMEOUT 30)

libliui_add_test(NAME acceptance.canvas_public
    COMMAND libliui_agent_canvas_acceptance)
set_tests_properties(acceptance.canvas_public PROPERTIES TIMEOUT 30)
libliui_add_test(NAME acceptance.canvas_agency
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_canvas_acceptance_agency.py
        $<TARGET_FILE:libliui_agent_canvas_acceptance>)
set_tests_properties(acceptance.canvas_agency PROPERTIES TIMEOUT 30)
if(TARGET libliui_image)
    set_tests_properties(acceptance.canvas_agency
        PROPERTIES ENVIRONMENT "LIBLIUI_EXPECT_PNG=1")
endif()
libliui_add_test(NAME acceptance.canvas_atspi
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_canvas_acceptance_atspi.py
        $<TARGET_FILE:libliui_agent_canvas_acceptance>)
set_tests_properties(acceptance.canvas_atspi PROPERTIES TIMEOUT 30)

libliui_add_test(NAME acceptance.agency_render
    COMMAND libliui_agency_window_render_demo)
set_tests_properties(acceptance.agency_render PROPERTIES TIMEOUT 30)

add_executable(libliui_core_path_test test_path.cpp)
target_link_libraries(libliui_core_path_test PRIVATE libliui_core libliui_core_internal)
target_include_directories(libliui_core_path_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_core_path_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.path COMMAND libliui_core_path_test)
set_tests_properties(core.path PROPERTIES TIMEOUT 15)

add_executable(libliui_agency_atspi_test test_agency_atspi.cpp)
add_executable(libliui_agency_atspi_fixture agency_atspi_fixture.cpp)
target_link_libraries(libliui_agency_atspi_fixture PRIVATE
    libliui_agency_atspi libliui_agency nlohmann_json::nlohmann_json)
target_compile_options(libliui_agency_atspi_fixture PRIVATE
    -Wno-missing-field-initializers
    -Wno-keyword-macro)
target_link_libraries(libliui_agency_atspi_test PRIVATE
    libliui_agency_atspi libliui_agency)
target_compile_options(libliui_agency_atspi_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME agency.atspi_api COMMAND libliui_agency_atspi_test)
set_tests_properties(agency.atspi_api PROPERTIES TIMEOUT 20)

add_executable(libliui_agency_world_test test_agency.cpp)
target_link_libraries(libliui_agency_world_test PRIVATE libliui_agency_internal)
target_include_directories(libliui_agency_world_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_agency_world_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.agency_world COMMAND libliui_agency_world_test)
set_tests_properties(core.agency_world PROPERTIES TIMEOUT 15)

add_executable(libliui_agency_r11_test agency_r11_test.cpp)
target_link_libraries(libliui_agency_r11_test PRIVATE
    libliui_agency libliui_agency_internal nlohmann_json::nlohmann_json Threads::Threads)
target_include_directories(libliui_agency_r11_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src/core/detail)
add_executable(libliui_log_r12_test log_r12_test.cpp)
target_link_libraries(libliui_log_r12_test PRIVATE libliui_log Threads::Threads)
target_compile_features(libliui_log_r12_test PRIVATE cxx_std_26)
libliui_add_test(NAME core.log_r12 COMMAND libliui_log_r12_test)
set_tests_properties(core.log_r12 PROPERTIES TIMEOUT 30)

libliui_add_test(NAME agency.r11 COMMAND libliui_agency_r11_test)
set_tests_properties(agency.r11 PROPERTIES TIMEOUT 45)

add_executable(libliui_agency_text_surface_test test_agency_text_surface.cpp)
target_link_libraries(libliui_agency_text_surface_test PRIVATE
    libliui_agency nlohmann_json::nlohmann_json)
target_compile_options(libliui_agency_text_surface_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME agency.text_surface COMMAND libliui_agency_text_surface_test)
set_tests_properties(agency.text_surface PROPERTIES TIMEOUT 15)

add_executable(libliui_agency_frame_snapshot_test
    test_agency_frame_snapshot.cpp)
target_link_libraries(libliui_agency_frame_snapshot_test PRIVATE
    libliui_agency nlohmann_json::nlohmann_json)
target_include_directories(libliui_agency_frame_snapshot_test PRIVATE
    ${PROJECT_SOURCE_DIR}/examples/common)
target_compile_options(libliui_agency_frame_snapshot_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.agency_frame_snapshot
    COMMAND libliui_agency_frame_snapshot_test)
set_tests_properties(core.agency_frame_snapshot PROPERTIES TIMEOUT 15)

add_executable(libliui_core_color_wayland_test test_color_wayland.cpp)
target_link_libraries(libliui_core_color_wayland_test PRIVATE libliui_core)
target_compile_options(libliui_core_color_wayland_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.color_wayland COMMAND libliui_core_color_wayland_test)
set_tests_properties(core.color_wayland PROPERTIES TIMEOUT 20)

add_executable(libliui_core_popup_wayland_test test_popup_wayland.cpp)
target_link_libraries(libliui_core_popup_wayland_test PRIVATE libliui_core)
target_compile_options(libliui_core_popup_wayland_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.popup_wayland COMMAND libliui_core_popup_wayland_test)
set_tests_properties(core.popup_wayland PROPERTIES TIMEOUT 20)

add_executable(libliui_core_popup_c_test test_popup_c.c)
target_link_libraries(libliui_core_popup_c_test PRIVATE libliui_core)
libliui_add_test(NAME core.popup_c COMMAND libliui_core_popup_c_test)
set_tests_properties(core.popup_c PROPERTIES TIMEOUT 15)

add_executable(libliui_core_layer_wayland_test test_layer_wayland.cpp)
target_link_libraries(libliui_core_layer_wayland_test PRIVATE libliui_core)
target_compile_options(libliui_core_layer_wayland_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)

add_executable(libliui_core_window_state_test test_window_state.cpp)
target_link_libraries(libliui_core_window_state_test PRIVATE libliui_core libliui_core_internal)
target_include_directories(libliui_core_window_state_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_core_window_state_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.window_state COMMAND libliui_core_window_state_test)
set_tests_properties(core.window_state PROPERTIES TIMEOUT 30)

add_executable(libliui_core_background_blur_test test_background_blur.cpp)
target_link_libraries(libliui_core_background_blur_test PRIVATE
    libliui_core libliui_core_internal)
target_include_directories(libliui_core_background_blur_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_core_background_blur_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.background_blur_wayland
    COMMAND libliui_core_background_blur_test)
set_tests_properties(core.background_blur_wayland PROPERTIES TIMEOUT 20)

add_executable(libliui_core_canvas_wayland_test test_canvas_wayland.cpp)
target_link_libraries(libliui_core_canvas_wayland_test PRIVATE libliui_core libliui_core_internal)
target_include_directories(libliui_core_canvas_wayland_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_core_canvas_wayland_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.canvas_wayland COMMAND libliui_core_canvas_wayland_test)
set_tests_properties(core.canvas_wayland PROPERTIES TIMEOUT 30)

add_executable(libliui_core_gfx_device_lost_test test_gfx_device_lost.cpp)
target_link_libraries(libliui_core_gfx_device_lost_test PRIVATE
    libliui_core libliui_core_internal)
target_include_directories(libliui_core_gfx_device_lost_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_core_gfx_device_lost_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.gfx_device_lost COMMAND libliui_core_gfx_device_lost_test)
set_tests_properties(core.gfx_device_lost PROPERTIES TIMEOUT 30)

add_executable(libliui_core_primary_selection_test test_primary_selection.cpp)
target_link_libraries(libliui_core_primary_selection_test PRIVATE libliui_core libliui_core_internal)
target_include_directories(libliui_core_primary_selection_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_core_primary_selection_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME core.primary_selection COMMAND libliui_core_primary_selection_test)
set_tests_properties(core.primary_selection PROPERTIES TIMEOUT 30)

add_executable(libliui_core_system_appearance_test test_system_appearance.cpp)
target_link_libraries(libliui_core_system_appearance_test PRIVATE libliui_core_internal)
target_include_directories(libliui_core_system_appearance_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
libliui_add_test(NAME core.system_appearance COMMAND libliui_core_system_appearance_test)
set_tests_properties(core.system_appearance PROPERTIES TIMEOUT 10)

add_executable(libliui_core_color_scheme_test test_color_scheme_api.cpp)
target_link_libraries(libliui_core_color_scheme_test PRIVATE libliui_core)
libliui_add_test(NAME core.color_scheme_api COMMAND libliui_core_color_scheme_test)
set_tests_properties(core.color_scheme_api PROPERTIES TIMEOUT 15)

libliui_add_test(NAME core.log_abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_log>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_log_abi.txt
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_abi_symbols.cmake)
set_tests_properties(core.log_abi_symbols PROPERTIES TIMEOUT 10)

libliui_add_test(NAME core.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_core>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_core_abi.txt
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_abi_symbols.cmake)
set_tests_properties(core.abi_symbols PROPERTIES TIMEOUT 10)

libliui_add_test(NAME agency.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_agency>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_agency_abi.txt
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_abi_symbols.cmake)
set_tests_properties(agency.abi_symbols PROPERTIES TIMEOUT 10)
libliui_add_test(NAME agency_atspi.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_agency_atspi>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_agency_atspi_abi.txt
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_abi_symbols.cmake)
set_tests_properties(agency_atspi.abi_symbols PROPERTIES TIMEOUT 10)

libliui_add_test(NAME agency_host.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_agency_host>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_agency_host_abi.txt
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_abi_symbols.cmake)
set_tests_properties(agency_host.abi_symbols PROPERTIES TIMEOUT 10)

libliui_add_test(NAME ui_agency.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_ui_agency>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_ui_agency_abi.txt
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_abi_symbols.cmake)
set_tests_properties(ui_agency.abi_symbols PROPERTIES TIMEOUT 10)
libliui_add_test(NAME canvas_agency.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_canvas_agency>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_canvas_agency_abi.txt
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_abi_symbols.cmake)
set_tests_properties(canvas_agency.abi_symbols PROPERTIES TIMEOUT 10)



find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    libliui_add_test(NAME core.layer_shell_wayland
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_layer_wayland.py
            $<TARGET_FILE:libliui_core_layer_wayland_test>)
    set_tests_properties(core.layer_shell_wayland PROPERTIES TIMEOUT 40
        RESOURCE_LOCK libliui_gui_display)
    find_program(DBUS_RUN_SESSION dbus-run-session)
    if(DBUS_RUN_SESSION)
        libliui_add_test(NAME core.color_scheme_portal
            COMMAND ${DBUS_RUN_SESSION} --
                ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_color_scheme_portal.py
                $<TARGET_FILE:libliui_core_system_appearance_test>
                $<TARGET_FILE:libliui_core_color_scheme_test>)
        set_tests_properties(core.color_scheme_portal PROPERTIES TIMEOUT 30)
    endif()
    libliui_add_test(NAME core.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_core_abi_headers.txt)
    set_tests_properties(core.abi_headers PROPERTIES TIMEOUT 20)
    libliui_add_test(NAME core.abi_inventory
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_abi_inventory.py
            --root ${PROJECT_SOURCE_DIR})
    set_tests_properties(core.abi_inventory PROPERTIES TIMEOUT 10)
    libliui_add_test(NAME core.llm_api_index
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_llm_api_index.py
            --root ${PROJECT_SOURCE_DIR} --check)
    set_tests_properties(core.llm_api_index PROPERTIES TIMEOUT 10)
    libliui_add_test(NAME core.lap_client
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_lap_client.py
            ${PROJECT_SOURCE_DIR}/scripts/lap
            $<TARGET_FILE:libliui_ui_preview_demo>)
    set_tests_properties(core.lap_client PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME core.lap_starter
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_lap_client.py
            ${PROJECT_SOURCE_DIR}/scripts/lap
            $<TARGET_FILE:libliui_lap_starter>)
    set_tests_properties(core.lap_starter PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME core.lap_recipe
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_lap_client.py
            ${PROJECT_SOURCE_DIR}/scripts/lap
            $<TARGET_FILE:libliui_llm_recipes_demo>)
    set_tests_properties(core.lap_recipe PROPERTIES TIMEOUT 60)
    libliui_add_test(NAME core.lap_debug
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_lap_debug.py
            ${PROJECT_SOURCE_DIR}/scripts/lap
            $<TARGET_FILE:libliui_llm_recipes_demo>)
    set_tests_properties(core.lap_debug PROPERTIES TIMEOUT 75)
    libliui_add_test(NAME core.lap_persistent
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_lap_persistent.py
            ${PROJECT_SOURCE_DIR}/scripts/lap
            $<TARGET_FILE:libliui_llm_recipes_demo>)
    set_tests_properties(core.lap_persistent PROPERTIES TIMEOUT 90)
    libliui_add_test(NAME core.lap_robustness
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_lap_robustness.py
            ${PROJECT_SOURCE_DIR}/scripts/lap)
    set_tests_properties(core.lap_robustness PROPERTIES TIMEOUT 20)
    if(LIBLIUI_BUILD_JING)
        libliui_add_test(NAME core.lap_cli_headless
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_lap_agent_cli.py
                headless
                ${PROJECT_SOURCE_DIR}/scripts/lap
                $<TARGET_FILE:libliui_jing>)
        set_tests_properties(core.lap_cli_headless PROPERTIES TIMEOUT 90)
        libliui_add_test(NAME core.lap_cli_display
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_lap_agent_cli.py
                display
                ${PROJECT_SOURCE_DIR}/scripts/lap
                $<TARGET_FILE:libliui_jing>
                $<TARGET_FILE:libliui_ui_preview_demo>)
        set_tests_properties(core.lap_cli_display PROPERTIES TIMEOUT 120
            RESOURCE_LOCK libliui_gui_display)
    endif()
else()
    message(STATUS "Python3 not found; core.abi_headers snapshot test disabled")
endif()

if(Python3_Interpreter_FOUND)
    libliui_add_test(NAME agency.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface agency
            --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_agency_abi_headers.txt)
    set_tests_properties(agency.abi_headers PROPERTIES TIMEOUT 20)
    libliui_add_test(NAME agency_host.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface agency_host
            --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_agency_host_abi_headers.txt)
    set_tests_properties(agency_host.abi_headers PROPERTIES TIMEOUT 20)
    libliui_add_test(NAME ui_agency.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface ui_agency
            --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_ui_agency_abi_headers.txt)
    set_tests_properties(ui_agency.abi_headers PROPERTIES TIMEOUT 20)
    libliui_add_test(NAME canvas_agency.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface canvas_agency
            --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_canvas_agency_abi_headers.txt)
    set_tests_properties(canvas_agency.abi_headers PROPERTIES TIMEOUT 20)
    libliui_add_test(NAME agency.atspi
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_agency_atspi.py
            $<TARGET_FILE:libliui_agency_atspi_fixture>)
    set_tests_properties(agency.atspi PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME agency.stdio
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_agency_stdio.py
            $<TARGET_FILE:libliui_agency_stdio_fixture>)
    set_tests_properties(agency.stdio PROPERTIES TIMEOUT 20)
    libliui_add_test(NAME agency.unix
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_agency_unix.py
            $<TARGET_FILE:libliui_agency_unix_fixture>)
    set_tests_properties(agency.unix PROPERTIES TIMEOUT 20)
    libliui_add_test(NAME agency.server
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_agency_server.py
            $<TARGET_FILE:libliui_agency_server_fixture>)
    set_tests_properties(agency.server PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME agency.server_poll
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_agency_server.py
            $<TARGET_FILE:libliui_agency_server_fixture> poll)
    set_tests_properties(agency.server_poll PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME agency.authorize
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_agency_authorize.py
            $<TARGET_FILE:libliui_agency_server_fixture>)
    set_tests_properties(agency.authorize PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME agency.authorize_hello
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_agency_authorize_hello.py
            $<TARGET_FILE:libliui_agency_server_fixture>)
    set_tests_properties(agency.authorize_hello PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME agency.at_hello_ttl
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_agency_at_hello_ttl.py
            $<TARGET_FILE:libliui_agency_server_fixture>)
    set_tests_properties(agency.at_hello_ttl PROPERTIES TIMEOUT 60)
endif()

if(LIBLIUI_BUILD_STATIC)
    add_executable(libliui_core_static_c_abi_test test_c_abi.c)
    target_link_libraries(libliui_core_static_c_abi_test PRIVATE libliui_core_static)
    set_target_properties(libliui_core_static_c_abi_test PROPERTIES LINKER_LANGUAGE CXX)
    libliui_add_test(NAME core.static_c_abi COMMAND libliui_core_static_c_abi_test)
    set_tests_properties(core.static_c_abi PROPERTIES TIMEOUT 15)
    set_tests_properties(core.static_c_abi PROPERTIES ENVIRONMENT
        "WAYLAND_DISPLAY=libliui-unit-test-no-socket;XDG_RUNTIME_DIR=${CMAKE_CURRENT_BINARY_DIR}")

    add_executable(libliui_core_static_cpp_test test_cpp_application.cpp
        test_text_layout.cpp test_color_pipeline.cpp)
    target_link_libraries(libliui_core_static_cpp_test PRIVATE
        libliui_core_static libliui_core_internal Threads::Threads)
    target_include_directories(libliui_core_static_cpp_test PRIVATE
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/src/core/detail)
    target_compile_options(libliui_core_static_cpp_test PRIVATE
        -Wno-missing-field-initializers
        -Wno-missing-designated-field-initializers
        -Wno-keyword-macro)
    libliui_add_test(NAME core.static_cpp_application COMMAND libliui_core_static_cpp_test)
    set_tests_properties(core.static_cpp_application PROPERTIES TIMEOUT 15)
    set_tests_properties(core.static_cpp_application PROPERTIES ENVIRONMENT
        "WAYLAND_DISPLAY=libliui-unit-test-no-socket;XDG_RUNTIME_DIR=${CMAKE_CURRENT_BINARY_DIR}")
endif()
