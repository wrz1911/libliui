// libliui-unixd: optional local UNIX capability service.
//
// The service listens on a per-user Unix domain socket, authenticates local
// peers with SO_PEERCRED, and exposes the same environment/shell operations as
// libliui_unix. It deliberately has no custom password database and no
// network/TCP listener; remote access is expected through SSH/PAM and a
// forwarded socket.

#include <nlohmann/json.hpp>
#include <sys/resource.h>
#include <libliui/core/base64.hpp>
#include "wire_protocol.hpp"
#include "shell_internal.hpp"
#include <sys/inotify.h>
#include <dirent.h>
#include <condition_variable>
#include <libliui/unix/process.hpp>
#include <libliui/unix/journal.hpp>

#include <array>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cctype>
#include <csignal>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <expected>
#include <filesystem>
#include <fstream>
#include <fcntl.h>
#include <linux/openat2.h>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <signal.h>
#include <string>
#include <string_view>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/wait.h>
#include <sys/un.h>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <poll.h>

#include "libliui/unix/unix.h"
#include "libliui/unix/file.h"

extern char **environ;

namespace {

namespace wire = libliui::unix_wire;
constexpr std::string_view protocol_name = wire::protocol_name;
constexpr std::size_t max_remote_file_io = 8u * 1024u * 1024u;
// Per-connection open handles: an untrusted/buggy client must not be able to
// exhaust unixd's file descriptor limit through one socket.
constexpr std::size_t default_max_open_files = 256;
constexpr std::size_t max_open_files_limit = 4096;
constexpr std::size_t max_remote_open_directories = 64;
constexpr std::size_t max_remote_locks = 64;
constexpr std::uint32_t default_timeout_ms = 30000;
constexpr std::uint64_t default_session_grace_ms = 60000;
std::uint64_t session_grace_ms = default_session_grace_ms;
std::uint64_t session_mem_buffer_bytes = 4ull * 1024ull * 1024ull;
std::uint64_t session_spill_max_bytes = 128ull * 1024ull * 1024ull;
std::uint64_t session_spill_seg_bytes = 1024ull * 1024ull;
constexpr std::size_t max_inflight_per_conn = 128;
bool remote_u64(const nlohmann::json &request, const char *name, std::uint64_t &out);
bool remote_path(const nlohmann::json &request, std::string &out);
constexpr std::size_t max_session_result_bytes = 4u * 1024u * 1024u;
constexpr std::uint64_t default_session_ttl_ms = 5u * 60u * 1000u;
constexpr std::size_t default_max_clients = 64;
constexpr std::size_t max_clients_limit = 4096;
constexpr std::size_t default_max_sessions = 256;
constexpr std::size_t max_sessions_limit = 4096;
constexpr std::uint64_t default_send_timeout_ms = 5000u;
constexpr std::uint64_t max_send_timeout_ms = 60000u;
constexpr std::uint64_t default_shell_memory_limit_bytes = 4ull << 30;
constexpr std::uint32_t default_shell_pids_limit = 512;

volatile std::sig_atomic_t stop_requested = 0;
std::atomic<bool> shutting_down{false};
std::atomic<std::size_t> live_sessions{0};
std::atomic<std::size_t> live_clients{0};
std::uint64_t session_ttl_ms = default_session_ttl_ms;
std::size_t max_clients = default_max_clients;
std::size_t max_sessions = default_max_sessions;
std::size_t max_open_files = default_max_open_files;
std::uint64_t send_timeout_ms = default_send_timeout_ms;
std::uint64_t shell_memory_limit_bytes =
    default_shell_memory_limit_bytes;
std::uint32_t shell_pids_limit = default_shell_pids_limit;
std::string shell_cpu_max;
bool require_shell_cgroup = false;
std::vector<std::string> auth_tokens;

void on_signal(int) { stop_requested = 1; }

bool constant_time_equal(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) {
        return false;
    }
    unsigned char difference = 0;
    for (std::size_t index = 0; index < left.size(); ++index) {
        difference |= static_cast<unsigned char>(left[index]) ^
                      static_cast<unsigned char>(right[index]);
    }
    return difference == 0;
}

bool token_authorized(std::string_view token) {
    if (auth_tokens.empty()) {
        return true;
    }
    bool matched = false;
    for (const std::string &allowed : auth_tokens) {
        matched = constant_time_equal(token, allowed) || matched;
    }
    return matched;
}

// Best-effort cgroup v2 limits for unixd shell jobs. The service may not own
// a writable delegated subtree; in that case commands still run with the
// account's normal limits. Local Jing shells use the same mechanism.
std::string read_cgroup_text(const std::filesystem::path &path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return {};
    }
    std::string text;
    std::getline(stream, text, '\0');
    return text;
}

bool write_cgroup_text(const std::filesystem::path &path,
                       std::string_view value) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    const ssize_t written =
        ::write(fd, value.data(), value.size());
    (void)::close(fd);
    return written == static_cast<ssize_t>(value.size());
}

std::filesystem::path current_cgroup_relative() {
    std::ifstream stream("/proc/self/cgroup");
    if (!stream) {
        return {};
    }
    std::string line;
    while (std::getline(stream, line)) {
        if (line.starts_with("0::")) {
            return std::filesystem::path(line.substr(3));
        }
    }
    return {};
}

std::filesystem::path shell_cgroup_parent() {
    std::filesystem::path relative = current_cgroup_relative();
    if (relative.empty()) {
        return {};
    }
    if (relative.is_absolute()) {
        relative = relative.relative_path();
    }
    std::filesystem::path directory =
        std::filesystem::path("/sys/fs/cgroup") / relative;
    for (int depth = 0; depth < 8 && !directory.empty(); ++depth) {
        const std::string control =
            read_cgroup_text(directory / "cgroup.subtree_control");
        const bool has_memory =
            control.find("memory") != std::string::npos;
        const bool has_pids =
            control.find("pids") != std::string::npos;
        if ((has_memory || has_pids) &&
            ::access(directory.c_str(), W_OK) == 0) {
            return directory;
        }
        const std::filesystem::path parent = directory.parent_path();
        if (parent == directory) {
            break;
        }
        directory = parent;
    }
    return {};
}

std::filesystem::path create_shell_cgroup() {
    if (!require_shell_cgroup && shell_memory_limit_bytes == 0 &&
        shell_pids_limit == 0 && shell_cpu_max.empty()) {
        return {};
    }
    const std::filesystem::path parent = shell_cgroup_parent();
    if (parent.empty()) {
        return {};
    }
    static std::atomic<std::uint64_t> counter{0};
    std::filesystem::path created;
    for (int attempt = 0; attempt < 8; ++attempt) {
        std::error_code error;
        const std::filesystem::path candidate =
            parent / ("unixd-shell-" +
                      std::to_string(static_cast<long long>(::getpid())) +
                      "-" + std::to_string(counter.fetch_add(1)));
        if (std::filesystem::create_directory(candidate, error) &&
            !error) {
            created = candidate;
            break;
        }
    }
    if (created.empty()) {
        return {};
    }
    bool ok = true;
    const auto limit_file = [&](const char *name,
                                std::uint64_t value) {
        const std::filesystem::path path = created / name;
        std::error_code error;
        if (!std::filesystem::exists(path, error)) {
            return true;
        }
        return write_cgroup_text(path, std::to_string(value));
    };
    if (shell_memory_limit_bytes > 0) {
        ok = ok && limit_file("memory.max", shell_memory_limit_bytes) &&
             limit_file("memory.swap.max", 0);
    }
    if (shell_pids_limit > 0) {
        ok = ok && limit_file("pids.max", shell_pids_limit);
    }
    if (!shell_cpu_max.empty()) {
        const std::filesystem::path cpu_path = created / "cpu.max";
        std::error_code error;
        if (std::filesystem::exists(cpu_path, error)) {
            ok = ok && write_cgroup_text(cpu_path, shell_cpu_max);
        }
    }
    if (std::getenv("LIBLIUI_UNIXD_DEBUG_CGROUP") != nullptr) {
        std::fprintf(stderr, "unixd cgroup create %s ok=%d\n",
                     created.c_str(), ok ? 1 : 0);
    }
    if (!ok) {
        std::error_code error;
        std::filesystem::remove(created, error);
        return {};
    }
    return created;
}

void collect_shell_descendants_bfs(pid_t root_pid, std::vector<pid_t> &out) {
    std::vector<pid_t> frontier{root_pid};
    for (int depth = 0; depth < 16 && !frontier.empty() && out.size() < 512; ++depth) {
        std::vector<pid_t> next;
        for (const pid_t pid : frontier) {
            if (out.size() >= 512) return;
            const std::string task_dir = "/proc/" + std::to_string(pid) + "/task";
            DIR *dir = ::opendir(task_dir.c_str());
            if (!dir) continue;
            while (struct dirent *ent = ::readdir(dir)) {
                const char *tn = ent->d_name;
                if (tn[0] < '0' || tn[0] > '9') continue;
                const std::string cpath = task_dir + "/" + tn + "/children";
                const int cfd = ::open(cpath.c_str(), O_RDONLY | O_CLOEXEC);
                if (cfd < 0) continue;
                char buf[8192];
                const ssize_t n = ::read(cfd, buf, sizeof(buf) - 1);
                ::close(cfd);
                if (n <= 0) continue;
                buf[n] = '\0';
                char *cur = buf;
                while (*cur) {
                    while (*cur == ' ' || *cur == '\n' || *cur == '\t') ++cur;
                    if (*cur < '0' || *cur > '9') break;
                    char *end = nullptr;
                    const long v = std::strtol(cur, &end, 10);
                    if (v > 0 && v <= 2147483647L) {
                        next.push_back(static_cast<pid_t>(v));
                        out.push_back(static_cast<pid_t>(v));
                    }
                    cur = end ? end : cur + 1;
                }
            }
            ::closedir(dir);
        }
        frontier = std::move(next);
    }
}

void shell_cgroup_migrate_group(const std::filesystem::path &path,
                                std::int32_t pgid) {
    // UX-09：只 BFS 本 shell 后代 children，不再遍历 /proc 全部系统进程。
    std::vector<pid_t> kids;
    collect_shell_descendants_bfs(pgid, kids);
    for (pid_t k : kids) {
        if (k > 0 && k != ::getpid()) {
            (void)write_cgroup_text(path / "cgroup.procs", std::to_string(k));
        }
    }
}

bool shell_cgroup_attach(const std::filesystem::path &path,
                         std::int32_t pid) {
    if (path.empty() || pid <= 0) {
        return false;
    }
    const bool attached = write_cgroup_text(
        path / "cgroup.procs", std::to_string(pid));
    shell_cgroup_migrate_group(path, pid);
    if (std::getenv("LIBLIUI_UNIXD_DEBUG_CGROUP") != nullptr) {
        std::fprintf(stderr, "unixd cgroup attach %s pid=%d ok=%d\n",
                     path.c_str(), pid, attached ? 1 : 0);
    }
    return attached;
}

void release_shell_cgroup(const std::filesystem::path &path,
                          bool kill_remaining = true) {
    if (path.empty()) {
        return;
    }
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        return;
    }
    const std::string procs = read_cgroup_text(path / "cgroup.procs");
    const bool has_procs =
        procs.find_first_not_of(" \t\r\n") != std::string::npos;
    if (has_procs && kill_remaining) {
        // 超时/取消/异常终止：杀掉 cgroup 内残留子进程
        (void)write_cgroup_text(path / "cgroup.kill", "1");
    } else if (has_procs && !kill_remaining) {
        // UX-03：命令正常完成时不写 cgroup.kill 误杀故意留的后台守护——尝试把残留 pid 迁回父 cgroup
        const std::filesystem::path parent = path.parent_path();
        std::size_t start = 0;
        while (start < procs.size()) {
            std::size_t nl = procs.find('\n', start);
            std::string line = procs.substr(
                start, nl == std::string::npos ? std::string::npos : nl - start);
            if (!line.empty() && line.find_first_not_of(" \t\r") == std::string::npos) {
                // 纯空白行跳过
            } else if (!line.empty()) {
                (void)write_cgroup_text(parent / "cgroup.procs", line);
            }
            if (nl == std::string::npos) break;
            start = nl + 1;
        }
    }
    error.clear();
    std::filesystem::remove(path, error);
    if (error && kill_remaining) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        std::error_code retry;
        std::filesystem::remove(path, retry);
    }
}

enum class FrameStatus { ok, eof, bad_frame, io_error, stopped };

struct ConnectionState;
struct RemoteFileSet;

struct ConnectionState : std::enable_shared_from_this<ConnectionState> {
    std::uint64_t conn_id = 0;
    std::atomic<int> fd{-1};
    std::mutex write_mutex;
    std::atomic<bool> closed{false};
    bool authenticated = false;
    std::atomic<std::uint64_t> next_handle{1};

    // RemoteFileSet 由 serve_client 构造并在此持有；多 worker 并发用 recursive_mutex 保护。
    std::shared_ptr<RemoteFileSet> files;
    std::shared_ptr<std::recursive_mutex> files_mutex = std::make_shared<std::recursive_mutex>();

    std::mutex inflight_mutex;
    struct InflightItem {
        std::shared_ptr<std::atomic<bool>> cancelled;
    };
    std::unordered_map<std::uint64_t, std::shared_ptr<std::atomic<bool>>> inflight;

    // 快请求固定 worker 池
    std::mutex queue_mutex;
    std::condition_variable queue_cv;
    std::deque<std::function<void()>> tasks;
    bool queue_stop = false;
    std::vector<std::thread> fast_workers;

    // 长阻塞请求独立线程（避免占满快 worker 池）
    std::mutex long_mutex;
    std::vector<std::pair<std::shared_ptr<std::atomic<bool>>, std::thread>> long_threads;

    ~ConnectionState();

    bool send_frame_raw(std::uint16_t type, std::uint64_t req_id,
                        std::string_view json, std::string_view payload) {
        std::string frame;
        try {
            frame = wire::encode_frame(type, req_id, json, payload);
        } catch (...) {
            return false;
        }
        std::lock_guard lock(write_mutex);
        const int sock = fd.load(std::memory_order_acquire);
        if (closed || sock < 0) {
            return false;
        }
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(static_cast<std::int64_t>(send_timeout_ms));
        std::size_t sent = 0;
        while (sent < frame.size()) {
            if (shutting_down.load(std::memory_order_relaxed)) {
                closed = true;
                break;
            }
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) break;
            const ssize_t n = ::send(sock, frame.data() + sent, frame.size() - sent,
                                     MSG_NOSIGNAL | MSG_DONTWAIT);
            if (n > 0) {
                sent += static_cast<std::size_t>(n);
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                const auto rnow = std::chrono::steady_clock::now();
                if (rnow >= deadline) break;
                const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - rnow).count();
                pollfd w{sock, POLLOUT, 0};
                const int r = ::poll(&w, 1, static_cast<int>(std::min<long long>(rem, 100)));
                if (r < 0 && errno != EINTR) break;
                continue;
            }
            break;
        }
        if (sent == frame.size()) {
            return true;
        }
        closed = true;
        const int old = fd.exchange(-1, std::memory_order_acq_rel);
        if (old >= 0) {
            (void)::shutdown(old, SHUT_RDWR);
            (void)::close(old);
        }
        return false;
    }

    void close_now() {
        {
            std::lock_guard lock(write_mutex);
            closed = true;
            const int old = fd.exchange(-1, std::memory_order_acq_rel);
            if (old >= 0) {
                (void)::shutdown(old, SHUT_RDWR);
                (void)::close(old);
            }
        }
        std::lock_guard lock(inflight_mutex);
        for (auto &kv : inflight) {
            if (kv.second) kv.second->store(true, std::memory_order_release);
        }
    }

    void stop_workers() {
        {
            std::lock_guard lock(queue_mutex);
            queue_stop = true;
        }
        queue_cv.notify_all();
        for (auto &t : fast_workers) {
            if (t.joinable()) t.join();
        }
        fast_workers.clear();
        close_now();
        std::lock_guard lock(long_mutex);
        for (auto &entry : long_threads) {
            if (entry.first) entry.first->store(true, std::memory_order_release);
        }
        for (auto &entry : long_threads) {
            if (entry.second.joinable()) entry.second.join();
        }
        long_threads.clear();
    }

    void reap_done_long_threads() {
        std::vector<std::thread> to_join;
        {
            std::lock_guard lock(long_mutex);
            for (auto it = long_threads.begin(); it != long_threads.end();) {
                if (it->first->load(std::memory_order_acquire)) {
                    if (it->second.joinable()) to_join.push_back(std::move(it->second));
                    it = long_threads.erase(it);
                } else {
                    ++it;
                }
            }
        }
        for (auto &t : to_join) t.join();
    }
};

struct RequestContext {
    std::shared_ptr<ConnectionState> conn;
    std::uint64_t req_id = 0;
    std::shared_ptr<std::atomic<bool>> cancelled;
    std::string payload;
};

thread_local RequestContext *t_req = nullptr;
thread_local std::string t_reply_payload;
thread_local bool t_reply_sent = false;

bool write_raw_bytes(int fd, const char *data, std::size_t size) {
    std::size_t off = 0;
    while (off < size) {
        const ssize_t n = ::send(fd, data + off, size - off, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n > 0) {
            off += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            pollfd w{fd, POLLOUT, 0};
            const int r = ::poll(&w, 1, 500);
            if (r > 0) continue;
            if (r < 0 && errno == EINTR) continue;
            return false;
        }
        return false;
    }
    return true;
}

