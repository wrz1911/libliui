#pragma once

#include <cerrno>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/unix/unix.h"

// The public C ABI is libliui_unix_*. The C++ namespace is "native" rather
// than "unix" because some system headers define unix as a feature macro.
namespace libliui::native {

struct Error {
    libliui_result code = LIBLIUI_RESULT_INTERNAL;
    std::string_view message;
};

[[nodiscard]] inline Error make_error(libliui_result code) noexcept {
    return Error{code, std::string_view{libliui_unix_result_message(code)}};
}

struct RunResult {
    std::int32_t exit_code = 0;
    std::int32_t term_signal = 0;
    bool timed_out = false;
    bool truncated = false;
    std::string stdout_text;
    std::string stderr_text;
};

using StreamCallback = std::function<bool(bool stderr,
                                          std::string_view chunk)>;
using ContinueCallback = std::function<bool()>;
using StartedCallback = std::function<void(std::int32_t pid)>;
using PtyStartedCallback = std::function<void(std::int32_t pid,
                                              std::int32_t master_fd)>;

namespace detail {

struct ResultOwner {
    libliui_unix_run_result value{};

    ResultOwner() { value.struct_size = sizeof(value); }
    ResultOwner(const ResultOwner &) = delete;
    ResultOwner &operator=(const ResultOwner &) = delete;
    ~ResultOwner() { libliui_unix_run_result_destroy(&value); }
};

inline RunResult take_result(libliui_unix_run_result &value) {
    RunResult output;
    output.exit_code = value.exit_code;
    output.term_signal = value.term_signal;
    output.timed_out = value.timed_out;
    output.truncated = value.truncated;
    if (value.stdout_text != nullptr && value.stdout_length != 0) {
        output.stdout_text.assign(value.stdout_text,
                                  value.stdout_length);
    }
    if (value.stderr_text != nullptr && value.stderr_length != 0) {
        output.stderr_text.assign(value.stderr_text,
                                  value.stderr_length);
    }
    return output;
}

inline bool call_stream_callback(StreamCallback &callback,
                                 libliui_unix_stream_kind stream,
                                 const char *data, std::uint32_t length) {
    if (!callback || data == nullptr || length == 0) {
        return true;
    }
    return callback(stream == LIBLIUI_UNIX_STREAM_STDERR,
                    std::string_view(data, length));
}

} // namespace detail

[[nodiscard]] inline std::expected<std::string, Error>
environment_description() {
    char *text = nullptr;
    std::uint32_t length = 0;
    const libliui_result result =
        libliui_unix_environment_describe(&text, &length);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    std::string output;
    if (text != nullptr && length != 0) {
        output.assign(text, length);
    }
    libliui_unix_text_destroy(text);
    return output;
}

[[nodiscard]] inline std::expected<RunResult, Error>
shell_run(std::string_view command, std::uint32_t timeout_ms = 30000) {
    if (command.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    detail::ResultOwner owner;
    const libliui_result result = libliui_unix_shell_run(
        command.data(), static_cast<std::uint32_t>(command.size()),
        timeout_ms, &owner.value);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return detail::take_result(owner.value);
}

[[nodiscard]] inline std::expected<RunResult, Error>
shell_run_stream(std::string_view command, std::uint32_t timeout_ms,
                 StreamCallback callback,
                 ContinueCallback continue_callback = {},
                 std::int32_t stdin_fd = -1,
                 StartedCallback started_callback = {}) {
    if (command.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    detail::ResultOwner owner;
    const auto trampoline =
        +[](void *userdata, libliui_unix_stream_kind stream,
            const char *data, std::uint32_t length) -> bool {
            return detail::call_stream_callback(
                *static_cast<StreamCallback *>(userdata), stream, data,
                length);
        };
    const auto continue_trampoline = +[](void *userdata) -> bool {
        return (*static_cast<ContinueCallback *>(userdata))();
    };
    const auto started_trampoline =
        +[](void *userdata, std::int32_t pid) {
            (*static_cast<StartedCallback *>(userdata))(pid);
        };
    const libliui_result result = libliui_unix_shell_run_stream_io(
        command.data(), static_cast<std::uint32_t>(command.size()),
        timeout_ms, stdin_fd, trampoline, &callback,
        continue_callback ? continue_trampoline : nullptr,
        &continue_callback,
        started_callback ? started_trampoline : nullptr,
        &started_callback, &owner.value);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return detail::take_result(owner.value);
}

/*
 * Run a command on a fresh PTY. The started callback receives a borrowed
 * master fd; duplicate it if input must be written after the call or from
 * another thread. Output is merged into stdout.
 */
[[nodiscard]] inline std::expected<RunResult, Error>
shell_run_pty(std::string_view command,
              std::uint32_t timeout_ms = 30000,
              std::uint32_t rows = 24, std::uint32_t cols = 80,
              StreamCallback callback = {},
              ContinueCallback continue_callback = {},
              PtyStartedCallback started_callback = {}) {
    if (command.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    detail::ResultOwner owner;
    const auto trampoline =
        +[](void *userdata, libliui_unix_stream_kind stream,
            const char *data, std::uint32_t length) -> bool {
            return detail::call_stream_callback(
                *static_cast<StreamCallback *>(userdata), stream, data,
                length);
        };
    const auto continue_trampoline = +[](void *userdata) -> bool {
        return (*static_cast<ContinueCallback *>(userdata))();
    };
    const auto started_trampoline =
        +[](void *userdata, std::int32_t pid, std::int32_t master_fd) {
            (*static_cast<PtyStartedCallback *>(userdata))(pid, master_fd);
        };
    const libliui_result result = libliui_unix_shell_run_pty(
        command.data(), static_cast<std::uint32_t>(command.size()),
        timeout_ms, rows, cols, trampoline, &callback,
        continue_callback ? continue_trampoline : nullptr,
        &continue_callback,
        started_callback ? started_trampoline : nullptr,
        &started_callback, &owner.value);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    return detail::take_result(owner.value);
}

struct PtyExit {
    bool exited = false;
    std::int32_t exit_code = -1;
    std::int32_t term_signal = 0;
};

struct PtySessionOptions {
    std::string program;
    std::vector<std::string> argv;
    std::string cwd;
    std::vector<std::string> env;
    std::uint32_t rows = 24;
    std::uint32_t cols = 80;
};

class PtySession {
public:
    [[nodiscard]] static std::expected<PtySession, Error>
    start(const PtySessionOptions &options) {
        if (options.program.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            options.cwd.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        std::vector<const char *> argv_ptrs;
        if (!options.argv.empty()) {
            argv_ptrs.reserve(options.argv.size() + 1);
            for (const auto &item : options.argv) {
                argv_ptrs.push_back(item.c_str());
            }
            argv_ptrs.push_back(nullptr);
        }
        std::vector<const char *> env_ptrs;
        if (!options.env.empty()) {
            env_ptrs.reserve(options.env.size() + 1);
            for (const auto &item : options.env) {
                env_ptrs.push_back(item.c_str());
            }
            env_ptrs.push_back(nullptr);
        }
        libliui_unix_pty_session_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.program =
            options.program.empty() ? nullptr : options.program.c_str();
        desc.program_length =
            static_cast<std::uint32_t>(options.program.size());
        desc.argv = argv_ptrs.empty() ? nullptr : argv_ptrs.data();
        desc.cwd = options.cwd.empty() ? nullptr : options.cwd.c_str();
        desc.cwd_length = static_cast<std::uint32_t>(options.cwd.size());
        desc.envp = env_ptrs.empty() ? nullptr : env_ptrs.data();
        desc.rows = options.rows;
        desc.cols = options.cols;
        libliui_unix_pty_session *handle = nullptr;
        const libliui_result result =
            libliui_unix_pty_session_start(&desc, &handle);
        if (result != LIBLIUI_RESULT_OK || handle == nullptr) {
            return std::unexpected(make_error(
                result == LIBLIUI_RESULT_OK ? LIBLIUI_RESULT_PLATFORM
                                            : result));
        }
        return PtySession{handle};
    }

    PtySession() noexcept = default;
    PtySession(const PtySession &) = delete;
    PtySession &operator=(const PtySession &) = delete;

    PtySession(PtySession &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)) {}

    PtySession &operator=(PtySession &&other) noexcept {
        if (this != &other) {
            reset();
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    ~PtySession() {
        reset();
    }

    [[nodiscard]] std::int32_t fd() const noexcept {
        return handle_ != nullptr ? libliui_unix_pty_session_fd(handle_) : -1;
    }

    [[nodiscard]] std::int32_t pid() const noexcept {
        return handle_ != nullptr ? libliui_unix_pty_session_pid(handle_) : -1;
    }

    [[nodiscard]] std::expected<void, Error>
    resize(std::uint32_t rows, std::uint32_t cols) {
        if (handle_ == nullptr) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        const libliui_result result =
            libliui_unix_pty_session_resize(handle_, rows, cols);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return {};
    }

    [[nodiscard]] std::expected<void, Error>
    send_signal(std::int32_t signal_number) {
        if (handle_ == nullptr) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        const libliui_result result =
            libliui_unix_pty_session_signal(handle_, signal_number);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return {};
    }

    [[nodiscard]] std::expected<PtyExit, Error> reap() {
        if (handle_ == nullptr) {
            return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        libliui_unix_pty_exit exit{};
        exit.struct_size = sizeof(exit);
        const libliui_result result =
            libliui_unix_pty_session_reap(handle_, &exit);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return PtyExit{exit.exited, exit.exit_code, exit.term_signal};
    }

    [[nodiscard]] libliui_unix_pty_session *native_handle() const noexcept {
        return handle_;
    }

private:
    explicit PtySession(libliui_unix_pty_session *handle) noexcept
        : handle_(handle) {}

    void reset() noexcept {
        if (handle_ != nullptr) {
            libliui_unix_pty_session_destroy(handle_);
            handle_ = nullptr;
        }
    }

    libliui_unix_pty_session *handle_ = nullptr;
};

/*
 * Client for libliui-unixd. It exposes the same environment/shell result
 * shapes as the local functions above. The primitive service protocol is
 * authenticated by the daemon using SO_PEERCRED.
 */
class ServiceClient {
public:
    static std::expected<ServiceClient, Error>
    connect(std::string_view socket_path) {
        if (socket_path.find('\0') != std::string_view::npos) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        const std::string path(socket_path);
        libliui_unix_client *handle = nullptr;
        const libliui_result result =
            libliui_unix_client_connect(path.c_str(), &handle);
        if (result != LIBLIUI_RESULT_OK || handle == nullptr) {
            return std::unexpected(make_error(
                result == LIBLIUI_RESULT_OK
                    ? LIBLIUI_RESULT_PLATFORM
                    : result));
        }
        return ServiceClient(handle);
    }

    ServiceClient(ServiceClient &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)) {}

    ServiceClient &operator=(ServiceClient &&other) noexcept {
        if (this != &other) {
            reset();
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    ServiceClient(const ServiceClient &) = delete;
    ServiceClient &operator=(const ServiceClient &) = delete;

    ~ServiceClient() { reset(); }

    // Non-owning handle for interoperating with the C ABI.
    [[nodiscard]] libliui_unix_client *native_handle() const noexcept {
        return handle_;
    }

    // Read deadline for request/response waits in milliseconds (0 = none).
    [[nodiscard]] libliui_result
    set_timeout_ms(std::uint32_t timeout_ms) const {
        if (handle_ == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        return libliui_unix_client_set_timeout_ms(handle_, timeout_ms);
    }

    // Re-opens the connection to the socket this client came from and
    // repeats hello. Handles/sessions from the old connection are gone.
    [[nodiscard]] std::expected<void, Error> reconnect() const {
        if (handle_ == nullptr) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        const libliui_result result =
            libliui_unix_client_reconnect(handle_);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return {};
    }

    [[nodiscard]] std::expected<std::string, Error>
    environment() const {
        if (handle_ == nullptr) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        char *text = nullptr;
        std::uint32_t length = 0;
        const libliui_result result =
            libliui_unix_client_environment(handle_, &text, &length);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        std::string output;
        if (text != nullptr && length != 0) {
            output.assign(text, length);
        }
        libliui_unix_text_destroy(text);
        return output;
    }

    [[nodiscard]] std::expected<RunResult, Error>
    shell_run(std::string_view command,
              std::uint32_t timeout_ms = 30000) const {
        if (handle_ == nullptr) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        if (command.size() >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        detail::ResultOwner owner;
        const libliui_result result = libliui_unix_client_shell_run(
            handle_, command.data(),
            static_cast<std::uint32_t>(command.size()), timeout_ms,
            &owner.value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return detail::take_result(owner.value);
    }

    [[nodiscard]] std::expected<RunResult, Error>
    shell_run_stream(std::string_view command,
                     std::uint32_t timeout_ms,
                     StreamCallback callback,
                     ContinueCallback continue_callback = {}) const {
        if (handle_ == nullptr) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        if (command.size() >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        detail::ResultOwner owner;
        const auto trampoline =
            +[](void *userdata, libliui_unix_stream_kind stream,
                const char *data, std::uint32_t length) -> bool {
                return detail::call_stream_callback(
                    *static_cast<StreamCallback *>(userdata), stream,
                    data, length);
            };
        const auto continue_trampoline = +[](void *userdata) -> bool {
            return (*static_cast<ContinueCallback *>(userdata))();
        };
        const libliui_result result =
            libliui_unix_client_shell_run_stream_ex(
                handle_, command.data(),
                static_cast<std::uint32_t>(command.size()),
                timeout_ms, trampoline, &callback,
                continue_callback ? continue_trampoline : nullptr,
                &continue_callback, &owner.value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return detail::take_result(owner.value);
    }

    [[nodiscard]] std::expected<std::string, Error>
    request_json(std::string_view request) const {
        if (handle_ == nullptr) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        if (request.size() >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        char *result = nullptr;
        std::uint32_t length = 0;
        errno = 0;
        const libliui_result code =
            libliui_unix_client_request_json(
                handle_, request.data(),
                static_cast<std::uint32_t>(request.size()), &result,
                &length);
        if (code != LIBLIUI_RESULT_OK) {
            if (code == LIBLIUI_RESULT_PLATFORM &&
                errno == ETIMEDOUT) {
                return std::unexpected(
                    Error{code, "request timed out"});
            }
            return std::unexpected(make_error(code));
        }
        std::string output;
        if (result != nullptr && length != 0) {
            output.assign(result, length);
        }
        libliui_unix_text_destroy(result);
        return output;
    }

private:
    explicit ServiceClient(libliui_unix_client *handle) noexcept
        : handle_(handle) {}

    void reset() noexcept {
        if (handle_ != nullptr) {
            libliui_unix_client_destroy(handle_);
            handle_ = nullptr;
        }
    }

    libliui_unix_client *handle_ = nullptr;
};

} // namespace libliui::native
