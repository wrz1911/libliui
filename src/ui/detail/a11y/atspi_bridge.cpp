#include "a11y/atspi_bridge.hpp"

#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>

#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <charconv>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/utf8.hpp"

namespace libliui::ui::a11y {

namespace {

constexpr const char *kAccessiblePrefix = "/org/a11y/atspi/accessible/";
// sd_bus_add_fallback_vtable() takes an object-path prefix, which must not
// contain a trailing slash.
constexpr const char *kFallbackPrefix = "/org/a11y/atspi/accessible";
constexpr const char *kRootPath = "/org/a11y/atspi/accessible/root";
constexpr const char *kNullPath = "/org/a11y/atspi/null";
constexpr const char *kCachePath = "/org/a11y/atspi/cache";

constexpr std::uint32_t kStateChecked = 4;
constexpr std::uint32_t kStateActive = 1;
constexpr std::uint32_t kStateEditable = 7;
constexpr std::uint32_t kStateEnabled = 8;
constexpr std::uint32_t kStateFocusable = 11;
constexpr std::uint32_t kStateFocused = 12;
constexpr std::uint32_t kStateSelectable = 22;
constexpr std::uint32_t kStateSelected = 23;
constexpr std::uint32_t kStateSensitive = 24;
constexpr std::uint32_t kStateShowing = 25;

constexpr std::size_t kMaxAnnouncementBytes = 4096;

std::uint64_t monotonic_ms() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

bool valid_announcement_utf8(std::string_view text) {
    std::size_t at = 0;
    while (at < text.size()) {
        const auto lead = static_cast<unsigned char>(text[at]);
        std::size_t length = 0;
        std::uint32_t cp = 0;
        if (lead < 0x80) {
            length = 1;
            cp = lead;
        } else if (lead >= 0xC2 && lead <= 0xDF) {
            length = 2;
            cp = lead & 0x1Fu;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            length = 3;
            cp = lead & 0x0Fu;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            length = 4;
            cp = lead & 0x07u;
        } else {
            return false;
        }
        if (at + length > text.size()) {
            return false;
        }
        for (std::size_t i = 1; i < length; ++i) {
            const auto byte = static_cast<unsigned char>(text[at + i]);
            if ((byte & 0xC0u) != 0x80u) {
                return false;
            }
            cp = (cp << 6) | (byte & 0x3Fu);
        }
        if ((length == 2 && cp < 0x80) ||
            (length == 3 &&
             (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) ||
            (length == 4 && (cp < 0x10000 || cp > 0x10FFFF))) {
            return false;
        }
        at += length;
    }
    return true;
}
constexpr std::uint32_t kStateVisible = 30;
constexpr std::uint32_t kStateCheckable = 41;
constexpr std::uint32_t kCoordTypeParent = 2;

const char *state_name(std::uint32_t state) {
    switch (state) {
        case kStateChecked:
            return "checked";
        case kStateActive:
            return "active";
        case kStateEditable:
            return "editable";
        case kStateEnabled:
            return "enabled";
        case kStateFocusable:
            return "focusable";
        case kStateFocused:
            return "focused";
        case kStateSelectable:
            return "selectable";
        case kStateSelected:
            return "selected";
        case kStateSensitive:
            return "sensitive";
        case kStateShowing:
            return "showing";
        case kStateVisible:
            return "visible";
        case kStateCheckable:
            return "checkable";
        default:
            return nullptr;
    }
}

bool is_root_path(std::string_view path) {
    return path == kRootPath;
}

std::string hex_u64(std::uint64_t value) {
    char buffer[17];
    const auto [ptr, error] = std::to_chars(buffer, buffer + sizeof(buffer), value, 16);
    (void)error;
    return std::string(buffer, ptr);
}

std::string stable_node_key(const AccessibleNode &node) {
    if (node.id != 0) {
        return "i" + hex_u64(node.id);
    }
    std::string material;
    material += std::to_string(static_cast<unsigned>(node.role));
    material.push_back('\0');
    material += std::to_string(node.parent);
    material.push_back('\0');
    material += node.name;
    material.push_back('\0');
    material += node.value;
    const std::uint64_t hash =
        static_cast<std::uint64_t>(std::hash<std::string>{}(material));
    return "l" + hex_u64(hash);
}

std::string node_path_from_key(const std::string &key) {
    return std::string(kAccessiblePrefix) + key;
}

std::uint32_t atspi_role_id(AccessibleRole role) {
    // Values from at-spi2-core's append-only AtspiRole enum.
    switch (role) {
        case AccessibleRole::window:
            return 69; // ATSPI_ROLE_WINDOW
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
        case AccessibleRole::terminal:
            return 60; // ATSPI_ROLE_TERMINAL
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
    if (node.active) {
        add_state(states, kStateActive);
    }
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
                    const std::vector<std::size_t> *children,
                    const std::vector<std::string> *paths) {
    int r = sd_bus_message_open_container(message, 'a', "(so)");
    if (r < 0) {
        return r;
    }
    if (children != nullptr && paths != nullptr) {
        for (const std::size_t index : *children) {
            r = append_ref(message, bus_name, (*paths)[index]);
            if (r < 0) {
                return r;
            }
        }
    }
    return sd_bus_message_close_container(message);
}

int append_states(sd_bus_message *message, const std::vector<std::uint32_t> &states) {
    // AT-SPI encodes the state set as two 32-bit words, not a list of state ids.
    std::uint32_t words[2] = {0, 0};
    for (const std::uint32_t state : states) {
        if (state < 64) {
            words[state / 32] |= 1u << (state % 32);
        }
    }
    int r = sd_bus_message_open_container(message, 'a', "u");
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_append(message, "u", words[0]);
    if (r >= 0) {
        r = sd_bus_message_append(message, "u", words[1]);
    }
    return r >= 0 ? sd_bus_message_close_container(message) : r;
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

int append_cache_item(sd_bus_message *message, const BridgeSnapshot &snapshot,
                      std::size_t index, const std::string &bus_name);

int emit_event(sd_bus *bus, const std::string &bus_name, const BridgeEvent &event) {
    if (event.kind == BridgeEvent::Kind::cache_added ||
        event.kind == BridgeEvent::Kind::cache_removed ||
        event.kind == BridgeEvent::Kind::cache_ready) {
        const char *member = event.kind == BridgeEvent::Kind::cache_added
                                 ? "AddAccessible"
                                 : event.kind == BridgeEvent::Kind::cache_removed
                                       ? "RemoveAccessible"
                                       : "Ready";
        sd_bus_message *message = nullptr;
        int r = sd_bus_message_new_signal(
            bus, &message, kCachePath, "org.a11y.atspi.Cache", member);
        if (r < 0) {
            return r;
        }
        if (event.kind == BridgeEvent::Kind::cache_added) {
            if (!event.cache_snapshot) {
                sd_bus_message_unref(message);
                return -EINVAL;
            }
            r = append_cache_item(message, *event.cache_snapshot,
                                  event.cache_index, bus_name);
        } else if (event.kind == BridgeEvent::Kind::cache_removed) {
            r = append_ref(message, bus_name, event.path);
        }
        if (r >= 0) {
            r = sd_bus_send(bus, message, nullptr);
        }
        sd_bus_message_unref(message);
        return r;
    }
    const char *interface = nullptr;
    const char *member = nullptr;
    switch (event.kind) {
        case BridgeEvent::Kind::focus:
            interface = "org.a11y.atspi.Event.Focus";
            member = "Focus";
            break;
        case BridgeEvent::Kind::state_changed:
            interface = "org.a11y.atspi.Event.Object";
            member = "StateChanged";
            break;
        case BridgeEvent::Kind::children_changed:
            interface = "org.a11y.atspi.Event.Object";
            member = "ChildrenChanged";
            break;
        case BridgeEvent::Kind::property_changed:
            interface = "org.a11y.atspi.Event.Object";
            member = "PropertyChange";
            break;
        case BridgeEvent::Kind::announcement:
            interface = "org.a11y.atspi.Event.Object";
            member = "Announcement";
            break;
        default:
            return -EINVAL;
    }
    sd_bus_message *message = nullptr;
    int r = sd_bus_message_new_signal(bus, &message, event.path.c_str(), interface,
                                      member);
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_append(message, "sii", event.minor.c_str(), event.detail1,
                              event.detail2);
    if (r >= 0) {
        switch (event.kind) {
            case BridgeEvent::Kind::children_changed:
                r = sd_bus_message_append(message, "v", "(so)", bus_name.c_str(),
                                          event.child_path.c_str());
                break;
            case BridgeEvent::Kind::property_changed:
                if (event.minor == "accessible-name" ||
                    event.minor == "accessible-description" ||
                    event.minor == "accessible-help-text") {
                    r = sd_bus_message_append(message, "v", "s",
                                              event.text_value.c_str());
                } else if (event.minor == "accessible-role") {
                    r = sd_bus_message_append(message, "v", "u", event.uint_value);
                } else if (event.minor == "accessible-parent") {
                    r = sd_bus_message_append(message, "v", "(so)",
                                              bus_name.c_str(),
                                              event.child_path.c_str());
                } else if (event.minor == "accessible-value") {
                    r = sd_bus_message_append(message, "v", "d",
                                              event.double_value);
                } else {
                    r = sd_bus_message_append(message, "v", "i", 0);
                }
                break;
            case BridgeEvent::Kind::focus:
            case BridgeEvent::Kind::state_changed:
                r = sd_bus_message_append(message, "v", "i", 0);
                break;
            case BridgeEvent::Kind::announcement:
                r = sd_bus_message_append(message, "v", "s",
                                          event.text_value.c_str());
                break;
            default:
                r = -EINVAL;
                break;
        }
    }
    if (r >= 0) {
        r = sd_bus_message_open_container(message, 'a', "{sv}");
    }
    if (r >= 0) {
        r = sd_bus_message_close_container(message);
    }
    if (r >= 0) {
        r = sd_bus_send(bus, message, nullptr);
    }
    sd_bus_message_unref(message);
    return r;
}

} // namespace

struct BridgeSnapshot {
    std::vector<AccessibleNode> nodes;
    std::vector<std::string> paths;
    std::unordered_map<std::uint64_t, std::vector<std::size_t>> children;
    std::unordered_map<std::uint64_t, std::size_t> id_index;
    std::unordered_map<std::string, std::size_t> path_index;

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

std::string parent_path(const BridgeSnapshot &snapshot, std::size_t index) {
    const auto parent = parent_index(snapshot, index);
    return parent ? snapshot.paths[*parent] : std::string(kRootPath);
}

struct IntRect {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
};

IntRect rounded_rect(const Rect &rect) {
    return {
        .x = static_cast<std::int32_t>(std::lround(rect.x)),
        .y = static_cast<std::int32_t>(std::lround(rect.y)),
        .width = static_cast<std::int32_t>(std::lround(rect.w)),
        .height = static_cast<std::int32_t>(std::lround(rect.h)),
    };
}

std::pair<std::int32_t, std::int32_t> parent_origin(const BridgeSnapshot &snapshot,
                                                    std::size_t index) {
    const auto parent = parent_index(snapshot, index);
    if (!parent) {
        return {0, 0};
    }
    const IntRect rect = rounded_rect(snapshot.nodes[*parent].rect);
    return {rect.x, rect.y};
}

IntRect component_rect(const BridgeSnapshot &snapshot, std::size_t index,
                       std::uint32_t coord_type) {
    IntRect rect = rounded_rect(snapshot.nodes[index].rect);
    if (coord_type == kCoordTypeParent) {
        const auto origin = parent_origin(snapshot, index);
        rect.x -= origin.first;
        rect.y -= origin.second;
    }
    return rect;
}

IntRect rect_for_coord(const BridgeSnapshot &snapshot, std::size_t index,
                       const Rect &source, std::uint32_t coord_type) {
    IntRect rect = rounded_rect(source);
    if (coord_type == kCoordTypeParent) {
        const auto origin = parent_origin(snapshot, index);
        rect.x -= origin.first;
        rect.y -= origin.second;
    }
    return rect;
}

std::pair<std::int32_t, std::int32_t> point_in_window(
    const BridgeSnapshot &snapshot, std::size_t index, std::int32_t x, std::int32_t y,
    std::uint32_t coord_type) {
    if (coord_type == kCoordTypeParent) {
        const auto origin = parent_origin(snapshot, index);
        return {x + origin.first, y + origin.second};
    }
    return {x, y};
}

std::string_view accessible_text(const AccessibleNode &node) {
    if (node.role == AccessibleRole::label) {
        return node.value.empty() ? std::string_view{node.name}
                                  : std::string_view{node.value};
    }
    return node.value;
}

const std::vector<Rect> *node_text_rects(const AccessibleNode &node) {
    if (node.text_rects.empty() ||
        node.text_rects.size() != utf8::count(accessible_text(node))) {
        return nullptr;
    }
    return &node.text_rects;
}

struct TextCodePoints {
    std::vector<char32_t> cps;
    std::vector<std::size_t> bytes;
};

TextCodePoints decode_text(std::string_view text) {
    TextCodePoints decoded;
    std::size_t at = 0;
    while (at < text.size()) {
        decoded.bytes.push_back(at);
        decoded.cps.push_back(utf8::decode(text, at));
    }
    decoded.bytes.push_back(text.size());
    return decoded;
}

std::size_t cp_for_byte(const TextCodePoints &text, std::size_t byte) {
    if (text.cps.empty()) {
        return 0;
    }
    const auto it =
        std::upper_bound(text.bytes.begin(), text.bytes.end(), byte);
    const std::size_t index =
        static_cast<std::size_t>(std::distance(text.bytes.begin(), it));
    return index > 0 ? index - 1 : 0;
}

std::size_t byte_for_cp(const TextCodePoints &text, std::size_t cp) {
    return text.bytes[std::min(cp, text.cps.size())];
}

std::string text_between(std::string_view source, const TextCodePoints &text,
                         std::size_t first, std::size_t last) {
    first = std::min(first, text.cps.size());
    last = std::min(last, text.cps.size());
    if (first >= last) {
        return {};
    }
    return std::string(source.substr(byte_for_cp(text, first),
                                     byte_for_cp(text, last) -
                                         byte_for_cp(text, first)));
}

bool is_space_cp(char32_t cp) {
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' ||
           cp == '\f' || cp == '\v' || cp == 0x00A0 || cp == 0x3000 ||
           (cp >= 0x2000 && cp <= 0x200B);
}

bool is_word_cp(char32_t cp) {
    if (cp < 0x80) {
        return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
               (cp >= '0' && cp <= '9') || cp == '_';
    }
    if (is_space_cp(cp)) {
        return false;
    }
    if ((cp >= 0x2000 && cp <= 0x206F) ||
        (cp >= 0x3000 && cp <= 0x303F) ||
        (cp >= 0xFF00 && cp <= 0xFF0F)) {
        return false;
    }
    return true;
}

bool is_sentence_end_cp(char32_t cp) {
    return cp == '.' || cp == '!' || cp == '?' || cp == '\n' ||
           cp == 0x3002 || cp == 0xFF01 || cp == 0xFF1F;
}

std::vector<std::size_t> text_unit_starts(const std::vector<char32_t> &cps,
                                          std::uint32_t granularity) {
    std::vector<std::size_t> starts;
    if (cps.empty()) {
        return starts;
    }
    starts.push_back(0);
    if (granularity == 1) {
        for (std::size_t i = 1; i < cps.size(); ++i) {
            if (is_word_cp(cps[i]) && !is_word_cp(cps[i - 1])) {
                starts.push_back(i);
            }
        }
    } else if (granularity == 2) {
        for (std::size_t i = 0; i < cps.size(); ++i) {
            if (!is_sentence_end_cp(cps[i])) {
                continue;
            }
            std::size_t next = i + 1;
            while (next < cps.size() &&
                   (is_space_cp(cps[next]) || is_sentence_end_cp(cps[next]))) {
                ++next;
            }
            if (next < cps.size()) {
                starts.push_back(next);
            }
            i = next > 0 ? next - 1 : i;
        }
    } else if (granularity == 3 || granularity == 4) {
        for (std::size_t i = 0; i + 1 < cps.size(); ++i) {
            if (cps[i] == '\n') {
                starts.push_back(i + 1);
            }
        }
    }
    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    return starts;
}

struct TextUnit {
    std::size_t start = 0;
    std::size_t end = 0;
};

TextUnit text_unit_for_offset(const TextCodePoints &text,
                              const std::vector<std::size_t> &starts,
                              std::size_t offset) {
    if (text.cps.empty()) {
        return {};
    }
    if (starts.empty()) {
        return {0, text.cps.size()};
    }
    offset = std::min(offset, text.cps.size());
    const auto it =
        std::upper_bound(starts.begin(), starts.end(), offset);
    const std::size_t index =
        it == starts.begin()
            ? 0
            : static_cast<std::size_t>(it - starts.begin() - 1);
    return {starts[index],
            index + 1 < starts.size() ? starts[index + 1] : text.cps.size()};
}

bool text_boundary_granularity(std::uint32_t type, std::uint32_t &granularity) {
    switch (type) {
        case 0:
            granularity = 0;
            return true;
        case 1:
        case 2:
            granularity = 1;
            return true;
        case 3:
        case 4:
            granularity = 2;
            return true;
        case 5:
        case 6:
            granularity = 3;
            return true;
        default:
            return false;
    }
}

std::uint32_t component_layer(AccessibleRole role) {
    switch (role) {
        case AccessibleRole::window:
        case AccessibleRole::dialog:
            return 7; // ATSPI_LAYER_WINDOW
        case AccessibleRole::menu:
            return 5; // ATSPI_LAYER_POPUP
        case AccessibleRole::scroll_pane:
            return 2; // ATSPI_LAYER_CANVAS
        default:
            return 3; // ATSPI_LAYER_WIDGET
    }
}

const char *fallback_action_name(const AccessibleNode &node) {
    if (node.id == 0) {
        return nullptr;
    }
    switch (node.role) {
        case AccessibleRole::toggle_button:
        case AccessibleRole::check_box:
        case AccessibleRole::switch_control:
            return "toggle";
        case AccessibleRole::button:
        case AccessibleRole::link:
        case AccessibleRole::radio_button:
        case AccessibleRole::page_tab:
        case AccessibleRole::menu_item:
            return "click";
        default:
            return nullptr;
    }
}

const char *fallback_action_label(const AccessibleNode &node) {
    if (fallback_action_name(node) == nullptr) {
        return "";
    }
    return node.role == AccessibleRole::toggle_button ||
                   node.role == AccessibleRole::check_box ||
                   node.role == AccessibleRole::switch_control
               ? "Toggle"
               : "Click";
}

std::uint32_t action_count(const AccessibleNode &node) {
    if (!node.actions.empty()) {
        return static_cast<std::uint32_t>(std::min<std::size_t>(
            node.actions.size(), std::numeric_limits<std::uint32_t>::max()));
    }
    return fallback_action_name(node) == nullptr ? 0u : 1u;
}

std::string_view action_name_at(const AccessibleNode &node,
                                std::size_t index) {
    if (!node.actions.empty()) {
        return index < node.actions.size() ? node.actions[index]
                                           : std::string_view{};
    }
    const char *name = fallback_action_name(node);
    return index == 0 && name != nullptr ? name : "";
}

std::string_view action_label_at(const AccessibleNode &node,
                                 std::size_t index) {
    if (!node.actions.empty()) {
        return action_name_at(node, index);
    }
    return index == 0 ? fallback_action_label(node) : "";
}

int append_node_interfaces(sd_bus_message *message,
                           const AccessibleNode &node) {
    int r = sd_bus_message_open_container(message, 'a', "s");
    if (r < 0) {
        return r;
    }
    r = sd_bus_message_append(message, "s", "org.a11y.atspi.Accessible");
    if (r >= 0) {
        r = sd_bus_message_append(message, "s", "org.a11y.atspi.Component");
    }
    if (r >= 0 && node.has_numeric) {
        r = sd_bus_message_append(message, "s", "org.a11y.atspi.Value");
    }
    if (r >= 0 && node.has_text) {
        r = sd_bus_message_append(message, "s", "org.a11y.atspi.Text");
    }
    if (r >= 0 && action_count(node) > 0) {
        r = sd_bus_message_append(message, "s", "org.a11y.atspi.Action");
    }
    return r >= 0 ? sd_bus_message_close_container(message) : r;
}

int append_cache_item(sd_bus_message *message, const BridgeSnapshot &snapshot,
                      std::size_t index, const std::string &bus_name) {
    const AccessibleNode &node = snapshot.nodes[index];
    int r = sd_bus_message_open_container(message, 'r',
                                          "(so)(so)(so)iiassusau");
    if (r < 0) {
        return r;
    }
    r = append_ref(message, bus_name, snapshot.paths[index]);
    if (r >= 0) {
        r = append_ref(message, bus_name, kRootPath);
    }
    if (r >= 0) {
        r = append_ref(message, bus_name, parent_path(snapshot, index));
    }
    const std::int32_t parent_index =
        static_cast<std::int32_t>(index_in_parent(snapshot, index));
    const std::vector<std::size_t> *children = node_children(snapshot, index);
    const std::int32_t child_count =
        children != nullptr ? static_cast<std::int32_t>(children->size()) : 0;
    if (r >= 0) {
        r = sd_bus_message_append(message, "ii", parent_index, child_count);
    }
    if (r >= 0) {
        r = append_node_interfaces(message, node);
    }
    if (r >= 0) {
        r = sd_bus_message_append(message, "su", node.name.c_str(),
                                  atspi_role_id(node.role));
    }
    if (r >= 0) {
        r = sd_bus_message_append(message, "s", node.description.c_str());
    }
    if (r >= 0) {
        r = append_states(message, node_states(node));
    }
    return r >= 0 ? sd_bus_message_close_container(message) : r;
}

std::optional<std::size_t> descendant_at_point(const BridgeSnapshot &snapshot,
                                               std::size_t index, float x, float y) {
    struct Candidate {
        std::size_t index;
        int depth;
    };
    std::vector<Candidate> stack;
    if (const auto *children = node_children(snapshot, index)) {
        for (const std::size_t child : *children) {
            stack.push_back({child, 1});
        }
    }
    std::optional<std::size_t> best;
    int best_depth = 0;
    float best_area = 0.0f;
    while (!stack.empty()) {
        const Candidate candidate = stack.back();
        stack.pop_back();
        const AccessibleNode &node = snapshot.nodes[candidate.index];
        const bool inside = node.rect.w > 0.0f && node.rect.h > 0.0f &&
                            x >= node.rect.x && x < node.rect.x + node.rect.w &&
                            y >= node.rect.y && y < node.rect.y + node.rect.h;
        const float area = node.rect.w * node.rect.h;
        if (inside && (!best || candidate.depth > best_depth ||
                       (candidate.depth == best_depth && area < best_area))) {
            best = candidate.index;
            best_depth = candidate.depth;
            best_area = area;
        }
        if (const auto *children = node_children(snapshot, candidate.index)) {
            for (const std::size_t child : *children) {
                stack.push_back({child, candidate.depth + 1});
            }
        }
    }
    return best;
}

bool contains_path(const std::vector<std::string> &paths, const std::string &path) {
    return std::find(paths.begin(), paths.end(), path) != paths.end();
}

void collect_child_paths(
    const BridgeSnapshot &snapshot,
    std::unordered_map<std::string, std::vector<std::string>> &out) {
    std::vector<std::string> root;
    if (const auto *children = root_children(snapshot)) {
        root.reserve(children->size());
        for (const std::size_t index : *children) {
            root.push_back(snapshot.paths[index]);
        }
    }
    out.emplace(kRootPath, std::move(root));
    for (std::size_t i = 0; i < snapshot.nodes.size(); ++i) {
        std::vector<std::string> children;
        if (const auto *list = node_children(snapshot, i)) {
            children.reserve(list->size());
            for (const std::size_t index : *list) {
                children.push_back(snapshot.paths[index]);
            }
        }
        out[snapshot.paths[i]] = std::move(children);
    }
}

// Diff two snapshots into AT-SPI event descriptions. Paths are stable node
// identities, so membership, state and focus changes can be compared directly.
std::vector<BridgeEvent> make_events(const BridgeSnapshot &old_snapshot,
                                     const BridgeSnapshot &new_snapshot) {
    std::vector<BridgeEvent> events;

    std::unordered_map<std::string, std::vector<std::string>> old_children;
    std::unordered_map<std::string, std::vector<std::string>> new_children;
    collect_child_paths(old_snapshot, old_children);
    collect_child_paths(new_snapshot, new_children);
    for (const auto &[parent, old_children_paths] : old_children) {
        const auto it = new_children.find(parent);
        if (it == new_children.end()) {
            continue;
        }
        const auto &new_children_paths = it->second;
        if (old_children_paths == new_children_paths) {
            continue;
        }
        for (std::size_t i = old_children_paths.size(); i > 0; --i) {
            const std::size_t position = i - 1;
            if (!contains_path(new_children_paths, old_children_paths[position])) {
                BridgeEvent event;
                event.kind = BridgeEvent::Kind::children_changed;
                event.path = parent;
                event.minor = "remove";
                event.detail1 = static_cast<std::int32_t>(position);
                event.child_path = old_children_paths[position];
                events.push_back(std::move(event));
            }
        }
        for (std::size_t i = 0; i < new_children_paths.size(); ++i) {
            if (!contains_path(old_children_paths, new_children_paths[i])) {
                BridgeEvent event;
                event.kind = BridgeEvent::Kind::children_changed;
                event.path = parent;
                event.minor = "add";
                event.detail1 = static_cast<std::int32_t>(i);
                event.child_path = new_children_paths[i];
                events.push_back(std::move(event));
            }
        }
    }

    for (std::size_t new_index = 0; new_index < new_snapshot.nodes.size(); ++new_index) {
        const std::string &path = new_snapshot.paths[new_index];
        const auto old_it = old_snapshot.path_index.find(path);
        if (old_it == old_snapshot.path_index.end()) {
            continue;
        }
        const std::size_t old_index = old_it->second;
        const AccessibleNode &old_node = old_snapshot.nodes[old_index];
        const AccessibleNode &new_node = new_snapshot.nodes[new_index];
        if (old_node.name != new_node.name) {
            BridgeEvent event;
            event.kind = BridgeEvent::Kind::property_changed;
            event.path = path;
            event.minor = "accessible-name";
            event.text_value = new_node.name;
            events.push_back(std::move(event));
        }
        if (old_node.role != new_node.role) {
            BridgeEvent event;
            event.kind = BridgeEvent::Kind::property_changed;
            event.path = path;
            event.minor = "accessible-role";
            event.uint_value = atspi_role_id(new_node.role);
            events.push_back(std::move(event));
        }
        const std::string old_parent_path = parent_path(old_snapshot, old_index);
        const std::string new_parent_path = parent_path(new_snapshot, new_index);
        if (old_parent_path != new_parent_path) {
            BridgeEvent event;
            event.kind = BridgeEvent::Kind::property_changed;
            event.path = path;
            event.minor = "accessible-parent";
            event.child_path = new_parent_path;
            events.push_back(std::move(event));
        }
        if (old_node.description != new_node.description) {
            BridgeEvent event;
            event.kind = BridgeEvent::Kind::property_changed;
            event.path = path;
            event.minor = "accessible-description";
            event.text_value = new_node.description;
            events.push_back(std::move(event));
        }
        if (old_node.help_text != new_node.help_text) {
            BridgeEvent event;
            event.kind = BridgeEvent::Kind::property_changed;
            event.path = path;
            event.minor = "accessible-help-text";
            event.text_value = new_node.help_text;
            events.push_back(std::move(event));
        }
        if (old_node.has_numeric && new_node.has_numeric &&
            old_node.numeric_value != new_node.numeric_value) {
            BridgeEvent event;
            event.kind = BridgeEvent::Kind::property_changed;
            event.path = path;
            event.minor = "accessible-value";
            event.double_value = new_node.numeric_value;
            events.push_back(std::move(event));
        }
    }

    for (std::size_t new_index = 0; new_index < new_snapshot.nodes.size(); ++new_index) {
        const std::string &path = new_snapshot.paths[new_index];
        const auto old_it = old_snapshot.path_index.find(path);
        if (old_it == old_snapshot.path_index.end()) {
            continue;
        }
        const std::size_t old_index = old_it->second;
        const std::vector<std::uint32_t> old_states =
            node_states(old_snapshot.nodes[old_index]);
        const std::vector<std::uint32_t> new_states =
            node_states(new_snapshot.nodes[new_index]);
        for (const std::uint32_t state : new_states) {
            if (std::find(old_states.begin(), old_states.end(), state) == old_states.end()) {
                const char *name = state_name(state);
                if (name == nullptr) {
                    continue;
                }
                BridgeEvent event;
                event.kind = BridgeEvent::Kind::state_changed;
                event.path = path;
                event.minor = name;
                event.detail1 = 1;
                events.push_back(std::move(event));
            }
        }
        for (const std::uint32_t state : old_states) {
            if (std::find(new_states.begin(), new_states.end(), state) == new_states.end()) {
                const char *name = state_name(state);
                if (name == nullptr) {
                    continue;
                }
                BridgeEvent event;
                event.kind = BridgeEvent::Kind::state_changed;
                event.path = path;
                event.minor = name;
                event.detail1 = 0;
                events.push_back(std::move(event));
            }
        }
    }

    for (std::size_t new_index = 0; new_index < new_snapshot.nodes.size(); ++new_index) {
        if (!new_snapshot.nodes[new_index].focused) {
            continue;
        }
        const auto old_it = old_snapshot.path_index.find(new_snapshot.paths[new_index]);
        const bool was_focused =
            old_it != old_snapshot.path_index.end() &&
            old_snapshot.nodes[old_it->second].focused;
        if (!was_focused) {
            BridgeEvent event;
            event.kind = BridgeEvent::Kind::focus;
            event.path = new_snapshot.paths[new_index];
            events.push_back(std::move(event));
        }
    }
    return events;
}

std::vector<BridgeEvent> make_cache_events(
    const BridgeSnapshot *old_snapshot,
    const std::shared_ptr<const BridgeSnapshot> &new_snapshot) {
    std::vector<BridgeEvent> events;
    if (old_snapshot != nullptr) {
        for (const std::string &path : old_snapshot->paths) {
            if (new_snapshot->path_index.find(path) ==
                new_snapshot->path_index.end()) {
                BridgeEvent event;
                event.kind = BridgeEvent::Kind::cache_removed;
                event.path = path;
                events.push_back(std::move(event));
            }
        }
    }
    for (std::size_t index = 0; index < new_snapshot->nodes.size(); ++index) {
        const std::string &path = new_snapshot->paths[index];
        if (old_snapshot != nullptr &&
            old_snapshot->path_index.find(path) !=
                old_snapshot->path_index.end()) {
            continue;
        }
        BridgeEvent event;
        event.kind = BridgeEvent::Kind::cache_added;
        event.path = path;
        event.cache_snapshot = new_snapshot;
        event.cache_index = index;
        events.push_back(std::move(event));
    }
    return events;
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
        const auto it = out->path_index.find(path);
        return it == out->path_index.end()
                   ? std::nullopt
                   : std::optional<std::size_t>{it->second};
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
        if (bridge->stopping_.load()) {
            sd_event_exit(bridge->event_, 0);
            return 0;
        }
        std::vector<BridgeEvent> events;
        {
            std::lock_guard lock(bridge->event_mutex_);
            events.swap(bridge->pending_events_);
        }
        for (const BridgeEvent &event : events) {
            (void)emit_event(bridge->bus_, bridge->bus_name_, event);
        }
        bridge->flush_announcements();
        return 0;
    }

    static int announce_timer(sd_event_source *, std::uint64_t,
                              void *userdata) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        if (bridge->stopping_.load()) {
            return 0;
        }
        bridge->flush_announcements();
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

    static int get_description(sd_bus *, const char *path, const char *,
                               const char *, sd_bus_message *reply, void *userdata,
                               sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        if (is_root_path(path)) {
            return sd_bus_message_append(reply, "s", "");
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = node_index(*bridge, path, snapshot);
        if (!index) {
            return -ENOENT;
        }
        return sd_bus_message_append(reply, "s",
                                     snapshot->nodes[*index].description.c_str());
    }

    static int get_parent(sd_bus *, const char *path, const char *, const char *,
                          sd_bus_message *reply, void *userdata, sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        if (is_root_path(path)) {
            // The application root is a child of the AT-SPI registry's desktop
            // accessible. Screen readers use this relationship to recognize the
            // application as known to the desktop.
            return append_ref(reply, "org.a11y.atspi.Registry", kRootPath);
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
        return append_ref(reply, bridge->bus_name_, snapshot->paths[*parent]);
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
        const std::string &id = snapshot->paths[*index];
        return sd_bus_message_append(reply, "s", id.c_str());
    }

    static int get_help_text(sd_bus *, const char *path, const char *, const char *,
                             sd_bus_message *reply, void *userdata, sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        if (is_root_path(path)) {
            return sd_bus_message_append(reply, "s", "");
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = node_index(*bridge, path, snapshot);
        if (!index) {
            return -ENOENT;
        }
        return sd_bus_message_append(reply, "s",
                                     snapshot->nodes[*index].help_text.c_str());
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
            return append_ref(
                reply, bridge->bus_name_,
                snapshot->paths[(*children)[static_cast<std::size_t>(wanted)]]);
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
            return append_children(reply, bridge->bus_name_, children,
                                   snapshot ? &snapshot->paths : nullptr);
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
        const char *path = sd_bus_message_get_path(call);
        if (is_root_path(path)) {
            return send_reply(call, [](sd_bus_message *reply) {
                return append_strings(
                    reply, {"org.a11y.atspi.Accessible",
                            "org.a11y.atspi.Application"});
            });
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = node_index(*bridge, path, snapshot);
        if (!index) {
            return -ENOENT;
        }
        const bool has_action = action_count(snapshot->nodes[*index]) > 0;
        const bool has_value = snapshot->nodes[*index].has_numeric;
        const bool has_text = snapshot->nodes[*index].has_text;
        return send_reply(call, [&](sd_bus_message *reply) {
            int r = sd_bus_message_open_container(reply, 'a', "s");
            if (r < 0) {
                return r;
            }
            r = sd_bus_message_append(reply, "s", "org.a11y.atspi.Accessible");
            if (r >= 0) {
                r = sd_bus_message_append(reply, "s", "org.a11y.atspi.Component");
            }
            if (r >= 0 && has_value) {
                r = sd_bus_message_append(reply, "s", "org.a11y.atspi.Value");
            }
            if (r >= 0 && has_text) {
                r = sd_bus_message_append(reply, "s", "org.a11y.atspi.Text");
            }
            if (r >= 0 && has_action) {
                r = sd_bus_message_append(reply, "s", "org.a11y.atspi.Action");
            }
            return r >= 0 ? sd_bus_message_close_container(reply) : r;
        });
    }

    static int component_version(sd_bus *, const char *, const char *, const char *,
                                 sd_bus_message *reply, void *, sd_bus_error *) {
        return sd_bus_message_append(reply, "u", 1u);
    }

    static std::optional<std::size_t> call_node(
        AtspiBridge &bridge, sd_bus_message *call,
        std::shared_ptr<const BridgeSnapshot> &snapshot) {
        return node_index(bridge, sd_bus_message_get_path(call), snapshot);
    }

    static int reply_bool(sd_bus_message *call, bool value) {
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "b", value ? 1 : 0);
        });
    }

    static int component_contains(sd_bus_message *call, void *userdata,
                                  sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::uint32_t coord_type = 0;
        int r = sd_bus_message_read(call, "iiu", &x, &y, &coord_type);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = call_node(*bridge, call, snapshot);
        if (!index) {
            return -ENOENT;
        }
        const auto point = point_in_window(*snapshot, *index, x, y, coord_type);
        const IntRect rect = rounded_rect(snapshot->nodes[*index].rect);
        const bool inside =
            point.first >= rect.x && point.first < rect.x + rect.width &&
            point.second >= rect.y && point.second < rect.y + rect.height;
        return reply_bool(call, inside);
    }

    static int component_get_accessible_at_point(sd_bus_message *call, void *userdata,
                                                 sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::uint32_t coord_type = 0;
        int r = sd_bus_message_read(call, "iiu", &x, &y, &coord_type);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = call_node(*bridge, call, snapshot);
        if (!index) {
            return -ENOENT;
        }
        const auto point = point_in_window(*snapshot, *index, x, y, coord_type);
        const auto child =
            descendant_at_point(*snapshot, *index, static_cast<float>(point.first),
                                static_cast<float>(point.second));
        return send_reply(call, [&](sd_bus_message *reply) {
            if (!child) {
                return append_null_ref(reply);
            }
            return append_ref(reply, bridge->bus_name_, snapshot->paths[*child]);
        });
    }

    static int component_get_extents(sd_bus_message *call, void *userdata,
                                     sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::uint32_t coord_type = 0;
        int r = sd_bus_message_read(call, "u", &coord_type);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = call_node(*bridge, call, snapshot);
        if (!index) {
            return -ENOENT;
        }
        const IntRect rect = component_rect(*snapshot, *index, coord_type);
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "(iiii)", rect.x, rect.y, rect.width,
                                         rect.height);
        });
    }

    static int component_get_position(sd_bus_message *call, void *userdata,
                                      sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::uint32_t coord_type = 0;
        int r = sd_bus_message_read(call, "u", &coord_type);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = call_node(*bridge, call, snapshot);
        if (!index) {
            return -ENOENT;
        }
        const IntRect rect = component_rect(*snapshot, *index, coord_type);
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "ii", rect.x, rect.y);
        });
    }

    static int component_get_size(sd_bus_message *call, void *userdata,
                                  sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = call_node(*bridge, call, snapshot);
        if (!index) {
            return -ENOENT;
        }
        const IntRect rect = rounded_rect(snapshot->nodes[*index].rect);
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "ii", rect.width, rect.height);
        });
    }

    static int component_get_layer(sd_bus_message *call, void *userdata,
                                   sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = call_node(*bridge, call, snapshot);
        if (!index) {
            return -ENOENT;
        }
        const std::uint32_t layer =
            component_layer(snapshot->nodes[*index].role);
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "u", layer);
        });
    }

    static int component_get_mdi_z_order(sd_bus_message *call, void *,
                                         sd_bus_error *) {
        return send_reply(call, [](sd_bus_message *reply) {
            const std::int16_t order = 0;
            return sd_bus_message_append(reply, "n", order);
        });
    }

    static int component_grab_focus(sd_bus_message *call, void *,
                                    sd_bus_error *) {
        return reply_bool(call, false);
    }

    static int component_get_alpha(sd_bus_message *call, void *,
                                   sd_bus_error *) {
        return send_reply(call, [](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "d", 1.0);
        });
    }

    static int component_set_extents(sd_bus_message *call, void *, sd_bus_error *) {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::int32_t width = 0;
        std::int32_t height = 0;
        std::uint32_t coord_type = 0;
        const int r =
            sd_bus_message_read(call, "iiiiu", &x, &y, &width, &height, &coord_type);
        if (r < 0) {
            return r;
        }
        return reply_bool(call, false);
    }

    static int component_set_position(sd_bus_message *call, void *, sd_bus_error *) {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::uint32_t coord_type = 0;
        const int r = sd_bus_message_read(call, "iiu", &x, &y, &coord_type);
        if (r < 0) {
            return r;
        }
        return reply_bool(call, false);
    }

    static int component_set_size(sd_bus_message *call, void *, sd_bus_error *) {
        std::int32_t width = 0;
        std::int32_t height = 0;
        const int r = sd_bus_message_read(call, "ii", &width, &height);
        if (r < 0) {
            return r;
        }
        return reply_bool(call, false);
    }

    static int component_scroll_to(sd_bus_message *call, void *, sd_bus_error *) {
        std::uint32_t type = 0;
        const int r = sd_bus_message_read(call, "u", &type);
        if (r < 0) {
            return r;
        }
        return reply_bool(call, false);
    }

    static int component_scroll_to_point(sd_bus_message *call, void *,
                                         sd_bus_error *) {
        std::uint32_t coord_type = 0;
        std::int32_t x = 0;
        std::int32_t y = 0;
        const int r = sd_bus_message_read(call, "uii", &coord_type, &x, &y);
        if (r < 0) {
            return r;
        }
        return reply_bool(call, false);
    }

    static int action_version(sd_bus *, const char *, const char *, const char *,
                              sd_bus_message *reply, void *, sd_bus_error *) {
        return sd_bus_message_append(reply, "u", 1u);
    }

    static int action_n_actions(sd_bus *, const char *path, const char *,
                                const char *property, sd_bus_message *reply,
                                void *userdata, sd_bus_error *) {
        (void)property;
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = node_index(*bridge, path, snapshot);
        if (!index) {
            return -ENOENT;
        }
        return sd_bus_message_append(
            reply, "i", static_cast<std::int32_t>(action_count(snapshot->nodes[*index])));
    }

    static int action_get_description(sd_bus_message *call, void *, sd_bus_error *) {
        std::int32_t index = 0;
        const int r = sd_bus_message_read(call, "i", &index);
        if (r < 0) {
            return r;
        }
        return send_reply(call, [](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "s", "");
        });
    }

    static int action_get_key_binding(sd_bus_message *call, void *, sd_bus_error *) {
        std::int32_t index = 0;
        const int r = sd_bus_message_read(call, "i", &index);
        if (r < 0) {
            return r;
        }
        return send_reply(call, [](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "s", "");
        });
    }

    static std::string action_string(AtspiBridge &bridge, sd_bus_message *call,
                                     bool localized) {
        std::int32_t index = 0;
        int r = sd_bus_message_read(call, "i", &index);
        if (r < 0) {
            return {};
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = call_node(bridge, call, snapshot);
        if (!node || index < 0 ||
            static_cast<std::size_t>(index) >=
                action_count(snapshot->nodes[*node])) {
            return {};
        }
        const AccessibleNode &accessible = snapshot->nodes[*node];
        const std::string_view name =
            localized ? action_label_at(accessible,
                                        static_cast<std::size_t>(index))
                      : action_name_at(accessible,
                                       static_cast<std::size_t>(index));
        return std::string(name);
    }

    static int action_get_name(sd_bus_message *call, void *userdata, sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        const std::string name = action_string(*bridge, call, false);
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "s", name.c_str());
        });
    }

    static int action_get_localized_name(sd_bus_message *call, void *userdata,
                                         sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        const std::string name = action_string(*bridge, call, true);
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "s", name.c_str());
        });
    }

    static int action_get_actions(sd_bus_message *call, void *userdata,
                                  sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = call_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const AccessibleNode &accessible = snapshot->nodes[*node];
        const std::uint32_t count = action_count(accessible);
        return send_reply(call, [&](sd_bus_message *reply) {
            int r = sd_bus_message_open_container(reply, 'a', "(sss)");
            if (r < 0) {
                return r;
            }
            for (std::uint32_t index = 0; index < count; ++index) {
                const std::string_view name =
                    action_label_at(accessible, index);
                const std::string label(name);
                r = sd_bus_message_append(reply, "(sss)", label.c_str(), "",
                                          "");
                if (r < 0) {
                    return r;
                }
            }
            return sd_bus_message_close_container(reply);
        });
    }

    static int action_do_action(sd_bus_message *call, void *userdata,
                                sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t index = 0;
        int r = sd_bus_message_read(call, "i", &index);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = call_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const AccessibleNode &accessible = snapshot->nodes[*node];
        if (index < 0 ||
            static_cast<std::size_t>(index) >= action_count(accessible) ||
            accessible.disabled) {
            return reply_bool(call, false);
        }
        const std::string_view name =
            action_name_at(accessible, static_cast<std::size_t>(index));
        if (name.empty()) {
            return reply_bool(call, false);
        }
        if (!accessible.actions.empty()) {
            std::lock_guard lock(bridge->action_mutex_);
            bridge->pending_actions_.push_back(
                ActionRequest{accessible.id,
                              static_cast<std::size_t>(index),
                              std::string(name)});
        } else {
            std::lock_guard lock(bridge->activation_mutex_);
            bridge->pending_activations_.push_back(accessible.id);
        }
        if (bridge->activation_fd_ >= 0) {
            const std::uint64_t one = 1;
            (void)::write(bridge->activation_fd_, &one, sizeof(one));
        }
        return reply_bool(call, true);
    }

    static int value_version(sd_bus *, const char *, const char *, const char *,
                             sd_bus_message *reply, void *, sd_bus_error *) {
        return sd_bus_message_append(reply, "u", 1u);
    }

    static int value_property(const char *path, sd_bus_message *reply,
                              void *userdata, double AccessibleNode::*field) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = node_index(*bridge, path, snapshot);
        if (!index) {
            return -ENOENT;
        }
        const AccessibleNode &node = snapshot->nodes[*index];
        if (!node.has_numeric) {
            return -ENOTSUP;
        }
        return sd_bus_message_append(reply, "d", node.*field);
    }

    static int get_value_minimum(sd_bus *, const char *path, const char *,
                                 const char *, sd_bus_message *reply, void *userdata,
                                 sd_bus_error *) {
        return value_property(path, reply, userdata, &AccessibleNode::numeric_min);
    }

    static int get_value_maximum(sd_bus *, const char *path, const char *,
                                 const char *, sd_bus_message *reply, void *userdata,
                                 sd_bus_error *) {
        return value_property(path, reply, userdata, &AccessibleNode::numeric_max);
    }

    static int get_value_increment(sd_bus *, const char *path, const char *,
                                   const char *, sd_bus_message *reply, void *userdata,
                                   sd_bus_error *) {
        return value_property(path, reply, userdata,
                              &AccessibleNode::numeric_increment);
    }

    static int get_value_current(sd_bus *, const char *path, const char *,
                                 const char *, sd_bus_message *reply, void *userdata,
                                 sd_bus_error *) {
        return value_property(path, reply, userdata, &AccessibleNode::numeric_value);
    }

    static int get_value_text(sd_bus *, const char *path, const char *,
                              const char *, sd_bus_message *reply, void *userdata,
                              sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = node_index(*bridge, path, snapshot);
        if (!index) {
            return -ENOENT;
        }
        const AccessibleNode &node = snapshot->nodes[*index];
        if (!node.has_numeric) {
            return -ENOTSUP;
        }
        return sd_bus_message_append(reply, "s", node.value.c_str());
    }

    static int set_value_current(sd_bus *, const char *path, const char *,
                                 const char *, sd_bus_message *value, void *userdata,
                                 sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto index = node_index(*bridge, path, snapshot);
        if (!index) {
            return -ENOENT;
        }
        const AccessibleNode &node = snapshot->nodes[*index];
        if (!node.has_numeric) {
            return -ENOTSUP;
        }
        double wanted = 0.0;
        const int r = sd_bus_message_read(value, "d", &wanted);
        if (r < 0) {
            return r;
        }
        if (!std::isfinite(wanted)) {
            return -EINVAL;
        }
        const double span = node.numeric_max - node.numeric_min;
        const double normalized =
            span > 0.0
                ? std::clamp((wanted - node.numeric_min) / span, 0.0, 1.0)
                : 0.0;
        {
            std::lock_guard lock(bridge->value_mutex_);
            bridge->pending_values_.push_back(ValueRequest{node.id, normalized});
        }
        if (bridge->value_fd_ >= 0) {
            const std::uint64_t one = 1;
            (void)::write(bridge->value_fd_, &one, sizeof(one));
        }
        return 0;
    }

    static std::optional<std::size_t> text_node(
        AtspiBridge &bridge, const char *path,
        std::shared_ptr<const BridgeSnapshot> &snapshot) {
        const auto node = node_index(bridge, path, snapshot);
        if (!node || !snapshot->nodes[*node].has_text) {
            return std::nullopt;
        }
        return node;
    }

    static std::optional<std::size_t> text_node(
        AtspiBridge &bridge, sd_bus_message *call,
        std::shared_ptr<const BridgeSnapshot> &snapshot) {
        const auto node = call_node(bridge, call, snapshot);
        if (!node || !snapshot->nodes[*node].has_text) {
            return std::nullopt;
        }
        return node;
    }

    static int reply_text_unit(sd_bus_message *call, std::string_view source,
                               const TextCodePoints &text, const TextUnit &unit) {
        const std::string value = text_between(source, text, unit.start, unit.end);
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(
                reply, "sii", value.c_str(), static_cast<std::int32_t>(unit.start),
                static_cast<std::int32_t>(unit.end));
        });
    }

    static int text_version(sd_bus *, const char *, const char *, const char *,
                            sd_bus_message *reply, void *, sd_bus_error *) {
        return sd_bus_message_append(reply, "u", 1u);
    }

    static int text_character_count(sd_bus *, const char *path, const char *,
                                    const char *, sd_bus_message *reply,
                                    void *userdata, sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, path, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const std::int32_t count = static_cast<std::int32_t>(
            utf8::count(accessible_text(snapshot->nodes[*node])));
        return sd_bus_message_append(reply, "i", count);
    }

    static int text_caret_offset(sd_bus *, const char *path, const char *,
                                 const char *, sd_bus_message *reply,
                                 void *userdata, sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, path, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const AccessibleNode &entry = snapshot->nodes[*node];
        const TextCodePoints text = decode_text(accessible_text(entry));
        const std::int32_t caret =
            static_cast<std::int32_t>(cp_for_byte(text, entry.text_caret));
        return sd_bus_message_append(reply, "i", caret);
    }

    static int text_get_text(sd_bus_message *call, void *userdata,
                             sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t start = 0;
        std::int32_t end = 0;
        int r = sd_bus_message_read(call, "ii", &start, &end);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const std::string_view source = accessible_text(snapshot->nodes[*node]);
        const TextCodePoints text = decode_text(source);
        std::size_t first = start <= 0 ? 0 : static_cast<std::size_t>(start);
        std::size_t last = end <= 0 ? 0 : static_cast<std::size_t>(end);
        if (first > last) {
            std::swap(first, last);
        }
        const std::string value = text_between(source, text, first, last);
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "s", value.c_str());
        });
    }

    static int text_get_string_at_offset(sd_bus_message *call, void *userdata,
                                         sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t offset = 0;
        std::uint32_t granularity = 0;
        int r = sd_bus_message_read(call, "iu", &offset, &granularity);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const std::string_view source = accessible_text(snapshot->nodes[*node]);
        const TextCodePoints text = decode_text(source);
        const std::size_t at =
            offset <= 0 ? 0 : std::min(static_cast<std::size_t>(offset),
                                      text.cps.size());
        TextUnit unit;
        if (granularity == 0) {
            if (at < text.cps.size()) {
                unit = {at, at + 1};
            } else {
                unit = {text.cps.size(), text.cps.size()};
            }
        } else if (granularity <= 4) {
            unit = text_unit_for_offset(
                text, text_unit_starts(text.cps, granularity), at);
        } else {
            unit = {at, at};
        }
        return reply_text_unit(call, source, text, unit);
    }

    enum class TextOffsetMode {
        before,
        at,
        after,
    };

    static int text_offset_method(sd_bus_message *call, void *userdata,
                                  TextOffsetMode mode) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t offset = 0;
        std::uint32_t type = 0;
        int r = sd_bus_message_read(call, "iu", &offset, &type);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const std::string_view source = accessible_text(snapshot->nodes[*node]);
        const TextCodePoints text = decode_text(source);
        const std::size_t at =
            offset <= 0 ? 0 : std::min(static_cast<std::size_t>(offset),
                                      text.cps.size());
        TextUnit unit{text.cps.size(), text.cps.size()};
        if (type == 0) {
            if (mode == TextOffsetMode::before) {
                if (at > 0) {
                    const std::size_t index = at - 1;
                    unit = {index, std::min(index + 1, text.cps.size())};
                }
            } else if (mode == TextOffsetMode::at) {
                if (at < text.cps.size()) {
                    unit = {at, at + 1};
                }
            } else if (at + 1 < text.cps.size()) {
                unit = {at + 1, at + 2};
            }
        } else {
            std::uint32_t granularity = 0;
            if (!text_boundary_granularity(type, granularity)) {
                return reply_text_unit(call, source, text, unit);
            }
            const std::vector<std::size_t> starts =
                text_unit_starts(text.cps, granularity);
            if (!starts.empty()) {
                TextUnit containing = text_unit_for_offset(text, starts, at);
                std::size_t index = 0;
                while (index + 1 < starts.size() &&
                       starts[index + 1] <= containing.start) {
                    ++index;
                }
                if (mode == TextOffsetMode::before) {
                    if (index > 0) {
                        --index;
                        unit = {starts[index],
                                index + 1 < starts.size() ? starts[index + 1]
                                                          : text.cps.size()};
                    }
                } else if (mode == TextOffsetMode::at) {
                    unit = containing;
                } else if (index + 1 < starts.size()) {
                    ++index;
                    unit = {starts[index],
                            index + 1 < starts.size() ? starts[index + 1]
                                                      : text.cps.size()};
                }
            }
        }
        return reply_text_unit(call, source, text, unit);
    }

    static int text_get_text_before(sd_bus_message *call, void *userdata,
                                    sd_bus_error *error) {
        (void)error;
        return text_offset_method(call, userdata, TextOffsetMode::before);
    }

    static int text_get_text_at(sd_bus_message *call, void *userdata,
                                sd_bus_error *error) {
        (void)error;
        return text_offset_method(call, userdata, TextOffsetMode::at);
    }

    static int text_get_text_after(sd_bus_message *call, void *userdata,
                                   sd_bus_error *error) {
        (void)error;
        return text_offset_method(call, userdata, TextOffsetMode::after);
    }

    static int text_get_character_at_offset(sd_bus_message *call, void *userdata,
                                            sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t offset = 0;
        int r = sd_bus_message_read(call, "i", &offset);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const TextCodePoints text =
            decode_text(accessible_text(snapshot->nodes[*node]));
        std::int32_t value = -1;
        if (offset >= 0 && static_cast<std::size_t>(offset) < text.cps.size()) {
            value = static_cast<std::int32_t>(
                text.cps[static_cast<std::size_t>(offset)]);
        }
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "i", value);
        });
    }

    static int text_get_attribute_value(sd_bus_message *call, void *,
                                        sd_bus_error *) {
        std::int32_t offset = 0;
        const char *name = nullptr;
        int r = sd_bus_message_read(call, "is", &offset, &name);
        if (r < 0) {
            return r;
        }
        (void)offset;
        (void)name;
        return send_reply(call, [](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "s", "");
        });
    }

    static int text_get_attributes(sd_bus_message *call, void *userdata,
                                   sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t offset = 0;
        int r = sd_bus_message_read(call, "i", &offset);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const std::size_t count =
            decode_text(accessible_text(snapshot->nodes[*node])).cps.size();
        const std::int32_t at = offset <= 0
                                    ? 0
                                    : static_cast<std::int32_t>(
                                          std::min(static_cast<std::size_t>(offset),
                                                   count));
        return send_reply(call, [&](sd_bus_message *reply) {
            int result = append_empty_attributes(reply);
            if (result >= 0) {
                result = sd_bus_message_append(reply, "ii", at, at);
            }
            return result;
        });
    }

    static int text_get_default_attributes(sd_bus_message *call, void *,
                                           sd_bus_error *) {
        return send_reply(call, [](sd_bus_message *reply) {
            return append_empty_attributes(reply);
        });
    }

    static int text_get_character_extents(sd_bus_message *call, void *userdata,
                                          sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t offset = 0;
        std::uint32_t coord_type = 0;
        int r = sd_bus_message_read(call, "iu", &offset, &coord_type);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const AccessibleNode &entry = snapshot->nodes[*node];
        const std::size_t count =
            decode_text(accessible_text(entry)).cps.size();
        const std::vector<Rect> *rects = node_text_rects(entry);
        if (rects != nullptr && offset >= 0 &&
            static_cast<std::size_t>(offset) < rects->size()) {
            const Rect &source = (*rects)[static_cast<std::size_t>(offset)];
            const IntRect included =
                rect_for_coord(*snapshot, *node, source, coord_type);
            return send_reply(call, [&](sd_bus_message *reply) {
                return sd_bus_message_append(reply, "iiii", included.x,
                                             included.y, included.width,
                                             included.height);
            });
        }
        const IntRect base = component_rect(*snapshot, *node, coord_type);
        std::int32_t x = base.x;
        std::int32_t width = 0;
        std::int32_t height = base.height;
        if (count > 0) {
            const double char_width =
                static_cast<double>(base.width) / static_cast<double>(count);
            const std::size_t index =
                offset < 0 ? 0
                           : std::min(static_cast<std::size_t>(offset), count);
            x = base.x + static_cast<std::int32_t>(
                             std::lround(index * char_width));
            width = std::max(
                1, static_cast<std::int32_t>(std::lround(char_width)));
            if (index >= count) {
                width = 0;
            }
        }
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "iiii", x, base.y, width, height);
        });
    }

    static int text_get_range_extents(sd_bus_message *call, void *userdata,
                                      sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t start = 0;
        std::int32_t end = 0;
        std::uint32_t coord_type = 0;
        int r = sd_bus_message_read(call, "iiu", &start, &end, &coord_type);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const IntRect base = component_rect(*snapshot, *node, coord_type);
        const std::size_t count =
            decode_text(accessible_text(snapshot->nodes[*node])).cps.size();
        const std::size_t first =
            start < 0 ? 0
                      : std::min(static_cast<std::size_t>(start), count);
        const std::size_t last =
            end < 0 ? 0
                    : std::min(static_cast<std::size_t>(end), count);
        const double char_width =
            count > 0 ? static_cast<double>(base.width) /
                            static_cast<double>(count)
                      : 0.0;
        const std::size_t begin = std::min(first, last);
        const std::size_t finish = std::max(first, last);
        if (const std::vector<Rect> *rects =
                node_text_rects(snapshot->nodes[*node])) {
            bool have_rect = false;
            float left = 0.0f;
            float top = 0.0f;
            float right = 0.0f;
            float bottom = 0.0f;
            for (std::size_t i = begin; i < finish && i < rects->size(); ++i) {
                const Rect &rect = (*rects)[i];
                if (rect.w <= 0.0f && rect.h <= 0.0f) {
                    continue;
                }
                if (!have_rect) {
                    left = rect.x;
                    top = rect.y;
                    right = rect.x + rect.w;
                    bottom = rect.y + rect.h;
                    have_rect = true;
                } else {
                    left = std::min(left, rect.x);
                    top = std::min(top, rect.y);
                    right = std::max(right, rect.x + rect.w);
                    bottom = std::max(bottom, rect.y + rect.h);
                }
            }
            const IntRect exact =
                have_rect
                    ? rect_for_coord(
                          *snapshot, *node,
                          Rect{left, top, right - left, bottom - top},
                          coord_type)
                    : IntRect{};
            return send_reply(call, [&](sd_bus_message *reply) {
                return sd_bus_message_append(reply, "iiii", exact.x, exact.y,
                                             exact.width, exact.height);
            });
        }
        const std::int32_t x =
            base.x + static_cast<std::int32_t>(
                         std::lround(begin * char_width));
        std::int32_t width =
            static_cast<std::int32_t>(std::lround(
                (finish - begin) * char_width));
        if (count > 0 && width == 0) {
            width = std::max(
                1, static_cast<std::int32_t>(std::lround(char_width)));
        }
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "iiii", x, base.y, width,
                                         base.height);
        });
    }

    static int text_get_offset_at_point(sd_bus_message *call, void *userdata,
                                        sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::uint32_t coord_type = 0;
        int r = sd_bus_message_read(call, "iiu", &x, &y, &coord_type);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const auto point = point_in_window(*snapshot, *node, x, y, coord_type);
        const IntRect rect = rounded_rect(snapshot->nodes[*node].rect);
        if (rect.width > 0 && point.first >= rect.x &&
            point.first < rect.x + rect.width && point.second >= rect.y &&
            point.second < rect.y + rect.height) {
            if (const std::vector<Rect> *rects =
                    node_text_rects(snapshot->nodes[*node])) {
                std::int32_t best = -1;
                double best_distance =
                    std::numeric_limits<double>::infinity();
                for (std::size_t i = 0; i < rects->size(); ++i) {
                    const Rect &cell = (*rects)[i];
                    if (cell.w <= 0.0f && cell.h <= 0.0f) {
                        continue;
                    }
                    const double dx =
                        point.first < cell.x
                            ? static_cast<double>(cell.x - point.first)
                            : point.first > cell.x + cell.w
                                  ? static_cast<double>(point.first -
                                                        (cell.x + cell.w))
                                  : 0.0;
                    const double dy =
                        point.second < cell.y
                            ? static_cast<double>(cell.y - point.second)
                            : point.second > cell.y + cell.h
                                  ? static_cast<double>(point.second -
                                                        (cell.y + cell.h))
                                  : 0.0;
                    const double distance = dx * dx + dy * dy;
                    if (distance < best_distance) {
                        best = static_cast<std::int32_t>(i);
                        best_distance = distance;
                    }
                }
                if (best >= 0) {
                    return send_reply(call, [&](sd_bus_message *reply) {
                        return sd_bus_message_append(reply, "i", best);
                    });
                }
                return send_reply(call, [&](sd_bus_message *reply) {
                    return sd_bus_message_append(reply, "i", -1);
                });
            }
        }
        const std::size_t count =
            decode_text(accessible_text(snapshot->nodes[*node])).cps.size();
        std::int32_t offset = -1;
        if (rect.width > 0 && point.first >= rect.x &&
            point.first < rect.x + rect.width && point.second >= rect.y &&
            point.second < rect.y + rect.height) {
            if (count == 0) {
                offset = 0;
            } else {
                const double ratio =
                    static_cast<double>(point.first - rect.x) /
                    static_cast<double>(rect.width);
                offset = static_cast<std::int32_t>(
                    std::floor(std::clamp(ratio, 0.0, 1.0) * count));
            }
        }
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "i", offset);
        });
    }

    static int text_get_n_selections(sd_bus_message *call, void *userdata,
                                     sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const AccessibleNode &entry = snapshot->nodes[*node];
        const std::int32_t count =
            entry.text_caret == entry.text_anchor ? 0 : 1;
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "i", count);
        });
    }

    static int text_get_selection(sd_bus_message *call, void *userdata,
                                  sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t index = 0;
        int r = sd_bus_message_read(call, "i", &index);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const AccessibleNode &entry = snapshot->nodes[*node];
        std::int32_t start = -1;
        std::int32_t end = -1;
        if (index == 0 && entry.text_caret != entry.text_anchor) {
            const TextCodePoints text = decode_text(accessible_text(entry));
            const std::size_t caret = cp_for_byte(text, entry.text_caret);
            const std::size_t anchor = cp_for_byte(text, entry.text_anchor);
            start = static_cast<std::int32_t>(std::min(caret, anchor));
            end = static_cast<std::int32_t>(std::max(caret, anchor));
        }
        return send_reply(call, [&](sd_bus_message *reply) {
            return sd_bus_message_append(reply, "ii", start, end);
        });
    }

    static std::size_t text_byte_offset(const TextCodePoints &text,
                                        std::int32_t offset) {
        const std::size_t cp =
            offset <= 0 ? 0
                        : std::min(static_cast<std::size_t>(offset),
                                   text.cps.size());
        return byte_for_cp(text, cp);
    }

    static void queue_text_selection(AtspiBridge &bridge, std::uint64_t id,
                                     std::size_t caret, std::size_t anchor) {
        {
            std::lock_guard lock(bridge.text_selection_mutex_);
            bridge.pending_text_selections_.push_back(
                TextSelectionRequest{id, caret, anchor});
        }
        if (bridge.text_selection_fd_ >= 0) {
            const std::uint64_t one = 1;
            (void)::write(bridge.text_selection_fd_, &one, sizeof(one));
        }
    }

    static void queue_text_scroll(AtspiBridge &bridge,
                                  TextScrollRequest request) {
        {
            std::lock_guard lock(bridge.text_scroll_mutex_);
            bridge.pending_text_scrolls_.push_back(std::move(request));
        }
        if (bridge.text_scroll_fd_ >= 0) {
            const std::uint64_t one = 1;
            (void)::write(bridge.text_scroll_fd_, &one, sizeof(one));
        }
    }

    static int text_add_selection(sd_bus_message *call, void *userdata,
                                  sd_bus_error *error) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t start = 0;
        std::int32_t end = 0;
        int r = sd_bus_message_read(call, "ii", &start, &end);
        if (r < 0) {
            return r;
        }
        (void)error;
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const AccessibleNode &entry = snapshot->nodes[*node];
        if (!entry.text_editable || entry.text_caret != entry.text_anchor) {
            return reply_bool(call, false);
        }
        const std::string_view source = accessible_text(entry);
        const TextCodePoints text = decode_text(source);
        std::size_t first = text_byte_offset(text, start);
        std::size_t last = text_byte_offset(text, end);
        if (first > last) {
            std::swap(first, last);
        }
        queue_text_selection(*bridge, entry.id, last, first);
        return reply_bool(call, true);
    }

    static int text_remove_selection(sd_bus_message *call, void *userdata,
                                     sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t index = 0;
        int r = sd_bus_message_read(call, "i", &index);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const AccessibleNode &entry = snapshot->nodes[*node];
        if (index != 0 || !entry.text_editable ||
            entry.text_caret == entry.text_anchor) {
            return reply_bool(call, false);
        }
        const std::string_view source = accessible_text(entry);
        const std::size_t end = std::min(
            std::max(entry.text_caret, entry.text_anchor), source.size());
        queue_text_selection(*bridge, entry.id, end, end);
        return reply_bool(call, true);
    }

    static int text_set_selection(sd_bus_message *call, void *userdata,
                                  sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t index = 0;
        std::int32_t start = 0;
        std::int32_t end = 0;
        int r = sd_bus_message_read(call, "iii", &index, &start, &end);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const AccessibleNode &entry = snapshot->nodes[*node];
        if (index != 0 || !entry.text_editable ||
            entry.text_caret == entry.text_anchor) {
            return reply_bool(call, false);
        }
        const std::string_view source = accessible_text(entry);
        const TextCodePoints text = decode_text(source);
        std::size_t first = text_byte_offset(text, start);
        std::size_t last = text_byte_offset(text, end);
        if (first > last) {
            std::swap(first, last);
        }
        queue_text_selection(*bridge, entry.id, last, first);
        return reply_bool(call, true);
    }

    static int text_set_caret_offset(sd_bus_message *call, void *userdata,
                                     sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t offset = 0;
        int r = sd_bus_message_read(call, "i", &offset);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const AccessibleNode &entry = snapshot->nodes[*node];
        if (!entry.text_editable) {
            return reply_bool(call, false);
        }
        const TextCodePoints text = decode_text(accessible_text(entry));
        const std::size_t byte = text_byte_offset(text, offset);
        queue_text_selection(*bridge, entry.id, byte, byte);
        return reply_bool(call, true);
    }

    static int text_get_bounded_ranges(sd_bus_message *call, void *userdata,
                                       sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::int32_t width = 0;
        std::int32_t height = 0;
        std::uint32_t coord_type = 0;
        std::uint32_t x_clip = 0;
        std::uint32_t y_clip = 0;
        int r = sd_bus_message_read(call, "iiiiuuu", &x, &y, &width, &height,
                                    &coord_type, &x_clip, &y_clip);
        if (r < 0) {
            return r;
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const AccessibleNode &entry = snapshot->nodes[*node];
        const std::vector<Rect> *rects = node_text_rects(entry);
        const std::string_view source = accessible_text(entry);
        const TextCodePoints text = decode_text(source);
        const auto origin =
            point_in_window(*snapshot, *node, x, y, coord_type);
        float left = static_cast<float>(origin.first);
        float top = static_cast<float>(origin.second);
        float right = left + static_cast<float>(width);
        float bottom = top + static_cast<float>(height);
        if (right < left) {
            std::swap(left, right);
        }
        if (bottom < top) {
            std::swap(top, bottom);
        }
        auto include_axis = [](float start, float end, float minimum,
                               float maximum, std::uint32_t clip) {
            if (end <= minimum || start >= maximum) {
                return false;
            }
            switch (clip) {
                case 0:
                    return true;
                case 1:
                    return start >= minimum;
                case 2:
                    return end <= maximum;
                case 3:
                    return start >= minimum && end <= maximum;
                default:
                    return false;
            }
        };
        std::vector<char> included(rects != nullptr ? rects->size() : 0, 0);
        if (rects != nullptr) {
            for (std::size_t i = 0; i < rects->size(); ++i) {
                const Rect &cell = (*rects)[i];
                if (cell.w <= 0.0f && cell.h <= 0.0f) {
                    continue;
                }
                if (include_axis(cell.x, cell.x + cell.w, left, right,
                                 x_clip) &&
                    include_axis(cell.y, cell.y + cell.h, top, bottom,
                                 y_clip)) {
                    included[i] = 1;
                }
            }
        }
        return send_reply(call, [&](sd_bus_message *reply) {
            int result = sd_bus_message_open_container(reply, 'a', "(iisv)");
            if (result < 0) {
                return result;
            }
            std::size_t index = 0;
            while (index < included.size()) {
                while (index < included.size() && included[index] == 0) {
                    ++index;
                }
                if (index >= included.size()) {
                    break;
                }
                const std::size_t first = index;
                while (index < included.size() && included[index] != 0) {
                    ++index;
                }
                const std::size_t last = index;
                const std::string content =
                    text_between(source, text, first, last);
                result =
                    sd_bus_message_open_container(reply, 'r', "iisv");
                if (result < 0) {
                    return result;
                }
                result = sd_bus_message_append(
                    reply, "iis", static_cast<std::int32_t>(first),
                    static_cast<std::int32_t>(last), content.c_str());
                if (result >= 0) {
                    result = sd_bus_message_append(reply, "v", "i", 0);
                }
                if (result >= 0) {
                    result = sd_bus_message_close_container(reply);
                }
                if (result < 0) {
                    return result;
                }
            }
            return sd_bus_message_close_container(reply);
        });
    }

    static int text_get_attribute_run(sd_bus_message *call, void *userdata,
                                      sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t offset = 0;
        int include_defaults = 0;
        int r = sd_bus_message_read(call, "ib", &offset, &include_defaults);
        if (r < 0) {
            return r;
        }
        (void)offset;
        (void)include_defaults;
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const std::int32_t count = static_cast<std::int32_t>(
            decode_text(accessible_text(snapshot->nodes[*node])).cps.size());
        return send_reply(call, [&](sd_bus_message *reply) {
            int result = append_empty_attributes(reply);
            if (result >= 0) {
                result = sd_bus_message_append(reply, "ii", 0, count);
            }
            return result;
        });
    }

    static int text_get_default_attribute_set(sd_bus_message *call, void *,
                                              sd_bus_error *) {
        return send_reply(call, [](sd_bus_message *reply) {
            return append_empty_attributes(reply);
        });
    }

    static int text_scroll_substring_to(sd_bus_message *call, void *userdata,
                                        sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t start = 0;
        std::int32_t end = 0;
        std::uint32_t type = 0;
        int r = sd_bus_message_read(call, "iiu", &start, &end, &type);
        if (r < 0) {
            return r;
        }
        if (type > 6) {
            return reply_bool(call, false);
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const AccessibleNode &entry = snapshot->nodes[*node];
        if (entry.id == 0 ||
            (entry.role != AccessibleRole::text_field &&
             entry.role != AccessibleRole::text_area &&
             entry.role != AccessibleRole::terminal)) {
            return reply_bool(call, false);
        }
        const TextCodePoints text = decode_text(accessible_text(entry));
        std::size_t first = text_byte_offset(text, start);
        std::size_t last = text_byte_offset(text, end);
        if (first > last) {
            std::swap(first, last);
        }
        queue_text_scroll(*bridge, TextScrollRequest{
                                       .id = entry.id,
                                       .start = first,
                                       .end = last,
                                       .type = type,
                                   });
        return reply_bool(call, true);
    }

    static int text_scroll_substring_to_point(sd_bus_message *call,
                                              void *userdata, sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        std::int32_t start = 0;
        std::int32_t end = 0;
        std::uint32_t coord_type = 0;
        std::int32_t x = 0;
        std::int32_t y = 0;
        int r = sd_bus_message_read(call, "iiuii", &start, &end, &coord_type, &x,
                                    &y);
        if (r < 0) {
            return r;
        }
        // Screen coordinates need a global window position, which Wayland does
        // not expose. Window and parent coordinates are fully resolvable here.
        if (coord_type != 1 && coord_type != 2) {
            return reply_bool(call, false);
        }
        std::shared_ptr<const BridgeSnapshot> snapshot;
        const auto node = text_node(*bridge, call, snapshot);
        if (!node) {
            return -ENOENT;
        }
        const AccessibleNode &entry = snapshot->nodes[*node];
        if (entry.id == 0 ||
            (entry.role != AccessibleRole::text_field &&
             entry.role != AccessibleRole::text_area &&
             entry.role != AccessibleRole::terminal)) {
            return reply_bool(call, false);
        }
        const TextCodePoints text = decode_text(accessible_text(entry));
        std::size_t first = text_byte_offset(text, start);
        std::size_t last = text_byte_offset(text, end);
        if (first > last) {
            std::swap(first, last);
        }
        const auto point =
            point_in_window(*snapshot, *node, x, y, coord_type);
        queue_text_scroll(*bridge, TextScrollRequest{
                                       .id = entry.id,
                                       .start = first,
                                       .end = last,
                                       .to_point = true,
                                       .x = point.first,
                                       .y = point.second,
                                   });
        return reply_bool(call, true);
    }

    static int cache_version(sd_bus *, const char *, const char *, const char *,
                             sd_bus_message *reply, void *, sd_bus_error *) {
        return sd_bus_message_append(reply, "u", 2u);
    }

    static int cache_get_items(sd_bus_message *call, void *userdata,
                               sd_bus_error *) {
        auto *bridge = static_cast<AtspiBridge *>(userdata);
        const std::shared_ptr<const BridgeSnapshot> snapshot =
            current_snapshot(*bridge);
        return send_reply(call, [&](sd_bus_message *reply) {
            int r = sd_bus_message_open_container(
                reply, 'a', "((so)(so)(so)iiassusau)");
            if (r < 0) {
                return r;
            }
            if (snapshot) {
                for (std::size_t index = 0; index < snapshot->nodes.size();
                     ++index) {
                    r = append_cache_item(reply, *snapshot, index,
                                          bridge->bus_name_);
                    if (r < 0) {
                        break;
                    }
                }
            }
            return r >= 0 ? sd_bus_message_close_container(reply) : r;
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

const sd_bus_vtable component_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("version", "u", AtspiBridgeOps::component_version, 0, 0),
    SD_BUS_METHOD("Contains", "iiu", "b", AtspiBridgeOps::component_contains,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetAccessibleAtPoint", "iiu", "(so)",
                  AtspiBridgeOps::component_get_accessible_at_point,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetExtents", "u", "(iiii)", AtspiBridgeOps::component_get_extents,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetPosition", "u", "ii", AtspiBridgeOps::component_get_position,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetSize", "", "ii", AtspiBridgeOps::component_get_size,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetLayer", "", "u", AtspiBridgeOps::component_get_layer,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetMDIZOrder", "", "n",
                  AtspiBridgeOps::component_get_mdi_z_order,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GrabFocus", "", "b", AtspiBridgeOps::component_grab_focus,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetAlpha", "", "d", AtspiBridgeOps::component_get_alpha,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SetExtents", "iiiiu", "b",
                  AtspiBridgeOps::component_set_extents,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SetPosition", "iiu", "b",
                  AtspiBridgeOps::component_set_position,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SetSize", "ii", "b", AtspiBridgeOps::component_set_size,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ScrollTo", "u", "b", AtspiBridgeOps::component_scroll_to,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ScrollToPoint", "uii", "b",
                  AtspiBridgeOps::component_scroll_to_point,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

const sd_bus_vtable action_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("version", "u", AtspiBridgeOps::action_version, 0, 0),
    SD_BUS_PROPERTY("NActions", "i", AtspiBridgeOps::action_n_actions, 0, 0),
    SD_BUS_METHOD("GetDescription", "i", "s",
                  AtspiBridgeOps::action_get_description,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetName", "i", "s", AtspiBridgeOps::action_get_name,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetLocalizedName", "i", "s",
                  AtspiBridgeOps::action_get_localized_name,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetKeyBinding", "i", "s",
                  AtspiBridgeOps::action_get_key_binding,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetActions", "", "a(sss)",
                  AtspiBridgeOps::action_get_actions, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("DoAction", "i", "b", AtspiBridgeOps::action_do_action,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

const sd_bus_vtable value_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("version", "u", AtspiBridgeOps::value_version, 0, 0),
    SD_BUS_PROPERTY("MinimumValue", "d", AtspiBridgeOps::get_value_minimum, 0, 0),
    SD_BUS_PROPERTY("MaximumValue", "d", AtspiBridgeOps::get_value_maximum, 0, 0),
    SD_BUS_PROPERTY("MinimumIncrement", "d", AtspiBridgeOps::get_value_increment, 0,
                    0),
    SD_BUS_WRITABLE_PROPERTY("CurrentValue", "d", AtspiBridgeOps::get_value_current,
                             AtspiBridgeOps::set_value_current, 0,
                             SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_PROPERTY("Text", "s", AtspiBridgeOps::get_value_text, 0, 0),
    SD_BUS_VTABLE_END,
};

const sd_bus_vtable text_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("version", "u", AtspiBridgeOps::text_version, 0, 0),
    SD_BUS_PROPERTY("CharacterCount", "i", AtspiBridgeOps::text_character_count, 0, 0),
    SD_BUS_PROPERTY("CaretOffset", "i", AtspiBridgeOps::text_caret_offset, 0, 0),
    SD_BUS_METHOD("GetStringAtOffset", "iu", "sii",
                  AtspiBridgeOps::text_get_string_at_offset,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetText", "ii", "s", AtspiBridgeOps::text_get_text,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SetCaretOffset", "i", "b",
                  AtspiBridgeOps::text_set_caret_offset, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetTextBeforeOffset", "iu", "sii",
                  AtspiBridgeOps::text_get_text_before, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetTextAtOffset", "iu", "sii",
                  AtspiBridgeOps::text_get_text_at, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetTextAfterOffset", "iu", "sii",
                  AtspiBridgeOps::text_get_text_after, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetCharacterAtOffset", "i", "i",
                  AtspiBridgeOps::text_get_character_at_offset,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetAttributeValue", "is", "s",
                  AtspiBridgeOps::text_get_attribute_value,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetAttributes", "i", "a{ss}ii",
                  AtspiBridgeOps::text_get_attributes, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetDefaultAttributes", "", "a{ss}",
                  AtspiBridgeOps::text_get_default_attributes,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetCharacterExtents", "iu", "iiii",
                  AtspiBridgeOps::text_get_character_extents,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetOffsetAtPoint", "iiu", "i",
                  AtspiBridgeOps::text_get_offset_at_point,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetNSelections", "", "i",
                  AtspiBridgeOps::text_get_n_selections,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetSelection", "i", "ii",
                  AtspiBridgeOps::text_get_selection, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("AddSelection", "ii", "b",
                  AtspiBridgeOps::text_add_selection, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RemoveSelection", "i", "b",
                  AtspiBridgeOps::text_remove_selection,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SetSelection", "iii", "b",
                  AtspiBridgeOps::text_set_selection, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetRangeExtents", "iiu", "iiii",
                  AtspiBridgeOps::text_get_range_extents,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetBoundedRanges", "iiiiuuu", "a(iisv)",
                  AtspiBridgeOps::text_get_bounded_ranges,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetAttributeRun", "ib", "a{ss}ii",
                  AtspiBridgeOps::text_get_attribute_run,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetDefaultAttributeSet", "", "a{ss}",
                  AtspiBridgeOps::text_get_default_attribute_set,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ScrollSubstringTo", "iiu", "b",
                  AtspiBridgeOps::text_scroll_substring_to,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ScrollSubstringToPoint", "iiuii", "b",
                  AtspiBridgeOps::text_scroll_substring_to_point,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

const sd_bus_vtable cache_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("version", "u", AtspiBridgeOps::cache_version, 0, 0),
    SD_BUS_METHOD("GetItems", "", "a((so)(so)(so)iiassusau)",
                  AtspiBridgeOps::cache_get_items, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("AddAccessible", "((so)(so)(so)iiassusau)", 0),
    SD_BUS_SIGNAL("RemoveAccessible", "(so)", 0),
    SD_BUS_SIGNAL("Ready", "", 0),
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

libliui_result AtspiBridge::request_announcement(
    std::uint64_t node_id, std::string_view message, std::uint32_t politeness,
    std::string *error) {
    const auto fail = [&](libliui_result result, const char *text) {
        if (error != nullptr) {
            *error = text;
        }
        return result;
    };
    if (message.empty() || message.size() > kMaxAnnouncementBytes ||
        !valid_announcement_utf8(message)) {
        return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "announcement message must be non-empty valid UTF-8 up to "
                    "4096 bytes");
    }
    if (politeness != LIBLIUI_UI_A11Y_ANNOUNCE_POLITE &&
        politeness != LIBLIUI_UI_A11Y_ANNOUNCE_ASSERTIVE) {
        return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "announcement priority is out of range");
    }
    if (!running_.load()) {
        return fail(LIBLIUI_RESULT_INVALID_STATE,
                    "accessibility bridge is not running");
    }
    PendingAnnouncement request;
    request.politeness = static_cast<std::int32_t>(politeness);
    try {
        if (node_id == 0) {
            request.path = kRootPath;
        } else {
            std::lock_guard lock(snapshot_mutex_);
            if (!snapshot_) {
                return fail(LIBLIUI_RESULT_INVALID_STATE,
                            "no accessibility snapshot is published");
            }
            const auto found = snapshot_->id_index.find(node_id);
            if (found == snapshot_->id_index.end()) {
                return fail(
                    LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "announcement node id is not in the accessibility snapshot");
            }
            request.path = snapshot_->paths[found->second];
        }
        request.message.assign(message);
        {
            std::lock_guard lock(event_mutex_);
            pending_announcements_.push_back(std::move(request));
        }
    } catch (const std::bad_alloc &) {
        return fail(LIBLIUI_RESULT_OUT_OF_MEMORY, "cannot queue announcement");
    } catch (...) {
        return fail(LIBLIUI_RESULT_INTERNAL, "cannot queue announcement");
    }
    if (!stopping_.load() && wake_fd_ >= 0) {
        const std::uint64_t one = 1;
        (void)::write(wake_fd_, &one, sizeof(one));
    }
    return LIBLIUI_RESULT_OK;
}

void AtspiBridge::emit_announcement(const std::string &path,
                                    const std::string &message,
                                    std::int32_t politeness) {
    BridgeEvent event;
    event.kind = BridgeEvent::Kind::announcement;
    event.path = path;
    event.minor = "announcement";
    event.detail1 = politeness;
    event.text_value = message;
    (void)emit_event(bus_, bus_name_, event);
}

void AtspiBridge::schedule_announcement_timer(std::uint64_t now_ms) {
    if (announce_timer_ == nullptr) {
        return;
    }
    if (queued_announcements_.empty()) {
        (void)sd_event_source_set_enabled(announce_timer_, SD_EVENT_OFF);
        return;
    }
    std::uint64_t due = queued_announcements_.front().second.due_ms;
    for (const auto &entry : queued_announcements_) {
        due = std::min(due, entry.second.due_ms);
    }
    const std::uint64_t delay_us =
        (due > now_ms ? due - now_ms : 0) * 1000u;
    (void)sd_event_source_set_time_relative(announce_timer_, delay_us);
    (void)sd_event_source_set_enabled(announce_timer_, SD_EVENT_ONESHOT);
}

void AtspiBridge::flush_announcements() {
    std::vector<PendingAnnouncement> submissions;
    {
        std::lock_guard lock(event_mutex_);
        submissions.swap(pending_announcements_);
    }
    const std::uint64_t now = monotonic_ms();
    for (const PendingAnnouncement &request : submissions) {
        if (request.politeness >=
            static_cast<std::int32_t>(LIBLIUI_UI_A11Y_ANNOUNCE_ASSERTIVE)) {
            emit_announcement(request.path, request.message,
                              request.politeness);
            continue;
        }
        const auto found = std::find_if(
            queued_announcements_.begin(), queued_announcements_.end(),
            [&](const auto &entry) { return entry.first == request.path; });
        if (found == queued_announcements_.end()) {
            queued_announcements_.push_back(
                {request.path, QueuedAnnouncement{
                                   request.message,
                                   now + announce_window_ms_}});
        } else {
            found->second.message = request.message;
        }
    }
    for (auto it = queued_announcements_.begin();
         it != queued_announcements_.end();) {
        if (it->second.due_ms <= now) {
            emit_announcement(
                it->first, it->second.message,
                static_cast<std::int32_t>(
                    LIBLIUI_UI_A11Y_ANNOUNCE_POLITE));
            it = queued_announcements_.erase(it);
        } else {
            ++it;
        }
    }
    schedule_announcement_timer(now);
}

void AtspiBridge::update(const std::vector<AccessibleNode> &nodes) {
    auto snapshot = std::make_shared<BridgeSnapshot>();
    snapshot->nodes = nodes;
    snapshot->paths.reserve(nodes.size());
    std::unordered_map<std::string, std::size_t> occurrences;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        std::string key = stable_node_key(nodes[i]);
        auto &count = occurrences[key];
        if (count > 0) {
            key += "_" + std::to_string(count);
        }
        ++count;
        snapshot->paths.push_back(node_path_from_key(key));
        snapshot->path_index.emplace(snapshot->paths.back(), i);
        snapshot->children[nodes[i].parent].push_back(i);
        if (nodes[i].id != 0) {
            snapshot->id_index.try_emplace(nodes[i].id, i);
        }
    }

    std::vector<BridgeEvent> events;
    {
        std::lock_guard lock(snapshot_mutex_);
        if (running_.load()) {
            const std::shared_ptr<const BridgeSnapshot> new_snapshot = snapshot;
            if (snapshot_) {
                events = make_events(*snapshot_, *snapshot);
            }
            std::vector<BridgeEvent> cache_events =
                make_cache_events(snapshot_.get(), new_snapshot);
            for (BridgeEvent &event : cache_events) {
                events.push_back(std::move(event));
            }
            if (!cache_ready_sent_) {
                BridgeEvent ready;
                ready.kind = BridgeEvent::Kind::cache_ready;
                events.push_back(std::move(ready));
                cache_ready_sent_ = true;
            }
        }
        snapshot_ = std::move(snapshot);
    }
    if (!events.empty()) {
        {
            std::lock_guard lock(event_mutex_);
            for (BridgeEvent &event : events) {
                pending_events_.push_back(std::move(event));
            }
        }
        if (!stopping_.load() && wake_fd_ >= 0) {
            const std::uint64_t one = 1;
            (void)::write(wake_fd_, &one, sizeof(one));
        }
    }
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
    stopping_ = false;
    {
        std::lock_guard lock(snapshot_mutex_);
        snapshot_.reset();
    }
    {
        std::lock_guard lock(event_mutex_);
        pending_events_.clear();
    }
    {
        std::lock_guard lock(activation_mutex_);
        pending_activations_.clear();
    }
    {
        std::lock_guard lock(action_mutex_);
        pending_actions_.clear();
    }
    {
        std::lock_guard lock(value_mutex_);
        pending_values_.clear();
    }
    {
        std::lock_guard lock(text_selection_mutex_);
        pending_text_selections_.clear();
    }
    {
        std::lock_guard lock(text_scroll_mutex_);
        pending_text_scrolls_.clear();
    }
    cache_ready_sent_ = false;
    auto fail = [&](const std::string &message) {
        if (error != nullptr) {
            *error = message;
        }
        if (wake_fd_ >= 0) {
            ::close(wake_fd_);
            wake_fd_ = -1;
        }
        if (activation_fd_ >= 0) {
            ::close(activation_fd_);
            activation_fd_ = -1;
        }
        if (value_fd_ >= 0) {
            ::close(value_fd_);
            value_fd_ = -1;
        }
        if (text_selection_fd_ >= 0) {
            ::close(text_selection_fd_);
            text_selection_fd_ = -1;
        }
        if (text_scroll_fd_ >= 0) {
            ::close(text_scroll_fd_);
            text_scroll_fd_ = -1;
        }
        {
            std::lock_guard lock(event_mutex_);
            pending_announcements_.clear();
        }
        queued_announcements_.clear();
        announce_timer_ = nullptr;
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
    if ((r = sd_bus_add_object_vtable(bus_, nullptr, kCachePath,
                                      "org.a11y.atspi.Cache",
                                      cache_vtable, this)) < 0) {
        return fail("cannot export accessibility cache: " +
                    std::to_string(r));
    }
    if ((r = sd_bus_add_fallback_vtable(
             bus_, nullptr, kFallbackPrefix, "org.a11y.atspi.Accessible",
             accessible_vtable, &AtspiBridgeOps::find_node, this)) < 0) {
        return fail("cannot export node accessible: " + std::to_string(r));
    }
    if ((r = sd_bus_add_fallback_vtable(
             bus_, nullptr, kFallbackPrefix, "org.a11y.atspi.Component",
             component_vtable, &AtspiBridgeOps::find_node, this)) < 0) {
        return fail("cannot export node component: " + std::to_string(r));
    }
    if ((r = sd_bus_add_fallback_vtable(
             bus_, nullptr, kFallbackPrefix, "org.a11y.atspi.Action",
             action_vtable, &AtspiBridgeOps::find_node, this)) < 0) {
        return fail("cannot export node action: " + std::to_string(r));
    }
    if ((r = sd_bus_add_fallback_vtable(
             bus_, nullptr, kFallbackPrefix, "org.a11y.atspi.Value",
             value_vtable, &AtspiBridgeOps::find_node, this)) < 0) {
        return fail("cannot export node value: " + std::to_string(r));
    }
    if ((r = sd_bus_add_fallback_vtable(
             bus_, nullptr, kFallbackPrefix, "org.a11y.atspi.Text",
             text_vtable, &AtspiBridgeOps::find_node, this)) < 0) {
        return fail("cannot export node text: " + std::to_string(r));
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
    if ((r = sd_event_add_time_relative(event_, &announce_timer_,
                                        CLOCK_MONOTONIC, 0, 0,
                                        &AtspiBridgeOps::announce_timer,
                                        this)) < 0 ||
        (r = sd_event_source_set_enabled(announce_timer_, SD_EVENT_OFF)) < 0) {
        return fail("cannot create accessibility announcement timer");
    }
    activation_fd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (activation_fd_ < 0) {
        return fail("cannot create accessibility activation fd");
    }
    value_fd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (value_fd_ < 0) {
        return fail("cannot create accessibility value fd");
    }
    text_selection_fd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (text_selection_fd_ < 0) {
        return fail("cannot create accessibility text selection fd");
    }
    text_scroll_fd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (text_scroll_fd_ < 0) {
        return fail("cannot create accessibility text scroll fd");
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
    try {
        thread_ = std::thread(&AtspiBridge::thread_main, this);
    } catch (const std::system_error &) {
        running_ = false;
        return fail("cannot start accessibility thread");
    }
    return true;
}

void AtspiBridge::stop() {
    if (thread_.joinable()) {
        stopping_ = true;
        if (wake_fd_ >= 0) {
            const std::uint64_t one = 1;
            (void)::write(wake_fd_, &one, sizeof(one));
        }
        thread_.join();
    }
    running_ = false;
    registered_ = false;
    stopping_ = false;
    {
        std::lock_guard lock(event_mutex_);
        pending_events_.clear();
        pending_announcements_.clear();
    }
    queued_announcements_.clear();
    {
        std::lock_guard lock(activation_mutex_);
        pending_activations_.clear();
    }
    {
        std::lock_guard lock(action_mutex_);
        pending_actions_.clear();
    }
    {
        std::lock_guard lock(value_mutex_);
        pending_values_.clear();
    }
    {
        std::lock_guard lock(text_selection_mutex_);
        pending_text_selections_.clear();
    }
    {
        std::lock_guard lock(text_scroll_mutex_);
        pending_text_scrolls_.clear();
    }
    cache_ready_sent_ = false;
    wake_source_ = nullptr;
    announce_timer_ = nullptr;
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
    if (activation_fd_ >= 0) {
        ::close(activation_fd_);
        activation_fd_ = -1;
    }
    if (value_fd_ >= 0) {
        ::close(value_fd_);
        value_fd_ = -1;
    }
    if (text_selection_fd_ >= 0) {
        ::close(text_selection_fd_);
        text_selection_fd_ = -1;
    }
    if (text_scroll_fd_ >= 0) {
        ::close(text_scroll_fd_);
        text_scroll_fd_ = -1;
    }
}

std::vector<std::uint64_t> AtspiBridge::take_activation_requests() {
    std::lock_guard lock(activation_mutex_);
    std::vector<std::uint64_t> result;
    result.swap(pending_activations_);
    if (activation_fd_ >= 0) {
        std::uint64_t value = 0;
        (void)::read(activation_fd_, &value, sizeof(value));
    }
    return result;
}

std::vector<ActionRequest> AtspiBridge::take_action_requests() {
    std::lock_guard lock(action_mutex_);
    std::vector<ActionRequest> result;
    result.swap(pending_actions_);
    if (activation_fd_ >= 0) {
        std::uint64_t value = 0;
        (void)::read(activation_fd_, &value, sizeof(value));
    }
    return result;
}

std::vector<ValueRequest> AtspiBridge::take_value_requests() {
    std::lock_guard lock(value_mutex_);
    std::vector<ValueRequest> result;
    result.swap(pending_values_);
    if (value_fd_ >= 0) {
        std::uint64_t value = 0;
        (void)::read(value_fd_, &value, sizeof(value));
    }
    return result;
}

std::vector<TextSelectionRequest> AtspiBridge::take_text_selection_requests() {
    std::lock_guard lock(text_selection_mutex_);
    std::vector<TextSelectionRequest> result;
    result.swap(pending_text_selections_);
    if (text_selection_fd_ >= 0) {
        std::uint64_t value = 0;
        (void)::read(text_selection_fd_, &value, sizeof(value));
    }
    return result;
}

std::vector<TextScrollRequest> AtspiBridge::take_text_scroll_requests() {
    std::lock_guard lock(text_scroll_mutex_);
    std::vector<TextScrollRequest> result;
    result.swap(pending_text_scrolls_);
    if (text_scroll_fd_ >= 0) {
        std::uint64_t value = 0;
        (void)::read(text_scroll_fd_, &value, sizeof(value));
    }
    return result;
}

} // namespace libliui::ui::a11y
