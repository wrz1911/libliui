# Derived from Lyren (https://github.com/huxint/lyren, reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6);
# MIT License, Copyright (c) 2026 huxint. See NOTICE.md and licenses/lyren-MIT.txt.

find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND_PROTOCOLS REQUIRED wayland-protocols)
pkg_get_variable(WP_DIR wayland-protocols pkgdatadir)
set(PROTOCOL_OUT ${CMAKE_BINARY_DIR}/protocols)
file(MAKE_DIRECTORY ${PROTOCOL_OUT})

# Generates client header + glue code for each XML and adds them to <target>.
function(add_wayland_protocols target)
  foreach(xml ${ARGN})
    get_filename_component(name ${xml} NAME_WE)
    set(header ${PROTOCOL_OUT}/${name}-client.h)
    set(code ${PROTOCOL_OUT}/${name}.c)
    add_custom_command(
      OUTPUT ${header} ${code}
      COMMAND ${WAYLAND_SCANNER} client-header ${xml} ${header}
      COMMAND ${WAYLAND_SCANNER} private-code ${xml} ${code}
      DEPENDS ${xml}
      VERBATIM)
    target_sources(${target} PRIVATE ${header} ${code})
  endforeach()
  target_include_directories(${target} PUBLIC ${PROTOCOL_OUT})
endfunction()
