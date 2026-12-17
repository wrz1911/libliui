#include <cstdio>

#include "libliui/agency/agency.h"

int main(int argc, char **argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s SOCKET_PATH\n", argv[0]);
        return 2;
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

    libliui_agency_session *session = nullptr;
    if (libliui_agency_session_create(world, "unix-fixture", &session) !=
        LIBLIUI_RESULT_OK) {
        libliui_agency_world_destroy(world);
        return 1;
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
