#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <unistd.h>

#include <nlohmann/json.hpp>

#include "libliui/agency/agency.h"
#include "libliui/agency/atspi.h"
#include "libliui/agency/text_surface.h"

namespace {
    std::atomic<int> action_count{0};
    std::atomic<int> value_count{0};
    std::atomic<int> selection_count{0};
    std::atomic<int> scroll_count{0};
    std::atomic<int> focus_count{0};
    std::atomic<int> announce_count{0};
    std::atomic<int> terminal_scroll_count{0};
    std::atomic<double> pending_value{25.0};
    std::atomic<std::uint32_t> pending_caret{0};
    std::atomic<std::uint32_t> pending_anchor{0};

    libliui_result LIBLIUI_CALL on_action(void *, const char *node,
                                          const char *action,
                                          const char *args_json) {
        if (node == nullptr || action == nullptr) {
            return LIBLIUI_RESULT_OK;
        }
        if (std::strcmp(node, "ok") == 0) {
            action_count.fetch_add(1);
        } else if (std::strcmp(node, "amount") == 0 &&
                   std::strcmp(action, "set_value") == 0) {
            try {
                const auto args =
                    nlohmann::json::parse(args_json != nullptr ? args_json
                                                               : "{}");
                if (args.is_object() && args.contains("value") &&
                    args["value"].is_number()) {
                    pending_value.store(args["value"].get<double>());
                    value_count.fetch_add(1);
                }
            } catch (...) {
            }
        } else if (std::strcmp(node, "editor") == 0 &&
                   std::strcmp(action, "scroll") == 0) {
            scroll_count.fetch_add(1);
        } else if (std::strcmp(node, "editor") == 0 &&
                   std::strcmp(action, "focus") == 0) {
            focus_count.fetch_add(1);
        } else if (std::strcmp(node, "terminal") == 0 &&
                   std::strcmp(action, "announce") == 0) {
            announce_count.fetch_add(1);
        } else if (std::strcmp(node, "terminal") == 0 &&
                   std::strcmp(action, "scroll") == 0) {
            terminal_scroll_count.fetch_add(1);
        } else if (std::strcmp(node, "editor") == 0 &&
                   std::strcmp(action, "set_text_selection") == 0) {
            try {
                const auto args =
                    nlohmann::json::parse(args_json != nullptr ? args_json
                                                               : "{}");
                if (args.is_object() && args.contains("caret") &&
                    args.contains("anchor") &&
                    args["caret"].is_number_integer() &&
                    args["anchor"].is_number_integer()) {
                    pending_caret.store(
                        args["caret"].get<std::uint32_t>());
                    pending_anchor.store(
                        args["anchor"].get<std::uint32_t>());
                    selection_count.fetch_add(1);
                }
            } catch (...) {
            }
        }
        return LIBLIUI_RESULT_OK;
    }

    void set_slider(libliui_agency_world *world, double value) {
        const char *actions[] = {"set_value"};
        libliui_agency_node_desc slider{};
        slider.struct_size = sizeof(slider);
        slider.id = "amount";
        slider.parent = "root";
        slider.role = "slider";
        slider.name = "Amount Slider";
        slider.description = "Adjust the amount";
        slider.help_text = "Use arrow keys";
        slider.actions = actions;
        slider.action_count = 1;
        slider.bounds[0] = 10.0;
        slider.bounds[1] = 70.0;
        slider.bounds[2] = 200.0;
        slider.bounds[3] = 24.0;
        slider.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE |
                       LIBLIUI_AGENCY_NODE_FOCUS_VISIBLE |
                       LIBLIUI_AGENCY_NODE_ACTIVE |
                       LIBLIUI_AGENCY_NODE_HAS_NUMERIC;
        slider.numeric_value = value;
        slider.numeric_min = 0.0;
        slider.numeric_max = 100.0;
        slider.numeric_increment = 5.0;
        libliui_agency_world_set_node(world, &slider);
    }

