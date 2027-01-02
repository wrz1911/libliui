#include "deepseek_account.hpp"
#include <libliui/core/base64.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <spawn.h>
#include <string>
#include <string_view>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#include "libliui/net/http.hpp"

extern char **environ;

namespace jing {
namespace {

constexpr std::string_view kPlatformOrigin =
    "https://platform.deepseek.com";
constexpr std::string_view kClientVersion = "0.3.0-rc.2";
constexpr std::string_view kBrowserUserAgent =
    "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/130.0 Safari/537.36";

std::uint32_t rotr(std::uint32_t value, unsigned bits) {
    return (value >> bits) | (value << (32u - bits));
}

std::array<std::uint8_t, 32> sha256(std::string_view data) {
    static constexpr std::array<std::uint32_t, 64> constants{
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
        0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
        0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };
    std::array<std::uint32_t, 8> state{
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
    };
    std::string message(data);
    const std::uint64_t bits =
        static_cast<std::uint64_t>(data.size()) * 8u;
    message.push_back(static_cast<char>(0x80));
    while (message.size() % 64u != 56u) {
        message.push_back('\0');
    }
    for (int index = 7; index >= 0; --index) {
        message.push_back(
            static_cast<char>(bits >> (index * 8)));
    }
    for (std::size_t offset = 0; offset < message.size(); offset += 64) {
        std::array<std::uint32_t, 64> words{};
        for (std::size_t index = 0; index < 16; ++index) {
            const std::size_t position = offset + index * 4;
            words[index] =
                (static_cast<std::uint32_t>(
                     static_cast<unsigned char>(message[position]))
                 << 24) |
                (static_cast<std::uint32_t>(
                     static_cast<unsigned char>(message[position + 1]))
                 << 16) |
                (static_cast<std::uint32_t>(
                     static_cast<unsigned char>(message[position + 2]))
                 << 8) |
                static_cast<std::uint32_t>(
                    static_cast<unsigned char>(message[position + 3]));
        }
        for (std::size_t index = 16; index < 64; ++index) {
            const std::uint32_t s0 =
                rotr(words[index - 15], 7) ^
                rotr(words[index - 15], 18) ^
                (words[index - 15] >> 3);
            const std::uint32_t s1 =
                rotr(words[index - 2], 17) ^
                rotr(words[index - 2], 19) ^
                (words[index - 2] >> 10);
            words[index] = words[index - 16] + s0 +
                           words[index - 7] + s1;
        }
        std::uint32_t a = state[0];
        std::uint32_t b = state[1];
        std::uint32_t c = state[2];
        std::uint32_t d = state[3];
        std::uint32_t e = state[4];
        std::uint32_t f = state[5];
        std::uint32_t g = state[6];
        std::uint32_t h = state[7];
        for (std::size_t index = 0; index < 64; ++index) {
            const std::uint32_t big1 =
                rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t choose = (e & f) ^ (~e & g);
            const std::uint32_t temp1 =
                h + big1 + choose + constants[index] + words[index];
            const std::uint32_t big0 =
                rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t majority =
                (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = big0 + majority;
            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
        state[5] += f;
        state[6] += g;
        state[7] += h;
    }
    std::array<std::uint8_t, 32> digest{};
    for (std::size_t index = 0; index < state.size(); ++index) {
        digest[index * 4] =
            static_cast<std::uint8_t>(state[index] >> 24);
        digest[index * 4 + 1] =
            static_cast<std::uint8_t>(state[index] >> 16);
        digest[index * 4 + 2] =
            static_cast<std::uint8_t>(state[index] >> 8);
        digest[index * 4 + 3] =
            static_cast<std::uint8_t>(state[index]);
    }
    return digest;
}

std::array<std::uint8_t, 32> random_bytes() {
    std::array<std::uint8_t, 32> bytes{};
    std::size_t received = 0;
    while (received < bytes.size()) {
        const ssize_t count =
            ::getrandom(bytes.data() + received,
                        bytes.size() - received, 0);
        if (count > 0) {
            received += static_cast<std::size_t>(count);
            continue;
        }
        if (count < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    if (received != bytes.size()) {
        const int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            received = 0;
            while (received < bytes.size()) {
                const ssize_t count =
                    ::read(fd, bytes.data() + received,
                           bytes.size() - received);
                if (count <= 0) {
                    break;
                }
                received += static_cast<std::size_t>(count);
            }
            (void)::close(fd);
        }
    }
    return bytes;
}

std::string base64url(std::string_view input) {
    return libliui::base64::base64url_encode(input);
}

std::string url_decode(std::string_view input) {
    std::string output;
    for (std::size_t index = 0; index < input.size(); ++index) {
        if (input[index] == '%' && index + 2 < input.size()) {
            const auto hex = [](char character) -> int {
                if (character >= '0' && character <= '9') {
                    return character - '0';
                }
                if (character >= 'a' && character <= 'f') {
                    return character - 'a' + 10;
                }
                if (character >= 'A' && character <= 'F') {
                    return character - 'A' + 10;
                }
                return -1;
            };
            const int high = hex(input[index + 1]);
            const int low = hex(input[index + 2]);
            if (high >= 0 && low >= 0) {
                output.push_back(
                    static_cast<char>((high << 4) | low));
                index += 2;
                continue;
            }
        }
        output.push_back(input[index] == '+' ? ' ' : input[index]);
    }
    return output;
}

std::string query_value(std::string_view url,
                        std::string_view name) {
    const auto question = url.find('?');
    if (question == std::string_view::npos) {
        return {};
    }
    std::string_view query = url.substr(question + 1);
    const auto hash = query.find('#');
    if (hash != std::string_view::npos) {
        query = query.substr(0, hash);
    }
    while (!query.empty()) {
        const auto ampersand = query.find('&');
        const std::string_view pair =
            query.substr(0, ampersand);
        const auto equals = pair.find('=');
        if (equals != std::string_view::npos &&
            pair.substr(0, equals) == name) {
            return url_decode(pair.substr(equals + 1));
        }
        if (ampersand == std::string_view::npos) {
            break;
        }
        query.remove_prefix(ampersand + 1);
    }
    return {};
}

std::string timezone_offset_seconds() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    if (::localtime_r(&now, &local) == nullptr) {
        return "0";
    }
    return std::to_string(local.tm_gmtoff);
}

std::string client_headers() {
    std::string headers;
    headers += "x-client-platform: desktop-linux\r\n";
    headers += "x-client-version: ";
    headers += kClientVersion;
    headers += "\r\nx-client-bundle-id: \r\n";
    headers += "x-client-locale: zh_CN\r\n";
    headers += "x-client-timezone-offset: ";
    headers += timezone_offset_seconds();
    headers += "\r\n";
    return headers;
}

std::expected<nlohmann::json, std::string>
platform_request(std::string_view method, std::string_view path,
                 const nlohmann::json *body, std::string_view token) {
    libliui::net::Request request;
    request.method = std::string(method);
    request.url = std::string(kPlatformOrigin) + std::string(path);
    request.headers = "User-Agent: ";
    request.headers += kBrowserUserAgent;
    request.headers += "\r\nAccept: application/json\r\n";
    request.headers += "Content-Type: application/json\r\n";
    request.headers += "Origin: https://platform.deepseek.com\r\n";
    request.headers += "Referer: https://platform.deepseek.com/\r\n";
    request.headers += client_headers();
    if (!token.empty()) {
        request.headers += "x-dsh-auth-token: ";
        request.headers += token;
        request.headers += "\r\n";
    }
    if (body != nullptr) {
        request.body = body->dump();
    }
    request.timeout_ms = 30000;
    request.follow_redirects = false;
    auto response = libliui::net::perform(request);
    if (!response) {
        return std::unexpected("平台请求失败: " +
                               std::string(response.error().message));
    }
    if (response->status_code < 200 ||
        response->status_code >= 300) {
        return std::unexpected(
            "平台返回 HTTP " +
            std::to_string(response->status_code));
    }
    try {
        const nlohmann::json envelope =
            nlohmann::json::parse(response->body);
        if (!envelope.is_object() ||
            !envelope.contains("code") ||
            envelope["code"].get<int>() != 0 ||
            !envelope.contains("data") ||
            !envelope["data"].is_object()) {
            return std::unexpected("平台返回了无效响应");
        }
        const auto &data = envelope["data"];
        if (!data.contains("biz_code") ||
            data["biz_code"].get<int>() != 0 ||
            !data.contains("biz_data")) {
            return std::unexpected("平台业务拒绝");
        }
        return data["biz_data"];
    } catch (...) {
        return std::unexpected("平台响应不是合法 JSON");
    }
}

bool open_browser(std::string_view url) {
    for (const char *program : {"xdg-open", "gio"}) {
        std::array<char *, 5> arguments{};
        std::string program_copy(program);
        std::string url_copy(url);
        if (program_copy == "gio") {
            arguments = {program_copy.data(),
                         const_cast<char *>("open"),
                         url_copy.data(), nullptr, nullptr};
        } else {
            arguments = {program_copy.data(), url_copy.data(), nullptr,
                         nullptr, nullptr};
        }
        posix_spawn_file_actions_t actions;
        if (::posix_spawn_file_actions_init(&actions) != 0) {
            continue;
        }
        (void)::posix_spawn_file_actions_addopen(
            &actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
        (void)::posix_spawn_file_actions_addopen(
            &actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
        pid_t pid = -1;
        const int result = ::posix_spawnp(
            &pid, program, &actions, nullptr, arguments.data(),
            environ);
        ::posix_spawn_file_actions_destroy(&actions);
        if (result == 0 && pid > 0) {
            int status = 0;
            while (::waitpid(pid, &status, 0) < 0) {
                if (errno != EINTR) {
                    return false;
                }
            }
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
                return true;
            }
        }
    }
    return false;
}

struct Loopback {
    int fd = -1;
    std::uint16_t port = 0;
};

std::expected<Loopback, std::string> create_loopback() {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return std::unexpected("不能创建本地回调 socket");
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    if (::bind(fd, reinterpret_cast<sockaddr *>(&address),
               sizeof(address)) != 0 ||
        ::listen(fd, 4) != 0) {
        (void)::close(fd);
        return std::unexpected("不能监听本地回调端口");
    }
    socklen_t length = sizeof(address);
    if (::getsockname(fd, reinterpret_cast<sockaddr *>(&address),
                      &length) != 0) {
        (void)::close(fd);
        return std::unexpected("不能读取本地回调端口");
    }
    Loopback loopback;
    loopback.fd = fd;
    loopback.port = ntohs(address.sin_port);
    return loopback;
}

struct Callback {
    std::string code;
    std::string state;
    std::string error;
};

std::expected<Callback, std::string> wait_callback(
    Loopback &loopback, std::string_view expected_state,
    std::stop_token stop, int timeout_seconds) {
    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::seconds(timeout_seconds);
    while (std::chrono::steady_clock::now() < deadline) {
        if (stop.stop_requested()) {
            return std::unexpected("已取消登录");
        }
        pollfd descriptor{loopback.fd, POLLIN, 0};
        const int ready = ::poll(&descriptor, 1, 200);
        if (ready <= 0) {
            continue;
        }
        const int client = ::accept4(
            loopback.fd, nullptr, nullptr, SOCK_CLOEXEC);
        if (client < 0) {
            continue;
        }
        std::string request;
        std::array<char, 4096> buffer{};
        while (request.find("\r\n\r\n") == std::string::npos &&
               request.size() < 16u * 1024u) {
            const ssize_t count = ::recv(client, buffer.data(),
                                         buffer.size(), 0);
            if (count <= 0) {
                break;
            }
            request.append(buffer.data(),
                           static_cast<std::size_t>(count));
        }
        const auto line_end = request.find("\r\n");
        const std::string_view line(request.data(),
                                    line_end == std::string::npos
                                        ? request.size()
                                        : line_end);
        const auto first_space = line.find(' ');
        const auto second_space =
            first_space == std::string_view::npos
                ? std::string_view::npos
                : line.find(' ', first_space + 1);
        std::string_view target;
        if (first_space != std::string_view::npos &&
            second_space != std::string_view::npos) {
            target = line.substr(
                first_space + 1, second_space - first_space - 1);
        }
        const auto path_end = target.find('?');
        const std::string_view path = target.substr(0, path_end);
        if (path != "/oauth/callback") {
            const std::string response =
                "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n"
                "Connection: close\r\n\r\n";
            (void)::send(client, response.data(), response.size(),
                         MSG_NOSIGNAL);
            (void)::close(client);
            continue;
        }
        Callback callback;
        callback.code = query_value(target, "code");
        callback.state = query_value(target, "state");
        callback.error = query_value(target, "error");
        const bool state_ok =
            callback.state.size() == expected_state.size() &&
            std::equal(callback.state.begin(), callback.state.end(),
                       expected_state.begin());
        const bool success = state_ok && !callback.code.empty() &&
                             callback.error.empty();
        const std::string body =
            success
                ? "<html><body><h3>DeepSeek 登录完成</h3>"
                  "<p>可以关闭此标签页并返回景。</p></body></html>"
                : "<html><body><h3>DeepSeek 登录失败</h3>"
                  "<p>请关闭此标签页并重试。</p></body></html>";
        const std::string response =
            std::string("HTTP/1.1 ") +
            (success ? "200 OK" : "400 Bad Request") +
            "\r\nContent-Type: text/html; charset=utf-8\r\n"
            "Content-Length: " + std::to_string(body.size()) +
            "\r\nConnection: close\r\n\r\n" + body;
        (void)::send(client, response.data(), response.size(),
                     MSG_NOSIGNAL);
        (void)::close(client);
        if (!success) {
            return std::unexpected(
                callback.error.empty() ? "登录回调 state 不匹配"
                                       : "登录被拒绝: " + callback.error);
        }
        return callback;
    }
    return std::unexpected("等待浏览器登录超时");
}

std::string device_model() {
    return "linux-x64";
}

std::string os_version() {
    utsname info{};
    if (::uname(&info) != 0) {
        return "linux";
    }
    return std::string("linux ") + info.release;
}

std::string make_uuid() {
    auto bytes = random_bytes();
    bytes[6] = static_cast<std::uint8_t>(
        (bytes[6] & 0x0fu) | 0x40u);
    bytes[8] = static_cast<std::uint8_t>(
        (bytes[8] & 0x3fu) | 0x80u);
    static constexpr char hex[] = "0123456789abcdef";
    std::string output;
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        if (index == 4 || index == 6 || index == 8 || index == 10) {
            output.push_back('-');
        }
        output.push_back(hex[bytes[index] >> 4]);
        output.push_back(hex[bytes[index] & 0x0fu]);
    }
    return output;
}

std::string read_text(const std::filesystem::path &path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return {};
    }
    std::string text;
    std::array<char, 4096> buffer{};
    for (;;) {
        const ssize_t count = ::read(fd, buffer.data(), buffer.size());
        if (count <= 0) {
            break;
        }
        text.append(buffer.data(), static_cast<std::size_t>(count));
    }
    (void)::close(fd);
    return text;
}

bool write_private_file(const std::filesystem::path &path,
                        std::string_view text) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    static std::atomic<std::uint64_t> counter{0};
    std::filesystem::path temporary;
    int fd = -1;
    for (int attempt = 0; attempt < 8 && fd < 0; ++attempt) {
        temporary =
            path.string() + ".tmp-" +
            std::to_string(static_cast<long long>(::getpid())) + "-" +
            std::to_string(counter.fetch_add(1));
        fd = ::open(temporary.c_str(),
                    O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0 && errno != EEXIST) {
            return false;
        }
    }
    if (fd < 0) {
        return false;
    }
    std::size_t offset = 0;
    bool ok = true;
    while (offset < text.size()) {
        const ssize_t count =
            ::write(fd, text.data() + offset, text.size() - offset);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            ok = false;
            break;
        }
        offset += static_cast<std::size_t>(count);
    }
    if (ok) {
        ok = ::fsync(fd) == 0;
    }
    if (::close(fd) != 0) {
        ok = false;
    }
    if (!ok || ::rename(temporary.c_str(), path.c_str()) != 0) {
        (void)::unlink(temporary.c_str());
        return false;
    }
    const int dir_fd = ::open(path.parent_path().c_str(),
                              O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir_fd >= 0) {
        (void)::fsync(dir_fd);
        (void)::close(dir_fd);
    }
    return true;
}

} // namespace

