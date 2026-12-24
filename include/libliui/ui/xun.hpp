#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "libliui/ui/error.hpp"
#include "libliui/ui/theme.hpp"
#include "libliui/ui/xun.h"

namespace libliui::ui {

class XunSession {
public:
    XunSession(const XunSession &) = delete;
    XunSession &operator=(const XunSession &) = delete;

    XunSession(XunSession &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)) {}

    XunSession &operator=(XunSession &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) libliui_ui_xun_destroy(handle_);
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    ~XunSession() {
        if (handle_ != nullptr) libliui_ui_xun_destroy(handle_);
    }

    [[nodiscard]] static std::expected<XunSession, Error>
    create(ThemeKind kind = ThemeKind::dark) {
        libliui_ui_xun *handle = nullptr;
        const libliui_result result = libliui_ui_xun_create(
            static_cast<std::uint32_t>(kind), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return XunSession(handle);
    }

    [[nodiscard]] std::expected<std::string, Error>
    run(std::string_view request) const {
        if (handle_ == nullptr ||
            request.size() > 16u * 1024u * 1024u) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        char *json = nullptr;
        std::uint32_t length = 0;
        const libliui_result result = libliui_ui_xun_run_json(
            handle_, request.empty() ? nullptr : request.data(),
            static_cast<std::uint32_t>(request.size()), &json, &length);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        std::unique_ptr<char, void (*)(char *)> owned(
            json, &libliui_ui_xun_json_free);
        return std::string(json, length);
    }

    [[nodiscard]] libliui_ui_xun *native_handle() const noexcept {
        return handle_;
    }

private:
    explicit XunSession(libliui_ui_xun *handle) noexcept : handle_(handle) {}
    libliui_ui_xun *handle_ = nullptr;
};

} // namespace libliui::ui
