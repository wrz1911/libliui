if(LIBLIUI_BUILD_DESKTOP AND LIBLIUI_BUILD_IMAGE)
    add_executable(libliui_local_opt_bench
        local_opt_bench.cpp
        ${PROJECT_SOURCE_DIR}/examples/jing/session_store.cpp
        ${PROJECT_SOURCE_DIR}/examples/jing/storage_capabilities.cpp)
    target_include_directories(libliui_local_opt_bench PRIVATE
        ${PROJECT_SOURCE_DIR}/examples/jing
        ${PROJECT_SOURCE_DIR}/src/core/detail)
    target_link_libraries(libliui_local_opt_bench PRIVATE
        libliui_desktop libliui_image
        nlohmann_json::nlohmann_json SQLite::SQLite3 Threads::Threads)
    target_compile_options(libliui_local_opt_bench PRIVATE
        -Wno-missing-field-initializers
        -Wno-missing-designated-field-initializers)
endif()
