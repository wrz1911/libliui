// C ABI client for libliui-unixd (libliui-unix/0.2 binary multiplexed framing).
//
// 0.2 协议：32 字节定长小端头（magic/version/type/flags/req_id/json_len/body_len）+
// JSON 控制体 + 裸二进制 payload（去 base64）。同一 client 支持多线程并发请求
// （单 reader 线程按 req_id 路由响应，write_mutex 原子写整帧）。
// 超时 / continue_fn 取消：仅对对应 req_id 发 CANCEL 帧并忽略迟到响应，连接保持健康继续复用；
// 错帧 / 坏 magic / EOF / 写失败：标记 poisoned 关闭旧 fd，下一次请求前自动重连并重握手。

#include "libliui/unix/unix.h"
#include "libliui/unix/file.h"
#include "wire_protocol.hpp"
#include <libliui/core/base64.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <new>
#include <limits>
#include <optional>
#include <poll.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>
#include <unistd.h>

namespace wire = libliui::unix_wire;
using Clock = std::chrono::steady_clock;

struct PendingRequest {
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    nlohmann::json response;
    std::string payload;
    std::deque<std::pair<nlohmann::json, std::string>> events;
};

struct libliui_unix_client {
    std::string path;
    std::atomic<int> fd{-1};
    std::mutex write_mutex;
    std::mutex lifecycle_mutex;
    std::atomic<std::uint64_t> next_req_id{2};
    std::mutex pending_mutex;
    std::unordered_map<std::uint64_t, std::shared_ptr<PendingRequest>> pending;
    std::thread reader;
    std::atomic<bool> reader_stop{false};
    std::atomic<bool> broken{true};
    std::atomic<int> timeout_ms{15000};
    std::string broken_reason;
};

namespace {

constexpr std::size_t max_remote_file_io = 8u * 1024u * 1024u;
constexpr int default_hello_timeout_ms = 5000;
constexpr int default_send_timeout_ms = 10000;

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

char *allocate_bytes(const char *data, std::size_t size, std::uint32_t *out_length) {
    if (size > std::numeric_limits<std::uint32_t>::max()) {
        errno = EFBIG;
        return nullptr;
    }
    auto *buffer = static_cast<char *>(std::malloc(size + 1));
    if (buffer == nullptr) {
        return nullptr;
    }
    if (size > 0 && data != nullptr) {
        std::memcpy(buffer, data, size);
    }
    buffer[size] = '\0';
    if (out_length != nullptr) {
        *out_length = static_cast<std::uint32_t>(size);
    }
    return buffer;
}

bool valid_remote_path(const char *path, std::uint32_t length) {
    return path != nullptr && length > 0 &&
           memchr(path, '\0', length) == nullptr;
}

bool valid_u64(const nlohmann::json &obj, const char *key, std::uint64_t &out) {
    if (!obj.contains(key) || !obj[key].is_number_unsigned()) {
        if (!obj.contains(key) || !obj[key].is_number_integer() ||
            obj[key].get<std::int64_t>() < 0) {
            return false;
        }
        out = static_cast<std::uint64_t>(obj[key].get<std::int64_t>());
        return true;
    }
    out = obj[key].get<std::uint64_t>();
    return true;
}

bool wait_fd(int fd, short events, std::chrono::steady_clock::time_point deadline,
             const std::atomic<bool> *stop_flag) {
    for (;;) {
        if (stop_flag != nullptr && stop_flag->load(std::memory_order_acquire)) {
            errno = ECANCELED;
            return false;
        }
        const auto now = Clock::now();
        if (now >= deadline) {
            errno = ETIMEDOUT;
            return false;
        }
        const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        pollfd pfd{fd, events, 0};
        const int r = ::poll(&pfd, 1, static_cast<int>(std::max<long long>(1, std::min<long long>(rem, 500))));
        if (r > 0) {
            if ((pfd.revents & (POLLERR | POLLNVAL)) != 0) {
                errno = ECONNRESET;
                return false;
            }
            if ((pfd.revents & events) != 0 || (pfd.revents & POLLHUP) != 0) {
                return true;
            }
            continue;
        }
        if (r == 0) {
            continue;
        }
        if (errno != EINTR) {
            return false;
        }
    }
}

bool write_all(int fd, const char *data, std::size_t size,
               std::chrono::steady_clock::time_point deadline) {
    std::size_t off = 0;
    while (off < size) {
        const auto now = Clock::now();
        if (now >= deadline) {
            errno = ETIMEDOUT;
            return false;
        }
        const ssize_t n = ::send(fd, data + off, size - off, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n > 0) {
            off += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            if (!wait_fd(fd, POLLOUT, deadline, nullptr)) return false;
            continue;
        }
        return false;
    }
    return true;
}

bool read_full(int fd, std::uint8_t *dst, std::size_t size,
               std::chrono::steady_clock::time_point deadline,
               const std::atomic<bool> *stop_flag) {
    std::size_t off = 0;
    while (off < size) {
        const ssize_t n = ::recv(fd, dst + off, size - off, MSG_DONTWAIT);
        if (n > 0) {
            off += static_cast<std::size_t>(n);
            continue;
        }
        if (n == 0) {
            errno = ECONNRESET;
            return false;
        }
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if (!wait_fd(fd, POLLIN, deadline, stop_flag)) return false;
            continue;
        }
        return false;
    }
    return true;
}