    void set_editor(libliui_agency_world *world, std::uint32_t caret,
                    std::uint32_t anchor, const char *description) {
        const char *actions[] = {"set_text_selection", "scroll", "focus"};
        libliui_agency_node_desc editor{};
        editor.struct_size = sizeof(editor);
        editor.id = "editor";
        editor.parent = "root";
        editor.role = "text_field";
        editor.name = "Editor";
        editor.description = description;
        editor.value = "hello world";
        editor.actions = actions;
        editor.action_count = 3;
        editor.bounds[0] = 10.0;
        editor.bounds[1] = 110.0;
        editor.bounds[2] = 240.0;
        editor.bounds[3] = 30.0;
        editor.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE |
                       LIBLIUI_AGENCY_NODE_HAS_TEXT |
                       LIBLIUI_AGENCY_NODE_EDITABLE;
        editor.caret = caret;
        editor.anchor = anchor;
        double text_rects[11][4]{};
        for (int i = 0; i < 11; ++i) {
            text_rects[i][0] = 20.0 + static_cast<double>(i) * 10.0;
            text_rects[i][1] = 115.0;
            text_rects[i][2] = 8.0;
            text_rects[i][3] = 14.0;
        }
        editor.text_rects = &text_rects[0][0];
        editor.text_rect_count = 11;
        libliui_agency_world_set_node(world, &editor);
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

    void set_generic(libliui_agency_world *world) {
        libliui_agency_node_desc node{};
        node.struct_size = sizeof(node);
        node.id = "generic";
        node.parent = "root";
        node.role = "generic";
        node.name = "Generic Node";
        node.bounds[0] = 10.0;
        node.bounds[1] = 150.0;
        node.bounds[2] = 80.0;
        node.bounds[3] = 24.0;
        libliui_agency_world_set_node(world, &node);
    }

    void set_terminal(libliui_agency_world *world, bool scrolled = false) {
        const char *actions[] = {"focus", "announce", "scroll"};
        const char *wide = "界";
        const char *combining = "e\xCC\x81";
        libliui_agency_text_cell cells0[2]{};
        cells0[0].struct_size = sizeof(cells0[0]);
        cells0[0].utf8 = "A";
        cells0[0].utf8_length = 1;
        cells0[0].column = 0;
        cells0[0].span = 1;
        cells0[1].struct_size = sizeof(cells0[1]);
        cells0[1].utf8 = wide;
        cells0[1].utf8_length = 3;
        cells0[1].column = 2;
        cells0[1].span = 2;
        libliui_agency_text_cell cells1[1]{};
        cells1[0].struct_size = sizeof(cells1[0]);
        cells1[0].utf8 = combining;
        cells1[0].utf8_length = 3;
        cells1[0].column = 0;
        cells1[0].span = 1;
        libliui_agency_text_surface_line lines[2]{};
        lines[0].struct_size = sizeof(lines[0]);
        lines[0].cells = cells0;
        lines[0].cell_count = 2;
        lines[1].struct_size = sizeof(lines[1]);
        lines[1].cells = cells1;
        lines[1].cell_count = 1;
        libliui_agency_text_surface surface{};
        surface.struct_size = sizeof(surface);
        surface.lines = lines;
        surface.line_count = 2;
        surface.origin_x = 10.0;
        surface.origin_y = 160.0;
        surface.cell_width = 8.0;
        surface.cell_height = 16.0;
        surface.caret = 2;  /* first byte of the wide cluster */
        surface.anchor = 0; /* selection covers "A " */
        surface.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE |
                        LIBLIUI_AGENCY_NODE_FOCUSED;
        surface.id = "terminal";
        surface.parent = "root";
        surface.name = "Terminal";
        surface.description =
            scrolled ? "scrolled terminal" : "fixture terminal";
        surface.help_text = "Type to send input";
        surface.bounds[0] = 10.0;
        surface.bounds[1] = 150.0;
        surface.bounds[2] = 240.0;
        surface.bounds[3] = 40.0;
        surface.actions = actions;
        surface.action_count = 3;
        libliui_agency_node_desc node{};
        node.struct_size = sizeof(node);
        char value[64]{};
        double rects[24]{};
        if (libliui_agency_text_surface_project(&surface, &node, value,
                                                sizeof(value), rects, 6) ==
            LIBLIUI_RESULT_OK) {
            libliui_agency_world_set_node(world, &node);
        }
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
    set_slider(world, 25.0);
    set_editor(world, 0, 0, "idle");
    set_generic(world);
    set_terminal(world);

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
        if (value_count.exchange(0) > 0) {
            set_slider(world, pending_value.load());
            libliui_agency_atspi_sync(adapter);
            std::printf("VALUE\n");
            std::fflush(stdout);
        }
        if (selection_count.exchange(0) > 0) {
            set_editor(world, pending_caret.load(), pending_anchor.load(),
                       "idle");
            libliui_agency_atspi_sync(adapter);
            std::printf("SELECTION\n");
            std::fflush(stdout);
        }
        if (scroll_count.exchange(0) > 0) {
            set_editor(world, pending_caret.load(), pending_anchor.load(),
                       "scrolled");
            libliui_agency_atspi_sync(adapter);
            std::printf("SCROLL\n");
            std::fflush(stdout);
        }
        if (terminal_scroll_count.exchange(0) > 0) {
            set_terminal(world, true);
            libliui_agency_atspi_sync(adapter);
            std::printf("TERMINAL SCROLL\n");
            std::fflush(stdout);
        }
        if (focus_count.exchange(0) > 0) {
            set_editor(world, pending_caret.load(), pending_anchor.load(),
                       "focused");
            libliui_agency_atspi_sync(adapter);
            std::printf("FOCUS\n");
            std::fflush(stdout);
        }
        if (announce_count.exchange(0) > 0) {
            for (int index = 0; index < 50; ++index) {
                const std::string message =
                    "chunk-" + std::to_string(index);
                (void)libliui_agency_atspi_announce(
                    adapter, "terminal", message.c_str(),
                    static_cast<std::uint32_t>(message.size()),
                    LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_POLITE);
            }
            (void)libliui_agency_atspi_announce(
                adapter, "terminal", "immediate", 9,
                LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_ASSERTIVE);
            std::printf("ANNOUNCE\n");
            std::fflush(stdout);
        }
        usleep(50000);
    }
    libliui_agency_atspi_destroy(adapter);
    libliui_agency_world_destroy(world);
    return 0;
}
