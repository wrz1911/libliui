#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "libliui/media/oauth_accounts.hpp"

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
    HttpServer() {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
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
        if (::bind(fd_, reinterpret_cast<const sockaddr *>(&address),
                   sizeof(address)) != 0) {
            return;
        }
        socklen_t length = sizeof(address);
        if (::getsockname(fd_, reinterpret_cast<sockaddr *>(&address),
                          &length) != 0) {
            return;
        }
        port_ = ntohs(address.sin_port);
        if (::listen(fd_, 4) != 0) {
            return;
        }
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

    [[nodiscard]] std::string url(std::string_view path) const {
        return "http://127.0.0.1:" + std::to_string(port_) +
               std::string(path);
    }

private:
    void serve() {
        static constexpr std::string_view body =
            R"({"access_token":"access-2","token_type":"Bearer",)"
            R"("expires_in":3600,"refresh_token":"refresh-2",)"
            R"("scope":"read"})";
        const std::string response =
            "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
            "Content-Length: " +
            std::to_string(body.size()) +
            "\r\nConnection: close\r\n\r\n" + std::string(body);
        while (!stop_.load()) {
            pollfd event{fd_, POLLIN, 0};
            if (::poll(&event, 1, 50) <= 0) {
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
            }
            std::size_t sent = 0;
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
};

} // namespace

int main() {
    auto accounts = libliui::media::Accounts::create();
    check(accounts.has_value(), "create accounts");
    if (!accounts) {
        return 1;
    }
    const libliui::media::Account identity{"oauth-binding-1", "provider-a",
                                            "Bound account", ""};
    libliui::media::OAuthToken token;
    token.access_token = "access-1";
    token.token_type = "Bearer";
    token.refresh_token = "refresh-1";
    token.scope = "read";
    token.expires_in = 3600;
    token.has_expires_in = true;
    check(libliui::media::bind_oauth_account(*accounts, identity, token)
              .has_value(),
          "bind oauth account");
    auto found = accounts->find(identity.id);
    check(found.has_value(), "find bound account");
    if (found) {
        check(found->provider == identity.provider &&
                  found->label == identity.label &&
                  found->token.starts_with("{\"access_token\":"),
              "bound account token json");
    }
    const auto loaded =
        libliui::media::oauth_token_from_account(*accounts, identity.id);
    check(loaded.has_value() && loaded->access_token == "access-1" &&
              loaded->refresh_token == "refresh-1" &&
              loaded->token_type == "Bearer" &&
              loaded->expires_in == 3600 && loaded->has_expires_in,
          "load oauth token from account");
    check(!libliui::media::oauth_token_from_account(*accounts, "missing")
               .has_value(),
          "missing account rejected");
    const libliui::media::Account bad_identity{"", "provider-a", "Bad", ""};
    check(!libliui::media::bind_oauth_account(*accounts, bad_identity, token)
               .has_value(),
          "invalid binding identity rejected");

    token.expires_at = 4102444800;
    token.has_expires_at = true;
    check(libliui::media::bind_oauth_account(*accounts, identity, token)
              .has_value(),
          "rebind future token");
    const auto not_due = libliui::media::refresh_account_if_due(
        *accounts, identity.id,
        {.token_endpoint = "http://127.0.0.1:1/token",
         .client_id = "client"});
    check(not_due.has_value() && !not_due->refreshed &&
              not_due->token.access_token == "access-1",
          "not-due account stays cached");

    HttpServer server;
    const std::string endpoint = server.url("/token");
    token.expires_at = 1;
    token.has_expires_at = true;
    const libliui::media::Account expiring{
        "oauth-binding-2", "provider-b", "Expiring account", ""};
    check(libliui::media::bind_oauth_account(*accounts, expiring, token)
              .has_value(),
          "bind expiring token");
    const auto refreshed = libliui::media::refresh_account_if_due(
        *accounts, expiring.id,
        {.token_endpoint = endpoint,
         .client_id = "client",
         .refresh_skew_seconds = 60});
    check(refreshed.has_value() && refreshed->refreshed &&
              refreshed->token.access_token == "access-2" &&
              refreshed->token.refresh_token == "refresh-2" &&
              refreshed->token.has_expires_at &&
              refreshed->token.expires_at > 1,
          "due account refresh");
    found = accounts->find(expiring.id);
    check(found.has_value() && found->provider == "provider-b" &&
              found->label == "Expiring account" &&
              found->token.find("access-2") != std::string::npos,
          "refreshed token written back");
    token.refresh_token.clear();
    const libliui::media::Account no_refresh{
        "oauth-binding-3", "provider-c", "No refresh", ""};
    check(libliui::media::bind_oauth_account(*accounts, no_refresh, token)
              .has_value(),
          "bind token without refresh");
    const auto no_refresh_result = libliui::media::refresh_account_if_due(
        *accounts, no_refresh.id,
        {.token_endpoint = endpoint, .client_id = "client"});
    check(!no_refresh_result.has_value() &&
              no_refresh_result.error().code ==
                  LIBLIUI_RESULT_INVALID_STATE,
          "missing refresh token rejected");
    return failures == 0 ? 0 : 1;
}
