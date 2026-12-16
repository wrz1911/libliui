#include "a11y/atspi_bridge.hpp"

#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>

#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <charconv>
#include <cerrno>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace libliui::ui::a11y {

namespace {

constexpr const char *kAccessiblePrefix = "/org/a11y/atspi/accessible/";
// sd_bus_add_fallback_vtable() takes an object-path prefix, which must not
// contain a trailing slash.
constexpr const char *kFallbackPrefix = "/org/a11y/atspi/accessible";
constexpr const char *kRootPath = "/org/a11y/atspi/accessible/root";
constexpr const char *kNullPath = "/org/a11y/atspi/null";

constexpr std::uint32_t kStateChecked = 4;
constexpr std::uint32_t kStateEditable = 7;
constexpr std::uint32_t kStateEnabled = 8;
constexpr std::uint32_t kStateFocusable = 11;
constexpr std::uint32_t kStateFocused = 12;
constexpr std::uint32_t kStateSelectable = 22;
constexpr std::uint32_t kStateSelected = 23;
constexpr std::uint32_t kStateSensitive = 24;
constexpr std::uint32_t kStateShowing = 25;
constexpr std::uint32_t kStateVisible = 30;
constexpr std::uint32_t kStateCheckable = 41;

std::string node_path(std::size_t index) {
    return std::string(kAccessiblePrefix) + "n" + std::to_string(index);
}

bool is_root_path(std::string_view path) {
    return path == kRootPath;
}

std::optional<std::size_t> parse_node_path(std::string_view path, std::size_t count) {
    const std::string_view prefix{kAccessiblePrefix};
    if (!path.starts_with(prefix)) {
        return std::nullopt;
    }
    const std::string_view rest = path.substr(prefix.size());
    if (rest.size() < 2 || rest[0] != 'n') {
        return std::nullopt;
    }
    std::size_t value = 0;
    const char *begin = rest.data() + 1;
    const char *end = rest.data() + rest.size();
    const auto [ptr, error] = std::from_chars(begin, end, value);
    if (error != std::errc{} || ptr != end || value >= count) {
        return std::nullopt;
    }
    return value;
}

std::uint32_t atspi_role_id(AccessibleRole role) {
    // Values from at-spi2-core's append-only AtspiRole enum.
    switch (role) {
        case AccessibleRole::label:
            return 29;
        case AccessibleRole::button:
            return 43;
        case AccessibleRole::link:
            return 88;
        case AccessibleRole::toggle_button:
            return 62;
        case AccessibleRole::check_box:
            return 7;
        case AccessibleRole::switch_control:
            return 62;
        case AccessibleRole::slider:
            return 51;
        case AccessibleRole::text_field:
            return 79;
        case AccessibleRole::text_area:
            return 61;
        case AccessibleRole::password_text:
            return 40;
        case AccessibleRole::page_tab_list:
            return 38;
        case AccessibleRole::page_tab:
            return 37;
        case AccessibleRole::radio_button:
            return 44;
        case AccessibleRole::grouping:
            return 99;
        case AccessibleRole::scroll_pane:
            return 49;
        case AccessibleRole::menu:
            return 33;
        case AccessibleRole::menu_item:
            return 35;
        case AccessibleRole::dialog:
            return 16;
        case AccessibleRole::generic:
            return 67;
    }
    return 67;
}

constexpr std::uint32_t kRoleApplication = 75;

void add_state(std::vector<std::uint32_t> &states, std::uint32_t state) {
    if (std::find(states.begin(), states.end(), state) == states.end()) {
        states.push_back(state);
    }
}

std::vector<std::uint32_t> root_states() {
    return {kStateEnabled, kStateSensitive, kStateVisible, kStateShowing};
}

std::vector<std::uint32_t> node_states(const AccessibleNode &node) {
    std::vector<std::uint32_t> states;
    if (!node.disabled) {
        add_state(states, kStateEnabled);
        add_state(states, kStateSensitive);
    }
    if (node.rect.w > 0.0f && node.rect.h > 0.0f) {
        add_state(states, kStateVisible);
        add_state(states, kStateShowing);
    }
    if (node.focusable) {
        add_state(states, kStateFocusable);
    }
    if (node.focused) {
        add_state(states, kStateFocused);
    }
    const bool checkable_role =
        node.role == AccessibleRole::check_box ||
        node.role == AccessibleRole::toggle_button ||
        node.role == AccessibleRole::switch_control;
    if (checkable_role || node.checked) {
        add_state(states, kStateCheckable);
    }
    if (node.checked) {
        add_state(states, kStateChecked);
    }
    const bool selectable_role =
        node.role == AccessibleRole::page_tab ||
        node.role == AccessibleRole::radio_button;
    if (selectable_role || node.selected) {
        add_state(states, kStateSelectable);
    }
    if (node.selected) {
        add_state(states, kStateSelected);
    }
    if (node.role == AccessibleRole::text_field ||
        node.role == AccessibleRole::text_area ||
        node.role == AccessibleRole::password_text) {
        add_state(states, kStateEditable);
    }
    return states;
}

template <typename Fill>
int send_reply(sd_bus_message *call, Fill &&fill) {
    sd_bus_message *reply = nullptr;
    int r = sd_bus_message_new_method_return(call, &reply);
    if (r < 0) {
        return r;
    }
    r = fill(reply);
    if (r >= 0) {
        r = sd_bus_send(sd_bus_message_get_bus(call), reply, nullptr);
    }
    sd_bus_message_unref(reply);
    return r;
}

int append_ref(sd_bus_message *message, const std::string &bus_name,
               const std::string &path) {
    return sd_bus_message_append(message, "(so)", bus_name.c_str(), path.c_str());
}

int append_null_ref(sd_bus_message *message) {
    return sd_bus_message_append(message, "(so)", "", kNullPath);
}

int append_children(sd_bus_message *message, const std::string &bus_name,
                    const std::vector<std::size_t> *children) {
    int r = sd_bus_message_open_container(message, 'a', "(so)");
    if (r < 0) {
        return r;
    }
    if (children != nullptr) {
        for (const std::size_t index : *children) {
            const std::string path = node_path(index);
            r = append_ref(message, bus_name, path);
            if (r < 0) {
                return r;
            }
        }
    }
    return sd_bus_message_close_container(message);
}

int append_states(sd_bus_message *message, const std::vector<std::uint32_t> &states) {
    int r = sd_bus_message_open_container(message, 'a', "u");
    if (r < 0) {
        return r;
    }
    for (const std::uint32_t state : states) {
        r = sd_bus_message_append(message, "u", state);
        if (r < 0) {
            return r;
        }
    }
    return sd_bus_message_close_container(message);
}

int append_strings(sd_bus_message *message,
                   std::initializer_list<const char *> strings) {
    int r = sd_bus_message_open_container(message, 'a', "s");
    if (r < 0) {
        return r;
    }
    for (const char *string : strings) {
        r = sd_bus_message_append(message, "s", string);
        if (r < 0) {
            return r;
        }
    }
    return sd_bus_message_close_container(message);
}

int append_empty_relations(sd_bus_message *message) {
    int r = sd_bus_message_open_container(message, 'a', "(ua(so))");
    if (r < 0) {
        return r;
    }
    return sd_bus_message_close_container(message);
}

int append_empty_attributes(sd_bus_message *message) {
    int r = sd_bus_message_open_container(message, 'a', "{ss}");
    if (r < 0) {
        return r;
    }
    return sd_bus_message_close_container(message);
}

} // namespace

