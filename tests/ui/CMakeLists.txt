add_executable(libliui_ui_popup_controller_test test_popup_controller.cpp)
target_link_libraries(libliui_ui_popup_controller_test PRIVATE libliui_core)
libliui_add_test(NAME ui.popup_controller COMMAND libliui_ui_popup_controller_test)
set_tests_properties(ui.popup_controller PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_xun_c_test test_xun_c.c)
target_link_libraries(libliui_ui_xun_c_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.xun_c COMMAND libliui_ui_xun_c_test)
set_tests_properties(ui.xun_c PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_xun_session_test test_xun_session.cpp)
target_link_libraries(libliui_ui_xun_session_test PRIVATE libliui_ui)
target_compile_options(libliui_ui_xun_session_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers)
libliui_add_test(NAME ui.xun_session COMMAND libliui_ui_xun_session_test)
set_tests_properties(ui.xun_session PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_control_accessibility_test test_control_accessibility.cpp)
target_link_libraries(libliui_ui_control_accessibility_test PRIVATE libliui_ui)
target_compile_options(libliui_ui_control_accessibility_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers)
libliui_add_test(NAME ui.control_accessibility COMMAND libliui_ui_control_accessibility_test)
set_tests_properties(ui.control_accessibility PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_a11y_announce_test test_a11y_announce.cpp)
target_link_libraries(libliui_ui_a11y_announce_test PRIVATE libliui_ui)
target_compile_options(libliui_ui_a11y_announce_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers)
libliui_add_test(NAME ui.a11y_announce_api COMMAND libliui_ui_a11y_announce_test)
set_tests_properties(ui.a11y_announce_api PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_scroll_behavior_test test_scroll_behavior.cpp)
target_link_libraries(libliui_ui_scroll_behavior_test PRIVATE libliui_ui)
target_compile_options(libliui_ui_scroll_behavior_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers)
libliui_add_test(NAME ui.scroll_behavior COMMAND libliui_ui_scroll_behavior_test)
set_tests_properties(ui.scroll_behavior PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_public_measured_layout_test test_public_measured_layout.cpp)
target_link_libraries(libliui_ui_public_measured_layout_test PRIVATE libliui_ui)
target_compile_options(libliui_ui_public_measured_layout_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers)
libliui_add_test(NAME ui.layout_measured_public COMMAND libliui_ui_public_measured_layout_test)
set_tests_properties(ui.layout_measured_public PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_behavior_test test_behavior.cpp)
target_link_libraries(libliui_ui_behavior_test PRIVATE libliui_ui)
target_compile_options(libliui_ui_behavior_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers)
libliui_add_test(NAME ui.behavior COMMAND libliui_ui_behavior_test)
set_tests_properties(ui.behavior PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_core_test test_ui_core.cpp)
target_link_libraries(libliui_ui_core_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_core_test PRIVATE -Wno-keyword-macro)
libliui_add_test(NAME ui.core_state COMMAND libliui_ui_core_test)
set_tests_properties(ui.core_state PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_layout_test test_layout.cpp)
target_link_libraries(libliui_ui_layout_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_layout_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME ui.layout COMMAND libliui_ui_layout_test)
set_tests_properties(ui.layout PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_measure_test test_measure.cpp)
target_link_libraries(libliui_ui_measure_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_measure_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME ui.measure COMMAND libliui_ui_measure_test)
set_tests_properties(ui.measure PROPERTIES TIMEOUT 30)

add_executable(libliui_ui_focus_test test_focus.cpp)
target_link_libraries(libliui_ui_focus_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_focus_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME ui.focus COMMAND libliui_ui_focus_test)
set_tests_properties(ui.focus PROPERTIES TIMEOUT 30)

add_executable(libliui_ui_input_test test_input.cpp)
target_link_libraries(libliui_ui_input_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_input_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME ui.input COMMAND libliui_ui_input_test)
set_tests_properties(ui.input PROPERTIES TIMEOUT 30)

add_executable(libliui_ui_localization_test test_localization.cpp)
target_link_libraries(libliui_ui_localization_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_localization_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME ui.localization COMMAND libliui_ui_localization_test)
set_tests_properties(ui.localization PROPERTIES TIMEOUT 30)

