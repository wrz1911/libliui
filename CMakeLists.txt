cmake_minimum_required(VERSION 4.0)

project(libliui VERSION 0.1.0 LANGUAGES C CXX)

# Unified CTest registration wrapper (project-wide convention).
# Registers via standard add_test(NAME ... COMMAND ...) and gives defaults
# unless overridden by a later set_tests_properties():
#   - TIMEOUT 120 (prevents hung tests from stalling ctest for 25 minutes)
#   - SKIP_REGULAR_EXPRESSION "SKIP:" (prints SKIP: -> Skipped, not Passed)
# Function scope does not change directory scope: tests stay in the
# calling directory's CTestTestfile.cmake.
function(libliui_add_test)
    add_test(${ARGV})
    set(_lt_name "")
    set(_lt_prev "")
    foreach(_lt_arg IN LISTS ARGN)
        if(_lt_prev STREQUAL "NAME")
            set(_lt_name "${_lt_arg}")
            break()
        endif()
        set(_lt_prev "${_lt_arg}")
    endforeach()
    if(NOT _lt_name)
        message(FATAL_ERROR "libliui_add_test requires NAME <name>")
    endif()
    get_property(_lt_timeout_set TEST ${_lt_name} PROPERTY TIMEOUT SET)
    if(NOT _lt_timeout_set)
        set_tests_properties(${_lt_name} PROPERTIES TIMEOUT 120)
    endif()
    get_property(_lt_skip_set TEST ${_lt_name} PROPERTY SKIP_REGULAR_EXPRESSION SET)
    if(NOT _lt_skip_set)
        set_tests_properties(${_lt_name} PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP:")
    endif()
endfunction()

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

option(LIBLIUI_BUILD_STATIC "Build and install the static libliui_core archive" OFF)
option(LIBLIUI_BUILD_IMAGE "Build the optional PNG image module" OFF)
option(LIBLIUI_BUILD_CLIPBOARD "Build the optional background clipboard module" OFF)
option(LIBLIUI_BUILD_NET "Build the optional HTTP network module" OFF)
option(LIBLIUI_BUILD_UNIX "Build the optional native UNIX capability module" OFF)
option(LIBLIUI_BUILD_UNIXD "Build the optional libliui-unixd capability service" OFF)
option(LIBLIUI_BUILD_DESKTOP "Build the optional Wayland desktop control module" OFF)
option(LIBLIUI_BUILD_TRAY "Build the optional StatusNotifierItem tray module" OFF)
option(LIBLIUI_BUILD_JING "Build the native Jing Agent application and tests" OFF)
option(LIBLIUI_BUILD_ICONS "Build the optional SVG icon rasterization module" OFF)
option(LIBLIUI_BUILD_MEDIA "Build the optional media core module" OFF)
option(LIBLIUI_BUILD_MEDIA_AUDIO_DECODE "Build the optional libsndfile audio decoder module" OFF)
option(LIBLIUI_BUILD_MEDIA_PLAYER "Build the optional media queue/player module" OFF)
option(LIBLIUI_BUILD_MEDIA_LOCAL "Build the optional TagLib local media scanner module" OFF)
option(LIBLIUI_BUILD_MEDIA_AUDIO_OUTPUT "Build the optional PipeWire audio output module" OFF)
option(LIBLIUI_BUILD_MEDIA_UI "Build the optional media UI components module" OFF)
option(LIBLIUI_BUILD_MEDIA_PROVIDERS "Build the optional local media provider module" OFF)
option(LIBLIUI_BUILD_MEDIA_NET "Build the optional remote media provider module" OFF)
option(LIBLIUI_BUILD_MEDIA_ACCOUNTS "Build the optional media account registry module" OFF)
option(LIBLIUI_BUILD_MEDIA_ACCOUNTS_KEYRING "Build the optional libsecret media account keyring module" OFF)
option(LIBLIUI_BUILD_MEDIA_OAUTH "Build the optional OAuth 2.0 PKCE helper module" OFF)
option(LIBLIUI_BUILD_MEDIA_OAUTH_ACCOUNTS "Build the optional OAuth token/account binding module" OFF)
option(LIBLIUI_BUILD_MEDIA_LYRICS "Build the optional LRC lyrics parser module" OFF)
option(LIBLIUI_BUILD_MEDIA_PLAYLIST "Build the optional M3U/M3U8 playlist module" OFF)
option(LIBLIUI_BUILD_MEDIA_COVER "Build the optional embedded cover art module" OFF)
option(LIBLIUI_BUILD_MEDIA_LIBRARY "Build the optional in-memory media library module" OFF)
option(LIBLIUI_BUILD_QIMEN_EXAMPLE "Build the optional native Qimen app slice (requires qimen)" OFF)
option(LIBLIUI_BUILD_MEDIA_METADATA "Build the optional TagLib metadata reader module" OFF)
option(LIBLIUI_BUILD_UI_CALENDAR "Build the optional traditional calendar UI module (requires tyme)" OFF)
option(LIBLIUI_BUILD_UI_FILE_PICKER "Build the optional self-drawn file picker UI module" OFF)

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
find_package(ICU REQUIRED COMPONENTS uc i18n)
pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET libsystemd>=262)
find_package(Threads REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_program(LIBLIUI_LLD ld.lld REQUIRED)
add_link_options(-fuse-ld=lld)

pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(XKBCOMMON REQUIRED IMPORTED_TARGET xkbcommon)
pkg_check_modules(FREETYPE REQUIRED IMPORTED_TARGET freetype2)
pkg_check_modules(HARFBUZZ REQUIRED IMPORTED_TARGET harfbuzz)
pkg_check_modules(UNIBREAK REQUIRED IMPORTED_TARGET libunibreak>=7.0)
pkg_check_modules(FRIBIDI REQUIRED IMPORTED_TARGET fribidi>=1.0)
pkg_check_modules(FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)
pkg_check_modules(VULKAN REQUIRED IMPORTED_TARGET vulkan)
if(LIBLIUI_BUILD_IMAGE)
    pkg_check_modules(PNG REQUIRED IMPORTED_TARGET libpng>=1.6)
endif()
if(LIBLIUI_BUILD_NET)
    pkg_check_modules(CURL REQUIRED IMPORTED_TARGET libcurl>=8.0)
endif()
if(LIBLIUI_BUILD_MEDIA_AUDIO_DECODE)
    pkg_check_modules(SNDFILE REQUIRED IMPORTED_TARGET sndfile>=1.2)
endif()
if(LIBLIUI_BUILD_MEDIA_LOCAL)
    pkg_check_modules(TAGLIB REQUIRED IMPORTED_TARGET taglib>=2.0)
endif()
if(LIBLIUI_BUILD_MEDIA_AUDIO_OUTPUT)
    pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3>=1.0)
endif()
if(LIBLIUI_BUILD_MEDIA_ACCOUNTS_KEYRING)
    pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1>=0.20)
endif()
if(LIBLIUI_BUILD_MEDIA_PLAYER AND NOT LIBLIUI_BUILD_MEDIA)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_PLAYER requires LIBLIUI_BUILD_MEDIA")
endif()
if(LIBLIUI_BUILD_MEDIA_LOCAL AND NOT LIBLIUI_BUILD_MEDIA)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_LOCAL requires LIBLIUI_BUILD_MEDIA")
endif()
if(LIBLIUI_BUILD_MEDIA_PROVIDERS AND NOT LIBLIUI_BUILD_MEDIA_LOCAL)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_PROVIDERS requires LIBLIUI_BUILD_MEDIA_LOCAL")
endif()
if(LIBLIUI_BUILD_MEDIA_NET AND NOT LIBLIUI_BUILD_MEDIA)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_NET requires LIBLIUI_BUILD_MEDIA")
endif()
if(LIBLIUI_BUILD_MEDIA_NET AND NOT LIBLIUI_BUILD_NET)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_NET requires LIBLIUI_BUILD_NET")
endif()
if(LIBLIUI_BUILD_MEDIA_ACCOUNTS AND NOT LIBLIUI_BUILD_MEDIA)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_ACCOUNTS requires LIBLIUI_BUILD_MEDIA")
endif()
if(LIBLIUI_BUILD_MEDIA_ACCOUNTS_KEYRING AND NOT LIBLIUI_BUILD_MEDIA_ACCOUNTS)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_ACCOUNTS_KEYRING requires LIBLIUI_BUILD_MEDIA_ACCOUNTS")
endif()
if(LIBLIUI_BUILD_MEDIA_OAUTH AND NOT LIBLIUI_BUILD_MEDIA)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_OAUTH requires LIBLIUI_BUILD_MEDIA")
endif()
if(LIBLIUI_BUILD_MEDIA_OAUTH AND NOT LIBLIUI_BUILD_NET)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_OAUTH requires LIBLIUI_BUILD_NET")
endif()
if(LIBLIUI_BUILD_MEDIA_OAUTH_ACCOUNTS AND NOT LIBLIUI_BUILD_MEDIA_OAUTH)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_OAUTH_ACCOUNTS requires LIBLIUI_BUILD_MEDIA_OAUTH")
endif()
if(LIBLIUI_BUILD_MEDIA_OAUTH_ACCOUNTS AND NOT LIBLIUI_BUILD_MEDIA_ACCOUNTS)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_OAUTH_ACCOUNTS requires LIBLIUI_BUILD_MEDIA_ACCOUNTS")
endif()
if(LIBLIUI_BUILD_MEDIA_LYRICS AND NOT LIBLIUI_BUILD_MEDIA)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_LYRICS requires LIBLIUI_BUILD_MEDIA")
endif()
if(LIBLIUI_BUILD_MEDIA_PLAYLIST AND NOT LIBLIUI_BUILD_MEDIA)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_PLAYLIST requires LIBLIUI_BUILD_MEDIA")
endif()
if(LIBLIUI_BUILD_MEDIA_COVER AND NOT LIBLIUI_BUILD_MEDIA)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_COVER requires LIBLIUI_BUILD_MEDIA")
endif()
if(LIBLIUI_BUILD_MEDIA_LIBRARY AND NOT LIBLIUI_BUILD_MEDIA)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_LIBRARY requires LIBLIUI_BUILD_MEDIA")
endif()
if(LIBLIUI_BUILD_MEDIA_METADATA AND NOT LIBLIUI_BUILD_MEDIA)
    message(FATAL_ERROR "LIBLIUI_BUILD_MEDIA_METADATA requires LIBLIUI_BUILD_MEDIA")
endif()
if(LIBLIUI_BUILD_MEDIA_METADATA)
    pkg_check_modules(TAGLIB_METADATA REQUIRED IMPORTED_TARGET taglib>=2.0)
endif()
if(LIBLIUI_BUILD_MEDIA_COVER)
    pkg_check_modules(TAGLIB_COVER REQUIRED IMPORTED_TARGET taglib>=2.0)
endif()
if(LIBLIUI_BUILD_UI_CALENDAR)
    find_package(tyme CONFIG REQUIRED)
endif()

include(cmake/WaylandProtocols.cmake)
include(cmake/Shaders.cmake)

add_library(libliui_nanosvg INTERFACE)
target_include_directories(libliui_nanosvg SYSTEM INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nanosvg)

