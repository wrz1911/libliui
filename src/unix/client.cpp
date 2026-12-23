// C ABI client for the optional libliui-unixd service.

#include "libliui/unix/unix.h"
#include "libliui/unix/file.h"
#include "core/base64.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <limits>
#include <new>
#include <optional>
#include <poll.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

struct libliui_unix_client {
    int fd = -1;
    std::string buffer;
    // Socket path the client was connected to; kept for reconnect.
    std::string path;
    // Read deadline for request/response waits, milliseconds (0 = none).
    int timeout_ms = 0;
};

namespace {

constexpr std::string_view protocol_name = "libliui-unix/0.1";
constexpr std::size_t max_frame_bytes = 16u * 1024u * 1024u;
constexpr std::size_t max_remote_file_io = 8u * 1024u * 1024u;

std::optional<std::string> base64_decode(std::string_view input) {
    return libliui::base64::decode(input);
}

std::string base64_encode(std::string_view input) {
    return libliui::base64::encode(input);
}

bool wait_writable(int fd,
                   std::chrono::steady_clock::time_point deadline) {
    for (;;) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            errno = ETIMEDOUT;
            return false;
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - now)
                .count();
        pollfd descriptor{fd, POLLOUT, 0};
        const int polled = ::poll(
            &descriptor, 1,
            static_cast<int>(std::max<long long>(1, remaining)));
        if (polled > 0) {
            return true;
        }
        if (polled == 0) {
            continue;
        }
        if (errno != EINTR) {
            return false;
        }
    }
}

bool send_line(int fd, const nlohmann::json &value,
               int timeout_ms = 0) {
    std::string text;
    try {
        text = value.dump();
    } catch (...) {
        return false;
    }
    text.push_back('\n');
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(
                              timeout_ms > 0 ? timeout_ms : 0);
    std::size_t sent = 0;
    while (sent < text.size()) {
        if (timeout_ms > 0 && !wait_writable(fd, deadline)) {
            return false;
        }
        const ssize_t count =
            ::send(fd, text.data() + sent, text.size() - sent,
                   MSG_NOSIGNAL |
                       (timeout_ms > 0 ? MSG_DONTWAIT : 0));
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (timeout_ms > 0 &&
                (errno == EAGAIN || errno == EWOULDBLOCK)) {
                continue;
            }
            return false;
        }
        if (count == 0) {
            return false;
        }
        sent += static_cast<std::size_t>(count);
    }
    return true;
}

bool wait_readable(int fd,
                   std::chrono::steady_clock::time_point deadline) {
    for (;;) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            errno = ETIMEDOUT;
            return false;
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - now)
                .count();
        pollfd descriptor{fd, POLLIN, 0};
        const int polled = ::poll(
            &descriptor, 1,
            static_cast<int>(std::max<long long>(1, remaining)));
        if (polled > 0) {
            return true;
        }
        if (polled == 0) {
            continue;
        }
        if (errno != EINTR) {
            return false;
        }
    }
}

bool read_line(int fd, std::string &buffer, std::string &line,
               int timeout_ms = 0) {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(
                              timeout_ms > 0 ? timeout_ms : 0);
    for (;;) {
        const std::size_t newline = buffer.find('\n');
        if (newline != std::string::npos) {
            line.assign(buffer.data(), newline);
            buffer.erase(0, newline + 1);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            return true;
        }
        if (buffer.size() >= max_frame_bytes) {
            return false;
        }
        if (timeout_ms > 0 && !wait_readable(fd, deadline)) {
            return false;
        }
        char chunk[4096];
        const ssize_t count = ::recv(fd, chunk, sizeof(chunk), 0);
        if (count == 0) {
            return false;
        }
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        buffer.append(chunk, static_cast<std::size_t>(count));
    }
}

enum class InterruptibleLineStatus {
    line,
    eof,
    cancelled,
    error,
};