add_executable(libliui_ui_i18n_c_test test_i18n_c.c)
target_link_libraries(libliui_ui_i18n_c_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.i18n_c COMMAND libliui_ui_i18n_c_test)
set_tests_properties(ui.i18n_c PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_i18n_test test_i18n.cpp)
target_link_libraries(libliui_ui_i18n_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.i18n_cpp COMMAND libliui_ui_i18n_test)
set_tests_properties(ui.i18n_cpp PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_text_edit_test test_text_edit.cpp)
target_link_libraries(libliui_ui_text_edit_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.text_edit COMMAND libliui_ui_text_edit_test)
set_tests_properties(ui.text_edit PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_event_test test_event.cpp)
target_link_libraries(libliui_ui_event_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.event COMMAND libliui_ui_event_test)
set_tests_properties(ui.event PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_interaction_test test_interaction.cpp)
target_link_libraries(libliui_ui_interaction_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.interaction COMMAND libliui_ui_interaction_test)
set_tests_properties(ui.interaction PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_document_flow_test test_document_flow.cpp)
target_link_libraries(libliui_ui_document_flow_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.document_flow COMMAND libliui_ui_document_flow_test)
set_tests_properties(ui.document_flow PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_theme_c_test test_theme_c.c)
target_link_libraries(libliui_ui_theme_c_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.theme_c COMMAND libliui_ui_theme_c_test)
set_tests_properties(ui.theme_c PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_theme_test test_theme.cpp)
target_link_libraries(libliui_ui_theme_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.theme_cpp COMMAND libliui_ui_theme_test)
set_tests_properties(ui.theme_cpp PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_public_layout_c_test test_public_layout_c.c)
target_link_libraries(libliui_ui_public_layout_c_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.layout_c COMMAND libliui_ui_public_layout_c_test)
set_tests_properties(ui.layout_c PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_public_layout_test test_public_layout.cpp)
target_link_libraries(libliui_ui_public_layout_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.layout_cpp COMMAND libliui_ui_public_layout_test)
set_tests_properties(ui.layout_cpp PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_scroll_geometry_test test_scroll_geometry.cpp)
target_link_libraries(libliui_ui_scroll_geometry_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.scroll_geometry COMMAND libliui_ui_scroll_geometry_test)
set_tests_properties(ui.scroll_geometry PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_menu_geometry_test test_menu_geometry.cpp)
target_link_libraries(libliui_ui_menu_geometry_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.menu_geometry COMMAND libliui_ui_menu_geometry_test)
set_tests_properties(ui.menu_geometry PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_canvas_c_test test_canvas_c.c)
target_link_libraries(libliui_ui_canvas_c_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.canvas_c COMMAND libliui_ui_canvas_c_test)
set_tests_properties(ui.canvas_c PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_canvas_test test_canvas.cpp test_document.cpp)
target_link_libraries(libliui_ui_canvas_test PRIVATE libliui_ui libliui_core_internal)
target_include_directories(libliui_ui_canvas_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_ui_canvas_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME ui.canvas_cpp COMMAND libliui_ui_canvas_test)
set_tests_properties(ui.canvas_cpp PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_document_image_test test_document_image.cpp)
target_link_libraries(libliui_ui_document_image_test PRIVATE
    libliui_ui libliui_core_internal)
target_include_directories(libliui_ui_document_image_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_ui_document_image_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME ui.document_image COMMAND libliui_ui_document_image_test)
set_tests_properties(ui.document_image PROPERTIES TIMEOUT 30)

add_executable(libliui_ui_button_wayland_test test_button_wayland.cpp)
target_link_libraries(libliui_ui_button_wayland_test PRIVATE
    libliui_ui Threads::Threads)
libliui_add_test(NAME ui.button_wayland COMMAND libliui_ui_button_wayland_test)
set_tests_properties(ui.button_wayland PROPERTIES TIMEOUT 30)

