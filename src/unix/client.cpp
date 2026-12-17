// C ABI client for the optional libliui-unixd service.

#include "libliui/unix/unix.h"

#include <nlohmann/json.hpp>

#include <cerrno>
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
};

namespace {

constexpr std::string_view protocol_name = "libliui-unix/0.1";
constexpr std::size_t max_frame_bytes = 16u * 1024u * 1024u;

int base64_value(unsigned char character) {
    if (character >= 'A' && character <= 'Z') {
        return character - 'A';
    }
    if (character >= 'a' && character <= 'z') {
        return character - 'a' + 26;
    }
    if (character >= '0' && character <= '9') {
        return character - '0' + 52;
    }
    if (character == '+') {
        return 62;
    }
    if (character == '/') {
        return 63;
    }
    return -1;
}

std::optional<std::string> base64_decode(std::string_view input) {
    if (input.size() % 4 != 0) {
        return std::nullopt;
    }
    std::string output;
    output.reserve(input.size() / 4 * 3);
    for (std::size_t index = 0; index < input.size(); index += 4) {
        const char first = input[index];
        const char second = input[index + 1];
        const char third = input[index + 2];
        const char fourth = input[index + 3];
        const bool pad_third = third == '=';
        const bool pad_fourth = fourth == '=';
        if (pad_third && !pad_fourth) {
            return std::nullopt;
        }
        const int a = base64_value(static_cast<unsigned char>(first));
        const int b = base64_value(static_cast<unsigned char>(second));
        const int c = pad_third
                          ? 0
                          : base64_value(static_cast<unsigned char>(third));
        const int d = pad_fourth
                          ? 0
                          : base64_value(static_cast<unsigned char>(fourth));
        if (a < 0 || b < 0 || c < 0 || d < 0) {
            return std::nullopt;
        }
        output.push_back(static_cast<char>((a << 2) | (b >> 4)));
        if (!pad_third) {
            output.push_back(
                static_cast<char>(((b & 0x0f) << 4) | (c >> 2)));
        }
        if (!pad_fourth && !pad_third) {
            output.push_back(
                static_cast<char>(((c & 0x03) << 6) | d));
        }
    }
    return output;
}

bool send_line(int fd, const nlohmann::json &value) {
    std::string text;
    try {
        text = value.dump();
    } catch (...) {
        return false;
    }
    text.push_back('\n');
    std::size_t sent = 0;
    while (sent < text.size()) {
        const ssize_t count =
            ::send(fd, text.data() + sent, text.size() - sent,
                   MSG_NOSIGNAL);
        if (count < 0) {
            if (errno == EINTR) {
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

bool read_line(int fd, std::string &buffer, std::string &line) {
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
    if (!send_line(client->fd, request_json)) {
        return std::unexpected(LIBLIUI_RESULT_PLATFORM);
    }
    std::string line;
    if (!read_line(client->fd, client->buffer, line)) {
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
request_streaming(libliui_unix_client *client,
                  const nlohmann::json &request_json,
                  libliui_unix_shell_stream_fn callback,
                  void *userdata,
                  libliui_unix_shell_continue_fn continue_fn,
                  void *continue_userdata) {
    if (client == nullptr || client->fd < 0) {
        return std::unexpected(LIBLIUI_RESULT_INVALID_STATE);
    }
    if (!send_line(client->fd, request_json)) {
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

extern "C" libliui_result
libliui_unix_client_connect(const char *socket_path,
                            libliui_unix_client **out_client) {
    if (socket_path == nullptr || *socket_path == '\0' ||
        out_client == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_client = nullptr;
    sockaddr_un address{};
    const std::string path(socket_path);
    if (path.size() >= sizeof(address.sun_path)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    if (::connect(fd, reinterpret_cast<const sockaddr *>(&address),
                  sizeof(address)) != 0) {
        (void)::close(fd);
        return LIBLIUI_RESULT_PLATFORM;
    }
    auto *client = new (std::nothrow) libliui_unix_client;
    if (client == nullptr) {
        (void)::close(fd);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    client->fd = fd;
    nlohmann::json hello;
    hello["op"] = "hello";
    hello["protocol"] = std::string(protocol_name);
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