InterruptibleLineStatus read_line_interruptible(
    int fd, std::string &buffer, std::string &line,
    libliui_unix_shell_continue_fn continue_fn,
    void *continue_userdata) {
    for (;;) {
        const std::size_t newline = buffer.find('\n');
        if (newline != std::string::npos) {
            line.assign(buffer.data(), newline);
            buffer.erase(0, newline + 1);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            return InterruptibleLineStatus::line;
        }
        if (buffer.size() >= max_frame_bytes) {
            return InterruptibleLineStatus::error;
        }
        if (continue_fn != nullptr &&
            !continue_fn(continue_userdata)) {
            return InterruptibleLineStatus::cancelled;
        }
        pollfd descriptor{fd, POLLIN, 0};
        const int polled = ::poll(&descriptor, 1, 100);
        if (polled < 0) {
            if (errno == EINTR) {
                continue;
            }
            return InterruptibleLineStatus::error;
        }
        if (polled == 0) {
            continue;
        }
        char chunk[4096];
        const ssize_t count = ::recv(fd, chunk, sizeof(chunk), 0);
        if (count == 0) {
            return InterruptibleLineStatus::eof;
        }
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            return InterruptibleLineStatus::error;
        }
        buffer.append(chunk, static_cast<std::size_t>(count));
    }
}

libliui_result error_code(int code) {
    if (code == LIBLIUI_RESULT_OK ||
        code == LIBLIUI_RESULT_INVALID_ARGUMENT ||
        code == LIBLIUI_RESULT_UNSUPPORTED ||
        code == LIBLIUI_RESULT_INVALID_STATE ||
        code == LIBLIUI_RESULT_OUT_OF_MEMORY ||
        code == LIBLIUI_RESULT_PLATFORM ||
        code == LIBLIUI_RESULT_INTERNAL) {
        return static_cast<libliui_result>(code);
    }
    return LIBLIUI_RESULT_PLATFORM;
}

std::expected<nlohmann::json, libliui_result>
validate_response(const nlohmann::json &response) {
    if (!response.is_object() || !response.contains("ok") ||
        !response["ok"].is_boolean()) {
        return std::unexpected(LIBLIUI_RESULT_INTERNAL);
    }
    if (!response["ok"].get<bool>()) {
        int code = static_cast<int>(LIBLIUI_RESULT_PLATFORM);
        if (response.contains("code") &&
            response["code"].is_number_integer()) {
            code = response["code"].get<int>();
        }
        return std::unexpected(error_code(code));
    }
    if (!response.contains("result") || !response["result"].is_object()) {
        return std::unexpected(LIBLIUI_RESULT_INTERNAL);
    }
    return response["result"];
}

std::expected<nlohmann::json, libliui_result>
request(libliui_unix_client *client, const nlohmann::json &request_json) {
    if (client == nullptr || client->fd < 0) {
        return std::unexpected(LIBLIUI_RESULT_INVALID_STATE);
    }
    if (!send_line(client->fd, request_json, client->timeout_ms)) {
        return std::unexpected(LIBLIUI_RESULT_PLATFORM);
    }
    std::string line;
    if (!read_line(client->fd, client->buffer, line,
                   client->timeout_ms)) {
        return std::unexpected(LIBLIUI_RESULT_PLATFORM);
    }
    nlohmann::json response;
    try {
        response = nlohmann::json::parse(line);
    } catch (...) {
        return std::unexpected(LIBLIUI_RESULT_INTERNAL);
    }
    return validate_response(response);
}

std::expected<nlohmann::json, libliui_result>
request_detailed(libliui_unix_client *client,
                 const nlohmann::json &request_json,
                 int &remote_error) {
    remote_error = 0;
    if (client == nullptr || client->fd < 0) {
        return std::unexpected(LIBLIUI_RESULT_INVALID_STATE);
    }
    if (!send_line(client->fd, request_json, client->timeout_ms)) {
        remote_error = errno;
        return std::unexpected(LIBLIUI_RESULT_PLATFORM);
    }
    std::string line;
    if (!read_line(client->fd, client->buffer, line,
                   client->timeout_ms)) {
        remote_error = errno;
        return std::unexpected(LIBLIUI_RESULT_PLATFORM);
    }
    nlohmann::json response;
    try {
        response = nlohmann::json::parse(line);
    } catch (...) {
        return std::unexpected(LIBLIUI_RESULT_INTERNAL);
    }
    if (!response.is_object() || !response.contains("ok") ||
        !response["ok"].is_boolean()) {
        return std::unexpected(LIBLIUI_RESULT_INTERNAL);
    }
    if (!response["ok"].get<bool>()) {
        int code = static_cast<int>(LIBLIUI_RESULT_PLATFORM);
        if (response.contains("code") &&
            response["code"].is_number_integer()) {
            code = response["code"].get<int>();
        }
        if (response.contains("errno") &&
            response["errno"].is_number_integer()) {
            remote_error = response["errno"].get<int>();
        }
        return std::unexpected(error_code(code));
    }
    if (!response.contains("result") ||
        !response["result"].is_object()) {
        return std::unexpected(LIBLIUI_RESULT_INTERNAL);
    }
    return response["result"];
}