bool conn_read_full(int fd, std::uint8_t *dst, std::size_t size) {
    std::size_t off = 0;
    while (off < size) {
        if (shutting_down.load(std::memory_order_relaxed)) return false;
        pollfd p{fd, POLLIN, 0};
        // UX-08：无数据时低频等待（1000ms 检查一次 shutdown），不在缓冲里 find/erase，O(1) 读帧。
        const int r = ::poll(&p, 1, 1000);
        if (r < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (r == 0) continue;
        if ((p.revents & (POLLERR | POLLNVAL)) != 0) return false;
        const ssize_t n = ::recv(fd, dst + off, size - off, MSG_DONTWAIT);
        if (n > 0) {
            off += static_cast<std::size_t>(n);
            continue;
        }
        if (n == 0) return false;
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
        return false;
    }
    return true;
}

FrameStatus read_frame_conn(int fd, wire::Header &hdr, std::string &json_out,
                            std::string &payload_out) {
    std::uint8_t raw[wire::header_size];
    // 先等首字节可读以区分 EOF
    for (;;) {
        if (shutting_down.load(std::memory_order_relaxed)) return FrameStatus::stopped;
        pollfd p{fd, POLLIN, 0};
        const int r = ::poll(&p, 1, 1000);
        if (r < 0) {
            if (errno == EINTR) continue;
            return FrameStatus::io_error;
        }
        if (r == 0) continue;
        if ((p.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
            char b = 0;
            const ssize_t pk = ::recv(fd, &b, 1, MSG_PEEK | MSG_DONTWAIT);
            if (pk == 0) return FrameStatus::eof;
            if (pk < 0 && errno != EAGAIN) return FrameStatus::io_error;
        }
        break;
    }
    if (!conn_read_full(fd, raw, sizeof(raw))) return FrameStatus::eof;
    if (!wire::decode_header(raw, hdr)) return FrameStatus::bad_frame;
    json_out.assign(hdr.json_len, '\0');
    if (hdr.json_len > 0 &&
        !conn_read_full(fd, reinterpret_cast<std::uint8_t *>(json_out.data()), hdr.json_len)) {
        return FrameStatus::io_error;
    }
    payload_out.assign(static_cast<std::size_t>(hdr.body_len), '\0');
    if (hdr.body_len > 0 &&
        !conn_read_full(fd, reinterpret_cast<std::uint8_t *>(payload_out.data()),
                        static_cast<std::size_t>(hdr.body_len))) {
        return FrameStatus::io_error;
    }
    return FrameStatus::ok;
}

bool send_line(int fd, const nlohmann::json &value) {
    (void)fd;
    std::string text;
    try {
        text = value.dump();
    } catch (...) {
        t_reply_payload.clear();
        return false;
    }
    std::string payload;
    payload.swap(t_reply_payload);
    if (t_req != nullptr && t_req->conn != nullptr) {
        t_reply_sent = true;
        return t_req->conn->send_frame_raw(wire::type_response, t_req->req_id, text, payload);
    }
    return false;
}

// 直接把非 ok 信封的 JSON 或带裸 payload 的响应发送出去。
bool send_error(int fd, std::string_view message,
                libliui_result code) {
    nlohmann::json response;
    response["ok"] = false;
    response["error"] = message;
    response["code"] = static_cast<int>(code);
    return send_line(fd, response);
}

bool send_shell_result(int fd, libliui_unix_run_result &result) {
    nlohmann::json response;
    response["ok"] = true;
    nlohmann::json value;
    value["exit_code"] = result.exit_code;
    value["term_signal"] = result.term_signal;
    value["timed_out"] = result.timed_out;
    value["truncated"] = result.truncated;
    const auto out_len = result.stdout_text != nullptr ? result.stdout_length : 0u;
    const auto err_len = result.stderr_text != nullptr ? result.stderr_length : 0u;
    value["stdout_length"] = out_len;
    value["stderr_length"] = err_len;
    std::string payload;
    payload.reserve(static_cast<size_t>(out_len) + static_cast<size_t>(err_len));
    if (out_len > 0) payload.append(result.stdout_text, out_len);
    if (err_len > 0) payload.append(result.stderr_text, err_len);
    response["result"] = std::move(value);
    t_reply_payload = std::move(payload);
    libliui_unix_run_result_destroy(&result);
    return send_line(fd, response);
}

struct OutputChunk {
    std::uint64_t seq = 0;
    bool is_stderr = false;
    std::string data;
};

struct SpillRec {
    std::uint64_t seq = 0;
    std::uint64_t file_off = 0;
    std::uint32_t len = 0;
    bool is_stderr = false;
};

struct SpillSeg {
    std::uint64_t first_seq = 0;
    std::uint64_t end_seq = 0;
    std::filesystem::path path;
    int fd = -1;
    std::uint64_t cur_off = 0;
    std::deque<SpillRec> recs;
    std::uint64_t live_bytes = 0;
};

struct ShellSession {
    std::string id;
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<OutputChunk> mem;
    std::deque<SpillSeg> spills;
    std::uint64_t next_seq = 1;
    std::uint64_t acked_offset = 1;
    std::uint64_t mem_bytes = 0;
    std::uint64_t spill_bytes = 0;
    bool read_paused = false;
    std::string spill_dir;
    std::string resume_token;
    std::unordered_set<std::uint64_t> attached_conns;
    std::chrono::steady_clock::time_point orphan_since{};
    bool finished = false;
    bool stop = false;
    bool pty = false;
    int pid = 0;
    int input_fd = -1;
    std::filesystem::path cgroup;
    std::string error;
    std::string result_stdout;
    std::string result_stderr;
    nlohmann::json result;
    std::chrono::steady_clock::time_point finished_at{};

    ~ShellSession() {
        live_sessions.fetch_sub(1, std::memory_order_relaxed);
        release_shell_cgroup(cgroup);
        for (auto &seg : spills) {
            if (seg.fd >= 0) ::close(seg.fd);
            std::error_code ec;
            std::filesystem::remove(seg.path, ec);
        }
        if (!spill_dir.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(spill_dir, ec);
        }
    }
};

struct LiveClientGuard {
    LiveClientGuard() = default;
    LiveClientGuard(const LiveClientGuard &) = delete;
    LiveClientGuard &operator=(const LiveClientGuard &) = delete;

    ~LiveClientGuard() {
        live_clients.fetch_sub(1, std::memory_order_relaxed);
    }
};

bool make_session_id(std::string &out) {
    std::array<unsigned char, 16> bytes{};
    std::size_t filled = 0;
    while (filled < bytes.size()) {
        const ssize_t count =
            ::getrandom(bytes.data() + filled, bytes.size() - filled, 0);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (count == 0) {
            return false;
        }
        filled += static_cast<std::size_t>(count);
    }
    static constexpr char digits[] = "0123456789abcdef";
    out = "session-";
    out.reserve(out.size() + bytes.size() * 2);
    for (const unsigned char byte : bytes) {
        out.push_back(digits[byte >> 4]);
        out.push_back(digits[byte & 0x0f]);
    }
    return true;
}

struct ClientThread {
    std::thread thread;
    std::atomic<bool> finished{false};
    std::shared_ptr<ConnectionState> conn;
};

void reap_finished_clients(
    std::vector<std::unique_ptr<ClientThread>> &clients) {
    for (auto it = clients.begin(); it != clients.end();) {
        if ((*it)->finished.load(std::memory_order_acquire)) {
            if ((*it)->thread.joinable()) {
                (*it)->thread.join();
            }
            it = clients.erase(it);
        } else {
            ++it;
        }
    }
}

void shutdown_client_threads(
    std::vector<std::unique_ptr<ClientThread>> &clients) {
    for (auto &client : clients) {
        if (client->conn) client->conn->close_now();
    }
    for (auto &client : clients) {
        if (client->thread.joinable()) {
            client->thread.join();
        }
    }
    clients.clear();
}

std::mutex sessions_mutex;
std::map<std::string, std::shared_ptr<ShellSession>> sessions;

// 在持 session.mutex 下推进已确认游标并释放 L1/L2 已消费数据、解除 L3 背压。
bool ensure_spill_seg(ShellSession &session) {
    if (!session.spills.empty() &&
        session.spills.back().fd >= 0 &&
        session.spills.back().cur_off < session_spill_seg_bytes) {
        return true;
    }
    if (session.spill_dir.empty()) {
        const char *rt = std::getenv("XDG_RUNTIME_DIR");
        std::filesystem::path base = (rt != nullptr && *rt != '\0')
            ? std::filesystem::path(rt) / "libliui-session-spill"
            : std::filesystem::path("/tmp") / ("libliui-session-spill-" + std::to_string(::geteuid()));
        std::error_code ec;
        std::filesystem::create_directories(base, ec);
        ::chmod(base.c_str(), 0700);
        session.spill_dir = (base / session.id).string();
        std::filesystem::create_directories(session.spill_dir, ec);
        ::chmod(session.spill_dir.c_str(), 0700);
    }
    SpillSeg seg;
    seg.first_seq = session.mem.empty() ? session.next_seq : session.mem.front().seq;
    seg.end_seq = seg.first_seq;
    static std::atomic<std::uint64_t> seg_counter{0};
    seg.path = std::filesystem::path(session.spill_dir) /
               ("seg-" + std::to_string(seg_counter.fetch_add(1)) + ".bin");
    seg.fd = ::open(seg.path.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (seg.fd < 0) return false;
    session.spills.push_back(std::move(seg));
    return true;
}

void ack_and_gc_session_locked(ShellSession &session, std::uint64_t client_offset) {
    if (client_offset > session.acked_offset) {
        session.acked_offset = client_offset;
    }
    while (!session.mem.empty() && session.mem.front().seq < session.acked_offset) {
        session.mem_bytes -= session.mem.front().data.size();
        session.mem.pop_front();
    }
    while (!session.spills.empty()) {
        auto &seg = session.spills.front();
        while (!seg.recs.empty() && seg.recs.front().seq < session.acked_offset) {
            const auto &r = seg.recs.front();
            if (session.spill_bytes >= r.len) session.spill_bytes -= r.len;
            if (seg.live_bytes >= r.len) seg.live_bytes -= r.len;
            seg.recs.pop_front();
        }
        if (!seg.recs.empty() || seg.end_seq > session.acked_offset) break;
        if (seg.fd >= 0) {
            ::close(seg.fd);
            seg.fd = -1;
        }
        std::error_code ec;
        std::filesystem::remove(seg.path, ec);
        session.spills.pop_front();
    }
    if (session.read_paused &&
        session.spill_bytes <= session_spill_max_bytes / 2) {
        session.read_paused = false;
        session.cv.notify_all();
    }
}

bool push_session_output(ShellSession &session, bool is_stderr,
                         const char *data, std::size_t length) {
    if (length == 0) return true;
    {
        std::lock_guard lock(session.mutex);
        if (session.stop) return false;
        OutputChunk ch;
        ch.seq = session.next_seq++;
        ch.is_stderr = is_stderr;
        ch.data.assign(data, length);
        session.mem_bytes += length;
        session.mem.push_back(std::move(ch));

        // L1 内存环超水位 -> L2 磁盘分段溢写
        while (session.mem_bytes > session_mem_buffer_bytes && session.mem.size() > 1) {
            if (!ensure_spill_seg(session)) {
                // 磁盘溢写失败：不丢字节，直接把内存高水位转化为背压。
                session.read_paused = true;
                break;
            }
            auto &seg = session.spills.back();
            OutputChunk &front = session.mem.front();
            // 若溢写时 mem 前段尚未从 spill 断链（seg.first_seq 在新建时设为 mem.front().seq），保持连续
            if (seg.recs.empty()) {
                seg.first_seq = front.seq;
            }
            seg.end_seq = front.seq + 1;
            std::uint8_t hdr[5];
            wire::put_u32(hdr, static_cast<std::uint32_t>(front.data.size()));
            hdr[4] = front.is_stderr ? 1 : 0;
            std::string rec;
            rec.resize(5 + front.data.size());
            std::memcpy(rec.data(), hdr, 5);
            std::memcpy(rec.data() + 5, front.data.data(), front.data.size());
            bool ok = write_raw_bytes(seg.fd, rec.data(), rec.size());
            if (ok) {
                SpillRec r;
                r.seq = front.seq;
                r.file_off = seg.cur_off + 5;
                r.len = static_cast<std::uint32_t>(front.data.size());
                r.is_stderr = front.is_stderr;
                seg.recs.push_back(r);
                seg.cur_off += rec.size();
                seg.live_bytes += front.data.size();
                session.spill_bytes += front.data.size();
                session.mem_bytes -= front.data.size();
                session.mem.pop_front();
            } else {
                // 溢写写入失败：关闭该段并回退（保留内存中），进入背压。
                session.read_paused = true;
                break;
            }
        }
        // L2 磁盘溢写限额 -> L3 停读子进程 fd 背压
        if (session.spill_bytes >= session_spill_max_bytes) {
            session.read_paused = true;
        }
    }
    session.cv.notify_all();
    return true;
}

bool LIBLIUI_CALL session_stream(
    void *userdata, libliui_unix_stream_kind stream,
    const char *data, std::uint32_t length) {
    auto *session = static_cast<ShellSession *>(userdata);
    if (session == nullptr) return false;
    if (data == nullptr || length == 0) {
        std::lock_guard lock(session->mutex);
        return !session->stop;
    }
    return push_session_output(*session, stream == LIBLIUI_UNIX_STREAM_STDERR, data, length);
}

bool LIBLIUI_CALL session_read_gate(void *userdata, int is_stderr) {
    (void)is_stderr;
    auto *session = static_cast<ShellSession *>(userdata);
    if (session == nullptr) return false;
    std::lock_guard lock(session->mutex);
    return !session->stop && !session->read_paused;
}

void LIBLIUI_CALL session_pid_started(void *userdata, std::int32_t pid) {
    // 非 PTY cgroup 已由 run_shell 内部 hooks 统一 attach，这里只记录 pid 供 shell.poll 上报账本归属。
    auto *session = static_cast<ShellSession *>(userdata);
    if (session == nullptr) return;
    std::lock_guard lock(session->mutex);
    session->pid = pid;
    session->cv.notify_all();
}

bool LIBLIUI_CALL session_continue(void *userdata) {
    auto *session = static_cast<ShellSession *>(userdata);
    std::lock_guard lock(session->mutex);
    return !session->stop;
}


std::string pty_shell_path() {
    // 远端 shell 命令以 "-c" 执行脚本，统一优先 bash、检测不到回退 /bin/sh（与本地一致）。
    if (const char *path_env = std::getenv("PATH");
        path_env != nullptr && *path_env != '\0') {
        std::string paths(path_env);
        std::size_t start = 0;
        while (start <= paths.size()) {
            const std::size_t colon = paths.find(':', start);
            const std::string dir = paths.substr(
                start, colon == std::string::npos ? std::string::npos : colon - start);
            if (!dir.empty()) {
                const std::string cand = dir + "/bash";
                if (::access(cand.c_str(), X_OK) == 0) {
                    return cand;
                }
            }
            if (colon == std::string::npos) break;
            start = colon + 1;
        }
    }
    if (::access("/bin/bash", X_OK) == 0) {
        return "/bin/bash";
    }
    return "/bin/sh";
}

std::expected<int, std::string> open_pty_master(int rows, int cols,
                                                std::string &slave_name) {
    const int master =
        ::posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC | O_NONBLOCK);
    if (master < 0) {
        return std::unexpected(
            std::string("posix_openpt failed: ") +
            std::strerror(errno));
    }
    if (::grantpt(master) != 0 || ::unlockpt(master) != 0) {
        const int error = errno;
        (void)::close(master);
        return std::unexpected(
            std::string("grantpt/unlockpt failed: ") +
            std::strerror(error));
    }
    std::array<char, 256> name_buffer{};
    const int name_error =
        ::ptsname_r(master, name_buffer.data(), name_buffer.size());
    if (name_error != 0) {
        (void)::close(master);
        return std::unexpected(
            std::string("ptsname failed: ") + std::strerror(name_error));
    }
    slave_name = name_buffer.data();
    winsize window{};
    window.ws_row = static_cast<unsigned short>(std::clamp(rows, 1, 500));
    window.ws_col = static_cast<unsigned short>(std::clamp(cols, 1, 500));
    (void)::ioctl(master, TIOCSWINSZ, &window);
    return master;
}

void run_pty_session(std::shared_ptr<ShellSession> session,
                     std::string command, std::string shell_path,
                     std::string slave_name, int master_fd,
                     std::uint32_t timeout_ms) {
    std::filesystem::path cgroup;
    {
        std::lock_guard lock(session->mutex);
        cgroup = session->cgroup;
    }
    std::vector<char *> pty_env;
    for (char **e = environ; e != nullptr && *e != nullptr; ++e) {
        const std::string_view tv(*e);
        if (tv.starts_with("LIBLIUI_UNIX_TOKEN=") || tv.starts_with("LIBLIUI_UNIXD_TOKEN=") ||
            tv.starts_with("LIBLIUI_UNIXD_TOKENS=")) continue;
        pty_env.push_back(*e);
    }
    pty_env.push_back(nullptr);
    const pid_t pid = ::fork();
    if (pid < 0) {
        std::lock_guard lock(session->mutex);
        session->error = "pty fork failed";
        session->finished = true;
        session->finished_at = std::chrono::steady_clock::now();
        session->input_fd = -1;
        (void)::close(master_fd);
        session->cv.notify_all();
        return;
    }
    if (pid == 0) {
        (void)::setsid();
        sigset_t empty_mask{};
        sigemptyset(&empty_mask);
        (void)::sigprocmask(SIG_SETMASK, &empty_mask, nullptr);
        const int slave =
            ::open(slave_name.c_str(), O_RDWR | O_NOCTTY);
        if (slave < 0) {
            ::_exit(127);
        }
        (void)::ioctl(slave, TIOCSCTTY, 0);
        (void)::dup2(slave, STDIN_FILENO);
        (void)::dup2(slave, STDOUT_FILENO);
        (void)::dup2(slave, STDERR_FILENO);
        if (slave > 2) {
            (void)::close(slave);
        }
        (void)::close(master_fd);
        (void)::signal(SIGPIPE, SIG_DFL);
#if defined(__linux__) && defined(SYS_close_range)
        (void)::syscall(SYS_close_range, 3u, ~0u, 0u);
#endif
        char *pargv[] = {const_cast<char *>(shell_path.c_str()),
                         const_cast<char *>("-c"),
                         const_cast<char *>(command.c_str()), nullptr};
        ::execve(shell_path.c_str(), pargv, pty_env.data());
        ::_exit(127);
    }
    {
        std::lock_guard lock(session->mutex);
        session->pid = pid;
    }
    if (!cgroup.empty()) {
        shell_cgroup_attach(cgroup, pid);
    }
    const int flags = ::fcntl(master_fd, F_GETFL, 0);
    if (flags >= 0) {
        (void)::fcntl(master_fd, F_SETFL, flags | O_NONBLOCK);
    }
    std::string output;
    bool truncated = false;
    bool timed_out = false;
    bool cancelled = false;
    bool reaped = false;
    bool wait_failed = false;
    bool term_sent = false;
    bool kill_sent = false;
    int status = 0;
    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::milliseconds(timeout_ms);
    auto kill_deadline = deadline;
    const auto record_output = [&](const char *data, std::size_t count) {
        const std::size_t room =
            output.size() < max_session_result_bytes
                ? max_session_result_bytes - output.size()
                : 0;
        const std::size_t take = std::min(room, count);
        output.append(data, take);
        if (take < count) {
            truncated = true;
        }
        return push_session_output(*session, false, data, count);
    };
    std::chrono::steady_clock::time_point pty_drain_deadline{};
    std::chrono::steady_clock::time_point pty_pause_since{};
    while (true) {
        bool read_paused = false;
        {
            std::lock_guard lock(session->mutex);
            read_paused = session->read_paused || session->stop;
        }
        const auto loop_now = std::chrono::steady_clock::now();
        if (session->read_paused) {
            if (pty_pause_since == std::chrono::steady_clock::time_point{}) pty_pause_since = loop_now;
            if (loop_now - pty_pause_since > std::chrono::seconds(10)) {
                std::lock_guard lock(session->mutex);
                session->stop = true;
            }
        } else {
            pty_pause_since = std::chrono::steady_clock::time_point{};
        }
        std::array<char, 8192> buffer{};
        while (!read_paused) {
            const ssize_t count =
                ::read(master_fd, buffer.data(), buffer.size());
            if (count > 0) {
                if (!record_output(
                        buffer.data(),
                        static_cast<std::size_t>(count))) {
                    break;
                }
                continue;
            }
            if (count < 0 && errno == EINTR) {
                continue;
            }
            break;
        }
        const auto now = std::chrono::steady_clock::now();
        if (!reaped) {
            const pid_t waited = ::waitpid(pid, &status, WNOHANG);
            if (waited == pid) {
                reaped = true;
                pty_drain_deadline = now + std::chrono::milliseconds(200);
            } else if (waited < 0 && errno != EINTR) {
                wait_failed = true;
                reaped = true;
                pty_drain_deadline = now + std::chrono::milliseconds(200);
            }
            if (!reaped && !timed_out && now >= deadline) {
                timed_out = true;
            }
        }
        {
            std::lock_guard lock(session->mutex);
            if (session->stop) {
                cancelled = true;
            }
        }
        // UX-03：超时/取消即使主 bash 已 reaped 也继续发信号直到杀净；正常退出后给 200ms 排干再清进程组残留
        if (timed_out || cancelled) {
            if (!term_sent) {
                (void)::kill(-pid, SIGTERM);
                term_sent = true;
                kill_deadline = now + std::chrono::milliseconds(300);
            } else if (!kill_sent && now >= kill_deadline) {
                (void)::kill(-pid, SIGKILL);
                kill_sent = true;
            }
        }
        if (reaped && !read_paused) {
            if (now >= pty_drain_deadline) {
                // 主 shell 已退出且排干到期：补杀进程组残留孙进程后退出循环做最后非阻塞排干
                (void)::kill(-pid, SIGKILL);
                break;
            }
            // 排干窗口内：非阻塞多读几轮直到 EOF/超时
            std::array<char, 8192> tail_buf{};
            for (;;) {
                const ssize_t rn = ::read(master_fd, tail_buf.data(), tail_buf.size());
                if (rn > 0) {
                    if (!record_output(tail_buf.data(), static_cast<std::size_t>(rn))) break;
                } else {
                    break;
                }
            }
        } else {
            if (read_paused) {
                (void)::poll(nullptr, 0, 20);
                continue;
            }
            pollfd descriptor{master_fd, POLLIN, 0};
            const int ready = ::poll(&descriptor, 1, 30);
            if (ready < 0 && errno != EINTR) {
                break;
            }
        }
    }
    for (;;) {
        std::array<char, 8192> buffer{};
        const ssize_t count =
            ::read(master_fd, buffer.data(), buffer.size());
        if (count > 0) {
            if (!record_output(buffer.data(),
                               static_cast<std::size_t>(count))) {
                break;
            }
            continue;
        }
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            pollfd descriptor{master_fd, POLLIN, 0};
            const int ready = ::poll(&descriptor, 1, 10);
            if (ready <= 0) {
                break;
            }
            continue;
        }
        break;
    }
    {
        std::lock_guard lock(session->mutex);
        if (wait_failed) {
            if (session->error.empty()) {
                session->error = "shell wait failed";
            }
        } else {
            nlohmann::json result;
            result["exit_code"] =
                WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            result["term_signal"] =
                WIFSIGNALED(status) ? WTERMSIG(status) : 0;
            result["timed_out"] = timed_out;
            result["truncated"] = truncated;
            result["stdout_length"] = output.size();
            result["stderr_length"] = 0;
            session->result_stdout = output;
            session->result_stderr.clear();
            session->result = std::move(result);
        }
        session->finished = true;
        session->finished_at = std::chrono::steady_clock::now();
        session->input_fd = -1;
    }
    (void)::close(master_fd);
    if (!cgroup.empty()) {
        release_shell_cgroup(cgroup, timed_out || cancelled);
        std::lock_guard lock(session->mutex);
        session->cgroup.clear();
    }
    session->cv.notify_all();
}

void fill_session_result_from_run(ShellSession &session, libliui_unix_run_result &result) {
    nlohmann::json value;
    value["exit_code"] = result.exit_code;
    value["term_signal"] = result.term_signal;
    value["timed_out"] = result.timed_out;
    value["truncated"] = result.truncated;
    const std::uint32_t out_len = result.stdout_text != nullptr ? result.stdout_length : 0u;
    const std::uint32_t err_len = result.stderr_text != nullptr ? result.stderr_length : 0u;
    value["stdout_length"] = out_len;
    value["stderr_length"] = err_len;
    session.result_stdout.assign(result.stdout_text != nullptr ? result.stdout_text : "", out_len);
    session.result_stderr.assign(result.stderr_text != nullptr ? result.stderr_text : "", err_len);
    session.result = std::move(value);
    libliui_unix_run_result_destroy(&result);
}


std::string make_hex_token16() {
    std::array<unsigned char, 16> bytes{};
    std::size_t filled = 0;
    while (filled < bytes.size()) {
        const ssize_t n = ::getrandom(bytes.data() + filled, bytes.size() - filled, 0);
        if (n > 0) { filled += static_cast<std::size_t>(n); continue; }
        if (n < 0 && errno == EINTR) continue;
        break;
    }
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(32);
    for (unsigned char b : bytes) {
        out.push_back(digits[b >> 4]);
        out.push_back(digits[b & 0x0f]);
    }
    return out;
}

bool handle_session_start(int fd, const nlohmann::json &request) {
    if (shutting_down.load()) {
        return send_error(fd, "service is shutting down", LIBLIUI_RESULT_INVALID_STATE);
    }
    if (!request.contains("command") || !request["command"].is_string()) {
        return send_error(fd, "shell.start requires a string command", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const std::string command = request["command"].get<std::string>();
    if (command.find('\0') != std::string::npos) {
        return send_error(fd, "shell.start command contains NUL", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::uint32_t timeout_ms = default_timeout_ms;
    if (request.contains("timeout_ms")) {
        if (!request["timeout_ms"].is_number_integer()) {
            return send_error(fd, "timeout_ms must be an integer", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        const auto value = request["timeout_ms"].get<std::int64_t>();
        if (value < 0 || static_cast<std::uint64_t>(value) > UINT32_MAX) {
            return send_error(fd, "timeout_ms is out of range", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        timeout_ms = static_cast<std::uint32_t>(value);
    }
    if (timeout_ms == 0) timeout_ms = default_timeout_ms;
    const bool tty = request.value("tty", false);
    int rows = 24;
    int cols = 80;
    if (request.contains("rows")) {
        if (!request["rows"].is_number_integer() ||
            request["rows"].get<std::int64_t>() < 1 || request["rows"].get<std::int64_t>() > 500) {
            return send_error(fd, "rows is out of range", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        rows = static_cast<int>(request["rows"].get<std::int64_t>());
    }
    if (request.contains("cols")) {
        if (!request["cols"].is_number_integer() ||
            request["cols"].get<std::int64_t>() < 1 || request["cols"].get<std::int64_t>() > 500) {
            return send_error(fd, "cols is out of range", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        cols = static_cast<int>(request["cols"].get<std::int64_t>());
    }
    const bool open_stdin = !tty && request.value("stdin", true);
    auto session = std::make_shared<ShellSession>();
    live_sessions.fetch_add(1, std::memory_order_relaxed);
    int stdin_read = -1;
    int pty_master = -1;
    std::string pty_slave;
    if (tty) {
        auto master = open_pty_master(rows, cols, pty_slave);
        if (!master) {
            live_sessions.fetch_sub(1, std::memory_order_relaxed);
            return send_error(fd, master.error(), LIBLIUI_RESULT_PLATFORM);
        }
        pty_master = *master;
        session->input_fd = pty_master;
        session->pty = true;
        session->cgroup = create_shell_cgroup();
    } else if (open_stdin) {
        std::array<int, 2> pipe_fds{-1, -1};
        if (::pipe2(pipe_fds.data(), O_CLOEXEC) != 0) {
            live_sessions.fetch_sub(1, std::memory_order_relaxed);
            return send_error(fd, "shell.start cannot create stdin pipe", LIBLIUI_RESULT_PLATFORM);
        }
        const int flags = ::fcntl(pipe_fds[1], F_GETFL, 0);
        if (flags < 0 || ::fcntl(pipe_fds[1], F_SETFL, flags | O_NONBLOCK) != 0) {
            (void)::close(pipe_fds[0]);
            (void)::close(pipe_fds[1]);
            live_sessions.fetch_sub(1, std::memory_order_relaxed);
            return send_error(fd, "shell.start cannot configure stdin", LIBLIUI_RESULT_PLATFORM);
        }
        stdin_read = pipe_fds[0];
        session->input_fd = pipe_fds[1];
    }
    // 非 PTY 的 cgroup 由 run_shell 内部注册的 unixd cgroup hooks 统一建/attach/释放（UX-11 统一）。
    if (require_shell_cgroup && !tty && shell_cgroup_parent().empty()) {
        if (session->input_fd >= 0) { (void)::close(session->input_fd); session->input_fd = -1; }
        if (stdin_read >= 0) (void)::close(stdin_read);
        live_sessions.fetch_sub(1, std::memory_order_relaxed);
        return send_error(fd, "shell cgroup limits are required but unavailable", LIBLIUI_RESULT_INVALID_STATE);
    }
    std::string id;
    bool rejected_shutdown = false;
    bool rejected_limit = false;
    bool rejected_random = false;
    {
        std::lock_guard lock(sessions_mutex);
        if (shutting_down.load()) {
            rejected_shutdown = true;
        } else if (sessions.size() >= max_sessions) {
            rejected_limit = true;
        } else {
            for (int attempt = 0; attempt < 16; ++attempt) {
                if (!make_session_id(id)) { rejected_random = true; break; }
                if (sessions.emplace(id, session).second) break;
            }
        }
    }
    if (id.empty()) rejected_random = true;
    if (rejected_shutdown || rejected_limit || rejected_random) {
        if (session->input_fd >= 0) { (void)::close(session->input_fd); session->input_fd = -1; }
        if (stdin_read >= 0) (void)::close(stdin_read);
        live_sessions.fetch_sub(1, std::memory_order_relaxed);
        if (rejected_shutdown) return send_error(fd, "service is shutting down", LIBLIUI_RESULT_INVALID_STATE);
        if (rejected_limit) return send_error(fd, "too many unixd sessions", LIBLIUI_RESULT_PLATFORM);
        return send_error(fd, "cannot generate session id", LIBLIUI_RESULT_PLATFORM);
    }
    session->id = id;
    session->resume_token = make_hex_token16();
    {
        std::lock_guard lock(session->mutex);
        if (t_req != nullptr && t_req->conn != nullptr) {
            session->attached_conns.insert(t_req->conn->conn_id);
        }
    }
    if (tty) {
        std::thread([session, command, timeout_ms, pty_master, pty_slave]() {
            run_pty_session(std::move(session), command, pty_shell_path(), pty_slave, pty_master, timeout_ms);
        }).detach();
    } else {
        std::thread([session, id, command, timeout_ms, stdin_read]() {
            libliui_unix_run_result result{};
            result.struct_size = sizeof(result);
            const libliui_result code = libliui_unix_internal_shell_run_gated(
                command.data(), static_cast<std::uint32_t>(command.size()),
                timeout_ms, stdin_read, &session_stream, session.get(),
                &session_continue, session.get(), &session_pid_started, session.get(),
                &session_read_gate, session.get(), &result);
            {
                std::lock_guard lock(session->mutex);
                if (code != LIBLIUI_RESULT_OK) {
                    session->error = libliui_unix_result_message(code);
                    libliui_unix_run_result_destroy(&result);
                } else {
                    fill_session_result_from_run(*session, result);
                }
                session->finished = true;
                session->finished_at = std::chrono::steady_clock::now();
                if (session->input_fd >= 0) {
                    (void)::close(session->input_fd);
                    session->input_fd = -1;
                }
            }
            session->cv.notify_all();
            (void)id;
        }).detach();
    }
    nlohmann::json response;
    response["ok"] = true;
    response["result"] = {{"job_id", id}, {"resume_token", session->resume_token}};
    return send_line(fd, response);
}


// TL-03 严格属主：必须携带与 session 匹配的 resume_token（常数时间比较），否则拒绝且不弹出任何输出。
std::shared_ptr<ShellSession> find_session_authorized(
    const nlohmann::json &request, int fd, bool &ok) {
    ok = false;
    if (!request.contains("job_id") || !request["job_id"].is_string()) {
        (void)send_error(fd, "shell session requires job_id", LIBLIUI_RESULT_INVALID_ARGUMENT);
        return nullptr;
    }
    std::shared_ptr<ShellSession> session;
    {
        std::lock_guard lock(sessions_mutex);
        const auto found = sessions.find(request["job_id"].get<std::string>());
        if (found != sessions.end()) session = found->second;
    }
    if (!session) {
        (void)send_error(fd, "unknown shell session", LIBLIUI_RESULT_INVALID_ARGUMENT);
        return nullptr;
    }
    const std::string token = request.contains("resume_token") && request["resume_token"].is_string()
        ? request["resume_token"].get<std::string>() : std::string();
    bool match = false;
    {
        // 常数时间比较，防时序侧信道。
        const bool tmatch = constant_time_equal(token, session->resume_token) && !token.empty();
        match = tmatch;
    }
    if (!match) {
        (void)send_error(fd, "shell session owner mismatch (invalid resume_token)",
                         LIBLIUI_RESULT_UNSUPPORTED);
        return nullptr;
    }
    {
        std::lock_guard lock(session->mutex);
        if (t_req != nullptr && t_req->conn != nullptr) {
            session->attached_conns.insert(t_req->conn->conn_id);
        }
        session->orphan_since = std::chrono::steady_clock::time_point{};
        session->cv.notify_all();
    }
    ok = true;
    return session;
}

bool session_has_unread_locked(const ShellSession &session, std::uint64_t offset) {
    for (const auto &seg : session.spills) {
        if (seg.end_seq > offset) return true;
    }
    if (!session.mem.empty() && session.mem.back().seq >= offset) return true;
    return false;
}

bool handle_session_poll(int fd, const nlohmann::json &request) {
    bool ok = false;
    auto session = find_session_authorized(request, fd, ok);
    if (!ok) return true;
    std::uint32_t wait_ms = 250;
    if (request.contains("wait_ms")) {
        if (!request["wait_ms"].is_number_integer()) {
            return send_error(fd, "wait_ms must be an integer", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        const auto value = request["wait_ms"].get<std::int64_t>();
        if (value < 0 || value > 30000) {
            return send_error(fd, "wait_ms is out of range", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        wait_ms = static_cast<std::uint32_t>(value);
    }
    const std::size_t max_events = request.value("max_events", 100);
    if (max_events < 1 || max_events > 1000) {
        return send_error(fd, "max_events is out of range", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::uint64_t offset = 1;
    if (request.contains("offset")) {
        std::uint64_t v = 0;
        if (!remote_u64(request, "offset", v) || v < 1) {
            return send_error(fd, "offset must be >= 1", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        offset = v;
    }
    if (offset == 0) offset = 1;

    // 非破坏游标读：只有客户端把下次请求 offset 推进到 next_offset，服务端才释放旧缓冲（ack-and-release）。
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(wait_ms);
    for (;;) {
        {
            std::unique_lock lock(session->mutex);
            ack_and_gc_session_locked(*session, offset);
            const bool readable = session_has_unread_locked(*session, offset) || session->finished;
            if (readable) break;
            if (shutting_down.load() || (t_req && t_req->cancelled && t_req->cancelled->load()) ||
                (t_req && t_req->conn && t_req->conn->closed.load())) {
                return true; // 客户端已取消或断开，不发送响应
            }
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) break;
            const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
            session->cv.wait_for(lock, std::chrono::milliseconds(std::min<long long>(rem, 100)));
        }
    }

    std::string blob;
    nlohmann::json events = nlohmann::json::array();
    bool finished = false;
    int pid = 0;
    nlohmann::json final_result;
    std::string error;
    std::uint64_t next_offset = offset;
    constexpr std::size_t max_poll_bytes = 2u * 1024u * 1024u;
    {
        std::lock_guard lock(session->mutex);
        std::size_t count = 0;
        auto take_item = [&](std::uint64_t seq, bool is_stderr, const char *data, std::size_t len) {
            const size_t pos = blob.size();
            blob.append(data, len);
            nlohmann::json e;
            e["event"] = "shell.output";
            e["stream"] = is_stderr ? "stderr" : "stdout";
            e["seq"] = seq;
            e["offset"] = pos;
            e["length"] = len;
            events.push_back(std::move(e));
            next_offset = seq + 1;
            ++count;
        };
        // 先 spill 后内存（spills 存较早 seq）
        for (const auto &seg : session->spills) {
            if (count >= max_events || blob.size() >= max_poll_bytes) break;
            for (const auto &r : seg.recs) {
                if (r.seq < offset) continue;
                if (count >= max_events || blob.size() >= max_poll_bytes) break;
                if (seg.fd < 0) continue;
                std::string tmp(r.len, '\0');
                std::size_t got = 0;
                while (got < r.len) {
                    const ssize_t n = ::pread(seg.fd, tmp.data() + got, r.len - got,
                                             static_cast<off_t>(r.file_off + got));
                    if (n > 0) { got += static_cast<std::size_t>(n); continue; }
                    if (n < 0 && errno == EINTR) continue;
                    break;
                }
                if (got > 0) {
                    take_item(r.seq, r.is_stderr, tmp.data(), got);
                }
            }
        }
        for (const auto &ch : session->mem) {
            if (ch.seq < offset) continue;
            if (count >= max_events || blob.size() >= max_poll_bytes) break;
            take_item(ch.seq, ch.is_stderr, ch.data.data(), ch.data.size());
        }
        finished = session->finished;
        pid = session->pid;
        if (finished) {
            final_result = session->result.is_null() ? nlohmann::json::object() : session->result;
            error = session->error;
        }
    }
    nlohmann::json response;
    response["ok"] = true;
    nlohmann::json result;
    result["job_id"] = request["job_id"];
    result["events"] = std::move(events);
    result["finished"] = finished;
    result["next_offset"] = next_offset;
    if (pid > 0) result["pid"] = pid;
    if (finished) {
        if (!error.empty()) {
            result["error"] = error;
        } else {
            const std::size_t so_pos = blob.size();
            blob += session->result_stdout;
            const std::size_t se_pos = blob.size();
            blob += session->result_stderr;
            final_result["stdout_offset"] = so_pos;
            final_result["stderr_offset"] = se_pos;
            result["result"] = std::move(final_result);
        }
    }
    t_reply_payload = std::move(blob);
    response["result"] = std::move(result);
    (void)send_line(fd, response);
    return true;
}

bool handle_session_input(int fd, const nlohmann::json &request) {
    bool ok = false;
    auto session = find_session_authorized(request, fd, ok);
    if (!ok) return true;
    static const std::string empty_input;
    const std::string &text = (t_req != nullptr) ? t_req->payload : empty_input;
    std::size_t written = 0;
    int input_fd_copy = -1;
    bool is_pty = false;
    std::string pre_error;
    libliui_result pre_code = LIBLIUI_RESULT_INVALID_STATE;
    {
        std::lock_guard lock(session->mutex);
        if (session->finished) {
            pre_error = "shell session already finished";
        } else if (session->input_fd < 0) {
            pre_error = "shell session has no stdin";
        } else {
            input_fd_copy = ::fcntl(session->input_fd, F_DUPFD_CLOEXEC, 3);
            if (input_fd_copy < 0) {
                pre_error = "shell.input failed to duplicate stdin fd";
                pre_code = LIBLIUI_RESULT_PLATFORM;
            } else {
                is_pty = session->pty;
            }
        }
    }
    if (!pre_error.empty()) {
        return send_error(fd, pre_error, pre_code);
    }

    struct FdGuard {
        int fd;
        ~FdGuard() { if (fd >= 0) (void)::close(fd); }
    } fd_guard{input_fd_copy};

    bool write_failed = false;
    bool write_timed_out = false;
    const auto write_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (written < text.size()) {
        if (shutting_down.load() || stop_requested != 0 ||
            (t_req != nullptr && t_req->cancelled && t_req->cancelled->load())) {
            write_failed = true;
            break;
        }
        const ssize_t count = ::write(
            input_fd_copy, text.data() + written, text.size() - written);
        if (count < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (std::chrono::steady_clock::now() >= write_deadline) {
                    write_timed_out = true;
                    break;
                }
                struct pollfd writable { input_fd_copy, POLLOUT, 0 };
                const int ready = ::poll(&writable, 1, 20);
                if (ready < 0 && errno != EINTR) { write_failed = true; break; }
                continue;
            }
            write_failed = true;
            break;
        }
        if (count == 0) break;
        written += static_cast<std::size_t>(count);
    }
    if (write_timed_out) {
        return send_error(fd, "shell.input write timed out", LIBLIUI_RESULT_PLATFORM);
    }
    if (write_failed) {
        return send_error(fd, "shell.input write failed", LIBLIUI_RESULT_PLATFORM);
    }
    if (request.value("eof", false)) {
        if (is_pty) {
            const char eot = '\x04';
            for (;;) {
                if (::write(input_fd_copy, &eot, 1) >= 0 || errno != EINTR) break;
            }
        } else {
            std::lock_guard lock(session->mutex);
            if (session->input_fd >= 0) {
                (void)::close(session->input_fd);
                session->input_fd = -1;
            }
        }
    }
    nlohmann::json response;
    response["ok"] = true;
    response["result"] = {{"written", written}};
    return send_line(fd, response);
}

int signal_number_from_name(std::string name) {
    for (char &character : name) {
        character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
    }
    if (name == "INT") return SIGINT;
    if (name == "TERM") return SIGTERM;
    if (name == "KILL") return SIGKILL;
    if (name == "HUP") return SIGHUP;
    if (name == "QUIT") return SIGQUIT;
    if (name == "USR1") return SIGUSR1;
    if (name == "USR2") return SIGUSR2;
    return 0;
}

bool handle_session_signal(int fd, const nlohmann::json &request) {
    bool ok = false;
    auto session = find_session_authorized(request, fd, ok);
    if (!ok) return true;
    if (!request.contains("signal") || !request["signal"].is_string()) {
        return send_error(fd, "shell.signal requires a string signal", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const int number = signal_number_from_name(request["signal"].get<std::string>());
    if (number == 0) {
        return send_error(fd, "unsupported signal", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    int pid = 0;
    bool finished = false;
    {
        std::lock_guard lock(session->mutex);
        finished = session->finished;
        pid = session->pid;
    }
    if (finished) return send_error(fd, "shell session already finished", LIBLIUI_RESULT_INVALID_STATE);
    if (pid <= 0) return send_error(fd, "shell session has no pid", LIBLIUI_RESULT_INVALID_STATE);
    if (::kill(-pid, number) != 0) {
        return send_error(fd, "shell.signal failed", LIBLIUI_RESULT_PLATFORM);
    }
    nlohmann::json response;
    response["ok"] = true;
    response["result"] = {{"pid", pid}, {"signal", number}};
    return send_line(fd, response);
}

bool handle_session_stop(int fd, const nlohmann::json &request) {
    bool ok = false;
    auto session = find_session_authorized(request, fd, ok);
    if (!ok) return true;
    {
        std::lock_guard lock(session->mutex);
        session->stop = true;
    }
    session->cv.notify_all();
    nlohmann::json response;
    response["ok"] = true;
    response["result"] = {{"stopping", true}};
    return send_line(fd, response);
}

bool handle_session_resize(int fd, const nlohmann::json &request) {
    bool ok = false;
    auto session = find_session_authorized(request, fd, ok);
    if (!ok) return true;
    if (!request.contains("rows") || !request["rows"].is_number_integer() ||
        !request.contains("cols") || !request["cols"].is_number_integer()) {
        return send_error(fd, "shell.resize requires rows and cols", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto r = request["rows"].get<std::int64_t>();
    const auto c = request["cols"].get<std::int64_t>();
    if (r < 1 || r > 500 || c < 1 || c > 500) {
        return send_error(fd, "rows/cols out of range", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::lock_guard lock(session->mutex);
    if (!session->pty || session->input_fd < 0) {
        return send_error(fd, "shell session is not a pty", LIBLIUI_RESULT_INVALID_STATE);
    }
    if (session->finished) {
        return send_error(fd, "shell session already finished", LIBLIUI_RESULT_INVALID_STATE);
    }
    struct winsize ws{};
    ws.ws_row = static_cast<unsigned short>(r);
    ws.ws_col = static_cast<unsigned short>(c);
    if (::ioctl(session->input_fd, TIOCSWINSZ, &ws) != 0) {
        return send_error(fd, "shell.resize ioctl failed", LIBLIUI_RESULT_PLATFORM);
    }
    nlohmann::json response;
    response["ok"] = true;
    response["result"] = {{"resized", true}, {"rows", r}, {"cols", c}};
    return send_line(fd, response);
}

void detach_connection_sessions(std::uint64_t conn_id) {
    std::vector<std::shared_ptr<ShellSession>> snapshot;
    {
        std::lock_guard lock(sessions_mutex);
        for (const auto &kv : sessions) {
            if (kv.second) snapshot.push_back(kv.second);
        }
    }
    const auto now = std::chrono::steady_clock::now();
    for (auto &session : snapshot) {
        std::lock_guard lock(session->mutex);
        session->attached_conns.erase(conn_id);
        if (session->attached_conns.empty() && !session->finished && !session->stop) {
            if (session->orphan_since == std::chrono::steady_clock::time_point{}) {
                session->orphan_since = now;
            }
            session->cv.notify_all();
        }
    }
}

void shutdown_all_sessions() {
    std::vector<std::shared_ptr<ShellSession>> sessions_to_stop;
    {
        std::lock_guard lock(sessions_mutex);
        shutting_down.store(true);
        sessions_to_stop.reserve(sessions.size());
        for (const auto &[id, session] : sessions) {
            (void)id;
            if (session != nullptr) {
                sessions_to_stop.push_back(session);
            }
        }
        sessions.clear();
    }
    for (const auto &session : sessions_to_stop) {
        {
            std::lock_guard lock(session->mutex);
            session->stop = true;
        }
        session->cv.notify_all();
    }
    sessions_to_stop.clear();
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < deadline) {
        if (live_sessions.load(std::memory_order_relaxed) == 0) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

void sweep_finished_sessions() {
    const auto now = std::chrono::steady_clock::now();
    const auto ttl = std::chrono::milliseconds(static_cast<std::chrono::milliseconds::rep>(session_ttl_ms));
    const auto grace = std::chrono::milliseconds(static_cast<std::chrono::milliseconds::rep>(session_grace_ms));
    std::vector<std::shared_ptr<ShellSession>> snapshot;
    {
        std::lock_guard lock(sessions_mutex);
        for (const auto &kv : sessions) if (kv.second) snapshot.push_back(kv.second);
    }
    std::vector<std::shared_ptr<ShellSession>> expired_candidates;
    std::vector<std::shared_ptr<ShellSession>> orphan_stop;
    for (const auto &session : snapshot) {
        std::unique_lock<std::mutex> slock(session->mutex, std::try_to_lock);
        if (!slock.owns_lock()) continue;
        if (session->finished && now - session->finished_at >= ttl) {
            expired_candidates.push_back(session);
            continue;
        }
        // UX-04：断连 grace（默认 60s）内不杀任务；超 grace 仍无人 attach 才标记停止并回收。
        if (!session->finished && session->attached_conns.empty() &&
            session->orphan_since != std::chrono::steady_clock::time_point{} &&
            now - session->orphan_since >= grace) {
            session->stop = true;
            session->cv.notify_all();
            expired_candidates.push_back(session);
        }
    }
    if (expired_candidates.empty()) return;
    std::lock_guard lock(sessions_mutex);
    for (auto it = sessions.begin(); it != sessions.end();) {
        bool remove_it = false;
        for (const auto &cand : expired_candidates) {
            if (it->second == cand) {
                std::unique_lock<std::mutex> slock(cand->mutex, std::try_to_lock);
                if (slock.owns_lock()) {
                    if (cand->finished && now - cand->finished_at >= ttl) remove_it = true;
                    else if (cand->attached_conns.empty() && cand->stop) remove_it = true;
                }
                break;
            }
        }
        if (remove_it) it = sessions.erase(it);
        else ++it;
    }
}


struct ShellStreamContext {
    int fd = -1;
    bool ok = true;
    std::shared_ptr<std::atomic<bool>> cancelled;
    std::uint64_t req_id = 0;
};

bool LIBLIUI_CALL send_shell_stream_chunk(
    void *userdata, libliui_unix_stream_kind stream,
    const char *data, uint32_t length) {
    auto *context = static_cast<ShellStreamContext *>(userdata);
    if (context == nullptr || !context->ok) return false;
    if (data == nullptr || length == 0) return true;
    nlohmann::json meta;
    meta["event"] = "shell.output";
    meta["stream"] = stream == LIBLIUI_UNIX_STREAM_STDERR ? "stderr" : "stdout";
    std::string js;
    try {
        js = meta.dump();
    } catch (...) {
        context->ok = false;
        return false;
    }
    if (!t_req || !t_req->conn || !t_req->conn->send_frame_raw(wire::type_event, context->req_id, js, std::string_view(data, length))) {
        context->ok = false;
    }
    return context->ok;
}

bool peer_closed(int fd) {
    if (fd < 0) return true;
    pollfd descriptor{fd, POLLIN | POLLHUP | POLLERR, 0};
    const int polled = ::poll(&descriptor, 1, 0);
    if (polled < 0) return false;
    if (polled == 0) return false;
    if ((descriptor.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) return true;
    if ((descriptor.revents & POLLIN) != 0) {
        char byte = 0;
        const ssize_t peeked = ::recv(fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
        if (peeked == 0) return true;
    }
    return false;
}

bool LIBLIUI_CALL send_shell_stream_continue(void *userdata) {
    auto *context = static_cast<ShellStreamContext *>(userdata);
    if (context == nullptr || !context->ok || shutting_down.load(std::memory_order_relaxed)) return false;
    if (context->cancelled && context->cancelled->load(std::memory_order_acquire)) return false;
    return true;
}

bool handle_shell(int fd, const nlohmann::json &request, bool stream) {
    if (!request.contains("command") || !request["command"].is_string()) {
        return send_error(fd, "shell.run requires a string command", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const std::string command = request["command"].get<std::string>();
    if (command.find('\0') != std::string::npos) {
        return send_error(fd, "shell.run command contains NUL", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::uint32_t timeout_ms = 30000;
    if (request.contains("timeout_ms")) {
        if (!request["timeout_ms"].is_number_integer()) {
            return send_error(fd, "timeout_ms must be an integer", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        const auto value = request["timeout_ms"].get<std::int64_t>();
        if (value < 0 || static_cast<std::uint64_t>(value) > UINT32_MAX) {
            return send_error(fd, "timeout_ms is out of range", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        timeout_ms = static_cast<std::uint32_t>(value);
    }
    libliui_unix_run_result result{};
    result.struct_size = sizeof(result);
    ShellStreamContext context;
    context.fd = fd;
    context.req_id = t_req ? t_req->req_id : 0;
    context.cancelled = t_req ? t_req->cancelled : nullptr;
    const libliui_result code =
        libliui_unix_shell_run_stream_io(
            command.data(), static_cast<std::uint32_t>(command.size()),
            timeout_ms, -1,
            stream ? &send_shell_stream_chunk : nullptr,
            stream ? &context : nullptr,
            &send_shell_stream_continue, &context,
            nullptr, nullptr,
            &result);
    if (code != LIBLIUI_RESULT_OK) {
        return send_error(fd, libliui_unix_result_message(code), code);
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

bool send_result(int fd, nlohmann::json result) {
    nlohmann::json response;
    response["ok"] = true;
    response["result"] = std::move(result);
    return send_line(fd, response);
}

bool send_file_error(int fd, std::string_view operation,
                     libliui_result code, int error) {
    std::string message(operation);
    if (error != 0) {
        message += ": ";
        message += std::strerror(error);
    }
    nlohmann::json response;
    response["ok"] = false;
    response["error"] = std::move(message);
    response["code"] = static_cast<int>(code);
    if (error != 0) {
        response["errno"] = error;
    }
    return send_line(fd, response);
}

bool remote_u64(const nlohmann::json &request, const char *name,
                std::uint64_t &out) {
    if (!request.contains(name) || !request[name].is_number_integer()) {
        return false;
    }
    if (request[name].is_number_unsigned()) {
        out = request[name].get<std::uint64_t>();
        return true;
    }
    const auto value = request[name].get<std::int64_t>();
    if (value < 0) {
        return false;
    }
    out = static_cast<std::uint64_t>(value);
    return true;
}

bool remote_bool(const nlohmann::json &request, const char *name,
                 bool fallback, bool &out) {
    if (!request.contains(name)) {
        out = fallback;
        return true;
    }
    if (!request[name].is_boolean()) {
        return false;
    }
    out = request[name].get<bool>();
    return true;
}

bool remote_path(const nlohmann::json &request, std::string &out) {
    if (!request.contains("path") || !request["path"].is_string()) {
        return false;
    }
    out = request["path"].get<std::string>();
    return !out.empty() &&
           out.find('\0') == std::string::npos;
}

bool remote_path_field(const nlohmann::json &request, const char *name,
                       std::string &out) {
    if (!request.contains(name) || !request[name].is_string()) {
        return false;
    }
    out = request[name].get<std::string>();
    return !out.empty() &&
           out.find('\0') == std::string::npos;
}

bool stage_target_parts(std::string_view path, std::string &parent,
                        std::string &name) {
    if (path.empty() || path.front() == '/') {
        return false;
    }
    const std::filesystem::path relative(path);
    for (const auto &part : relative) {
        if (part == "..") {
            return false;
        }
    }
    name = relative.filename().string();
    if (name.empty() || name == "." || name == "..") {
        return false;
    }
    parent = relative.parent_path().string();
    if (parent.empty()) {
        parent = ".";
    }
    return true;
}

bool valid_root_directory(const std::string &root) {
    if (root.empty() || root.front() != '/') {
        return false;
    }
    const std::filesystem::path path(root);
    for (const auto &part : path) {
        if (part == "..") {
            return false;
        }
    }
    return true;
}

int open_root_directory(const std::string &root) {
    if (!valid_root_directory(root)) {
        errno = EINVAL;
        return -1;
    }
    struct open_how how {};
    how.flags =
        static_cast<std::uint64_t>(O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    how.resolve = RESOLVE_NO_SYMLINKS;
    return static_cast<int>(::syscall(
        SYS_openat2, AT_FDCWD, root.c_str(), &how, sizeof(how)));
}

int open_parent_beneath(const std::string &root,
                        const std::string &parent) {
    const int root_fd = open_root_directory(root);
    if (root_fd < 0) {
        return -1;
    }
    if (parent.empty() || parent == ".") {
        return root_fd;
    }
    struct open_how how {};
    how.flags =
        static_cast<std::uint64_t>(O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    how.resolve =
        RESOLVE_BENEATH | RESOLVE_NO_MAGICLINKS | RESOLVE_NO_SYMLINKS;
    const int fd = static_cast<int>(::syscall(
        SYS_openat2, root_fd, parent.c_str(), &how, sizeof(how)));
    const int error = errno;
    (void)::close(root_fd);
    errno = error;
    return fd;
}

bool make_stage_name(std::string &out) {
    std::array<unsigned char, 12> bytes{};
    std::size_t filled = 0;
    while (filled < bytes.size()) {
        const ssize_t count =
            ::getrandom(bytes.data() + filled, bytes.size() - filled, 0);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (count == 0) {
            return false;
        }
        filled += static_cast<std::size_t>(count);
    }
    static constexpr char digits[] = "0123456789abcdef";
    out = ".libliui-stage-";
    for (const unsigned char byte : bytes) {
        out.push_back(digits[byte >> 4]);
        out.push_back(digits[byte & 0x0f]);
    }
    return true;
}

struct StagedFile {
    std::string root;
    std::string parent;
    std::string target;
    std::string temp;
};

void unlink_staged_file(const StagedFile &stage) {
    const int dir_fd = open_parent_beneath(stage.root, stage.parent);
    if (dir_fd < 0) {
        return;
    }
    (void)::unlinkat(dir_fd, stage.temp.c_str(), 0);
    (void)::close(dir_fd);
}

struct RemoteWatch {
    int fd = -1;
    std::string root;
    bool recursive = false;
    std::unordered_map<int, std::string> wd_paths;
    std::deque<nlohmann::json> backlog;
    std::mutex mutex;
    ~RemoteWatch() {
        if (fd >= 0) (void)::close(fd);
    }
};

struct RemoteFileSet {
    struct LockSlot {
        int fd = -1;
        std::uint32_t count = 0;
    };
    std::atomic<bool> authenticated{auth_tokens.empty()};
    std::unordered_map<std::uint64_t, libliui_unix_file *> files;
    std::unordered_map<std::uint64_t, libliui_unix_directory *> directories;
    std::unordered_map<std::uint64_t, StagedFile> stages;
    // UX-01：handle -> canonical key；locks_by_key 保存真实 fd 与可重入引用计数（每 fd 只关一次）
    std::unordered_map<std::uint64_t, std::string> locks;
    std::unordered_map<std::string, LockSlot> locks_by_key;
    std::unordered_map<std::uint64_t, std::shared_ptr<RemoteWatch>> watches;
    std::uint64_t next_handle = 1;

    ~RemoteFileSet() {
        for (auto &[id, stage] : stages) {
            (void)id;
            unlink_staged_file(stage);
        }
        for (auto &[id, file] : files) {
            (void)id;
            (void)libliui_unix_file_close(file);
        }
        for (auto &[id, directory] : directories) {
            (void)id;
            (void)libliui_unix_directory_close(directory);
        }
        for (auto &[key, slot] : locks_by_key) {
            (void)key;
            if (slot.fd >= 0) {
                (void)::flock(slot.fd, LOCK_UN);
                (void)::close(slot.fd);
            }
        }
        watches.clear();
    }
};

ConnectionState::~ConnectionState() = default;

std::string unixd_lock_key_hex(std::string_view key) {
    std::uint64_t hash = 1469598103934665603ull;
    for (const unsigned char character : key) {
        hash ^= character;
        hash *= 1099511628211ull;
    }
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%016llx",
                  static_cast<unsigned long long>(hash));
    return buffer;
}

std::string unixd_lock_directory() {
    const char *runtime = std::getenv("XDG_RUNTIME_DIR");
    std::string directory;
    if (runtime != nullptr && *runtime != '\0') {
        directory = std::string(runtime) + "/libliui-unixd-locks";
    } else {
        directory = "/tmp/libliui-unixd-locks-" +
                    std::to_string(static_cast<long long>(::geteuid()));
    }
    if (::mkdir(directory.c_str(), 0700) != 0 && errno != EEXIST) {
        return {};
    }
    struct stat info {};
    if (::lstat(directory.c_str(), &info) != 0 ||
        !S_ISDIR(info.st_mode) || info.st_uid != ::geteuid() ||
        (info.st_mode & 0777) != 0700) {
        return {};
    }
    return directory;
}

bool handle_file_open(int fd, RemoteFileSet &state,
                      const nlohmann::json &request) {
    std::string path;
    std::uint64_t flags = 0;
    constexpr std::uint64_t known_file_flags =
        LIBLIUI_UNIX_FILE_READ | LIBLIUI_UNIX_FILE_WRITE |
        LIBLIUI_UNIX_FILE_CREATE | LIBLIUI_UNIX_FILE_TRUNCATE |
        LIBLIUI_UNIX_FILE_EXCLUSIVE | LIBLIUI_UNIX_FILE_NOFOLLOW |
        LIBLIUI_UNIX_FILE_NO_SYMLINKS | LIBLIUI_UNIX_FILE_PRIVATE;
    if (!remote_path(request, path) ||
        !remote_u64(request, "flags", flags) ||
        flags > std::numeric_limits<std::uint32_t>::max() ||
        (flags & ~known_file_flags) != 0 || flags == 0) {
        return send_error(fd, "file.open requires path and integer flags",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    if (state.files.size() >= max_open_files) {
        return send_error(fd, "too many open file handles",
                          LIBLIUI_RESULT_INVALID_STATE);
    }
    libliui_unix_file *raw = nullptr;
    std::string root;
    libliui_result opened = LIBLIUI_RESULT_INVALID_ARGUMENT;
    if (request.contains("root")) {
        if (!remote_path_field(request, "root", root)) {
            return send_error(fd, "file.open root must be a nonempty string",
                              LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        opened = libliui_unix_file_open_beneath(
            root.data(), static_cast<std::uint32_t>(root.size()),
            path.data(), static_cast<std::uint32_t>(path.size()),
            static_cast<std::uint32_t>(flags), &raw);
    } else {
        opened = libliui_unix_file_open(
            path.data(), static_cast<std::uint32_t>(path.size()),
            static_cast<std::uint32_t>(flags), &raw);
    }
    const int error = errno;
    if (opened != LIBLIUI_RESULT_OK || raw == nullptr) {
        return send_file_error(fd, "file.open failed", opened, error);
    }
    std::unique_ptr<libliui_unix_file, decltype(&libliui_unix_file_close)>
        file(raw, &libliui_unix_file_close);
    const std::uint64_t handle = state.next_handle++;
    state.files.emplace(handle, raw);
    file.release();
    return send_result(fd, nlohmann::json{{"handle", handle}});
}

bool handle_file_stage(int fd, RemoteFileSet &state,
                       const nlohmann::json &request) {
    std::string root;
    std::string target;
    if (!remote_path_field(request, "root", root) ||
        !remote_path(request, target)) {
        return send_error(fd,
                          "file.stage requires root and path",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    if (!valid_root_directory(root)) {
        return send_error(fd, "file.stage root must be absolute",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::string parent;
    std::string name;
    if (!stage_target_parts(target, parent, name)) {
        return send_error(fd,
                          "file.stage path must be relative and nonempty",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    if (state.files.size() >= max_open_files) {
        return send_error(fd, "too many open file handles",
                          LIBLIUI_RESULT_INVALID_STATE);
    }
    std::string temp;
    libliui_unix_file *raw = nullptr;
    libliui_result opened = LIBLIUI_RESULT_INVALID_ARGUMENT;
    const std::uint32_t flags =
        LIBLIUI_UNIX_FILE_WRITE | LIBLIUI_UNIX_FILE_CREATE |
        LIBLIUI_UNIX_FILE_TRUNCATE | LIBLIUI_UNIX_FILE_EXCLUSIVE |
        LIBLIUI_UNIX_FILE_NOFOLLOW | LIBLIUI_UNIX_FILE_NO_SYMLINKS;
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (!make_stage_name(temp)) {
            return send_file_error(fd, "file.stage name failed",
                                   LIBLIUI_RESULT_PLATFORM, 0);
        }
        const std::string relative =
            parent == "." ? temp : parent + "/" + temp;
        opened = libliui_unix_file_open_beneath(
            root.data(), static_cast<std::uint32_t>(root.size()),
            relative.data(),
            static_cast<std::uint32_t>(relative.size()), flags, &raw);
        if (opened == LIBLIUI_RESULT_OK) {
            break;
        }
        if (errno != EEXIST) {
            return send_file_error(fd, "file.stage open failed", opened,
                                   errno);
        }
        raw = nullptr;
    }
    if (opened != LIBLIUI_RESULT_OK || raw == nullptr) {
        return send_file_error(fd, "file.stage open failed", opened, errno);
    }
    const std::uint64_t handle = state.next_handle++;
    state.files.emplace(handle, raw);
    state.stages.emplace(handle,
                         StagedFile{root, parent, name, temp});
    return send_result(fd, nlohmann::json{{"handle", handle}});
}

bool verify_commit_expected(int fd, const StagedFile &stage,
                            const nlohmann::json &request) {
    if (!request.contains("expected_inode")) {
        return true;
    }
    std::uint64_t inode = 0;
    std::uint64_t device = 0;
    std::uint64_t size = 0;
    std::uint64_t hash = 0;
    if (!remote_u64(request, "expected_inode", inode) ||
        !remote_u64(request, "expected_device", device) ||
        !remote_u64(request, "expected_size", size) ||
        !remote_u64(request, "expected_hash", hash) ||
        !request.contains("expected_ctime_ms") ||
        !request["expected_ctime_ms"].is_number_integer() ||
        !request.contains("expected_mtime_ns") ||
        !request["expected_mtime_ns"].is_number_integer()) {
        (void)send_error(fd, "file.commit expected version is invalid",
                         LIBLIUI_RESULT_INVALID_ARGUMENT);
        return false;
    }
    const std::int64_t ctime =
        request["expected_ctime_ms"].get<std::int64_t>();
    const std::int64_t mtime_ns =
        request["expected_mtime_ns"].get<std::int64_t>();
    const std::string relative =
        stage.parent == "." ? stage.target
                            : stage.parent + "/" + stage.target;
    libliui_unix_file *target = nullptr;
    const std::uint32_t flags =
        LIBLIUI_UNIX_FILE_READ | LIBLIUI_UNIX_FILE_NOFOLLOW |
        LIBLIUI_UNIX_FILE_NO_SYMLINKS;
    const libliui_result opened = libliui_unix_file_open_beneath(
        stage.root.data(), static_cast<std::uint32_t>(stage.root.size()),
        relative.data(), static_cast<std::uint32_t>(relative.size()),
        flags, &target);
    if (opened != LIBLIUI_RESULT_OK || target == nullptr) {
        (void)send_file_error(fd, "file.commit target changed",
                              LIBLIUI_RESULT_INVALID_STATE, errno);
        return false;
    }
    libliui_unix_file_stat info {};
    info.struct_size = sizeof(info);
    const libliui_result stat_result =
        libliui_unix_file_get_stat(target, &info);
    bool matches =
        stat_result == LIBLIUI_RESULT_OK && info.inode == inode &&
        info.device == device && info.size == size &&
        info.ctime_ms == ctime && info.mtime_ns == mtime_ns;
    // UX-09：inode/device/size/ctime_ms/mtime_ns 五项元数据全中即代表目标版本未变，
    // 直接放行，不再白读最多 64MiB 文件算 hash（也不再限制 >64MiB 文件无法 commit）。
    (void)size;
    (void)hash;
    (void)libliui_unix_file_close(target);
    if (!matches) {
        (void)send_error(fd, "file.commit target changed",
                         LIBLIUI_RESULT_INVALID_STATE);
        return false;
    }
    return true;
}

bool handle_file_commit(int fd, RemoteFileSet &state,
                        const nlohmann::json &request) {
    std::uint64_t handle = 0;
    if (!remote_u64(request, "handle", handle)) {
        return send_error(fd, "file.commit requires handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto staged = state.stages.find(handle);
    const auto file = state.files.find(handle);
    if (staged == state.stages.end() || file == state.files.end()) {
        return send_error(fd, "unknown staged file handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::uint64_t mode = 0;
    if (request.contains("mode") &&
        (!remote_u64(request, "mode", mode) || mode > 07777u)) {
        return send_error(fd, "file.commit mode must be 0..07777",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    if (!verify_commit_expected(fd, staged->second, request)) {
        return true;
    }
    const int dir_fd =
        open_parent_beneath(staged->second.root, staged->second.parent);
    if (dir_fd < 0) {
        return send_file_error(fd, "file.commit parent invalid",
                               LIBLIUI_RESULT_PLATFORM, errno);
    }
    if (mode != 0 &&
        libliui_unix_file_chmod(file->second,
                                static_cast<std::uint32_t>(mode)) !=
            LIBLIUI_RESULT_OK) {
        const int error = errno;
        (void)::close(dir_fd);
        return send_file_error(fd, "file.commit chmod failed",
                               LIBLIUI_RESULT_PLATFORM, error);
    }
    if (libliui_unix_file_sync(file->second, false) !=
        LIBLIUI_RESULT_OK) {
        const int error = errno;
        (void)::close(dir_fd);
        return send_file_error(fd, "file.commit sync failed",
                               LIBLIUI_RESULT_PLATFORM, error);
    }
    if (::renameat(dir_fd, staged->second.temp.c_str(), dir_fd,
                   staged->second.target.c_str()) != 0) {
        const int error = errno;
        (void)::close(dir_fd);
        return send_file_error(fd, "file.commit rename failed",
                               LIBLIUI_RESULT_PLATFORM, error);
    }
    state.stages.erase(staged);
    if (::fsync(dir_fd) != 0) {
        const int error = errno;
        (void)::close(dir_fd);
        return send_file_error(fd, "file.commit directory sync failed",
                               LIBLIUI_RESULT_PLATFORM, error);
    }
    (void)::close(dir_fd);
    return send_result(fd, nlohmann::json::object());
}

bool handle_file_read(int fd, RemoteFileSet &state,
                      const nlohmann::json &request) {
    std::uint64_t handle = 0;
    std::uint64_t offset = 0;
    std::uint64_t capacity = 0;
    if (!remote_u64(request, "handle", handle) ||
        !remote_u64(request, "offset", offset) ||
        !remote_u64(request, "capacity", capacity) ||
        capacity > max_remote_file_io) {
        return send_error(fd, "file.read requires handle, offset and integer capacity <= 8MiB",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto found = state.files.find(handle);
    if (found == state.files.end()) {
        return send_error(fd, "unknown file handle", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::string data(static_cast<std::size_t>(capacity), '\0');
    std::uint32_t length = 0;
    bool eof = false;
    const libliui_result code = libliui_unix_file_read(
        found->second, offset,
        reinterpret_cast<std::uint8_t *>(data.data()),
        static_cast<std::uint32_t>(capacity), &length, &eof);
    if (code != LIBLIUI_RESULT_OK) {
        return send_file_error(fd, "file.read failed", code, errno);
    }
    t_reply_payload.assign(data.data(), length);
    return send_result(fd, nlohmann::json{{"length", length}, {"eof", eof}});
}


bool handle_file_write(int fd, RemoteFileSet &state,
                       const nlohmann::json &request) {
    std::uint64_t handle = 0;
    std::uint64_t offset = 0;
    if (!remote_u64(request, "handle", handle) ||
        !remote_u64(request, "offset", offset)) {
        return send_error(fd, "file.write requires handle and offset",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    static const std::string empty_body;
    const std::string &body = t_req != nullptr ? t_req->payload : empty_body;
    if (body.size() > max_remote_file_io) {
        return send_error(fd, "file.write payload is too large", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto found = state.files.find(handle);
    if (found == state.files.end()) {
        return send_error(fd, "unknown file handle", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::uint32_t written = 0;
    const libliui_result code = libliui_unix_file_write(
        found->second, offset,
        reinterpret_cast<const std::uint8_t *>(body.data()),
        static_cast<std::uint32_t>(body.size()), &written);
    if (code != LIBLIUI_RESULT_OK) {
        return send_file_error(fd, "file.write failed", code, errno);
    }
    return send_result(fd, nlohmann::json{{"written", written}});
}


bool handle_file_truncate(int fd, RemoteFileSet &state,
                          const nlohmann::json &request) {
    std::uint64_t handle = 0;
    std::uint64_t length = 0;
    if (!remote_u64(request, "handle", handle) ||
        !remote_u64(request, "length", length)) {
        return send_error(fd, "file.truncate requires handle and length",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto found = state.files.find(handle);
    if (found == state.files.end()) {
        return send_error(fd, "unknown file handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const libliui_result code =
        libliui_unix_file_truncate(found->second, length);
    const int error = errno;
    if (code != LIBLIUI_RESULT_OK) {
        return send_file_error(fd, "file.truncate failed", code, error);
    }
    return send_result(fd, nlohmann::json::object());
}

bool handle_file_stat(int fd, RemoteFileSet &state,
                      const nlohmann::json &request) {
    std::uint64_t handle = 0;
    if (!remote_u64(request, "handle", handle)) {
        return send_error(fd, "file.stat requires handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto found = state.files.find(handle);
    if (found == state.files.end()) {
        return send_error(fd, "unknown file handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    libliui_unix_file_stat info{};
    info.struct_size = sizeof(info);
    const libliui_result code =
        libliui_unix_file_get_stat(found->second, &info);
    const int error = errno;
    if (code != LIBLIUI_RESULT_OK) {
        return send_file_error(fd, "file.stat failed", code, error);
    }
    return send_result(
        fd, nlohmann::json{{"kind", info.kind},
                           {"mode", info.mode},
                           {"uid", info.uid},
                           {"gid", info.gid},
                           {"size", info.size},
                           {"mtime_ms", info.mtime_ms},
                           {"inode", info.inode},
                           {"device", info.device},
                           {"ctime_ms", info.ctime_ms},
                           {"mtime_ns", info.mtime_ns}});
}

bool handle_file_sync(int fd, RemoteFileSet &state,
                      const nlohmann::json &request) {
    std::uint64_t handle = 0;
    bool data_only = false;
    if (!remote_u64(request, "handle", handle) ||
        !remote_bool(request, "data_only", false, data_only)) {
        return send_error(fd, "file.sync requires handle and optional bool data_only",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto found = state.files.find(handle);
    if (found == state.files.end()) {
        return send_error(fd, "unknown file handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const libliui_result code =
        libliui_unix_file_sync(found->second, data_only);
    const int error = errno;
    if (code != LIBLIUI_RESULT_OK) {
        return send_file_error(fd, "file.sync failed", code, error);
    }
    return send_result(fd, nlohmann::json::object());
}

bool handle_file_close(int fd, RemoteFileSet &state,
                       const nlohmann::json &request) {
    std::uint64_t handle = 0;
    if (!remote_u64(request, "handle", handle)) {
        return send_error(fd, "file.close requires handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto found = state.files.find(handle);
    if (found == state.files.end()) {
        return send_error(fd, "unknown file handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto staged = state.stages.find(handle);
    if (staged != state.stages.end()) {
        unlink_staged_file(staged->second);
        state.stages.erase(staged);
    }
    libliui_unix_file *file = found->second;
    state.files.erase(found);
    const libliui_result code = libliui_unix_file_close(file);
    const int error = errno;
    if (code != LIBLIUI_RESULT_OK) {
        return send_file_error(fd, "file.close failed", code, error);
    }
    return send_result(fd, nlohmann::json::object());
}

bool handle_directory_open(int fd, RemoteFileSet &state,
                           const nlohmann::json &request) {
    std::string path;
    if (!remote_path(request, path)) {
        return send_error(fd, "directory.open requires path",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    if (state.directories.size() >= max_remote_open_directories) {
        return send_error(fd, "too many open directory handles",
                          LIBLIUI_RESULT_INVALID_STATE);
    }
    libliui_unix_directory *raw = nullptr;
    const libliui_result opened = libliui_unix_directory_open(
        path.data(), static_cast<std::uint32_t>(path.size()), &raw);
    const int error = errno;
    if (opened != LIBLIUI_RESULT_OK || raw == nullptr) {
        return send_file_error(fd, "directory.open failed", opened, error);
    }
    std::unique_ptr<libliui_unix_directory,
                    decltype(&libliui_unix_directory_close)>
        directory(raw, &libliui_unix_directory_close);
    const std::uint64_t handle = state.next_handle++;
    state.directories.emplace(handle, raw);
    directory.release();
    return send_result(fd, nlohmann::json{{"handle", handle}});
}

bool handle_directory_next(int fd, RemoteFileSet &state,
                           const nlohmann::json &request) {
    std::uint64_t handle = 0;
    if (!remote_u64(request, "handle", handle)) {
        return send_error(fd, "directory.next requires handle", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto found = state.directories.find(handle);
    if (found == state.directories.end()) {
        return send_error(fd, "unknown directory handle", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::array<char, 4096> name{};
    std::uint32_t length = 0;
    std::uint32_t kind = LIBLIUI_UNIX_FILE_OTHER;
    const libliui_result code = libliui_unix_directory_next(
        found->second, name.data(), static_cast<std::uint32_t>(name.size()), &length, &kind);
    if (code != LIBLIUI_RESULT_OK) {
        return send_file_error(fd, "directory.next failed", code, errno);
    }
    if (length == 0) {
        return send_result(fd, nlohmann::json{{"done", true}});
    }
    t_reply_payload.assign(name.data(), length);
    return send_result(fd, nlohmann::json{{"done", false}, {"kind", kind}, {"length", length}});
}


bool handle_directory_close(int fd, RemoteFileSet &state,
                            const nlohmann::json &request) {
    std::uint64_t handle = 0;
    if (!remote_u64(request, "handle", handle)) {
        return send_error(fd, "directory.close requires handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto found = state.directories.find(handle);
    if (found == state.directories.end()) {
        return send_error(fd, "unknown directory handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    libliui_unix_directory *directory = found->second;
    state.directories.erase(found);
    const libliui_result code =
        libliui_unix_directory_close(directory);
    const int error = errno;
    if (code != LIBLIUI_RESULT_OK) {
        return send_file_error(fd, "directory.close failed", code, error);
    }
    return send_result(fd, nlohmann::json::object());
}

// Atomic replacement building block for editors: rename(2) the staged
// temporary file over the target, optionally chmod'ing it first so the
// target keeps its mode. Same filesystem only (callers stage a sibling).
bool handle_file_rename(int fd, const nlohmann::json &request) {
    std::string from;
    std::string to;
    if (!remote_path_field(request, "from", from) ||
        !remote_path_field(request, "to", to)) {
        return send_error(fd, "file.rename requires from and to",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::uint64_t mode = 0;
    if (request.contains("mode")) {
        if (!remote_u64(request, "mode", mode) || mode > 07777u) {
            return send_error(fd, "file.rename mode must be 0..07777",
                              LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        if (mode != 0) {
            const int source =
                ::open(from.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
            if (source < 0) {
                return send_file_error(fd, "file.rename chmod failed",
                                       LIBLIUI_RESULT_PLATFORM, errno);
            }
            struct stat source_info {};
            if (::fstat(source, &source_info) != 0) {
                const int error = errno;
                (void)::close(source);
                return send_file_error(fd, "file.rename chmod failed",
                                       LIBLIUI_RESULT_PLATFORM, error);
            }
            if (!S_ISREG(source_info.st_mode)) {
                (void)::close(source);
                return send_file_error(fd, "file.rename chmod failed",
                                       LIBLIUI_RESULT_PLATFORM, EINVAL);
            }
            if (::fchmod(source, static_cast<mode_t>(mode)) != 0) {
                const int error = errno;
                (void)::close(source);
                return send_file_error(fd, "file.rename chmod failed",
                                       LIBLIUI_RESULT_PLATFORM, error);
            }
            (void)::close(source);
        }
    }
    if (::rename(from.c_str(), to.c_str()) != 0) {
        const int error = errno;
        return send_file_error(fd, "file.rename failed",
                               LIBLIUI_RESULT_PLATFORM, error);
    }
    const std::size_t slash = to.find_last_of('/');
    const std::string directory =
        slash == std::string::npos
            ? std::string(".")
            : (slash == 0 ? std::string("/") : to.substr(0, slash));
    const int dir_fd =
        ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir_fd < 0) {
        return send_file_error(fd, "file.rename directory sync failed",
                               LIBLIUI_RESULT_PLATFORM, errno);
    }
    if (::fsync(dir_fd) != 0) {
        const int error = errno;
        (void)::close(dir_fd);
        return send_file_error(fd, "file.rename directory sync failed",
                               LIBLIUI_RESULT_PLATFORM, error);
    }
    (void)::close(dir_fd);
    return send_result(fd, nlohmann::json::object());
}

// Removes a staged file; ENOENT is treated as success so cleanup after a
// failed rename is idempotent.
bool handle_file_remove(int fd, const nlohmann::json &request) {
    std::string path;
    if (!remote_path(request, path)) {
        return send_error(fd, "file.remove requires path",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    if (::unlink(path.c_str()) != 0 && errno != ENOENT) {
        const int error = errno;
        return send_file_error(fd, "file.remove failed",
                               LIBLIUI_RESULT_PLATFORM, error);
    }
    return send_result(fd, nlohmann::json::object());
}

bool handle_file_lock(int fd, RemoteFileSet &state,
                      const nlohmann::json &request) {
    std::string path;
    if (!remote_path(request, path)) {
        return send_error(fd, "file.lock requires path",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::string key = path;
    try {
        std::filesystem::path resolved(path);
        if (resolved.is_relative()) {
            resolved = std::filesystem::absolute(resolved);
        }
        resolved = std::filesystem::weakly_canonical(resolved);
        key = resolved.string();
    } catch (...) {
    }
    std::recursive_mutex fallback_mu;
    std::recursive_mutex &state_mu = (t_req && t_req->conn) ? *t_req->conn->files_mutex : fallback_mu;
    // UX-01：同连接同路径可重入加锁——引用计数 +1 直接返回新 handle，绝不自死锁
    {
        std::lock_guard<std::recursive_mutex> lk(state_mu);
        auto existing = state.locks_by_key.find(key);
        if (existing != state.locks_by_key.end()) {
            ++existing->second.count;
            const std::uint64_t handle = state.next_handle++;
            state.locks.emplace(handle, key);
            return send_result(fd, nlohmann::json{{"handle", handle}});
        }
    }
    {
        std::lock_guard<std::recursive_mutex> lk(state_mu);
        if (state.locks_by_key.size() >= max_remote_locks) {
            return send_error(fd, "too many open file locks", LIBLIUI_RESULT_INVALID_STATE);
        }
    }
    const std::string directory = unixd_lock_directory();
    if (directory.empty()) {
        return send_file_error(fd, "file.lock failed",
                               LIBLIUI_RESULT_PLATFORM, EACCES);
    }
    const std::string lock_path =
        directory + "/edit-" + unixd_lock_key_hex(key) + ".lock";
    const int lock_fd =
        ::open(lock_path.c_str(),
               O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600);
    if (lock_fd < 0) {
        return send_file_error(fd, "file.lock failed",
                               LIBLIUI_RESULT_PLATFORM, errno);
    }

    // 超时默认 5000ms（请求 timeout_ms 可覆盖 1..60000，0 用默认），绝不无限裸阻塞 flock
    long timeout_ms = 5000;
    if (request.contains("timeout_ms") && request["timeout_ms"].is_number_integer()) {
        const long v = request["timeout_ms"].get<long>();
        if (v >= 1 && v <= 60000) timeout_ms = v;
    } else if (const char *env_t = std::getenv("LIBLIUI_UNIXD_LOCK_TIMEOUT_MS")) {
        const long v = std::strtol(env_t, nullptr, 10);
        if (v >= 1 && v <= 60000) timeout_ms = v;
    }
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);

    for (;;) {
        if (::flock(lock_fd, LOCK_EX | LOCK_NB) == 0) {
            break;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno != EWOULDBLOCK && errno != EAGAIN) {
            const int error = errno;
            (void)::close(lock_fd);
            return send_file_error(fd, "file.lock failed",
                                   LIBLIUI_RESULT_PLATFORM, error);
        }
        // 检查服务退出与客户端断开：客户端超时放弃或断连后线程立即退出释放 fd
        if (shutting_down.load() || stop_requested != 0 || peer_closed(fd) ||
            (t_req != nullptr && t_req->cancelled && t_req->cancelled->load()) ||
            (t_req != nullptr && t_req->conn && t_req->conn->closed.load())) {
            (void)::close(lock_fd);
            return false;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            (void)::close(lock_fd);
            return send_file_error(fd, "file.lock timed out waiting for lock",
                                   LIBLIUI_RESULT_PLATFORM, EBUSY);
        }
        (void)::poll(nullptr, 0, 20);
    }

    std::lock_guard<std::recursive_mutex> lk(state_mu);
    // 竞争复查：等待 flock 期间同连接另一请求可能已建立同 key 记录
    if (auto ex = state.locks_by_key.find(key); ex != state.locks_by_key.end()) {
        (void)::flock(lock_fd, LOCK_UN);
        (void)::close(lock_fd);
        ++ex->second.count;
        const std::uint64_t handle = state.next_handle++;
        state.locks.emplace(handle, key);
        return send_result(fd, nlohmann::json{{"handle", handle}});
    }
    RemoteFileSet::LockSlot slot{lock_fd, 1};
    state.locks_by_key.emplace(key, slot);
    const std::uint64_t handle = state.next_handle++;
    state.locks.emplace(handle, key);
    return send_result(fd, nlohmann::json{{"handle", handle}});
}

bool handle_file_unlock(int fd, RemoteFileSet &state,
                        const nlohmann::json &request) {
    std::uint64_t handle = 0;
    if (!remote_u64(request, "handle", handle)) {
        return send_error(fd, "file.unlock requires handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto found = state.locks.find(handle);
    if (found == state.locks.end()) {
        return send_error(fd, "unknown file lock handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const std::string key = found->second;
    state.locks.erase(found);
    const auto slot_it = state.locks_by_key.find(key);
    if (slot_it != state.locks_by_key.end()) {
        if (slot_it->second.count > 0) {
            --slot_it->second.count;
        }
        if (slot_it->second.count == 0) {
            const int lock_fd = slot_it->second.fd;
            state.locks_by_key.erase(slot_it);
            if (lock_fd >= 0) {
                (void)::flock(lock_fd, LOCK_UN);
                (void)::close(lock_fd);
            }
        }
    }
    return send_result(fd, nlohmann::json::object());
}

bool handle_file_canonical(int fd, const nlohmann::json &request) {
    std::string path;
    if (!remote_path(request, path)) {
        return send_error(fd, "file.canonical requires path",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    try {
        std::filesystem::path resolved(path);
        std::error_code error;
        if (resolved.is_relative()) {
            resolved = std::filesystem::absolute(resolved, error);
            if (error) {
                return send_file_error(
                    fd, "file.canonical failed",
                    LIBLIUI_RESULT_PLATFORM, error.value());
            }
        }
        resolved = std::filesystem::weakly_canonical(resolved, error);
        if (error) {
            return send_file_error(fd, "file.canonical failed",
                                   LIBLIUI_RESULT_PLATFORM,
                                   error.value());
        }
        return send_result(fd,
                           nlohmann::json{{"path", resolved.string()}});
    } catch (...) {
        return send_error(fd, "file.canonical failed",
                          LIBLIUI_RESULT_PLATFORM);
    }
}

std::string read_first_line(const char *path) {
    std::FILE *file = std::fopen(path, "r");
    if (file == nullptr) {
        return {};
    }
    char buffer[256] = {};
    const bool read = std::fgets(buffer, sizeof(buffer), file) != nullptr;
    (void)std::fclose(file);
    if (!read) {
        return {};
    }
    std::string value(buffer);
    while (!value.empty() &&
           (value.back() == '\n' || value.back() == '\r' ||
            value.back() == ' ' || value.back() == '\t')) {
        value.pop_back();
    }
    return value;
}

// machine-id / boot_id are UUID-like strings; drop dashes and lowercase so
// two hosts compare their ids the same way regardless of formatting.
std::string normalize_hex_id(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (const char character : value) {
        if (character == '-' || character == ' ' ||
            character == '\t') {
            continue;
        }
        out.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(character))));
    }
    return out;
}

struct HostIdentity {
    std::string host_id;
    std::string host_id_source;
    std::string hostname;
    std::string boot_id;
};

HostIdentity compute_host_identity_uncached() {
    HostIdentity identity;
    identity.host_id = normalize_hex_id(
        read_first_line("/etc/machine-id"));
    if (!identity.host_id.empty()) {
        identity.host_id_source = "machine-id";
    } else {
        identity.host_id = normalize_hex_id(
            read_first_line("/var/lib/dbus/machine-id"));
        if (!identity.host_id.empty()) {
            identity.host_id_source = "machine-id";
        }
    }
    char name[256] = {};
    if (::gethostname(name, sizeof(name) - 1) == 0) {
        identity.hostname = name;
    }
    if (identity.host_id.empty() && !identity.hostname.empty()) {
        identity.host_id = normalize_hex_id(identity.hostname);
        identity.host_id_source = "hostname";
    }
    if (identity.host_id.empty()) {
        identity.host_id_source = "unknown";
    }
    identity.boot_id = normalize_hex_id(
        read_first_line("/proc/sys/kernel/random/boot_id"));
    return identity;
}

static std::recursive_mutex &state_mu_ref() {
    static std::recursive_mutex mu;
    return (t_req && t_req->conn) ? *t_req->conn->files_mutex : mu;
}

nlohmann::json stat_info_to_json(const libliui_unix_file_stat &info) {
    nlohmann::json j;
    j["kind"] = info.kind;
    j["mode"] = info.mode;
    j["uid"] = info.uid;
    j["gid"] = info.gid;
    j["size"] = info.size;
    j["mtime_ms"] = info.mtime_ms;
    j["inode"] = info.inode;
    j["device"] = info.device;
    j["ctime_ms"] = info.ctime_ms;
    j["mtime_ns"] = info.mtime_ns;
    return j;
}

libliui_unix_file_stat stat_from_posix(const struct stat &st) {
    libliui_unix_file_stat out{};
    out.struct_size = sizeof(out);
    out.kind = S_ISREG(st.st_mode) ? LIBLIUI_UNIX_FILE_REGULAR
             : (S_ISDIR(st.st_mode) ? LIBLIUI_UNIX_FILE_DIRECTORY
             : (S_ISLNK(st.st_mode) ? LIBLIUI_UNIX_FILE_SYMLINK : LIBLIUI_UNIX_FILE_OTHER));
    out.mode = static_cast<std::uint32_t>(st.st_mode);
    out.uid = st.st_uid;
    out.gid = st.st_gid;
    out.size = static_cast<std::uint64_t>(st.st_size);
    out.mtime_ms = static_cast<std::int64_t>(st.st_mtim.tv_sec) * 1000 + st.st_mtim.tv_nsec / 1000000;
    out.inode = static_cast<std::uint64_t>(st.st_ino);
    out.device = static_cast<std::uint64_t>(st.st_dev);
    out.ctime_ms = static_cast<std::int64_t>(st.st_ctim.tv_sec) * 1000 + st.st_ctim.tv_nsec / 1000000;
    out.mtime_ns = static_cast<std::int64_t>(st.st_mtim.tv_sec) * 1000000000LL + st.st_mtim.tv_nsec;
    return out;
}

bool handle_fs_stat_path(int fd, const nlohmann::json &request) {
    std::vector<std::string> paths;
    if (request.contains("paths") && request["paths"].is_array()) {
        for (const auto &item : request["paths"]) {
            if (!item.is_string() || item.get<std::string>().empty() ||
                item.get<std::string>().find('\0') != std::string::npos) {
                return send_error(fd, "fs.stat_path paths must be nonempty strings", LIBLIUI_RESULT_INVALID_ARGUMENT);
            }
            paths.push_back(item.get<std::string>());
        }
    } else if (request.contains("path") && request["path"].is_string()) {
        paths.push_back(request["path"].get<std::string>());
    } else {
        return send_error(fd, "fs.stat_path requires path or paths", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    if (paths.empty() || paths.size() > 256) {
        return send_error(fd, "fs.stat_path paths count must be 1..256", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const bool nofollow = request.value("nofollow", false);
    nlohmann::json results = nlohmann::json::array();
    for (const auto &p : paths) {
        struct stat st{};
        const int rc = nofollow ? ::lstat(p.c_str(), &st) : ::stat(p.c_str(), &st);
        nlohmann::json item;
        item["path"] = p;
        if (rc != 0) {
            item["ok"] = false;
            item["errno"] = errno;
            item["error"] = std::strerror(errno);
        } else {
            item["ok"] = true;
            item["stat"] = stat_info_to_json(stat_from_posix(st));
        }
        results.push_back(std::move(item));
    }
    return send_result(fd, nlohmann::json{{"results", std::move(results)}});
}

bool handle_fs_list_batch(int fd, const nlohmann::json &request) {
    std::string path;
    if (!remote_path(request, path)) {
        return send_error(fd, "fs.list_batch requires path", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::size_t limit = 4096;
    if (request.contains("limit")) {
        if (!request["limit"].is_number_integer()) {
            return send_error(fd, "limit must be integer", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        const auto v = request["limit"].get<std::int64_t>();
        if (v < 1 || v > 16384) {
            return send_error(fd, "limit out of range (1..16384)", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        limit = static_cast<std::size_t>(v);
    }
    const bool with_stat = request.value("with_stat", false);
    DIR *dir = ::opendir(path.c_str());
    if (dir == nullptr) {
        return send_file_error(fd, "fs.list_batch open failed", LIBLIUI_RESULT_PLATFORM, errno);
    }
    struct EntryTmp {
        std::string name;
        std::uint32_t kind = LIBLIUI_UNIX_FILE_OTHER;
        libliui_unix_file_stat st{};
        bool has_st = false;
    };
    std::vector<EntryTmp> collected;
    bool truncated = false;
    errno = 0;
    while (struct dirent *ent = ::readdir(dir)) {
        const std::string name(ent->d_name);
        if (name == "." || name == "..") continue;
        if (collected.size() >= limit) {
            truncated = true;
            break;
        }
        EntryTmp e;
        e.name = name;
        switch (ent->d_type) {
            case DT_REG: e.kind = LIBLIUI_UNIX_FILE_REGULAR; break;
            case DT_DIR: e.kind = LIBLIUI_UNIX_FILE_DIRECTORY; break;
            case DT_LNK: e.kind = LIBLIUI_UNIX_FILE_SYMLINK; break;
            default: e.kind = LIBLIUI_UNIX_FILE_OTHER; break;
        }
        if (with_stat || ent->d_type == DT_UNKNOWN) {
            const std::string full = path + (path.back() == '/' ? "" : "/") + name;
            struct stat st{};
            if (::lstat(full.c_str(), &st) == 0) {
                e.st = stat_from_posix(st);
                e.has_st = true;
                e.kind = e.st.kind;
            }
        }
        collected.push_back(std::move(e));
    }
    ::closedir(dir);
    std::string name_blob;
    nlohmann::json entries = nlohmann::json::array();
    for (const auto &e : collected) {
        const size_t pos = name_blob.size();
        name_blob.append(e.name);
        nlohmann::json j;
        j["offset"] = pos;
        j["length"] = e.name.size();
        j["kind"] = e.kind;
        if (e.has_st) j["stat"] = stat_info_to_json(e.st);
        entries.push_back(std::move(j));
    }
    t_reply_payload = std::move(name_blob);
    return send_result(fd, nlohmann::json{
        {"entries", std::move(entries)},
        {"count", collected.size()},
        {"truncated", truncated}
    });
}

constexpr std::uint32_t kWatchMask =
    IN_CREATE | IN_DELETE | IN_CLOSE_WRITE | IN_MOVED_FROM | IN_MOVED_TO |
    IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR;

bool add_single_inotify_watch(RemoteWatch &w, const std::string &dir_path) {
    if (!w.wd_paths.empty()) {
        for (const auto &kv : w.wd_paths) {
            if (kv.second == dir_path) return true;
        }
    }
    const int wd = ::inotify_add_watch(w.fd, dir_path.c_str(), kWatchMask);
    if (wd < 0) return false;
    w.wd_paths[wd] = dir_path;
    return true;
}

void add_inotify_tree(RemoteWatch &w, const std::string &root_dir) {
    std::vector<std::string> stack{root_dir};
    std::size_t budget = 4096;
    while (!stack.empty() && budget-- > 0) {
        const std::string cur = stack.back();
        stack.pop_back();
        if (!add_single_inotify_watch(w, cur)) continue;
        DIR *dir = ::opendir(cur.c_str());
        if (!dir) continue;
        while (struct dirent *ent = ::readdir(dir)) {
            if (ent->d_type != DT_DIR) continue;
            const std::string name(ent->d_name);
            if (name == "." || name == "..") continue;
            stack.push_back(cur + (cur.back() == '/' ? "" : "/") + name);
        }
        ::closedir(dir);
    }
}

std::string inotify_mask_to_action(std::uint32_t mask) {
    if ((mask & (IN_CREATE | IN_MOVED_TO)) != 0) return "create";
    if ((mask & (IN_DELETE | IN_DELETE_SELF | IN_MOVED_FROM | IN_MOVE_SELF)) != 0) return "delete";
    return "modify";
}

// 读取一次非阻塞 inotify 队列到 watch->backlog（去抖合并同路径连续修改，overflow 触发重建 resync）。
void drain_inotify_locked(RemoteWatch &w, bool &overflow, bool &resync) {
    alignas(struct inotify_event) char buf[65536];
    for (;;) {
        const ssize_t n = ::read(w.fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n <= 0) break;
        std::size_t off = 0;
        while (off < sizeof(struct inotify_event) || off < static_cast<std::size_t>(n)) {
            if (off + sizeof(struct inotify_event) > static_cast<std::size_t>(n)) break;
            const auto *ev = reinterpret_cast<const struct inotify_event *>(buf + off);
            if (ev->mask & IN_Q_OVERFLOW) {
                overflow = true;
                resync = true;
            } else if (ev->mask & IN_IGNORED) {
                w.wd_paths.erase(ev->wd);
            } else {
                auto it = w.wd_paths.find(ev->wd);
                if (it != w.wd_paths.end()) {
                    std::string full = it->second;
                    if (ev->len > 0 && ev->name[0] != '\0') {
                        full += (full.back() == '/' ? "" : "/") + std::string(ev->name);
                    }
                    const bool is_dir = (ev->mask & IN_ISDIR) != 0;
                    if (is_dir && (ev->mask & (IN_CREATE | IN_MOVED_TO)) != 0 && w.recursive) {
                        const std::size_t backlog_before = w.backlog.size();
                        add_inotify_tree(w, full);
                        (void)backlog_before;
                        // 新目录刚纳入 watch 前可能已有子项写入（如 mkdir 后立刻写文件）：
                        // 补报当前已存在子项的 create（后续 inotify 新事件若重复会在下方按 path 合并去抖）。
                        std::vector<std::string> sub_stack{full};
                        std::size_t sub_budget = 1024;
                        while (!sub_stack.empty() && sub_budget-- > 0) {
                            const std::string dcur = sub_stack.back();
                            sub_stack.pop_back();
                            DIR *sdir = ::opendir(dcur.c_str());
                            if (!sdir) continue;
                            while (struct dirent *sent = ::readdir(sdir)) {
                                const std::string sname(sent->d_name);
                                if (sname == "." || sname == "..") continue;
                                const std::string spath = dcur + (dcur.back() == '/' ? "" : "/") + sname;
                                nlohmann::json sc;
                                sc["path"] = spath;
                                sc["mask"] = IN_CREATE;
                                sc["events"] = "create";
                                if (sent->d_type == DT_DIR) {
                                    sc["directory"] = true;
                                    sub_stack.push_back(spath);
                                }
                                w.backlog.push_back(std::move(sc));
                            }
                            ::closedir(sdir);
                        }
                    }
                    if (ev->mask & (IN_DELETE_SELF | IN_MOVE_SELF)) {
                        if (!is_dir) {
                            // 文件自身不单独 watch，目录自删/自移由上面分支处理
                        }
                    }
                    nlohmann::json item;
                    item["path"] = full;
                    item["mask"] = ev->mask;
                    item["events"] = inotify_mask_to_action(ev->mask);
                    if (ev->cookie != 0) item["cookie"] = ev->cookie;
                    if (is_dir) item["directory"] = true;

                    // 去抖：同 path 在 backlog 已存在时合并动作（create+modify 保 create；后 delete 则取消 create）
                    bool merged = false;
                    for (auto bit = w.backlog.begin(); bit != w.backlog.end(); ++bit) {
                        if (bit->value("path", "") != full) continue;
                        const std::string prev = bit->value("events", "");
                        const std::string next = item["events"].get<std::string>();
                        if (prev == "create" && next == "delete") {
                            w.backlog.erase(bit);
                        } else if (prev == "create" && next == "modify") {
                            // 保持 create
                        } else {
                            *bit = item;
                        }
                        merged = true;
                        break;
                    }
                    if (!merged) {
                        w.backlog.push_back(std::move(item));
                    }
                }
            }
            off += sizeof(struct inotify_event) + ev->len;
        }
    }
    if (w.backlog.size() > 10000) {
        w.backlog.clear();
        overflow = true;
        resync = true;
    }
    if (resync) {
        // 溢出重同步：清空旧 watch 并重建整棵树的 inotify 订阅，绝不静默漂移。
        for (const auto &kv : w.wd_paths) {
            (void)::inotify_rm_watch(w.fd, kv.first);
        }
        w.wd_paths.clear();
        add_inotify_tree(w, w.root);
        w.backlog.clear();
    }
}

bool handle_fs_watch_open(int fd, RemoteFileSet &state, const nlohmann::json &request) {
    std::string path;
    if (!remote_path(request, path)) {
        return send_error(fd, "fs.watch requires path", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const bool recursive = request.value("recursive", false);
    auto w = std::make_shared<RemoteWatch>();
    w->fd = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (w->fd < 0) {
        return send_file_error(fd, "inotify_init1 failed", LIBLIUI_RESULT_PLATFORM, errno);
    }
    std::error_code ec;
    std::filesystem::path canon = std::filesystem::weakly_canonical(path, ec);
    w->root = ec ? path : canon.string();
    w->recursive = recursive;
    struct stat st{};
    if (::stat(w->root.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        // 允许 watch 非目录路径（父目录已 watch 或按文件 watch）：直接 inotify_add_watch 文件
        const int wd = ::inotify_add_watch(w->fd, w->root.c_str(), kWatchMask | IN_DONT_FOLLOW);
        if (wd < 0) {
            return send_file_error(fd, "fs.watch add failed", LIBLIUI_RESULT_PLATFORM, errno);
        }
        w->wd_paths[wd] = w->root;
    } else {
        add_inotify_tree(*w, w->root);
    }
    const std::uint64_t watch_id = state.next_handle++;
    const size_t watch_count = w->wd_paths.size();
    state.watches.emplace(watch_id, w);
    return send_result(fd, nlohmann::json{
        {"watch_id", watch_id}, {"watches", watch_count},
        {"path", w->root}, {"polling", false}
    });
}

bool handle_fs_watch_poll(int fd, RemoteFileSet &state, const nlohmann::json &request) {
    std::uint64_t watch_id = 0;
    if (!remote_u64(request, "watch_id", watch_id)) {
        return send_error(fd, "fs.watch_poll requires watch_id", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::shared_ptr<RemoteWatch> w;
    {
        std::lock_guard<std::recursive_mutex> lk(state_mu_ref());
        auto it = state.watches.find(watch_id);
        if (it != state.watches.end()) w = it->second;
    }
    if (!w) {
        return send_error(fd, "unknown watch id", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::uint32_t wait_ms = 250;
    if (request.contains("wait_ms")) {
        const auto v = request["wait_ms"].get<std::int64_t>();
        if (!request["wait_ms"].is_number_integer() || v < 0 || v > 30000) {
            return send_error(fd, "wait_ms out of range", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        wait_ms = static_cast<std::uint32_t>(v);
    }
    std::size_t max_events = 1000;
    if (request.contains("max_events")) {
        if (!request["max_events"].is_number_integer()) {
            return send_error(fd, "max_events must be integer", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        const auto v = request["max_events"].get<std::int64_t>();
        if (v < 1 || v > 5000) {
            return send_error(fd, "max_events out of range", LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        max_events = static_cast<std::size_t>(v);
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(wait_ms);
    nlohmann::json events = nlohmann::json::array();
    bool overflow = false;
    bool resync = false;
    std::size_t watch_count = 0;
    for (;;) {
        {
            std::lock_guard<std::mutex> lk(w->mutex);
            drain_inotify_locked(*w, overflow, resync);
            while (!w->backlog.empty() && events.size() < max_events) {
                events.push_back(std::move(w->backlog.front()));
                w->backlog.pop_front();
            }
            watch_count = w->wd_paths.size();
            if (!w->backlog.empty()) {
                // 分页溢出：还有剩余事件在本地 backlog，标记 overflow=false 但提示 truncated 让客户端继续 poll 即可（不丢事件）。
            }
        }
        if (!events.empty() || overflow || wait_ms == 0) break;
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) break;
        if (shutting_down.load() || (t_req && t_req->cancelled && t_req->cancelled->load()) ||
            (t_req && t_req->conn && t_req->conn->closed.load())) break;
        const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        pollfd p{w->fd, POLLIN, 0};
        (void)::poll(&p, 1, static_cast<int>(std::min<long long>(rem, 100)));
    }
    nlohmann::json result;
    result["watch_id"] = watch_id;
    result["events"] = std::move(events);
    result["overflow"] = overflow;
    if (resync) result["resync"] = true;
    result["timeout"] = result["events"].empty() && !overflow;
    result["watches"] = watch_count;
    result["polling"] = false;
    return send_result(fd, std::move(result));
}

bool handle_fs_watch_close(int fd, RemoteFileSet &state, const nlohmann::json &request) {
    std::uint64_t watch_id = 0;
    if (!remote_u64(request, "watch_id", watch_id)) {
        return send_error(fd, "fs.watch_close requires watch_id", LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::lock_guard<std::recursive_mutex> lk(state_mu_ref());
    auto it = state.watches.find(watch_id);
    if (it != state.watches.end()) {
        state.watches.erase(it);
    }
    return send_result(fd, nlohmann::json{{"closed", true}});
}

const HostIdentity &read_host_identity() {
    // UX-09：machine-id / hostname / boot_id 在守护进程生命周期内不变，只读一次缓存，hello 不再每次重读磁盘。
    static const HostIdentity cached = compute_host_identity_uncached();
    return cached;
}

bool handle_host_info(int fd) {
    const HostIdentity &identity = read_host_identity();
    return send_result(fd, nlohmann::json{
        {"host_id", identity.host_id},
        {"host_id_source", identity.host_id_source},
        {"hostname", identity.hostname},
        {"boot_id", identity.boot_id}
    });
}

const nlohmann::json &unixd_capability_list() {
    static const nlohmann::json caps = nlohmann::json::array({
        "mux", "raw_payload", "resume",
        "environment", "host.info", "journal.query", "process.list",
        "process.inspect", "process.tree", "shell.run", "shell.run.stream",
        "shell.start", "shell.poll", "shell.input", "shell.signal",
        "shell.stop", "shell.resize", "file.open", "file.read",
        "file.write", "file.truncate", "file.stat", "file.sync",
        "file.close", "file.canonical", "file.rename", "file.remove",
        "file.stage", "file.commit", "file.lock", "file.unlock",
        "directory.open", "directory.next", "directory.close",
        "fs.stat_path", "fs.list_batch", "fs.watch", "fs.watch_poll", "fs.watch_close"
    });
    return caps;
}

bool client_caps_satisfy(const nlohmann::json &request) {
    if (!request.contains("capabilities") || !request["capabilities"].is_array()) return false;
    for (const auto need : wire::required_caps) {
        bool found = false;
        for (const auto &c : request["capabilities"]) {
            if (c.is_string() && c.get<std::string>() == need) { found = true; break; }
        }
        if (!found) return false;
    }
    return true;
}

bool handle_hello(int fd, const nlohmann::json &request,
                  RemoteFileSet &state) {
    if (!request.contains("protocol") || !request["protocol"].is_string() ||
        request["protocol"].get<std::string>() != std::string(protocol_name)) {
        return send_error(fd, "unsupported protocol (requires libliui-unix/0.2)", LIBLIUI_RESULT_UNSUPPORTED);
    }
    if (!client_caps_satisfy(request)) {
        return send_error(fd, "missing required client capabilities (mux, raw_payload, resume)",
                          LIBLIUI_RESULT_UNSUPPORTED);
    }
    if (!auth_tokens.empty()) {
        const std::string token =
            request.contains("token") && request["token"].is_string()
                ? request["token"].get<std::string>() : std::string();
        if (!token_authorized(token)) {
            return send_error(fd, "token authorization required", LIBLIUI_RESULT_UNSUPPORTED);
        }
    }
    state.authenticated.store(true, std::memory_order_release);
    if (t_req && t_req->conn) t_req->conn->authenticated = true;
    nlohmann::json response;
    response["ok"] = true;
    nlohmann::json value;
    value["protocol"] = std::string(protocol_name);
    value["uid"] = static_cast<std::int64_t>(::geteuid());
    value["pid"] = static_cast<std::int64_t>(::getpid());
    const HostIdentity &identity = read_host_identity();
    value["host_id"] = identity.host_id;
    value["host_id_source"] = identity.host_id_source;
    value["hostname"] = identity.hostname;
    value["boot_id"] = identity.boot_id;
    value["capabilities"] = unixd_capability_list();
    response["result"] = std::move(value);
    return send_line(fd, response);
}


static nlohmann::json unixd_process_info_json(const libliui::unix::ProcessInfo &info) {
    nlohmann::json value = nlohmann::json::object();
    value["pid"] = info.pid;
    value["ppid"] = info.ppid;
    value["pgrp"] = info.pgrp;
    value["state"] = info.state;
    value["comm"] = info.comm;
    value["cmdline"] = info.cmdline;
    value["threads"] = info.threads;
    value["start_time"] = info.start_time;
    value["virtual_bytes"] = info.virtual_bytes;
    value["rss_pages"] = info.rss_pages;
    if (!info.exe.empty()) value["exe"] = info.exe;
    if (!info.cwd.empty()) value["cwd"] = info.cwd;
    return value;
}

static nlohmann::json unixd_process_tree_json(int root_pid, std::size_t limit) {
    char *text = nullptr;
    if (libliui_unix_process_tree_json(root_pid, limit, &text) != LIBLIUI_RESULT_OK || text == nullptr) {
        return nlohmann::json::object();
    }
    nlohmann::json out = nlohmann::json::parse(text);
    libliui_unix_text_destroy(text);
    return out;
}

bool handle_journal_query(int fd, const nlohmann::json &request) {
    libliui::unix::JournalQuery query;
    const auto read_string = [&](const char *name, std::string &target) {
        if (!request.contains(name)) {
            return true;
        }
        if (!request[name].is_string()) {
            return false;
        }
        target = request[name].get<std::string>();
        return true;
    };
    for (const auto &[name, target] : std::initializer_list<
             std::pair<const char *, std::string *>>{
             {"scope", &query.scope}, {"boot", &query.boot},
             {"since", &query.since}, {"until", &query.until},
             {"unit", &query.unit}, {"comm", &query.comm},
             {"query", &query.query}}) {
        if (!read_string(name, *target)) {
            return send_error(fd, std::string("invalid journal field: ") + name,
                              LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
    }
    const auto integer = [&](const char *name, long long &target,
                             long long fallback, long long minimum,
                             long long maximum) {
        if (!request.contains(name)) {
            target = fallback;
            return true;
        }
        if (!request[name].is_number_integer()) {
            return false;
        }
        target = request[name].get<long long>();
        return target >= minimum && target <= maximum;
    };
    long long limit = 50;
    long long timeout = 2000;
    long long pid = 0;
    long long priority = -1;
    if (!integer("limit", limit, 50, 1, 100) ||
        !integer("timeout_ms", timeout, 2000, 0, 300000) ||
        !integer("pid", pid, 0, 0, std::numeric_limits<int>::max()) ||
        !integer("priority", priority, -1, -1, 7)) {
        return send_error(fd, "invalid journal query range",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    query.limit = static_cast<std::size_t>(limit);
    query.timeout_ms = timeout;
    query.pid = static_cast<int>(pid);
    query.priority = static_cast<int>(priority);
    auto result = libliui::unix::query_journal(query);
    if (!result) {
        return send_error(fd, result.error(), LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    nlohmann::json response;
    response["ok"] = true;
    response["result"] = nlohmann::json::parse(libliui::unix::journal_result_json(*result));
    const HostIdentity identity = read_host_identity();
    response["result"]["host"] = {
        {"host_id", identity.host_id},
        {"hostname", identity.hostname},
        {"boot_id", identity.boot_id},
    };
    return send_line(fd, response);
}

bool handle_process(int fd, const std::string &op,
                    const nlohmann::json &request) {
    const auto integer = [&](const char *key, long long fallback,
                             long long minimum, long long maximum,
                             long long &output) -> bool {
        if (!request.contains(key)) {
            output = fallback;
            return true;
        }
        if (!request[key].is_number_integer()) {
            return false;
        }
        output = request[key].get<long long>();
        return output >= minimum && output <= maximum;
    };
    nlohmann::json result = nlohmann::json::object();
    if (op == "process.list") {
        long long limit = 50;
        if (!integer("limit", 50, 1, 1000, limit)) {
            return send_error(fd, "invalid process.list limit",
                              LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        const auto scanned = libliui::unix::process_list(static_cast<std::size_t>(limit));
        nlohmann::json processes = nlohmann::json::array();
        for (const auto &info : scanned) {
            processes.push_back(unixd_process_info_json(info));
        }
        result["processes"] = std::move(processes);
        result["total_seen"] = processes.size();
        result["truncated"] = scanned.size() >= static_cast<std::size_t>(limit);
    } else if (op == "process.inspect") {
        long long pid = 0;
        if (!integer("pid", 0, 1, std::numeric_limits<int>::max(), pid)) {
            return send_error(fd, "process.inspect needs a positive pid",
                              LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        libliui::unix::ProcessInfo info;
        if (!libliui::unix::process_read(static_cast<int>(pid), info)) {
            return send_error(fd, "process not found or unreadable",
                              LIBLIUI_RESULT_INVALID_STATE);
        }
        result = unixd_process_info_json(info);
    } else if (op == "process.tree") {
        long long limit = 200;
        long long pid = -1;
        if (!integer("limit", 200, 1, 1000, limit) ||
            !integer("pid", -1, -1, std::numeric_limits<int>::max(), pid)) {
            return send_error(fd, "invalid process.tree arguments",
                              LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        result = unixd_process_tree_json(
            static_cast<int>(pid), static_cast<std::size_t>(limit));
        if (result.value("root_missing", false)) {
            return send_error(fd, "process tree root not found",
                              LIBLIUI_RESULT_INVALID_STATE);
        }
        result.erase("root_missing");
    } else {
        return send_error(fd, "unsupported process operation",
                          LIBLIUI_RESULT_UNSUPPORTED);
    }
    nlohmann::json response;
    response["ok"] = true;
    response["result"] = std::move(result);
    return send_line(fd, response);
}

std::shared_ptr<std::recursive_mutex> files_mutex_ref() {
    static std::shared_ptr<std::recursive_mutex> dummy = std::make_shared<std::recursive_mutex>();
    return (t_req && t_req->conn && t_req->conn->files_mutex) ? t_req->conn->files_mutex : dummy;
}

bool handle_request(int fd, RemoteFileSet &files,
                    const nlohmann::json &request) {
    if (!request.is_object() || !request.contains("op") ||
        !request["op"].is_string()) {
        return send_error(fd, "request must be an object with op",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const std::string op = request["op"].get<std::string>();
    if (op == "hello") {
        return handle_hello(fd, request, files);
    }
    if (!files.authenticated.load(std::memory_order_acquire)) {
        return send_error(fd, "token authorization required",
                          LIBLIUI_RESULT_UNSUPPORTED);
    }
    // 快 op（file.open/read/write/stat/close/canonical/rename/remove/stage/commit/sync/truncate/lock/unlock、directory.*）
    // 使用同一把 files 互斥锁保护 RemoteFileSet 容器；慢阻塞不碰 files 的 op（shell/journal/process）不加锁。
    const bool touches_files_table =
        (op.rfind("directory.", 0) == 0) ||
        (op.rfind("file.", 0) == 0);
    std::unique_lock<std::recursive_mutex> files_guard;
    if (touches_files_table && op != "file.lock" && op != "fs.watch" &&
        op != "fs.watch_poll" && op != "fs.watch_close") {
        files_guard = std::unique_lock<std::recursive_mutex>(*files_mutex_ref());
    }
    if (op == "environment") {
        return handle_environment(fd);
    }
    if (op == "journal.query") {
        return handle_journal_query(fd, request);
    }
    if (op == "process.list" || op == "process.inspect" ||
        op == "process.tree") {
        return handle_process(fd, op, request);
    }
    if (op == "shell.run") {
        return handle_shell(fd, request, false);
    }
    if (op == "shell.run.stream") {
        return handle_shell(fd, request, true);
    }
    if (op == "shell.start") {
        return handle_session_start(fd, request);
    }
    if (op == "shell.poll") {
        return handle_session_poll(fd, request);
    }
    if (op == "shell.input") {
        return handle_session_input(fd, request);
    }
    if (op == "shell.signal") {
        return handle_session_signal(fd, request);
    }
    if (op == "shell.stop") {
        return handle_session_stop(fd, request);
    }
    if (op == "shell.resize") {
        return handle_session_resize(fd, request);
    }
    if (op == "host.info") {
        return handle_host_info(fd);
    }
    if (op == "fs.stat_path") {
        return handle_fs_stat_path(fd, request);
    }
    if (op == "fs.list_batch") {
        std::lock_guard<std::recursive_mutex> lk(*files_mutex_ref());
        return handle_fs_list_batch(fd, request);
    }
    if (op == "file.open") {
        return handle_file_open(fd, files, request);
    }
    if (op == "file.read") {
        return handle_file_read(fd, files, request);
    }
    if (op == "file.write") {
        return handle_file_write(fd, files, request);
    }
    if (op == "file.truncate") {
        return handle_file_truncate(fd, files, request);
    }
    if (op == "file.stat") {
        return handle_file_stat(fd, files, request);
    }
    if (op == "file.sync") {
        return handle_file_sync(fd, files, request);
    }
    if (op == "file.close") {
        return handle_file_close(fd, files, request);
    }
    if (op == "file.canonical") {
        return handle_file_canonical(fd, request);
    }
    if (op == "file.rename") {
        return handle_file_rename(fd, request);
    }
    if (op == "file.remove") {
        return handle_file_remove(fd, request);
    }
    if (op == "file.stage") {
        return handle_file_stage(fd, files, request);
    }
    if (op == "file.commit") {
        return handle_file_commit(fd, files, request);
    }
    if (op == "file.lock") {
        return handle_file_lock(fd, files, request);
    }
    if (op == "file.unlock") {
        return handle_file_unlock(fd, files, request);
    }
    if (op == "directory.open") {
        return handle_directory_open(fd, files, request);
    }
    if (op == "directory.next") {
        return handle_directory_next(fd, files, request);
    }
    if (op == "directory.close") {
        return handle_directory_close(fd, files, request);
    }
    if (op == "fs.watch") {
        std::lock_guard<std::recursive_mutex> lk(*files_mutex_ref());
        return handle_fs_watch_open(fd, files, request);
    }
    if (op == "fs.watch_poll") {
        return handle_fs_watch_poll(fd, files, request);
    }
    if (op == "fs.watch_close") {
        std::lock_guard<std::recursive_mutex> lk(*files_mutex_ref());
        return handle_fs_watch_close(fd, files, request);
    }
    return send_error(fd, "unsupported operation",
                      LIBLIUI_RESULT_UNSUPPORTED);
}

void serve_client(std::shared_ptr<ConnectionState> conn) {
    const int fd = conn->fd.load(std::memory_order_acquire);
    ucred credentials{};
    socklen_t credential_size = sizeof(credentials);
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &credentials,
                     &credential_size) != 0 ||
        credentials.uid != ::geteuid()) {
        conn->send_frame_raw(wire::type_response, 1,
                             "{\"ok\":false,\"error\":\"peer uid is not allowed\",\"code\":2}", "");
        conn->close_now();
        return;
    }

    // 首字节探测：明确识别旧 0.1 NDJSON 客户端（首字节 '{'），回明确拒绝文本后断开，绝不解析 0.1 业务。
    for (;;) {
        pollfd p{fd, POLLIN, 0};
        const int r = ::poll(&p, 1, 5000);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { conn->close_now(); return; }
        break;
    }
    char first_byte = 0;
    const ssize_t pk = ::recv(fd, &first_byte, 1, MSG_PEEK | MSG_DONTWAIT);
    if (pk <= 0) { conn->close_now(); return; }
    if (first_byte == '{') {
        std::string discard;
        char c = 0;
        while (discard.size() < 65536) {
            const ssize_t n = ::recv(fd, &c, 1, MSG_DONTWAIT);
            if (n == 1) { discard.push_back(c); if (c == '\n') break; }
            else break;
        }
        static const std::string reject_msg =
            "{\"ok\":false,\"error\":\"unsupported protocol: libliui-unix/0.1 is retired, use libliui-unix/0.2\",\"code\":2}\n";
        (void)write_raw_bytes(fd, reject_msg.data(), reject_msg.size());
        conn->close_now();
        return;
    }

    // 首帧必须是合法的 0.2 hello 且 protocol 与 capabilities 强校验通过。
    wire::Header hdr;
    std::string js, body;
    if (read_frame_conn(fd, hdr, js, body) != FrameStatus::ok || hdr.type != wire::type_request || hdr.req_id == 0) {
        (void)conn->send_frame_raw(wire::type_response, 0,
                                   "{\"ok\":false,\"error\":\"handshake must be a 0.2 hello frame\",\"code\":2}", "");
        conn->close_now();
        return;
    }
    nlohmann::json hello_req;
    try { hello_req = nlohmann::json::parse(js); } catch (...) { hello_req = nullptr; }
    const bool proto_ok = hello_req.is_object() &&
        hello_req.contains("protocol") && hello_req["protocol"].is_string() &&
        hello_req["protocol"].get<std::string>() == std::string(wire::protocol_name) &&
        hello_req.value("op", std::string()) == "hello" && client_caps_satisfy(hello_req);
    if (!proto_ok) {
        (void)conn->send_frame_raw(wire::type_response, hdr.req_id,
                                   "{\"ok\":false,\"error\":\"unsupported protocol or capabilities (libliui-unix/0.2 required)\",\"code\":2}", "");
        conn->close_now();
        return;
    }

    conn->files = std::make_shared<RemoteFileSet>();
    // 句柄编码连接标签（高 24 位）+ 连接内单调计数：跨连接误传旧句柄绝不可能撞上别的连接同号句柄！
    conn->files->next_handle = ((conn->conn_id & 0xFFFFFFull) << 40) | 1ull;
    auto files = conn->files;

    {
        RequestContext ctx{conn, hdr.req_id, std::make_shared<std::atomic<bool>>(false), std::move(body)};
        t_req = &ctx;
        t_reply_sent = false;
        t_reply_payload.clear();
        handle_hello(fd, hello_req, *files);
        t_req = nullptr;
        t_reply_payload.clear();
    }

    // 启动每连接固定 4 个快请求 worker 线程
    for (int i = 0; i < 4; ++i) {
        conn->fast_workers.emplace_back([conn]() {
            for (;;) {
                std::function<void()> task;
                {
                    std::unique_lock<std::mutex> lock(conn->queue_mutex);
                    conn->queue_cv.wait(lock, [&] { return conn->queue_stop || !conn->tasks.empty(); });
                    if (conn->queue_stop && conn->tasks.empty()) return;
                    task = std::move(conn->tasks.front());
                    conn->tasks.pop_front();
                }
                if (task) {
                    try { task(); } catch (...) {}
                }
            }
        });
    }

    auto run_request = [conn, files](std::shared_ptr<RequestContext> ctx, nlohmann::json req_json) {
        t_req = ctx.get();
        t_reply_sent = false;
        t_reply_payload.clear();
        try {
            handle_request(static_cast<int>(conn->fd.load(std::memory_order_acquire)), *files, req_json);
        } catch (const std::exception &ex) {
            std::fprintf(stderr, "unixd request op exception: %s\n", ex.what());
            if (!t_reply_sent) {
                (void)send_error(static_cast<int>(conn->fd.load(std::memory_order_acquire)),
                                 std::string("internal service error: ") + ex.what(), LIBLIUI_RESULT_INTERNAL);
            }
        } catch (...) {
            if (!t_reply_sent) {
                (void)send_error(static_cast<int>(conn->fd.load(std::memory_order_acquire)),
                                 "internal service error", LIBLIUI_RESULT_INTERNAL);
            }
        }
        t_req = nullptr;
        t_reply_payload.clear();
        std::lock_guard<std::mutex> lk(conn->inflight_mutex);
        conn->inflight.erase(ctx->req_id);
    };

    for (;;) {
        conn->reap_done_long_threads();
        wire::Header rhdr;
        std::string rjs, rbody;
        const FrameStatus st = read_frame_conn(fd, rhdr, rjs, rbody);
        if (st != FrameStatus::ok) break;
        if (rhdr.req_id == 0) {
            (void)conn->send_frame_raw(wire::type_response, 0,
                                       "{\"ok\":false,\"error\":\"req_id must be nonzero\",\"code\":1}", "");
            break;
        }
        if (rhdr.type == wire::type_cancel) {
            std::lock_guard<std::mutex> lk(conn->inflight_mutex);
            auto it = conn->inflight.find(rhdr.req_id);
            if (it != conn->inflight.end() && it->second) {
                it->second->store(true, std::memory_order_release);
            }
            // 唤醒会话 cv 使 poll 尽快检查 cancel（shell.poll 已 100ms 分片检查）
            continue;
        }
        if (rhdr.type != wire::type_request) {
            // 客户端发来非法方向帧：协议错误断开
            break;
        }
        nlohmann::json req_json;
        try { req_json = nlohmann::json::parse(rjs); } catch (...) { req_json = nullptr; }
        if (!req_json.is_object()) {
            (void)conn->send_frame_raw(wire::type_response, rhdr.req_id,
                                       "{\"ok\":false,\"error\":\"invalid JSON object in frame\",\"code\":1}", "");
            continue;
        }
        const std::string op = req_json.value("op", std::string());
        // 非首帧携带 hello 且 protocol 不等于 0.2：明确报错拒绝
        if (op == "hello" && req_json.contains("protocol") &&
            (!req_json["protocol"].is_string() || req_json["protocol"].get<std::string>() != std::string(wire::protocol_name))) {
            (void)conn->send_frame_raw(wire::type_response, rhdr.req_id,
                                       "{\"ok\":false,\"error\":\"unsupported protocol\",\"code\":2}", "");
            continue;
        }

        auto cancel_flag = std::make_shared<std::atomic<bool>>(false);
        {
            std::lock_guard<std::mutex> lk(conn->inflight_mutex);
            if (conn->inflight.size() >= max_inflight_per_conn || conn->inflight.count(rhdr.req_id) != 0) {
                (void)conn->send_frame_raw(wire::type_response, rhdr.req_id,
                                           "{\"ok\":false,\"error\":\"too many in-flight requests or duplicate req_id\",\"code\":5}", "");
                continue;
            }
            conn->inflight.emplace(rhdr.req_id, cancel_flag);
        }

        auto ctx = std::make_shared<RequestContext>(
            RequestContext{conn, rhdr.req_id, cancel_flag, std::move(rbody)});
        const bool is_slow = (op == "shell.run" || op == "shell.run.stream" ||
                              op == "shell.poll" || op == "file.lock" ||
                              op == "journal.query" || op == "shell.input" ||
                              op == "fs.watch_poll");
        if (is_slow) {
            auto done = std::make_shared<std::atomic<bool>>(false);
            std::thread th([conn, ctx, done, req_json, run_request]() {
                run_request(ctx, req_json);
                done->store(true, std::memory_order_release);
            });
            std::lock_guard<std::mutex> lk(conn->long_mutex);
            conn->long_threads.emplace_back(done, std::move(th));
        } else {
            {
                std::lock_guard<std::mutex> lk(conn->queue_mutex);
                conn->tasks.emplace_back([conn, ctx, req_json, run_request]() {
                    run_request(ctx, req_json);
                });
            }
            conn->queue_cv.notify_one();
        }
    }

    // 连接结束（EOF / poison / 错误）：会话进入 grace 保活而非立即杀，清理文件句柄/worker。
    conn->close_now();
    {
        std::lock_guard<std::mutex> lk(conn->queue_mutex);
        conn->queue_stop = true;
    }
    conn->queue_cv.notify_all();
    detach_connection_sessions(conn->conn_id);
    // 先停并 join 所有 worker，确保无人在访问 files 后再析构 files。
    for (auto &t : conn->fast_workers) {
        if (t.joinable()) t.join();
    }
    conn->fast_workers.clear();
    {
        std::lock_guard<std::mutex> lk(conn->long_mutex);
        for (auto &entry : conn->long_threads) {
            if (entry.second.joinable()) entry.second.join();
        }
        conn->long_threads.clear();
    }
    files.reset();
    conn->files.reset();
    conn->close_now();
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

void configure_session_ttl() {
    const char *value =
        std::getenv("LIBLIUI_UNIXD_SESSION_TTL_MS");
    if (value == nullptr || *value == '\0') {
        return;
    }
    errno = 0;
    char *end = nullptr;
    const unsigned long long parsed =
        std::strtoull(value, &end, 10);
    const unsigned long long max_ttl = static_cast<unsigned long long>(
        std::chrono::milliseconds::max().count());
    if (value[0] == '-' || errno != 0 || end == value ||
        *end != '\0' || parsed > max_ttl) {
        std::fprintf(
            stderr,
            "unixd: ignoring invalid "
            "LIBLIUI_UNIXD_SESSION_TTL_MS=%s\n",
            value);
        return;
    }
    session_ttl_ms = static_cast<std::uint64_t>(parsed);
}

void configure_max_clients() {
    const char *value = std::getenv("LIBLIUI_UNIXD_MAX_CLIENTS");
    if (value == nullptr || *value == '\0') {
        return;
    }
    errno = 0;
    char *end = nullptr;
    const unsigned long long parsed =
        std::strtoull(value, &end, 10);
    if (value[0] == '-' || errno != 0 || end == value ||
        *end != '\0' || parsed < 1 || parsed > max_clients_limit) {
        std::fprintf(
            stderr,
            "unixd: ignoring invalid "
            "LIBLIUI_UNIXD_MAX_CLIENTS=%s (expected 1..%zu)\n",
            value, max_clients_limit);
        return;
    }
    max_clients = static_cast<std::size_t>(parsed);
}

void configure_max_sessions() {
    const char *value = std::getenv("LIBLIUI_UNIXD_MAX_SESSIONS");
    if (value == nullptr || *value == '\0') {
        return;
    }
    errno = 0;
    char *end = nullptr;
    const unsigned long long parsed =
        std::strtoull(value, &end, 10);
    if (value[0] == '-' || errno != 0 || end == value ||
        *end != '\0' || parsed < 1 || parsed > max_sessions_limit) {
        std::fprintf(
            stderr,
            "unixd: ignoring invalid "
            "LIBLIUI_UNIXD_MAX_SESSIONS=%s (expected 1..%zu)\n",
            value, max_sessions_limit);
        return;
    }
    max_sessions = static_cast<std::size_t>(parsed);
}

void configure_max_open_files() {
    const char *value = std::getenv("LIBLIUI_UNIXD_MAX_OPEN_FILES");
    if (value == nullptr || *value == '\0') {
        return;
    }
    errno = 0;
    char *end = nullptr;
    const unsigned long long parsed =
        std::strtoull(value, &end, 10);
    if (value[0] == '-' || errno != 0 || end == value ||
        *end != '\0' || parsed < 1 || parsed > max_open_files_limit) {
        std::fprintf(
            stderr,
            "unixd: ignoring invalid "
            "LIBLIUI_UNIXD_MAX_OPEN_FILES=%s (expected 1..%zu)\n",
            value, max_open_files_limit);
        return;
    }
    max_open_files = static_cast<std::size_t>(parsed);
}

void configure_send_timeout() {
    const char *value = std::getenv("LIBLIUI_UNIXD_SEND_TIMEOUT_MS");
    if (value == nullptr || *value == '\0') {
        return;
    }
    errno = 0;
    char *end = nullptr;
    const unsigned long long parsed =
        std::strtoull(value, &end, 10);
    if (value[0] == '-' || errno != 0 || end == value ||
        *end != '\0' || parsed < 1 || parsed > max_send_timeout_ms) {
        std::fprintf(
            stderr,
            "unixd: ignoring invalid "
            "LIBLIUI_UNIXD_SEND_TIMEOUT_MS=%s (expected 1..%llu)\n",
            value, static_cast<unsigned long long>(max_send_timeout_ms));
        return;
    }
    send_timeout_ms = static_cast<std::uint64_t>(parsed);
}

void configure_shell_limits() {
    const auto parse = [](const char *name, std::uint64_t &out) {
        const char *value = std::getenv(name);
        if (value == nullptr || *value == '\0') {
            return;
        }
        errno = 0;
        char *end = nullptr;
        const unsigned long long parsed =
            std::strtoull(value, &end, 10);
        if (value[0] == '-' || errno != 0 || end == value ||
            *end != '\0') {
            std::fprintf(stderr, "unixd: ignoring invalid %s=%s\n",
                         name, value);
            return;
        }
        out = static_cast<std::uint64_t>(parsed);
    };
    parse("LIBLIUI_UNIXD_SHELL_MEMORY_MAX", shell_memory_limit_bytes);
    std::uint64_t pids = shell_pids_limit;
    parse("LIBLIUI_UNIXD_SHELL_PIDS_MAX", pids);
    if (pids > UINT32_MAX) {
        std::fprintf(stderr,
                     "unixd: ignoring invalid "
                     "LIBLIUI_UNIXD_SHELL_PIDS_MAX (too large)\n");
    } else {
        shell_pids_limit = static_cast<std::uint32_t>(pids);
    }
    if (const char *cpu = std::getenv("LIBLIUI_UNIXD_SHELL_CPU_MAX");
        cpu != nullptr && *cpu != '\0') {
        const std::string_view text(cpu);
        bool valid = text == "max";
        if (!valid) {
            const std::size_t space = text.find(' ');
            if (space != std::string_view::npos &&
                space + 1 < text.size() &&
                text.find(' ', space + 1) == std::string_view::npos) {
                const auto number = [](std::string_view value) {
                    if (value.empty()) {
                        return false;
                    }
                    for (const char character : value) {
                        if (character < '0' || character > '9') {
                            return false;
                        }
                    }
                    return true;
                };
                valid = number(text.substr(0, space)) &&
                        number(text.substr(space + 1));
            }
        }
        if (valid) {
            shell_cpu_max = std::string(text);
        } else {
            std::fprintf(stderr,
                         "unixd: ignoring invalid "
                         "LIBLIUI_UNIXD_SHELL_CPU_MAX=%s\n", cpu);
        }
    }
    if (const char *required =
            std::getenv("LIBLIUI_UNIXD_REQUIRE_SHELL_CGROUP");
        required != nullptr && *required != '\0') {
        const std::string_view value(required);
        require_shell_cgroup =
            value == "1" || value == "true" || value == "yes" ||
            value == "on";
    }
}

void configure_auth_tokens() {
    const auto append = [](const char *name) {
        const char *value = std::getenv(name);
        if (value == nullptr || *value == '\0') {
            return;
        }
        std::string_view text(value);
        while (!text.empty()) {
            const std::size_t comma = text.find(',');
            const std::string_view token =
                comma == std::string_view::npos
                    ? text
                    : text.substr(0, comma);
            if (!token.empty()) {
                auth_tokens.emplace_back(token);
            }
            if (comma == std::string_view::npos) {
                break;
            }
            text.remove_prefix(comma + 1);
        }
    };
    append("LIBLIUI_UNIXD_TOKEN");
    append("LIBLIUI_UNIXD_TOKENS");
    // The token is now in memory; do not leak it into shell children.
    (void)::unsetenv("LIBLIUI_UNIXD_TOKEN");
    (void)::unsetenv("LIBLIUI_UNIXD_TOKENS");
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
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.size() >= sizeof(address.sun_path)) {
        std::fprintf(stderr, "unixd: socket path is too long\n");
        return -1;
    }
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    struct stat info {};
    if (::lstat(path.c_str(), &info) == 0) {
        if (!S_ISSOCK(info.st_mode)) {
            std::fprintf(stderr, "unixd: %s exists and is not a socket\n",
                         path.c_str());
            return -1;
        }
        const int probe =
            ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (probe < 0) {
            std::fprintf(stderr, "unixd: socket probe: %s\n",
                         std::strerror(errno));
            return -1;
        }
        int connected = 0;
        do {
            connected =
                ::connect(probe,
                          reinterpret_cast<const sockaddr *>(&address),
                          sizeof(address));
        } while (connected != 0 && errno == EINTR);
        const int connect_error = errno;
        (void)::close(probe);
        if (connected == 0) {
            std::fprintf(stderr, "unixd: %s is already in use\n",
                         path.c_str());
            return -1;
        }
        if (connect_error != ECONNREFUSED && connect_error != ENOENT) {
            std::fprintf(stderr, "unixd: cannot probe %s: %s\n",
                         path.c_str(), std::strerror(connect_error));
            return -1;
        }
        if (::unlink(path.c_str()) != 0) {
            std::fprintf(stderr, "unixd: cannot remove stale socket: %s\n",
                         std::strerror(errno));
            return -1;
        }
    } else if (errno != ENOENT) {
        std::fprintf(stderr, "unixd: cannot inspect %s: %s\n",
                     path.c_str(), std::strerror(errno));
        return -1;
    }
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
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
    if (::listen(fd, 128) != 0) {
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
    configure_session_ttl();
    {
        auto env_u64 = [](const char *name, std::uint64_t def, std::uint64_t lo, std::uint64_t hi) -> std::uint64_t {
            const char *v = std::getenv(name);
            if (!v || !*v || *v == '-') return def;
            char *end = nullptr;
            errno = 0;
            unsigned long long r = std::strtoull(v, &end, 10);
            if (errno != 0 || end == v || *end != '\0') return def;
            if (r < lo || r > hi) return def;
            return static_cast<std::uint64_t>(r);
        };
        session_grace_ms = env_u64("LIBLIUI_UNIXD_SESSION_GRACE_MS", default_session_grace_ms, 0, 3600000ull);
        session_mem_buffer_bytes = env_u64("LIBLIUI_UNIXD_SESSION_MEM_BUFFER_BYTES", session_mem_buffer_bytes, 4096ull, 1ull << 30);
        session_spill_max_bytes = env_u64("LIBLIUI_UNIXD_SESSION_SPILL_MAX_BYTES", session_spill_max_bytes, 8192ull, 16ull << 30);
        // UX-11：unixd 通过 hooks 把自身 cgroup 限额注入 libliui_unix 本地执行引擎（消除 spawn 后双重 attach 与两套 cgroup 管理）。
        libliui_unix_internal_set_cgroup_hooks(
            [](void *) -> char * {
                const auto cg = create_shell_cgroup();
                return cg.empty() ? nullptr : ::strdup(cg.c_str());
            },
            [](const char *path, std::int32_t pid, void *) {
                if (path != nullptr) shell_cgroup_attach(std::filesystem::path(path), pid);
            },
            [](const char *path, bool kill_remaining, void *) {
                if (path != nullptr) release_shell_cgroup(std::filesystem::path(path), kill_remaining);
            },
            nullptr);
    }
    configure_max_clients();
    {
        // UX-02：尽量把 RLIMIT_NOFILE soft limit 提升到 65536（不超过 hard limit），配合 unit LimitNOFILE
        struct rlimit rl {};
        if (::getrlimit(RLIMIT_NOFILE, &rl) == 0) {
            const rlim_t target = std::min<rlim_t>(rl.rlim_max, 65536);
            if (rl.rlim_cur < target) {
                rl.rlim_cur = target;
                (void)::setrlimit(RLIMIT_NOFILE, &rl);
            }
        }
    }
    configure_max_sessions();
    configure_max_open_files();
    configure_send_timeout();
    configure_shell_limits();
    configure_auth_tokens();
    install_signal_handlers();
    const int listen_fd = create_listener(socket_path);
    if (listen_fd < 0) {
        return 1;
    }
    std::fprintf(stderr, "libliui-unixd listening on %s\n",
                 socket_path.c_str());
    std::vector<std::unique_ptr<ClientThread>> client_threads;
    // UX-02：运行期任何 accept/poll/EMFILE 错误只退避重试绝不 break 退出进程，仅在收到信号时退出。
    std::uint32_t emfile_backoff_ms = 10;
    while (stop_requested == 0) {
        reap_finished_clients(client_threads);
        sweep_finished_sessions();
        struct pollfd poll_fd {};
        poll_fd.fd = listen_fd;
        poll_fd.events = POLLIN;
        const int ready = ::poll(&poll_fd, 1, 200);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            std::fprintf(stderr, "libliui-unixd poll error errno=%d, retrying\n", errno);
            (void)::poll(nullptr, 0, 50);
            continue;
        }
        if (ready == 0 || (poll_fd.revents & (POLLIN | POLLERR | POLLHUP)) == 0) {
            continue;
        }

        // 内层 drain accept 到 EAGAIN（监听 socket 非阻塞，客户端 socket 保持原阻塞语义）
        for (;;) {
            if (stop_requested != 0) {
                break;
            }
            const int client =
                ::accept4(listen_fd, nullptr, nullptr, SOCK_CLOEXEC);
            if (client < 0) {
                const int err = errno;
                if (err == EINTR || err == ECONNABORTED) {
                    continue;
                }
                if (err == EAGAIN || err == EWOULDBLOCK) {
                    break;
                }
                if (err == EMFILE || err == ENFILE || err == ENOBUFS || err == ENOMEM) {
                    // fd 耗尽不退出服务：指数退避后返回外层循环继续服务已有连接
                    std::fprintf(stderr,
                                 "libliui-unixd accept temporarily out of fds (errno=%d), backoff %ums\n",
                                 err, emfile_backoff_ms);
                    (void)::poll(nullptr, 0, static_cast<int>(emfile_backoff_ms));
                    emfile_backoff_ms = std::min<std::uint32_t>(emfile_backoff_ms * 2, 1000u);
                    break;
                }
                std::fprintf(stderr, "libliui-unixd accept error errno=%d, continuing\n", err);
                (void)::poll(nullptr, 0, 20);
                break;
            }
            // 成功 accept：重置 EMFILE 退避
            emfile_backoff_ms = 10;
            const std::size_t active =
                live_clients.fetch_add(1, std::memory_order_relaxed);
            if (active >= max_clients) {
                live_clients.fetch_sub(1, std::memory_order_relaxed);
                static const std::string reject = wire::encode_frame(
                    wire::type_response, 1,
                    "{\"ok\":false,\"error\":\"too many unixd clients\",\"code\":5}", "");
                (void)write_raw_bytes(client, reject.data(), reject.size());
                (void)::close(client);
                continue;
            }
        std::unique_ptr<ClientThread> worker;
        try {
            worker = std::make_unique<ClientThread>();
            static std::atomic<std::uint64_t> conn_seq{1};
            auto conn = std::make_shared<ConnectionState>();
            conn->conn_id = conn_seq.fetch_add(1, std::memory_order_relaxed);
            conn->fd.store(client, std::memory_order_release);
            worker->conn = std::move(conn);
        } catch (...) {
            live_clients.fetch_sub(1, std::memory_order_relaxed);
            (void)::close(client);
            continue;
        }
        ClientThread *entry = worker.get();
        try {
            client_threads.push_back(std::move(worker));
        } catch (...) {
            live_clients.fetch_sub(1, std::memory_order_relaxed);
            (void)::close(client);
            continue;
        }
        try {
            entry->thread = std::thread([entry] {
                LiveClientGuard guard;
                try {
                    serve_client(entry->conn);
                } catch (...) {
                    if (entry->conn) entry->conn->close_now();
                }
                if (entry->conn) entry->conn->close_now();
                entry->finished.store(true, std::memory_order_release);
            });
        } catch (...) {
            client_threads.pop_back();
            live_clients.fetch_sub(1, std::memory_order_relaxed);
            (void)::close(client);
        }
        }
    }
    (void)::close(listen_fd);
    shutdown_all_sessions();
    shutdown_client_threads(client_threads);
    (void)::unlink(socket_path.c_str());
    return 0;
}
