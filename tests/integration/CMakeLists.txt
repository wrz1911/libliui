find_package(Python3 COMPONENTS Interpreter QUIET)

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

find_program(BASH_EXECUTABLE bash)

if(Python3_EXECUTABLE)
    set(_libliui_world_runtime_args
        --coverage ${PROJECT_SOURCE_DIR}/docs/WORLD-COVERAGE.json)
    if(TARGET libliui_notepad_demo)
        list(APPEND _libliui_world_runtime_args
            --notepad $<TARGET_FILE:libliui_notepad_demo>)
    endif()
    if(TARGET libliui_ui_preview_demo)
        list(APPEND _libliui_world_runtime_args
            --preview $<TARGET_FILE:libliui_ui_preview_demo>)
    endif()
    if(TARGET libliui_qimen_native_slice)
        list(APPEND _libliui_world_runtime_args
            --qimen $<TARGET_FILE:libliui_qimen_native_slice>)
    endif()
    if(TARGET libliui_agent_canvas_acceptance)
        list(APPEND _libliui_world_runtime_args
            --canvas $<TARGET_FILE:libliui_agent_canvas_acceptance>)
    endif()
    if(TARGET libliui_jing)
        list(APPEND _libliui_world_runtime_args
            --jing $<TARGET_FILE:libliui_jing>)
    endif()
    libliui_add_test(NAME world.runtime_coverage
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_world_coverage_runtime.py
            ${_libliui_world_runtime_args})
    set_tests_properties(world.runtime_coverage PROPERTIES TIMEOUT 120
        RESOURCE_LOCK libliui_gui_display)
endif()

# Integration scripts receive exact target binaries from CMake and never run
# cmake --build during testing. They run inside private virtual KWin / private
# dbus-run-session; missing tools or unbuilt binaries print SKIP: -> Skipped.
if(BASH_EXECUTABLE)
    set(_libliui_integration_dir ${CMAKE_CURRENT_SOURCE_DIR})

    libliui_add_test(NAME integration.atspi_bridge
        COMMAND ${BASH_EXECUTABLE} ${_libliui_integration_dir}/atspi_bridge.sh
            $<TARGET_FILE:libliui_ui_atspi_bridge_test>)
    set_tests_properties(integration.atspi_bridge PROPERTIES TIMEOUT 30)

    foreach(_color_case IN ITEMS
            color_wayland:libliui_color_e2e_test
            color_icc_wayland:libliui_color_icc_e2e_test
            color_output_wayland:libliui_color_output_e2e_test
            color_preferred_wayland:libliui_preferred_color_e2e_test
            hdr_raw_wayland:libliui_hdr_raw_verify_test)
        string(REPLACE ":" ";" _parts "${_color_case}")
        list(GET _parts 0 _script_name)
        list(GET _parts 1 _target_name)
        libliui_add_test(NAME integration.${_script_name}
            COMMAND ${BASH_EXECUTABLE}
                ${_libliui_integration_dir}/${_script_name}.sh
                $<TARGET_FILE:${_target_name}>)
        set_tests_properties(integration.${_script_name} PROPERTIES
            TIMEOUT 60
            RESOURCE_LOCK libliui_gui_display)
    endforeach()

    foreach(_input_case IN ITEMS pointer_wayland touch_wayland drag_wayland)
        if(_input_case STREQUAL "pointer_wayland")
            set(_app_target libliui_pointer_e2e_test)
        elseif(_input_case STREQUAL "touch_wayland")
            set(_app_target libliui_touch_e2e_test)
        else()
            set(_app_target libliui_drag_e2e_test)
        endif()
        libliui_add_test(NAME integration.${_input_case}
            COMMAND ${BASH_EXECUTABLE}
                ${_libliui_integration_dir}/${_input_case}.sh
                $<TARGET_FILE:${_app_target}>
                $<TARGET_FILE:libliui_fake_input_injector>)
        set_tests_properties(integration.${_input_case} PROPERTIES
            TIMEOUT 65
            RESOURCE_LOCK libliui_gui_display)
    endforeach()

    libliui_add_test(NAME integration.graphic_regression_wayland
        COMMAND ${BASH_EXECUTABLE}
            ${_libliui_integration_dir}/graphic_regression.sh
            $<TARGET_FILE:libliui_ui_graphic_regression_test>
            ${CMAKE_CURRENT_SOURCE_DIR}/../ui/expected_graphic_signature.txt)
    set_tests_properties(integration.graphic_regression_wayland PROPERTIES
        TIMEOUT 45
        RESOURCE_LOCK libliui_gui_display)

    libliui_add_test(NAME integration.runtime_scale
        COMMAND ${BASH_EXECUTABLE}
            ${_libliui_integration_dir}/runtime_scale.sh
            $<TARGET_FILE:libliui_ui_runtime_scale_test>)
    set_tests_properties(integration.runtime_scale PROPERTIES
        TIMEOUT 45
        RESOURCE_LOCK libliui_gui_display)

    libliui_add_test(NAME integration.multi_output_dpi
        COMMAND ${BASH_EXECUTABLE}
            ${_libliui_integration_dir}/multi_output_dpi.sh
            $<TARGET_FILE:libliui_ui_runtime_scale_test>)
    set_tests_properties(integration.multi_output_dpi PROPERTIES
        TIMEOUT 50
        RESOURCE_LOCK libliui_gui_display)

    if(TARGET libliui_ui_preview_demo)
        libliui_add_test(NAME integration.orca_screen_reader
            COMMAND ${BASH_EXECUTABLE}
                ${_libliui_integration_dir}/orca_screen_reader.sh
                $<TARGET_FILE:libliui_ui_preview_demo>)
        set_tests_properties(integration.orca_screen_reader PROPERTIES
            TIMEOUT 50
            RESOURCE_LOCK libliui_gui_display)
    endif()

    if(TARGET libliui_unixd AND TARGET libliui_unix_client_test)
        libliui_add_test(NAME integration.ssh_unixd
            COMMAND ${BASH_EXECUTABLE}
                ${_libliui_integration_dir}/ssh_unixd.sh
                $<TARGET_FILE:libliui_unixd>
                $<TARGET_FILE:libliui_unix_client_test>)
        set_tests_properties(integration.ssh_unixd PROPERTIES TIMEOUT 60
            RESOURCE_LOCK libliui_sshd_test)

        libliui_add_test(NAME integration.ssh_unixd_password
            COMMAND ${BASH_EXECUTABLE}
                ${_libliui_integration_dir}/ssh_unixd_password.sh
                $<TARGET_FILE:libliui_unixd>
                $<TARGET_FILE:libliui_unix_client_test>)
        set_tests_properties(integration.ssh_unixd_password PROPERTIES TIMEOUT 60
            RESOURCE_LOCK libliui_sshd_test)
    endif()
endif()