bool open_external_url(std::string_view url) { return open_browser(url); }

DeepSeekAccount::DeepSeekAccount(std::filesystem::path state_root)
    : state_root_(std::move(state_root)),
      account_file_(state_root_ / "deepseek-account.json"),
      device_file_(state_root_ / "deepseek-device.json") {}

std::shared_ptr<DeepSeekAccount>
DeepSeekAccount::open(const std::filesystem::path &state_root) {
    auto account = std::shared_ptr<DeepSeekAccount>(
        new DeepSeekAccount(state_root));
    (void)account->load();
    return account;
}

bool DeepSeekAccount::load() {
    const std::string text = read_text(account_file_);
    if (text.empty()) {
        return false;
    }
    try {
        const nlohmann::json value = nlohmann::json::parse(text);
        std::lock_guard lock(mutex_);
        if (value.contains("token") && value["token"].is_string()) {
            token_ = value["token"].get<std::string>();
        }
        if (value.contains("name") && value["name"].is_string()) {
            name_ = value["name"].get<std::string>();
        }
        if (value.contains("contact") && value["contact"].is_string()) {
            contact_ = value["contact"].get<std::string>();
        }
        if (value.contains("issuer") && value["issuer"].is_string()) {
            issuer_ = value["issuer"].get<std::string>();
        }
        if (value.contains("auth_invalid_reason") &&
            value["auth_invalid_reason"].is_string()) {
            auth_invalid_reason_ =
                value["auth_invalid_reason"].get<std::string>();
        }
        return !token_.empty();
    } catch (...) {
        return false;
    }
}