struct BridgeSnapshot {
    std::vector<AccessibleNode> nodes;
    std::unordered_map<std::uint64_t, std::vector<std::size_t>> children;
    std::unordered_map<std::uint64_t, std::size_t> id_index;

    const std::vector<std::size_t> *children_of(std::uint64_t id) const {
        const auto it = children.find(id);
        return it == children.end() ? nullptr : &it->second;
    }
};

namespace {

const std::vector<std::size_t> *root_children(const BridgeSnapshot &snapshot) {
    return snapshot.children_of(0);
}

const std::vector<std::size_t> *node_children(const BridgeSnapshot &snapshot,
                                              std::size_t index) {
    const AccessibleNode &node = snapshot.nodes[index];
    return node.id == 0 ? nullptr : snapshot.children_of(node.id);
}

std::optional<std::size_t> parent_index(const BridgeSnapshot &snapshot,
                                        std::size_t index) {
    const AccessibleNode &node = snapshot.nodes[index];
    if (node.parent == 0) {
        return std::nullopt;
    }
    const auto it = snapshot.id_index.find(node.parent);
    return it == snapshot.id_index.end() ? std::nullopt
                                         : std::optional<std::size_t>{it->second};
}

int index_in_parent(const BridgeSnapshot &snapshot, std::size_t index) {
    const AccessibleNode &node = snapshot.nodes[index];
    const std::vector<std::size_t> *siblings =
        node.parent == 0 ? root_children(snapshot)
                         : snapshot.children_of(node.parent);
    if (siblings == nullptr) {
        return -1;
    }
    const auto it = std::find(siblings->begin(), siblings->end(), index);
    return it == siblings->end()
               ? -1
               : static_cast<int>(it - siblings->begin());
}

} // namespace

