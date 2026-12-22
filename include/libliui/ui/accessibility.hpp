#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <span>
#include <string_view>
#include <utility>

#include "libliui/ui/accessibility.h"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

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