bool DeepSeekAccount::save() const {
    nlohmann::json value = nlohmann::json::object();
    {
        std::lock_guard lock(mutex_);
        value["token"] = token_;
        value["name"] = name_;
        value["contact"] = contact_;
        value["issuer"] = issuer_;
        value["auth_invalid_reason"] = auth_invalid_reason_;
    }
    return write_private_file(account_file_, value.dump());
}

bool DeepSeekAccount::logged_in() const {
    std::lock_guard lock(mutex_);
    return !token_.empty();
}

std::string DeepSeekAccount::token() const {
    std::lock_guard lock(mutex_);
    return token_;
}

std::string DeepSeekAccount::auth_invalid_reason() const {
    std::lock_guard lock(mutex_);
    return auth_invalid_reason_;
}

bool DeepSeekAccount::invalidate_rejected_token(
    std::string_view rejected_token, std::string_view reason) {
    if (rejected_token.empty()) {
        return false;
    }
    {
        std::lock_guard lock(mutex_);
        if (token_.empty() || token_ != rejected_token) {
            return false;
        }
        token_.clear();
        auth_invalid_reason_ = reason.empty()
            ? std::string("DeepSeek 登录态已失效（HTTP 401），请重新连接账号。")
            : std::string(reason);
    }
    return save();
}

