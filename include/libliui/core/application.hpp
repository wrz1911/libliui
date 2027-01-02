#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <string_view>
#include <utility>

#include "libliui/core/application.h"
#include "libliui/core/color.h"
#include "libliui/core/color.hpp"
#include "libliui/core/error.hpp"

namespace libliui::core {

enum class Backend : std::uint32_t {
    Headless = LIBLIUI_CORE_BACKEND_HEADLESS,
    Wayland = LIBLIUI_CORE_BACKEND_WAYLAND,
};

enum class EventFlag : std::uint32_t {
    read = LIBLIUI_CORE_EVENT_READ,
    write = LIBLIUI_CORE_EVENT_WRITE,
    error = LIBLIUI_CORE_EVENT_ERROR,
    hangup = LIBLIUI_CORE_EVENT_HANGUP,
};

constexpr EventFlag operator|(EventFlag a, EventFlag b) noexcept {
    return static_cast<EventFlag>(static_cast<std::uint32_t>(a) |
                                  static_cast<std::uint32_t>(b));
}

constexpr EventFlag operator&(EventFlag a, EventFlag b) noexcept {
    return static_cast<EventFlag>(static_cast<std::uint32_t>(a) &
                                  static_cast<std::uint32_t>(b));
}

class Application;

class EventSource {
public:
    EventSource() noexcept = default;
    EventSource(const EventSource &) = delete;
    EventSource &operator=(const EventSource &) = delete;

    EventSource(EventSource &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)),
          state_(std::move(other.state_)) {}

    EventSource &operator=(EventSource &&other) noexcept {
        if (this != &other) {
            (void)cancel();
            handle_ = std::exchange(other.handle_, nullptr);
            state_ = std::move(other.state_);
        }
        return *this;
    }

    ~EventSource() {
        if (handle_ == nullptr) {
            return;
        }
        if (libliui_core_event_source_cancel(handle_) != LIBLIUI_RESULT_OK) {
            // Off-thread destruction is a contract violation; keep the callback
            // state alive rather than leave the registered source with dangling
            // userdata.
            (void)state_.release();
        }
    }

    [[nodiscard]] std::expected<void, Error> cancel() {
        if (handle_ == nullptr) {
            return {};
        }
        const libliui_result result = libliui_core_event_source_cancel(handle_);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        handle_ = nullptr;
        state_.reset();
        return {};
    }

    [[nodiscard]] bool valid() const noexcept {
        return handle_ != nullptr;
    }

    [[nodiscard]] libliui_core_event_source *native_handle() const noexcept {
        return handle_;
    }

private:
    friend class Application;

    struct State {
        std::function<void(EventFlag)> fd;
        std::function<void()> timer;
        std::function<void(std::uint32_t)> color_scheme;
    };

    EventSource(libliui_core_event_source *handle, std::unique_ptr<State> state) noexcept
        : handle_(handle), state_(std::move(state)) {}