struct AtspiBridgeOps {
    static std::shared_ptr<const BridgeSnapshot> current_snapshot(AtspiBridge &bridge) {
        std::lock_guard lock(bridge.snapshot_mutex_);
        return bridge.snapshot_;
    }

    static std::optional<std::size_t> node_index(const AtspiBridge &bridge,
                                                 const char *path,
                                                 std::shared_ptr<const BridgeSnapshot> &out) {
        out = current_snapshot(const_cast<AtspiBridge &>(bridge));
        if (!out) {
            return std::nullopt;
        }
        return parse_node_path(path, out->nodes.size());
    }

    static int find_node(sd_bus *, const char *path, const char *, void *userdata,
                         void **ret_found, sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        if (is_root_path(path)) {
            return 0;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        if (!node_index(*bridge, path, snapshot)) {
            return 0;
        }
        *ret_found = bridge;
        return 1;
    }

    static int embed_reply(sd_bus_message *message, void *userdata, sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        bridge->registered_ = !sd_bus_message_is_method_error(message, nullptr);
        return 0;
    }

    static int wake(sd_event_source *, int fd, std::uint32_t, void *userdata) {
        std::uint64_t value = 0;
        (void)::read(fd, &value, sizeof(value));
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        sd_event_exit(bridge->event_, 0);
        return 0;
    }

    static int get_version(sd_bus *, const char *, const char *, const char *,
                           sd_bus_message *reply, void *, sd_bus_error *) {
        return sd_bus_message_append(reply, "u", 1u);
    }

    static int get_name(sd_bus *, const char *path, const char *, const char *,
                        sd_bus_message *reply, void *userdata, sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        if (is_root_path(path)) {
            return sd_bus_message_append(reply, "s",
                                         bridge->application_name_.c_str());
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = node_index(*bridge, path, snapshot);
        if (!index) {
            return -ENOENT;
        }
        return sd_bus_message_append(reply, "s", snapshot->nodes[*index].name.c_str());
    }

    static int get_description(sd_bus *, const char *, const char *, const char *,
                               sd_bus_message *reply, void *, sd_bus_error *) {
        return sd_bus_message_append(reply, "s", "");
    }

    static int get_parent(sd_bus *, const char *path, const char *, const char *,
                          sd_bus_message *reply, void *userdata, sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        if (is_root_path(path)) {
            return append_null_ref(reply);
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = node_index(*bridge, path, snapshot);
        if (!index) {
            return -ENOENT;
        }
        const auto parent = parent_index(*snapshot, *index);
        if (!parent) {
            return append_ref(reply, bridge->bus_name_, kRootPath);
        }
        return append_ref(reply, bridge->bus_name_, node_path(*parent));
    }

    static int get_child_count(sd_bus *, const char *path, const char *, const char *,
                               sd_bus_message *reply, void *userdata, sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::shared_ptr<const BridgeSnapshot> snapshot;
        if (is_root_path(path)) {
            snapshot = current_snapshot(*bridge);
            const auto *children = snapshot ? root_children(*snapshot) : nullptr;
            return sd_bus_message_append(
                reply, "i", children ? static_cast<int>(children->size()) : 0);
        }
        const auto index = node_index(*bridge, path, snapshot);
        if (!index) {
            return -ENOENT;
        }
        const auto *children = node_children(*snapshot, *index);
        return sd_bus_message_append(
            reply, "i", children ? static_cast<int>(children->size()) : 0);
    }

    static int get_locale(sd_bus *, const char *, const char *, const char *,
                          sd_bus_message *reply, void *, sd_bus_error *) {
        return sd_bus_message_append(reply, "s", "");
    }

    static int get_accessible_id(sd_bus *, const char *path, const char *, const char *,
                                 sd_bus_message *reply, void *userdata, sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        if (is_root_path(path)) {
            return sd_bus_message_append(reply, "s", "root");
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = node_index(*bridge, path, snapshot);
        if (!index) {
            return -ENOENT;
        }
        const std::string id = "n" + std::to_string(*index);
        return sd_bus_message_append(reply, "s", id.c_str());
    }

    static int get_help_text(sd_bus *, const char *, const char *, const char *,
                             sd_bus_message *reply, void *, sd_bus_error *) {
        return sd_bus_message_append(reply, "s", "");
    }

    static int get_child_at_index(sd_bus_message *call, void *userdata,
                                  sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t wanted = 0;
        int r = sd_bus_message_read(call, "i", &wanted);
        if (r < 0) {
            return r;
        }
        const char *path = sd_bus_message_get_path(call);
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const std::vector<std::size_t> *children = nullptr;
        if (is_root_path(path)) {
            snapshot = current_snapshot(*bridge);
            children = snapshot ? root_children(*snapshot) : nullptr;
        } else {
            const auto index = node_index(*bridge, path, snapshot);
            if (!index) {
                return -ENOENT;
            }
            children = node_children(*snapshot, *index);
        }
        return send_reply(call, [&](sd_bus_message *reply) {
            if (children == nullptr || wanted < 0 ||
                static_cast<std::size_t>(wanted) >= children->size()) {
                return append_null_ref(reply);
            }
            return append_ref(reply, bridge->bus_name_,
                              node_path((*children)[static_cast<std::size_t>(wanted)]));
        });
    }

    static int get_children(sd_bus_message *call, void *userdata,
                            sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        const char *path = sd_bus_message_get_path(call);
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const std::vector<std::size_t> *children = nullptr;
        if (is_root_path(path)) {
            snapshot = current_snapshot(*bridge);
            children = snapshot ? root_children(*snapshot) : nullptr;
        } else {
            const auto index = node_index(*bridge, path, snapshot);
            if (!index) {
                return -ENOENT;
            }
            children = node_children(*snapshot, *index);
        }
        return send_reply(call, [&](sd_bus_message *reply) {
            return append_children(reply, bridge->bus_name_, children);
        });
    }

    static int get_index_in_parent(sd_bus_message *call, void *userdata,
                                   sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        const char *path = sd_bus_message_get_path(call);
        int index = -1;
        if (!is_root_path(path)) {
            std::shared_ptr<const BridgeSnapshot> snapshot;
            const auto node = node_index(*bridge, path, snapshot);
            if (!node) {
                return -ENOENT;
            }
            index = index_in_parent(*snapshot, *node);
        }
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "i", index);
        });
    }

    static int get_relation_set(sd_bus_message *call, void *,
                                sd_bus_error *) {
        return send_reply(call, [](sd_bus_message *reply) {
            return append_empty_relations(reply);
        });
    }

    static int get_role(sd_bus_message *call, void *userdata,
                        sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        const char *path = sd_bus_message_get_path(call);
        std::uint32_t role = kRoleApplication;
        if (!is_root_path(path)) {
            std::shared_ptr<const BridgeSnapshot> snapshot;
            const auto index = node_index(*bridge, path, snapshot);
            if (!index) {
                return -ENOENT;
            }
            role = atspi_role_id(snapshot->nodes[*index].role);
        }
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "u", role);
        });
    }

    static int get_role_name(sd_bus_message *call, void *userdata,
                             sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        const char *path = sd_bus_message_get_path(call);
        std::string name = "application";
        if (!is_root_path(path)) {
            std::shared_ptr<const BridgeSnapshot> snapshot;
            const auto index = node_index(*bridge, path, snapshot);
            if (!index) {
                return -ENOENT;
            }
            name = accessible_role_name(snapshot->nodes[*index].role);
        }
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "s", name.c_str());
        });
    }

    static int get_localized_role_name(sd_bus_message *call, void *userdata,
                                       sd_bus_error *error) {
        return get_role_name(call, userdata, error);
    }

    static int get_state(sd_bus_message *call, void *userdata,
                         sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        const char *path = sd_bus_message_get_path(call);
        std::vector<std::uint32_t> states;
        if (is_root_path(path)) {
            states = root_states();
        } else {
            std::shared_ptr<const BridgeSnapshot> snapshot;
            const auto index = node_index(*bridge, path, snapshot);
            if (!index) {
                return -ENOENT;
            }
            states = node_states(snapshot->nodes[*index]);
        }
        return send_reply(call, [&](sd_bus_message *reply) {
            return append_states(reply, states);
        });
    }

    static int get_attributes(sd_bus_message *call, void *,
                              sd_bus_error *) {
        return send_reply(call, [](sd_bus_message *reply) {
            return append_empty_attributes(reply);
        });
    }

    static int get_application(sd_bus_message *call, void *userdata,
                               sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        return send_reply(call, [&](sd_bus_message *reply) {
            return append_ref(reply, bridge->bus_name_, kRootPath);
        });
    }

    static int get_interfaces(sd_bus_message *call, void *userdata,
                              sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        (void)bridge;
        const bool root = is_root_path(sd_bus_message_get_path(call));
        return send_reply(call, [&](sd_bus_message *reply) {
            if (root) {
                return append_strings(
                    reply, {"org.a11y.atspi.Accessible",
                            "org.a11y.atspi.Application"});
            }
            return append_strings(reply, {"org.a11y.atspi.Accessible"});
        });
    }

    static int get_toolkit_name(sd_bus *, const char *, const char *, const char *,
                                sd_bus_message *reply, void *, sd_bus_error *) {
        return sd_bus_message_append(reply, "s", "libliui");
    }

    static int get_toolkit_version(sd_bus *, const char *, const char *, const char *,
                                   sd_bus_message *reply, void *, sd_bus_error *) {
        return sd_bus_message_append(reply, "s", "1");
    }

    static int get_atspi_version(sd_bus *, const char *, const char *, const char *,
                                 sd_bus_message *reply, void *, sd_bus_error *) {
        return sd_bus_message_append(reply, "s", "2.1");
    }

    static int get_interface_version(sd_bus *, const char *, const char *, const char *,
                                     sd_bus_message *reply, void *, sd_bus_error *) {
        return sd_bus_message_append(reply, "u", 1u);
    }

    static int get_application_id(sd_bus *, const char *, const char *, const char *,
                                  sd_bus_message *reply, void *userdata,
                                  sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        return sd_bus_message_append(reply, "i", bridge->application_id_);
    }

    static int set_application_id(sd_bus *, const char *, const char *, const char *,
                                  sd_bus_message *value, void *userdata,
                                  sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t id = 0;
        const int r = sd_bus_message_read(value, "i", &id);
        if (r < 0) {
            return r;
        }
        bridge->application_id_ = id;
        return 0;
    }

    static int get_locale_method(sd_bus_message *call, void *,
                                 sd_bus_error *) {
        std::uint32_t type = 0;
        (void)sd_bus_message_read(call, "u", &type);
        return send_reply(call, [](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "s", "");
        });
    }

    static int get_application_bus_address(sd_bus_message *call, void *,
                                           sd_bus_error *) {
        return send_reply(call, [](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "s", "");
        });
    }

    static int embedded(sd_bus_message *call, void *, sd_bus_error *) {
        return sd_bus_reply_method_return(call, "");
    }

    static int unembed(sd_bus_message *call, void *, sd_bus_error *) {
        return sd_bus_reply_method_return(call, "");
    }
};

