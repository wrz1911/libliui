#include <cstdio>

#include "libliui/agency/agency.h"

int main() {
    libliui_agency_world_desc world_desc = {};
    world_desc.struct_size = sizeof(world_desc);
    world_desc.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
    world_desc.app_name = "agency-stdio-fixture";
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
    root.name = "Agency Stdio Fixture";
    if (libliui_agency_world_set_node(world, &root) != LIBLIUI_RESULT_OK) {
        libliui_agency_world_destroy(world);
        return 1;
    }

    const char *actions[] = {"focus"};
    libliui_agency_node_desc editor = {};
    editor.struct_size = sizeof(editor);
    editor.id = "editor";
    editor.parent = "root";
    editor.role = "text_area";
    editor.name = "Editor";
    editor.value = "hello";
    editor.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT |
                   LIBLIUI_AGENCY_NODE_EDITABLE |
                   LIBLIUI_AGENCY_NODE_FOCUSABLE;
    editor.actions = actions;
    editor.action_count = 1;
    editor.caret = 5;
    editor.anchor = 5;
    if (libliui_agency_world_set_node(world, &editor) != LIBLIUI_RESULT_OK) {
        libliui_agency_world_destroy(world);
        return 1;
    }

    libliui_agency_session *session = nullptr;
    if (libliui_agency_session_create(world, "stdio-fixture", &session) !=
        LIBLIUI_RESULT_OK) {
        libliui_agency_world_destroy(world);
        return 1;
    }

    const libliui_result served =
        libliui_agency_session_serve_stdio(session);
    libliui_agency_session_destroy(session);
    libliui_agency_world_destroy(world);
    if (served != LIBLIUI_RESULT_OK) {
        std::fprintf(stderr, "serve_stdio failed: %d\n", (int)served);
        return 1;
    }
    return 0;
}