    static void LIBLIUI_CALL on_fd(void *userdata, std::uint32_t events) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr) {
            return;
        }
        std::function<void(EventFlag)> callback;
        try {
            callback = state->fd;
        } catch (...) {
            return;
        }
        if (!callback) {
            return;
        }
        try {
            callback(static_cast<EventFlag>(events));
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_timer(void *userdata) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr) {
            return;
        }
        std::function<void()> callback;
        try {
            callback = state->timer;
        } catch (...) {
            return;
        }
        if (!callback) {
            return;
        }
        try {
            callback();
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    static void LIBLIUI_CALL on_color_scheme(void *userdata,
                                             std::uint32_t color_scheme) {
        auto *state = static_cast<State *>(userdata);
        if (state == nullptr) {
            return;
        }
        std::function<void(std::uint32_t)> callback;
        try {
            callback = state->color_scheme;
        } catch (...) {
            return;
        }
        if (!callback) {
            return;
        }
        try {
            callback(color_scheme);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    libliui_core_event_source *handle_ = nullptr;
    std::unique_ptr<State> state_;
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

    Application(Application &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)),
          color_state_(std::move(other.color_state_)) {}

    Application &operator=(Application &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_core_application_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
            color_state_ = std::move(other.color_state_);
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

    struct OutputGeometry {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t scale = 1;
    };

    [[nodiscard]] std::expected<OutputGeometry, Error>
    output_geometry(std::uint32_t index) const {
        libliui_core_output_info info{};
        info.struct_size = sizeof(info);
        const libliui_result r =
            libliui_core_application_get_output_info(handle_, index, &info);
        if (r != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(r));
        }
        return OutputGeometry{info.x, info.y, info.width, info.height,
                              info.scale};
    }

    [[nodiscard]] std::expected<void, Error>
    set_fonts(const libliui_core_font_desc &fonts) {
        return to_expected(
            libliui_core_application_set_fonts(handle_, &fonts));
    }

    [[nodiscard]] std::expected<void, Error> post(libliui_core_task_fn task, void *userdata) {
        return to_expected(libliui_core_application_post(handle_, task, userdata));
    }

    [[nodiscard]] std::expected<EventSource, Error>
    watch_fd(int fd, EventFlag events, std::function<void(EventFlag)> callback) {
        if (!callback) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        auto state = std::make_unique<EventSource::State>();
        state->fd = std::move(callback);
        libliui_core_event_source *handle = nullptr;
        const libliui_result result = libliui_core_application_watch_fd(
            handle_, fd, static_cast<std::uint32_t>(events), &EventSource::on_fd,
            state.get(), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return EventSource{handle, std::move(state)};
    }

    [[nodiscard]] std::expected<EventSource, Error>
    add_timer(std::chrono::nanoseconds delay, std::chrono::nanoseconds interval,
              std::function<void()> callback) {
        if (!callback || delay.count() < 0 || interval.count() < 0) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        auto state = std::make_unique<EventSource::State>();
        state->timer = std::move(callback);
        libliui_core_event_source *handle = nullptr;
        const libliui_result result = libliui_core_application_add_timer(
            handle_, static_cast<std::uint64_t>(delay.count()),
            static_cast<std::uint64_t>(interval.count()), &EventSource::on_timer,
            state.get(), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return EventSource{handle, std::move(state)};
    }

    // Desktop color-scheme preference (libliui_core_color_scheme). Explicit
    // query; the library does not choose a theme from it.
    [[nodiscard]] static std::expected<std::uint32_t, Error>
    read_color_scheme() {
        std::uint32_t scheme = 0;
        const libliui_result result =
            libliui_core_color_scheme_read(&scheme);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return scheme;
    }

    [[nodiscard]] std::expected<EventSource, Error>
    watch_color_scheme(std::function<void(std::uint32_t)> callback) {
        if (!callback) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        auto state = std::make_unique<EventSource::State>();
        state->color_scheme = std::move(callback);
        libliui_core_event_source *handle = nullptr;
        const libliui_result result =
            libliui_core_application_watch_color_scheme(
                handle_, &EventSource::on_color_scheme, state.get(), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return EventSource{handle, std::move(state)};
    }

    [[nodiscard]] std::expected<std::uint32_t, Error> output_count() const {
        std::uint32_t count = 0;
        const libliui_result result =
            libliui_core_application_output_count(handle_, &count);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return count;
    }

    [[nodiscard]] std::expected<std::string_view, Error>
    output_name(std::uint32_t index) const {
        const char *name = nullptr;
        std::uint32_t length = 0;
        const libliui_result result =
            libliui_core_application_output_name(handle_, index, &name,
                                                 &length);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return name != nullptr ? std::string_view{name, length}
                               : std::string_view{};
    }

    [[nodiscard]] std::expected<void, Error>
    query_output_color(
        std::uint32_t index,
        std::function<void(const OutputColorEvent &)> callback) {
        if (!callback) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        auto state = std::make_unique<ColorCallbackState>();
        state->callback = std::move(callback);
        const libliui_result result =
            libliui_core_application_query_output_color(
                handle_, index, &Application::on_output_color, state.get());
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        color_state_ = std::move(state);
        return {};
    }

    [[nodiscard]] libliui_core_application *native_handle() const noexcept {
        return handle_;
    }

private:
    struct ColorCallbackState {
        std::function<void(const OutputColorEvent &)> callback;
    };

    static void LIBLIUI_CALL on_output_color(
        libliui_core_application *,
        const libliui_core_output_color_event *event, void *userdata) {
        auto *state = static_cast<ColorCallbackState *>(userdata);
        if (state == nullptr || event == nullptr || !state->callback) {
            return;
        }
        try {
            OutputColorEvent output;
            output.output_index = event->output_index;
            output.ready = event->type == LIBLIUI_CORE_OUTPUT_COLOR_READY;
            output.cause = event->cause;
            if (event->output_name != nullptr &&
                event->output_name_length != 0) {
                output.output_name.assign(event->output_name,
                                          event->output_name_length);
            }
            output.fields = event->fields;
            output.primaries_named = event->primaries_named;
            for (std::size_t i = 0; i < output.primaries.size(); ++i) {
                output.primaries[i] = event->primaries[i];
                output.target_primaries[i] = event->target_primaries[i];
            }
            output.transfer_named = event->transfer_named;
            output.transfer_power_x10000 = event->transfer_power_x10000;
            output.min_luminance_x10000 = event->min_luminance_x10000;
            output.max_luminance = event->max_luminance;
            output.reference_luminance = event->reference_luminance;
            output.target_min_luminance_x10000 =
                event->target_min_luminance_x10000;
            output.target_max_luminance = event->target_max_luminance;
            output.target_max_cll = event->target_max_cll;
            output.target_max_fall = event->target_max_fall;
            output.icc_size = event->icc_size;
            state->callback(output);
        } catch (...) {
            // A C++ callback must not throw across the C ABI.
        }
    }

    explicit Application(libliui_core_application *handle) noexcept : handle_(handle) {}

    [[nodiscard]] static std::expected<void, Error> to_expected(libliui_result result) {
        if (result == LIBLIUI_RESULT_OK) {
            return {};
        }
        return std::unexpected(make_error(result));
    }

    libliui_core_application *handle_ = nullptr;
    std::unique_ptr<ColorCallbackState> color_state_;
};

} // namespace libliui::core