namespace {

const sd_bus_vtable accessible_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("version", "u", AtspiBridgeOps::get_version, 0,
                    0),
    SD_BUS_PROPERTY("Name", "s", AtspiBridgeOps::get_name, 0,
                    0),
    SD_BUS_PROPERTY("Description", "s", AtspiBridgeOps::get_description, 0,
                    0),
    SD_BUS_PROPERTY("Parent", "(so)", AtspiBridgeOps::get_parent, 0,
                    0),
    SD_BUS_PROPERTY("ChildCount", "i", AtspiBridgeOps::get_child_count, 0,
                    0),
    SD_BUS_PROPERTY("Locale", "s", AtspiBridgeOps::get_locale, 0,
                    0),
    SD_BUS_PROPERTY("AccessibleId", "s", AtspiBridgeOps::get_accessible_id, 0,
                    0),
    SD_BUS_PROPERTY("HelpText", "s", AtspiBridgeOps::get_help_text, 0,
                    0),
    SD_BUS_METHOD("GetChildAtIndex", "i", "(so)",
                  AtspiBridgeOps::get_child_at_index, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetChildren", "", "a(so)", AtspiBridgeOps::get_children,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetIndexInParent", "", "i",
                  AtspiBridgeOps::get_index_in_parent, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetRelationSet", "", "a(ua(so))",
                  AtspiBridgeOps::get_relation_set, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetRole", "", "u", AtspiBridgeOps::get_role,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetRoleName", "", "s", AtspiBridgeOps::get_role_name,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetLocalizedRoleName", "", "s",
                  AtspiBridgeOps::get_localized_role_name, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetState", "", "au", AtspiBridgeOps::get_state,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetAttributes", "", "a{ss}",
                  AtspiBridgeOps::get_attributes, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetApplication", "", "(so)",
                  AtspiBridgeOps::get_application, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetInterfaces", "", "as",
                  AtspiBridgeOps::get_interfaces, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

const sd_bus_vtable application_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("ToolkitName", "s", AtspiBridgeOps::get_toolkit_name, 0,
                    0),
    SD_BUS_PROPERTY("Version", "s", AtspiBridgeOps::get_toolkit_version, 0,
                    0),
    SD_BUS_PROPERTY("ToolkitVersion", "s", AtspiBridgeOps::get_toolkit_version, 0,
                    0),
    SD_BUS_PROPERTY("AtspiVersion", "s", AtspiBridgeOps::get_atspi_version, 0,
                    0),
    SD_BUS_PROPERTY("InterfaceVersion", "u",
                    AtspiBridgeOps::get_interface_version, 0,
                    0),
    SD_BUS_WRITABLE_PROPERTY("Id", "i", AtspiBridgeOps::get_application_id,
                             AtspiBridgeOps::set_application_id, 0,
                             SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetLocale", "u", "s", AtspiBridgeOps::get_locale_method,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetApplicationBusAddress", "", "s",
                  AtspiBridgeOps::get_application_bus_address,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

const sd_bus_vtable socket_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Embedded", "s", "", AtspiBridgeOps::embedded,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Unembed", "(so)", "", AtspiBridgeOps::unembed,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

} // namespace

AtspiBridge::AtspiBridge() = default;

AtspiBridge::~AtspiBridge() {
    stop();
}

void AtspiBridge::update(const std::vector<AccessibleNode> &nodes) {
    auto snapshot = std::make_shared<BridgeSnapshot>();
    snapshot->nodes = nodes;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        snapshot->children[nodes[i].parent].push_back(i);
        if (nodes[i].id != 0) {
            snapshot->id_index.try_emplace(nodes[i].id, i);
        }
    }
    std::lock_guard lock(snapshot_mutex_);
    snapshot_ = std::move(snapshot);
}

void AtspiBridge::thread_main(AtspiBridge *bridge) {
    (void)sd_event_loop(bridge->event_);
    bridge->running_ = false;
    bridge->registered_ = false;
}

bool AtspiBridge::start(std::string *error, std::string application_name) {
    if (running_.load()) {
        return true;
    }
    stop();
    auto fail = [&](const std::string &message) {
        if (error != nullptr) {
            *error = message;
        }
        if (wake_fd_ >= 0) {
            ::close(wake_fd_);
            wake_fd_ = -1;
        }
        if (event_ != nullptr) {
            sd_event_unref(event_);
            event_ = nullptr;
        }
        if (bus_ != nullptr) {
            sd_bus_flush_close_unref(bus_);
            bus_ = nullptr;
        }
        bus_name_.clear();
        bus_address_.clear();
        registered_ = false;
        return false;
    };

    sd_bus *session = nullptr;
    int r = sd_bus_open_user(&session);
    if (r < 0) {
        return fail("cannot open session bus");
    }
    sd_bus_error bus_error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    r = sd_bus_call_method(session, "org.a11y.Bus", "/org/a11y/bus",
                           "org.a11y.Bus", "GetAddress", &bus_error, &reply,
                           nullptr);
    if (r < 0) {
        const std::string message =
            bus_error.message != nullptr ? bus_error.message : "org.a11y.Bus.GetAddress failed";
        sd_bus_error_free(&bus_error);
        if (reply != nullptr) {
            sd_bus_message_unref(reply);
        }
        sd_bus_flush_close_unref(session);
        return fail(message);
    }
    const char *address = nullptr;
    r = sd_bus_message_read(reply, "s", &address);
    if (r < 0) {
        sd_bus_error_free(&bus_error);
        sd_bus_message_unref(reply);
        sd_bus_flush_close_unref(session);
        return fail("org.a11y.Bus.GetAddress returned no address");
    }
    bus_address_ = address != nullptr ? address : "";
    sd_bus_message_unref(reply);
    sd_bus_error_free(&bus_error);
    sd_bus_flush_close_unref(session);

    if ((r = sd_bus_new(&bus_)) < 0) {
        return fail("cannot allocate accessibility bus");
    }
    if ((r = sd_bus_set_address(bus_, bus_address_.c_str())) < 0 ||
        (r = sd_bus_set_bus_client(bus_, 1)) < 0 ||
        (r = sd_bus_start(bus_)) < 0) {
        return fail("cannot connect to accessibility bus");
    }
    const char *unique = nullptr;
    if ((r = sd_bus_get_unique_name(bus_, &unique)) < 0 || unique == nullptr) {
        return fail("accessibility bus has no unique name");
    }
    bus_name_ = unique;
    application_name_ = std::move(application_name);
    application_id_ = 0;

    if ((r = sd_bus_add_object_vtable(bus_, nullptr, kRootPath,
                                      "org.a11y.atspi.Accessible",
                                      accessible_vtable, this)) < 0) {
        return fail("cannot export root accessible: " + std::to_string(r));
    }
    if ((r = sd_bus_add_object_vtable(bus_, nullptr, kRootPath,
                                      "org.a11y.atspi.Application",
                                      application_vtable, this)) < 0) {
        return fail("cannot export root application: " + std::to_string(r));
    }
    if ((r = sd_bus_add_object_vtable(bus_, nullptr, kRootPath,
                                      "org.a11y.atspi.Socket",
                                      socket_vtable, this)) < 0) {
        return fail("cannot export root socket: " + std::to_string(r));
    }
    if ((r = sd_bus_add_fallback_vtable(
             bus_, nullptr, kFallbackPrefix, "org.a11y.atspi.Accessible",
             accessible_vtable, &AtspiBridgeOps::find_node, this)) < 0) {
        return fail("cannot export node accessible: " + std::to_string(r));
    }

    if ((r = sd_event_new(&event_)) < 0 ||
        (r = sd_bus_attach_event(bus_, event_, 0)) < 0) {
        return fail("cannot create accessibility event loop");
    }
    wake_fd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (wake_fd_ < 0 ||
        (r = sd_event_add_io(event_, &wake_source_, wake_fd_, EPOLLIN,
                             &AtspiBridgeOps::wake, this)) < 0) {
        return fail("cannot create accessibility wake source");
    }

    sd_bus_message *embed = nullptr;
    if ((r = sd_bus_message_new_method_call(
             bus_, &embed, "org.a11y.atspi.Registry", kRootPath,
             "org.a11y.atspi.Socket", "Embed")) < 0 ||
        (r = sd_bus_message_append(embed, "(so)", bus_name_.c_str(), kRootPath)) < 0 ||
        (r = sd_bus_call_async(bus_, nullptr, embed, &AtspiBridgeOps::embed_reply,
                               this, 0)) < 0) {
        if (embed != nullptr) {
            sd_bus_message_unref(embed);
        }
        return fail("cannot register with AT-SPI registry");
    }
    sd_bus_message_unref(embed);

    running_ = true;
    thread_ = std::thread(&AtspiBridge::thread_main, this);
    return true;
}

void AtspiBridge::stop() {
    if (thread_.joinable()) {
        if (wake_fd_ >= 0) {
            const std::uint64_t one = 1;
            (void)::write(wake_fd_, &one, sizeof(one));
        }
        thread_.join();
    }
    running_ = false;
    registered_ = false;
    wake_source_ = nullptr;
    if (bus_ != nullptr) {
        sd_bus_flush_close_unref(bus_);
        bus_ = nullptr;
    }
    if (event_ != nullptr) {
        sd_event_unref(event_);
        event_ = nullptr;
    }
    if (wake_fd_ >= 0) {
        ::close(wake_fd_);
        wake_fd_ = -1;
    }
}

} // namespace libliui::ui::a11y
