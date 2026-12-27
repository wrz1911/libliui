#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/ui/accessibility.h"
#include "libliui/ui/behavior.hpp"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

struct AccessibleControlDesc {
    BehaviorKind kind = BehaviorKind::button;
    std::uint64_t id = 0;
    std::uint64_t parent = 0;
    std::string_view name;
    std::string_view description;
    std::string_view help_text;
    core::Rect bounds{};
    bool focused = false;
    bool focus_visible = false;
    bool disabled = false;
    bool checked = false;
    bool open = false;
    bool host_only = false;
    std::int32_t selected = -1;
    float value = 0.0f;
    float step = 0.0f;
    std::span<const std::uint64_t> item_ids;
    std::span<const std::string_view> item_names;
    std::span<const core::Rect> item_rects;
    std::uint32_t geometry_flags = 0;
    std::uint64_t popup_id = 0;
    core::Rect popup_bounds{};
};

/* Returned nodes borrow strings from desc. The temporary pointer arrays are
 * only used during generation, just like a11y_update/ui_agency_sync calls. */
inline std::expected<std::vector<libliui_ui_a11y_node>, Error>
make_control_accessibility_nodes(const AccessibleControlDesc &desc) {
    const auto valid_length = [](std::string_view text) {
        return text.size() <= std::numeric_limits<std::uint32_t>::max();
    };
    if (!valid_length(desc.name) || !valid_length(desc.description) ||
        !valid_length(desc.help_text) ||
        desc.item_ids.size() > std::numeric_limits<std::uint32_t>::max() ||
        desc.item_names.size() != desc.item_ids.size() ||
        (!desc.item_rects.empty() &&
         desc.item_rects.size() != desc.item_ids.size())) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    std::vector<const char *> item_names(desc.item_names.size());
    std::vector<std::uint32_t> item_name_lengths(desc.item_names.size());
    std::vector<libliui_rect> item_rects(desc.item_rects.size());
    for (std::size_t i = 0; i < desc.item_names.size(); ++i) {
        if (!valid_length(desc.item_names[i])) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        item_names[i] = desc.item_names[i].empty()
                            ? nullptr
                            : desc.item_names[i].data();
        item_name_lengths[i] =
            static_cast<std::uint32_t>(desc.item_names[i].size());
    }
    for (std::size_t i = 0; i < desc.item_rects.size(); ++i) {
        const auto &rect = desc.item_rects[i];
        item_rects[i] = libliui_rect{rect.x, rect.y, rect.width, rect.height};
    }
    libliui_ui_a11y_control_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.kind = static_cast<std::uint32_t>(desc.kind);
    public_desc.id = desc.id;
    public_desc.parent = desc.parent;
    public_desc.name = desc.name.empty() ? nullptr : desc.name.data();
    public_desc.name_length = static_cast<std::uint32_t>(desc.name.size());
    public_desc.description =
        desc.description.empty() ? nullptr : desc.description.data();
    public_desc.description_length =
        static_cast<std::uint32_t>(desc.description.size());
    public_desc.help_text =
        desc.help_text.empty() ? nullptr : desc.help_text.data();
    public_desc.help_text_length =
        static_cast<std::uint32_t>(desc.help_text.size());
    public_desc.bounds = libliui_rect{desc.bounds.x, desc.bounds.y,
                                      desc.bounds.width, desc.bounds.height};
    public_desc.focused = desc.focused;
    public_desc.focus_visible = desc.focus_visible;
    public_desc.disabled = desc.disabled;
    public_desc.checked = desc.checked;
    public_desc.open = desc.open;
    public_desc.host_only = desc.host_only;
    public_desc.selected = desc.selected;
    public_desc.value = desc.value;
    public_desc.step = desc.step;
    public_desc.item_count =
        static_cast<std::uint32_t>(desc.item_ids.size());
    public_desc.item_ids = desc.item_ids.empty() ? nullptr
                                                 : desc.item_ids.data();
    public_desc.item_names = item_names.empty() ? nullptr : item_names.data();
    public_desc.item_name_lengths = item_name_lengths.empty()
                                        ? nullptr
                                        : item_name_lengths.data();
    public_desc.item_rects = item_rects.empty() ? nullptr : item_rects.data();
    public_desc.popup_id = desc.popup_id;
    public_desc.popup_bounds = libliui_rect{
        desc.popup_bounds.x, desc.popup_bounds.y, desc.popup_bounds.width,
        desc.popup_bounds.height};
    public_desc.geometry_flags = desc.geometry_flags;
    std::uint32_t count = 0;
    libliui_result result = libliui_ui_a11y_make_control_nodes(
        &public_desc, nullptr, 0, &count);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    std::vector<libliui_ui_a11y_node> nodes(count);
    result = libliui_ui_a11y_make_control_nodes(
        &public_desc, nodes.empty() ? nullptr : nodes.data(),
        static_cast<std::uint32_t>(nodes.size()), &count);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return nodes;
}

class AccessibilityBridge {
public:
    AccessibilityBridge(const AccessibilityBridge &) = delete;
    AccessibilityBridge &operator=(const AccessibilityBridge &) = delete;

