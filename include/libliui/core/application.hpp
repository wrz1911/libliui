#pragma once

#include <cstdint>
#include <expected>
#include <utility>

#include "libliui/core/application.h"
#include "libliui/core/error.hpp"

namespace libliui::core {

enum class Backend : std::uint32_t {
    Headless = LIBLIUI_CORE_BACKEND_HEADLESS,
    Wayland = LIBLIUI_CORE_BACKEND_WAYLAND,
};

class Application {
public:
    [[nodiscard]] static std::expected<Application, Error> create(Backend backend) {
        libliui_core_application_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.backend = static_cast<std::uint32_t>(backend);

        libliui_core_application *handle = nullptr;
        const libliui_result result = libliui_core_application_create(&desc, &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return Application{handle};
    }

    Application(const Application &) = delete;
    Application &operator=(const Application &) = delete;

    Application(Application &&other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}

    Application &operator=(Application &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_core_application_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    ~Application() {
        if (handle_ != nullptr) {
            libliui_core_application_destroy(handle_);
        }
    }

    [[nodiscard]] std::expected<void, Error> run() {
        return to_expected(libliui_core_application_run(handle_));
    }

    [[nodiscard]] std::expected<void, Error> stop() {
        return to_expected(libliui_core_application_stop(handle_));
    }

    [[nodiscard]] std::expected<void, Error> post(libliui_core_task_fn task, void *userdata) {
        return to_expected(libliui_core_application_post(handle_, task, userdata));
    }

    [[nodiscard]] libliui_core_application *native_handle() const noexcept {
        return handle_;
    }

private:
    explicit Application(libliui_core_application *handle) noexcept : handle_(handle) {}

    [[nodiscard]] static std::expected<void, Error> to_expected(libliui_result result) {
        if (result == LIBLIUI_RESULT_OK) {
            return {};
        }
        return std::unexpected(make_error(result));
    }

    libliui_core_application *handle_ = nullptr;
};

} // namespace libliui::core