add_executable(libliui_ui_toggle_c_test test_toggle_c.c)
target_link_libraries(libliui_ui_toggle_c_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.toggle_c COMMAND libliui_ui_toggle_c_test)
set_tests_properties(ui.toggle_c PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_toggle_test test_toggle.cpp)
target_link_libraries(libliui_ui_toggle_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.toggle_cpp COMMAND libliui_ui_toggle_test)
set_tests_properties(ui.toggle_cpp PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_slider_c_test test_slider_c.c)
target_link_libraries(libliui_ui_slider_c_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.slider_c COMMAND libliui_ui_slider_c_test)
set_tests_properties(ui.slider_c PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_slider_test test_slider.cpp)
target_link_libraries(libliui_ui_slider_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.slider_cpp COMMAND libliui_ui_slider_test)
set_tests_properties(ui.slider_cpp PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_scaled_surface_test test_scaled_surface.cpp)
target_link_libraries(libliui_ui_scaled_surface_test PRIVATE
    libliui_ui libliui_core_internal libliui_core)
target_include_directories(libliui_ui_scaled_surface_test PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_ui_scaled_surface_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME ui.scaled_surface COMMAND libliui_ui_scaled_surface_test)
set_tests_properties(ui.scaled_surface PROPERTIES TIMEOUT 30)

add_executable(libliui_ui_civil_datetime_c_test test_civil_datetime_c.c)
target_link_libraries(libliui_ui_civil_datetime_c_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.civil_datetime_c COMMAND libliui_ui_civil_datetime_c_test)
set_tests_properties(ui.civil_datetime_c PROPERTIES TIMEOUT 15)

add_executable(libliui_ui_civil_datetime_test test_civil_datetime.cpp)
target_link_libraries(libliui_ui_civil_datetime_test PRIVATE libliui_ui)
libliui_add_test(NAME ui.civil_datetime_cpp COMMAND libliui_ui_civil_datetime_test)
set_tests_properties(ui.civil_datetime_cpp PROPERTIES TIMEOUT 15)

