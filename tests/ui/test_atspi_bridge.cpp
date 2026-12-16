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

std::string node_path_for_id(std::uint64_t id) {
    char suffix[32];
    std::snprintf(suffix, sizeof(suffix), "%si%llx", kPrefix,
                  static_cast<unsigned long long>(id));
    return suffix;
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

struct CapturedEvent {
    std::string path;
    std::string interface;
    std::string member;
    std::string minor;
    std::int32_t detail1 = 0;
    std::int32_t detail2 = 0;
    std::string variant_signature;
    std::string child_path;
};

struct EventCapture {
    std::vector<CapturedEvent> events;
};

int capture_filter(sd_bus_message *message, void *userdata, sd_bus_error *) {
    const char *interface = sd_bus_message_get_interface(message);
    const char *member = sd_bus_message_get_member(message);
    const char *path = sd_bus_message_get_path(message);
    if (interface == nullptr || member == nullptr || path == nullptr) {
        return 0;
    }
    const std::string interface_string(interface);
    if (interface_string.rfind("org.a11y.atspi.Event.", 0) != 0) {
        return 0;
    }
    const char *signature = sd_bus_message_get_signature(message, 1);
    if (signature == nullptr || std::string(signature) != "siiva{sv}") {
        return 0;
    }
    const char *minor = nullptr;
    std::int32_t detail1 = 0;
    std::int32_t detail2 = 0;
    if (sd_bus_message_read(message, "sii", &minor, &detail1, &detail2) < 0) {
        return 0;
    }
    CapturedEvent event;
    event.path = path;
    event.interface = interface;
    event.member = member;
    event.minor = minor != nullptr ? minor : "";
    event.detail1 = detail1;
    event.detail2 = detail2;
    if (std::string(member) == "ChildrenChanged") {
        if (sd_bus_message_enter_container(message, 'v', "(so)") > 0) {
            const char *child_bus = nullptr;
            const char *child_path = nullptr;
            if (sd_bus_message_read(message, "(so)", &child_bus, &child_path) >= 0) {
                event.variant_signature = "(so)";
                event.child_path = child_path != nullptr ? child_path : "";
            }
            sd_bus_message_exit_container(message);
        }
    } else if (sd_bus_message_enter_container(message, 'v', "i") > 0) {
        std::int32_t value = 0;
        if (sd_bus_message_read(message, "i", &value) >= 0) {
            event.variant_signature = "i";
        }
        sd_bus_message_exit_container(message);
    }
    (void)sd_bus_message_skip(message, "a{sv}");
    static_cast<EventCapture *>(userdata)->events.push_back(event);
    return 0;
}

bool add_signal_match(sd_bus *bus, const std::string &sender) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const std::string rule = "type='signal',sender='" + sender + "'";
    const int r = sd_bus_call_method(
        bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", "AddMatch", &error, &reply, "s", rule.c_str());
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return r >= 0;
}

bool pump_events(sd_bus *bus, EventCapture &capture, std::size_t wanted,
                 std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (capture.events.size() < wanted) {
        const int r = sd_bus_process(bus, nullptr);
        if (r < 0) {
            return false;
        }
        if (r > 0) {
            continue;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            return false;
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::microseconds>(deadline - now).count();
        if (sd_bus_wait(bus, static_cast<std::uint64_t>(remaining)) < 0) {
            return false;
        }
    }
    return true;
}

bool has_state_event(const EventCapture &capture, const std::string &path,
                     const char *minor, std::int32_t detail1) {
    return std::any_of(capture.events.begin(), capture.events.end(),
                       [&](const CapturedEvent &event) {
                           return event.interface == "org.a11y.atspi.Event.Object" &&
                                  event.member == "StateChanged" && event.path == path &&
                                  event.minor == minor && event.detail1 == detail1 &&
                                  event.variant_signature == "i";
                       });
}

bool has_focus_event(const EventCapture &capture, const std::string &path) {
    return std::any_of(capture.events.begin(), capture.events.end(),
                       [&](const CapturedEvent &event) {
                           return event.interface == "org.a11y.atspi.Event.Focus" &&
                                  event.member == "Focus" && event.path == path &&
                                  event.minor.empty() && event.detail1 == 0 &&
                                  event.detail2 == 0 && event.variant_signature == "i";
                       });
}

bool has_children_event(const EventCapture &capture, const std::string &parent_path,
                        const char *minor, std::int32_t index,
                        const std::string &child_path) {
    return std::any_of(capture.events.begin(), capture.events.end(),
                       [&](const CapturedEvent &event) {
                           return event.interface == "org.a11y.atspi.Event.Object" &&
                                  event.member == "ChildrenChanged" &&
                                  event.path == parent_path && event.minor == minor &&
                                  event.detail1 == index &&
                                  event.variant_signature == "(so)" &&
                                  event.child_path == child_path;
                       });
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
        const std::string dialog_path = node_path_for_id(100);
        const std::string ok_path = node_path_for_id(101);
        const std::string save_path = node_path_for_id(102);
        const std::string switch_path = node_path_for_id(103);
        const std::string new_path = node_path_for_id(104);
        const auto root_children = children(client, destination, kRootPath);
        check(root_children.size() == 4 &&
                  root_children[1].path == dialog_path &&
                  root_children[2].path == save_path &&
                  root_children[3].path == switch_path,
              "root GetChildren returns top-level accessible nodes");
        std::string label_path;
        for (const ChildRef &child : root_children) {
            if (property_string(client, destination, child.path.c_str(),
                                "org.a11y.atspi.Accessible", "Name") == "Hello") {
                label_path = child.path;
                break;
            }
        }
        check(!label_path.empty(), "id-0 label is reachable through the root");
        if (!label_path.empty()) {
            check(call_string(client, destination, label_path.c_str(),
                              "org.a11y.atspi.Accessible", "GetRoleName") == "label",
                  "label node reports label role");
        }
        const auto dialog_children =
            children(client, destination, dialog_path.c_str());
        check(dialog_children.size() == 1 &&
                  dialog_children[0].path == ok_path,
              "dialog GetChildren returns its body control");
        check(call_string(client, destination, ok_path.c_str(),
                          "org.a11y.atspi.Accessible", "GetRoleName") == "push button",
              "button node reports push button role");
        check(call_u32(client, destination, ok_path.c_str(),
                       "org.a11y.atspi.Accessible", "GetRole") == 43,
              "button node reports push button role id");
        check(property_string(client, destination, ok_path.c_str(),
                              "org.a11y.atspi.Accessible", "Name") == "OK",
              "button node exposes its name");
        const auto ok_states = states(client, destination, ok_path.c_str());
        check(std::find(ok_states.begin(), ok_states.end(), 11u) != ok_states.end() &&
                  std::find(ok_states.begin(), ok_states.end(), 12u) == ok_states.end(),
              "button node reports focusable but not focused initially");
        const auto switch_states = states(client, destination, switch_path.c_str());
        check(std::find(switch_states.begin(), switch_states.end(), 41u) !=
                      switch_states.end() &&
                  std::find(switch_states.begin(), switch_states.end(), 4u) ==
                      switch_states.end(),
              "switch node reports checkable but not checked initially");
        bool parent_ok = false;
        const std::string parent_path =
            property_parent(client, destination, ok_path.c_str(), &parent_ok);
        check(parent_path == dialog_path && parent_ok,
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

        sd_bus *events_bus = open_bus(bridge.bus_address(), true);
        check(events_bus != nullptr, "event client connects to the accessibility bus");
        if (events_bus != nullptr) {
            EventCapture capture;
            sd_bus_slot *event_slot = nullptr;
            check(sd_bus_add_filter(events_bus, &event_slot, capture_filter,
                                    &capture) >= 0,
                  "event client installs a signal filter");
            check(add_signal_match(events_bus, bridge.bus_name()),
                  "event client installs the app signal match");

            auto nodes2 = nodes;
            nodes2[3].focused = true;
            nodes2[4].checked = true;
            nodes2.push_back(AccessibleNode{
                .id = 104,
                .parent = 0,
                .role = AccessibleRole::button,
                .name = "New",
                .rect = {200, 220, 80, 32},
                .focusable = true,
            });
            bridge.update(nodes2);
            check(pump_events(events_bus, capture, 4,
                              std::chrono::milliseconds(2000)),
                  "update 2 emits children/state/focus events");
            check(capture.events.size() == 4,
                  "update 2 emits exactly four events");
            check(has_children_event(capture, kRootPath, "add", 4, new_path),
                  "ChildrenChanged add reports the new root child");
            check(has_state_event(capture, save_path, "focused", 1),
                  "StateChanged reports Save focus");
            check(has_state_event(capture, switch_path, "checked", 1),
                  "StateChanged reports switch checked");
            check(has_focus_event(capture, save_path), "Focus event reports Save");
            const auto root_children2 = children(client, destination, kRootPath);
            check(root_children2.size() == 5 &&
                      std::any_of(root_children2.begin(), root_children2.end(),
                                  [&](const ChildRef &child) {
                                      return child.path == label_path;
                                  }) &&
                      std::any_of(root_children2.begin(), root_children2.end(),
                                  [&](const ChildRef &child) {
                                      return child.path == new_path;
                                  }),
                  "root children include the new node and keep the label path");

            const std::size_t first_event_count = capture.events.size();
            auto nodes3 = nodes2;
            const auto save_it =
                std::find_if(nodes3.begin(), nodes3.end(),
                             [](const AccessibleNode &node) { return node.id == 102; });
            if (save_it != nodes3.end()) {
                nodes3.erase(save_it);
            }
            for (AccessibleNode &node : nodes3) {
                if (node.id == 101) {
                    node.focused = true;
                }
                if (node.id == 103) {
                    node.checked = false;
                }
            }
            bridge.update(nodes3);
            check(pump_events(events_bus, capture, first_event_count + 4,
                              std::chrono::milliseconds(2000)),
                  "update 3 emits remove/state/focus events");
            check(capture.events.size() == first_event_count + 4,
                  "update 3 emits exactly four events");
            check(has_children_event(capture, kRootPath, "remove", 2, save_path),
                  "ChildrenChanged remove reports the removed root child");
            check(has_state_event(capture, switch_path, "checked", 0),
                  "StateChanged reports switch unchecked");
            check(has_state_event(capture, ok_path, "focused", 1),
                  "StateChanged reports OK focus");
            check(has_focus_event(capture, ok_path), "Focus event reports OK");
            const auto root_children3 = children(client, destination, kRootPath);
            check(root_children3.size() == 4 &&
                      std::any_of(root_children3.begin(), root_children3.end(),
                                  [&](const ChildRef &child) {
                                      return child.path == label_path;
                                  }) &&
                      std::none_of(root_children3.begin(), root_children3.end(),
                                   [&](const ChildRef &child) {
                                       return child.path == save_path;
                                   }),
                  "root children reflect removal with a stable label path");
            if (event_slot != nullptr) {
                sd_bus_slot_unref(event_slot);
            }
            sd_bus_flush_close_unref(events_bus);
        }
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