std::expected<nlohmann::json, libliui_result>
request_streaming(libliui_unix_client *client,
                  const nlohmann::json &request_json,
                  libliui_unix_shell_stream_fn callback,
                  void *userdata,
                  libliui_unix_shell_continue_fn continue_fn,
                  void *continue_userdata) {
    if (client == nullptr || client->fd < 0) {
        return std::unexpected(LIBLIUI_RESULT_INVALID_STATE);
    }
    if (!send_line(client->fd, request_json, client->timeout_ms)) {
        return std::unexpected(LIBLIUI_RESULT_PLATFORM);
    }
    for (;;) {
        std::string line;
        const auto line_status = read_line_interruptible(
            client->fd, client->buffer, line, continue_fn,
            continue_userdata);
        if (line_status == InterruptibleLineStatus::cancelled) {
            (void)::shutdown(client->fd, SHUT_RDWR);
            return std::unexpected(LIBLIUI_RESULT_INVALID_STATE);
        }
        if (line_status != InterruptibleLineStatus::line) {
            return std::unexpected(LIBLIUI_RESULT_PLATFORM);
        }
        nlohmann::json response;
        try {
            response = nlohmann::json::parse(line);
        } catch (...) {
            return std::unexpected(LIBLIUI_RESULT_INTERNAL);
        }
        if (!response.is_object()) {
            return std::unexpected(LIBLIUI_RESULT_INTERNAL);
        }
        if (response.contains("event")) {
            if (!response["event"].is_string()) {
                return std::unexpected(LIBLIUI_RESULT_INTERNAL);
            }
            if (response["event"].get<std::string>() !=
                "shell.output") {
                continue;
            }
            if (!response.contains("stream") ||
                !response["stream"].is_string() ||
                !response.contains("data_base64") ||
                !response["data_base64"].is_string()) {
                return std::unexpected(LIBLIUI_RESULT_INTERNAL);
            }
            const auto data = base64_decode(
                response["data_base64"].get<std::string>());
            if (!data) {
                return std::unexpected(LIBLIUI_RESULT_INTERNAL);
            }
            if (callback != nullptr && !data->empty()) {
                const libliui_unix_stream_kind stream =
                    response["stream"].get<std::string>() == "stderr"
                        ? LIBLIUI_UNIX_STREAM_STDERR
                        : LIBLIUI_UNIX_STREAM_STDOUT;
                if (!callback(userdata, stream, data->data(),
                              static_cast<std::uint32_t>(
                                  data->size()))) {
                    (void)::shutdown(client->fd, SHUT_RDWR);
                    return std::unexpected(
                        LIBLIUI_RESULT_INVALID_STATE);
                }
            }
            continue;
        }
        return validate_response(response);
    }
}

bool allocate_text(const std::string &text, char **out_text,
                   std::uint32_t *out_length) {
    if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
        return false;
    }
    char *memory = static_cast<char *>(std::malloc(text.size() + 1));
    if (memory == nullptr) {
        return false;
    }
    std::memcpy(memory, text.data(), std::size_t(text.size()));
    memory[text.size()] = '\0';
    *out_text = memory;
    if (out_length != nullptr) {
        *out_length = static_cast<std::uint32_t>(text.size());
    }
    return true;
}

