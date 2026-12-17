#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "libliui/agency/agency.h"
#include "libliui/ui/accessibility.h"
#include "libliui/ui_agency/bridge.h"

static int failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                   \
            failures += 1;                                                                         \
        }                                                                                          \
    } while (0)

static libliui_ui_a11y_node make_node(uint64_t id, uint64_t parent,
                                       uint32_t role, const char *name) {
    libliui_ui_a11y_node node = {0};
    node.struct_size = (uint32_t)sizeof(node);
    node.id = id;
    node.parent = parent;
    node.role = role;
    node.name = name;
    node.name_length = (uint32_t)strlen(name);
    node.rect.width = 100.0f;
    node.rect.height = 24.0f;
    return node;
}

static int count_occurrences(const char *text, const char *needle) {
    int count = 0;
    const char *cursor = text;
    while (cursor != NULL && (cursor = strstr(cursor, needle)) != NULL) {
        ++count;
        cursor += strlen(needle);
    }
    return count;
}

static char *world_snapshot(libliui_agency_world *world) {
    char *snapshot = NULL;
    CHECK(world != NULL &&
          libliui_agency_world_snapshot_json(world, &snapshot) ==
              LIBLIUI_RESULT_OK);
    return snapshot;
}

int main(void) {
    libliui_agency_world_desc world_desc = {0};
    world_desc.struct_size = (uint32_t)sizeof(world_desc);
    world_desc.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
    world_desc.app_name = "ui-agency-test";
    world_desc.app_version = "0.1";
    libliui_agency_world *world = NULL;
    CHECK(libliui_agency_world_create(&world_desc, &world) ==
              LIBLIUI_RESULT_OK &&
          world != NULL);
    if (world == NULL) {
        return 1;
    }

    libliui_ui_agency_desc bridge_desc = {0};
    bridge_desc.struct_size = (uint32_t)sizeof(bridge_desc);
    bridge_desc.id_prefix = "testui";
    libliui_ui_agency *bridge = NULL;
    CHECK(libliui_ui_agency_create(world, &bridge_desc, &bridge) ==
              LIBLIUI_RESULT_OK &&
          bridge != NULL);
    if (bridge == NULL) {
        libliui_agency_world_destroy(world);
        return 1;
    }

    libliui_ui_a11y_node nodes[5] = {0};
    nodes[0] = make_node(1, 0, LIBLIUI_UI_A11Y_ROLE_WINDOW, "Demo Window");
    nodes[0].flags = LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                     LIBLIUI_UI_A11Y_FLAG_ACTIVE;
    nodes[1] = make_node(2, 1, LIBLIUI_UI_A11Y_ROLE_BUTTON, "Save");
    nodes[1].description = "Save document";
    nodes[1].description_length = (uint32_t)strlen(nodes[1].description);
    nodes[1].help_text = "Ctrl S";
    nodes[1].help_text_length = (uint32_t)strlen(nodes[1].help_text);
    nodes[1].flags = LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                     LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE |
                     LIBLIUI_UI_A11Y_FLAG_FOCUSED;
    nodes[2] = make_node(0, 1, LIBLIUI_UI_A11Y_ROLE_LABEL, "Static label");
    nodes[2].flags = LIBLIUI_UI_A11Y_FLAG_HAS_TEXT;
    nodes[3] = make_node(0, 1, LIBLIUI_UI_A11Y_ROLE_LABEL, "Static label");
    nodes[3].flags = LIBLIUI_UI_A11Y_FLAG_HAS_TEXT;
    nodes[4] = make_node(3, 1, LIBLIUI_UI_A11Y_ROLE_SLIDER, "Amount");
    nodes[4].flags = LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                     LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC;
    nodes[4].numeric_value = 25.0;
    nodes[4].numeric_min = 0.0;
    nodes[4].numeric_max = 100.0;
    nodes[4].numeric_increment = 5.0;
    nodes[4].help_text = "Use arrow keys";
    nodes[4].help_text_length = (uint32_t)strlen(nodes[4].help_text);

    CHECK(libliui_ui_agency_sync(bridge, nodes, 5) == LIBLIUI_RESULT_OK);
    char *snapshot = world_snapshot(world);
    CHECK(snapshot != NULL);
    if (snapshot != NULL) {
        CHECK(strstr(snapshot, "\"id\":\"testui:p:1\"") != NULL);
        CHECK(strstr(snapshot, "\"id\":\"testui:p:2\"") != NULL);
        CHECK(strstr(snapshot, "\"parent\":\"testui:p:1\"") != NULL);
        CHECK(strstr(snapshot, "\"role\":\"button\"") != NULL);
        CHECK(strstr(snapshot, "\"name\":\"Save\"") != NULL);
        CHECK(strstr(snapshot, "\"description\":\"Save document\"") != NULL);
        CHECK(strstr(snapshot, "\"help_text\":\"Ctrl S\"") != NULL);
        CHECK(strstr(snapshot, "\"focus_visible\":true") != NULL);
        CHECK(strstr(snapshot, "\"active\":true") != NULL);
        CHECK(strstr(snapshot, "\"numeric\":{\"value\":25.0") != NULL);
        CHECK(strstr(snapshot, "\"id\":\"testui:p:3\"") != NULL);
        CHECK(count_occurrences(snapshot, "\"id\":\"testui:a:") == 2);
        libliui_agency_string_free(snapshot);
        snapshot = NULL;
    }

    const uint64_t stable_seq = libliui_agency_world_seq(world);
    CHECK(libliui_ui_agency_sync(bridge, nodes, 5) == LIBLIUI_RESULT_OK);
    CHECK(libliui_agency_world_seq(world) == stable_seq);

    CHECK(libliui_ui_agency_sync(bridge, nodes, 0) == LIBLIUI_RESULT_OK);
    snapshot = world_snapshot(world);
    CHECK(snapshot != NULL && strstr(snapshot, "testui:") == NULL);
    if (snapshot != NULL) {
        libliui_agency_string_free(snapshot);
    }

    CHECK(libliui_ui_agency_sync(bridge, NULL, 1) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(libliui_ui_agency_sync(NULL, nodes, 0) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);

    libliui_ui_a11y_node invalid = nodes[4];
    invalid.numeric_min = 20.0;
    invalid.numeric_max = 10.0;
    CHECK(libliui_ui_agency_sync(bridge, &invalid, 1) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);

    libliui_ui_agency *missing = NULL;
    CHECK(libliui_ui_agency_create(NULL, NULL, &missing) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(libliui_ui_agency_create(world, NULL, &missing) ==
          LIBLIUI_RESULT_OK);
    libliui_ui_agency_destroy(missing);
    CHECK(libliui_ui_agency_create(world, NULL, NULL) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);

    libliui_ui_agency_destroy(bridge);
    libliui_agency_world_destroy(world);
    if (failures != 0) {
        return 1;
    }
    printf("UI accessibility -> Agency World bridge C ABI test passed\n");
    return 0;
}
