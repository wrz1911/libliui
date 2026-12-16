#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include "libliui/media/oauth.hpp"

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
    explicit HttpServer(bool metadata = false) : metadata_(metadata) {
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
        issuer_ = url("");
        if (::listen(fd_, 8) != 0) {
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

    [[nodiscard]] std::string last_request() {
        const std::lock_guard lock(mutex_);
        return last_request_;
    }

private:
    void serve() {
        static constexpr std::string_view token_body =
            R"({"access_token":"access-1","token_type":"Bearer",)"
            R"("expires_in":3600,"refresh_token":"refresh-1",)"
            R"("scope":"read"})";
        const std::string metadata_body =
            "{\"issuer\":\"" + issuer_ +
            "\",\"authorization_endpoint\":\"https://example.com/auth\","
            "\"token_endpoint\":\"https://example.com/token\","
            "\"registration_endpoint\":\"https://example.com/register\","
            "\"jwks_uri\":\"https://example.com/jwks\","
            "\"revocation_endpoint\":\"https://example.com/revoke\"}";
        const std::string_view body =
            metadata_ ? std::string_view(metadata_body) : token_body;
        const std::string response =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: application/json\r\n"
            "Content-Length: " +
            std::to_string(body.size()) +
            "\r\nConnection: close\r\n\r\n" + std::string(body);
        while (!stop_.load()) {
            pollfd events{fd_, POLLIN, 0};
            if (::poll(&events, 1, 50) <= 0) {
                continue;
            }
            const int client = ::accept(fd_, nullptr, nullptr);
            if (client < 0) {
                continue;
            }
            std::string request;
            char buffer[4096];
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
            std::size_t content_length = 0;
            const auto header_end = request.find("\r\n\r\n");
            if (header_end != std::string::npos) {
                std::size_t search = 0;
                while (search < header_end) {
                    const auto line_end =
                        request.find("\r\n", search);
                    if (line_end == std::string::npos ||
                        line_end > header_end) {
                        break;
                    }
                    const std::string_view line(request.data() + search,
                                                 line_end - search);
                    constexpr std::string_view prefix = "content-length:";
                    if (line.size() > prefix.size()) {
                        bool match = true;
                        for (std::size_t i = 0; i < prefix.size(); ++i) {
                            if (static_cast<char>(std::tolower(
                                    static_cast<unsigned char>(line[i]))) !=
                                prefix[i]) {
                                match = false;
                                break;
                            }
                        }
                        if (match) {
                            const std::string_view value =
                                line.substr(prefix.size());
                            for (const char ch : value) {
                                if (ch >= '0' && ch <= '9') {
                                    content_length =
                                        content_length * 10 +
                                        static_cast<std::size_t>(ch - '0');
                                }
                            }
                        }
                    }
                    search = line_end + 2;
                }
                while (request.size() - (header_end + 4) <
                       content_length) {
                    const ssize_t count =
                        ::recv(client, buffer, sizeof(buffer), 0);
                    if (count <= 0) {
                        break;
                    }
                    request.append(buffer,
                                   static_cast<std::size_t>(count));
                    if (request.size() > 1u << 20) {
                        break;
                    }
                }
                {
                    const std::lock_guard lock(mutex_);
                    last_request_ = request;
                }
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
    std::mutex mutex_;
    std::string last_request_;
    bool metadata_ = false;
    std::string issuer_;
    std::jthread thread_;
};

void send_callback(const std::string &redirect_uri,
                   std::string_view query) {
    const std::string prefix = "http://127.0.0.1:";
    if (!redirect_uri.starts_with(prefix)) {
        check(false, "callback uri prefix");
        return;
    }
    const std::size_t slash = redirect_uri.find('/', prefix.size());
    const int port = std::stoi(
        redirect_uri.substr(prefix.size(), slash - prefix.size()));
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        check(false, "callback socket");
        return;
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<std::uint16_t>(port));
    if (::connect(fd, reinterpret_cast<const sockaddr *>(&address),
                  sizeof(address)) != 0) {
        check(false, "callback connect");
        (void)::close(fd);
        return;
    }
    const std::string request =
        "GET /callback?" + std::string(query) +
        " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    std::size_t sent = 0;
    while (sent < request.size()) {
        const ssize_t count =
            ::send(fd, request.data() + sent, request.size() - sent,
                   MSG_NOSIGNAL);
        if (count <= 0) {
            break;
        }
        sent += static_cast<std::size_t>(count);
    }
    (void)::close(fd);
}

std::string percent_decode(std::string_view input) {
    std::string out;
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '%' && i + 2 < input.size()) {
            const auto hex = [](char ch) -> int {
                if (ch >= '0' && ch <= '9') {
                    return ch - '0';
                }
                if (ch >= 'a' && ch <= 'f') {
                    return ch - 'a' + 10;
                }
                if (ch >= 'A' && ch <= 'F') {
                    return ch - 'A' + 10;
                }
                return -1;
            };
            const int high = hex(input[i + 1]);
            const int low = hex(input[i + 2]);
            if (high >= 0 && low >= 0) {
                out.push_back(static_cast<char>((high << 4) | low));
                i += 2;
                continue;
            }
        }
        out.push_back(input[i]);
    }
    return out;
}

std::string query_parameter(std::string_view url, std::string_view name) {
    const std::size_t question = url.find('?');
    if (question == std::string_view::npos) {
        return {};
    }
    std::string_view query = url.substr(question + 1);
    while (!query.empty()) {
        const std::size_t amp = query.find('&');
        const std::string_view pair =
            amp == std::string_view::npos ? query : query.substr(0, amp);
        const std::size_t equals = pair.find('=');
        const std::string_view key =
            equals == std::string_view::npos ? pair : pair.substr(0, equals);
        if (key == name) {
            return equals == std::string_view::npos
                       ? std::string{}
                       : percent_decode(pair.substr(equals + 1));
        }
        if (amp == std::string_view::npos) {
            break;
        }
        query.remove_prefix(amp + 1);
    }
    return {};
}

} // namespace