libliui_result open_socket_nonblock(const std::string &path, int timeout_ms, int &out_fd) {
    out_fd = -1;
    sockaddr_un address{};
    if (path.empty() || path.size() >= sizeof(address.sun_path)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return LIBLIUI_RESULT_PLATFORM;
    int rc = ::connect(fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address));
    if (rc != 0) {
        if (errno != EINPROGRESS && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            const int saved = errno;
            ::close(fd);
            errno = saved;
            return LIBLIUI_RESULT_PLATFORM;
        }
        const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms > 0 ? timeout_ms : default_hello_timeout_ms);
        if (!wait_fd(fd, POLLOUT, deadline, nullptr)) {
            const int saved = errno;
            ::close(fd);
            errno = saved;
            return LIBLIUI_RESULT_PLATFORM;
        }
        int so_err = 0;
        socklen_t len = sizeof(so_err);
        if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &len) != 0 || so_err != 0) {
            if (so_err != 0) errno = so_err;
            const int saved = errno;
            ::close(fd);
            errno = saved;
            return LIBLIUI_RESULT_PLATFORM;
        }
    }
    out_fd = fd;
    return LIBLIUI_RESULT_OK;
}

bool has_required_caps(const nlohmann::json &result) {
    if (!result.is_object() || !result.contains("capabilities") ||
        !result["capabilities"].is_array()) return false;
    for (const auto req : wire::required_caps) {
        bool found = false;
        for (const auto &item : result["capabilities"]) {
            if (item.is_string() && item.get<std::string>() == req) {
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

libliui_result send_one_frame(int fd, std::uint16_t type, std::uint64_t req_id,
                              std::string_view json, std::string_view payload,
                              int timeout_ms) {
    std::string frame = wire::encode_frame(type, req_id, json, payload);
    const int ms = timeout_ms > 0 ? timeout_ms : default_send_timeout_ms;
    if (!write_all(fd, frame.data(), frame.size(), Clock::now() + std::chrono::milliseconds(ms))) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    return LIBLIUI_RESULT_OK;
}

// 同步读一帧（仅用于握手阶段 reader 线程启动前）。
bool read_sync_frame(int fd, wire::Header &hdr, nlohmann::json &jout,
                     std::string &payload, int timeout_ms) {
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms > 0 ? timeout_ms : default_hello_timeout_ms);
    std::uint8_t raw_hdr[wire::header_size];
    if (!read_full(fd, raw_hdr, sizeof(raw_hdr), deadline, nullptr)) return false;
    if (!wire::decode_header(raw_hdr, hdr)) {
        errno = EPROTO;
        return false;
    }
    std::string js(hdr.json_len, '\0');
    if (hdr.json_len > 0 &&
        !read_full(fd, reinterpret_cast<std::uint8_t *>(js.data()), hdr.json_len, deadline, nullptr)) {
        return false;
    }
    if (hdr.body_len > 0) {
        payload.resize(static_cast<std::size_t>(hdr.body_len));
        if (!read_full(fd, reinterpret_cast<std::uint8_t *>(payload.data()), payload.size(), deadline, nullptr)) {
            return false;
        }
    } else {
        payload.clear();
    }
    try {
        jout = nlohmann::json::parse(js);
    } catch (...) {
        errno = EPROTO;
        return false;
    }
    return true;
}

void mark_client_broken(libliui_unix_client *client, std::string_view reason) {
    std::unordered_map<std::uint64_t, std::shared_ptr<PendingRequest>> to_wake;
    {
        std::lock_guard plock(client->pending_mutex);
        if (client->broken.load(std::memory_order_acquire)) {
            // 已标记 broken 的，仅唤醒仍残留在 map 的项。
        }
        client->broken_reason = std::string(reason);
        client->broken.store(true, std::memory_order_release);
        to_wake.swap(client->pending);
    }
    {
        std::lock_guard wlock(client->write_mutex);
        const int old_fd = client->fd.exchange(-1, std::memory_order_acq_rel);
        if (old_fd >= 0) {
            (void)::shutdown(old_fd, SHUT_RDWR);
            (void)::close(old_fd);
        }
    }
    for (auto &entry : to_wake) {
        auto &p = *entry.second;
        std::lock_guard lock(p.mutex);
        if (!p.done) {
            p.response = {{"ok", false}, {"error", std::string(reason)}, {"code", static_cast<int>(LIBLIUI_RESULT_PLATFORM)}};
            p.done = true;
        }
        p.cv.notify_all();
    }
}

void reader_loop(libliui_unix_client *client) {
    for (;;) {
        if (client->reader_stop.load(std::memory_order_acquire)) return;
        const int fd = client->fd.load(std::memory_order_acquire);
        if (fd < 0) return;
        std::uint8_t raw_hdr[wire::header_size];
        if (!read_full(fd, raw_hdr, sizeof(raw_hdr),
                       Clock::now() + std::chrono::hours(24), &client->reader_stop)) {
            if (client->reader_stop.load(std::memory_order_acquire)) return;
            mark_client_broken(client, "unixd connection closed or read failed");
            return;
        }
        wire::Header hdr;
        if (!wire::decode_header(raw_hdr, hdr)) {
            mark_client_broken(client, "unixd protocol frame header invalid (poisoned)");
            return;
        }
        std::string js(hdr.json_len, '\0');
        if (hdr.json_len > 0 &&
            !read_full(fd, reinterpret_cast<std::uint8_t *>(js.data()), hdr.json_len,
                       Clock::now() + std::chrono::hours(24), &client->reader_stop)) {
            if (client->reader_stop.load(std::memory_order_acquire)) return;
            mark_client_broken(client, "unixd frame json read failed");
            return;
        }
        std::string payload;
        if (hdr.body_len > 0) {
            payload.resize(static_cast<std::size_t>(hdr.body_len));
            if (!read_full(fd, reinterpret_cast<std::uint8_t *>(payload.data()), payload.size(),
                           Clock::now() + std::chrono::hours(24), &client->reader_stop)) {
                if (client->reader_stop.load(std::memory_order_acquire)) return;
                mark_client_broken(client, "unixd frame payload read failed");
                return;
            }
        }

        nlohmann::json msg;
        bool json_ok = true;
        try {
            msg = hdr.json_len == 0 ? nlohmann::json::object() : nlohmann::json::parse(js);
        } catch (...) {
            json_ok = false;
        }

        if (hdr.type == wire::type_event) {
            if (!json_ok || !msg.is_object()) continue;
            std::shared_ptr<PendingRequest> p;
            {
                std::lock_guard lock(client->pending_mutex);
                auto it = client->pending.find(hdr.req_id);
                if (it != client->pending.end()) p = it->second;
            }
            if (p) {
                std::lock_guard lock(p->mutex);
                p->events.emplace_back(std::move(msg), std::move(payload));
                p->cv.notify_one();
            }
            continue;
        }
        if (hdr.type == wire::type_response) {
            std::shared_ptr<PendingRequest> p;
            {
                std::lock_guard lock(client->pending_mutex);
                auto it = client->pending.find(hdr.req_id);
                if (it != client->pending.end()) {
                    p = it->second;
                    client->pending.erase(it);
                }
            }
            if (p) {
                std::lock_guard lock(p->mutex);
                if (json_ok && msg.is_object()) {
                    p->response = std::move(msg);
                } else {
                    p->response = {{"ok", false}, {"error", "invalid response JSON"}, {"code", static_cast<int>(LIBLIUI_RESULT_INTERNAL)}};
                }
                p->payload = std::move(payload);
                p->done = true;
                p->cv.notify_all();
            }
            continue;
        }
        // 客户端不期望收到 request/cancel 帧：属于协议错帧，标记 poisoned。
        mark_client_broken(client, "unexpected frame type from unixd (poisoned)");
        return;
    }
}

libliui_result connect_handshake_locked(libliui_unix_client *client) {
    // 停掉旧 reader 与旧 socket（调用方须持有 lifecycle_mutex）。
    client->reader_stop.store(true, std::memory_order_release);
    {
        std::lock_guard wlock(client->write_mutex);
        const int old_fd = client->fd.exchange(-1, std::memory_order_acq_rel);
        if (old_fd >= 0) {
            (void)::shutdown(old_fd, SHUT_RDWR);
            (void)::close(old_fd);
        }
    }
    if (client->reader.joinable()) {
        client->reader.join();
    }
    // 清理上次连接遗留 pending（保险）。
    mark_client_broken(client, "reconnecting");
    client->broken.store(false, std::memory_order_release);

    int fd = -1;
    const libliui_result opened = open_socket_nonblock(client->path, default_hello_timeout_ms, fd);
    if (opened != LIBLIUI_RESULT_OK) return opened;

    nlohmann::json hello;
    hello["op"] = "hello";
    hello["protocol"] = std::string(wire::protocol_name);
    hello["capabilities"] = nlohmann::json::array({"mux", "raw_payload", "resume"});
    if (const char *token = std::getenv("LIBLIUI_UNIX_TOKEN"); token != nullptr && *token != '\0') {
        hello["token"] = token;
    }
    std::string hjson;
    try {
        hjson = hello.dump();
    } catch (...) {
        ::close(fd);
        return LIBLIUI_RESULT_INTERNAL;
    }
    if (send_one_frame(fd, wire::type_request, 1, hjson, {}, default_hello_timeout_ms) != LIBLIUI_RESULT_OK) {
        ::close(fd);
        return LIBLIUI_RESULT_PLATFORM;
    }
    wire::Header hdr;
    nlohmann::json resp;
    std::string payload;
    if (!read_sync_frame(fd, hdr, resp, payload, default_hello_timeout_ms) ||
        hdr.type != wire::type_response || hdr.req_id != 1 ||
        !resp.is_object() || !resp.value("ok", false)) {
        ::close(fd);
        if (errno == ETIMEDOUT) return LIBLIUI_RESULT_PLATFORM;
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    // 双向强校验：服务端返回 protocol 必须严格等于 libliui-unix/0.2 且能力位齐全。
    if (!resp.contains("result") || !resp["result"].is_object()) {
        ::close(fd);
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    const auto &res = resp["result"];
    if (!res.contains("protocol") || !res["protocol"].is_string() ||
        res["protocol"].get<std::string>() != std::string(wire::protocol_name) ||
        !has_required_caps(res)) {
        ::close(fd);
        return LIBLIUI_RESULT_UNSUPPORTED;
    }

    client->broken_reason.clear();
    client->broken.store(false, std::memory_order_release);
    client->reader_stop.store(false, std::memory_order_release);
    {
        std::lock_guard wlock(client->write_mutex);
        client->fd.store(fd, std::memory_order_release);
    }
    client->reader = std::thread(reader_loop, client);
    return LIBLIUI_RESULT_OK;
}

libliui_result ensure_connected(libliui_unix_client *client) {
    if (client == nullptr) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    if (client->fd.load(std::memory_order_acquire) >= 0 &&
        !client->broken.load(std::memory_order_acquire)) {
        return LIBLIUI_RESULT_OK;
    }
    std::lock_guard lock(client->lifecycle_mutex);
    if (client->fd.load(std::memory_order_acquire) >= 0 &&
        !client->broken.load(std::memory_order_acquire)) {
        return LIBLIUI_RESULT_OK;
    }
    return connect_handshake_locked(client);
}

// 内部通用多路复用调用：返回 ok 时的 result JSON 与裸 payload。
struct CallOutcome {
    libliui_result code = LIBLIUI_RESULT_PLATFORM;
    int remote_errno = 0;
    nlohmann::json result;
    std::string payload;
};

CallOutcome perform_call(libliui_unix_client *client,
                         const nlohmann::json &req,
                         std::string_view req_payload,
                         int timeout_ms_override,
                         libliui_unix_shell_stream_fn stream_cb,
                         void *stream_ud,
                         libliui_unix_shell_continue_fn continue_fn,
                         void *continue_ud) {
    CallOutcome out;
    if (client == nullptr) {
        out.code = LIBLIUI_RESULT_INVALID_ARGUMENT;
        return out;
    }
    const libliui_result conn = ensure_connected(client);
    if (conn != LIBLIUI_RESULT_OK) {
        out.code = conn;
        return out;
    }

    const std::uint64_t req_id = client->next_req_id.fetch_add(1, std::memory_order_relaxed);
    auto pending = std::make_shared<PendingRequest>();
    {
        std::lock_guard lock(client->pending_mutex);
        client->pending.emplace(req_id, pending);
    }

    std::string req_text;
    try {
        req_text = req.dump();
    } catch (...) {
        std::lock_guard lock(client->pending_mutex);
        client->pending.erase(req_id);
        out.code = LIBLIUI_RESULT_INVALID_ARGUMENT;
        return out;
    }

    const int configured_timeout = client->timeout_ms.load(std::memory_order_acquire);
    const int eff_timeout = timeout_ms_override >= 0 ? timeout_ms_override : configured_timeout;
    const int send_timeout = eff_timeout > 0 ? eff_timeout : default_send_timeout_ms;
    bool send_failed = false;
    bool not_connected = false;
    int send_errno = 0;
    {
        std::lock_guard wlock(client->write_mutex);
        const int fd = client->fd.load(std::memory_order_acquire);
        if (fd < 0 || client->broken.load(std::memory_order_acquire)) {
            send_failed = true;
            not_connected = true;
            send_errno = ENOTCONN;
        } else {
            const libliui_result sent = send_one_frame(fd, wire::type_request, req_id, req_text, req_payload, send_timeout);
            if (sent != LIBLIUI_RESULT_OK) {
                send_failed = true;
                send_errno = errno != 0 ? errno : EPIPE;
            }
        }
    }
    if (send_failed) {
        // 必须在 write_mutex / pending_mutex 锁外调用 mark_client_broken（其内部会加同两把非递归锁）。
        {
            std::lock_guard lock(client->pending_mutex);
            client->pending.erase(req_id);
        }
        if (!not_connected) {
            mark_client_broken(client, "unixd socket send failed (poisoned)");
        }
        errno = send_errno;
        out.code = not_connected ? LIBLIUI_RESULT_INVALID_STATE : LIBLIUI_RESULT_PLATFORM;
        out.remote_errno = send_errno;
        return out;
    }

    bool cancel_sent = false;
    auto cancel_deadline = Clock::time_point::max();
    const auto start_time = Clock::now();
    const auto hard_deadline = eff_timeout > 0
        ? start_time + std::chrono::milliseconds(eff_timeout)
        : Clock::time_point::max();

    for (;;) {
        // 先批量取出事件并在锁外回调。
        std::deque<std::pair<nlohmann::json, std::string>> batch;
        bool is_done = false;
        nlohmann::json resp_copy;
        std::string payload_copy;
        {
            std::lock_guard lock(pending->mutex);
            batch.swap(pending->events);
            is_done = pending->done;
            if (is_done) {
                resp_copy = pending->response;
                payload_copy = std::move(pending->payload);
            }
        }
        for (const auto &ev : batch) {
            if (stream_cb != nullptr) {
                const auto &meta = ev.first;
                const std::string sname = meta.value("stream", std::string("stdout"));
                const auto sk = sname == "stderr" ? LIBLIUI_UNIX_STREAM_STDERR : LIBLIUI_UNIX_STREAM_STDOUT;
                if (!ev.second.empty()) {
                    const bool keep = stream_cb(stream_ud, sk, ev.second.data(),
                                                static_cast<std::uint32_t>(ev.second.size()));
                    if (!keep && !cancel_sent) {
                        // 回调请求终止：发送 CANCEL 取消该 req_id（不毁连接），等待服务端最终结果或超时兜底。
                        (void)send_one_frame(client->fd.load(), wire::type_cancel, req_id, "{}", {}, 1000);
                        cancel_sent = true;
                        cancel_deadline = Clock::now() + std::chrono::milliseconds(2000);
                    }
                }
            }
        }

        if (is_done) {
            // 若已发过取消且收到响应，把已回调过的输出与最终结果正常返回（符合取消契约）。
            if (!resp_copy.is_object() || !resp_copy.contains("ok") ||
                !resp_copy["ok"].is_boolean()) {
                out.code = LIBLIUI_RESULT_INTERNAL;
                return out;
            }
            if (!resp_copy["ok"].get<bool>()) {
                int code = static_cast<int>(LIBLIUI_RESULT_PLATFORM);
                if (resp_copy.contains("code") && resp_copy["code"].is_number_integer()) {
                    code = resp_copy["code"].get<int>();
                }
                if (resp_copy.contains("errno") && resp_copy["errno"].is_number_integer()) {
                    out.remote_errno = resp_copy["errno"].get<int>();
                }
                out.code = error_code(code);
                return out;
            }
            if (!resp_copy.contains("result") || !resp_copy["result"].is_object()) {
                out.code = LIBLIUI_RESULT_INTERNAL;
                return out;
            }
            out.code = LIBLIUI_RESULT_OK;
            out.result = std::move(resp_copy["result"]);
            out.payload = std::move(payload_copy);
            return out;
        }

        if (!cancel_sent && continue_fn != nullptr && !continue_fn(continue_ud)) {
            (void)send_one_frame(client->fd.load(), wire::type_cancel, req_id, "{}", {}, 1000);
            cancel_sent = true;
            cancel_deadline = Clock::now() + std::chrono::milliseconds(2000);
        }

        const auto now = Clock::now();
        if (cancel_sent && now >= cancel_deadline) {
            // 取消后服务端未及时回最终结果：清理 pending 返回部分输出（不毒化连接）。
            std::lock_guard lock(client->pending_mutex);
            client->pending.erase(req_id);
            out.code = LIBLIUI_RESULT_PLATFORM;
            out.remote_errno = ECANCELED;
            return out;
        }
        if (!cancel_sent && now >= hard_deadline) {
            // 普通请求超时：摘除 pending（迟到响应将被 reader 直接丢弃）+ 发 CANCEL，连接保持健康。
            {
                std::lock_guard lock(client->pending_mutex);
                client->pending.erase(req_id);
            }
            {
                std::lock_guard wlock(client->write_mutex);
                const int fd = client->fd.load(std::memory_order_acquire);
                if (fd >= 0 && !client->broken.load(std::memory_order_acquire)) {
                    (void)send_one_frame(fd, wire::type_cancel, req_id, "{}", {}, 200);
                }
            }
            errno = ETIMEDOUT;
            out.code = LIBLIUI_RESULT_PLATFORM;
            out.remote_errno = ETIMEDOUT;
            return out;
        }

        auto wake_at = hard_deadline;
        if (cancel_sent) wake_at = std::min(wake_at, cancel_deadline);
        wake_at = std::min(wake_at, now + std::chrono::milliseconds(50));
        std::unique_lock lock(pending->mutex);
        pending->cv.wait_until(lock, wake_at, [&] {
            return pending->done || !pending->events.empty();
        });
    }
}

CallOutcome call_simple(libliui_unix_client *client, const nlohmann::json &req, int timeout_override = -1) {
    return perform_call(client, req, {}, timeout_override, nullptr, nullptr, nullptr, nullptr);
}

libliui_result apply_run_result(const CallOutcome &call, libliui_unix_run_result *out_result) {
    if (out_result == nullptr) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    if (call.code != LIBLIUI_RESULT_OK) {
        if (call.code == LIBLIUI_RESULT_PLATFORM && call.remote_errno != 0) errno = call.remote_errno;
        return call.code;
    }
    const auto &r = call.result;
    if (!r.contains("exit_code") || !r["exit_code"].is_number_integer() ||
        !r.contains("term_signal") || !r["term_signal"].is_number_integer()) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    std::uint64_t out_len = 0, err_len = 0;
    // 优先按 0.2 裸 payload 长度字段解析。
    out_len = r.value("stdout_length", static_cast<std::uint64_t>(0));
    err_len = r.value("stderr_length", static_cast<std::uint64_t>(0));
    if (r.contains("stdout_length") && r.contains("stderr_length")) {
        if (out_len + err_len > call.payload.size() + 1) return LIBLIUI_RESULT_PLATFORM;
        if (out_len + err_len > call.payload.size()) return LIBLIUI_RESULT_PLATFORM;
    } else {
        return LIBLIUI_RESULT_PLATFORM;
    }
    std::string stdout_str(call.payload.data(), static_cast<std::size_t>(out_len));
    std::string stderr_str(call.payload.data() + static_cast<std::size_t>(out_len),
                           static_cast<std::size_t>(err_len));
    std::uint32_t out_n = 0, err_n = 0;
    char *out_buf = allocate_bytes(stdout_str.data(), stdout_str.size(), &out_n);
    if (out_buf == nullptr) return LIBLIUI_RESULT_OUT_OF_MEMORY;
    char *err_buf = allocate_bytes(stderr_str.data(), stderr_str.size(), &err_n);
    if (err_buf == nullptr) {
        std::free(out_buf);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    const std::uint32_t keep_size = out_result->struct_size;
    libliui_unix_run_result_destroy(out_result);
    out_result->struct_size = keep_size;
    out_result->exit_code = r["exit_code"].get<std::int32_t>();
    out_result->term_signal = r["term_signal"].get<std::int32_t>();
    out_result->timed_out = r.value("timed_out", false);
    out_result->truncated = r.value("truncated", false);
    out_result->stdout_text = out_buf;
    out_result->stdout_length = out_n;
    out_result->stderr_text = err_buf;
    out_result->stderr_length = err_n;
    return LIBLIUI_RESULT_OK;
}

libliui_result shell_stream_client(libliui_unix_client *client,
                                   const char *command, std::uint32_t command_length,
                                   std::uint32_t timeout_ms,
                                   libliui_unix_shell_stream_fn callback, void *userdata,
                                   libliui_unix_shell_continue_fn continue_fn, void *continue_userdata,
                                   libliui_unix_run_result *out_result) {
    if (out_result == nullptr || out_result->struct_size < sizeof(*out_result) ||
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
    nlohmann::json req;
    req["op"] = "shell.run.stream";
    req["command"] = command != nullptr ? std::string(command, command_length) : std::string();
    req["timeout_ms"] = timeout_ms;
    // 客户端等待上限须覆盖命令自身 timeout_ms（服务端超时后会回最终结果），同时保留用户显式 timeout 约束。
    const int configured = client != nullptr ? client->timeout_ms.load() : 0;
    int wait_ms = configured > 0 ? configured : 0;
    if (wait_ms < static_cast<int>(std::min<std::uint32_t>(timeout_ms == 0 ? 30000u : timeout_ms, 3600000u)) + 15000) {
        // 若用户未显式设置更短的 timeout（默认 15000）导致短于命令时长，按命令时长放宽，防止流式被误杀超时；
        // 用户显式设置了非默认短超时（如 set_timeout_ms(200)）时尊重用户超时。
        if (configured == 15000) {
            wait_ms = static_cast<int>(timeout_ms == 0 ? 30000u : std::min<std::uint32_t>(timeout_ms, 3600000u)) + 15000;
        }
    }
    // 若 timeout_ms==0（服务端默认 30000ms），客户端最长等 45s。
    const CallOutcome call = perform_call(client, req, {}, wait_ms, callback, userdata, continue_fn, continue_userdata);
    return apply_run_result(call, out_result);
}

} // namespace

extern "C" {

libliui_result libliui_unix_client_connect(const char *socket_path,
                                           libliui_unix_client **out_client) {
    if (socket_path == nullptr || *socket_path == '\0' || out_client == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_client = nullptr;
    auto *client = new (std::nothrow) libliui_unix_client;
    if (client == nullptr) return LIBLIUI_RESULT_OUT_OF_MEMORY;
    client->path = socket_path;
    libliui_result rc;
    {
        std::lock_guard lock(client->lifecycle_mutex);
        rc = connect_handshake_locked(client);
    }
    if (rc != LIBLIUI_RESULT_OK) {
        delete client;
        return rc;
    }
    *out_client = client;
    return LIBLIUI_RESULT_OK;
}

void libliui_unix_client_destroy(libliui_unix_client *client) {
    if (client == nullptr) return;
    client->reader_stop.store(true, std::memory_order_release);
    {
        std::lock_guard wlock(client->write_mutex);
        const int fd = client->fd.exchange(-1, std::memory_order_acq_rel);
        if (fd >= 0) {
            (void)::shutdown(fd, SHUT_RDWR);
            (void)::close(fd);
        }
    }
    if (client->reader.joinable()) client->reader.join();
    delete client;
}

libliui_result libliui_unix_client_reconnect(libliui_unix_client *client) {
    if (client == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::lock_guard lock(client->lifecycle_mutex);
    return connect_handshake_locked(client);
}

libliui_result libliui_unix_client_set_timeout_ms(libliui_unix_client *client,
                                                  std::uint32_t timeout_ms) {
    if (client == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    client->timeout_ms.store(static_cast<int>(std::min<std::uint32_t>(timeout_ms, 3600000u)),
                             std::memory_order_release);
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_unix_client_environment(libliui_unix_client *client,
                                               char **out_text, std::uint32_t *out_length) {
    if (out_text == nullptr || out_length == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_text = nullptr;
    *out_length = 0;
    nlohmann::json req = {{"op", "environment"}};
    const CallOutcome call = call_simple(client, req);
    if (call.code != LIBLIUI_RESULT_OK) {
        if (call.code == LIBLIUI_RESULT_PLATFORM && call.remote_errno != 0) errno = call.remote_errno;
        return call.code;
    }
    if (!call.result.contains("text") || !call.result["text"].is_string()) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    const std::string text = call.result["text"].get<std::string>();
    char *buf = allocate_bytes(text.data(), text.size(), out_length);
    if (buf == nullptr) return LIBLIUI_RESULT_OUT_OF_MEMORY;
    *out_text = buf;
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_unix_client_shell_run(libliui_unix_client *client,
                                            const char *command, std::uint32_t command_length,
                                            std::uint32_t timeout_ms,
                                            libliui_unix_run_result *out_result) {
    if (out_result == nullptr || out_result->struct_size < sizeof(*out_result) ||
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
    nlohmann::json req;
    req["op"] = "shell.run";
    req["command"] = command != nullptr ? std::string(command, command_length) : std::string();
    req["timeout_ms"] = timeout_ms;
    const int configured = client != nullptr ? client->timeout_ms.load() : 0;
    const int wait_ms = configured == 15000
        ? static_cast<int>(timeout_ms == 0 ? 30000u : std::min<std::uint32_t>(timeout_ms, 3600000u)) + 15000
        : configured;
    return apply_run_result(perform_call(client, req, {}, wait_ms, nullptr, nullptr, nullptr, nullptr), out_result);
}

libliui_result libliui_unix_client_shell_run_stream(libliui_unix_client *client,
                                                   const char *command, std::uint32_t command_length,
                                                   std::uint32_t timeout_ms,
                                                   libliui_unix_shell_stream_fn callback, void *userdata,
                                                   libliui_unix_run_result *out_result) {
    return shell_stream_client(client, command, command_length, timeout_ms, callback, userdata,
                               nullptr, nullptr, out_result);
}

libliui_result libliui_unix_client_shell_run_stream_ex(libliui_unix_client *client,
                                                      const char *command, std::uint32_t command_length,
                                                      std::uint32_t timeout_ms,
                                                      libliui_unix_shell_stream_fn callback, void *userdata,
                                                      libliui_unix_shell_continue_fn continue_fn, void *continue_userdata,
                                                      libliui_unix_run_result *out_result) {
    return shell_stream_client(client, command, command_length, timeout_ms, callback, userdata,
                               continue_fn, continue_userdata, out_result);
}

libliui_result libliui_unix_client_request_binary(libliui_unix_client *client,
                                                  const char *request_json, std::uint32_t request_length,
                                                  const uint8_t *payload, std::uint32_t payload_length,
                                                  char **out_result, std::uint32_t *out_length,
                                                  uint8_t **out_payload, std::uint32_t *out_payload_length) {
    if (out_result == nullptr || out_length == nullptr ||
        (request_json == nullptr && request_length != 0) ||
        (payload == nullptr && payload_length != 0)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_result = nullptr;
    *out_length = 0;
    if (out_payload != nullptr) *out_payload = nullptr;
    if (out_payload_length != nullptr) *out_payload_length = 0;
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(request_json, request_json + request_length);
    } catch (...) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!parsed.is_object()) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    std::string_view body_view(payload_length > 0 ? reinterpret_cast<const char *>(payload) : "",
                              payload_length);
    const CallOutcome call = perform_call(client, parsed, body_view, -1, nullptr, nullptr, nullptr, nullptr);
    if (call.code != LIBLIUI_RESULT_OK) {
        if (call.code == LIBLIUI_RESULT_PLATFORM && call.remote_errno != 0) errno = call.remote_errno;
        return call.code;
    }
    std::string result_dump;
    try {
        result_dump = call.result.dump();
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    std::uint32_t rlen = 0, plen = 0;
    char *rbuf = allocate_bytes(result_dump.data(), result_dump.size(), &rlen);
    if (rbuf == nullptr) return LIBLIUI_RESULT_OUT_OF_MEMORY;
    char *pbuf = nullptr;
    if (out_payload != nullptr && out_payload_length != nullptr) {
        pbuf = allocate_bytes(call.payload.data(), call.payload.size(), &plen);
        if (pbuf == nullptr) {
            std::free(rbuf);
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
    }
    *out_result = rbuf;
    *out_length = rlen;
    if (out_payload != nullptr) *out_payload = reinterpret_cast<uint8_t *>(pbuf);
    if (out_payload_length != nullptr) *out_payload_length = plen;
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_unix_client_request_json(libliui_unix_client *client,
                                               const char *request_json, std::uint32_t request_length,
                                               char **out_result, std::uint32_t *out_length) {
    if (out_result == nullptr || out_length == nullptr ||
        (request_json == nullptr && request_length != 0)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_result = nullptr;
    *out_length = 0;
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(request_json, request_json + request_length);
    } catch (...) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!parsed.is_object()) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    // 通用 JSON 透传接口：若响应帧携带裸二进制 body，附 payload_base64 字段保证纯 JSON 调用方也能取到完整结果；
    // 性能路径（request_binary / client_file_read / shell_run*）直接消费裸 payload，绝不走 base64。
    const CallOutcome call = perform_call(client, parsed, {}, -1, nullptr, nullptr, nullptr, nullptr);
    if (call.code != LIBLIUI_RESULT_OK) {
        if (call.code == LIBLIUI_RESULT_PLATFORM && call.remote_errno != 0) errno = call.remote_errno;
        return call.code;
    }
    std::string dumped;
    try {
        nlohmann::json body = call.result;
        if (!call.payload.empty()) {
            body["payload_base64"] = libliui::base64::encode(call.payload);
        }
        dumped = body.dump();
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    char *rbuf = allocate_bytes(dumped.data(), dumped.size(), out_length);
    if (rbuf == nullptr) return LIBLIUI_RESULT_OUT_OF_MEMORY;
    *out_result = rbuf;
    return LIBLIUI_RESULT_OK;
}

namespace {

libliui_result remote_call_status(const CallOutcome &call) {
    if (call.code == LIBLIUI_RESULT_OK) return LIBLIUI_RESULT_OK;
    if (call.code == LIBLIUI_RESULT_PLATFORM && call.remote_errno != 0) {
        errno = call.remote_errno;
    }
    return call.code;
}

libliui_result parse_handle_result(const CallOutcome &call, std::uint64_t *out_handle) {
    if (out_handle != nullptr) *out_handle = 0;
    if (call.code != LIBLIUI_RESULT_OK) return remote_call_status(call);
    std::uint64_t handle = 0;
    if (out_handle == nullptr || !valid_u64(call.result, "handle", handle)) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    *out_handle = handle;
    return LIBLIUI_RESULT_OK;
}

void stat_from_json(const nlohmann::json &s, libliui_unix_file_stat *out_stat) {
    if (s.contains("kind") && out_stat->struct_size >= offsetof(libliui_unix_file_stat, kind) + sizeof(out_stat->kind))
        out_stat->kind = s["kind"].get<std::uint32_t>();
    if (s.contains("mode") && out_stat->struct_size >= offsetof(libliui_unix_file_stat, mode) + sizeof(out_stat->mode))
        out_stat->mode = s["mode"].get<std::uint32_t>();
    if (s.contains("uid") && out_stat->struct_size >= offsetof(libliui_unix_file_stat, uid) + sizeof(out_stat->uid))
        out_stat->uid = s["uid"].get<std::uint32_t>();
    if (s.contains("gid") && out_stat->struct_size >= offsetof(libliui_unix_file_stat, gid) + sizeof(out_stat->gid))
        out_stat->gid = s["gid"].get<std::uint32_t>();
    if (s.contains("size") && out_stat->struct_size >= offsetof(libliui_unix_file_stat, size) + sizeof(out_stat->size))
        out_stat->size = s["size"].get<std::uint64_t>();
    if (s.contains("mtime_ms") && out_stat->struct_size >= offsetof(libliui_unix_file_stat, mtime_ms) + sizeof(out_stat->mtime_ms))
        out_stat->mtime_ms = s["mtime_ms"].get<std::int64_t>();
    if (s.contains("inode") && out_stat->struct_size >= offsetof(libliui_unix_file_stat, inode) + sizeof(out_stat->inode))
        out_stat->inode = s["inode"].get<std::uint64_t>();
    if (s.contains("device") && out_stat->struct_size >= offsetof(libliui_unix_file_stat, device) + sizeof(out_stat->device))
        out_stat->device = s["device"].get<std::uint64_t>();
    if (s.contains("ctime_ms") && out_stat->struct_size >= offsetof(libliui_unix_file_stat, ctime_ms) + sizeof(out_stat->ctime_ms))
        out_stat->ctime_ms = s["ctime_ms"].get<std::int64_t>();
    if (s.contains("mtime_ns") && out_stat->struct_size >= offsetof(libliui_unix_file_stat, mtime_ns) + sizeof(out_stat->mtime_ns))
        out_stat->mtime_ns = s["mtime_ns"].get<std::int64_t>();
}

} // namespace

libliui_result libliui_unix_client_file_open(libliui_unix_client *client,
                                            const char *path, std::uint32_t path_length,
                                            std::uint32_t flags, std::uint64_t *out_handle) {
    if (out_handle != nullptr) *out_handle = 0;
    if (!valid_remote_path(path, path_length)) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    nlohmann::json req = {{"op", "file.open"}, {"path", std::string(path, path_length)}, {"flags", flags}};
    return parse_handle_result(call_simple(client, req), out_handle);
}

libliui_result libliui_unix_client_file_open_beneath(libliui_unix_client *client,
                                                     const char *root, std::uint32_t root_length,
                                                     const char *path, std::uint32_t path_length,
                                                     std::uint32_t flags, std::uint64_t *out_handle) {
    if (out_handle != nullptr) *out_handle = 0;
    if (!valid_remote_path(root, root_length) || !valid_remote_path(path, path_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    nlohmann::json req = {{"op", "file.open"}, {"root", std::string(root, root_length)},
                          {"path", std::string(path, path_length)}, {"flags", flags}};
    return parse_handle_result(call_simple(client, req), out_handle);
}

libliui_result libliui_unix_client_file_close(libliui_unix_client *client, std::uint64_t handle) {
    nlohmann::json req = {{"op", "file.close"}, {"handle", handle}};
    return remote_call_status(call_simple(client, req));
}

libliui_result libliui_unix_client_file_read(libliui_unix_client *client, std::uint64_t handle,
                                            std::uint64_t offset, uint8_t *out_data,
                                            std::uint32_t capacity, std::uint32_t *out_length,
                                            bool *out_eof) {
    if (out_length != nullptr) *out_length = 0;
    if (out_eof != nullptr) *out_eof = false;
    if ((out_data == nullptr && capacity != 0) || capacity > max_remote_file_io) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    nlohmann::json req = {{"op", "file.read"}, {"handle", handle}, {"offset", offset}, {"capacity", capacity}};
    const CallOutcome call = call_simple(client, req);
    if (call.code != LIBLIUI_RESULT_OK) return remote_call_status(call);
    if (call.payload.size() > capacity) return LIBLIUI_RESULT_PLATFORM;
    if (!call.payload.empty() && out_data != nullptr) {
        std::memcpy(out_data, call.payload.data(), call.payload.size());
    }
    if (out_length != nullptr) *out_length = static_cast<std::uint32_t>(call.payload.size());
    if (out_eof != nullptr) *out_eof = call.result.value("eof", false);
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_unix_client_file_write(libliui_unix_client *client, std::uint64_t handle,
                                             std::uint64_t offset, const uint8_t *data,
                                             std::uint32_t length, std::uint32_t *out_written) {
    if (out_written != nullptr) *out_written = 0;
    if ((data == nullptr && length != 0) || length > max_remote_file_io) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    nlohmann::json req = {{"op", "file.write"}, {"handle", handle}, {"offset", offset}};
    std::string_view view(length > 0 ? reinterpret_cast<const char *>(data) : "", length);
    const CallOutcome call = perform_call(client, req, view, -1, nullptr, nullptr, nullptr, nullptr);
    if (call.code != LIBLIUI_RESULT_OK) return remote_call_status(call);
    std::uint64_t written = 0;
    if (!valid_u64(call.result, "written", written) || written > length) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    if (out_written != nullptr) *out_written = static_cast<std::uint32_t>(written);
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_unix_client_file_truncate(libliui_unix_client *client, std::uint64_t handle,
                                                std::uint64_t length) {
    nlohmann::json req = {{"op", "file.truncate"}, {"handle", handle}, {"length", length}};
    return remote_call_status(call_simple(client, req));
}

libliui_result libliui_unix_client_file_get_stat(libliui_unix_client *client, std::uint64_t handle,
                                                libliui_unix_file_stat *out_stat) {
    if (out_stat == nullptr || out_stat->struct_size < offsetof(libliui_unix_file_stat, inode)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    nlohmann::json req = {{"op", "file.stat"}, {"handle", handle}};
    const CallOutcome call = call_simple(client, req);
    if (call.code != LIBLIUI_RESULT_OK) return remote_call_status(call);
    if (!call.result.contains("kind") || !call.result.contains("mode") ||
        !call.result.contains("uid") || !call.result.contains("gid") ||
        !call.result.contains("size") || !call.result.contains("mtime_ms")) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    stat_from_json(call.result, out_stat);
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_unix_client_file_sync(libliui_unix_client *client, std::uint64_t handle,
                                            bool data_only) {
    nlohmann::json req = {{"op", "file.sync"}, {"handle", handle}, {"data_only", data_only}};
    return remote_call_status(call_simple(client, req));
}

libliui_result libliui_unix_client_directory_open(libliui_unix_client *client,
                                                 const char *path, std::uint32_t path_length,
                                                 std::uint64_t *out_handle) {
    if (out_handle != nullptr) *out_handle = 0;
    if (!valid_remote_path(path, path_length)) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    nlohmann::json req = {{"op", "directory.open"}, {"path", std::string(path, path_length)}};
    return parse_handle_result(call_simple(client, req), out_handle);
}

libliui_result libliui_unix_client_directory_next(libliui_unix_client *client,
                                                 std::uint64_t handle, char *out_name,
                                                 std::uint32_t name_capacity,
                                                 std::uint32_t *out_name_length,
                                                 std::uint32_t *out_kind) {
    if (out_name_length != nullptr) *out_name_length = 0;
    if (out_kind != nullptr) *out_kind = LIBLIUI_UNIX_FILE_OTHER;
    nlohmann::json req = {{"op", "directory.next"}, {"handle", handle}};
    const CallOutcome call = call_simple(client, req);
    if (call.code != LIBLIUI_RESULT_OK) return remote_call_status(call);
    if (call.result.value("done", false)) {
        if (out_name_length != nullptr) *out_name_length = 0;
        return LIBLIUI_RESULT_OK;
    }
    if (call.payload.empty() && !call.result.contains("length")) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    const std::size_t len = call.payload.size();
    if (out_kind != nullptr) {
        *out_kind = call.result.value("kind", static_cast<std::uint32_t>(LIBLIUI_UNIX_FILE_OTHER));
    }
    if (name_capacity < len) {
        if (out_name_length != nullptr) *out_name_length = static_cast<std::uint32_t>(len);
        errno = ERANGE;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (len > 0 && out_name != nullptr) {
        std::memcpy(out_name, call.payload.data(), len);
    }
    if (out_name_length != nullptr) *out_name_length = static_cast<std::uint32_t>(len);
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_unix_client_directory_close(libliui_unix_client *client, std::uint64_t handle) {
    nlohmann::json req = {{"op", "directory.close"}, {"handle", handle}};
    return remote_call_status(call_simple(client, req));
}

} // extern "C"
