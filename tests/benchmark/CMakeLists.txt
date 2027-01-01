if(LIBLIUI_BUILD_DESKTOP AND LIBLIUI_BUILD_IMAGE)
    find_package(ZLIB REQUIRED)
    pkg_check_modules(ZSTD REQUIRED IMPORTED_TARGET libzstd)
    add_executable(libliui_local_opt_bench
        local_opt_bench.cpp
        ${PROJECT_SOURCE_DIR}/examples/jing/session_store.cpp
        ${PROJECT_SOURCE_DIR}/examples/jing/storage_capabilities.cpp)
    target_include_directories(libliui_local_opt_bench PRIVATE
        ${PROJECT_SOURCE_DIR}/examples/jing
        ${PROJECT_SOURCE_DIR}/src/core/detail)
    target_link_libraries(libliui_local_opt_bench PRIVATE
        libliui_log_internal libliui_desktop libliui_image
        nlohmann_json::nlohmann_json SQLite3::SQLite3 ZLIB::ZLIB
        PkgConfig::ZSTD Threads::Threads)
    target_compile_options(libliui_local_opt_bench PRIVATE
        -Wno-missing-field-initializers
        -Wno-missing-designated-field-initializers)
endif()

add_executable(libliui_canvas_stencil_bench canvas_stencil_bench.cpp)
target_link_libraries(libliui_canvas_stencil_bench PRIVATE
    libliui_core libliui_core_internal)
target_include_directories(libliui_canvas_stencil_bench PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_canvas_stencil_bench PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)

add_executable(libliui_canvas_agency_bench canvas_agency_bench.cpp)
target_link_libraries(libliui_canvas_agency_bench PRIVATE
    libliui_core libliui_agency libliui_canvas_agency Threads::Threads)
target_compile_options(libliui_canvas_agency_bench PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)

add_executable(libliui_agency_observe_bench agency_observe_bench.cpp)
target_link_libraries(libliui_agency_observe_bench PRIVATE libliui_agency)
target_compile_options(libliui_agency_observe_bench PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)

add_executable(libliui_agency_replay_bench agency_replay_bench.cpp)
target_link_libraries(libliui_agency_replay_bench PRIVATE libliui_agency)
target_compile_options(libliui_agency_replay_bench PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)

add_executable(libliui_window_canvas_bench window_canvas_bench.cpp)
add_shaders(libliui_window_canvas_bench tests/benchmark/window_material_swap.frag)
target_link_libraries(libliui_window_canvas_bench PRIVATE
    libliui_core libliui_core_internal Threads::Threads)
target_include_directories(libliui_window_canvas_bench PRIVATE
    ${PROJECT_SOURCE_DIR}/src/core
    ${PROJECT_SOURCE_DIR}/src/core/detail)
target_compile_options(libliui_window_canvas_bench PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)

add_executable(libliui_window_resource_bench window_resource_bench.cpp)
target_link_libraries(libliui_window_resource_bench PRIVATE
    libliui_core Threads::Threads)
target_compile_options(libliui_window_resource_bench PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)
