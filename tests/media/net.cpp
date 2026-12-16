#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "libliui/media/net.hpp"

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
    HttpServer(std::string body, int status = 200)
        : body_(std::move(body)), status_(status) {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        check(fd_ >= 0, "server socket");
        if (fd_ < 0) {
            return;
        }
        const int yes = 1;
        (void)::setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &yes,
                           sizeof(yes));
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

    std::string last_request() const {
        std::lock_guard lock(mutex_);
        return last_request_;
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
            {
                std::lock_guard lock(mutex_);
                last_request_ = request;
            }
            const char *reason = status_ == 200 ? "OK"
                                : status_ == 503 ? "Service Unavailable"
                                                 : "Error";
            const std::string response =
                "HTTP/1.1 " + std::to_string(status_) + " " + reason +
                "\r\nContent-Type: application/json\r\nContent-Length: " +
                std::to_string(body_.size()) +
                "\r\nConnection: close\r\n\r\n" + body_;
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
    std::string body_;
    int status_ = 200;
    std::atomic<bool> stop_{false};
    std::jthread thread_;
    mutable std::mutex mutex_;
    std::string last_request_;
};

} // namespace

int main() {
    const std::string body =
        R"({"tracks":[{"title":"Line \"one\"","artist":"Artist \u4e2d","uri":"https://example.test/1","duration_ms":1234,"extra":{"nested":[1,true,null]}},{"title":"Two","uri":"https://example.test/2"}],"ignored":"value"})";
    HttpServer server(body);
    std::vector<libliui::media::Track> found;
    const auto result = libliui::media::search_remote_provider(
        libliui::media::RemoteProviderQuery{
            .endpoint = server.url("/tracks"),
            .query = "a b&c",
            .headers = "Authorization: Bearer test\r\nX-Test: 1",
            .timeout_ms = 5000},
        [&](const libliui::media::Track &track) {
            found.push_back(track);
        });
    check(result.has_value(), "C++ remote search");
    check(found.size() == 2, "remote track count");
    if (found.size() == 2) {
        check(found[0].title == "Line \"one\"", "escaped title");
        check(found[0].artist == "Artist \xE4\xB8\xAD", "unicode artist");
        check(found[0].uri == "https://example.test/1", "first uri");
        check(found[0].duration_ms == 1234, "first duration");
        check(found[1].title == "Two" && found[1].artist.empty() &&
                  found[1].uri == "https://example.test/2",
              "second track");
    }
    const std::string request = server.last_request();
    check(request.starts_with("GET /tracks?q=a%20b%26c HTTP/1.1\r\n"),
          "query encoded");
    check(request.find("Authorization: Bearer test") !=
              std::string::npos,
          "authorization header");

    found.clear();
    check(libliui::media::search_remote_provider(
              libliui::media::RemoteProviderQuery{
                  .endpoint = server.url("/tracks?existing=1"),
                  .query = "x"},
              [&](const libliui::media::Track &track) {
                  found.push_back(track);
              })
              .has_value(),
          "existing query search");
    check(found.size() == 2, "existing query count");
    check(server.last_request().starts_with(
              "GET /tracks?existing=1&q=x HTTP/1.1\r\n"),
          "query appended with ampersand");

    int raw_count = 0;
    const std::string endpoint = server.url("/raw");
    libliui_media_net_query public_query{};
    public_query.struct_size = sizeof(public_query);
    public_query.endpoint = endpoint.data();
    public_query.endpoint_length =
        static_cast<std::uint32_t>(endpoint.size());
    check(libliui_media_net_search(
              &public_query,
              [](void *userdata, const libliui_media_core_track *track) {
                  if (track != nullptr && track->title != nullptr) {
                      ++*static_cast<int *>(userdata);
                  }
              },
              &raw_count) == LIBLIUI_RESULT_OK,
          "C ABI remote search");
    check(raw_count == 2, "C ABI callback count");
    check(libliui_media_net_result_message(LIBLIUI_RESULT_OK) != nullptr,
          "result message");

    check(!libliui::media::search_remote_provider(
               libliui::media::RemoteProviderQuery{},
               [](const auto &) {})
               .has_value(),
          "empty endpoint rejected");
    check(!libliui::media::search_remote_provider(
               libliui::media::RemoteProviderQuery{
                   .endpoint = server.url("/tracks")},
               {})
               .has_value(),
          "empty callback rejected");

    HttpServer malformed("{not json");
    check(!libliui::media::search_remote_provider(
               libliui::media::RemoteProviderQuery{
                   .endpoint = malformed.url("/tracks")},
               [](const auto &) {})
               .has_value(),
          "malformed response rejected");
    HttpServer unavailable("{}", 503);
    check(!libliui::media::search_remote_provider(
               libliui::media::RemoteProviderQuery{
                   .endpoint = unavailable.url("/tracks")},
               [](const auto &) {})
               .has_value(),
          "non-2xx response rejected");
    return failures == 0 ? 0 : 1;
}
