#include <atomic>
#include <cstdio>
#include <string>
#include <unistd.h>

#include "libliui/agency/agency.h"
#include "libliui/agency/atspi.h"

namespace {
    std::atomic<int> action_count{0};

    libliui_result LIBLIUI_CALL on_action(void *, const char *, const char *,
                                          const char *) {
        action_count.fetch_add(1);
        return LIBLIUI_RESULT_OK;
    }

    void set_slider(libliui_agency_world *world) {
        libliui_agency_node_desc slider{};
        slider.struct_size = sizeof(slider);
        slider.id = "amount";
        slider.parent = "root";
        slider.role = "slider";
        slider.name = "Amount Slider";
        slider.description = "Adjust the amount";
        slider.help_text = "Use arrow keys";
        slider.bounds[0] = 10.0;
        slider.bounds[1] = 70.0;
        slider.bounds[2] = 200.0;
        slider.bounds[3] = 24.0;
        slider.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE |
                       LIBLIUI_AGENCY_NODE_FOCUS_VISIBLE |
                       LIBLIUI_AGENCY_NODE_ACTIVE |
                       LIBLIUI_AGENCY_NODE_HAS_NUMERIC;
        slider.numeric_value = 25.0;
        slider.numeric_min = 0.0;
        slider.numeric_max = 100.0;
        slider.numeric_increment = 5.0;
        libliui_agency_world_set_node(world, &slider);
    }

    void set_button(libliui_agency_world *world, const char *name) {
        const char *actions[] = {"click"};
        libliui_agency_node_desc button{};
        button.struct_size = sizeof(button);
        button.id = "ok";
        button.parent = "root";
        button.role = "button";
        button.name = name;
        button.actions = actions;
        button.action_count = 1;
        button.bounds[0] = 10.0;
        button.bounds[1] = 20.0;
        button.bounds[2] = 80.0;
        button.bounds[3] = 30.0;
        button.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
        libliui_agency_world_set_node(world, &button);
    }
} // namespace

int main(int argc, char **argv) {
    const char *application =
        argc > 1 ? argv[1] : "libliui-atspi-fixture";
    libliui_agency_world_desc world_desc{};
    world_desc.struct_size = sizeof(world_desc);
    world_desc.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
    world_desc.app_name = application;
    world_desc.app_version = "0";
    libliui_agency_world *world = nullptr;
    if (libliui_agency_world_create(&world_desc, &world) !=
        LIBLIUI_RESULT_OK) {
        return 1;
    }
    libliui_agency_world_set_action_handler(world, on_action, nullptr);
    const double root_bounds[4] = {0.0, 0.0, 320.0, 200.0};
    libliui_agency_node_desc root{};
    root.struct_size = sizeof(root);
    root.id = "root";
    root.role = "window";
    root.name = "Fixture Window";
    root.bounds[0] = root_bounds[0];
    root.bounds[1] = root_bounds[1];
    root.bounds[2] = root_bounds[2];
    root.bounds[3] = root_bounds[3];
    root.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
    libliui_agency_world_set_node(world, &root);
    set_button(world, "OK Button");
    set_slider(world);

    libliui_agency_atspi_desc adapter_desc{};
    adapter_desc.struct_size = sizeof(adapter_desc);
    adapter_desc.application_name = application;
    libliui_agency_atspi *adapter = nullptr;
    if (libliui_agency_atspi_create(world, &adapter_desc, &adapter) !=
        LIBLIUI_RESULT_OK) {
        libliui_agency_world_destroy(world);
        return 2;
    }
    const libliui_result start = libliui_agency_atspi_start(adapter);
    if (start != LIBLIUI_RESULT_OK) {
        libliui_agency_atspi_destroy(adapter);
        libliui_agency_world_destroy(world);
        return 3;
    }
    libliui_agency_atspi_sync(adapter);
    std::printf("READY\n");
    std::fflush(stdout);
    for (int i = 0; i < 500; ++i) {
        libliui_agency_atspi_process(adapter);
        if (action_count.exchange(0) > 0) {
            set_button(world, "Clicked");
            libliui_agency_atspi_sync(adapter);
            std::printf("ACTION\n");
            std::fflush(stdout);
        }
        usleep(50000);
    }
    libliui_agency_atspi_destroy(adapter);
    libliui_agency_world_destroy(world);
    return 0;
}
