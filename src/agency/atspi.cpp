#include "libliui/agency/atspi.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "libliui/ui/accessibility.h"

namespace {

using Json = nlohmann::json;

constexpr std::uint32_t known_flags =
    LIBLIUI_UI_A11Y_FLAG_FOCUSED | LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE |
    LIBLIUI_UI_A11Y_FLAG_DISABLED | LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
    LIBLIUI_UI_A11Y_FLAG_CHECKED | LIBLIUI_UI_A11Y_FLAG_SELECTED |
    LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC | LIBLIUI_UI_A11Y_FLAG_HAS_TEXT |
    LIBLIUI_UI_A11Y_FLAG_TEXT_EDITABLE | LIBLIUI_UI_A11Y_FLAG_ACTIVE;

std::uint32_t clamp_length(std::size_t size) {
    return static_cast<std::uint32_t>(
        std::min<std::size_t>(size,
                              std::numeric_limits<std::uint32_t>::max()));
}

std::string string_field(const Json &object, const char *key) {
    if (!object.is_object()) {
        return {};
    }
    const auto iterator = object.find(key);
    if (iterator == object.end() || !iterator->is_string()) {
        return {};
    }
    return iterator->get<std::string>();
}

bool bool_field(const Json &object, const char *key) {
    if (!object.is_object()) {
        return false;
    }
    const auto iterator = object.find(key);
    return iterator != object.end() && iterator->is_boolean() &&
           iterator->get<bool>();
}

double number_field(const Json &object, const char *key, double fallback) {
    if (!object.is_object()) {
        return fallback;
    }
    const auto iterator = object.find(key);
    if (iterator == object.end() || !iterator->is_number()) {
        return fallback;
    }
    const double value = iterator->get<double>();
    return std::isfinite(value) ? value : fallback;
}

std::uint32_t map_role(std::string_view role) {
    if (role == "window") {
        return LIBLIUI_UI_A11Y_ROLE_WINDOW;
    }
    if (role == "label") {
        return LIBLIUI_UI_A11Y_ROLE_LABEL;
    }
    if (role == "button") {
        return LIBLIUI_UI_A11Y_ROLE_BUTTON;
    }
    if (role == "link") {
        return LIBLIUI_UI_A11Y_ROLE_LINK;
    }
    if (role == "toggle_button") {
        return LIBLIUI_UI_A11Y_ROLE_TOGGLE_BUTTON;
    }
    if (role == "switch") {
        return LIBLIUI_UI_A11Y_ROLE_SWITCH;
    }
    if (role == "check_box") {
        return LIBLIUI_UI_A11Y_ROLE_CHECK_BOX;
    }
    if (role == "slider") {
        return LIBLIUI_UI_A11Y_ROLE_SLIDER;
    }
    if (role == "text_field" || role == "entry") {
        return LIBLIUI_UI_A11Y_ROLE_TEXT_FIELD;
    }
    if (role == "text_area" || role == "text") {
        return LIBLIUI_UI_A11Y_ROLE_TEXT_AREA;
    }
    if (role == "password_text" || role == "password") {
        return LIBLIUI_UI_A11Y_ROLE_PASSWORD_TEXT;
    }
    if (role == "tab_list") {
        return LIBLIUI_UI_A11Y_ROLE_PAGE_TAB_LIST;
    }
    if (role == "tab") {
        return LIBLIUI_UI_A11Y_ROLE_PAGE_TAB;
    }
    if (role == "radio_button" || role == "radio") {
        return LIBLIUI_UI_A11Y_ROLE_RADIO_BUTTON;
    }
    if (role == "group" || role == "grouping") {
        return LIBLIUI_UI_A11Y_ROLE_GROUPING;
    }
    if (role == "generic") {
        return LIBLIUI_UI_A11Y_ROLE_GENERIC;
    }
    if (role == "scroll_pane") {
        return LIBLIUI_UI_A11Y_ROLE_SCROLL_PANE;
    }
    if (role == "menu") {
        return LIBLIUI_UI_A11Y_ROLE_MENU;
    }
    if (role == "menu_item") {
        return LIBLIUI_UI_A11Y_ROLE_MENU_ITEM;
    }
    if (role == "dialog") {
        return LIBLIUI_UI_A11Y_ROLE_DIALOG;
    }
    if (role == "terminal") {
        return LIBLIUI_UI_A11Y_ROLE_TERMINAL;
    }
    return LIBLIUI_UI_A11Y_ROLE_GENERIC;
}

struct NodeData {
    std::uint64_t id = 0;
    std::uint64_t parent = 0;
    std::uint32_t role = LIBLIUI_UI_A11Y_ROLE_GENERIC;
    std::string name;
    std::string value;
    std::string description;
    libliui_rect rect{};
    std::uint32_t flags = 0;
    std::uint32_t caret = 0;
    std::uint32_t anchor = 0;
    double numeric_value = 0.0;
    double numeric_min = 0.0;
    double numeric_max = 1.0;
    double numeric_increment = 0.01;
    std::string help_text;
    std::vector<std::string> actions;
    std::vector<libliui_rect> text_rects;
};

std::vector<std::string> actions_field(const Json &object) {
    std::vector<std::string> actions;
    if (!object.is_object()) {
        return actions;
    }
    const auto iterator = object.find("actions");
    if (iterator == object.end() || !iterator->is_array()) {
        return actions;
    }
    for (const Json &action : *iterator) {
        if (action.is_string()) {
            actions.push_back(action.get<std::string>());
        }
    }
    return actions;
}

std::vector<Json> snapshot_nodes(const Json &snapshot) {
    std::vector<Json> nodes;
    if (!snapshot.is_object()) {
        return nodes;
    }
    const auto iterator = snapshot.find("nodes");
    if (iterator == snapshot.end() || !iterator->is_array()) {
        return nodes;
    }
    nodes.reserve(iterator->size());
    for (const Json &node : *iterator) {
        if (node.is_object()) {
            nodes.push_back(node);
        }
    }
    return nodes;
}

std::string root_node_id(const std::vector<Json> &nodes) {
    for (const Json &node : nodes) {
        if (string_field(node, "parent").empty()) {
            return string_field(node, "id");
        }
    }
    return {};
}

std::uint64_t clamp_u32(std::uint64_t value) {
    return std::min<std::uint64_t>(
        value, std::numeric_limits<std::uint32_t>::max());
}

std::string choose_action(const std::vector<std::string> &actions) {
    static constexpr std::string_view preferred[] = {"click", "invoke",
                                                      "activate", "toggle"};
    for (const std::string_view candidate : preferred) {
        if (std::ranges::find(actions, std::string(candidate)) !=
            actions.end()) {
            return std::string(candidate);
        }
    }
    return actions.empty() ? std::string() : actions.front();
}

} // namespace

