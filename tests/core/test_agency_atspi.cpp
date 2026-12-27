#include <cstdio>
#include <cstring>
#include <string>

#include "libliui/agency/agency.h"
#include "libliui/agency/atspi.h"

namespace {
    int failures = 0;
    int action_calls = 0;

    void check(bool condition, const char *message) {
        if (!condition) {
            ++failures;
            std::fprintf(stderr, "FAIL: %s\n", message);
        }
    }

    libliui_result LIBLIUI_CALL on_action(void *, const char *node,
                                          const char *action,
                                          const char *args_json) {
        if (node != nullptr && action != nullptr && args_json != nullptr &&
            std::strcmp(node, "ok") == 0 && std::strcmp(action, "click") == 0 &&
            std::strcmp(args_json, "{}") == 0) {
            ++action_calls;
        }
        return LIBLIUI_RESULT_OK;
    }

    libliui_result add_node(libliui_agency_world *world, const char *id,
                            const char *parent, const char *role,
                            const char *name, const char *const *actions,
                            uint32_t action_count, const double *bounds) {
        libliui_agency_node_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.id = id;
        desc.parent = parent;
        desc.role = role;
        desc.name = name;
        desc.actions = actions;
        desc.action_count = action_count;
        if (bounds != nullptr) {
            desc.bounds[0] = bounds[0];
            desc.bounds[1] = bounds[1];
            desc.bounds[2] = bounds[2];
            desc.bounds[3] = bounds[3];
        }
        desc.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
        return libliui_agency_world_set_node(world, &desc);
    }
} // namespace

int main() {
    libliui_agency_world_desc world_desc{};
    world_desc.struct_size = sizeof(world_desc);
    world_desc.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
    world_desc.app_name = "atspi-test";
    world_desc.app_version = "0";
    libliui_agency_world *world = nullptr;
    check(libliui_agency_world_create(&world_desc, &world) ==
                  LIBLIUI_RESULT_OK &&
              world != nullptr,
          "world creation succeeds");
    if (world == nullptr) {
        return 1;
    }
    check(libliui_agency_world_set_action_handler(world, on_action, nullptr) ==
              LIBLIUI_RESULT_OK,
          "action handler can be installed");
    const double root_bounds[4] = {0.0, 0.0, 320.0, 200.0};
    const double button_bounds[4] = {10.0, 20.0, 80.0, 30.0};
    const char *click_actions[] = {"click"};
    check(add_node(world, "root", nullptr, "window", "Window", nullptr, 0,
                   root_bounds) == LIBLIUI_RESULT_OK,
          "root node can be created");
    check(add_node(world, "ok", "root", "button", "OK", click_actions, 1,
                   button_bounds) == LIBLIUI_RESULT_OK,
          "button node can be created");

    libliui_agency_atspi_desc adapter_desc{};
    adapter_desc.struct_size = sizeof(adapter_desc);
    adapter_desc.application_name = "atspi-test";
    libliui_agency_atspi *adapter = nullptr;
    check(libliui_agency_atspi_create(world, &adapter_desc, &adapter) ==
                  LIBLIUI_RESULT_OK &&
              adapter != nullptr,
          "AT-SPI adapter creation succeeds");
    if (adapter != nullptr) {
        check(libliui_agency_atspi_sync(adapter) == LIBLIUI_RESULT_OK,
              "sync maps the World into the accessibility bridge");
        check(libliui_agency_atspi_sync(adapter) == LIBLIUI_RESULT_OK,
              "sync is repeatable with stable nodes");
        libliui_agency_atspi_process(adapter);
        const libliui_result start = libliui_agency_atspi_start(adapter);
        if (start == LIBLIUI_RESULT_OK) {
            libliui_agency_atspi_stop(adapter);
        } else {
            check(start == LIBLIUI_RESULT_INVALID_STATE,
                  "start fails cleanly without an accessibility bus");
        }
        check(libliui_agency_atspi_announce(
                  nullptr, "root", "hello", 5,
                  LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_POLITE) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "announce rejects a null adapter");
        check(libliui_agency_atspi_announce(
                  adapter, "root", "hello", 5, 0) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "announce rejects an unknown priority");
        check(libliui_agency_atspi_announce(
                  adapter, "root", nullptr, 0,
                  LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_POLITE) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "announce rejects an empty message");
        check(libliui_agency_atspi_announce(
                  adapter, "missing", "hello", 5,
                  LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_POLITE) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "announce rejects a World node missing from the snapshot");
        check(libliui_agency_atspi_announce(
                  adapter, "root", "hello", 5,
                  LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_POLITE) ==
                  LIBLIUI_RESULT_INVALID_STATE,
              "announce requires a started projection");
        libliui_agency_atspi_destroy(adapter);
    }

    char *result_json = nullptr;
    check(libliui_agency_world_invoke_action(world, "ok", "click", "{}",
                                              &result_json) ==
                  LIBLIUI_RESULT_OK &&
              action_calls == 1 && result_json != nullptr,
          "host action invocation reaches the World handler");
    libliui_agency_string_free(result_json);
    check(libliui_agency_world_invoke_action(world, "ok", "missing", nullptr,
                                              nullptr) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "unknown World action is rejected");
    check(libliui_agency_world_invoke_action(nullptr, "ok", "click", "{}",
                                              nullptr) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "null World is rejected");

    libliui_agency_world_destroy(world);
    if (failures != 0) {
        return 1;
    }
    std::printf("Agency AT-SPI adapter API test passed\n");
    return 0;
}