libliui_result apply_shell_result(const nlohmann::json &result,
                                  libliui_unix_run_result *out_result) {
    if (!result.contains("exit_code") ||
        !result.contains("term_signal") ||
        !result.contains("timed_out") ||
        !result.contains("truncated") ||
        !result.contains("stdout_base64") ||
        !result.contains("stderr_base64") ||
        !result["exit_code"].is_number_integer() ||
        !result["term_signal"].is_number_integer() ||
        !result["timed_out"].is_boolean() ||
        !result["truncated"].is_boolean() ||
        !result["stdout_base64"].is_string() ||
        !result["stderr_base64"].is_string()) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    const auto stdout =
        base64_decode(result["stdout_base64"].get<std::string>());
    const auto stderr =
        base64_decode(result["stderr_base64"].get<std::string>());
    if (!stdout || !stderr) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    out_result->exit_code = result["exit_code"].get<std::int32_t>();
    out_result->term_signal =
        result["term_signal"].get<std::int32_t>();
    out_result->timed_out = result["timed_out"].get<bool>();
    out_result->truncated = result["truncated"].get<bool>();
    if (!allocate_text(*stdout, &out_result->stdout_text,
                       &out_result->stdout_length) ||
        !allocate_text(*stderr, &out_result->stderr_text,
                       &out_result->stderr_length)) {
        libliui_unix_run_result_destroy(out_result);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    return LIBLIUI_RESULT_OK;
}

libliui_result shell_stream_impl(
    libliui_unix_client *client, const char *command,
    uint32_t command_length, uint32_t timeout_ms,
    libliui_unix_shell_stream_fn callback, void *userdata,
    libliui_unix_shell_continue_fn continue_fn,
    void *continue_userdata, libliui_unix_run_result *out_result) {
    if (out_result == nullptr ||
        out_result->struct_size < sizeof(*out_result) ||
        (command == nullptr && command_length != 0)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_result->exit_code = -1;
    out_result->term_signal = 0;
    out_result->timed_out = false;
    out_result->truncated = false;
    out_result->stdout_text = nullptr;
    out_result->stdout_length = 0;
    out_result->stderr_text = nullptr;
    out_result->stderr_length = 0;
    if (client == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        nlohmann::json request_json;
        request_json["op"] = "shell.run.stream";
        request_json["command"] =
            std::string(command != nullptr ? command : "",
                        command_length);
        request_json["timeout_ms"] = timeout_ms;
        const auto response = request_streaming(
            client, request_json, callback, userdata, continue_fn,
            continue_userdata);
        if (!response) {
            return response.error();
        }
        return apply_shell_result(*response, out_result);
    } catch (...) {
        libliui_unix_run_result_destroy(out_result);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
}

} // namespace

namespace {

libliui_result open_socket_connection(const std::string &path,
                                      int &out_fd) {
    out_fd = -1;
    sockaddr_un address{};
    if (path.empty() || path.size() >= sizeof(address.sun_path)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    // A service client must not leak its connection into shell children.
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    int connected = 0;
    do {
        connected =
            ::connect(fd, reinterpret_cast<const sockaddr *>(&address),
                      sizeof(address));
    } while (connected != 0 && errno == EINTR);
    if (connected != 0) {
        (void)::close(fd);
        return LIBLIUI_RESULT_PLATFORM;
    }
    out_fd = fd;
    return LIBLIUI_RESULT_OK;
}

} // namespace

extern "C" libliui_result
libliui_unix_client_connect(const char *socket_path,
                            libliui_unix_client **out_client) {
    if (socket_path == nullptr || *socket_path == '\0' ||
        out_client == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_client = nullptr;
    const std::string path(socket_path);
    int fd = -1;
    const libliui_result opened = open_socket_connection(path, fd);
    if (opened != LIBLIUI_RESULT_OK) {
        return opened;
    }
    auto *client = new (std::nothrow) libliui_unix_client;
    if (client == nullptr) {
        (void)::close(fd);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    client->fd = fd;
    client->path = path;
    nlohmann::json hello;
    hello["op"] = "hello";
    hello["protocol"] = std::string(protocol_name);
    if (const char *token = std::getenv("LIBLIUI_UNIX_TOKEN");
        token != nullptr && *token != '\0') {
        hello["token"] = token;
    }
    const auto response = request(client, hello);
    if (!response) {
        (void)::close(fd);
        delete client;
        return response.error();
    }
    if (!response->contains("protocol") ||
        !(*response)["protocol"].is_string()) {
        (void)::close(fd);
        delete client;
        return LIBLIUI_RESULT_PLATFORM;
    }
    *out_client = client;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_unix_client_set_timeout_ms(libliui_unix_client *client,
                                   uint32_t timeout_ms) {
    if (client == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    client->timeout_ms =
        static_cast<int>(std::min<std::uint32_t>(timeout_ms, 3600000u));
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_unix_client_reconnect(libliui_unix_client *client) {
    if (client == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (client->path.empty()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (client->fd >= 0) {
        (void)::close(client->fd);
        client->fd = -1;
    }
    client->buffer.clear();
    int fd = -1;
    const libliui_result opened =
        open_socket_connection(client->path, fd);
    if (opened != LIBLIUI_RESULT_OK) {
        return opened;
    }
    client->fd = fd;
    nlohmann::json hello;
    hello["op"] = "hello";
    hello["protocol"] = std::string(protocol_name);
    if (const char *token = std::getenv("LIBLIUI_UNIX_TOKEN");
        token != nullptr && *token != '\0') {
        hello["token"] = token;
    }
    const auto response = request(client, hello);
    if (!response) {
        (void)::close(client->fd);
        client->fd = -1;
        return response.error();
    }
    if (!response->contains("protocol") ||
        !(*response)["protocol"].is_string()) {
        (void)::close(client->fd);
        client->fd = -1;
        return LIBLIUI_RESULT_PLATFORM;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" void
libliui_unix_client_destroy(libliui_unix_client *client) {
    if (client == nullptr) {
        return;
    }
    if (client->fd >= 0) {
        (void)::close(client->fd);
    }
    delete client;
}

extern "C" libliui_result
libliui_unix_client_environment(libliui_unix_client *client,
                               char **out_text, uint32_t *out_length) {
    if (out_text == nullptr || out_length == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_text = nullptr;
    *out_length = 0;
    try {
        nlohmann::json request_json;
        request_json["op"] = "environment";
        const auto response = request(client, request_json);
        if (!response) {
            return response.error();
        }
        if (!response->contains("text") ||
            !(*response)["text"].is_string()) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        const std::string text =
            (*response)["text"].get<std::string>();
        if (!allocate_text(text, out_text, out_length)) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
}

extern "C" libliui_result
libliui_unix_client_shell_run(libliui_unix_client *client,
                              const char *command,
                              uint32_t command_length,
                              uint32_t timeout_ms,
                              libliui_unix_run_result *out_result) {
    if (out_result == nullptr ||
        out_result->struct_size < sizeof(*out_result) ||
        (command == nullptr && command_length != 0)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_result->exit_code = -1;
    out_result->term_signal = 0;
    out_result->timed_out = false;
    out_result->truncated = false;
    out_result->stdout_text = nullptr;
    out_result->stdout_length = 0;
    out_result->stderr_text = nullptr;
    out_result->stderr_length = 0;
    if (client == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        nlohmann::json request_json;
        request_json["op"] = "shell.run";
        request_json["command"] =
            std::string(command != nullptr ? command : "",
                        command_length);
        request_json["timeout_ms"] = timeout_ms;
        const auto response = request(client, request_json);
        if (!response) {
            return response.error();
        }
        return apply_shell_result(*response, out_result);
    } catch (...) {
        libliui_unix_run_result_destroy(out_result);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
}

extern "C" libliui_result
libliui_unix_client_shell_run_stream(
    libliui_unix_client *client, const char *command,
    uint32_t command_length, uint32_t timeout_ms,
    libliui_unix_shell_stream_fn callback, void *userdata,
    libliui_unix_run_result *out_result) {
    return shell_stream_impl(client, command, command_length, timeout_ms,
                             callback, userdata, nullptr, nullptr,
                             out_result);
}

extern "C" libliui_result
libliui_unix_client_shell_run_stream_ex(
    libliui_unix_client *client, const char *command,
    uint32_t command_length, uint32_t timeout_ms,
    libliui_unix_shell_stream_fn callback, void *userdata,
    libliui_unix_shell_continue_fn continue_fn,
    void *continue_userdata, libliui_unix_run_result *out_result) {
    return shell_stream_impl(client, command, command_length, timeout_ms,
                             callback, userdata, continue_fn,
                             continue_userdata, out_result);
}

extern "C" libliui_result
libliui_unix_client_request_json(libliui_unix_client *client,
                                 const char *request_json,
                                 uint32_t request_length,
                                 char **out_result,
                                 uint32_t *out_length) {
    if (client == nullptr || request_json == nullptr ||
        out_result == nullptr || out_length == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_result = nullptr;
    *out_length = 0;
    try {
        const nlohmann::json parsed = nlohmann::json::parse(
            std::string(request_json, request_length));
        if (!parsed.is_object()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const auto response = request(client, parsed);
        if (!response) {
            return response.error();
        }
        const std::string text = response->dump();
        if (!allocate_text(text, out_result, out_length)) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

namespace {

bool remote_u64(const nlohmann::json &object, const char *name,
                std::uint64_t &out) {
    if (!object.contains(name) || !object[name].is_number_integer()) {
        return false;
    }
    if (object[name].is_number_unsigned()) {
        out = object[name].get<std::uint64_t>();
        return true;
    }
    const auto value = object[name].get<std::int64_t>();
    if (value < 0) {
        return false;
    }
    out = static_cast<std::uint64_t>(value);
    return true;
}

libliui_result remote_status(libliui_result code, int remote_error) {
    if (code != LIBLIUI_RESULT_OK && remote_error != 0) {
        errno = remote_error;
    }
    return code;
}

bool valid_remote_path(const char *path, std::uint32_t length) {
    return path != nullptr && length != 0 &&
           std::memchr(path, '\0', length) == nullptr;
}

} // namespace

extern "C" libliui_result
libliui_unix_client_file_open(libliui_unix_client *client,
                              const char *path, uint32_t path_length,
                              uint32_t flags, uint64_t *out_handle) {
    if (client == nullptr || out_handle == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_handle = 0;
    if (!valid_remote_path(path, path_length)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        nlohmann::json request;
        request["op"] = "file.open";
        request["path"] = std::string(path, path_length);
        request["flags"] = flags;
        int remote_error = 0;
        const auto result = request_detailed(client, request, remote_error);
        if (!result) {
            return remote_status(result.error(), remote_error);
        }
        std::uint64_t handle = 0;
        if (!remote_u64(*result, "handle", handle)) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        *out_handle = handle;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_unix_client_file_open_beneath(libliui_unix_client *client,
                                      const char *root, uint32_t root_length,
                                      const char *path, uint32_t path_length,
                                      uint32_t flags,
                                      uint64_t *out_handle) {
    if (client == nullptr || out_handle == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_handle = 0;
    if (!valid_remote_path(root, root_length) ||
        !valid_remote_path(path, path_length)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        nlohmann::json request;
        request["op"] = "file.open";
        request["root"] = std::string(root, root_length);
        request["path"] = std::string(path, path_length);
        request["flags"] = flags;
        int remote_error = 0;
        const auto result = request_detailed(client, request, remote_error);
        if (!result) {
            return remote_status(result.error(), remote_error);
        }
        std::uint64_t handle = 0;
        if (!remote_u64(*result, "handle", handle)) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        *out_handle = handle;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_unix_client_file_close(libliui_unix_client *client,
                               uint64_t handle) {
    if (client == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        nlohmann::json request;
        request["op"] = "file.close";
        request["handle"] = handle;
        int remote_error = 0;
        const auto result = request_detailed(client, request, remote_error);
        if (!result) {
            return remote_status(result.error(), remote_error);
        }
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_unix_client_file_read(libliui_unix_client *client, uint64_t handle,
                              uint64_t offset, uint8_t *out_data,
                              uint32_t capacity, uint32_t *out_length,
                              bool *out_eof) {
    if (client == nullptr || out_length == nullptr || out_eof == nullptr ||
        (capacity != 0 && out_data == nullptr) ||
        capacity > max_remote_file_io) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_length = 0;
    *out_eof = false;
    try {
        nlohmann::json request;
        request["op"] = "file.read";
        request["handle"] = handle;
        request["offset"] = offset;
        request["capacity"] = capacity;
        int remote_error = 0;
        const auto result = request_detailed(client, request, remote_error);
        if (!result) {
            return remote_status(result.error(), remote_error);
        }
        if (!result->contains("data_base64") ||
            !(*result)["data_base64"].is_string() ||
            !result->contains("eof") || !(*result)["eof"].is_boolean()) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        std::optional<std::string> data =
            base64_decode((*result)["data_base64"].get<std::string>());
        if (!data || data->size() > capacity) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        if (!data->empty()) {
            std::memcpy(out_data, data->data(), data->size());
        }
        *out_length = static_cast<std::uint32_t>(data->size());
        *out_eof = (*result)["eof"].get<bool>();
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_unix_client_file_write(libliui_unix_client *client, uint64_t handle,
                               uint64_t offset, const uint8_t *data,
                               uint32_t length, uint32_t *out_written) {
    if (client == nullptr || out_written == nullptr ||
        (length != 0 && data == nullptr) ||
        length > max_remote_file_io) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_written = 0;
    try {
        nlohmann::json request;
        request["op"] = "file.write";
        request["handle"] = handle;
        request["offset"] = offset;
        std::string_view bytes;
        if (length != 0) {
            bytes = std::string_view(
                reinterpret_cast<const char *>(data), length);
        }
        request["data_base64"] = base64_encode(bytes);
        int remote_error = 0;
        const auto result = request_detailed(client, request, remote_error);
        if (!result) {
            return remote_status(result.error(), remote_error);
        }
        std::uint64_t written = 0;
        if (!remote_u64(*result, "written", written) ||
            written > length) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        *out_written = static_cast<std::uint32_t>(written);
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_unix_client_file_truncate(libliui_unix_client *client,
                                  uint64_t handle, uint64_t length) {
    if (client == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        nlohmann::json request;
        request["op"] = "file.truncate";
        request["handle"] = handle;
        request["length"] = length;
        int remote_error = 0;
        const auto result = request_detailed(client, request, remote_error);
        if (!result) {
            return remote_status(result.error(), remote_error);
        }
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_unix_client_file_get_stat(libliui_unix_client *client,
                                  uint64_t handle,
                                  libliui_unix_file_stat *out_stat) {
    constexpr std::size_t base_size =
        offsetof(libliui_unix_file_stat, inode);
    if (client == nullptr || out_stat == nullptr ||
        out_stat->struct_size < base_size) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        nlohmann::json request;
        request["op"] = "file.stat";
        request["handle"] = handle;
        int remote_error = 0;
        const auto result = request_detailed(client, request, remote_error);
        if (!result) {
            return remote_status(result.error(), remote_error);
        }
        std::uint64_t kind = 0;
        std::uint64_t mode = 0;
        std::uint64_t uid = 0;
        std::uint64_t gid = 0;
        std::uint64_t size = 0;
        std::uint64_t inode = 0;
        std::uint64_t device = 0;
        std::int64_t mtime = 0;
        std::int64_t ctime = 0;
        std::int64_t mtime_ns = 0;
        if (!remote_u64(*result, "kind", kind) ||
            !remote_u64(*result, "mode", mode) ||
            !remote_u64(*result, "uid", uid) ||
            !remote_u64(*result, "gid", gid) ||
            !remote_u64(*result, "size", size) ||
            !result->contains("mtime_ms") ||
            !(*result)["mtime_ms"].is_number_integer() ||
            kind > std::numeric_limits<std::uint32_t>::max() ||
            mode > std::numeric_limits<std::uint32_t>::max() ||
            uid > std::numeric_limits<std::uint32_t>::max() ||
            gid > std::numeric_limits<std::uint32_t>::max()) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        mtime = (*result)["mtime_ms"].get<std::int64_t>();
        if (result->contains("inode") &&
            !remote_u64(*result, "inode", inode)) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        if (result->contains("device") &&
            !remote_u64(*result, "device", device)) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        if (result->contains("ctime_ms")) {
            if (!(*result)["ctime_ms"].is_number_integer()) {
                return LIBLIUI_RESULT_INTERNAL;
            }
            ctime = (*result)["ctime_ms"].get<std::int64_t>();
        }
        if (result->contains("mtime_ns")) {
            if (!(*result)["mtime_ns"].is_number_integer()) {
                return LIBLIUI_RESULT_INTERNAL;
            }
            mtime_ns = (*result)["mtime_ns"].get<std::int64_t>();
        }
        out_stat->kind = static_cast<std::uint32_t>(kind);
        out_stat->mode = static_cast<std::uint32_t>(mode);
        out_stat->uid = static_cast<std::uint32_t>(uid);
        out_stat->gid = static_cast<std::uint32_t>(gid);
        out_stat->size = size;
        out_stat->mtime_ms = mtime;
        if (out_stat->struct_size >=
            offsetof(libliui_unix_file_stat, inode) +
                sizeof(out_stat->inode)) {
            out_stat->inode = inode;
        }
        if (out_stat->struct_size >=
            offsetof(libliui_unix_file_stat, device) +
                sizeof(out_stat->device)) {
            out_stat->device = device;
        }
        if (out_stat->struct_size >=
            offsetof(libliui_unix_file_stat, ctime_ms) +
                sizeof(out_stat->ctime_ms)) {
            out_stat->ctime_ms = ctime;
        }
        if (out_stat->struct_size >=
            offsetof(libliui_unix_file_stat, mtime_ns) +
                sizeof(out_stat->mtime_ns)) {
            out_stat->mtime_ns = mtime_ns;
        }
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_unix_client_file_sync(libliui_unix_client *client, uint64_t handle,
                              bool data_only) {
    if (client == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        nlohmann::json request;
        request["op"] = "file.sync";
        request["handle"] = handle;
        request["data_only"] = data_only;
        int remote_error = 0;
        const auto result = request_detailed(client, request, remote_error);
        if (!result) {
            return remote_status(result.error(), remote_error);
        }
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_unix_client_directory_open(libliui_unix_client *client,
                                   const char *path, uint32_t path_length,
                                   uint64_t *out_handle) {
    if (client == nullptr || out_handle == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_handle = 0;
    if (!valid_remote_path(path, path_length)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        nlohmann::json request;
        request["op"] = "directory.open";
        request["path"] = std::string(path, path_length);
        int remote_error = 0;
        const auto result = request_detailed(client, request, remote_error);
        if (!result) {
            return remote_status(result.error(), remote_error);
        }
        std::uint64_t handle = 0;
        if (!remote_u64(*result, "handle", handle)) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        *out_handle = handle;
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_unix_client_directory_next(libliui_unix_client *client,
                                   uint64_t handle, char *out_name,
                                   uint32_t name_capacity,
                                   uint32_t *out_name_length,
                                   uint32_t *out_kind) {
    if (client == nullptr || out_name_length == nullptr ||
        out_kind == nullptr ||
        (out_name == nullptr && name_capacity != 0)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_name_length = 0;
    *out_kind = LIBLIUI_UNIX_FILE_OTHER;
    try {
        nlohmann::json request;
        request["op"] = "directory.next";
        request["handle"] = handle;
        int remote_error = 0;
        const auto result = request_detailed(client, request, remote_error);
        if (!result) {
            return remote_status(result.error(), remote_error);
        }
        if (!result->contains("done") || !(*result)["done"].is_boolean()) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        if ((*result)["done"].get<bool>()) {
            return LIBLIUI_RESULT_OK;
        }
        if (!result->contains("name_base64") ||
            !(*result)["name_base64"].is_string() ||
            !result->contains("kind") ||
            !(*result)["kind"].is_number_integer()) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        std::optional<std::string> name =
            base64_decode((*result)["name_base64"].get<std::string>());
        if (!name) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        const auto kind = (*result)["kind"].get<std::int64_t>();
        if (kind < 0 ||
            kind > std::numeric_limits<std::uint32_t>::max()) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        if (name->size() > name_capacity) {
            *out_name_length =
                static_cast<std::uint32_t>(name->size());
            errno = ERANGE;
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (!name->empty()) {
            std::memcpy(out_name, name->data(), name->size());
        }
        *out_name_length = static_cast<std::uint32_t>(name->size());
        *out_kind = static_cast<std::uint32_t>(kind);
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_unix_client_directory_close(libliui_unix_client *client,
                                    uint64_t handle) {
    if (client == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        nlohmann::json request;
        request["op"] = "directory.close";
        request["handle"] = handle;
        int remote_error = 0;
        const auto result = request_detailed(client, request, remote_error);
        if (!result) {
            return remote_status(result.error(), remote_error);
        }
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
