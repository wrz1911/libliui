#include <systemd/sd-bus.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include "a11y/atspi_bridge.hpp"

namespace {

constexpr const char *kRootPath = "/org/a11y/atspi/accessible/root";
constexpr const char *kPrefix = "/org/a11y/atspi/accessible/";

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

std::string node_path(std::size_t index) {
    return std::string(kPrefix) + "n" + std::to_string(index);
}

sd_bus *open_bus(const std::string &address, bool bus_client) {
    sd_bus *bus = nullptr;
    if (sd_bus_new(&bus) < 0 ||
        sd_bus_set_address(bus, address.c_str()) < 0 ||
        sd_bus_set_bus_client(bus, bus_client ? 1 : 0) < 0 ||
        sd_bus_start(bus) < 0) {
        if (bus != nullptr) {
            sd_bus_flush_close_unref(bus);
        }
        return nullptr;
    }
    return bus;
}

std::string call_string(sd_bus *bus, const char *destination, const char *path,
                        const char *interface, const char *method, bool *ok = nullptr) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(bus, destination, path, interface, method,
                                     &error, &reply, nullptr);
    if (r < 0) {
        sd_bus_error_free(&error);
        if (ok != nullptr) {
            *ok = false;
        }
        return {};
    }
    const char *value = nullptr;
    const int read_result = sd_bus_message_read(reply, "s", &value);
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    if (read_result < 0 || value == nullptr) {
        if (ok != nullptr) {
            *ok = false;
        }
        return {};
    }
    if (ok != nullptr) {
        *ok = true;
    }
    return value;
}

std::uint32_t call_u32(sd_bus *bus, const char *destination, const char *path,
                       const char *interface, const char *method, bool *ok = nullptr) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(bus, destination, path, interface, method,
                                     &error, &reply, nullptr);
    std::uint32_t value = 0;
    if (r >= 0) {
        if (sd_bus_message_read(reply, "u", &value) < 0) {
            value = 0;
        }
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    if (ok != nullptr) {
        *ok = r >= 0;
    }
    return value;
}

std::string property_string(sd_bus *bus, const char *destination, const char *path,
                            const char *interface, const char *property) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    char *value = nullptr;
    const int r = sd_bus_get_property_string(bus, destination, path, interface,
                                             property, &error, &value);
    std::string result;
    if (r >= 0 && value != nullptr) {
        result = value;
    }
    free(value);
    sd_bus_error_free(&error);
    return result;
}

std::int32_t property_int(sd_bus *bus, const char *destination, const char *path,
                          const char *interface, const char *property, bool *ok) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    std::int32_t value = 0;
    const int r = sd_bus_get_property_trivial(bus, destination, path, interface,
                                              property, &error, 'i', &value);
    sd_bus_error_free(&error);
    if (ok != nullptr) {
        *ok = r >= 0;
    }
    return value;
}

std::string property_parent(sd_bus *bus, const char *destination, const char *path,
                            bool *ok) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_get_property(bus, destination, path,
                                      "org.a11y.atspi.Accessible", "Parent",
                                      &error, &reply, "(so)");
    std::string result;
    if (r >= 0) {
        const char *parent_bus = nullptr;
        const char *parent_path = nullptr;
        if (sd_bus_message_read(reply, "(so)", &parent_bus, &parent_path) >= 0) {
            result = parent_path != nullptr ? parent_path : "";
        }
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    if (ok != nullptr) {
        *ok = r >= 0;
    }
    return result;
}

struct ChildRef {
    std::string bus;
    std::string path;
};

std::vector<ChildRef> children(sd_bus *bus, const char *destination, const char *path) {
    std::vector<ChildRef> result;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(bus, destination, path, "org.a11y.atspi.Accessible",
                                     "GetChildren", &error, &reply, nullptr);
    if (r < 0) {
        sd_bus_error_free(&error);
        return result;
    }
    if (sd_bus_message_enter_container(reply, 'a', "(so)") > 0) {
        while (sd_bus_message_enter_container(reply, 'r', nullptr) > 0) {
            const char *child_bus = nullptr;
            const char *child_path = nullptr;
            if (sd_bus_message_read(reply, "so", &child_bus, &child_path) >= 0) {
                result.push_back({child_bus, child_path});
            }
            sd_bus_message_exit_container(reply);
        }
        sd_bus_message_exit_container(reply);
    }
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    return result;
}

std::vector<std::uint32_t> states(sd_bus *bus, const char *destination, const char *path) {
    std::vector<std::uint32_t> result;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(bus, destination, path, "org.a11y.atspi.Accessible",
                                     "GetState", &error, &reply, nullptr);
    if (r < 0) {
        sd_bus_error_free(&error);
        return result;
    }
    if (sd_bus_message_enter_container(reply, 'a', "u") > 0) {
        while (true) {
            std::uint32_t value = 0;
            if (sd_bus_message_read(reply, "u", &value) <= 0) {
                break;
            }
            result.push_back(value);
        }
        sd_bus_message_exit_container(reply);
    }
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    return result;
}

} // namespace