struct libliui_agency_atspi {
    libliui_agency_world *world = nullptr;
    libliui_ui_a11y *bridge = nullptr;
    std::string root_id;
    std::uint64_t next_id = 1;
    std::unordered_map<std::string, std::uint64_t> ids;
    std::unordered_map<std::uint64_t, std::string> reverse_ids;
    std::unordered_map<std::uint64_t, std::vector<std::string>> actions;
    std::unordered_map<std::uint64_t, std::pair<double, double>> numeric_ranges;
};

namespace {

bool has_action(const libliui_agency_atspi *adapter, std::uint64_t id,
                std::string_view action) {
    const auto found = adapter->actions.find(id);
    return found != adapter->actions.end() &&
           std::ranges::find(found->second, std::string(action)) !=
               found->second.end();
}

const std::string *world_node_id(const libliui_agency_atspi *adapter,
                                 std::uint64_t id) {
    const auto found = adapter->reverse_ids.find(id);
    return found == adapter->reverse_ids.end() ? nullptr : &found->second;
}

void LIBLIUI_CALL value_node(void *userdata, std::uint64_t id,
                             double normalized) {
    auto *adapter = static_cast<libliui_agency_atspi *>(userdata);
    if (adapter == nullptr || adapter->world == nullptr ||
        !has_action(adapter, id, "set_value")) {
        return;
    }
    const std::string *node = world_node_id(adapter, id);
    if (node == nullptr || !std::isfinite(normalized)) {
        return;
    }
    double minimum = 0.0;
    double maximum = 1.0;
    if (const auto range = adapter->numeric_ranges.find(id);
        range != adapter->numeric_ranges.end()) {
        minimum = range->second.first;
        maximum = range->second.second;
    }
    const double value =
        minimum + std::clamp(normalized, 0.0, 1.0) * (maximum - minimum);
    const Json args{{"value", value}};
    (void)libliui_agency_world_invoke_action(adapter->world,
                                              node->c_str(), "set_value",
                                              args.dump().c_str(), nullptr);
}

void LIBLIUI_CALL text_selection_node(void *userdata, std::uint64_t id,
                                      std::uint32_t caret,
                                      std::uint32_t anchor) {
    auto *adapter = static_cast<libliui_agency_atspi *>(userdata);
    if (adapter == nullptr || adapter->world == nullptr ||
        !has_action(adapter, id, "set_text_selection")) {
        return;
    }
    const std::string *node = world_node_id(adapter, id);
    if (node == nullptr) {
        return;
    }
    const Json args{{"caret", caret}, {"anchor", anchor}};
    (void)libliui_agency_world_invoke_action(
        adapter->world, node->c_str(), "set_text_selection",
        args.dump().c_str(), nullptr);
}

void LIBLIUI_CALL text_scroll_node(void *userdata, std::uint64_t id,
                                   std::uint32_t start, std::uint32_t end,
                                   std::uint32_t type, std::uint32_t to_point,
                                   std::int32_t x, std::int32_t y) {
    auto *adapter = static_cast<libliui_agency_atspi *>(userdata);
    if (adapter == nullptr || adapter->world == nullptr ||
        !has_action(adapter, id, "scroll")) {
        return;
    }
    const std::string *node = world_node_id(adapter, id);
    if (node == nullptr) {
        return;
    }
    const Json args{{"start", start}, {"end", end}, {"type", type},
                    {"to_point", to_point != 0}, {"x", x}, {"y", y}};
    (void)libliui_agency_world_invoke_action(adapter->world, node->c_str(),
                                              "scroll", args.dump().c_str(),
                                              nullptr);
}

void LIBLIUI_CALL activate_node(void *userdata, std::uint64_t id) {
    auto *adapter = static_cast<libliui_agency_atspi *>(userdata);
    if (adapter == nullptr || adapter->world == nullptr) {
        return;
    }
    const auto node = adapter->reverse_ids.find(id);
    const auto actions = adapter->actions.find(id);
    if (node == adapter->reverse_ids.end() ||
        actions == adapter->actions.end() || actions->second.empty()) {
        return;
    }
    const std::string action = choose_action(actions->second);
    if (action.empty()) {
        return;
    }
    (void)libliui_agency_world_invoke_action(adapter->world, node->second.c_str(),
                                              action.c_str(), "{}", nullptr);
}

void LIBLIUI_CALL action_node(void *userdata, std::uint64_t id,
                              std::uint32_t index, const char *name) {
    auto *adapter = static_cast<libliui_agency_atspi *>(userdata);
    if (adapter == nullptr || adapter->world == nullptr || name == nullptr ||
        name[0] == '\0') {
        return;
    }
    const auto node = adapter->reverse_ids.find(id);
    const auto actions = adapter->actions.find(id);
    if (node == adapter->reverse_ids.end() ||
        actions == adapter->actions.end() ||
        index >= actions->second.size()) {
        return;
    }
    // The bridge reports the explicit action selected by the AT-SPI client;
    // verify it against the snapshot that supplied the action list.
    if (actions->second[index] != name) {
        return;
    }
    (void)libliui_agency_world_invoke_action(
        adapter->world, node->second.c_str(), name, "{}", nullptr);
}

libliui_result sync_impl(libliui_agency_atspi *adapter) {
    char *snapshot_text = nullptr;
    const libliui_result snapshot_result =
        libliui_agency_world_snapshot_json(adapter->world, &snapshot_text);
    if (snapshot_result != LIBLIUI_RESULT_OK) {
        return snapshot_result;
    }
    struct FreeText {
        char *text = nullptr;
        ~FreeText() {
            if (text != nullptr) {
                libliui_agency_string_free(text);
            }
        }
    } free_text{snapshot_text};

    Json snapshot;
    try {
        snapshot = Json::parse(snapshot_text);
    } catch (...) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    const std::vector<Json> nodes = snapshot_nodes(snapshot);
    const std::string root = root_node_id(nodes);
    if (root.empty()) {
        adapter->root_id.clear();
        adapter->ids.clear();
        adapter->reverse_ids.clear();
        adapter->actions.clear();
        adapter->numeric_ranges.clear();
        adapter->next_id = 1;
        return libliui_ui_a11y_update(adapter->bridge, nullptr, 0);
    }

    if (adapter->root_id != root) {
        adapter->root_id = root;
        adapter->ids.clear();
        adapter->reverse_ids.clear();
        adapter->actions.clear();
        adapter->numeric_ranges.clear();
        adapter->next_id = 1;
    }

    std::vector<std::string> node_ids;
    node_ids.reserve(nodes.size());
    for (const Json &node : nodes) {
        std::string id = string_field(node, "id");
        if (id.empty()) {
            continue;
        }
        node_ids.push_back(std::move(id));
    }
    if (!adapter->ids.contains(root)) {
        const std::uint64_t numeric = adapter->next_id++;
        adapter->ids[root] = numeric;
        adapter->reverse_ids[numeric] = root;
    }
    for (const std::string &id : node_ids) {
        if (!adapter->ids.contains(id)) {
            const std::uint64_t numeric = adapter->next_id++;
            adapter->ids[id] = numeric;
            adapter->reverse_ids[numeric] = id;
        }
    }

    std::vector<NodeData> data;
    data.reserve(nodes.size());
    std::unordered_map<std::uint64_t, std::vector<std::string>> next_actions;
    std::unordered_map<std::uint64_t, std::pair<double, double>> next_numeric;
    for (const Json &node : nodes) {
        const std::string id = string_field(node, "id");
        if (id.empty()) {
            continue;
        }
        const auto numeric = adapter->ids.find(id);
        if (numeric == adapter->ids.end()) {
            continue;
        }
        NodeData out;
        out.id = numeric->second;
        out.parent = 0;
        const std::string parent = string_field(node, "parent");
        if (!parent.empty()) {
            const auto parent_id = adapter->ids.find(parent);
            if (parent_id != adapter->ids.end()) {
                out.parent = parent_id->second;
            }
        }
        out.role = static_cast<std::uint32_t>(map_role(
            string_field(node, "role")));
        out.name = string_field(node, "name");
        out.value = string_field(node, "value");
        out.description = string_field(node, "description");
        const auto bounds = node.find("bounds");
        if (bounds != node.end() && bounds->is_array() &&
            bounds->size() == 4) {
            out.rect.x = (*bounds)[0].is_number() ? (*bounds)[0].get<float>()
                                                  : 0.0f;
            out.rect.y = (*bounds)[1].is_number() ? (*bounds)[1].get<float>()
                                                  : 0.0f;
            out.rect.width =
                (*bounds)[2].is_number() ? (*bounds)[2].get<float>() : 0.0f;
            out.rect.height =
                (*bounds)[3].is_number() ? (*bounds)[3].get<float>() : 0.0f;
            if (!std::isfinite(out.rect.x) || !std::isfinite(out.rect.y) ||
                !std::isfinite(out.rect.width) ||
                !std::isfinite(out.rect.height)) {
                out.rect = {};
            }
        }
        const Json state =
            node.contains("state") && node["state"].is_object()
                ? node["state"]
                : Json::object();
        if (bool_field(state, "focused")) {
            out.flags |= LIBLIUI_UI_A11Y_FLAG_FOCUSED;
        }
        if (bool_field(state, "focus_visible") ||
            (!state.contains("focus_visible") &&
             bool_field(state, "focused"))) {
            out.flags |= LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE;
        }
        if (bool_field(state, "active")) {
            out.flags |= LIBLIUI_UI_A11Y_FLAG_ACTIVE;
        }
        if (bool_field(state, "disabled")) {
            out.flags |= LIBLIUI_UI_A11Y_FLAG_DISABLED;
        }
        if (bool_field(state, "focusable")) {
            out.flags |= LIBLIUI_UI_A11Y_FLAG_FOCUSABLE;
        }
        if (bool_field(state, "checked")) {
            out.flags |= LIBLIUI_UI_A11Y_FLAG_CHECKED;
        }
        if (bool_field(state, "selected")) {
            out.flags |= LIBLIUI_UI_A11Y_FLAG_SELECTED;
        }
        const auto numeric_json = node.find("numeric");
        if (numeric_json != node.end() && numeric_json->is_object()) {
            const double value = number_field(*numeric_json, "value", 0.0);
            const double minimum = number_field(*numeric_json, "min", 0.0);
            const double maximum = number_field(*numeric_json, "max", 1.0);
            const double increment =
                number_field(*numeric_json, "increment", 0.01);
            if (std::isfinite(value) && std::isfinite(minimum) &&
                std::isfinite(maximum) && std::isfinite(increment) &&
                minimum <= maximum && increment >= 0.0) {
                out.flags |= LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC;
                out.numeric_value = value;
                out.numeric_min = minimum;
                out.numeric_max = maximum;
                out.numeric_increment = increment;
                next_numeric[out.id] = {minimum, maximum};
            }
        }
        out.help_text = string_field(node, "help_text");
        const auto text = node.find("text");
        if (text != node.end() && text->is_object()) {
            out.flags |= LIBLIUI_UI_A11Y_FLAG_HAS_TEXT;
            if (bool_field(*text, "editable")) {
                out.flags |= LIBLIUI_UI_A11Y_FLAG_TEXT_EDITABLE;
            }
            const Json &caret_json = *text;
            out.caret = static_cast<std::uint32_t>(
                clamp_u32(static_cast<std::uint64_t>(
                    number_field(caret_json, "caret", 0.0))));
            out.anchor = static_cast<std::uint32_t>(
                clamp_u32(static_cast<std::uint64_t>(
                    number_field(caret_json, "anchor", 0.0))));
            const auto rects = text->find("rects");
            if (rects != text->end() && rects->is_array()) {
                out.text_rects.reserve(rects->size());
                for (const Json &rect : *rects) {
                    if (!rect.is_array() || rect.size() != 4 ||
                        !rect[0].is_number() || !rect[1].is_number() ||
                        !rect[2].is_number() || !rect[3].is_number()) {
                        continue;
                    }
                    const double x = rect[0].get<double>();
                    const double y = rect[1].get<double>();
                    const double width = rect[2].get<double>();
                    const double height = rect[3].get<double>();
                    if (!std::isfinite(x) || !std::isfinite(y) ||
                        !std::isfinite(width) || !std::isfinite(height) ||
                        width < 0.0 || height < 0.0) {
                        continue;
                    }
                    out.text_rects.push_back(libliui_rect{
                        static_cast<float>(x), static_cast<float>(y),
                        static_cast<float>(width),
                        static_cast<float>(height)});
                }
            }
        }
        out.flags &= known_flags;
        out.actions = actions_field(node);
        next_actions[out.id] = out.actions;
        data.push_back(std::move(out));
    }

    std::vector<libliui_ui_a11y_node> public_nodes;
    public_nodes.reserve(data.size());
    std::vector<std::vector<const char *>> action_pointers;
    action_pointers.reserve(data.size());
    for (const NodeData &node : data) {
        libliui_ui_a11y_node out{};
        out.struct_size = sizeof(out);
        out.id = node.id;
        out.parent = node.parent;
        out.role = node.role;
        out.name = node.name.empty() ? nullptr : node.name.c_str();
        out.name_length = clamp_length(node.name.size());
        out.value = node.value.empty() ? nullptr : node.value.c_str();
        out.value_length = clamp_length(node.value.size());
        out.description =
            node.description.empty() ? nullptr : node.description.c_str();
        out.description_length = clamp_length(node.description.size());
        out.rect = node.rect;
        out.flags = node.flags;
        out.numeric_value = node.numeric_value;
        out.numeric_min = node.numeric_min;
        out.numeric_max = node.numeric_max;
        out.numeric_increment = node.numeric_increment;
        out.help_text =
            node.help_text.empty() ? nullptr : node.help_text.c_str();
        out.help_text_length = clamp_length(node.help_text.size());
        out.text_caret = node.caret;
        out.text_anchor = node.anchor;
        out.text_rect_count =
            clamp_length(node.text_rects.size());
        out.text_rects = node.text_rects.empty()
                             ? nullptr
                             : node.text_rects.data();
        std::vector<const char *> pointers;
        pointers.reserve(node.actions.size());
        for (const std::string &action : node.actions) {
            pointers.push_back(action.c_str());
        }
        out.action_count = clamp_length(pointers.size());
        action_pointers.push_back(std::move(pointers));
        out.actions = action_pointers.back().empty()
                          ? nullptr
                          : action_pointers.back().data();
        public_nodes.push_back(out);
    }
    const libliui_result update = libliui_ui_a11y_update(
        adapter->bridge, public_nodes.data(),
        static_cast<std::uint32_t>(public_nodes.size()));
    if (update == LIBLIUI_RESULT_OK) {
        adapter->actions = std::move(next_actions);
        adapter->numeric_ranges = std::move(next_numeric);
    }
    return update;
}

} // namespace