std::string DeepSeekAccount::name() const {
    std::lock_guard lock(mutex_);
    return name_;
}

std::string DeepSeekAccount::contact() const {
    std::lock_guard lock(mutex_);
    return contact_;
}

std::string DeepSeekAccount::device_id() {
    const std::string text = read_text(device_file_);
    if (!text.empty()) {
        try {
            const nlohmann::json value = nlohmann::json::parse(text);
            if (value.contains("id") && value["id"].is_string()) {
                return value["id"].get<std::string>();
            }
        } catch (...) {
        }
    }
    const std::string id = make_uuid();
    nlohmann::json value = nlohmann::json::object();
    value["id"] = id;
    (void)write_private_file(device_file_, value.dump());
    return id;
}

bool DeepSeekAccount::login(std::stop_token stop, std::string &error) {
    error.clear();
    auto loopback = create_loopback();
    if (!loopback) {
        error = loopback.error();
        return false;
    }
    const std::string redirect_uri =
        "http://127.0.0.1:" + std::to_string(loopback->port) +
        "/oauth/callback";
    const auto verifierBytes = random_bytes();
    const auto stateBytes = random_bytes();
    const std::string stable_verifier = base64url(
        std::string_view(
            reinterpret_cast<const char *>(verifierBytes.data()),
            verifierBytes.size()));
    const std::string stable_state = base64url(
        std::string_view(
            reinterpret_cast<const char *>(stateBytes.data()),
            stateBytes.size()));
    const std::array<std::uint8_t, 32> stable_digest =
        sha256(stable_verifier);
    const std::string stable_challenge = base64url(
        std::string_view(
            reinterpret_cast<const char *>(stable_digest.data()),
            stable_digest.size()));
    nlohmann::json init_body;
    init_body["code_challenge"] = stable_challenge;
    init_body["code_challenge_method"] = "S256";
    init_body["state"] = stable_state;
    init_body["redirect_uri"] = redirect_uri;
    init_body["locale"] = "zh_CN";
    init_body["login_source"] = "desktop";
    const auto init = platform_request(
        "POST", "/auth-api/v0/dsh/auth_init", &init_body, {});
    if (!init) {
        (void)::close(loopback->fd);
        error = init.error();
        return false;
    }
    if (!init->contains("authorize_url") ||
        !init->contains("expires_in") ||
        !(*init)["authorize_url"].is_string() ||
        !(*init)["expires_in"].is_number_integer()) {
        (void)::close(loopback->fd);
        error = "DeepSeek 登录初始化响应缺少字段";
        return false;
    }
    const std::string authorize_url =
        (*init)["authorize_url"].get<std::string>();
    const int expires_in = std::clamp(
        (*init)["expires_in"].get<int>(), 1, 300);
    if (!open_browser(authorize_url)) {
        (void)::close(loopback->fd);
        error = "不能打开浏览器";
        return false;
    }
    const auto callback =
        wait_callback(*loopback, stable_state, stop, expires_in);
    if (!callback) {
        (void)::close(loopback->fd);
        error = callback.error();
        return false;
    }
    nlohmann::json exchange_body;
    exchange_body["code"] = callback->code;
    exchange_body["code_verifier"] = stable_verifier;
    exchange_body["redirect_uri"] = redirect_uri;
    exchange_body["device_id"] = device_id();
    exchange_body["device_model"] = device_model();
    exchange_body["os_version"] = os_version();
    const auto exchange = platform_request(
        "POST", "/auth-api/v0/dsh/auth_exchange", &exchange_body, {});
    (void)::close(loopback->fd);
    if (!exchange) {
        error = exchange.error();
        return false;
    }
    if (!exchange->contains("token") ||
        !(*exchange)["token"].is_string() ||
        (*exchange)["token"].get<std::string>().empty()) {
        error = "DeepSeek 登录交换响应缺少 token";
        return false;
    }
    std::string name;
    std::string contact;
    if (exchange->contains("user") && (*exchange)["user"].is_object()) {
        name = (*exchange)["user"].value("name", "");
        contact = (*exchange)["user"].value("email", "");
    }
    {
        std::lock_guard lock(mutex_);
        token_ = (*exchange)["token"].get<std::string>();
        issuer_ = std::string(kPlatformOrigin);
        auth_invalid_reason_.clear();
        if (!name.empty()) {
            name_ = name;
        }
        if (!contact.empty()) {
            contact_ = contact;
        }
    }
    const auto profile = platform_request(
        "GET", "/auth-api/v0/users/current", nullptr,
        token());
    if (profile && profile->is_object()) {
        std::string profile_name =
            profile->value("name", "");
        std::string profile_contact =
            profile->value("email", "");
        if (profile->contains("id_profile") &&
            (*profile)["id_profile"].is_object()) {
            profile_name = (*profile)["id_profile"].value(
                "name", profile_name);
        }
        std::lock_guard lock(mutex_);
        if (!profile_name.empty()) {
            name_ = profile_name;
        }
        if (!profile_contact.empty()) {
            contact_ = profile_contact;
        }
    }
    if (!save()) {
        error = "不能保存 DeepSeek 账号凭据";
        return false;
    }
    return true;
}

bool DeepSeekAccount::logout(std::string &error) {
    error.clear();
    std::string token;
    {
        std::lock_guard lock(mutex_);
        token = token_;
        token_.clear();
        name_.clear();
        contact_.clear();
        issuer_.clear();
        auth_invalid_reason_.clear();
    }
    const bool saved = save();
    if (!token.empty()) {
        const auto response = platform_request(
            "POST", "/auth-api/v0/users/logout", nullptr, token);
        if (!response) {
            error = response.error();
        }
    }
    if (!saved) {
        error = "不能清除本机账号凭据";
    }
    return saved;
}

} // namespace jing
