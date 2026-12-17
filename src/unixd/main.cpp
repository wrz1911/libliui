// libliui-unixd: optional local UNIX capability service.
//
// The service listens on a per-user Unix domain socket, authenticates local
// peers with SO_PEERCRED, and exposes the same environment/shell operations as
// libliui_unix. It deliberately has no custom password database and no
// network/TCP listener; remote access is expected through SSH/PAM and a
// forwarded socket.

#include <nlohmann/json.hpp>

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

#include <poll.h>

#include "libliui/unix/unix.h"

namespace {

constexpr std::string_view protocol_name = "libliui-unix/0.1";
constexpr std::size_t max_frame_bytes = 16u * 1024u * 1024u;

volatile std::sig_atomic_t stop_requested = 0;

void on_signal(int) { stop_requested = 1; }

enum class ReadStatus {
    line,
    eof,
    too_large,
    error,
};

ReadStatus read_line(int fd, std::string &buffer, std::string &line) {
    for (;;) {
        const std::size_t newline = buffer.find('\n');
        if (newline != std::string::npos) {
            line.assign(buffer.data(), newline);
            buffer.erase(0, newline + 1);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            return ReadStatus::line;
        }
        if (buffer.size() >= max_frame_bytes) {
            return ReadStatus::too_large;
        }
        std::array<char, 4096> chunk{};
        const ssize_t count = ::recv(fd, chunk.data(), chunk.size(), 0);
        if (count == 0) {
            return ReadStatus::eof;
        }
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            return ReadStatus::error;
        }
        buffer.append(chunk.data(), static_cast<std::size_t>(count));
    }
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

bool send_error(int fd, std::string_view message,
                libliui_result code) {
    nlohmann::json response;
    response["ok"] = false;
    response["error"] = message;
    response["code"] = static_cast<int>(code);
    return send_line(fd, response);
}

std::string base64_encode(std::string_view input) {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string output;
    output.reserve((input.size() + 2) / 3 * 4);
    std::size_t index = 0;
    while (index + 2 < input.size()) {
        const unsigned a =
            static_cast<unsigned char>(input[index++]);
        const unsigned b =
            static_cast<unsigned char>(input[index++]);
        const unsigned c =
            static_cast<unsigned char>(input[index++]);
        output.push_back(alphabet[a >> 2]);
        output.push_back(alphabet[((a & 0x03u) << 4) | (b >> 4)]);
        output.push_back(alphabet[((b & 0x0fu) << 2) | (c >> 6)]);
        output.push_back(alphabet[c & 0x3fu]);
    }
    if (index < input.size()) {
        const unsigned a =
            static_cast<unsigned char>(input[index++]);
        output.push_back(alphabet[a >> 2]);
        if (index < input.size()) {
            const unsigned b =
                static_cast<unsigned char>(input[index]);
            output.push_back(alphabet[((a & 0x03u) << 4) | (b >> 4)]);
            output.push_back(alphabet[(b & 0x0fu) << 2]);
        } else {
            output.push_back(alphabet[(a & 0x03u) << 4]);
        }
        output.push_back('=');
        output.push_back('=');
    }
    return output;
}

std::string_view output_view(const char *text, std::uint32_t length) {
    return text != nullptr ? std::string_view(text, length)
                           : std::string_view();
}

bool send_shell_result(int fd, libliui_unix_run_result &result) {
    nlohmann::json response;
    response["ok"] = true;
    nlohmann::json value;
    value["exit_code"] = result.exit_code;
    value["term_signal"] = result.term_signal;
    value["timed_out"] = result.timed_out;
    value["truncated"] = result.truncated;
    value["stdout_base64"] = base64_encode(
        output_view(result.stdout_text, result.stdout_length));
    value["stderr_base64"] = base64_encode(
        output_view(result.stderr_text, result.stderr_length));
    response["result"] = std::move(value);
    libliui_unix_run_result_destroy(&result);
    return send_line(fd, response);
}

struct ShellStreamContext {
    int fd = -1;
    bool ok = true;
};

bool LIBLIUI_CALL send_shell_stream_chunk(
    void *userdata, libliui_unix_stream_kind stream,
    const char *data, uint32_t length) {
    auto *context = static_cast<ShellStreamContext *>(userdata);
    if (context == nullptr || !context->ok || data == nullptr ||
        length == 0) {
        return context != nullptr && context->ok;
    }
    nlohmann::json event;
    event["event"] = "shell.output";
    event["stream"] =
        stream == LIBLIUI_UNIX_STREAM_STDERR ? "stderr" : "stdout";
    event["data_base64"] = base64_encode(
        std::string_view(data, static_cast<std::size_t>(length)));
    if (!send_line(context->fd, event)) {
        context->ok = false;
    }
    return context->ok;
}

bool peer_closed(int fd) {
    pollfd descriptor{fd, POLLIN | POLLHUP | POLLERR, 0};
    const int polled = ::poll(&descriptor, 1, 0);
    if (polled < 0) {
        return false;
    }
    if (polled == 0) {
        return false;
    }
    if ((descriptor.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
        return true;
    }
    if ((descriptor.revents & POLLIN) != 0) {
        char byte = 0;
        const ssize_t peeked =
            ::recv(fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
        if (peeked == 0) {
            return true;
        }
    }
    return false;
}

bool LIBLIUI_CALL send_shell_stream_continue(void *userdata) {
    auto *context = static_cast<ShellStreamContext *>(userdata);
    return context != nullptr && context->ok &&
           !peer_closed(context->fd);
}

bool handle_shell(int fd, const nlohmann::json &request, bool stream) {
    if (!request.contains("command") ||
        !request["command"].is_string()) {
        return send_error(fd, "shell.run requires a string command",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const std::string command =
        request["command"].get<std::string>();
    if (command.find('\0') != std::string::npos) {
        return send_error(fd, "shell.run command contains NUL",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::uint32_t timeout_ms = 30000;
    if (request.contains("timeout_ms")) {
        if (!request["timeout_ms"].is_number_integer()) {
            return send_error(fd, "timeout_ms must be an integer",
                              LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        const auto value =
            request["timeout_ms"].get<std::int64_t>();
        if (value < 0 ||
            static_cast<std::uint64_t>(value) > UINT32_MAX) {
            return send_error(fd, "timeout_ms is out of range",
                              LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        timeout_ms = static_cast<std::uint32_t>(value);
    }
    libliui_unix_run_result result{};
    result.struct_size = sizeof(result);
    ShellStreamContext context;
    context.fd = fd;
    const libliui_result code =
        stream
            ? libliui_unix_shell_run_stream_ex(
                  command.data(),
                  static_cast<std::uint32_t>(command.size()),
                  timeout_ms, &send_shell_stream_chunk, &context,
                  &send_shell_stream_continue, &context,
                  &result)
            : libliui_unix_shell_run(
                  command.data(),
                  static_cast<std::uint32_t>(command.size()),
                  timeout_ms, &result);
    if (code != LIBLIUI_RESULT_OK) {
        return send_error(fd, libliui_unix_result_message(code), code);
    }
    if (stream && !context.ok) {
        libliui_unix_run_result_destroy(&result);
        return false;
    }
    return send_shell_result(fd, result);
}

bool handle_environment(int fd) {
    char *text = nullptr;
    std::uint32_t length = 0;
    const libliui_result code =
        libliui_unix_environment_describe(&text, &length);
    if (code != LIBLIUI_RESULT_OK) {
        return send_error(fd, libliui_unix_result_message(code), code);
    }
    nlohmann::json response;
    response["ok"] = true;
    nlohmann::json value;
    value["text"] =
        text != nullptr ? std::string(text, length) : std::string();
    response["result"] = std::move(value);
    libliui_unix_text_destroy(text);
    return send_line(fd, response);
}

bool handle_hello(int fd, const nlohmann::json &request) {
    if (request.contains("protocol")) {
        if (!request["protocol"].is_string() ||
            request["protocol"].get<std::string>() !=
                std::string(protocol_name)) {
            return send_error(fd, "unsupported protocol",
                              LIBLIUI_RESULT_UNSUPPORTED);
        }
    }
    nlohmann::json response;
    response["ok"] = true;
    nlohmann::json value;
    value["protocol"] = std::string(protocol_name);
    value["uid"] = static_cast<std::int64_t>(::geteuid());
    value["pid"] = static_cast<std::int64_t>(::getpid());
    value["capabilities"] =
        nlohmann::json::array(
            {"environment", "shell.run", "shell.run.stream"});
    response["result"] = std::move(value);
    return send_line(fd, response);
}

bool handle_request(int fd, const nlohmann::json &request) {
    if (!request.is_object() || !request.contains("op") ||
        !request["op"].is_string()) {
        return send_error(fd, "request must be an object with op",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const std::string op = request["op"].get<std::string>();
    if (op == "hello") {
        return handle_hello(fd, request);
    }
    if (op == "environment") {
        return handle_environment(fd);
    }
    if (op == "shell.run") {
        return handle_shell(fd, request, false);
    }
    if (op == "shell.run.stream") {
        return handle_shell(fd, request, true);
    }
    return send_error(fd, "unsupported operation",
                      LIBLIUI_RESULT_UNSUPPORTED);
}

void serve_client(int fd) {
    struct ucred credentials {};
    socklen_t length = sizeof(credentials);
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &credentials,
                     &length) != 0 ||
        credentials.uid != ::geteuid()) {
        (void)send_error(fd, "peer uid is not allowed",
                         LIBLIUI_RESULT_UNSUPPORTED);
        (void)::close(fd);
        return;
    }
    std::string buffer;
    std::string line;
    for (;;) {
        const ReadStatus status = read_line(fd, buffer, line);
        if (status == ReadStatus::eof) {
            break;
        }
        if (status == ReadStatus::too_large) {
            (void)send_error(fd, "frame is too large",
                             LIBLIUI_RESULT_INVALID_ARGUMENT);
            break;
        }
        if (status == ReadStatus::error) {
            break;
        }
        nlohmann::json request;
        try {
            request = nlohmann::json::parse(line);
        } catch (...) {
            if (!send_error(fd, "invalid JSON",
                            LIBLIUI_RESULT_INVALID_ARGUMENT)) {
                break;
            }
            continue;
        }
        try {
            if (!handle_request(fd, request)) {
                break;
            }
        } catch (...) {
            if (!send_error(fd, "internal service error",
                            LIBLIUI_RESULT_INTERNAL)) {
                break;
            }
        }
    }
    (void)::close(fd);
}

void install_signal_handlers() {
    struct sigaction action {};
    action.sa_handler = &on_signal;
    sigemptyset(&action.sa_mask);
    (void)::sigaction(SIGINT, &action, nullptr);
    (void)::sigaction(SIGTERM, &action, nullptr);
    struct sigaction ignore {};
    ignore.sa_handler = SIG_IGN;
    sigemptyset(&ignore.sa_mask);
    (void)::sigaction(SIGPIPE, &ignore, nullptr);
}

std::string default_socket_path() {
    const char *runtime = std::getenv("XDG_RUNTIME_DIR");
    if (runtime != nullptr && *runtime != '\0') {
        return std::string(runtime) + "/libliui/unix.sock";
    }
    return "/run/user/" + std::to_string(::geteuid()) +
           "/libliui/unix.sock";
}

int create_listener(const std::string &path) {
    const std::filesystem::path socket_path(path);
    const std::filesystem::path parent = socket_path.parent_path();
    if (!parent.empty()) {
        std::error_code error;
        std::filesystem::create_directories(parent, error);
        if (error) {
            std::fprintf(stderr, "unixd: cannot create %s: %s\n",
                         parent.c_str(), error.message().c_str());
            return -1;
        }
    }
    struct stat info {};
    if (::lstat(path.c_str(), &info) == 0) {
        if (!S_ISSOCK(info.st_mode)) {
            std::fprintf(stderr, "unixd: %s exists and is not a socket\n",
                         path.c_str());
            return -1;
        }
        if (::unlink(path.c_str()) != 0) {
            std::fprintf(stderr, "unixd: cannot remove stale socket: %s\n",
                         std::strerror(errno));
            return -1;
        }
    }
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.size() >= sizeof(address.sun_path)) {
        std::fprintf(stderr, "unixd: socket path is too long\n");
        return -1;
    }
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        std::fprintf(stderr, "unixd: socket: %s\n", std::strerror(errno));
        return -1;
    }
    if (::bind(fd, reinterpret_cast<const sockaddr *>(&address),
               sizeof(address)) != 0) {
        std::fprintf(stderr, "unixd: bind %s: %s\n", path.c_str(),
                     std::strerror(errno));
        (void)::close(fd);
        return -1;
    }
    if (::chmod(path.c_str(), 0600) != 0) {
        std::fprintf(stderr, "unixd: chmod %s: %s\n", path.c_str(),
                     std::strerror(errno));
        (void)::close(fd);
        (void)::unlink(path.c_str());
        return -1;
    }
    if (::listen(fd, 16) != 0) {
        std::fprintf(stderr, "unixd: listen: %s\n",
                     std::strerror(errno));
        (void)::close(fd);
        (void)::unlink(path.c_str());
        return -1;
    }
    return fd;
}

} // namespace

int main(int argc, char **argv) {
    std::string socket_path;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index]);
        if (argument == "--socket" && index + 1 < argc) {
            socket_path = argv[++index];
            continue;
        }
        if (argument == "--help") {
            std::fprintf(stderr,
                         "usage: %s [--socket PATH]\n"
                         "  default: $XDG_RUNTIME_DIR/libliui/unix.sock\n",
                         argv[0]);
            return 0;
        }
        std::fprintf(stderr, "unknown argument: %.*s\n",
                     static_cast<int>(argument.size()),
                     argument.data());
        return 2;
    }
    ::umask(0077);
    if (socket_path.empty()) {
        socket_path = default_socket_path();
    }
    install_signal_handlers();
    const int listen_fd = create_listener(socket_path);
    if (listen_fd < 0) {
        return 1;
    }
    std::fprintf(stderr, "libliui-unixd listening on %s\n",
                 socket_path.c_str());
    while (stop_requested == 0) {
        struct pollfd poll_fd {};
        poll_fd.fd = listen_fd;
        poll_fd.events = POLLIN;
        const int ready = ::poll(&poll_fd, 1, 200);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (ready == 0 || (poll_fd.revents & POLLIN) == 0) {
            continue;
        }
        const int client = ::accept(listen_fd, nullptr, nullptr);
        if (client < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        try {
            std::thread([client] { serve_client(client); }).detach();
        } catch (...) {
            (void)::close(client);
        }
    }
    (void)::close(listen_fd);
    (void)::unlink(socket_path.c_str());
    return 0;
}
