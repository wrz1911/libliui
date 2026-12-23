#include "kimi_batch.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

std::string lower(std::string_view value) {
    std::string result;
    result.reserve(value.size());
    for (const char character : value) {
        result.push_back(
            static_cast<char>(std::tolower(
                static_cast<unsigned char>(character))));
    }
    return result;
}

std::string header_value(const std::string &headers,
                         std::string_view name) {
    const std::string lowered = lower(headers);
    const std::string key = lower(name) + ":";
    const std::size_t position = lowered.find(key);
    if (position == std::string::npos) {
        return {};
    }
    std::size_t begin = lowered.find(':', position) + 1;
    begin = lowered.find_first_not_of(" \t", begin);
    if (begin == std::string::npos) {
        return {};
    }
    std::size_t end = lowered.find("\r\n", begin);
    if (end == std::string::npos) {
        end = lowered.size();
    }
    return headers.substr(begin, end - begin);
}

class FakeKimiBatchServer {
public:
    FakeKimiBatchServer() {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        check(fd_ >= 0, "batch test server socket");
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
              "batch test server bind");
        socklen_t length = sizeof(address);
        check(::getsockname(fd_, reinterpret_cast<sockaddr *>(&address),
                            &length) == 0,
              "batch test server getsockname");
        port_ = ntohs(address.sin_port);
        check(::listen(fd_, 8) == 0, "batch test server listen");
        thread_ = std::jthread([this] { serve(); });
    }

    ~FakeKimiBatchServer() {
        stop_.store(true);
        if (fd_ >= 0) {
            (void)::shutdown(fd_, SHUT_RDWR);
            (void)::close(fd_);
        }
    }

    std::string url(std::string_view path) const {
        return "http://127.0.0.1:" + std::to_string(port_) +
               std::string(path);
    }

    std::string authorization() const {
        std::lock_guard lock(mutex_);
        return saw_authorization;
    }
    std::string upload() const {
        std::lock_guard lock(mutex_);
        return saw_upload;
    }
    std::string create() const {
        std::lock_guard lock(mutex_);
        return saw_create;
    }

private:
    void serve() {
        while (!stop_.load()) {
            pollfd event{fd_, POLLIN, 0};
            if (::poll(&event, 1, 50) <= 0) {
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
            }
            const std::size_t header_end = request.find("\r\n\r\n");
            std::string headers =
                header_end == std::string::npos
                    ? request
                    : request.substr(0, header_end);
            const std::size_t content_length =
                static_cast<std::size_t>(
                    std::stoull(header_value(headers, "content-length")
                                    .empty()
                                ? "0"
                                : header_value(headers,
                                               "content-length")));
            while (request.size() <
                   (header_end == std::string::npos
                        ? 0
                        : header_end + 4) +
                       content_length) {
                const ssize_t count =
                    ::recv(client, buffer, sizeof(buffer), 0);
                if (count <= 0) {
                    break;
                }
                request.append(buffer, static_cast<std::size_t>(count));
            }
            std::string body;
            if (header_end != std::string::npos) {
                body = request.substr(header_end + 4);
            }
            const std::size_t first_space = headers.find(' ');
            const std::size_t second_space =
                first_space == std::string::npos
                    ? std::string::npos
                    : headers.find(' ', first_space + 1);
            const std::string method =
                first_space == std::string::npos
                    ? std::string{}
                    : headers.substr(0, first_space);
            const std::string path =
                first_space == std::string::npos ||
                        second_space == std::string::npos
                    ? std::string{}
                    : headers.substr(first_space + 1,
                                     second_space - first_space - 1);
            std::string authorization_value =
                header_value(headers, "authorization");
            {
                std::lock_guard lock(mutex_);
                saw_authorization = std::move(authorization_value);
            }
            if (path == "/v1/files" && method == "POST") {
                {
                    std::lock_guard lock(mutex_);
                    saw_upload = body;
                }
                respond(client, 200, R"({"id":"file-batch-1"})");
            } else if (path == "/v1/batches" && method == "POST") {
                {
                    std::lock_guard lock(mutex_);
                    saw_create = body;
                }
                respond(client, 200,
                        R"({"id":"batch-1","status":"in_progress","input_file_id":"file-batch-1"})");
            } else if (path == "/v1/batches/batch-1" &&
                       method == "GET") {
                respond(client, 200,
                        R"({"id":"batch-1","status":"completed","output_file_id":"file-out-1","error_file_id":"file-err-1"})");
            } else if (path == "/v1/files/file-out-1/content" &&
                       method == "GET") {
                respond(client, 200,
                        R"({"custom_id":"jing-1","response":{"status_code":200,"body":{"usage":{"prompt_tokens":100,"completion_tokens":20,"total_tokens":120,"prompt_tokens_details":{"cached_tokens":30,"cache_write_tokens":40}}}}})"
                        "\n");
            } else if (path == "/v1/files/file-err-1/content" &&
                       method == "GET") {
                respond(client, 200,
                        R"({"custom_id":"jing-2","error":{"message":"failed"}})"
                        "\n");
            } else {
                respond(client, 404, R"({"error":"not found"})");
            }
            (void)::close(client);
        }
    }

    static void respond(int client, int status, std::string_view body) {
        std::string response =
            "HTTP/1.1 " + std::to_string(status) + " OK\r\n"
            "Content-Type: application/json\r\nContent-Length: " +
            std::to_string(body.size()) +
            "\r\nConnection: close\r\n\r\n";
        response.append(body);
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
    }

    int fd_ = -1;
    std::uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::jthread thread_;
    mutable std::mutex mutex_;
    std::string saw_authorization;
    std::string saw_upload;
    std::string saw_create;
};

} // namespace

int main() {
    FakeKimiBatchServer server;
    jing::KimiBatchConfig config{
        .base_url = server.url("/v1"),
        .api_key = "test-kimi-key",
        .timeout_ms = 5000,
    };
    const std::string jsonl =
        R"({"custom_id":"jing-1","method":"POST","url":"/v1/chat/completions","body":{"model":"kimi-k3.1-pro","messages":[]}})"
        "\n";
    auto submitted = jing::kimi_batch_submit(config, jsonl);
    check(submitted.has_value() && submitted->value("id", "") == "batch-1",
          "Kimi batch upload and create");
    check(server.authorization() == "Bearer test-kimi-key",
          "Kimi batch uses Bearer API key");
    const std::string upload = server.upload();
    check(upload.find("name=\"purpose\"") != std::string::npos &&
              upload.find("batch") != std::string::npos &&
              upload.find("name=\"file\"") != std::string::npos,
          "Kimi batch upload is multipart with purpose and file");
    const std::string create = server.create();
    check(create.find("\"input_file_id\":\"file-batch-1\"") !=
                  std::string::npos &&
              create.find(
                  "\"endpoint\":\"/v1/chat/completions\"") !=
                  std::string::npos,
          "Kimi batch create carries file id and endpoint");

    auto results = jing::kimi_batch_results(config, "batch-1");
    check(results.has_value(), "Kimi batch results download");
    if (results) {
        check(results->value("status", "") == "completed" &&
                  results->value("succeeded", 0) == 1 &&
                  results->value("billing_multiplier", 0.0) == 0.6,
              "Kimi batch results summarize output");
        check(results->contains("error_output") &&
                  results->contains("output"),
              "Kimi batch downloads output and error files");
    }
    return failures == 0 ? 0 : 1;
}