if(LIBLIUI_BUILD_STATIC)
    add_executable(libliui_ui_static_i18n_c_test test_i18n_c.c)
    target_link_libraries(libliui_ui_static_i18n_c_test PRIVATE libliui_ui_static)
    set_target_properties(libliui_ui_static_i18n_c_test PROPERTIES LINKER_LANGUAGE CXX)
    libliui_add_test(NAME ui.static_i18n_c COMMAND libliui_ui_static_i18n_c_test)
    set_tests_properties(ui.static_i18n_c PROPERTIES TIMEOUT 15)

    add_executable(libliui_ui_static_i18n_test test_i18n.cpp)
    target_link_libraries(libliui_ui_static_i18n_test PRIVATE libliui_ui_static)
    libliui_add_test(NAME ui.static_i18n_cpp COMMAND libliui_ui_static_i18n_test)
    set_tests_properties(ui.static_i18n_cpp PROPERTIES TIMEOUT 15)

    add_executable(libliui_ui_static_theme_c_test test_theme_c.c)
    target_link_libraries(libliui_ui_static_theme_c_test PRIVATE libliui_ui_static)
    set_target_properties(libliui_ui_static_theme_c_test PROPERTIES LINKER_LANGUAGE CXX)
    libliui_add_test(NAME ui.static_theme_c COMMAND libliui_ui_static_theme_c_test)
    set_tests_properties(ui.static_theme_c PROPERTIES TIMEOUT 15)

    add_executable(libliui_ui_static_theme_test test_theme.cpp)
    target_link_libraries(libliui_ui_static_theme_test PRIVATE libliui_ui_static)
    libliui_add_test(NAME ui.static_theme_cpp COMMAND libliui_ui_static_theme_test)
    set_tests_properties(ui.static_theme_cpp PROPERTIES TIMEOUT 15)

    add_executable(libliui_ui_static_public_layout_c_test test_public_layout_c.c)
    target_link_libraries(libliui_ui_static_public_layout_c_test PRIVATE libliui_ui_static)
    set_target_properties(libliui_ui_static_public_layout_c_test PROPERTIES LINKER_LANGUAGE CXX)
    libliui_add_test(NAME ui.static_layout_c COMMAND libliui_ui_static_public_layout_c_test)
    set_tests_properties(ui.static_layout_c PROPERTIES TIMEOUT 15)

    add_executable(libliui_ui_static_public_layout_test test_public_layout.cpp)
    target_link_libraries(libliui_ui_static_public_layout_test PRIVATE libliui_ui_static)
    libliui_add_test(NAME ui.static_layout_cpp COMMAND libliui_ui_static_public_layout_test)
    set_tests_properties(ui.static_layout_cpp PROPERTIES TIMEOUT 15)

    add_executable(libliui_ui_static_canvas_c_test test_canvas_c.c)
    target_link_libraries(libliui_ui_static_canvas_c_test PRIVATE libliui_ui_static)
    set_target_properties(libliui_ui_static_canvas_c_test PROPERTIES LINKER_LANGUAGE CXX)
    libliui_add_test(NAME ui.static_canvas_c COMMAND libliui_ui_static_canvas_c_test)
    set_tests_properties(ui.static_canvas_c PROPERTIES TIMEOUT 15)

    add_executable(libliui_ui_static_canvas_test test_canvas.cpp test_document.cpp)
    target_link_libraries(libliui_ui_static_canvas_test PRIVATE
        libliui_ui_static libliui_core_internal)
    target_include_directories(libliui_ui_static_canvas_test PRIVATE
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/src/core/detail)
    target_compile_options(libliui_ui_static_canvas_test PRIVATE
        -Wno-missing-field-initializers
        -Wno-missing-designated-field-initializers
        -Wno-keyword-macro)
    libliui_add_test(NAME ui.static_canvas_cpp COMMAND libliui_ui_static_canvas_test)
    set_tests_properties(ui.static_canvas_cpp PROPERTIES TIMEOUT 15)

    add_executable(libliui_ui_static_button_wayland_test test_button_wayland.cpp)
    target_link_libraries(libliui_ui_static_button_wayland_test PRIVATE
        libliui_ui_static Threads::Threads)
    libliui_add_test(NAME ui.static_button_wayland
        COMMAND libliui_ui_static_button_wayland_test)
    set_tests_properties(ui.static_button_wayland PROPERTIES TIMEOUT 30)

    add_executable(libliui_ui_static_toggle_c_test test_toggle_c.c)
    target_link_libraries(libliui_ui_static_toggle_c_test PRIVATE libliui_ui_static)
    set_target_properties(libliui_ui_static_toggle_c_test PROPERTIES LINKER_LANGUAGE CXX)
    libliui_add_test(NAME ui.static_toggle_c COMMAND libliui_ui_static_toggle_c_test)
    set_tests_properties(ui.static_toggle_c PROPERTIES TIMEOUT 15)

    add_executable(libliui_ui_static_toggle_test test_toggle.cpp)
    target_link_libraries(libliui_ui_static_toggle_test PRIVATE libliui_ui_static)
    libliui_add_test(NAME ui.static_toggle_cpp COMMAND libliui_ui_static_toggle_test)
    set_tests_properties(ui.static_toggle_cpp PROPERTIES TIMEOUT 15)

    add_executable(libliui_ui_static_slider_c_test test_slider_c.c)
    target_link_libraries(libliui_ui_static_slider_c_test PRIVATE libliui_ui_static)
    set_target_properties(libliui_ui_static_slider_c_test PROPERTIES LINKER_LANGUAGE CXX)
    libliui_add_test(NAME ui.static_slider_c COMMAND libliui_ui_static_slider_c_test)
    set_tests_properties(ui.static_slider_c PROPERTIES TIMEOUT 15)

    add_executable(libliui_ui_static_slider_test test_slider.cpp)
    target_link_libraries(libliui_ui_static_slider_test PRIVATE libliui_ui_static)
    libliui_add_test(NAME ui.static_slider_cpp COMMAND libliui_ui_static_slider_test)
    set_tests_properties(ui.static_slider_cpp PROPERTIES TIMEOUT 15)
endif()

libliui_add_test(NAME ui.abi_symbols
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:libliui_ui>
        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/expected_ui_abi.txt
        -P ${PROJECT_SOURCE_DIR}/tests/core/check_abi_symbols.cmake)
set_tests_properties(ui.abi_symbols PROPERTIES TIMEOUT 10)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    libliui_add_test(NAME ui.abi_headers
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/core/abi_header_snapshot.py
            --root ${PROJECT_SOURCE_DIR}
            --clang ${CMAKE_C_COMPILER}
            --surface ui
            --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_ui_abi_headers.txt)
    set_tests_properties(ui.abi_headers PROPERTIES TIMEOUT 20)
endif()

add_executable(libliui_ui_accessibility_test test_accessibility.cpp)
target_link_libraries(libliui_ui_accessibility_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_accessibility_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME ui.accessibility COMMAND libliui_ui_accessibility_test)
set_tests_properties(ui.accessibility PROPERTIES TIMEOUT 30)