file(GLOB LIBLIUI_ICON_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/*.svg)
set(LIBLIUI_ICON_ARRAYS "")
set(LIBLIUI_ICON_ENTRIES "")
foreach(icon ${LIBLIUI_ICON_FILES})
    get_filename_component(icon_name ${icon} NAME_WE)
    string(MAKE_C_IDENTIFIER ${icon_name} icon_id)
    string(APPEND LIBLIUI_ICON_ARRAYS
        "static const unsigned char svg_${icon_id}[] = {\n#embed \"icons/${icon_name}.svg\" suffix(, 0)\n};\n")
    string(APPEND LIBLIUI_ICON_ENTRIES
        "    {\"${icon_name}\", reinterpret_cast<const char *>(svg_${icon_id})},\n")
endforeach()
set(LIBLIUI_ICON_DATA ${CMAKE_BINARY_DIR}/generated/libliui_icon_data.cpp)
file(CONFIGURE
    OUTPUT ${LIBLIUI_ICON_DATA}
    CONTENT
    "// Generated from assets/icons by CMakeLists.txt.
#include <iterator>
#include \"text/icons.hpp\"

namespace libliui::text {
${LIBLIUI_ICON_ARRAYS}
const IconSource icon_sources[] = {
${LIBLIUI_ICON_ENTRIES}};
const std::size_t icon_source_count = std::size(icon_sources);
} // namespace libliui::text
"
    @ONLY)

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

# Internal Linux implementation being extracted from Lyren. It is not a public
# target; the public C ABI wraps it. The object library is shared by the normal
# shared wrapper and the optional self-contained static core archive.
set(LIBLIUI_CORE_INTERNAL_SOURCES
    src/core/detail/core/loop.cpp
    src/core/detail/core/system_appearance.cpp
    src/core/detail/core/utf8.cpp
    src/core/detail/gfx/context.cpp
    src/core/detail/gfx/image_support.cpp
    src/core/detail/geom/path.cpp
    src/core/detail/geom/path_mask.cpp
    src/core/detail/geom/stroke.cpp
    src/core/detail/ui/path_mask.cpp
    src/core/detail/gfx/renderer.cpp
    src/core/detail/text/atlas.cpp
    src/core/detail/text/bidi.cpp
    src/core/detail/text/fonts.cpp
    src/core/detail/text/grapheme.cpp
    src/core/detail/text/icons.cpp
    src/core/detail/text/selection.cpp
    src/core/detail/text/shaper.cpp
    src/core/detail/ui/types.cpp
    src/core/detail/ui/painter.cpp
    src/core/detail/wl/clipboard.cpp
    src/core/detail/wl/display.cpp
    src/core/detail/wl/input.cpp
    src/core/detail/wl/surface.cpp
    src/core/detail/wl/window.cpp
    ${LIBLIUI_ICON_DATA})

add_library(libliui_core_internal_objects OBJECT ${LIBLIUI_CORE_INTERNAL_SOURCES})
set_target_properties(libliui_core_internal_objects PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
target_include_directories(libliui_core_internal_objects PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
target_include_directories(libliui_core_internal_objects PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(libliui_core_internal_objects PUBLIC cxx_std_26)
target_compile_options(libliui_core_internal_objects PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro
    -Wno-c23-extensions
    --embed-dir=${CMAKE_CURRENT_SOURCE_DIR}/assets)
target_link_libraries(libliui_core_internal_objects
    PUBLIC
        PkgConfig::SYSTEMD
        PkgConfig::WAYLAND_CLIENT
        PkgConfig::XKBCOMMON
        PkgConfig::FREETYPE
        PkgConfig::HARFBUZZ
        PkgConfig::UNIBREAK
        PkgConfig::FRIBIDI
        PkgConfig::FONTCONFIG
        PkgConfig::VULKAN
        libliui_nanosvg
        Threads::Threads)

add_wayland_protocols(libliui_core_internal_objects
    ${WP_DIR}/stable/xdg-shell/xdg-shell.xml
    ${WP_DIR}/stable/presentation-time/presentation-time.xml
    ${WP_DIR}/stable/viewporter/viewporter.xml
    ${WP_DIR}/stable/tablet/tablet-v2.xml
    ${WP_DIR}/staging/cursor-shape/cursor-shape-v1.xml
    ${WP_DIR}/staging/color-management/color-management-v1.xml
    ${WP_DIR}/staging/fractional-scale/fractional-scale-v1.xml
    ${WP_DIR}/staging/xdg-activation/xdg-activation-v1.xml
    ${WP_DIR}/staging/xdg-toplevel-icon/xdg-toplevel-icon-v1.xml
    ${WP_DIR}/staging/ext-background-effect/ext-background-effect-v1.xml
    ${WP_DIR}/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml
    ${WP_DIR}/unstable/text-input/text-input-unstable-v3.xml
    ${WP_DIR}/unstable/primary-selection/primary-selection-unstable-v1.xml
    ${WP_DIR}/unstable/pointer-constraints/pointer-constraints-unstable-v1.xml
    ${WP_DIR}/unstable/relative-pointer/relative-pointer-unstable-v1.xml
    ${CMAKE_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml)
add_shaders(libliui_core_internal_objects
    shaders/ui.vert shaders/ui.frag shaders/material.vert
    shaders/legacy_transform.frag shaders/color_matrix.frag
    shaders/path_stencil.vert shaders/path_stencil.frag
    shaders/path_cover.vert shaders/path_cover.frag)

# Internal Agency Core prototype. Public C ABI and transports wrap this model
# once the World/Protocol semantics settle.
add_library(libliui_agency_internal STATIC
    src/core/detail/agency/world.cpp
    src/core/detail/agency/protocol.cpp)
set_target_properties(libliui_agency_internal PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(libliui_agency_internal PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(libliui_agency_internal PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(libliui_agency_internal PUBLIC cxx_std_26)
target_compile_options(libliui_agency_internal PRIVATE
    -Wno-missing-field-initializers
    -Wno-keyword-macro)
target_link_libraries(libliui_agency_internal PUBLIC nlohmann_json::nlohmann_json)

# Public Agency Core C ABI. Transports and AT projections build on this; the
# nlohmann_json dependency stays internal and is not part of the public headers.
add_library(libliui_agency SHARED
    src/agency/agency.cpp
    src/agency/text_surface.cpp)
add_library(libliui::agency ALIAS libliui_agency)
set_target_properties(libliui_agency PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    EXPORT_NAME agency
    OUTPUT_NAME libliui_agency
    VERSION ${PROJECT_VERSION}
    SOVERSION 3)
target_compile_features(libliui_agency PUBLIC cxx_std_26)
target_compile_definitions(libliui_agency PRIVATE LIBLIUI_AGENCY_BUILD=1)
target_include_directories(libliui_agency
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(libliui_agency PRIVATE libliui_agency_internal)
target_link_options(libliui_agency PRIVATE
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/agency/libliui_agency.map")
set_property(TARGET libliui_agency APPEND PROPERTY
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/agency/libliui_agency.map")

if(LIBLIUI_BUILD_STATIC)
    add_library(libliui_agency_static STATIC
        src/agency/agency.cpp
        src/agency/text_surface.cpp
        src/core/detail/agency/world.cpp
        src/core/detail/agency/protocol.cpp)
    add_library(libliui::agency_static ALIAS libliui_agency_static)
    set_target_properties(libliui_agency_static PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME agency_static
        OUTPUT_NAME libliui_agency
        POSITION_INDEPENDENT_CODE ON)
    target_compile_features(libliui_agency_static PUBLIC cxx_std_26)
    target_compile_definitions(libliui_agency_static PRIVATE
        LIBLIUI_AGENCY_BUILD=1)
    target_include_directories(libliui_agency_static
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
    target_compile_options(libliui_agency_static PRIVATE
        -Wno-missing-field-initializers
        -Wno-keyword-macro)
    target_link_libraries(libliui_agency_static
        PUBLIC nlohmann_json::nlohmann_json)
endif()

# Public structured asynchronous logging shared library (one queue/context per process).
add_library(libliui_log SHARED
    src/core/log.cpp)
add_library(libliui::log ALIAS libliui_log)
set_target_properties(libliui_log PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    EXPORT_NAME log
    OUTPUT_NAME libliui_log
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})
target_compile_features(libliui_log PUBLIC cxx_std_26)
target_compile_definitions(libliui_log PRIVATE LIBLIUI_CORE_BUILD=1)
target_include_directories(libliui_log
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/core)
target_link_libraries(libliui_log PUBLIC Threads::Threads PRIVATE PkgConfig::SYSTEMD)
target_link_options(libliui_log PRIVATE
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/core/libliui_log.map")
set_property(TARGET libliui_log APPEND PROPERTY
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/core/libliui_log.map")

if(LIBLIUI_BUILD_STATIC)
    add_library(libliui_log_static STATIC
        src/core/log.cpp)
    add_library(libliui::log_static ALIAS libliui_log_static)
    set_target_properties(libliui_log_static PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME log_static
        OUTPUT_NAME libliui_log
        POSITION_INDEPENDENT_CODE ON)
    target_compile_features(libliui_log_static PUBLIC cxx_std_26)
    target_compile_definitions(libliui_log_static PRIVATE LIBLIUI_CORE_BUILD=1)
    target_include_directories(libliui_log_static
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/core)
    target_link_libraries(libliui_log_static PUBLIC Threads::Threads PRIVATE PkgConfig::SYSTEMD)
endif()

add_library(libliui_core_internal STATIC
    $<TARGET_OBJECTS:libliui_core_internal_objects>)
set_target_properties(libliui_core_internal PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(libliui_core_internal PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail
    ${PROTOCOL_OUT})
target_compile_features(libliui_core_internal PUBLIC cxx_std_26)
target_link_libraries(libliui_core_internal
    PUBLIC libliui_log
        PkgConfig::SYSTEMD
        PkgConfig::WAYLAND_CLIENT
        PkgConfig::XKBCOMMON
        PkgConfig::FREETYPE
        PkgConfig::HARFBUZZ
        PkgConfig::UNIBREAK
        PkgConfig::FRIBIDI
        PkgConfig::FONTCONFIG
        PkgConfig::VULKAN
        libliui_nanosvg
        Threads::Threads)

# Public library: the C ABI wrappers use the extracted internal implementation.
target_sources(libliui_core PRIVATE
    src/core/color.cpp
    src/core/window.cpp
    src/core/canvas.cpp
    src/core/canvas_state.cpp
    src/core/layer.cpp
    src/core/material.cpp
    src/core/image.cpp
    src/core/gradient.cpp
    src/core/text.cpp
    src/core/path.cpp
    src/core/path_draw.cpp
    src/core/text_layout.cpp
    src/core/text_context.cpp
    src/core/font.cpp)
target_include_directories(libliui_core PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
target_link_libraries(libliui_core PUBLIC libliui_log PRIVATE libliui_core_internal)
target_compile_options(libliui_core PRIVATE
    -Wno-missing-field-initializers
    -Wno-keyword-macro
    -Wno-c23-extensions)

if(LIBLIUI_BUILD_STATIC)
    add_library(libliui_core_static STATIC
        src/core/version.cpp
        src/core/error.cpp
        src/core/application.cpp
        src/core/color.cpp
        src/core/window.cpp
        src/core/canvas.cpp
        src/core/canvas_state.cpp
        src/core/layer.cpp
        src/core/material.cpp
        src/core/image.cpp
        src/core/gradient.cpp
        src/core/text.cpp
        src/core/text_context.cpp
        src/core/path.cpp
        src/core/path_draw.cpp
        src/core/text_layout.cpp
        src/core/font.cpp
        $<TARGET_OBJECTS:libliui_core_internal_objects>)
    add_library(libliui::core_static ALIAS libliui_core_static)

    set_target_properties(libliui_core_static PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME core_static
        OUTPUT_NAME libliui_core
        POSITION_INDEPENDENT_CODE ON)

    target_compile_features(libliui_core_static PUBLIC cxx_std_26)
    target_compile_definitions(libliui_core_static PRIVATE LIBLIUI_CORE_BUILD=1)
    target_include_directories(libliui_core_static
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail
            ${PROTOCOL_OUT}
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nanosvg)
    target_compile_options(libliui_core_static PRIVATE
        -Wno-missing-field-initializers
        -Wno-keyword-macro
        -Wno-c23-extensions)
    target_link_libraries(libliui_core_static
        PUBLIC libliui_log_static
        PRIVATE
            PkgConfig::SYSTEMD
            PkgConfig::WAYLAND_CLIENT
            PkgConfig::XKBCOMMON
            PkgConfig::FREETYPE
            PkgConfig::HARFBUZZ
            PkgConfig::UNIBREAK
            PkgConfig::FRIBIDI
            PkgConfig::FONTCONFIG
            PkgConfig::VULKAN
            Threads::Threads)
endif()

# Internal immediate-mode UI layer being migrated from Lyren. The public
# libliui_ui target/ABI will wrap this once the generic API is settled.
add_library(libliui_ui_internal STATIC
    src/ui/detail/ui/accessibility_export.cpp
    src/ui/detail/ui/frames.cpp
    src/ui/detail/i18n/catalog.cpp
    src/ui/detail/ui/layout.cpp
    src/ui/detail/ui/measure.cpp
    src/ui/detail/ui/pointer_input.cpp
    src/ui/detail/ui/shortcuts.cpp
    src/ui/detail/ui/tablet_pointer.cpp
    src/ui/detail/ui/text_caret.cpp
    src/ui/detail/ui/text_box.cpp
    src/ui/detail/ui/text_edit.cpp
    src/ui/detail/ui/theme.cpp
    src/ui/detail/ui/touch_pointer.cpp
    src/ui/detail/ui/ui.cpp
    src/ui/detail/ui/widgets.cpp)
set_target_properties(libliui_ui_internal PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(libliui_ui_internal PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/detail)
target_include_directories(libliui_ui_internal PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
target_compile_features(libliui_ui_internal PUBLIC cxx_std_26)
target_compile_options(libliui_ui_internal PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro
    -Wno-c23-extensions)
target_link_libraries(libliui_ui_internal PUBLIC libliui_core_internal)
target_link_libraries(libliui_ui_internal PRIVATE ICU::uc ICU::i18n)

set(LIBLIUI_UI_PUBLIC_SOURCES
    src/ui/detail/a11y/atspi_bridge.cpp
    src/ui/public/behavior.cpp
    src/ui/public/accessibility.cpp
    src/ui/public/button.cpp
    src/ui/public/breadcrumb.cpp
    src/ui/public/card.cpp
    src/ui/public/accordion.cpp
    src/ui/public/calendar_grid.cpp
    src/ui/public/canvas.cpp
    src/ui/public/civil_datetime.cpp
    src/ui/public/checkbox.cpp
    src/ui/public/color_swatch.cpp
    src/ui/public/color_palette.cpp
    src/ui/public/chip.cpp
    src/ui/public/badge.cpp
    src/ui/public/banner.cpp
    src/ui/public/avatar.cpp
    src/ui/public/app_bar.cpp
    src/ui/public/dialog.cpp
    src/ui/public/document.cpp
    src/ui/public/document_flow.cpp
    src/ui/public/document_table.cpp
    src/ui/public/markdown.cpp
    src/ui/public/event.cpp
    src/ui/public/xun.cpp
    src/ui/public/date_time_picker.cpp
    src/ui/public/i18n.cpp
    src/ui/public/label.cpp
    src/ui/public/number_input.cpp
    src/ui/public/list.cpp
    src/ui/public/icon.cpp
    src/ui/public/icon_button.cpp
    src/ui/public/progress.cpp
    src/ui/public/progress_ring.cpp
    src/ui/public/radio.cpp
    src/ui/public/range_slider.cpp
    src/ui/public/rating.cpp
    src/ui/public/layout.cpp
    src/ui/public/link.cpp
    src/ui/public/menu.cpp
    src/ui/public/menu_button.cpp
    src/ui/public/menu_bar.cpp
    src/ui/public/pillar_strip.cpp
    src/ui/public/pagination.cpp
    src/ui/public/popover.cpp
    src/ui/public/segmented.cpp
    src/ui/public/scrollbar.cpp
    src/ui/public/scroll_behavior.cpp
    src/ui/public/scroll_area.cpp
    src/ui/public/select.cpp
    src/ui/public/search_field.cpp
    src/ui/public/image.cpp
    src/ui/public/skeleton.cpp
    src/ui/public/slider.cpp
    src/ui/public/split_button.cpp
    src/ui/public/spinner.cpp
    src/ui/public/splitter.cpp
    src/ui/public/status_bar.cpp
    src/ui/public/stepper.cpp
    src/ui/public/table.cpp
    src/ui/public/timeline.cpp
    src/ui/public/tree_view.cpp
    src/ui/public/tabs.cpp
    src/ui/public/text_area.cpp
    src/ui/public/text_edit.cpp
    src/ui/public/text_layout.cpp
    src/ui/public/text_field.cpp
    src/ui/public/toast.cpp
    src/ui/public/theme.cpp
    src/ui/public/toggle.cpp
    src/ui/public/tooltip.cpp
    src/ui/detail/i18n/catalog.cpp
    src/ui/detail/ui/layout.cpp
    src/ui/detail/ui/theme.cpp
    src/core/detail/core/utf8.cpp
    src/core/detail/ui/types.cpp
    third_party/md4c/md4c.c
    third_party/md4c/entity.c)
add_library(libliui_ui SHARED ${LIBLIUI_UI_PUBLIC_SOURCES})
add_library(libliui::ui ALIAS libliui_ui)
set_target_properties(libliui_ui PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    EXPORT_NAME ui
    OUTPUT_NAME libliui_ui
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})
target_compile_features(libliui_ui PUBLIC cxx_std_26)
target_compile_definitions(libliui_ui PRIVATE LIBLIUI_UI_BUILD=1)
target_include_directories(libliui_ui
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/detail
        ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/md4c)
target_compile_options(libliui_ui PRIVATE
    -Wno-missing-field-initializers
    -Wno-keyword-macro)
target_link_libraries(libliui_ui
    PUBLIC libliui_core
    PRIVATE ICU::uc ICU::i18n PkgConfig::SYSTEMD Threads::Threads
            PkgConfig::FREETYPE PkgConfig::HARFBUZZ)
target_link_options(libliui_ui PRIVATE
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/ui/libliui_ui.map")
set_property(TARGET libliui_ui APPEND PROPERTY
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/libliui_ui.map")

if(LIBLIUI_BUILD_STATIC)
    add_library(libliui_ui_static STATIC ${LIBLIUI_UI_PUBLIC_SOURCES})
    add_library(libliui::ui_static ALIAS libliui_ui_static)
    set_target_properties(libliui_ui_static PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME ui_static
        OUTPUT_NAME libliui_ui
        POSITION_INDEPENDENT_CODE ON)
    target_compile_features(libliui_ui_static PUBLIC cxx_std_26)
    target_compile_definitions(libliui_ui_static PRIVATE LIBLIUI_UI_BUILD=1)
    target_include_directories(libliui_ui_static
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/detail
            ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/md4c)
    target_compile_options(libliui_ui_static PRIVATE
        -Wno-missing-field-initializers
        -Wno-keyword-macro)
    target_link_libraries(libliui_ui_static
        PUBLIC libliui_core_static
        PRIVATE ICU::uc ICU::i18n PkgConfig::SYSTEMD Threads::Threads
                PkgConfig::FREETYPE PkgConfig::HARFBUZZ)
endif()

# Optional compatibility projection from Agency World into the existing
# AT-SPI projection. It is a separate library so Agency Core stays independent of
# the legacy UI toolkit.
add_library(libliui_agency_atspi SHARED
    src/agency/atspi.cpp)
add_library(libliui::agency_atspi ALIAS libliui_agency_atspi)
set_target_properties(libliui_agency_atspi PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    EXPORT_NAME agency_atspi
    OUTPUT_NAME libliui_agency_atspi
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})
target_compile_features(libliui_agency_atspi PUBLIC cxx_std_26)
target_compile_definitions(libliui_agency_atspi PRIVATE LIBLIUI_AGENCY_ATSPI_BUILD=1)
target_include_directories(libliui_agency_atspi
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_options(libliui_agency_atspi PRIVATE
    -Wno-missing-field-initializers
    -Wno-keyword-macro)
target_link_libraries(libliui_agency_atspi
    PRIVATE libliui_agency libliui_ui nlohmann_json::nlohmann_json)
target_link_options(libliui_agency_atspi PRIVATE
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/agency/libliui_agency_atspi.map")
set_property(TARGET libliui_agency_atspi APPEND PROPERTY
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/agency/libliui_agency_atspi.map")

if(LIBLIUI_BUILD_STATIC)
    add_library(libliui_agency_atspi_static STATIC
        src/agency/atspi.cpp)
    add_library(libliui::agency_atspi_static ALIAS
        libliui_agency_atspi_static)
    set_target_properties(libliui_agency_atspi_static PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME agency_atspi_static
        OUTPUT_NAME libliui_agency_atspi
        POSITION_INDEPENDENT_CODE ON)
    target_compile_features(libliui_agency_atspi_static PUBLIC cxx_std_26)
    target_compile_definitions(libliui_agency_atspi_static PRIVATE
        LIBLIUI_AGENCY_ATSPI_BUILD=1)
    target_include_directories(libliui_agency_atspi_static
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_compile_options(libliui_agency_atspi_static PRIVATE
        -Wno-missing-field-initializers
        -Wno-keyword-macro)
    target_link_libraries(libliui_agency_atspi_static
        PUBLIC libliui::agency_static libliui::ui_static
               nlohmann_json::nlohmann_json)
endif()

# Optional application composition root: owns a World, optional server and
# optional AT-SPI projection, and drives their UI-thread tick.
add_library(libliui_agency_host SHARED
    src/agency_host/host.cpp
    src/agency_host/frame_snapshot.cpp)
add_library(libliui::agency_host ALIAS libliui_agency_host)
set_target_properties(libliui_agency_host PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    EXPORT_NAME agency_host
    OUTPUT_NAME libliui_agency_host
    VERSION ${PROJECT_VERSION}
    SOVERSION 1)
target_compile_features(libliui_agency_host PUBLIC cxx_std_26)
target_compile_definitions(libliui_agency_host PRIVATE LIBLIUI_AGENCY_HOST_BUILD=1)
target_include_directories(libliui_agency_host
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(libliui_agency_host
    PUBLIC libliui_agency
    PRIVATE libliui_agency_atspi)
if(LIBLIUI_BUILD_IMAGE)
    target_link_libraries(libliui_agency_host PRIVATE libliui_image)
    target_compile_definitions(libliui_agency_host PRIVATE LIBLIUI_AGENCY_HOST_HAS_IMAGE=1)
endif()
target_link_options(libliui_agency_host PRIVATE
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/agency_host/libliui_agency_host.map")
set_property(TARGET libliui_agency_host APPEND PROPERTY
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/agency_host/libliui_agency_host.map")

if(LIBLIUI_BUILD_STATIC)
    add_library(libliui_agency_host_static STATIC
        src/agency_host/host.cpp
        src/agency_host/frame_snapshot.cpp)
    add_library(libliui::agency_host_static ALIAS
        libliui_agency_host_static)
    set_target_properties(libliui_agency_host_static PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME agency_host_static
        OUTPUT_NAME libliui_agency_host
        POSITION_INDEPENDENT_CODE ON)
    target_compile_features(libliui_agency_host_static PUBLIC cxx_std_26)
    target_compile_definitions(libliui_agency_host_static PRIVATE
        LIBLIUI_AGENCY_HOST_BUILD=1)
    target_include_directories(libliui_agency_host_static
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_agency_host_static
        PUBLIC libliui::agency_static
        PRIVATE libliui::agency_atspi_static)
    if(LIBLIUI_BUILD_IMAGE)
        if(TARGET libliui_image_static)
            target_link_libraries(libliui_agency_host_static PRIVATE libliui_image_static)
        else()
            target_link_libraries(libliui_agency_host_static PRIVATE libliui_image)
        endif()
        target_compile_definitions(libliui_agency_host_static PRIVATE LIBLIUI_AGENCY_HOST_HAS_IMAGE=1)
    endif()
endif()

# Optional projection from the existing UI accessibility snapshot into Agency
# World. It is separate from Agency Core and from the AT-SPI projection so
# applications can adopt it without pulling in the accessibility bus.
add_library(libliui_ui_agency SHARED
    src/ui_agency/projection.cpp)
add_library(libliui::ui_agency ALIAS libliui_ui_agency)
set_target_properties(libliui_ui_agency PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    EXPORT_NAME ui_agency
    OUTPUT_NAME libliui_ui_agency
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})
target_compile_features(libliui_ui_agency PUBLIC cxx_std_26)
target_compile_definitions(libliui_ui_agency PRIVATE LIBLIUI_UI_AGENCY_BUILD=1)
target_include_directories(libliui_ui_agency
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_options(libliui_ui_agency PRIVATE
    -Wno-keyword-macro)
target_link_libraries(libliui_ui_agency
    PRIVATE libliui_agency libliui_ui)
target_link_options(libliui_ui_agency PRIVATE
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/ui_agency/libliui_ui_agency.map")
set_property(TARGET libliui_ui_agency APPEND PROPERTY
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui_agency/libliui_ui_agency.map")

if(LIBLIUI_BUILD_STATIC)
    add_library(libliui_ui_agency_static STATIC
        src/ui_agency/projection.cpp)
    add_library(libliui::ui_agency_static ALIAS libliui_ui_agency_static)
    set_target_properties(libliui_ui_agency_static PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME ui_agency_static
        OUTPUT_NAME libliui_ui_agency
        POSITION_INDEPENDENT_CODE ON)
    target_compile_features(libliui_ui_agency_static PUBLIC cxx_std_26)
    target_compile_definitions(libliui_ui_agency_static PRIVATE
        LIBLIUI_UI_AGENCY_BUILD=1)
    target_include_directories(libliui_ui_agency_static
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_compile_options(libliui_ui_agency_static PRIVATE
        -Wno-keyword-macro)
    target_link_libraries(libliui_ui_agency_static
        PUBLIC libliui::agency_static libliui::ui_static)
endif()

# Optional projection of Canvas state into Agency World.
add_library(libliui_canvas_agency SHARED
    src/canvas_agency/projection.cpp)
add_library(libliui::canvas_agency ALIAS libliui_canvas_agency)
set_target_properties(libliui_canvas_agency PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    EXPORT_NAME canvas_agency
    OUTPUT_NAME libliui_canvas_agency
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR})
target_compile_features(libliui_canvas_agency PUBLIC cxx_std_26)
target_compile_definitions(libliui_canvas_agency PRIVATE LIBLIUI_CANVAS_AGENCY_BUILD=1)
target_include_directories(libliui_canvas_agency
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_options(libliui_canvas_agency PRIVATE
    -Wno-keyword-macro)
target_link_libraries(libliui_canvas_agency
    PRIVATE libliui_agency libliui_core)
target_link_options(libliui_canvas_agency PRIVATE
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/canvas_agency/libliui_canvas_agency.map")
set_property(TARGET libliui_canvas_agency APPEND PROPERTY
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/canvas_agency/libliui_canvas_agency.map")

if(LIBLIUI_BUILD_STATIC)
    add_library(libliui_canvas_agency_static STATIC
        src/canvas_agency/projection.cpp)
    add_library(libliui::canvas_agency_static ALIAS
        libliui_canvas_agency_static)
    set_target_properties(libliui_canvas_agency_static PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME canvas_agency_static
        OUTPUT_NAME libliui_canvas_agency
        POSITION_INDEPENDENT_CODE ON)
    target_compile_features(libliui_canvas_agency_static PUBLIC cxx_std_26)
    target_compile_definitions(libliui_canvas_agency_static PRIVATE
        LIBLIUI_CANVAS_AGENCY_BUILD=1)
    target_include_directories(libliui_canvas_agency_static
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_compile_options(libliui_canvas_agency_static PRIVATE
        -Wno-keyword-macro)
    target_link_libraries(libliui_canvas_agency_static
        PUBLIC libliui::agency_static libliui::core_static)
endif()

add_library(libliui_ui_atspi STATIC
    src/ui/detail/a11y/atspi_bridge.cpp)
set_target_properties(libliui_ui_atspi PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(libliui_ui_atspi PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/detail)
target_compile_features(libliui_ui_atspi PUBLIC cxx_std_26)
target_compile_options(libliui_ui_atspi PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro
    -Wno-c23-extensions
    -Wno-c99-extensions)
target_link_libraries(libliui_ui_atspi
    PUBLIC libliui_ui_internal
    PRIVATE PkgConfig::SYSTEMD Threads::Threads)

if(LIBLIUI_BUILD_IMAGE)
    add_library(libliui_image SHARED src/image/image.cpp)
    add_library(libliui::image ALIAS libliui_image)
    set_target_properties(libliui_image PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME image
        OUTPUT_NAME libliui_image
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_image PUBLIC cxx_std_26)
    target_compile_definitions(libliui_image PRIVATE LIBLIUI_IMAGE_BUILD=1)
    target_include_directories(libliui_image
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
    target_link_libraries(libliui_image PRIVATE PkgConfig::PNG)
    target_link_options(libliui_image PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/image/libliui_image.map")
    set_property(TARGET libliui_image APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/image/libliui_image.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_image_static STATIC src/image/image.cpp)
        add_library(libliui::image_static ALIAS libliui_image_static)
        set_target_properties(libliui_image_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME image_static
            OUTPUT_NAME libliui_image
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_image_static PUBLIC cxx_std_26)
        target_compile_definitions(libliui_image_static PRIVATE LIBLIUI_IMAGE_BUILD=1)
        target_include_directories(libliui_image_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
            PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
        target_link_libraries(libliui_image_static PUBLIC PkgConfig::PNG)
    endif()
endif()

if(LIBLIUI_BUILD_CLIPBOARD)
    add_library(libliui_clipboard SHARED src/clipboard/clipboard.cpp)
    add_library(libliui::clipboard ALIAS libliui_clipboard)
    set_target_properties(libliui_clipboard PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME clipboard
        OUTPUT_NAME libliui_clipboard
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_clipboard PUBLIC cxx_std_26)
    target_compile_definitions(libliui_clipboard PRIVATE
        LIBLIUI_CLIPBOARD_BUILD=1)
    target_include_directories(libliui_clipboard
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_clipboard PRIVATE PkgConfig::WAYLAND_CLIENT)
    set(LIBLIUI_CLIPBOARD_PROTOCOL_OUT ${CMAKE_BINARY_DIR}/clipboard-protocols)
    file(MAKE_DIRECTORY ${LIBLIUI_CLIPBOARD_PROTOCOL_OUT})
    add_custom_command(
        OUTPUT
            ${LIBLIUI_CLIPBOARD_PROTOCOL_OUT}/ext-data-control-v1-client.h
            ${LIBLIUI_CLIPBOARD_PROTOCOL_OUT}/ext-data-control-v1.c
        COMMAND ${WAYLAND_SCANNER} client-header
            ${WP_DIR}/staging/ext-data-control/ext-data-control-v1.xml
            ${LIBLIUI_CLIPBOARD_PROTOCOL_OUT}/ext-data-control-v1-client.h
        COMMAND ${WAYLAND_SCANNER} private-code
            ${WP_DIR}/staging/ext-data-control/ext-data-control-v1.xml
            ${LIBLIUI_CLIPBOARD_PROTOCOL_OUT}/ext-data-control-v1.c
        DEPENDS ${WP_DIR}/staging/ext-data-control/ext-data-control-v1.xml
        VERBATIM)
    target_sources(libliui_clipboard PRIVATE
        ${LIBLIUI_CLIPBOARD_PROTOCOL_OUT}/ext-data-control-v1-client.h
        ${LIBLIUI_CLIPBOARD_PROTOCOL_OUT}/ext-data-control-v1.c)
    target_include_directories(libliui_clipboard PRIVATE
        ${LIBLIUI_CLIPBOARD_PROTOCOL_OUT})
    target_link_options(libliui_clipboard PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/clipboard/libliui_clipboard.map")
    set_property(TARGET libliui_clipboard APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/clipboard/libliui_clipboard.map")
endif()

if(LIBLIUI_BUILD_MEDIA_LIBRARY)
    add_library(libliui_media_library SHARED
        src/media/library.cpp)
    add_library(libliui::media_library ALIAS libliui_media_library)
    set_target_properties(libliui_media_library PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_library
        OUTPUT_NAME libliui_media_library
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_library PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_library PRIVATE
        LIBLIUI_MEDIA_LIBRARY_BUILD=1)
    target_include_directories(libliui_media_library
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_library
        PUBLIC libliui::media_core)
    target_link_options(libliui_media_library PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_library.map")
    set_property(TARGET libliui_media_library APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_library.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_library_static STATIC
            src/media/library.cpp)
        add_library(libliui::media_library_static ALIAS
            libliui_media_library_static)
        set_target_properties(libliui_media_library_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_library_static
            OUTPUT_NAME libliui_media_library
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_library_static PUBLIC
            cxx_std_26)
        target_compile_definitions(libliui_media_library_static PRIVATE
            LIBLIUI_MEDIA_LIBRARY_BUILD=1)
        target_include_directories(libliui_media_library_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_library_static
            PUBLIC libliui::media_core_static)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_METADATA)
    add_library(libliui_media_metadata SHARED src/media/metadata.cpp)
    add_library(libliui::media_metadata ALIAS libliui_media_metadata)
    set_target_properties(libliui_media_metadata PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_metadata
        OUTPUT_NAME libliui_media_metadata
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_metadata PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_metadata PRIVATE
        LIBLIUI_MEDIA_METADATA_BUILD=1)
    target_include_directories(libliui_media_metadata
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_metadata
        PUBLIC libliui::media_core PkgConfig::TAGLIB_METADATA)
    target_link_options(libliui_media_metadata PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_metadata.map")
    set_property(TARGET libliui_media_metadata APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_metadata.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_metadata_static STATIC
            src/media/metadata.cpp)
        add_library(libliui::media_metadata_static ALIAS
            libliui_media_metadata_static)
        set_target_properties(libliui_media_metadata_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_metadata_static
            OUTPUT_NAME libliui_media_metadata
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_metadata_static PUBLIC
            cxx_std_26)
        target_compile_definitions(libliui_media_metadata_static PRIVATE
            LIBLIUI_MEDIA_METADATA_BUILD=1)
        target_include_directories(libliui_media_metadata_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_metadata_static
            PUBLIC libliui::media_core_static PkgConfig::TAGLIB_METADATA)
    endif()
endif()

if(LIBLIUI_BUILD_NET)
    add_library(libliui_net SHARED src/net/http.cpp)
    add_library(libliui::net ALIAS libliui_net)
    set_target_properties(libliui_net PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME net
        OUTPUT_NAME libliui_net
        VERSION ${PROJECT_VERSION}
        SOVERSION 1)
    target_compile_features(libliui_net PUBLIC cxx_std_26)
    target_compile_definitions(libliui_net PRIVATE LIBLIUI_NET_BUILD=1)
    target_include_directories(libliui_net
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_net PRIVATE
        PkgConfig::CURL Threads::Threads)
    target_link_options(libliui_net PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/net/libliui_net.map")
    set_property(TARGET libliui_net APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/net/libliui_net.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_net_static STATIC src/net/http.cpp)
        add_library(libliui::net_static ALIAS libliui_net_static)
        set_target_properties(libliui_net_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME net_static
            OUTPUT_NAME libliui_net
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_net_static PUBLIC cxx_std_26)
        target_compile_definitions(libliui_net_static PRIVATE LIBLIUI_NET_BUILD=1)
        target_include_directories(libliui_net_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_net_static
            PUBLIC PkgConfig::CURL Threads::Threads)
    endif()
endif()

if(LIBLIUI_BUILD_UNIX)
    add_library(libliui_unix SHARED
        src/unix/unix.cpp
        src/unix/client.cpp
        src/unix/file.cpp
        src/unix/process.cpp
        src/unix/journal.cpp)
    add_library(libliui::unix ALIAS libliui_unix)
    set_target_properties(libliui_unix PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME unix
        OUTPUT_NAME libliui_unix
        VERSION ${PROJECT_VERSION}
        SOVERSION 2)
    target_compile_features(libliui_unix PUBLIC cxx_std_26)
    target_compile_definitions(libliui_unix PRIVATE
        LIBLIUI_UNIX_BUILD=1
        LIBLIUI_UNIX_BUILD_CAPABILITY_DIR="${CMAKE_CURRENT_SOURCE_DIR}/capabilities/unix")
    target_include_directories(libliui_unix
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
    target_link_libraries(libliui_unix PRIVATE
        nlohmann_json::nlohmann_json PkgConfig::SYSTEMD)
    target_link_options(libliui_unix PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/unix/libliui_unix.map")
    set_property(TARGET libliui_unix APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/unix/libliui_unix.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_unix_static STATIC
            src/unix/unix.cpp
            src/unix/client.cpp
            src/unix/file.cpp
            src/unix/process.cpp
            src/unix/journal.cpp)
        add_library(libliui::unix_static ALIAS libliui_unix_static)
        set_target_properties(libliui_unix_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME unix_static
            OUTPUT_NAME libliui_unix
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_unix_static PUBLIC cxx_std_26)
        target_compile_definitions(libliui_unix_static PRIVATE
            LIBLIUI_UNIX_BUILD=1
            LIBLIUI_UNIX_BUILD_CAPABILITY_DIR="${CMAKE_CURRENT_SOURCE_DIR}/capabilities/unix")
        target_include_directories(libliui_unix_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
            PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
        target_link_libraries(libliui_unix_static
            PUBLIC nlohmann_json::nlohmann_json PRIVATE PkgConfig::SYSTEMD)
    endif()
endif()

if(LIBLIUI_BUILD_DESKTOP)
    pkg_check_modules(DESKTOP_PIPEWIRE REQUIRED IMPORTED_TARGET
        libpipewire-0.3>=1.0)
    pkg_check_modules(DESKTOP_EI REQUIRED IMPORTED_TARGET libei-1.0>=1.6)
    pkg_check_modules(DESKTOP_EIS REQUIRED IMPORTED_TARGET libeis-1.0>=1.6)
    pkg_check_modules(DESKTOP_PNG REQUIRED IMPORTED_TARGET libpng)
    pkg_check_modules(DESKTOP_TURBOJPEG REQUIRED IMPORTED_TARGET
        libturbojpeg)
    pkg_check_modules(DESKTOP_TESSERACT REQUIRED IMPORTED_TARGET tesseract)
    add_library(libliui_desktop SHARED
        src/desktop/desktop.cpp)
    add_library(libliui::desktop ALIAS libliui_desktop)
    set_target_properties(libliui_desktop PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME desktop
        OUTPUT_NAME libliui_desktop
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_desktop PUBLIC cxx_std_26)
    target_compile_definitions(libliui_desktop PRIVATE
        LIBLIUI_DESKTOP_BUILD=1)
    target_include_directories(libliui_desktop
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
    target_link_libraries(libliui_desktop PRIVATE
        PkgConfig::SYSTEMD Threads::Threads
        nlohmann_json::nlohmann_json PkgConfig::DESKTOP_PIPEWIRE
        PkgConfig::DESKTOP_EI PkgConfig::DESKTOP_PNG
        PkgConfig::DESKTOP_TURBOJPEG PkgConfig::DESKTOP_TESSERACT)
    target_link_options(libliui_desktop PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/desktop/libliui_desktop.map")
    set_property(TARGET libliui_desktop APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/desktop/libliui_desktop.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_desktop_static STATIC
            src/desktop/desktop.cpp)
        add_library(libliui::desktop_static ALIAS libliui_desktop_static)
        set_target_properties(libliui_desktop_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME desktop_static
            OUTPUT_NAME libliui_desktop
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_desktop_static PUBLIC cxx_std_26)
        target_compile_definitions(libliui_desktop_static PRIVATE
            LIBLIUI_DESKTOP_BUILD=1)
        target_include_directories(libliui_desktop_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
            PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
        target_link_libraries(libliui_desktop_static
            PUBLIC PkgConfig::SYSTEMD Threads::Threads
                   nlohmann_json::nlohmann_json PkgConfig::DESKTOP_PIPEWIRE
                   PkgConfig::DESKTOP_EI PkgConfig::DESKTOP_PNG
                   PkgConfig::DESKTOP_TURBOJPEG PkgConfig::DESKTOP_TESSERACT)
    endif()
endif()

if(LIBLIUI_BUILD_TRAY)
    add_library(libliui_tray SHARED
        src/tray/tray.cpp)
    add_library(libliui::tray ALIAS libliui_tray)
    set_target_properties(libliui_tray PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME tray
        OUTPUT_NAME libliui_tray
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_tray PUBLIC cxx_std_26)
    target_compile_definitions(libliui_tray PRIVATE
        LIBLIUI_TRAY_BUILD=1)
    target_include_directories(libliui_tray
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_tray PRIVATE
        PkgConfig::SYSTEMD Threads::Threads)
    target_link_options(libliui_tray PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/tray/libliui_tray.map")
    set_property(TARGET libliui_tray APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/tray/libliui_tray.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_tray_static STATIC
            src/tray/tray.cpp)
        add_library(libliui::tray_static ALIAS libliui_tray_static)
        set_target_properties(libliui_tray_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME tray_static
            OUTPUT_NAME libliui_tray
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_tray_static PUBLIC cxx_std_26)
        target_compile_definitions(libliui_tray_static PRIVATE
            LIBLIUI_TRAY_BUILD=1)
        target_include_directories(libliui_tray_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_tray_static
            PUBLIC PkgConfig::SYSTEMD Threads::Threads)
    endif()
endif()

if(LIBLIUI_BUILD_ICONS)
    add_library(libliui_icons SHARED src/icons/svg.cpp)
    add_library(libliui::icons ALIAS libliui_icons)
    set_target_properties(libliui_icons PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME icons
        OUTPUT_NAME libliui_icons
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_icons PUBLIC cxx_std_26)
    target_compile_definitions(libliui_icons PRIVATE LIBLIUI_ICONS_BUILD=1)
    target_include_directories(libliui_icons
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nanosvg)
    target_link_options(libliui_icons PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/icons/libliui_icons.map")
    set_property(TARGET libliui_icons APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/icons/libliui_icons.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_icons_static STATIC src/icons/svg.cpp)
        add_library(libliui::icons_static ALIAS libliui_icons_static)
        set_target_properties(libliui_icons_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME icons_static
            OUTPUT_NAME libliui_icons
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_icons_static PUBLIC cxx_std_26)
        target_compile_definitions(libliui_icons_static PRIVATE LIBLIUI_ICONS_BUILD=1)
        target_include_directories(libliui_icons_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
            PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/third_party/nanosvg)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA)
    add_library(libliui_media_core SHARED src/media/core.cpp)
    add_library(libliui::media_core ALIAS libliui_media_core)
    set_target_properties(libliui_media_core PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_core
        OUTPUT_NAME libliui_media_core
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_core PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_core PRIVATE
        LIBLIUI_MEDIA_CORE_BUILD=1)
    target_include_directories(libliui_media_core
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_options(libliui_media_core PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_core.map")
    set_property(TARGET libliui_media_core APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_core.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_core_static STATIC src/media/core.cpp)
        add_library(libliui::media_core_static ALIAS libliui_media_core_static)
        set_target_properties(libliui_media_core_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_core_static
            OUTPUT_NAME libliui_media_core
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_core_static PUBLIC cxx_std_26)
        target_compile_definitions(libliui_media_core_static PRIVATE
            LIBLIUI_MEDIA_CORE_BUILD=1)
        target_include_directories(libliui_media_core_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_PLAYER)
    add_library(libliui_media_player SHARED src/media/player.cpp)
    add_library(libliui::media_player ALIAS libliui_media_player)
    set_target_properties(libliui_media_player PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_player
        OUTPUT_NAME libliui_media_player
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_player PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_player PRIVATE
        LIBLIUI_MEDIA_PLAYER_BUILD=1)
    target_include_directories(libliui_media_player
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_player PUBLIC libliui_media_core)
    target_link_options(libliui_media_player PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_player.map")
    set_property(TARGET libliui_media_player APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_player.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_player_static STATIC
            src/media/player.cpp)
        add_library(libliui::media_player_static ALIAS
            libliui_media_player_static)
        set_target_properties(libliui_media_player_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_player_static
            OUTPUT_NAME libliui_media_player
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_player_static PUBLIC
            cxx_std_26)
        target_compile_definitions(libliui_media_player_static PRIVATE
            LIBLIUI_MEDIA_PLAYER_BUILD=1)
        target_include_directories(libliui_media_player_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_player_static
            PUBLIC libliui::media_core_static)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_LOCAL)
    add_library(libliui_media_local SHARED src/media/local.cpp)
    add_library(libliui::media_local ALIAS libliui_media_local)
    set_target_properties(libliui_media_local PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_local
        OUTPUT_NAME libliui_media_local
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_local PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_local PRIVATE
        LIBLIUI_MEDIA_LOCAL_BUILD=1)
    target_include_directories(libliui_media_local
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_local
        PUBLIC libliui_media_core
        PRIVATE PkgConfig::TAGLIB)
    target_link_options(libliui_media_local PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_local.map")
    set_property(TARGET libliui_media_local APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_local.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_local_static STATIC
            src/media/local.cpp)
        add_library(libliui::media_local_static ALIAS
            libliui_media_local_static)
        set_target_properties(libliui_media_local_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_local_static
            OUTPUT_NAME libliui_media_local
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_local_static PUBLIC
            cxx_std_26)
        target_compile_definitions(libliui_media_local_static PRIVATE
            LIBLIUI_MEDIA_LOCAL_BUILD=1)
        target_include_directories(libliui_media_local_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_local_static
            PUBLIC libliui::media_core_static PkgConfig::TAGLIB)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_AUDIO_OUTPUT)
    add_library(libliui_media_audio_output SHARED
        src/media/audio_output.cpp)
    add_library(libliui::media_audio_output ALIAS libliui_media_audio_output)
    set_target_properties(libliui_media_audio_output PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_audio_output
        OUTPUT_NAME libliui_media_audio_output
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_audio_output PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_audio_output PRIVATE
        LIBLIUI_MEDIA_AUDIO_OUTPUT_BUILD=1)
    target_include_directories(libliui_media_audio_output
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_audio_output
        PRIVATE PkgConfig::PIPEWIRE)
    target_link_options(libliui_media_audio_output PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_audio_output.map")
    set_property(TARGET libliui_media_audio_output APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_audio_output.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_audio_output_static STATIC
            src/media/audio_output.cpp)
        add_library(libliui::media_audio_output_static ALIAS
            libliui_media_audio_output_static)
        set_target_properties(libliui_media_audio_output_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_audio_output_static
            OUTPUT_NAME libliui_media_audio_output
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_audio_output_static PUBLIC
            cxx_std_26)
        target_compile_definitions(libliui_media_audio_output_static PRIVATE
            LIBLIUI_MEDIA_AUDIO_OUTPUT_BUILD=1)
        target_include_directories(libliui_media_audio_output_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_audio_output_static
            PUBLIC PkgConfig::PIPEWIRE)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_UI)
    add_library(libliui_media_ui SHARED src/media/ui.cpp)
    add_library(libliui::media_ui ALIAS libliui_media_ui)
    set_target_properties(libliui_media_ui PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_ui
        OUTPUT_NAME libliui_media_ui
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_ui PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_ui PRIVATE
        LIBLIUI_MEDIA_UI_BUILD=1)
    target_include_directories(libliui_media_ui
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_ui PUBLIC libliui_ui)
    target_link_options(libliui_media_ui PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_ui.map")
    set_property(TARGET libliui_media_ui APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_ui.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_ui_static STATIC src/media/ui.cpp)
        add_library(libliui::media_ui_static ALIAS libliui_media_ui_static)
        set_target_properties(libliui_media_ui_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_ui_static
            OUTPUT_NAME libliui_media_ui
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_ui_static PUBLIC cxx_std_26)
        target_compile_definitions(libliui_media_ui_static PRIVATE
            LIBLIUI_MEDIA_UI_BUILD=1)
        target_include_directories(libliui_media_ui_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_ui_static
            PUBLIC libliui::ui_static)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_PROVIDERS)
    add_library(libliui_media_providers SHARED src/media/providers.cpp)
    add_library(libliui::media_providers ALIAS libliui_media_providers)
    set_target_properties(libliui_media_providers PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_providers
        OUTPUT_NAME libliui_media_providers
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_providers PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_providers PRIVATE
        LIBLIUI_MEDIA_PROVIDERS_BUILD=1)
    target_include_directories(libliui_media_providers
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_providers
        PUBLIC libliui_media_core libliui_media_local)
    target_link_options(libliui_media_providers PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_providers.map")
    set_property(TARGET libliui_media_providers APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_providers.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_providers_static STATIC
            src/media/providers.cpp)
        add_library(libliui::media_providers_static ALIAS
            libliui_media_providers_static)
        set_target_properties(libliui_media_providers_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_providers_static
            OUTPUT_NAME libliui_media_providers
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_providers_static PUBLIC
            cxx_std_26)
        target_compile_definitions(libliui_media_providers_static PRIVATE
            LIBLIUI_MEDIA_PROVIDERS_BUILD=1)
        target_include_directories(libliui_media_providers_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_providers_static
            PUBLIC libliui::media_core_static libliui::media_local_static)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_NET)
    add_library(libliui_media_net SHARED src/media/net.cpp)
    add_library(libliui::media_net ALIAS libliui_media_net)
    set_target_properties(libliui_media_net PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_net
        OUTPUT_NAME libliui_media_net
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_net PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_net PRIVATE
        LIBLIUI_MEDIA_NET_BUILD=1)
    target_include_directories(libliui_media_net
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_net
        PUBLIC libliui_media_core libliui_net)
    target_link_options(libliui_media_net PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_net.map")
    set_property(TARGET libliui_media_net APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_net.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_net_static STATIC src/media/net.cpp)
        add_library(libliui::media_net_static ALIAS
            libliui_media_net_static)
        set_target_properties(libliui_media_net_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_net_static
            OUTPUT_NAME libliui_media_net
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_net_static PUBLIC cxx_std_26)
        target_compile_definitions(libliui_media_net_static PRIVATE
            LIBLIUI_MEDIA_NET_BUILD=1)
        target_include_directories(libliui_media_net_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_net_static
            PUBLIC libliui::media_core_static libliui::net_static)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_ACCOUNTS)
    add_library(libliui_media_accounts SHARED src/media/accounts.cpp)
    add_library(libliui::media_accounts ALIAS libliui_media_accounts)
    set_target_properties(libliui_media_accounts PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_accounts
        OUTPUT_NAME libliui_media_accounts
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_accounts PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_accounts PRIVATE
        LIBLIUI_MEDIA_ACCOUNTS_BUILD=1)
    target_include_directories(libliui_media_accounts
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_accounts
        PUBLIC libliui_media_core)
    target_link_options(libliui_media_accounts PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_accounts.map")
    set_property(TARGET libliui_media_accounts APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_accounts.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_accounts_static STATIC
            src/media/accounts.cpp)
        add_library(libliui::media_accounts_static ALIAS
            libliui_media_accounts_static)
        set_target_properties(libliui_media_accounts_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_accounts_static
            OUTPUT_NAME libliui_media_accounts
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_accounts_static PUBLIC
            cxx_std_26)
        target_compile_definitions(libliui_media_accounts_static PRIVATE
            LIBLIUI_MEDIA_ACCOUNTS_BUILD=1)
        target_include_directories(libliui_media_accounts_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_accounts_static
            PUBLIC libliui::media_core_static)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_ACCOUNTS_KEYRING)
    add_library(libliui_media_accounts_keyring SHARED
        src/media/accounts_keyring.cpp)
    add_library(libliui::media_accounts_keyring ALIAS
        libliui_media_accounts_keyring)
    set_target_properties(libliui_media_accounts_keyring PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_accounts_keyring
        OUTPUT_NAME libliui_media_accounts_keyring
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_accounts_keyring PUBLIC
        cxx_std_26)
    target_compile_definitions(libliui_media_accounts_keyring PRIVATE
        LIBLIUI_MEDIA_ACCOUNTS_KEYRING_BUILD=1)
    target_include_directories(libliui_media_accounts_keyring
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_accounts_keyring
        PUBLIC libliui::media_core libliui::media_accounts
               PkgConfig::LIBSECRET)
    target_link_options(libliui_media_accounts_keyring PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_accounts_keyring.map")
    set_property(TARGET libliui_media_accounts_keyring APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_accounts_keyring.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_accounts_keyring_static STATIC
            src/media/accounts_keyring.cpp)
        add_library(libliui::media_accounts_keyring_static ALIAS
            libliui_media_accounts_keyring_static)
        set_target_properties(libliui_media_accounts_keyring_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_accounts_keyring_static
            OUTPUT_NAME libliui_media_accounts_keyring
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_accounts_keyring_static PUBLIC
            cxx_std_26)
        target_compile_definitions(libliui_media_accounts_keyring_static
            PRIVATE LIBLIUI_MEDIA_ACCOUNTS_KEYRING_BUILD=1)
        target_include_directories(libliui_media_accounts_keyring_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_accounts_keyring_static
            PUBLIC libliui::media_core_static
                   libliui::media_accounts_static PkgConfig::LIBSECRET)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_OAUTH)
    add_library(libliui_media_oauth SHARED src/media/oauth.cpp)
    add_library(libliui::media_oauth ALIAS libliui_media_oauth)
    set_target_properties(libliui_media_oauth PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_oauth
        OUTPUT_NAME libliui_media_oauth
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_oauth PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_oauth PRIVATE
        LIBLIUI_MEDIA_OAUTH_BUILD=1)
    target_include_directories(libliui_media_oauth
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
    target_link_libraries(libliui_media_oauth
        PUBLIC libliui::media_core libliui::net)
    target_link_options(libliui_media_oauth PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_oauth.map")
    set_property(TARGET libliui_media_oauth APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_oauth.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_oauth_static STATIC src/media/oauth.cpp)
        add_library(libliui::media_oauth_static ALIAS
            libliui_media_oauth_static)
        set_target_properties(libliui_media_oauth_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_oauth_static
            OUTPUT_NAME libliui_media_oauth
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_oauth_static PUBLIC cxx_std_26)
        target_compile_definitions(libliui_media_oauth_static PRIVATE
            LIBLIUI_MEDIA_OAUTH_BUILD=1)
        target_include_directories(libliui_media_oauth_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
            PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
        target_link_libraries(libliui_media_oauth_static
            PUBLIC libliui::media_core_static libliui::net_static)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_OAUTH_ACCOUNTS)
    add_library(libliui_media_oauth_accounts SHARED
        src/media/oauth_accounts.cpp)
    add_library(libliui::media_oauth_accounts ALIAS
        libliui_media_oauth_accounts)
    set_target_properties(libliui_media_oauth_accounts PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_oauth_accounts
        OUTPUT_NAME libliui_media_oauth_accounts
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_oauth_accounts PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_oauth_accounts PRIVATE
        LIBLIUI_MEDIA_OAUTH_ACCOUNTS_BUILD=1)
    target_include_directories(libliui_media_oauth_accounts
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_oauth_accounts
        PUBLIC libliui::media_core libliui::media_oauth
               libliui::media_accounts)
    target_link_options(libliui_media_oauth_accounts PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_oauth_accounts.map")
    set_property(TARGET libliui_media_oauth_accounts APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_oauth_accounts.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_oauth_accounts_static STATIC
            src/media/oauth_accounts.cpp)
        add_library(libliui::media_oauth_accounts_static ALIAS
            libliui_media_oauth_accounts_static)
        set_target_properties(libliui_media_oauth_accounts_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_oauth_accounts_static
            OUTPUT_NAME libliui_media_oauth_accounts
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_oauth_accounts_static PUBLIC
            cxx_std_26)
        target_compile_definitions(libliui_media_oauth_accounts_static
            PRIVATE LIBLIUI_MEDIA_OAUTH_ACCOUNTS_BUILD=1)
        target_include_directories(libliui_media_oauth_accounts_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_oauth_accounts_static
            PUBLIC libliui::media_core_static
                   libliui::media_oauth_static
                   libliui::media_accounts_static)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_LYRICS)
    add_library(libliui_media_lyrics SHARED src/media/lyrics.cpp)
    add_library(libliui::media_lyrics ALIAS libliui_media_lyrics)
    set_target_properties(libliui_media_lyrics PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_lyrics
        OUTPUT_NAME libliui_media_lyrics
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_lyrics PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_lyrics PRIVATE
        LIBLIUI_MEDIA_LYRICS_BUILD=1)
    target_include_directories(libliui_media_lyrics
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_lyrics
        PUBLIC libliui::media_core)
    target_link_options(libliui_media_lyrics PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_lyrics.map")
    set_property(TARGET libliui_media_lyrics APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_lyrics.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_lyrics_static STATIC src/media/lyrics.cpp)
        add_library(libliui::media_lyrics_static ALIAS
            libliui_media_lyrics_static)
        set_target_properties(libliui_media_lyrics_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_lyrics_static
            OUTPUT_NAME libliui_media_lyrics
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_lyrics_static PUBLIC cxx_std_26)
        target_compile_definitions(libliui_media_lyrics_static PRIVATE
            LIBLIUI_MEDIA_LYRICS_BUILD=1)
        target_include_directories(libliui_media_lyrics_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_lyrics_static
            PUBLIC libliui::media_core_static)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_PLAYLIST)
    add_library(libliui_media_playlist SHARED
        src/media/playlist.cpp)
    add_library(libliui::media_playlist ALIAS libliui_media_playlist)
    set_target_properties(libliui_media_playlist PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_playlist
        OUTPUT_NAME libliui_media_playlist
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_playlist PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_playlist PRIVATE
        LIBLIUI_MEDIA_PLAYLIST_BUILD=1)
    target_include_directories(libliui_media_playlist
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_playlist
        PUBLIC libliui::media_core)
    target_link_options(libliui_media_playlist PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_playlist.map")
    set_property(TARGET libliui_media_playlist APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_playlist.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_playlist_static STATIC
            src/media/playlist.cpp)
        add_library(libliui::media_playlist_static ALIAS
            libliui_media_playlist_static)
        set_target_properties(libliui_media_playlist_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_playlist_static
            OUTPUT_NAME libliui_media_playlist
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_playlist_static PUBLIC
            cxx_std_26)
        target_compile_definitions(libliui_media_playlist_static PRIVATE
            LIBLIUI_MEDIA_PLAYLIST_BUILD=1)
        target_include_directories(libliui_media_playlist_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_playlist_static
            PUBLIC libliui::media_core_static)
    endif()
endif()

if(LIBLIUI_BUILD_MEDIA_COVER)
    add_library(libliui_media_cover SHARED src/media/cover.cpp)
    add_library(libliui::media_cover ALIAS libliui_media_cover)
    set_target_properties(libliui_media_cover PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_cover
        OUTPUT_NAME libliui_media_cover
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_cover PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_cover PRIVATE
        LIBLIUI_MEDIA_COVER_BUILD=1)
    target_include_directories(libliui_media_cover
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_cover
        PUBLIC libliui::media_core PkgConfig::TAGLIB_COVER)
    target_link_options(libliui_media_cover PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_cover.map")
    set_property(TARGET libliui_media_cover APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_cover.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_cover_static STATIC src/media/cover.cpp)
        add_library(libliui::media_cover_static ALIAS
            libliui_media_cover_static)
        set_target_properties(libliui_media_cover_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_cover_static
            OUTPUT_NAME libliui_media_cover
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_cover_static PUBLIC cxx_std_26)
        target_compile_definitions(libliui_media_cover_static PRIVATE
            LIBLIUI_MEDIA_COVER_BUILD=1)
        target_include_directories(libliui_media_cover_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_cover_static
            PUBLIC libliui::media_core_static PkgConfig::TAGLIB_COVER)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_AUDIO_DECODE)
    add_library(libliui_media_audio_decode SHARED src/media/audio_decode.cpp)
    add_library(libliui::media_audio_decode ALIAS libliui_media_audio_decode)
    set_target_properties(libliui_media_audio_decode PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME media_audio_decode
        OUTPUT_NAME libliui_media_audio_decode
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_media_audio_decode PUBLIC cxx_std_26)
    target_compile_definitions(libliui_media_audio_decode PRIVATE
        LIBLIUI_MEDIA_AUDIO_DECODE_BUILD=1)
    target_include_directories(libliui_media_audio_decode
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_media_audio_decode PRIVATE PkgConfig::SNDFILE)
    target_link_options(libliui_media_audio_decode PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_audio_decode.map")
    set_property(TARGET libliui_media_audio_decode APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/media/libliui_media_audio_decode.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_media_audio_decode_static STATIC
            src/media/audio_decode.cpp)
        add_library(libliui::media_audio_decode_static ALIAS
            libliui_media_audio_decode_static)
        set_target_properties(libliui_media_audio_decode_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME media_audio_decode_static
            OUTPUT_NAME libliui_media_audio_decode
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_media_audio_decode_static PUBLIC
            cxx_std_26)
        target_compile_definitions(libliui_media_audio_decode_static PRIVATE
            LIBLIUI_MEDIA_AUDIO_DECODE_BUILD=1)
        target_include_directories(libliui_media_audio_decode_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_media_audio_decode_static
            PUBLIC PkgConfig::SNDFILE)
    endif()
endif()

if(LIBLIUI_BUILD_UI_CALENDAR)
    add_library(libliui_ui_calendar SHARED src/ui/calendar.cpp)
    add_library(libliui::ui_calendar ALIAS libliui_ui_calendar)
    set_target_properties(libliui_ui_calendar PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME ui_calendar
        OUTPUT_NAME libliui_ui_calendar
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_ui_calendar PUBLIC cxx_std_26)
    target_compile_definitions(libliui_ui_calendar PRIVATE
        LIBLIUI_UI_CALENDAR_BUILD=1)
    target_include_directories(libliui_ui_calendar
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_ui_calendar
        PUBLIC libliui_ui
        PRIVATE tyme::tyme)
    target_link_options(libliui_ui_calendar PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/ui/libliui_ui_calendar.map")
    set_property(TARGET libliui_ui_calendar APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/libliui_ui_calendar.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_ui_calendar_static STATIC src/ui/calendar.cpp)
        add_library(libliui::ui_calendar_static ALIAS
            libliui_ui_calendar_static)
        set_target_properties(libliui_ui_calendar_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME ui_calendar_static
            OUTPUT_NAME libliui_ui_calendar
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_ui_calendar_static PUBLIC cxx_std_26)
        target_compile_definitions(libliui_ui_calendar_static PRIVATE
            LIBLIUI_UI_CALENDAR_BUILD=1)
        target_include_directories(libliui_ui_calendar_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_ui_calendar_static
            PUBLIC libliui_ui_static tyme::tyme)
    endif()
endif()

if(LIBLIUI_BUILD_UI_FILE_PICKER)
    add_library(libliui_ui_file_picker SHARED src/ui/file_picker.cpp)
    add_library(libliui::ui_file_picker ALIAS libliui_ui_file_picker)
    set_target_properties(libliui_ui_file_picker PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        EXPORT_NAME ui_file_picker
        OUTPUT_NAME libliui_ui_file_picker
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_features(libliui_ui_file_picker PUBLIC cxx_std_26)
    target_compile_definitions(libliui_ui_file_picker PRIVATE
        LIBLIUI_UI_FILE_PICKER_BUILD=1)
    target_include_directories(libliui_ui_file_picker
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    target_link_libraries(libliui_ui_file_picker
        PUBLIC libliui_ui
        PRIVATE PkgConfig::XKBCOMMON)
    target_link_options(libliui_ui_file_picker PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/ui/libliui_ui_file_picker.map")
    set_property(TARGET libliui_ui_file_picker APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/libliui_ui_file_picker.map")

    if(LIBLIUI_BUILD_STATIC)
        add_library(libliui_ui_file_picker_static STATIC
            src/ui/file_picker.cpp)
        add_library(libliui::ui_file_picker_static ALIAS
            libliui_ui_file_picker_static)
        set_target_properties(libliui_ui_file_picker_static PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            EXPORT_NAME ui_file_picker_static
            OUTPUT_NAME libliui_ui_file_picker
            POSITION_INDEPENDENT_CODE ON)
        target_compile_features(libliui_ui_file_picker_static PUBLIC
            cxx_std_26)
        target_compile_definitions(libliui_ui_file_picker_static PRIVATE
            LIBLIUI_UI_FILE_PICKER_BUILD=1)
        target_include_directories(libliui_ui_file_picker_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        target_link_libraries(libliui_ui_file_picker_static
            PUBLIC libliui_ui_static
            PRIVATE PkgConfig::XKBCOMMON)
    endif()
endif()

add_executable(libliui_ui_preview_demo examples/ui-preview/main.cpp)
target_link_libraries(libliui_ui_preview_demo PRIVATE
    libliui_ui_internal libliui_agency libliui_agency_host libliui_ui_agency
    libliui_agency_atspi nlohmann_json::nlohmann_json
    PkgConfig::XKBCOMMON Threads::Threads)
target_compile_options(libliui_ui_preview_demo PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)

add_executable(libliui_notepad_demo examples/notepad/main.cpp)
target_link_libraries(libliui_notepad_demo PRIVATE
    libliui_ui_internal libliui_agency libliui_agency_host libliui_ui_agency
    libliui_agency_atspi nlohmann_json::nlohmann_json
    PkgConfig::XKBCOMMON Threads::Threads)
target_compile_options(libliui_notepad_demo PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)

if(TARGET libliui_image)
    foreach(_libliui_png_example IN ITEMS
            libliui_notepad_demo libliui_ui_preview_demo)
        target_link_libraries(${_libliui_png_example} PRIVATE libliui_image)
        target_compile_definitions(${_libliui_png_example}
            PRIVATE LIBLIUI_EXAMPLE_IMAGE_PNG=1)
    endforeach()
endif()

if(TARGET libliui_media_audio_decode AND
   TARGET libliui_media_audio_output AND
   TARGET libliui_media_player)
    add_executable(libliui_media_pipeline_demo
        examples/media-pipeline/main.cpp)
    target_link_libraries(libliui_media_pipeline_demo PRIVATE
        libliui_media_audio_decode libliui_media_audio_output
        libliui_media_player Threads::Threads)
endif()

add_executable(libliui_wayland_text_public_demo examples/wayland-text-public/main.c)
target_link_libraries(libliui_wayland_text_public_demo PRIVATE libliui_core Threads::Threads)

add_executable(libliui_wayland_text_cpp_demo examples/wayland-text-cpp/main.cpp)
target_link_libraries(libliui_wayland_text_cpp_demo PRIVATE libliui_core Threads::Threads)

add_executable(libliui_ui_public_demo examples/ui-public/main.cpp)
target_link_libraries(libliui_ui_public_demo PRIVATE
    libliui_ui libliui_core Threads::Threads)

add_executable(libliui_xun_card_demo examples/xun-card/main.cpp)
target_link_libraries(libliui_xun_card_demo PRIVATE
    libliui_ui libliui_core Threads::Threads)
target_compile_options(libliui_xun_card_demo PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)

add_executable(libliui_ui_gallery examples/ui-gallery/main.cpp)
target_link_libraries(libliui_ui_gallery PRIVATE
    libliui_ui libliui_core Threads::Threads)

add_executable(libliui_ui_interaction_demo examples/ui-interaction/main.cpp)
target_link_libraries(libliui_ui_interaction_demo PRIVATE
    libliui_ui libliui_core Threads::Threads)
target_compile_options(libliui_ui_interaction_demo PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)

add_executable(libliui_llm_recipes_demo examples/llm-recipes/main.cpp)
target_link_libraries(libliui_llm_recipes_demo PRIVATE
    libliui_agency libliui_agency_host libliui_canvas_agency
    libliui_core libliui_ui nlohmann_json::nlohmann_json Threads::Threads)
target_compile_options(libliui_llm_recipes_demo PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)

add_executable(libliui_lap_starter examples/lap-starter/main.cpp)
target_link_libraries(libliui_lap_starter PRIVATE
    libliui_agency libliui_agency_host libliui_canvas_agency
    libliui_core libliui_ui nlohmann_json::nlohmann_json Threads::Threads)
target_compile_options(libliui_lap_starter PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers
    -Wno-keyword-macro)

add_executable(libliui_agent_canvas_acceptance
    examples/canvas-acceptance/main.cpp)
target_link_libraries(libliui_agent_canvas_acceptance PRIVATE
    libliui_agency libliui_agency_host libliui_agency_atspi
    libliui_canvas_agency libliui_core libliui_ui
    nlohmann_json::nlohmann_json Threads::Threads)
target_compile_options(libliui_agent_canvas_acceptance PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers)
add_shaders(libliui_agent_canvas_acceptance
    examples/shaders/acceptance_swap.frag
    examples/shaders/acceptance_material_paint.frag
    examples/shaders/acceptance_material_sample.frag
    examples/shaders/acceptance_material_mirror.vert)
if(TARGET libliui_image)
    target_link_libraries(libliui_agent_canvas_acceptance PRIVATE libliui_image)
    target_compile_definitions(libliui_agent_canvas_acceptance
        PRIVATE LIBLIUI_EXAMPLE_IMAGE_PNG=1)
endif()

add_executable(libliui_agency_window_render_demo
    examples/agency-window-render/main.cpp)
target_link_libraries(libliui_agency_window_render_demo PRIVATE
    libliui_agency libliui_core libliui_ui Threads::Threads)
target_include_directories(libliui_agency_window_render_demo PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
target_include_directories(libliui_agency_window_render_demo PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(libliui_agency_window_render_demo PRIVATE
    -Wno-missing-field-initializers
    -Wno-missing-designated-field-initializers)

if(LIBLIUI_BUILD_UI_CALENDAR)
    add_executable(libliui_ui_calendar_demo examples/ui-calendar/main.cpp)
    target_link_libraries(libliui_ui_calendar_demo PRIVATE
        libliui_ui_calendar Threads::Threads)
endif()

if(LIBLIUI_BUILD_QIMEN_EXAMPLE)
    find_package(qimen CONFIG REQUIRED)
    add_executable(libliui_qimen_native_slice
        examples/qimen/main.cpp
        examples/qimen/storage.cpp)
    target_link_libraries(libliui_qimen_native_slice PRIVATE
        libliui_ui libliui_core libliui_agency libliui_agency_host
        libliui_ui_agency libliui_agency_atspi Qimen::Core
        nlohmann_json::nlohmann_json
        PkgConfig::XKBCOMMON Threads::Threads)
    target_compile_options(libliui_qimen_native_slice PRIVATE
        -Wno-missing-field-initializers
        -Wno-missing-designated-field-initializers
        -Wno-keyword-macro)
    if(TARGET libliui_image)
        target_link_libraries(libliui_qimen_native_slice PRIVATE libliui_image)
        target_compile_definitions(libliui_qimen_native_slice
            PRIVATE LIBLIUI_EXAMPLE_IMAGE_PNG=1)
    endif()
    add_executable(libliui_qimen_storage_test
        examples/qimen/storage_test.cpp
        examples/qimen/storage.cpp)
    target_link_libraries(libliui_qimen_storage_test PRIVATE
        Qimen::Core nlohmann_json::nlohmann_json)
    libliui_add_test(NAME qimen.storage COMMAND libliui_qimen_storage_test)
    set_tests_properties(qimen.storage PROPERTIES TIMEOUT 15)
    libliui_add_test(NAME qimen.agency
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/qimen/test_qimen_agency.py
            $<TARGET_FILE:libliui_qimen_native_slice>)
    set_tests_properties(qimen.agency PROPERTIES TIMEOUT 30)
    libliui_add_test(NAME qimen.atspi
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/qimen/test_qimen_atspi.py
            $<TARGET_FILE:libliui_qimen_native_slice>)
    set_tests_properties(qimen.atspi PROPERTIES TIMEOUT 30)
    if(TARGET libliui_image)
        set_tests_properties(qimen.agency
            PROPERTIES ENVIRONMENT "LIBLIUI_EXPECT_PNG=1")
    endif()
endif()

if(LIBLIUI_BUILD_JING)
    if(NOT LIBLIUI_BUILD_NET OR NOT LIBLIUI_BUILD_UNIX OR
       NOT LIBLIUI_BUILD_DESKTOP OR NOT LIBLIUI_BUILD_TRAY)
        message(FATAL_ERROR
            "LIBLIUI_BUILD_JING requires LIBLIUI_BUILD_NET, LIBLIUI_BUILD_UNIX, LIBLIUI_BUILD_DESKTOP and LIBLIUI_BUILD_TRAY")
    endif()
    find_package(SQLite3 REQUIRED)
    find_package(ZLIB REQUIRED)
    find_package(PNG REQUIRED)
    pkg_check_modules(ZSTD REQUIRED IMPORTED_TARGET libzstd)
    find_library(XXHASH_LIBRARY NAMES xxhash)
    add_executable(libliui_jing_agent_test
        examples/jing/agent_test.cpp
        examples/jing/model_catalog.cpp
        examples/jing/deepseek_files.cpp
        examples/jing/landlock_sandbox.cpp
        examples/jing/model_runner.cpp
        examples/jing/agent.cpp
        examples/jing/session_runtime.cpp
        src/unix/process.cpp
        examples/jing/kimi_batch.cpp
        examples/jing/file_provider.cpp
        examples/jing/journal_query.cpp
        examples/jing/session_recall.cpp
        examples/jing/session_store.cpp
        examples/jing/storage_capabilities.cpp
        examples/jing/tool_store.cpp)
    target_link_libraries(libliui_jing_agent_test PRIVATE
        libliui_unix libliui_net libliui_desktop PNG::PNG
        PkgConfig::DESKTOP_TURBOJPEG
        nlohmann_json::nlohmann_json
        SQLite3::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD
        PkgConfig::SYSTEMD Threads::Threads)
    target_include_directories(libliui_jing_agent_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
    libliui_add_test(NAME jing.agent COMMAND libliui_jing_agent_test)
    set_tests_properties(jing.agent PROPERTIES TIMEOUT 30)

    add_executable(libliui_jing_session_runtime_test
        tests/jing/session_runtime_test.cpp
        examples/jing/model_catalog.cpp
        examples/jing/deepseek_files.cpp
        examples/jing/landlock_sandbox.cpp
        examples/jing/model_runner.cpp
        examples/jing/agent.cpp
        examples/jing/session_runtime.cpp
        src/unix/process.cpp
        examples/jing/kimi_batch.cpp
        examples/jing/file_provider.cpp
        examples/jing/journal_query.cpp
        examples/jing/session_recall.cpp
        examples/jing/session_store.cpp
        examples/jing/storage_capabilities.cpp
        examples/jing/tool_store.cpp)
    target_link_libraries(libliui_jing_session_runtime_test PRIVATE
        libliui_unix libliui_net libliui_desktop PNG::PNG
        PkgConfig::DESKTOP_TURBOJPEG
        nlohmann_json::nlohmann_json
        SQLite3::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD
        PkgConfig::SYSTEMD Threads::Threads libliui_log)
    target_include_directories(libliui_jing_session_runtime_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing
        ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
    libliui_add_test(NAME jing.session_runtime COMMAND libliui_jing_session_runtime_test)
    set_tests_properties(jing.session_runtime PROPERTIES TIMEOUT 60)

    add_executable(libliui_jing_kimi_batch_test
        tests/jing/kimi_batch_test.cpp
        examples/jing/kimi_batch.cpp)
    target_include_directories(libliui_jing_kimi_batch_test PRIVATE
        examples/jing)
    target_link_libraries(libliui_jing_kimi_batch_test PRIVATE
        libliui_net nlohmann_json::nlohmann_json Threads::Threads)
    libliui_add_test(NAME jing.kimi_batch COMMAND libliui_jing_kimi_batch_test)
    set_tests_properties(jing.kimi_batch PROPERTIES TIMEOUT 30)

    add_executable(libliui_jing
        examples/jing/main.cpp
        examples/jing/session_runtime.cpp
        examples/jing/app_ui_common.cpp
        examples/jing/app_world_projection.cpp
        examples/jing/app_panels.cpp
        examples/jing/app_composer.cpp
        examples/jing/app_window_core.cpp
        examples/jing/app_common.cpp
        examples/jing/jing_app_state.cpp
        examples/jing/app_model_bridge.cpp
        examples/jing/app_theme.cpp
        examples/jing/app_remote_client.cpp
        examples/jing/app_rpc_server.cpp
        examples/jing/model_catalog.cpp
        examples/jing/deepseek_files.cpp
        examples/jing/landlock_sandbox.cpp
        examples/jing/model_runner.cpp
        examples/jing/agent.cpp
        src/unix/process.cpp
        examples/jing/kimi_batch.cpp
        examples/jing/backup.cpp
        examples/jing/backup_agent.cpp
        examples/jing/deepseek_account.cpp
        examples/jing/file_provider.cpp
        examples/jing/git_history.cpp
        examples/jing/goal.cpp
        examples/jing/job_service.cpp
        examples/jing/journal_query.cpp
        examples/jing/memory_service.cpp
        examples/jing/recovery.cpp
        examples/jing/retention.cpp
        examples/jing/session_recall.cpp
        examples/jing/session_store.cpp
        examples/jing/state_backup.cpp
        examples/jing/storage_capabilities.cpp
        examples/jing/session_workspace.cpp
        examples/jing/tool_store.cpp)
    target_link_libraries(libliui_jing PRIVATE
        libliui_ui libliui_core libliui_agency libliui_agency_host
        libliui_unix libliui_net libliui_desktop libliui_tray
        nlohmann_json::nlohmann_json SQLite3::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD
        PkgConfig::SYSTEMD PkgConfig::XKBCOMMON Threads::Threads)
    target_link_libraries(libliui_jing PRIVATE PNG::PNG
        PkgConfig::DESKTOP_TURBOJPEG)
    target_include_directories(libliui_jing PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
    target_compile_options(libliui_jing PRIVATE
        -Wno-missing-field-initializers
        -Wno-missing-designated-field-initializers
        -Wno-c23-extensions
        --embed-dir=${CMAKE_CURRENT_SOURCE_DIR}/assets)
    target_compile_definitions(libliui_jing PRIVATE
        JING_BACKUP_HELPER_PATH="${CMAKE_INSTALL_FULL_LIBEXECDIR}/libliui_jing_backup_helper")
    if(XXHASH_LIBRARY)
        target_compile_definitions(libliui_jing PRIVATE
            JING_HAVE_XXHASH=1)
        target_link_libraries(libliui_jing PRIVATE
            ${XXHASH_LIBRARY})
    endif()
    if(TARGET libliui_image)
        target_link_libraries(libliui_jing PRIVATE libliui_image)
        target_compile_definitions(libliui_jing PRIVATE
            LIBLIUI_EXAMPLE_IMAGE_PNG=1)
    endif()

    install(TARGETS libliui_jing RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    set(JING_BIN "${CMAKE_INSTALL_FULL_BINDIR}/libliui_jing")
    configure_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/assets/libliui-jing.desktop.in
        ${CMAKE_CURRENT_BINARY_DIR}/libliui-jing.desktop @ONLY)
    configure_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/assets/libliui-jing-autostart.desktop.in
        ${CMAKE_CURRENT_BINARY_DIR}/libliui-jing-autostart.desktop @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui-jing.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui-jing-autostart.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/libliui/jing)

    add_executable(libliui_jing_icon
        tools/jing-icon/main.cpp)
    target_link_libraries(libliui_jing_icon PRIVATE
        libliui_core libliui_desktop)
    target_compile_options(libliui_jing_icon PRIVATE
        -Wno-missing-field-initializers
        -Wno-missing-designated-field-initializers)
    foreach(jing_icon_size 16 22 24 32 48 64 96 128 256 512)
        install(FILES
            ${CMAKE_CURRENT_SOURCE_DIR}/assets/jing-icon/libliui-jing-${jing_icon_size}.png
            DESTINATION
                ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${jing_icon_size}x${jing_icon_size}/apps
            RENAME libliui-jing.png)
    endforeach()

    add_executable(libliui_jing_backup_helper
        examples/jing/backup_helper.cpp
        examples/jing/backup.cpp
        examples/jing/storage_capabilities.cpp)
    target_include_directories(libliui_jing_backup_helper PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing)
    target_link_libraries(libliui_jing_backup_helper PRIVATE
        nlohmann_json::nlohmann_json)
    install(TARGETS libliui_jing_backup_helper
        RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR})

    add_executable(libliui_jing_session_inbox_test
        tests/jing/session_inbox_test.cpp)
    target_include_directories(libliui_jing_session_inbox_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing)
    target_link_libraries(libliui_jing_session_inbox_test PRIVATE
        nlohmann_json::nlohmann_json Threads::Threads)
    libliui_add_test(NAME jing.session_inbox COMMAND libliui_jing_session_inbox_test)
    set_tests_properties(jing.session_inbox PROPERTIES TIMEOUT 30)

    add_executable(libliui_jing_modal_registry_test
        tests/jing/rpc_modal_registry_test.cpp)
    target_include_directories(libliui_jing_modal_registry_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing)
    target_link_libraries(libliui_jing_modal_registry_test PRIVATE
        nlohmann_json::nlohmann_json Threads::Threads)
    libliui_add_test(NAME jing.modal_registry COMMAND libliui_jing_modal_registry_test)
    set_tests_properties(jing.modal_registry PROPERTIES TIMEOUT 30)

    add_executable(libliui_jing_execution_facade_test
        tests/jing/session_execution_facade_test.cpp
        examples/jing/session_recall.cpp
        examples/jing/session_store.cpp
        examples/jing/storage_capabilities.cpp)
    target_include_directories(libliui_jing_execution_facade_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing
        ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
    target_link_libraries(libliui_jing_execution_facade_test PRIVATE
        nlohmann_json::nlohmann_json SQLite3::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD
        Threads::Threads libliui_log)
    libliui_add_test(NAME jing.execution_store_facade COMMAND libliui_jing_execution_facade_test)
    set_tests_properties(jing.execution_store_facade PROPERTIES TIMEOUT 30 WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

    add_executable(libliui_jing_session_test
        tests/jing/session_store_test.cpp
        examples/jing/session_recall.cpp
        examples/jing/session_store.cpp
        examples/jing/storage_capabilities.cpp)
    target_include_directories(libliui_jing_session_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing
        ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
    target_link_libraries(libliui_jing_session_test PRIVATE
        nlohmann_json::nlohmann_json SQLite3::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD
        Threads::Threads)
    libliui_add_test(NAME jing.sessions COMMAND libliui_jing_session_test)
    set_tests_properties(jing.sessions PROPERTIES TIMEOUT 20)

    add_executable(libliui_jing_storage_r9_test
        tests/jing/storage_r9_test.cpp
        examples/jing/session_recall.cpp
        examples/jing/session_store.cpp
        examples/jing/storage_capabilities.cpp)
    target_include_directories(libliui_jing_storage_r9_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing
        ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
    target_link_libraries(libliui_jing_storage_r9_test PRIVATE
        nlohmann_json::nlohmann_json SQLite3::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD
        Threads::Threads)
    libliui_add_test(NAME jing.storage_r9 COMMAND libliui_jing_storage_r9_test)
    set_tests_properties(jing.storage_r9 PROPERTIES TIMEOUT 30)

    add_executable(libliui_jing_backup_test
        tests/jing/backup_test.cpp
        examples/jing/backup.cpp)
    target_include_directories(libliui_jing_backup_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing)
    libliui_add_test(NAME jing.backup COMMAND libliui_jing_backup_test)
    set_tests_properties(jing.backup PROPERTIES TIMEOUT 20)

    add_executable(libliui_jing_recovery_test
        tests/jing/recovery_test.cpp
        examples/jing/backup.cpp
        examples/jing/recovery.cpp)
    target_include_directories(libliui_jing_recovery_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing)
    libliui_add_test(NAME jing.recovery COMMAND libliui_jing_recovery_test)
    set_tests_properties(jing.recovery PROPERTIES TIMEOUT 30)

    add_executable(libliui_jing_journal_test
        tests/jing/journal_query_test.cpp
        examples/jing/journal_query.cpp
        examples/jing/backup.cpp)
    target_include_directories(libliui_jing_journal_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing)
    target_link_libraries(libliui_jing_journal_test PRIVATE
        PkgConfig::SYSTEMD)
    libliui_add_test(NAME jing.journal COMMAND libliui_jing_journal_test)
    set_tests_properties(jing.journal PROPERTIES TIMEOUT 30)

    add_executable(libliui_jing_state_backup_test
        tests/jing/state_backup_test.cpp
        examples/jing/backup.cpp
        examples/jing/session_store.cpp
        examples/jing/state_backup.cpp
        examples/jing/storage_capabilities.cpp)
    target_include_directories(libliui_jing_state_backup_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing)
    target_link_libraries(libliui_jing_state_backup_test PRIVATE
        nlohmann_json::nlohmann_json SQLite3::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD
        Threads::Threads)
    libliui_add_test(NAME jing.state_backup COMMAND libliui_jing_state_backup_test)
    set_tests_properties(jing.state_backup PROPERTIES TIMEOUT 32)

    add_executable(libliui_jing_backup_agent_test
        tests/jing/backup_agent_test.cpp
        examples/jing/backup.cpp
        examples/jing/backup_agent.cpp
        examples/jing/git_history.cpp
        examples/jing/recovery.cpp
        examples/jing/retention.cpp
        examples/jing/session_store.cpp
        examples/jing/state_backup.cpp
        examples/jing/storage_capabilities.cpp)
    target_include_directories(libliui_jing_backup_agent_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing
        ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
    target_link_libraries(libliui_jing_backup_agent_test PRIVATE
        nlohmann_json::nlohmann_json SQLite3::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD
        Threads::Threads)
    libliui_add_test(NAME jing.backup_agent
        COMMAND libliui_jing_backup_agent_test)
    set_tests_properties(jing.backup_agent PROPERTIES TIMEOUT 30)

    add_executable(libliui_jing_memory_test
        tests/jing/memory_service_test.cpp
        examples/jing/backup.cpp
        examples/jing/journal_query.cpp
        examples/jing/memory_service.cpp
        examples/jing/session_store.cpp
        examples/jing/storage_capabilities.cpp)
    target_include_directories(libliui_jing_memory_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing
        ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(libliui_jing_memory_test PRIVATE
        nlohmann_json::nlohmann_json SQLite3::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD
        PkgConfig::SYSTEMD Threads::Threads)
    libliui_add_test(NAME jing.memory COMMAND libliui_jing_memory_test)
    set_tests_properties(jing.memory PROPERTIES TIMEOUT 30)

    add_executable(libliui_jing_retention_test
        tests/jing/retention_test.cpp
        examples/jing/retention.cpp)
    target_include_directories(libliui_jing_retention_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing)
    libliui_add_test(NAME jing.retention COMMAND libliui_jing_retention_test)
    set_tests_properties(jing.retention PROPERTIES TIMEOUT 20)

    add_executable(libliui_jing_markdown_test
        tests/jing/markdown_test.cpp)
    target_link_libraries(libliui_jing_markdown_test PRIVATE libliui_ui libliui_core)
    libliui_add_test(NAME jing.markdown COMMAND libliui_jing_markdown_test)
    set_tests_properties(jing.markdown PROPERTIES TIMEOUT 20)

    add_executable(libliui_jing_job_test
        tests/jing/job_service_test.cpp
        examples/jing/backup.cpp
        examples/jing/backup_agent.cpp
        examples/jing/git_history.cpp
        examples/jing/job_service.cpp
        examples/jing/recovery.cpp
        examples/jing/retention.cpp
        examples/jing/session_store.cpp
        examples/jing/state_backup.cpp
        examples/jing/storage_capabilities.cpp)
    target_include_directories(libliui_jing_job_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing
        ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail)
    target_link_libraries(libliui_jing_job_test PRIVATE
        nlohmann_json::nlohmann_json SQLite3::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD
        Threads::Threads)
    libliui_add_test(NAME jing.jobs COMMAND libliui_jing_job_test)
    set_tests_properties(jing.jobs PROPERTIES TIMEOUT 30)

    add_executable(libliui_jing_storage_test
        tests/jing/storage_capabilities_test.cpp
        examples/jing/storage_capabilities.cpp)
    target_include_directories(libliui_jing_storage_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing)
    libliui_add_test(NAME jing.storage COMMAND libliui_jing_storage_test)
    set_tests_properties(jing.storage PROPERTIES TIMEOUT 20)

    add_executable(libliui_jing_snapshot_test
        tests/jing/snapshot_auto_test.cpp
        examples/jing/session_store.cpp
        examples/jing/storage_capabilities.cpp)
    target_include_directories(libliui_jing_snapshot_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing)
    target_link_libraries(libliui_jing_snapshot_test PRIVATE
        nlohmann_json::nlohmann_json SQLite3::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD
        Threads::Threads)
    libliui_add_test(NAME jing.storage_snapshot COMMAND libliui_jing_snapshot_test)
    set_tests_properties(jing.storage_snapshot PROPERTIES TIMEOUT 20)


    add_executable(libliui_stress_r12
        tests/jing/stress_store_r12.cpp
        examples/jing/model_catalog.cpp
        examples/jing/deepseek_files.cpp
        examples/jing/landlock_sandbox.cpp
        examples/jing/model_runner.cpp
        examples/jing/agent.cpp
        src/unix/process.cpp
        examples/jing/kimi_batch.cpp
        examples/jing/file_provider.cpp
        examples/jing/journal_query.cpp
        examples/jing/session_recall.cpp
        examples/jing/session_store.cpp
        examples/jing/storage_capabilities.cpp
        examples/jing/tool_store.cpp)
    target_link_libraries(libliui_stress_r12 PRIVATE
        libliui_log
        libliui_unix libliui_net libliui_desktop PNG::PNG
        PkgConfig::DESKTOP_TURBOJPEG
        nlohmann_json::nlohmann_json
        SQLite3::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD
        PkgConfig::SYSTEMD Threads::Threads)
    target_include_directories(libliui_stress_r12 PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing)
    target_compile_options(libliui_stress_r12 PRIVATE
        -Wno-missing-field-initializers
        -Wno-missing-designated-field-initializers
        -Wno-c23-extensions)
    add_library(libjing_enospc_shim SHARED tests/jing/enospc_shim.c)
    libliui_add_test(NAME jing.stress_r12
        COMMAND python3
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/jing/stress_backend_r12.py
            --binary $<TARGET_FILE:libliui_jing>
            --stress-bin $<TARGET_FILE:libliui_stress_r12>
            --shim $<TARGET_FILE:libjing_enospc_shim>
            --duration 28 --mode quick)
    set_tests_properties(jing.stress_r12 PROPERTIES TIMEOUT 360 RUN_SERIAL TRUE)

    add_executable(libliui_jing_reconcile_r12_test
        tests/jing/usage_reconcile_r12_test.cpp
        examples/jing/backup.cpp
        examples/jing/session_store.cpp
        examples/jing/state_backup.cpp
        examples/jing/storage_capabilities.cpp)
    target_include_directories(libliui_jing_reconcile_r12_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/jing)
    target_link_libraries(libliui_jing_reconcile_r12_test PRIVATE
        libliui_log
        nlohmann_json::nlohmann_json SQLite3::SQLite3 ZLIB::ZLIB PkgConfig::ZSTD
        Threads::Threads)
    libliui_add_test(NAME jing.usage_backup_r12 COMMAND libliui_jing_reconcile_r12_test)
    set_tests_properties(jing.usage_backup_r12 PROPERTIES TIMEOUT 30)
    # R12：为编译 session_store/model_runner 的目标注入自包含异步日志 log.cpp
    target_link_libraries(libliui_jing_agent_test PRIVATE libliui_log)
    target_link_libraries(libliui_jing PRIVATE libliui_log)
    target_link_libraries(libliui_jing_session_test PRIVATE libliui_log)
    target_link_libraries(libliui_jing_storage_r9_test PRIVATE libliui_log)
    target_link_libraries(libliui_jing_state_backup_test PRIVATE libliui_log)
    target_link_libraries(libliui_jing_backup_agent_test PRIVATE libliui_log)
    target_link_libraries(libliui_jing_memory_test PRIVATE libliui_log)
    target_link_libraries(libliui_jing_job_test PRIVATE libliui_log)
    target_link_libraries(libliui_jing_snapshot_test PRIVATE libliui_log)
endif()

if(LIBLIUI_BUILD_UNIXD)
    if(NOT LIBLIUI_BUILD_UNIX)
        message(FATAL_ERROR "LIBLIUI_BUILD_UNIXD requires LIBLIUI_BUILD_UNIX")
    endif()
    add_executable(libliui_unixd
        src/unixd/main.cpp)
    target_include_directories(libliui_unixd PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/core/detail
        ${CMAKE_CURRENT_SOURCE_DIR}/src/unix)
target_include_directories(libliui_unixd PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(libliui_unixd PRIVATE
        libliui_unix nlohmann_json::nlohmann_json Threads::Threads
        PkgConfig::SYSTEMD)
    target_compile_options(libliui_unixd PRIVATE
        -Wno-missing-field-initializers
        -Wno-missing-designated-field-initializers)
endif()

set(LIBLIUI_INSTALL_TARGETS libliui_log libliui_core libliui_ui libliui_agency libliui_agency_atspi libliui_agency_host libliui_ui_agency libliui_canvas_agency)
if(LIBLIUI_BUILD_STATIC)
    list(APPEND LIBLIUI_INSTALL_TARGETS
        libliui_agency_static libliui_agency_atspi_static
        libliui_agency_host_static libliui_ui_agency_static
        libliui_canvas_agency_static)
endif()
if(LIBLIUI_BUILD_IMAGE)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_image)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_image_static)
    endif()
endif()
if(LIBLIUI_BUILD_CLIPBOARD)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_clipboard)
endif()
if(LIBLIUI_BUILD_NET)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_net)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_net_static)
    endif()
endif()
if(LIBLIUI_BUILD_UNIX)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_unix)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_unix_static)
    endif()
endif()
if(LIBLIUI_BUILD_DESKTOP)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_desktop)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_desktop_static)
    endif()
endif()
if(LIBLIUI_BUILD_TRAY)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_tray)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_tray_static)
    endif()
endif()
if(LIBLIUI_BUILD_UNIXD)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_unixd)
endif()
if(LIBLIUI_BUILD_UNIX)
    install(DIRECTORY capabilities/unix/
        DESTINATION ${CMAKE_INSTALL_DATADIR}/libliui/unix/capabilities)
endif()
if(LIBLIUI_BUILD_ICONS)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_icons)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_icons_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_core)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_core_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_AUDIO_DECODE)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_audio_decode)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_audio_decode_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_PLAYER)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_player)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_player_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_LOCAL)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_local)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_local_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_AUDIO_OUTPUT)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_audio_output)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_audio_output_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_UI)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_ui)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_ui_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_PROVIDERS)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_providers)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_providers_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_NET)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_net)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_net_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_ACCOUNTS)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_accounts)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_accounts_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_ACCOUNTS_KEYRING)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_accounts_keyring)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS
            libliui_media_accounts_keyring_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_OAUTH)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_oauth)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_oauth_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_OAUTH_ACCOUNTS)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_oauth_accounts)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS
            libliui_media_oauth_accounts_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_LYRICS)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_lyrics)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_lyrics_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_PLAYLIST)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_playlist)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS
            libliui_media_playlist_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_COVER)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_cover)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_cover_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_LIBRARY)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_library)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_library_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_METADATA)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_metadata)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_media_metadata_static)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_LIBRARY)
    configure_file(cmake/libliui_media_library.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_library.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_library.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_library_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_library_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_library_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_METADATA)
    configure_file(cmake/libliui_media_metadata.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_metadata.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_metadata.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_metadata_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_metadata_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_metadata_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_UI_CALENDAR)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_ui_calendar)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS libliui_ui_calendar_static)
    endif()
endif()
if(LIBLIUI_BUILD_UI_FILE_PICKER)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_ui_file_picker)
    if(LIBLIUI_BUILD_STATIC)
        list(APPEND LIBLIUI_INSTALL_TARGETS
            libliui_ui_file_picker_static)
    endif()
endif()
if(LIBLIUI_BUILD_STATIC)
    list(APPEND LIBLIUI_INSTALL_TARGETS libliui_log_static libliui_core_static libliui_ui_static)
endif()
install(TARGETS ${LIBLIUI_INSTALL_TARGETS}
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

if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
    set(LIBLIUI_PC_PREFIX "${CMAKE_INSTALL_PREFIX}")
    set(LIBLIUI_PC_LIBDIR "${CMAKE_INSTALL_LIBDIR}")
else()
    file(RELATIVE_PATH LIBLIUI_PC_PREFIX_FROM_PCDIR
        "/libliui-prefix/${CMAKE_INSTALL_LIBDIR}/pkgconfig"
        "/libliui-prefix")
    string(REGEX REPLACE "/+$" "" LIBLIUI_PC_PREFIX_FROM_PCDIR "${LIBLIUI_PC_PREFIX_FROM_PCDIR}")
    set(LIBLIUI_PC_PREFIX "\${pcfiledir}/${LIBLIUI_PC_PREFIX_FROM_PCDIR}")
    set(LIBLIUI_PC_LIBDIR "\${prefix}/${CMAKE_INSTALL_LIBDIR}")
endif()
if(IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}")
    set(LIBLIUI_PC_INCLUDEDIR "${CMAKE_INSTALL_INCLUDEDIR}")
else()
    set(LIBLIUI_PC_INCLUDEDIR "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")
endif()
configure_file(cmake/libliui_core.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_core.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_core.pc
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
configure_file(cmake/libliui_ui.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui.pc
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
configure_file(cmake/libliui_agency.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_agency.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_agency.pc
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
configure_file(cmake/libliui_agency_atspi.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_agency_atspi.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_agency_atspi.pc
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
configure_file(cmake/libliui_ui_agency.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui_agency.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui_agency.pc
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
configure_file(cmake/libliui_canvas_agency.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_canvas_agency.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_canvas_agency.pc
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
configure_file(cmake/libliui_agency_host.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_agency_host.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_agency_host.pc
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
if(LIBLIUI_BUILD_STATIC)
    foreach(_libliui_static_pc IN ITEMS
            libliui_agency_static
            libliui_agency_atspi_static
            libliui_agency_host_static
            libliui_ui_agency_static
            libliui_canvas_agency_static)
        configure_file(cmake/${_libliui_static_pc}.pc.in
            ${CMAKE_CURRENT_BINARY_DIR}/${_libliui_static_pc}.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${_libliui_static_pc}.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endforeach()
endif()
if(LIBLIUI_BUILD_STATIC)
    configure_file(cmake/libliui_core_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_core_static.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_core_static.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    configure_file(cmake/libliui_ui_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui_static.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui_static.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()
if(LIBLIUI_BUILD_IMAGE)
    configure_file(cmake/libliui_image.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_image.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_image.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_image_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_image_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_image_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_CLIPBOARD)
    configure_file(cmake/libliui_clipboard.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_clipboard.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_clipboard.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()
if(LIBLIUI_BUILD_NET)
    configure_file(cmake/libliui_net.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_net.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_net.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_net_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_net_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_net_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_UNIX)
    configure_file(cmake/libliui_unix.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_unix.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_unix.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_unix_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_unix_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_unix_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_DESKTOP)
    configure_file(cmake/libliui_desktop.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_desktop.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_desktop.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_desktop_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_desktop_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_desktop_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_TRAY)
    configure_file(cmake/libliui_tray.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_tray.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_tray.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_tray_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_tray_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_tray_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_ICONS)
    configure_file(cmake/libliui_icons.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_icons.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_icons.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_icons_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_icons_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_icons_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA)
    configure_file(cmake/libliui_media_core.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_core.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_core.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_core_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_core_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_core_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_AUDIO_DECODE)
    configure_file(cmake/libliui_media_audio_decode.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_audio_decode.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_audio_decode.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_audio_decode_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_audio_decode_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_audio_decode_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_PLAYER)
    configure_file(cmake/libliui_media_player.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_player.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_player.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_player_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_player_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_player_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_LOCAL)
    configure_file(cmake/libliui_media_local.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_local.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_local.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_local_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_local_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_local_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_AUDIO_OUTPUT)
    configure_file(cmake/libliui_media_audio_output.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_audio_output.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_audio_output.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_audio_output_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_audio_output_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_audio_output_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_UI)
    configure_file(cmake/libliui_media_ui.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_ui.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_ui.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_ui_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_ui_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_ui_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_PROVIDERS)
    configure_file(cmake/libliui_media_providers.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_providers.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_providers.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_providers_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_providers_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_providers_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_NET)
    configure_file(cmake/libliui_media_net.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_net.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_net.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_net_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_net_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_net_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_ACCOUNTS)
    configure_file(cmake/libliui_media_accounts.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_accounts.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_accounts.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_accounts_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_accounts_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_accounts_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_ACCOUNTS_KEYRING)
    configure_file(cmake/libliui_media_accounts_keyring.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_accounts_keyring.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_accounts_keyring.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_accounts_keyring_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_accounts_keyring_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_accounts_keyring_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_OAUTH)
    configure_file(cmake/libliui_media_oauth.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_oauth.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_oauth.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_oauth_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_oauth_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_oauth_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_OAUTH_ACCOUNTS)
    configure_file(cmake/libliui_media_oauth_accounts.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_oauth_accounts.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_oauth_accounts.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_oauth_accounts_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_oauth_accounts_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_oauth_accounts_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_LYRICS)
    configure_file(cmake/libliui_media_lyrics.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_lyrics.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_lyrics.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_lyrics_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_lyrics_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_lyrics_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_PLAYLIST)
    configure_file(cmake/libliui_media_playlist.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_playlist.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_playlist.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_playlist_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_playlist_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_playlist_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_MEDIA_COVER)
    configure_file(cmake/libliui_media_cover.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_cover.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_cover.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_media_cover_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_cover_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_media_cover_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_UI_CALENDAR)
    configure_file(cmake/libliui_ui_calendar.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui_calendar.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui_calendar.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_ui_calendar_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui_calendar_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui_calendar_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()
if(LIBLIUI_BUILD_UI_FILE_PICKER)
    configure_file(cmake/libliui_ui_file_picker.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui_file_picker.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui_file_picker.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    if(LIBLIUI_BUILD_STATIC)
        configure_file(cmake/libliui_ui_file_picker_static.pc.in ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui_file_picker_static.pc @ONLY)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libliui_ui_file_picker_static.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    endif()
endif()


include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