int main() {
    const auto pkce = libliui::media::generate_pkce();
    check(pkce.has_value(), "generate pkce");
    if (pkce) {
        check(pkce->verifier.size() >= 43 && pkce->verifier.size() <= 128,
              "verifier length");
        check(pkce->challenge.size() == 43, "challenge length");
        const auto challenge =
            libliui::media::pkce_challenge(pkce->verifier);
        check(challenge.has_value() &&
                  *challenge == pkce->challenge,
              "challenge matches verifier");
    }
    const auto vector = libliui::media::pkce_challenge(
        "dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk");
    check(vector.has_value() &&
              *vector == "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM",
          "RFC 7636 S256 vector");

    const auto auth_url = libliui::media::authorization_url(
        {.authorization_endpoint = "https://example.com/auth",
         .client_id = "client 1",
         .redirect_uri = "http://127.0.0.1:7777/cb",
         .scope = "openid profile",
         .state = "xyz",
         .code_challenge =
             "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM"});
    check(auth_url.has_value(), "authorize url");
    if (auth_url) {
        check(auth_url->find("response_type=code") != std::string::npos &&
                  auth_url->find("client_id=client%201") !=
                      std::string::npos &&
                  auth_url->find(
                      "redirect_uri=http%3A%2F%2F127.0.0.1%3A7777%2Fcb") !=
                      std::string::npos &&
                  auth_url->find(
                      "code_challenge=E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM") !=
                      std::string::npos &&
                  auth_url->find("code_challenge_method=S256") !=
                      std::string::npos &&
                  auth_url->find("scope=openid%20profile") !=
                      std::string::npos &&
                  auth_url->find("state=xyz") != std::string::npos,
              "authorize url parameters");
    }

    HttpServer server;
    const std::string endpoint = server.url("/token");
    const std::string verifier =
        pkce ? pkce->verifier
             : std::string("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk");
    const auto token = libliui::media::exchange_code(
        {.token_endpoint = endpoint,
         .client_id = "client",
         .client_secret = "secret",
         .redirect_uri = "http://127.0.0.1:7777/cb",
         .code = "auth code",
         .code_verifier = verifier,
         .scope = "read"});
    check(token.has_value(), "exchange code");
    if (token) {
        check(token->access_token == "access-1" &&
                  token->token_type == "Bearer" &&
                  token->refresh_token == "refresh-1" &&
                  token->scope == "read" && token->expires_in == 3600 &&
                  token->has_expires_in && token->has_expires_at &&
                  token->expires_at > 0,
              "token fields");
        auto expired = *token;
        expired.expires_at = 1;
        check(libliui::media::refresh_due(expired, 0),
              "expired token refresh due");
        auto fresh = *token;
        fresh.expires_at = 4102444800;
        check(!libliui::media::refresh_due(fresh, 60),
              "fresh token not refresh due");
    }
    if (token) {
        const auto json = libliui::media::token_to_json(*token);
        check(json.has_value(), "token json");
        if (json) {
            check(json->find("\"access_token\":\"access-1\"") !=
                          std::string::npos &&
                      json->find("\"expires_in\":3600") !=
                          std::string::npos &&
                      json->find("\"expires_at\":") != std::string::npos,
                  "token json fields");
            const auto parsed = libliui::media::token_from_json(*json);
            check(parsed.has_value() &&
                      parsed->access_token == "access-1" &&
                      parsed->refresh_token == "refresh-1" &&
                      parsed->expires_in == 3600 &&
                      parsed->has_expires_in &&
                      parsed->expires_at == token->expires_at &&
                      parsed->has_expires_at,
                  "token json round trip");
        }
        check(!libliui::media::token_from_json("{").has_value(),
              "invalid token json rejected");
    }
    std::string request = server.last_request();
    check(request.find("grant_type=authorization_code") !=
                  std::string::npos &&
              request.find("code=auth%20code") != std::string::npos &&
              request.find("client_id=client") != std::string::npos &&
              request.find("client_secret=secret") != std::string::npos &&
              request.find("code_verifier=" + verifier) !=
                  std::string::npos,
          "exchange form body");
    const auto refreshed = libliui::media::refresh_token(
        {.token_endpoint = endpoint,
         .client_id = "client",
         .refresh_token = "refresh-1"});
    check(refreshed.has_value() &&
              refreshed->access_token == "access-1",
          "refresh token");
    request = server.last_request();
    check(request.find("grant_type=refresh_token") != std::string::npos &&
              request.find("refresh_token=refresh-1") !=
                  std::string::npos,
          "refresh form body");
    check(!libliui::media::authorization_url(
               {.authorization_endpoint = "ftp://example.com/auth",
                .client_id = "client",
                .redirect_uri = "http://127.0.0.1:7777/cb",
                .code_challenge =
                    "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM"})
               .has_value(),
          "invalid endpoint rejected");
    HttpServer metadata_server(true);
    const auto metadata =
        libliui::media::discover(metadata_server.url(""));
    check(metadata.has_value() &&
              metadata->authorization_endpoint ==
                  "https://example.com/auth" &&
              metadata->token_endpoint == "https://example.com/token" &&
              metadata->registration_endpoint ==
                  "https://example.com/register" &&
              metadata->jwks_uri == "https://example.com/jwks" &&
              metadata->revocation_endpoint ==
                  "https://example.com/revoke",
          "authorization server discovery");

    const auto state = libliui::media::generate_state();
    check(state.has_value() && state->size() == 43,
          "state generation");
    auto loopback = libliui::media::OAuthLoopback::create();
    check(loopback.has_value(), "loopback create");
    if (loopback) {
        const auto redirect_uri = loopback->redirect_uri();
        check(redirect_uri.has_value() &&
                  redirect_uri->starts_with("http://127.0.0.1:") &&
                  redirect_uri->ends_with("/callback"),
              "loopback redirect uri");
        if (redirect_uri) {
            send_callback(*redirect_uri, "code=a%20b&state=x%2Fy");
            const auto result = loopback->wait(2000);
            check(result.has_value() && result->success &&
                      result->code == "a b" && result->state == "x/y",
                  "loopback success callback");
        }
    }
    auto failed_loopback = libliui::media::OAuthLoopback::create();
    if (failed_loopback) {
        const auto redirect_uri = failed_loopback->redirect_uri();
        if (redirect_uri) {
            send_callback(*redirect_uri,
                          "error=access_denied&error_description=User%20denied");
            const auto result = failed_loopback->wait(2000);
            check(result.has_value() && !result->success &&
                      result->error == "access_denied" &&
                      result->error_description == "User denied",
                  "loopback error callback");
        }
    }
    check(libliui::media::state_equal("state-1", "state-1"),
          "state equal");
    check(!libliui::media::state_equal("state-1", "state-2"),
          "state different");
    char directory[] = "/tmp/libliui-oauth-open-XXXXXX";
    const char *created = ::mkdtemp(directory);
    check(created != nullptr, "browser temp dir");
    if (created != nullptr) {
        const std::string dir(directory);
        const std::string script = dir + "/xdg-open";
        const std::string capture = dir + "/capture";
        {
            std::ofstream out(script);
            out << "#!/bin/sh\n"
                   "printf '%s' \"$1\" > \"$LIBLIUI_TEST_OPEN_CAPTURE\"\n";
        }
        (void)::chmod(script.c_str(), 0755);
        const char *old_path = std::getenv("PATH");
        const std::string saved_path = old_path != nullptr ? old_path : "";
        (void)::setenv("PATH", dir.c_str(), 1);
        (void)::setenv("LIBLIUI_TEST_OPEN_CAPTURE", capture.c_str(), 1);
        const std::string target = "https://example.com/auth?a=1&b=2";
        const auto opened = libliui::media::open_browser(target);
        check(opened.has_value(), "open browser");
        std::ifstream in(capture);
        std::string captured;
        std::getline(in, captured, '\0');
        check(captured == target, "open browser target");
        (void)::setenv("PATH", saved_path.c_str(), 1);
        std::filesystem::remove_all(dir);
    }
    const auto flow_token = libliui::media::run_oauth_flow(
        {.authorization_endpoint = "https://example.com/auth",
         .token_endpoint = endpoint,
         .client_id = "flow-client",
         .scope = "read",
         .callback_timeout_ms = 3000,
         .http_timeout_ms = 3000,
         .open_browser =
             [](std::string_view url) {
                 const std::string redirect =
                     query_parameter(url, "redirect_uri");
                 const std::string state = query_parameter(url, "state");
                 check(!redirect.empty() && !state.empty(),
                       "flow authorize parameters");
                 send_callback(redirect, "code=flow-code&state=" + state);
                 return LIBLIUI_RESULT_OK;
             }});
    check(flow_token.has_value() &&
              flow_token->access_token == "access-1",
          "complete oauth flow");
    request = server.last_request();
    check(request.find("grant_type=authorization_code") !=
                  std::string::npos &&
              request.find("code=flow-code") != std::string::npos &&
              request.find("client_id=flow-client") != std::string::npos,
          "flow token request");
    const auto rejected = libliui::media::run_oauth_flow(
        {.authorization_endpoint = "https://example.com/auth",
         .token_endpoint = endpoint,
         .client_id = "flow-client",
         .callback_timeout_ms = 3000,
         .http_timeout_ms = 3000,
         .open_browser =
             [](std::string_view url) {
                 const std::string redirect =
                     query_parameter(url, "redirect_uri");
                 send_callback(redirect, "code=flow-code&state=wrong");
                 return LIBLIUI_RESULT_OK;
             }});
    check(!rejected.has_value() &&
              rejected.error().code == LIBLIUI_RESULT_INVALID_STATE,
          "flow state mismatch rejected");
    return failures == 0 ? 0 : 1;
}