add_executable(libliui_ui_agency_projection_test test_ui_agency_projection.cpp)
target_link_libraries(libliui_ui_agency_projection_test PRIVATE
    libliui_ui_internal libliui_ui_agency libliui_agency)
target_compile_options(libliui_ui_agency_projection_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME ui_agency.projection COMMAND libliui_ui_agency_projection_test)
set_tests_properties(ui_agency.projection PROPERTIES TIMEOUT 30)

libliui_add_test(NAME ui_agency.notepad
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_notepad_agency.py
        $<TARGET_FILE:libliui_notepad_demo>)
set_tests_properties(ui_agency.notepad PROPERTIES TIMEOUT 30)

libliui_add_test(NAME ui_agency.preview
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_preview_agency.py
        $<TARGET_FILE:libliui_ui_preview_demo>)
set_tests_properties(ui_agency.preview PROPERTIES TIMEOUT 30)

libliui_add_test(NAME ui_agency.notepad_atspi
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_notepad_atspi.py
        $<TARGET_FILE:libliui_notepad_demo>)
set_tests_properties(ui_agency.notepad_atspi PROPERTIES TIMEOUT 30)

libliui_add_test(NAME ui_agency.notepad_agent_protocol
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_notepad_agent_protocol.py
        $<TARGET_FILE:libliui_notepad_demo>)
set_tests_properties(ui_agency.notepad_agent_protocol PROPERTIES TIMEOUT 60 RESOURCE_LOCK libliui_gui_display)

libliui_add_test(NAME ui_agency.notepad_agent_prompt
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_notepad_agent_prompt.py
        $<TARGET_FILE:libliui_notepad_demo>)
set_tests_properties(ui_agency.notepad_agent_prompt PROPERTIES TIMEOUT 60 RESOURCE_LOCK libliui_gui_display)

libliui_add_test(NAME ui_agency.notepad_agent_persistence
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_notepad_agent_persistence.py
        $<TARGET_FILE:libliui_notepad_demo>)
set_tests_properties(ui_agency.notepad_agent_persistence PROPERTIES TIMEOUT 60 RESOURCE_LOCK libliui_gui_display)
libliui_add_test(NAME ui_agency.notepad_agent_close_reopen
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_notepad_agent_close_reopen.py
        $<TARGET_FILE:libliui_notepad_demo>)
set_tests_properties(ui_agency.notepad_agent_close_reopen PROPERTIES TIMEOUT 60 RESOURCE_LOCK libliui_gui_display)

libliui_add_test(NAME ui_agency.preview_atspi
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_preview_atspi.py
        $<TARGET_FILE:libliui_ui_preview_demo>)
set_tests_properties(ui_agency.preview_atspi PROPERTIES TIMEOUT 30)

if(TARGET libliui_image)
    set_tests_properties(ui_agency.notepad ui_agency.preview
        PROPERTIES ENVIRONMENT "LIBLIUI_EXPECT_PNG=1")
endif()

add_executable(libliui_ui_atspi_bridge_test test_atspi_bridge.cpp)
target_link_libraries(libliui_ui_atspi_bridge_test PRIVATE
    libliui_ui_atspi PkgConfig::SYSTEMD Threads::Threads)
target_compile_options(libliui_ui_atspi_bridge_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro
    -Wno-c99-extensions)

add_executable(libliui_ui_graphic_regression_test test_graphic_regression.cpp)
target_link_libraries(libliui_ui_graphic_regression_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_graphic_regression_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
libliui_add_test(NAME ui.graphics
    COMMAND libliui_ui_graphic_regression_test
        --check ${CMAKE_CURRENT_SOURCE_DIR}/expected_graphic_signature.txt)
set_tests_properties(ui.graphics PROPERTIES TIMEOUT 30)

# Wayland/KWin runtime-scale and multi-output DPI tests are registered in
# tests/integration/CMakeLists.txt (integration.runtime_scale and
# integration.multi_output_dpi) using isolated virtual KWin sessions.
add_executable(libliui_ui_runtime_scale_test test_runtime_scale.cpp)
target_link_libraries(libliui_ui_runtime_scale_test PRIVATE libliui_ui_internal)
target_compile_options(libliui_ui_runtime_scale_test PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