    AccessibilityBridge(AccessibilityBridge &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)) {}

    AccessibilityBridge &
    operator=(AccessibilityBridge &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_ui_a11y_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    ~AccessibilityBridge() {
        if (handle_ != nullptr) {
            libliui_ui_a11y_destroy(handle_);
        }
    }

    [[nodiscard]] static std::expected<AccessibilityBridge, Error>
    create(std::string_view application_name = "libliui") {
        libliui_ui_a11y_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.application_name = application_name.empty()
                                    ? nullptr
                                    : application_name.data();
        desc.application_name_length =
            static_cast<std::uint32_t>(application_name.size());
        libliui_ui_a11y *handle = nullptr;
        const libliui_result result =
            libliui_ui_a11y_create(&desc, &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return AccessibilityBridge{handle};
    }

    [[nodiscard]] std::expected<void, Error> start() const {
        return to_expected(libliui_ui_a11y_start(handle_));
    }

    void stop() const {
        libliui_ui_a11y_stop(handle_);
    }

    [[nodiscard]] std::expected<void, Error>
    update(std::span<const libliui_ui_a11y_node> nodes) const {
        return to_expected(libliui_ui_a11y_update(
            handle_, nodes.data(), static_cast<std::uint32_t>(nodes.size())));
    }

    /* Queues an AT-SPI announcement; see libliui_ui_a11y_announce. */
    [[nodiscard]] std::expected<void, Error>
    announce(std::uint64_t node_id, std::string_view message,
             libliui_ui_a11y_announce_priority priority =
                 LIBLIUI_UI_A11Y_ANNOUNCE_POLITE) const {
        if (message.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_ui_a11y_announce(
            handle_, node_id, message.empty() ? nullptr : message.data(),
            static_cast<std::uint32_t>(message.size()), priority));
    }

    void take_activation_requests(
        const std::function<void(std::uint64_t)> &callback) const {
        struct Context {
            const std::function<void(std::uint64_t)> *callback;
        };
        Context context{&callback};
        libliui_ui_a11y_take_activation_requests(
            handle_,
            [](void *userdata, std::uint64_t id) {
                const auto *context = static_cast<Context *>(userdata);
                if (context != nullptr && context->callback != nullptr &&
                    *context->callback) {
                    (*context->callback)(id);
                }
            },
            &context);
    }

    void take_action_requests(
        const std::function<void(std::uint64_t, std::uint32_t,
                                 std::string_view)> &callback) const {
        struct Context {
            const std::function<void(std::uint64_t, std::uint32_t,
                                     std::string_view)> *callback;
        };
        Context context{&callback};
        libliui_ui_a11y_take_action_requests(
            handle_,
            [](void *userdata, std::uint64_t id, std::uint32_t index,
               const char *name) {
                const auto *context = static_cast<Context *>(userdata);
                if (context != nullptr && context->callback != nullptr &&
                    *context->callback) {
                    (*context->callback)(id, index,
                                         name == nullptr ? "" : name);
                }
            },
            &context);
    }

    void take_value_requests(
        const std::function<void(std::uint64_t, double)> &callback) const {
        struct Context {
            const std::function<void(std::uint64_t, double)> *callback;
        };
        Context context{&callback};
        libliui_ui_a11y_take_value_requests(
            handle_,
            [](void *userdata, std::uint64_t id, double value) {
                const auto *context = static_cast<Context *>(userdata);
                if (context != nullptr && context->callback != nullptr &&
                    *context->callback) {
                    (*context->callback)(id, value);
                }
            },
            &context);
    }

    void take_text_selection_requests(
        const std::function<void(std::uint64_t, std::uint32_t,
                                 std::uint32_t)> &callback) const {
        struct Context {
            const std::function<void(std::uint64_t, std::uint32_t,
                                     std::uint32_t)> *callback;
        };
        Context context{&callback};
        libliui_ui_a11y_take_text_selection_requests(
            handle_,
            [](void *userdata, std::uint64_t id, std::uint32_t caret,
               std::uint32_t anchor) {
                const auto *context = static_cast<Context *>(userdata);
                if (context != nullptr && context->callback != nullptr &&
                    *context->callback) {
                    (*context->callback)(id, caret, anchor);
                }
            },
            &context);
    }

    void take_text_scroll_requests(
        const std::function<void(std::uint64_t, std::uint32_t,
                                 std::uint32_t, std::uint32_t,
                                 std::uint32_t, std::int32_t,
                                 std::int32_t)> &callback) const {
        struct Context {
            const std::function<void(std::uint64_t, std::uint32_t,
                                     std::uint32_t, std::uint32_t,
                                     std::uint32_t, std::int32_t,
                                     std::int32_t)> *callback;
        };
        Context context{&callback};
        libliui_ui_a11y_take_text_scroll_requests(
            handle_,
            [](void *userdata, std::uint64_t id, std::uint32_t start,
               std::uint32_t end, std::uint32_t type,
               std::uint32_t to_point, std::int32_t x, std::int32_t y) {
                const auto *context = static_cast<Context *>(userdata);
                if (context != nullptr && context->callback != nullptr &&
                    *context->callback) {
                    (*context->callback)(id, start, end, type, to_point,
                                         x, y);
                }
            },
            &context);
    }

private:
    explicit AccessibilityBridge(libliui_ui_a11y *handle) noexcept
        : handle_(handle) {}
    libliui_ui_a11y *handle_ = nullptr;
};

} // namespace libliui::ui