extern "C" libliui_result
libliui_agency_atspi_create(libliui_agency_world *world,
                            const libliui_agency_atspi_desc *desc,
                            libliui_agency_atspi **out_adapter) {
    if (out_adapter == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_adapter = nullptr;
    if (world == nullptr ||
        (desc != nullptr && desc->struct_size < sizeof(*desc))) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        libliui_ui_a11y_desc bridge_desc{};
        bridge_desc.struct_size = sizeof(bridge_desc);
        const char *name = desc != nullptr ? desc->application_name : nullptr;
        bridge_desc.application_name = name;
        bridge_desc.application_name_length =
            name == nullptr
                ? 0u
                : static_cast<std::uint32_t>(
                      std::char_traits<char>::length(name));
        libliui_ui_a11y *bridge = nullptr;
        const libliui_result bridge_result =
            libliui_ui_a11y_create(&bridge_desc, &bridge);
        if (bridge_result != LIBLIUI_RESULT_OK) {
            return bridge_result;
        }
        std::unique_ptr<libliui_ui_a11y, decltype(&libliui_ui_a11y_destroy)>
            bridge_guard{bridge, &libliui_ui_a11y_destroy};
        auto adapter = std::make_unique<libliui_agency_atspi>();
        adapter->world = world;
        adapter->bridge = bridge_guard.get();
        *out_adapter = adapter.release();
        bridge_guard.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_agency_atspi_destroy(libliui_agency_atspi *adapter) {
    if (adapter == nullptr) {
        return;
    }
    if (adapter->bridge != nullptr) {
        libliui_ui_a11y_stop(adapter->bridge);
        libliui_ui_a11y_destroy(adapter->bridge);
    }
    delete adapter;
}

extern "C" libliui_result
libliui_agency_atspi_start(libliui_agency_atspi *adapter) {
    if (adapter == nullptr || adapter->bridge == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui_result start = libliui_ui_a11y_start(adapter->bridge);
    if (start != LIBLIUI_RESULT_OK) {
        return start;
    }
    try {
        const libliui_result sync = sync_impl(adapter);
        if (sync != LIBLIUI_RESULT_OK) {
            libliui_ui_a11y_stop(adapter->bridge);
            return sync;
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        libliui_ui_a11y_stop(adapter->bridge);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        libliui_ui_a11y_stop(adapter->bridge);
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_agency_atspi_stop(libliui_agency_atspi *adapter) {
    if (adapter != nullptr && adapter->bridge != nullptr) {
        libliui_ui_a11y_stop(adapter->bridge);
    }
}

extern "C" libliui_result
libliui_agency_atspi_sync(libliui_agency_atspi *adapter) {
    if (adapter == nullptr || adapter->world == nullptr ||
        adapter->bridge == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        return sync_impl(adapter);
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_agency_atspi_process(libliui_agency_atspi *adapter) {
    if (adapter == nullptr || adapter->bridge == nullptr) {
        return;
    }
    libliui_ui_a11y_take_value_requests(adapter->bridge, value_node, adapter);
    libliui_ui_a11y_take_text_selection_requests(
        adapter->bridge, text_selection_node, adapter);
    libliui_ui_a11y_take_text_scroll_requests(
        adapter->bridge, text_scroll_node, adapter);
    libliui_ui_a11y_take_action_requests(adapter->bridge, action_node,
                                         adapter);
    libliui_ui_a11y_take_activation_requests(adapter->bridge, activate_node,
                                             adapter);
}

extern "C" libliui_result libliui_agency_atspi_announce(
    libliui_agency_atspi *adapter, const char *node_id, const char *message,
    std::uint32_t message_length, std::uint32_t priority) {
    if (adapter == nullptr || adapter->bridge == nullptr ||
        message == nullptr || message_length == 0 ||
        (priority != LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_POLITE &&
         priority != LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_ASSERTIVE)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::uint64_t numeric = 0;
    if (node_id != nullptr && node_id[0] != '\0') {
        const auto found = adapter->ids.find(node_id);
        if (found == adapter->ids.end()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        numeric = found->second;
    }
    return libliui_ui_a11y_announce(
        adapter->bridge, numeric, message, message_length, priority);
}