int main() {
    using namespace libliui::ui;

    std::vector<AccessibleNode> nodes;
    nodes.push_back(AccessibleNode{
        .id = 0,
        .parent = 0,
        .role = AccessibleRole::label,
        .name = "Hello",
        .rect = {0, 0, 80, 20},
    });
    nodes.push_back(AccessibleNode{
        .id = 100,
        .parent = 0,
        .role = AccessibleRole::dialog,
        .name = "Demo dialog",
        .rect = {40, 40, 300, 180},
    });
    nodes.push_back(AccessibleNode{
        .id = 101,
        .parent = 100,
        .role = AccessibleRole::button,
        .name = "OK",
        .rect = {240, 180, 80, 32},
        .focused = true,
        .focusable = true,
    });
    nodes.push_back(AccessibleNode{
        .id = 102,
        .parent = 0,
        .role = AccessibleRole::button,
        .name = "Save",
        .rect = {0, 220, 80, 32},
        .focusable = true,
    });
    nodes.push_back(AccessibleNode{
        .id = 103,
        .parent = 0,
        .role = AccessibleRole::switch_control,
        .name = "Enabled",
        .rect = {100, 220, 46, 26},
        .focusable = true,
        .checked = true,
    });

    a11y::AtspiBridge bridge;
    std::string error;
    if (!bridge.start(&error, "libliui-test")) {
        std::fprintf(stderr, "atspi bridge start failed: %s\n", error.c_str());
        return 1;
    }
    bridge.update(nodes);
    for (int i = 0; i < 300 && !bridge.registered(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(bridge.registered(), "bridge registers with the AT-SPI registry");

    sd_bus *client = open_bus(bridge.bus_address(), true);
    check(client != nullptr, "test client connects to the accessibility bus");
    if (client != nullptr) {
        const char *destination = bridge.bus_name().c_str();
        check(property_string(client, destination, kRootPath,
                              "org.a11y.atspi.Accessible", "Name") == "libliui-test",
              "application root exposes its name");
        check(call_string(client, destination, kRootPath,
                          "org.a11y.atspi.Accessible", "GetRoleName") == "application",
              "application root reports application role");
        check(call_u32(client, destination, kRootPath,
                       "org.a11y.atspi.Accessible", "GetRole") == 75,
              "application root reports application role id");
        const auto root_children = children(client, destination, kRootPath);
        check(root_children.size() == 4 &&
                  root_children[1].path == node_path(1) &&
                  root_children[3].path == node_path(4),
              "root GetChildren returns top-level accessible nodes");
        const auto dialog_children =
            children(client, destination, node_path(1).c_str());
        check(dialog_children.size() == 1 &&
                  dialog_children[0].path == node_path(2),
              "dialog GetChildren returns its body control");
        check(call_string(client, destination, node_path(2).c_str(),
                          "org.a11y.atspi.Accessible", "GetRoleName") == "push button",
              "button node reports push button role");
        check(call_u32(client, destination, node_path(2).c_str(),
                       "org.a11y.atspi.Accessible", "GetRole") == 43,
              "button node reports push button role id");
        check(property_string(client, destination, node_path(2).c_str(),
                              "org.a11y.atspi.Accessible", "Name") == "OK",
              "button node exposes its name");
        const auto ok_states = states(client, destination, node_path(2).c_str());
        check(std::find(ok_states.begin(), ok_states.end(), 12u) != ok_states.end() &&
                  std::find(ok_states.begin(), ok_states.end(), 11u) != ok_states.end(),
              "button node reports focused and focusable states");
        const auto toggle_states = states(client, destination, node_path(4).c_str());
        check(std::find(toggle_states.begin(), toggle_states.end(), 4u) !=
                  toggle_states.end(),
              "switch node reports checked state");
        bool parent_ok = false;
        const std::string parent_path =
            property_parent(client, destination, node_path(2).c_str(), &parent_ok);
        check(parent_path == node_path(1) && parent_ok,
              "button Parent property points at its dialog");
        sd_bus_error set_error = SD_BUS_ERROR_NULL;
        const int set_result = sd_bus_set_property(
            client, destination, kRootPath, "org.a11y.atspi.Application", "Id",
            &set_error, "i", 42);
        sd_bus_error_free(&set_error);
        bool id_ok = false;
        const std::int32_t id =
            property_int(client, destination, kRootPath,
                         "org.a11y.atspi.Application", "Id", &id_ok);
        check(set_result >= 0 && id_ok && id == 42,
              "application Id property is writable and readable");
    }

    if (client != nullptr) {
        sd_bus_flush_close_unref(client);
    }
    bridge.stop();
    if (failures != 0) {
        return 1;
    }
    std::printf("AT-SPI bridge test passed\n");
    return 0;
}
