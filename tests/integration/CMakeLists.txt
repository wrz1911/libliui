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
    add_test(NAME world.runtime_coverage
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_world_coverage_runtime.py
            ${_libliui_world_runtime_args})
    set_tests_properties(world.runtime_coverage PROPERTIES TIMEOUT 120)
endif()
libliui_mark_skippable_tests()
