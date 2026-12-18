#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "libliui/net/http.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

class HttpServer {
public:
    explicit HttpServer(
        std::chrono::milliseconds delay = std::chrono::milliseconds(0))
    : delay_(delay) {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        check(fd_ >= 0, "server socket");
        if (fd_ < 0) {
            return;
        }
        const int yes = 1;
        (void)::setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = 0;
        check(::bind(fd_, reinterpret_cast<const sockaddr *>(&address),
                     sizeof(address)) == 0,
              "server bind");
        socklen_t length = sizeof(address);
        check(::getsockname(fd_, reinterpret_cast<sockaddr *>(&address),
                            &length) == 0,
              "server getsockname");
        port_ = ntohs(address.sin_port);
        check(::listen(fd_, 8) == 0, "server listen");
        thread_ = std::jthread([this] { serve(); });
    }

    ~HttpServer() {
        stop_.store(true);
        if (fd_ >= 0) {
            (void)::shutdown(fd_, SHUT_RDWR);
            (void)::close(fd_);
            fd_ = -1;
        }
    }

    std::string url(std::string_view path) const {
        return "http://127.0.0.1:" + std::to_string(port_) +
               std::string(path);
    }

private:
    void serve() {
        while (!stop_.load()) {
            pollfd events{fd_, POLLIN, 0};
            if (::poll(&events, 1, 50) <= 0) {
                continue;
            }
            const int client = ::accept(fd_, nullptr, nullptr);
            if (client < 0) {
                continue;
            }
            char buffer[4096];
            std::string request;
            while (request.find("\r\n\r\n") == std::string::npos) {
                const ssize_t count =
                    ::recv(client, buffer, sizeof(buffer), 0);
                if (count <= 0) {
                    break;
                }
                request.append(buffer, static_cast<std::size_t>(count));
                if (request.size() > 1u << 20) {
                    break;
                }
            }
            if (delay_.count() > 0) {
                std::this_thread::sleep_for(delay_);
            }
            static constexpr std::string_view response =
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: text/plain\r\n"
                "Content-Length: 5\r\n"
                "Connection: close\r\n"
                "\r\n"
                "hello";
            size_t sent = 0;
            while (sent < response.size()) {
                const ssize_t count =
                    ::send(client, response.data() + sent,
                           response.size() - sent, MSG_NOSIGNAL);
                if (count <= 0) {
                    break;
                }
                sent += static_cast<std::size_t>(count);
            }
            (void)::close(client);
        }
    }

    int fd_ = -1;
    std::uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::jthread thread_;
    std::chrono::milliseconds delay_{0};
};

} // namespace

int main() {
    HttpServer server;
    using namespace libliui::net;

    Request request;
    request.url = server.url("/hello");
    auto response = perform(request);
    check(response.has_value() && response->status_code == 200 &&
              response->body == "hello" &&
              response->headers.find("Content-Type: text/plain") !=
                  std::string::npos,
          "C++ GET");
    check(!perform(Request{}).has_value(),
          "C++ rejects empty URL");

    auto posted = post(server.url("/post"), "x=1");
    check(posted.has_value() && posted->status_code == 200 &&
              posted->body == "hello",
          "C++ POST");
    auto simple_get = get(server.url("/simple"));
    check(simple_get.has_value() && simple_get->status_code == 200,
          "C++ get helper");

    std::string streamed;
    auto streamed_response = perform_stream(
        request, [&](std::string_view chunk) {
            streamed.append(chunk);
            return true;
        });
    check(streamed_response.has_value() &&
              streamed_response->status_code == 200 &&
              streamed_response->body == "hello" &&
              streamed == "hello",
          "C++ streaming GET invokes the chunk callback");

    HttpServer slow(std::chrono::milliseconds(2500));
    Request cancellable;
    cancellable.url = slow.url("/slow");
    cancellable.timeout_ms = 5000;
    cancellable.cancelled = [] { return true; };
    const auto started = std::chrono::steady_clock::now();
    auto cancelled = perform(cancellable);
    const auto elapsed = std::chrono::steady_clock::now() - started;
    check(!cancelled.has_value(),
          "request cancellation aborts the transfer");
    check(elapsed < std::chrono::milliseconds(2000),
          "request cancellation returns promptly");

    libliui_net_request public_request{};
    public_request.struct_size = sizeof(public_request);
    public_request.method = "GET";
    public_request.method_length = 3;
    const std::string url = server.url("/c");
    public_request.url = url.data();
    public_request.url_length =
        static_cast<std::uint32_t>(url.size());
    public_request.timeout_ms = 5000;
    libliui_net_response public_response{};
    public_response.struct_size = sizeof(public_response);
    check(libliui_net_http_perform(&public_request, &public_response) ==
                  LIBLIUI_RESULT_OK &&
              public_response.status_code == 200 &&
              public_response.body_length == 5 &&
              std::string_view(static_cast<const char *>(
                                   public_response.body),
                               public_response.body_length) == "hello",
          "C ABI GET");
    libliui_net_response_destroy(&public_response);
    check(public_response.body == nullptr &&
              public_response.headers == nullptr &&
              public_response.status_code == 0,
          "C ABI response destroy");

    libliui_net_request legacy{};
    legacy.struct_size = static_cast<std::uint32_t>(
        offsetof(libliui_net_request, cancel));
    legacy.method = "GET";
    legacy.method_length = 3;
    legacy.url = url.data();
    legacy.url_length = static_cast<std::uint32_t>(url.size());
    legacy.timeout_ms = 5000;
    libliui_net_response legacy_response{};
    legacy_response.struct_size = sizeof(legacy_response);
    check(libliui_net_http_perform(&legacy, &legacy_response) ==
                  LIBLIUI_RESULT_OK &&
              legacy_response.status_code == 200 &&
              legacy_response.body_length == 5,
          "C ABI accepts the older request struct size");
    libliui_net_response_destroy(&legacy_response);

    check(libliui_net_result_message(LIBLIUI_RESULT_OK) != nullptr,
          "net result message");
    return failures == 0 ? 0 : 1;
}
