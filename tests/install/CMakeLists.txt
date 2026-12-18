cmake_minimum_required(VERSION 4.0)
project(libliui_install_smoke LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(CTest)
find_package(libliui CONFIG REQUIRED)

add_executable(smoke_core_c core_c.c)
set_target_properties(smoke_core_c PROPERTIES C_STANDARD 11)
target_link_libraries(smoke_core_c PRIVATE libliui::core)
add_test(NAME smoke_core_c COMMAND smoke_core_c)

add_executable(smoke_core_cpp_shared core_cpp.cpp)
target_link_libraries(smoke_core_cpp_shared PRIVATE libliui::core)
add_test(NAME smoke_core_cpp_shared COMMAND smoke_core_cpp_shared)

if(TARGET libliui::ui)
    add_executable(smoke_ui_cpp_shared ui_cpp.cpp)
    target_link_libraries(smoke_ui_cpp_shared PRIVATE libliui::ui)
    add_test(NAME smoke_ui_cpp_shared COMMAND smoke_ui_cpp_shared)
endif()

if(TARGET libliui::unix)
    add_executable(smoke_unix_cpp_shared unix_cpp.cpp)
    target_link_libraries(smoke_unix_cpp_shared PRIVATE libliui::unix)
    add_test(NAME smoke_unix_cpp_shared COMMAND smoke_unix_cpp_shared)
endif()

if(TARGET libliui::ui_file_picker)
    if(NOT libliui_ui_file_picker_FOUND)
        message(FATAL_ERROR
            "libliuiConfig did not mark libliui_ui_file_picker_FOUND")
    endif()
    add_executable(smoke_ui_file_picker_cpp_shared ui_file_picker_cpp.cpp)
    target_link_libraries(smoke_ui_file_picker_cpp_shared PRIVATE
        libliui::ui_file_picker)
    add_test(NAME smoke_ui_file_picker_cpp_shared
        COMMAND smoke_ui_file_picker_cpp_shared)
endif()

if(TARGET libliui::media_metadata)
    add_executable(smoke_media_cpp_shared media_cpp.cpp)
    target_link_libraries(smoke_media_cpp_shared PRIVATE
        libliui::media_metadata)
    add_test(NAME smoke_media_cpp_shared COMMAND smoke_media_cpp_shared)
endif()

if(LIBLIUI_SMOKE_STATIC AND TARGET libliui::core_static)
    add_executable(smoke_core_cpp_static core_cpp.cpp)
    target_link_libraries(smoke_core_cpp_static PRIVATE
        libliui::core_static)
    add_test(NAME smoke_core_cpp_static COMMAND smoke_core_cpp_static)
endif()

if(LIBLIUI_SMOKE_STATIC AND TARGET libliui::ui_static)
    add_executable(smoke_ui_cpp_static ui_cpp.cpp)
    target_link_libraries(smoke_ui_cpp_static PRIVATE libliui::ui_static)
    add_test(NAME smoke_ui_cpp_static COMMAND smoke_ui_cpp_static)
endif()

if(LIBLIUI_SMOKE_STATIC AND TARGET libliui::ui_file_picker_static)
    if(NOT libliui_ui_file_picker_static_FOUND)
        message(FATAL_ERROR
            "libliuiConfig did not mark libliui_ui_file_picker_static_FOUND")
    endif()
    add_executable(smoke_ui_file_picker_cpp_static ui_file_picker_cpp.cpp)
    target_link_libraries(smoke_ui_file_picker_cpp_static PRIVATE
        libliui::ui_file_picker_static)
    add_test(NAME smoke_ui_file_picker_cpp_static
        COMMAND smoke_ui_file_picker_cpp_static)
endif()

if(LIBLIUI_SMOKE_STATIC AND TARGET libliui::media_metadata_static)
    add_executable(smoke_media_cpp_static media_cpp.cpp)
    target_link_libraries(smoke_media_cpp_static PRIVATE
        libliui::media_metadata_static)
    add_test(NAME smoke_media_cpp_static COMMAND smoke_media_cpp_static)
endif()
