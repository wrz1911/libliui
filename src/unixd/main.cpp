// libliui-unixd: optional local UNIX capability service.
//
// The service listens on a per-user Unix domain socket, authenticates local
// peers with SO_PEERCRED, and exposes the same environment/shell operations as
// libliui_unix. It deliberately has no custom password database and no
// network/TCP listener; remote access is expected through SSH/PAM and a
// forwarded socket.

#include <nlohmann/json.hpp>
#include <sys/resource.h>
#include "core/base64.hpp"
#include "../src/unix/process.hpp"
#include "../../examples/jing/journal_query.hpp"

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
#include <vector>

#include <poll.h>

#include "libliui/unix/unix.h"
#include "libliui/unix/file.h"

namespace {

constexpr std::string_view protocol_name = "libliui-unix/0.1";
constexpr std::size_t max_frame_bytes = 16u * 1024u * 1024u;
constexpr std::size_t max_remote_file_io = 8u * 1024u * 1024u;
// Per-connection open handles: an untrusted/buggy client must not be able to
// exhaust unixd's file descriptor limit through one socket.
constexpr std::size_t default_max_open_files = 256;
constexpr std::size_t max_open_files_limit = 4096;
constexpr std::size_t max_remote_open_directories = 64;
constexpr std::size_t max_remote_locks = 64;
constexpr std::uint32_t default_timeout_ms = 30000;
constexpr std::size_t max_session_events = 256;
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

void shell_cgroup_migrate_group(const std::filesystem::path &path,
                                std::int32_t pgid) {
    std::error_code error;
    std::filesystem::directory_iterator iterator("/proc", error);
    if (error) {
        return;
    }
    const std::string pgid_text = std::to_string(pgid);
    for (const auto &entry : iterator) {
        const std::string name = entry.path().filename().string();
        if (name.empty() ||
            name.find_first_not_of("0123456789") !=
                std::string::npos ||
            name == std::to_string(static_cast<long long>(::getpid()))) {
            continue;
        }
        std::ifstream stat_file(entry.path() / "stat",
                                std::ios::binary);
        if (!stat_file) {
            continue;
        }
        std::string stat_line;
        std::getline(stat_file, stat_line);
        const std::size_t close = stat_line.rfind(')');
        if (close == std::string::npos ||
            close + 2 >= stat_line.size()) {
            continue;
        }
        std::istringstream fields(stat_line.substr(close + 2));
        std::string state;
        std::string ppid;
        std::string pgrp;
        if (!(fields >> state >> ppid >> pgrp) || pgrp != pgid_text) {
            continue;
        }
        (void)write_cgroup_text(path / "cgroup.procs", name);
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

enum class ReadStatus {
    line,
    eof,
    too_large,
    error,
    stopped,
};

ReadStatus read_line(int fd, std::string &buffer, std::string &line) {
    for (;;) {
        if (shutting_down.load(std::memory_order_relaxed)) {
            return ReadStatus::stopped;
        }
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
        pollfd descriptor{fd, POLLIN, 0};
        const int ready = ::poll(&descriptor, 1, 100);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            return ReadStatus::error;
        }
        if (ready == 0) {
            continue;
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
    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::milliseconds(
            static_cast<std::int64_t>(send_timeout_ms));
    std::size_t sent = 0;
    while (sent < text.size()) {
        if (shutting_down.load()) {
            return false;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            return false;
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - now)
                .count();
        pollfd writable{};
        writable.fd = fd;
        writable.events = POLLOUT;
        const int ready = ::poll(
            &writable, 1,
            static_cast<int>(std::min<std::int64_t>(remaining, 100)));
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (ready == 0) {
            continue;
        }
        if ((writable.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
            return false;
        }
        const ssize_t count =
            ::send(fd, text.data() + sent, text.size() - sent,
                   MSG_NOSIGNAL | MSG_DONTWAIT);
        if (count < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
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
    return libliui::base64::encode(input);
}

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

std::string base64_decode(std::string_view input) {
    const auto decoded = libliui::base64::decode(input);
    return decoded ? *decoded : std::string{};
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

struct ShellSession {
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<nlohmann::json> events;
    bool finished = false;
    bool stop = false;
    bool pty = false;
    int pid = 0;
    int input_fd = -1;
    int owner_fd = -1;
    std::filesystem::path cgroup;
    std::string error;
    nlohmann::json result;
    std::chrono::steady_clock::time_point finished_at{};

    ~ShellSession() {
        live_sessions.fetch_sub(1, std::memory_order_relaxed);
        release_shell_cgroup(cgroup);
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
    std::mutex fd_mutex;
    int fd = -1;
    bool fd_closed = false;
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
        std::lock_guard lock(client->fd_mutex);
        if (!client->fd_closed && client->fd >= 0) {
            (void)::shutdown(client->fd, SHUT_RDWR);
        }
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

bool queue_session_event(ShellSession &session, nlohmann::json event) {
    bool queued = true;
    {
        std::lock_guard lock(session.mutex);
        if (session.events.size() >= max_session_events) {
            if (session.error.empty()) {
                session.error = "session output queue exceeded";
            }
            session.stop = true;
            queued = false;
        } else {
            session.events.push_back(std::move(event));
        }
    }
    session.cv.notify_all();
    return queued;
}

bool LIBLIUI_CALL session_stream(
    void *userdata, libliui_unix_stream_kind stream,
    const char *data, std::uint32_t length) {
    auto *session = static_cast<ShellSession *>(userdata);
    if (session == nullptr || data == nullptr || length == 0) {
        return session != nullptr;
    }
    nlohmann::json event;
    event["event"] = "shell.output";
    event["stream"] =
        stream == LIBLIUI_UNIX_STREAM_STDERR ? "stderr" : "stdout";
    event["data_base64"] = base64_encode(
        std::string_view(data, static_cast<std::size_t>(length)));
    return queue_session_event(*session, std::move(event));
}

bool LIBLIUI_CALL session_continue(void *userdata) {
    auto *session = static_cast<ShellSession *>(userdata);
    std::lock_guard lock(session->mutex);
    return !session->stop;
}

void LIBLIUI_CALL session_started(void *userdata, std::int32_t pid) {
    auto *session = static_cast<ShellSession *>(userdata);
    std::filesystem::path cgroup;
    {
        std::lock_guard lock(session->mutex);
        session->pid = pid;
        cgroup = session->cgroup;
    }
    if (!cgroup.empty()) {
        shell_cgroup_attach(cgroup, pid);
    }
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
        ::execl(shell_path.c_str(), shell_path.c_str(), "-c",
                command.c_str(), static_cast<char *>(nullptr));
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
        nlohmann::json event;
        event["event"] = "shell.output";
        event["stream"] = "stdout";
        event["data_base64"] = base64_encode(std::string_view(data, count));
        return queue_session_event(*session, std::move(event));
    };
    std::chrono::steady_clock::time_point pty_drain_deadline{};
    while (true) {
        std::array<char, 8192> buffer{};
        for (;;) {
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
        if (reaped) {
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
            result["stdout_base64"] = base64_encode(output);
            result["stderr_base64"] = "";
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

std::string run_result_json(libliui_unix_run_result &result) {
    nlohmann::json value;
    value["exit_code"] = result.exit_code;
    value["term_signal"] = result.term_signal;
    value["timed_out"] = result.timed_out;
    value["truncated"] = result.truncated;
    value["stdout_base64"] = base64_encode(
        output_view(result.stdout_text, result.stdout_length));
    value["stderr_base64"] = base64_encode(
        output_view(result.stderr_text, result.stderr_length));
    libliui_unix_run_result_destroy(&result);
    return value.dump();
}

bool handle_session_start(int fd, const nlohmann::json &request) {
    if (shutting_down.load()) {
        return send_error(fd, "service is shutting down",
                          LIBLIUI_RESULT_INVALID_STATE);
    }
    if (!request.contains("command") ||
        !request["command"].is_string()) {
        return send_error(fd, "shell.start requires a string command",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const std::string command =
        request["command"].get<std::string>();
    if (command.find('\0') != std::string::npos) {
        return send_error(fd, "shell.start command contains NUL",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::uint32_t timeout_ms = default_timeout_ms;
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
    if (timeout_ms == 0) {
        timeout_ms = default_timeout_ms;
    }
    const bool tty = request.value("tty", false);
    int rows = 24;
    int cols = 80;
    if (request.contains("rows")) {
        if (!request["rows"].is_number_integer() ||
            request["rows"].get<std::int64_t>() < 1 ||
            request["rows"].get<std::int64_t>() > 500) {
            return send_error(fd, "rows is out of range",
                              LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        rows = static_cast<int>(request["rows"].get<std::int64_t>());
    }
    if (request.contains("cols")) {
        if (!request["cols"].is_number_integer() ||
            request["cols"].get<std::int64_t>() < 1 ||
            request["cols"].get<std::int64_t>() > 500) {
            return send_error(fd, "cols is out of range",
                              LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        cols = static_cast<int>(request["cols"].get<std::int64_t>());
    }
    const bool open_stdin = !tty && request.value("stdin", true);
    auto session = std::make_shared<ShellSession>();
    live_sessions.fetch_add(1, std::memory_order_relaxed);
    session->owner_fd = fd;
    int stdin_read = -1;
    int pty_master = -1;
    std::string pty_slave;
    if (tty) {
        auto master = open_pty_master(rows, cols, pty_slave);
        if (!master) {
            return send_error(fd, master.error(),
                              LIBLIUI_RESULT_PLATFORM);
        }
        pty_master = *master;
        session->input_fd = pty_master;
        session->pty = true;
    } else if (open_stdin) {
        std::array<int, 2> pipe_fds{-1, -1};
        if (::pipe2(pipe_fds.data(), O_CLOEXEC) != 0) {
            return send_error(fd, "shell.start cannot create stdin pipe",
                              LIBLIUI_RESULT_PLATFORM);
        }
        const int flags = ::fcntl(pipe_fds[1], F_GETFL, 0);
        if (flags < 0 ||
            ::fcntl(pipe_fds[1], F_SETFL, flags | O_NONBLOCK) != 0) {
            (void)::close(pipe_fds[0]);
            (void)::close(pipe_fds[1]);
            return send_error(fd, "shell.start cannot configure stdin",
                              LIBLIUI_RESULT_PLATFORM);
        }
        stdin_read = pipe_fds[0];
        session->input_fd = pipe_fds[1];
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
            for (;;) {
                if (!make_session_id(id)) {
                    rejected_random = true;
                    break;
                }
                if (sessions.emplace(id, session).second) {
                    break;
                }
            }
        }
    }
    if (rejected_shutdown || rejected_limit || rejected_random) {
        if (session->input_fd >= 0) {
            (void)::close(session->input_fd);
            session->input_fd = -1;
        }
        if (stdin_read >= 0) {
            (void)::close(stdin_read);
        }
        if (rejected_shutdown) {
            return send_error(fd, "service is shutting down",
                              LIBLIUI_RESULT_INVALID_STATE);
        }
        if (rejected_limit) {
            return send_error(fd, "too many unixd sessions",
                              LIBLIUI_RESULT_PLATFORM);
        }
        return send_error(fd, "cannot generate session id",
                          LIBLIUI_RESULT_PLATFORM);
    }
    session->cgroup = create_shell_cgroup();
    if (require_shell_cgroup && session->cgroup.empty()) {
        {
            std::lock_guard lock(sessions_mutex);
            sessions.erase(id);
        }
        if (session->input_fd >= 0) {
            (void)::close(session->input_fd);
            session->input_fd = -1;
        }
        if (stdin_read >= 0) {
            (void)::close(stdin_read);
        }
        return send_error(fd,
                          "shell cgroup limits are required but unavailable",
                          LIBLIUI_RESULT_INVALID_STATE);
    }
    if (tty) {
        std::thread([session, command, timeout_ms, pty_master,
                     pty_slave]() {
            run_pty_session(std::move(session), command,
                            pty_shell_path(), pty_slave, pty_master,
                            timeout_ms);
        }).detach();
    } else {
        std::thread([session, id, command, timeout_ms,
                     stdin_read]() {
            libliui_unix_run_result result{};
            result.struct_size = sizeof(result);
            const libliui_result code =
                libliui_unix_shell_run_stream_io(
                    command.data(),
                    static_cast<std::uint32_t>(command.size()),
                    timeout_ms, stdin_read, &session_stream,
                    session.get(), &session_continue, session.get(),
                    &session_started, session.get(), &result);
            {
                std::lock_guard lock(session->mutex);
                if (code != LIBLIUI_RESULT_OK) {
                    session->error = libliui_unix_result_message(code);
                    libliui_unix_run_result_destroy(&result);
                } else {
                    session->result = nlohmann::json::parse(
                        run_result_json(result));
                }
                session->finished = true;
                session->finished_at = std::chrono::steady_clock::now();
                if (session->input_fd >= 0) {
                    (void)::close(session->input_fd);
                    session->input_fd = -1;
                }
            }
            const std::filesystem::path cgroup = session->cgroup;
            if (!cgroup.empty()) {
                bool was_stopped = false;
                {
                    std::lock_guard lock(session->mutex);
                    was_stopped = session->stop;
                }
                release_shell_cgroup(cgroup, was_stopped);
                std::lock_guard lock(session->mutex);
                session->cgroup.clear();
            }
            session->cv.notify_all();
            (void)id;
        }).detach();
    }
    nlohmann::json response;
    response["ok"] = true;
    response["result"] = {{"job_id", id}};
    return send_line(fd, response);
}

std::shared_ptr<ShellSession> find_session(
    const nlohmann::json &request, int fd, bool &ok) {
    ok = true;
    if (!request.contains("job_id") ||
        !request["job_id"].is_string()) {
        (void)send_error(fd, "shell session requires job_id",
                         LIBLIUI_RESULT_INVALID_ARGUMENT);
        ok = false;
        return nullptr;
    }
    std::lock_guard lock(sessions_mutex);
    const auto found =
        sessions.find(request["job_id"].get<std::string>());
    if (found == sessions.end()) {
        (void)send_error(fd, "unknown shell session",
                         LIBLIUI_RESULT_INVALID_ARGUMENT);
        ok = false;
        return nullptr;
    }
    return found->second;
}

bool handle_session_poll(int fd, const nlohmann::json &request) {
    bool ok = false;
    auto session = find_session(request, fd, ok);
    if (!ok) {
        // find_session already sent the error; a bad/stale job_id must not
        // tear down a healthy multi-client connection.
        return true;
    }
    std::uint32_t wait_ms = 250;
    if (request.contains("wait_ms")) {
        if (!request["wait_ms"].is_number_integer()) {
            return send_error(fd, "wait_ms must be an integer",
                              LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        const auto value = request["wait_ms"].get<std::int64_t>();
        if (value < 0 || value > 5000) {
            return send_error(fd, "wait_ms is out of range",
                              LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        wait_ms = static_cast<std::uint32_t>(value);
    }
    const std::size_t max_events =
        request.value("max_events", 100);
    if (max_events < 1 || max_events > 1000) {
        return send_error(fd, "max_events is out of range",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    nlohmann::json events = nlohmann::json::array();
    nlohmann::json final_result;
    std::string error;
    bool finished = false;
    bool remove = false;
    int pid = 0;
    {
        std::unique_lock lock(session->mutex);
        session->cv.wait_for(
            lock, std::chrono::milliseconds(wait_ms), [&] {
                return !session->events.empty() || session->finished;
            });
        while (!session->events.empty() &&
               events.size() < max_events) {
            events.push_back(std::move(session->events.front()));
            session->events.pop_front();
        }
        finished = session->finished;
        pid = session->pid;
        if (finished) {
            final_result = session->result;
            error = session->error;
            remove = session->events.empty();
        }
    }
    nlohmann::json response;
    response["ok"] = true;
    nlohmann::json result;
    const std::string job_id =
        request.contains("job_id") && request["job_id"].is_string()
            ? request["job_id"].get<std::string>()
            : std::string();
    if (!job_id.empty()) {
        result["job_id"] = job_id;
    }
    // Keep a copy of the drained events until the response reaches the
    // peer: with several clients polling the same session the events were
    // moved out of the shared queue, and a failed send must not lose them.
    nlohmann::json redeliver = events;
    result["events"] = std::move(events);
    result["finished"] = finished;
    if (pid > 0) {
        result["pid"] = pid;
    }
    if (finished) {
        if (!error.empty()) {
            result["error"] = error;
        } else {
            result["result"] = std::move(final_result);
        }
    }
    response["result"] = std::move(result);
    if (!send_line(fd, response)) {
        if (!redeliver.empty()) {
            std::lock_guard lock(session->mutex);
            for (auto it = redeliver.rbegin();
                 it != redeliver.rend(); ++it) {
                session->events.push_front(std::move(*it));
            }
        }
        session->cv.notify_all();
        return false;
    }
    if (remove && !job_id.empty()) {
        std::lock_guard lock(sessions_mutex);
        const auto found = sessions.find(job_id);
        if (found != sessions.end() && found->second == session) {
            sessions.erase(found);
        }
    }
    return true;
}

bool handle_session_input(int fd, const nlohmann::json &request) {
    bool ok = false;
    auto session = find_session(request, fd, ok);
    if (!ok) {
        // find_session already sent the error; a bad/stale job_id must not
        // tear down a healthy multi-client connection.
        return true;
    }
    if (!request.contains("data_base64") ||
        !request["data_base64"].is_string()) {
        return send_error(fd, "shell.input requires data_base64",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const std::string text = base64_decode(
        request["data_base64"].get<std::string>());
    if (text.empty() && !request["data_base64"].get<std::string>().empty()) {
        return send_error(fd, "invalid base64",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::size_t written = 0;
    int input_fd_copy = -1;
    bool is_pty = false;
    std::string pre_error;
    libliui_result pre_code = LIBLIUI_RESULT_INVALID_STATE;
    {
        // UX-06：会话锁内只校验并 dup 出独立写 fd，立即释放会话锁再写，绝不持锁阻塞 poll/write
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
        if (shutting_down.load() || stop_requested != 0) {
            write_failed = true;
            break;
        }
        const ssize_t count = ::write(
            input_fd_copy, text.data() + written, text.size() - written);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (std::chrono::steady_clock::now() >= write_deadline) {
                    write_timed_out = true;
                    break;
                }
                struct pollfd writable { input_fd_copy, POLLOUT, 0 };
                const int ready = ::poll(&writable, 1, 20);
                if (ready < 0 && errno != EINTR) {
                    write_failed = true;
                    break;
                }
                continue;
            }
            write_failed = true;
            break;
        }
        if (count == 0) {
            break;
        }
        written += static_cast<std::size_t>(count);
    }

    if (write_timed_out) {
        return send_error(fd, "shell.input write timed out",
                          LIBLIUI_RESULT_PLATFORM);
    }
    if (write_failed) {
        return send_error(fd, "shell.input write failed",
                          LIBLIUI_RESULT_PLATFORM);
    }
    if (request.value("eof", false)) {
        if (is_pty) {
            const char eot = '\x04';
            for (;;) {
                if (::write(input_fd_copy, &eot, 1) >= 0 || errno != EINTR) {
                    break;
                }
            }
        } else {
            // 关闭主 stdin fd 放回原会话锁内短临界区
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
        character = static_cast<char>(
            std::toupper(static_cast<unsigned char>(character)));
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
    auto session = find_session(request, fd, ok);
    if (!ok) {
        // find_session already sent the error; a bad/stale job_id must not
        // tear down a healthy multi-client connection.
        return true;
    }
    if (!request.contains("signal") ||
        !request["signal"].is_string()) {
        return send_error(fd, "shell.signal requires a string signal",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const int number = signal_number_from_name(
        request["signal"].get<std::string>());
    if (number == 0) {
        return send_error(fd, "unsupported signal",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    int pid = 0;
    bool finished = false;
    {
        std::lock_guard lock(session->mutex);
        finished = session->finished;
        pid = session->pid;
    }
    if (finished) {
        return send_error(fd, "shell session already finished",
                          LIBLIUI_RESULT_INVALID_STATE);
    }
    if (pid <= 0) {
        return send_error(fd, "shell session has no pid",
                          LIBLIUI_RESULT_INVALID_STATE);
    }
    if (::kill(-pid, number) != 0) {
        return send_error(fd, "shell.signal failed",
                          LIBLIUI_RESULT_PLATFORM);
    }
    nlohmann::json response;
    response["ok"] = true;
    response["result"] = {{"pid", pid}, {"signal", number}};
    return send_line(fd, response);
}

bool handle_session_stop(int fd, const nlohmann::json &request) {
    bool ok = false;
    auto session = find_session(request, fd, ok);
    if (!ok) {
        // find_session already sent the error; a bad/stale job_id must not
        // tear down a healthy multi-client connection.
        return true;
    }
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

void stop_sessions_owned_by(int fd) {
    std::vector<std::shared_ptr<ShellSession>> owned;
    {
        std::lock_guard lock(sessions_mutex);
        for (auto it = sessions.begin(); it != sessions.end();) {
            if (it->second != nullptr && it->second->owner_fd == fd) {
                owned.push_back(it->second);
                it = sessions.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (const auto &session : owned) {
        {
            std::lock_guard lock(session->mutex);
            session->stop = true;
        }
        session->cv.notify_all();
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
    const auto ttl = std::chrono::milliseconds(
        static_cast<std::chrono::milliseconds::rep>(session_ttl_ms));
    // UX-06：先在 sessions_mutex 内只拷快照立即放锁；会话锁用 try_lock 非阻塞尝试，
    // 最后短拿 sessions_mutex 时内部也只 try_lock 复核，绝不持全局表锁阻塞等会话锁。
    std::vector<std::shared_ptr<ShellSession>> snapshot;
    {
        std::lock_guard lock(sessions_mutex);
        snapshot.reserve(sessions.size());
        for (const auto &kv : sessions) {
            if (kv.second) snapshot.push_back(kv.second);
        }
    }
    std::vector<std::shared_ptr<ShellSession>> expired_candidates;
    for (const auto &session : snapshot) {
        std::unique_lock<std::mutex> slock(session->mutex, std::try_to_lock);
        if (!slock.owns_lock()) continue;
        if (session->finished && now - session->finished_at >= ttl) {
            expired_candidates.push_back(session);
        }
    }
    if (expired_candidates.empty()) {
        return;
    }
    std::lock_guard lock(sessions_mutex);
    for (auto it = sessions.begin(); it != sessions.end();) {
        bool remove_it = false;
        for (const auto &cand : expired_candidates) {
            if (it->second == cand) {
                // 锁内只做 try_lock，忙则本轮跳过不阻塞主 accept 循环
                std::unique_lock<std::mutex> slock(cand->mutex, std::try_to_lock);
                if (slock.owns_lock() && cand->finished &&
                    now - cand->finished_at >= ttl) {
                    remove_it = true;
                }
                break;
            }
        }
        if (remove_it) {
            it = sessions.erase(it);
        } else {
            ++it;
        }
    }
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
           !shutting_down.load(std::memory_order_relaxed) &&
           !peer_closed(context->fd);
}

void LIBLIUI_CALL sync_shell_started(void *userdata, std::int32_t pid) {
    auto *cgroup = static_cast<std::filesystem::path *>(userdata);
    if (cgroup != nullptr && !cgroup->empty()) {
        shell_cgroup_attach(*cgroup, pid);
    }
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
    std::filesystem::path cgroup = create_shell_cgroup();
    if (require_shell_cgroup && cgroup.empty()) {
        return send_error(fd, "shell cgroup limits are required but unavailable",
                          LIBLIUI_RESULT_INVALID_STATE);
    }
    const libliui_result code =
        libliui_unix_shell_run_stream_io(
            command.data(), static_cast<std::uint32_t>(command.size()),
            timeout_ms, -1,
            stream ? &send_shell_stream_chunk : nullptr,
            stream ? &context : nullptr,
            &send_shell_stream_continue, &context,
            &sync_shell_started, &cgroup,
            &result);
    release_shell_cgroup(cgroup, result.timed_out != 0);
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

bool valid_remote_base64(std::string_view input) {
    if (input.empty()) {
        return true;
    }
    if (input.size() % 4 != 0) {
        return false;
    }
    std::size_t padding = 0;
    if (input.back() == '=') {
        ++padding;
    }
    if (input.size() >= 2 && input[input.size() - 2] == '=') {
        ++padding;
    }
    for (std::size_t index = 0; index < input.size(); ++index) {
        if (index >= input.size() - padding) {
            if (input[index] != '=') {
                return false;
            }
            continue;
        }
        if (base64_value(static_cast<unsigned char>(input[index])) < 0) {
            return false;
        }
    }
    return true;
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

std::uint64_t file_content_hash(std::string_view data) {
    std::uint64_t hash = 1469598103934665603ull;
    for (const unsigned char byte : data) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    return hash;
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

struct RemoteFileSet {
    struct LockSlot {
        int fd = -1;
        std::uint32_t count = 0;
    };
    bool authenticated = auth_tokens.empty();
    std::unordered_map<std::uint64_t, libliui_unix_file *> files;
    std::unordered_map<std::uint64_t, libliui_unix_directory *> directories;
    std::unordered_map<std::uint64_t, StagedFile> stages;
    // UX-01：handle -> canonical key；locks_by_key 保存真实 fd 与可重入引用计数（每 fd 只关一次）
    std::unordered_map<std::uint64_t, std::string> locks;
    std::unordered_map<std::string, LockSlot> locks_by_key;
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
    }
};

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
        directory = std::string(runtime) + "/libliui-jing-locks";
    } else {
        directory = "/tmp/libliui-jing-locks-" +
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
    std::string content;
    const std::uint64_t limit = 64ull * 1024ull * 1024ull;
    if (size > limit) {
        matches = false;
    }
    for (std::uint64_t offset = 0; matches; ) {
        std::array<std::uint8_t, 1u << 20> chunk{};
        std::uint32_t length = 0;
        bool eof = false;
        const libliui_result read_result = libliui_unix_file_read(
            target, offset, chunk.data(),
            static_cast<std::uint32_t>(chunk.size()), &length, &eof);
        if (read_result != LIBLIUI_RESULT_OK) {
            matches = false;
            break;
        }
        content.append(reinterpret_cast<const char *>(chunk.data()),
                       length);
        offset += length;
        if (content.size() > limit) {
            matches = false;
            break;
        }
        if (eof || length == 0) {
            break;
        }
    }
    if (matches) {
        matches = file_content_hash(content) == hash;
    }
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
        capacity > max_remote_file_io ||
        capacity > std::numeric_limits<std::uint32_t>::max()) {
        return send_error(fd, "file.read requires handle, offset and bounded capacity",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto found = state.files.find(handle);
    if (found == state.files.end()) {
        return send_error(fd, "unknown file handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::string data(static_cast<std::size_t>(capacity), '\0');
    std::uint32_t length = 0;
    bool eof = false;
    const libliui_result code = libliui_unix_file_read(
        found->second, offset,
        reinterpret_cast<std::uint8_t *>(data.data()),
        static_cast<std::uint32_t>(capacity), &length, &eof);
    const int error = errno;
    if (code != LIBLIUI_RESULT_OK) {
        return send_file_error(fd, "file.read failed", code, error);
    }
    data.resize(length);
    return send_result(
        fd, nlohmann::json{{"data_base64", base64_encode(data)},
                           {"length", length},
                           {"eof", eof}});
}

bool handle_file_write(int fd, RemoteFileSet &state,
                       const nlohmann::json &request) {
    std::uint64_t handle = 0;
    std::uint64_t offset = 0;
    if (!remote_u64(request, "handle", handle) ||
        !remote_u64(request, "offset", offset) ||
        !request.contains("data_base64") ||
        !request["data_base64"].is_string() ||
        !valid_remote_base64(
            request["data_base64"].get_ref<const std::string &>())) {
        return send_error(fd, "file.write requires handle, offset and base64 data",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto found = state.files.find(handle);
    if (found == state.files.end()) {
        return send_error(fd, "unknown file handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::string data = base64_decode(
        request["data_base64"].get_ref<const std::string &>());
    if (data.size() > max_remote_file_io) {
        return send_error(fd, "file.write payload is too large",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::uint32_t written = 0;
    const libliui_result code = libliui_unix_file_write(
        found->second, offset,
        reinterpret_cast<const std::uint8_t *>(data.data()),
        static_cast<std::uint32_t>(data.size()), &written);
    const int error = errno;
    if (code != LIBLIUI_RESULT_OK) {
        return send_file_error(fd, "file.write failed", code, error);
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
        return send_error(fd, "directory.next requires handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    const auto found = state.directories.find(handle);
    if (found == state.directories.end()) {
        return send_error(fd, "unknown directory handle",
                          LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    std::array<char, 4096> name{};
    std::uint32_t length = 0;
    std::uint32_t kind = LIBLIUI_UNIX_FILE_OTHER;
    const libliui_result code = libliui_unix_directory_next(
        found->second, name.data(), name.size(), &length, &kind);
    const int error = errno;
    if (code != LIBLIUI_RESULT_OK) {
        return send_file_error(fd, "directory.next failed", code, error);
    }
    if (length == 0) {
        return send_result(fd, nlohmann::json{{"done", true}});
    }
    return send_result(
        fd, nlohmann::json{
                {"done", false},
                {"name_base64",
                 base64_encode(std::string_view(name.data(), length))},
                {"length", length},
                {"kind", kind}});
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
    // UX-01：同连接同路径可重入加锁——引用计数 +1 直接返回新 handle，绝不自死锁
    {
        auto existing = state.locks_by_key.find(key);
        if (existing != state.locks_by_key.end()) {
            ++existing->second.count;
            const std::uint64_t handle = state.next_handle++;
            state.locks.emplace(handle, key);
            return send_result(fd, nlohmann::json{{"handle", handle}});
        }
    }
    if (state.locks_by_key.size() >= max_remote_locks) {
        return send_error(fd, "too many open file locks",
                          LIBLIUI_RESULT_INVALID_STATE);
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
        if (shutting_down.load() || stop_requested != 0 || peer_closed(fd)) {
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

HostIdentity read_host_identity() {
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

bool handle_hello(int fd, const nlohmann::json &request,
                  RemoteFileSet &state) {
    if (request.contains("protocol")) {
        if (!request["protocol"].is_string() ||
            request["protocol"].get<std::string>() !=
                std::string(protocol_name)) {
            return send_error(fd, "unsupported protocol",
                              LIBLIUI_RESULT_UNSUPPORTED);
        }
    }
    if (!auth_tokens.empty()) {
        const std::string token =
            request.contains("token") && request["token"].is_string()
                ? request["token"].get<std::string>()
                : std::string();
        if (!token_authorized(token)) {
            return send_error(fd, "token authorization required",
                              LIBLIUI_RESULT_UNSUPPORTED);
        }
        state.authenticated = true;
    }
    nlohmann::json response;
    response["ok"] = true;
    nlohmann::json value;
    value["protocol"] = std::string(protocol_name);
    value["uid"] = static_cast<std::int64_t>(::geteuid());
    value["pid"] = static_cast<std::int64_t>(::getpid());
    // Host identity for operation attribution: the client records which
    // machine/boot executed an operation so remote journal lookups never
    // fall back to the local journal by accident. These are attribution
    // hints, not an authentication mechanism (SO_PEERCRED/sshd/PAM do that).
    const HostIdentity identity = read_host_identity();
    value["host_id"] = identity.host_id;
    value["host_id_source"] = identity.host_id_source;
    value["hostname"] = identity.hostname;
    value["boot_id"] = identity.boot_id;
    value["capabilities"] =
        nlohmann::json::array(
            {"environment", "host.identity", "journal.query", "process.list",
             "process.inspect", "process.tree", "shell.run",
             "shell.run.stream",
             "shell.start", "shell.poll", "shell.input",
             "shell.signal", "shell.stop", "file.open", "file.read",
             "file.write", "file.truncate", "file.stat", "file.sync",
             "file.close", "file.canonical", "file.rename", "file.remove",
             "file.stage", "file.commit",
             "file.lock", "file.unlock", "directory.open",
             "directory.next",
             "directory.close"});
    response["result"] = std::move(value);
    return send_line(fd, response);
}

bool handle_journal_query(int fd, const nlohmann::json &request) {
    jing::JournalQuery query;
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
    auto result = jing::query_journal(query);
    if (!result) {
        return send_error(fd, result.error(), LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    nlohmann::json response;
    response["ok"] = true;
    response["result"] = nlohmann::json::parse(jing::journal_result_json(*result));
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
        const auto scanned = libliui::native::scan_recent_processes(static_cast<std::size_t>(limit));
        nlohmann::json processes = nlohmann::json::array();
        for (const auto &info : scanned) {
            processes.push_back(libliui::native::process_info_json(info));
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
        libliui::native::ProcessInfo info;
        if (!libliui::native::read_process_info(static_cast<int>(pid), info)) {
            return send_error(fd, "process not found or unreadable",
                              LIBLIUI_RESULT_INVALID_STATE);
        }
        result = libliui::native::process_info_json(info);
    } else if (op == "process.tree") {
        long long limit = 200;
        long long pid = -1;
        if (!integer("limit", 200, 1, 1000, limit) ||
            !integer("pid", -1, -1, std::numeric_limits<int>::max(), pid)) {
            return send_error(fd, "invalid process.tree arguments",
                              LIBLIUI_RESULT_INVALID_ARGUMENT);
        }
        result = libliui::native::process_tree_json(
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
    if (!files.authenticated) {
        return send_error(fd, "token authorization required",
                          LIBLIUI_RESULT_UNSUPPORTED);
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
        return;
    }
    std::string buffer;
    std::string line;
    RemoteFileSet files;
    for (;;) {
        const ReadStatus status = read_line(fd, buffer, line);
        if (status == ReadStatus::eof ||
            status == ReadStatus::stopped) {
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
            if (!handle_request(fd, files, request)) {
                break;
            }
        } catch (...) {
            if (!send_error(fd, "internal service error",
                            LIBLIUI_RESULT_INTERNAL)) {
                break;
            }
        }
    }
    stop_sessions_owned_by(fd);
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
                (void)send_error(client, "too many unixd clients",
                                 LIBLIUI_RESULT_PLATFORM);
                (void)::close(client);
                continue;
            }
        std::unique_ptr<ClientThread> worker;
        try {
            worker = std::make_unique<ClientThread>();
            worker->fd = client;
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
                    serve_client(entry->fd);
                } catch (...) {
                }
                {
                    std::lock_guard lock(entry->fd_mutex);
                    entry->fd_closed = true;
                    if (entry->fd >= 0) {
                        (void)::close(entry->fd);
                        entry->fd = -1;
                    }
                }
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
