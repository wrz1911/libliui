cmake_minimum_required(VERSION 4.0)

project(libliui VERSION 0.1.0 LANGUAGES C CXX)

include(CheckCXXSourceCompiles)
include(CMakePackageConfigHelpers)
include(GNUInstallDirs)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "libliui currently supports Linux only.")
endif()

if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    message(FATAL_ERROR "libliui requires x86-64; current target is ${CMAKE_SYSTEM_PROCESSOR}.")
endif()

if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "libliui requires Clang 23+; set -DCMAKE_CXX_COMPILER=clang++.")
endif()

if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS 23.0.0)
    message(FATAL_ERROR "libliui requires Clang 23+; found ${CMAKE_CXX_COMPILER_VERSION}.")
endif()

# The C ABI headers are C-compatible and are verified with a C translation unit.
if(NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "libliui needs clang for its C ABI test; set -DCMAKE_C_COMPILER=clang.")
endif()

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

include(CheckCXXCompilerFlag)
check_cxx_compiler_flag("-march=x86-64-v3" LIBLIUI_HAS_X86_64_V3)
if(NOT LIBLIUI_HAS_X86_64_V3)
    message(FATAL_ERROR "libliui requires the x86-64-v3 CPU baseline.")
endif()

set(CMAKE_REQUIRED_FLAGS "-std=c++26")
check_cxx_source_compiles(
    "#include <version>
     #include <expected>
     #ifndef __GLIBCXX__
     #error libliui requires libstdc++
     #endif
     int main() { std::expected<int, int> value{0}; return *value; }"
    LIBLIUI_CPP26_LIBSTDCXX)
unset(CMAKE_REQUIRED_FLAGS)
if(NOT LIBLIUI_CPP26_LIBSTDCXX)
    message(FATAL_ERROR "libliui requires C++26 with libstdc++.")
endif()

add_compile_options(
    $<$<COMPILE_LANGUAGE:C>:-march=x86-64-v3>
    $<$<COMPILE_LANGUAGE:CXX>:-march=x86-64-v3>
    $<$<COMPILE_LANGUAGE:C>:-Wall>
    $<$<COMPILE_LANGUAGE:CXX>:-Wall>
    $<$<COMPILE_LANGUAGE:C>:-Wextra>
    $<$<COMPILE_LANGUAGE:CXX>:-Wextra>
    $<$<COMPILE_LANGUAGE:C>:-Wpedantic>
    $<$<COMPILE_LANGUAGE:CXX>:-Wpedantic>)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET libsystemd>=262)
find_package(Threads REQUIRED)
find_program(LIBLIUI_LLD ld.lld REQUIRED)
add_link_options(-fuse-ld=lld)

add_library(libliui_core SHARED
    src/core/version.cpp
    src/core/error.cpp
    src/core/application.cpp)
add_library(libliui::core ALIAS libliui_core)

set_target_properties(libliui_core PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    EXPORT_NAME core
    OUTPUT_NAME libliui_core
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})

target_compile_features(libliui_core PUBLIC cxx_std_26)
target_compile_definitions(libliui_core PRIVATE LIBLIUI_CORE_BUILD=1)
target_include_directories(libliui_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(libliui_core
    PRIVATE
        PkgConfig::SYSTEMD
        Threads::Threads)
target_link_options(libliui_core PRIVATE
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/core/libliui_core.map")
set_property(TARGET libliui_core APPEND PROPERTY
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/core/libliui_core.map")

install(TARGETS libliui_core
    EXPORT libliuiTargets
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT libliuiTargets
    FILE libliuiTargets.cmake
    NAMESPACE libliui::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/libliui)

configure_package_config_file(
    cmake/libliuiConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/libliuiConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/libliui)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/libliuiConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/libliuiConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/libliuiConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/libliui)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
