#include <cstdio>
#include <cstdlib>
#include <signal.h>
#include <string>
#include <string_view>
#include <unistd.h>

#include "libliui/agency/agency.h"

namespace {
    void ignore_accept_signal(int) {}
} // namespace

int main(int argc, char **argv) {
    const bool large_output =
        argc == 3 && std::string_view(argv[2]) == "--large-output";
    if (argc != 2 && !large_output) {
        std::fprintf(stderr, "usage: %s SOCKET_PATH [--large-output]\n",
                     argv[0]);
        return 2;
    }
    std::string large_value;
    if (large_output) {
        large_value.assign(4u * 1024u * 1024u + 1024u, 'x');
    }
    libliui_agency_world_desc world_desc = {};
    world_desc.struct_size = sizeof(world_desc);
    world_desc.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
    world_desc.app_name = "agency-unix-fixture";
    world_desc.app_version = "0.1";
    libliui_agency_world *world = nullptr;
    if (libliui_agency_world_create(&world_desc, &world) !=
        LIBLIUI_RESULT_OK) {
        return 1;
    }

    libliui_agency_node_desc root = {};
    root.struct_size = sizeof(root);
    root.id = "root";
    root.role = "window";
    root.name = "Agency Unix Fixture";
    if (libliui_agency_world_set_node(world, &root) != LIBLIUI_RESULT_OK) {
        libliui_agency_world_destroy(world);
        return 1;
    }

    libliui_agency_node_desc text = {};
    text.struct_size = sizeof(text);
    text.id = "text";
    text.parent = "root";
    text.role = "text_area";
    text.name = "Text";
    text.value = "unix socket world";
    text.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT |
                 LIBLIUI_AGENCY_NODE_EDITABLE;
    text.caret = 4;
    text.anchor = 4;
    if (libliui_agency_world_set_node(world, &text) != LIBLIUI_RESULT_OK) {
        libliui_agency_world_destroy(world);
        return 1;
    }
    if (large_output) {
        libliui_agency_node_desc large = {};
        large.struct_size = sizeof(large);
        large.id = "large";
        large.parent = "root";
        large.role = "text_area";
        large.name = "Large";
        large.value = large_value.c_str();
        large.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
        if (libliui_agency_world_set_node(world, &large) !=
            LIBLIUI_RESULT_OK) {
            libliui_agency_world_destroy(world);
            return 1;
        }
    }

    libliui_agency_session *session = nullptr;
    if (libliui_agency_session_create(world, "unix-fixture", &session) !=
        LIBLIUI_RESULT_OK) {
        libliui_agency_world_destroy(world);
        return 1;
    }
    if (const char *value =
            std::getenv("LIBLIUI_AGENCY_UNIX_ACCEPT_SIGNAL_MS")) {
        char *end = nullptr;
        const long milliseconds = std::strtol(value, &end, 10);
        if (end != value && *end == '\0' && milliseconds > 0) {
            struct sigaction action {};
            action.sa_handler = &ignore_accept_signal;
            sigemptyset(&action.sa_mask);
            (void)::sigaction(SIGALRM, &action, nullptr);
            (void)::ualarm(
                static_cast<useconds_t>(milliseconds) * 1000u, 0);
        }
    }
    const libliui_result served =
        libliui_agency_session_serve_unix(session, argv[1]);
    libliui_agency_session_destroy(session);
    libliui_agency_world_destroy(world);
    if (served != LIBLIUI_RESULT_OK) {
        std::fprintf(stderr, "serve_unix failed: %d\n", (int)served);
        return 1;
    }
    return 0;
}
