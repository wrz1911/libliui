#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/error.hpp"
#include "libliui/core/window.h"

namespace libliui::core {

class Window {
public:
    struct Options {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::string title;
    };

    struct Callbacks {
        std::function<void(Canvas &)> frame;
        std::function<void()> close;
    };

    [[nodiscard]] static std::expected<Window, Error>
    create(const Application &application, const Options &options, Callbacks callbacks = {}) {
        if (options.title.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }

        auto state = std::make_unique<State>();
        state->callbacks = std::move(callbacks);

        libliui_core_window_callbacks c_callbacks{};
        c_callbacks.struct_size = sizeof(c_callbacks);
        if (state->callbacks.frame) {
            c_callbacks.frame = &Window::on_frame;
            c_callbacks.frame_userdata = state.get();
        }
        if (state->callbacks.close) {
            c_callbacks.close = &Window::on_close;
            c_callbacks.close_userdata = state.get();
        }

        libliui_core_window_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.width = options.width;
        desc.height = options.height;
        desc.title = options.title.empty() ? nullptr : options.title.data();
        desc.title_length = static_cast<std::uint32_t>(options.title.size());

        libliui_core_window *handle = nullptr;
        const libliui_result result =
            libliui_core_window_create(application.native_handle(), &desc, &c_callbacks, &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Window(handle, std::move(state));
    }

    Window(const Window &) = delete;
    Window &operator=(const Window &) = delete;

    Window(Window &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)), state_(std::move(other.state_)) {}

    Window &operator=(Window &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_core_window_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
            state_ = std::move(other.state_);
        }
        return *this;
    }

    ~Window() {
        if (handle_ != nullptr) {
            libliui_core_window_destroy(handle_);
        }
    }

    [[nodiscard]] std::expected<void, Error> request_frame() const {
        return to_expected(libliui_core_window_request_frame(handle_));
    }

    [[nodiscard]] std::expected<void, Error> set_title(std::string_view title) const {
        if (title.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_core_window_set_title(
            handle_, title.data(), static_cast<std::uint32_t>(title.size())));
    }

    [[nodiscard]] libliui_core_window *native_handle() const noexcept {
        return handle_;
    }

private:
    struct State {
        Callbacks callbacks;
    };

    static void LIBLIUI_CALL on_frame(libliui_core_window *, libliui_core_canvas *canvas, void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || !state->callbacks.frame) {
            return;
        }
        try {
            Canvas wrapper{canvas};
            state->callbacks.frame(wrapper);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_close(void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr || !state->callbacks.close) {
            return;
        }
        try {
            state->callbacks.close();
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    Window(libliui_core_window *handle, std::unique_ptr<State> state) noexcept
    : handle_(handle), state_(std::move(state)) {}

    libliui_core_window *handle_ = nullptr;
    std::unique_ptr<State> state_;
};

} // namespace libliui::core
