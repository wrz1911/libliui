#include "app_remote_client.hpp"

#include "app_common.hpp"
#include "session_store.hpp"
#include <libliui/core/base64.hpp>

#include <chrono>
#include <expected>
#include <filesystem>

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include <fcntl.h>
#include <poll.h>
#include <thread>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

namespace jing::app {

RemoteSessionLink::~RemoteSessionLink() { stop(); }

void RemoteSessionLink::set_event_callback(EventCallback callback) {
        callback_ = std::move(callback);
    }

bool RemoteSessionLink::start(const std::string &host, std::string &error) {
        if (pid_ > 0) {
            return true;
        }
        std::vector<std::string> argv;
        const std::string ssh_program = env_or("JING_REMOTE_SSH").empty()
                                            ? std::string("ssh")
                                            : env_or("JING_REMOTE_SSH");
        argv.push_back(ssh_program);
        argv.push_back("-T");
        argv.push_back(host);
        std::string remote_command = env_or("JING_REMOTE_COMMAND");
        if (remote_command.empty()) {
            remote_command = "libliui_jing --mode rpc --serve";
        }
        {
            std::size_t start = 0;
            while (start <= remote_command.size()) {
                const std::size_t space =
                    remote_command.find(' ', start);
                const std::string token = remote_command.substr(
                    start, space == std::string::npos
                               ? std::string::npos
                               : space - start);
                if (!token.empty()) {
                    argv.push_back(token);
                }
                if (space == std::string::npos) {
                    break;
                }
                start = space + 1;
            }
        }
        return spawn(argv, error);
    }

bool RemoteSessionLink::start_local(std::string &error) {
        if (pid_ > 0) {
            return true;
        }
        std::string exe = "/proc/self/exe";
        {
            std::error_code link_error;
            const auto target =
                std::filesystem::read_symlink("/proc/self/exe", link_error);
            if (!link_error && !target.empty()) {
                exe = target.string();
            }
        }
        std::vector<std::string> argv = {exe, "--mode", "rpc", "--serve"};
        return spawn(argv, error);
    }

bool RemoteSessionLink::spawn(const std::vector<std::string> &argv, std::string &error) {
        int to_child[2] = {-1, -1};
        int from_child[2] = {-1, -1};
        if (::pipe2(to_child, O_CLOEXEC) != 0 ||
            ::pipe2(from_child, O_CLOEXEC) != 0) {
            error = std::string("pipe 失败：") + std::strerror(errno);
            return false;
        }
        // R11 AG-07：改 posix_spawnp，file_actions 仅 dup2（其余管道 fd 均 O_CLOEXEC 随 exec 自动关闭），
        // 子进程零 fork-malloc，消除多线程进程 fork 后堆分配死锁风险。
        std::vector<char *> raw;
        raw.reserve(argv.size() + 1);
        for (const std::string &item : argv) {
            raw.push_back(const_cast<char *>(item.c_str()));
        }
        raw.push_back(nullptr);
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_adddup2(&actions, to_child[0], STDIN_FILENO);
        posix_spawn_file_actions_adddup2(&actions, from_child[1], STDOUT_FILENO);
        posix_spawnattr_t attr;
        posix_spawnattr_init(&attr);
        pid_t pid = -1;
        const int rc = posix_spawnp(&pid, raw[0], &actions, &attr, raw.data(), environ);
        posix_spawn_file_actions_destroy(&actions);
        posix_spawnattr_destroy(&attr);
        if (rc != 0 || pid <= 0) {
            error = std::string("posix_spawn 失败：") + std::strerror(rc != 0 ? rc : errno);
            (void)::close(to_child[0]);
            (void)::close(to_child[1]);
            (void)::close(from_child[0]);
            (void)::close(from_child[1]);
            return false;
        }
        (void)::close(to_child[0]);
        (void)::close(from_child[1]);
        pid_ = pid;
        write_fd_.store(to_child[1]);
        read_fd_.store(from_child[0]);
        stopping_.store(false);
        closed_reported_.store(false);
        read_eof_.store(false);
        {
            std::lock_guard<std::mutex> lk(write_queue_mu_);
            write_queue_.clear();
            writer_stop_ = false;
        }
        writer_ = std::thread([this] { writer_loop(); });
        reader_ = std::thread([this] { reader_loop(); });
        return true;
    }

void RemoteSessionLink::stop() {
        if (pid_ <= 0 && !writer_.joinable() && !reader_.joinable()) {
            return;
        }
        stopping_.store(true);
        {
            std::lock_guard<std::mutex> lk(write_queue_mu_);
            writer_stop_ = true;
        }
        write_cv_.notify_all();
        pending_cv_.notify_all();
        // 关闭子进程 stdin 写端发送 EOF，让对端自然收尾。
        const int wfd = write_fd_.exchange(-1);
        if (wfd >= 0) {
            (void)::close(wfd);
        }
        if (writer_.joinable()) {
            writer_.join(); // writer 循环每轮 poll <=200ms 且查 stopping_，保证限时退出
        }
        if (pid_ > 0) {
            ::kill(pid_, SIGTERM);
            int status = 0;
            bool reaped = false;
            for (int attempt = 0; attempt < 25; ++attempt) { // 最多 500ms 优雅窗口
                if (::waitpid(pid_, &status, WNOHANG) == pid_) {
                    reaped = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            if (!reaped) {
                ::kill(pid_, SIGKILL); // 超时 SIGKILL 强杀
                (void)::waitpid(pid_, &status, 0);
            }
        }
        if (reader_.joinable()) {
            reader_.join(); // reader 为 poll(100ms)+stopping_ 循环，必在 ~100ms 内退出
        }
        const int rfd = read_fd_.exchange(-1);
        if (rfd >= 0) {
            (void)::close(rfd);
        }
        pid_ = -1;
        pending_cv_.notify_all();
    }

bool RemoteSessionLink::enqueue_line(std::string line) {
        std::lock_guard<std::mutex> lk(write_queue_mu_);
        if (writer_stop_ || stopping_.load() || write_fd_.load() < 0) {
            return false;
        }
        if (write_queue_.size() >= 4096) {
            return false; // 防无限内存积压保护
        }
        write_queue_.push_back(std::move(line));
        write_cv_.notify_one();
        return true;
    }

void RemoteSessionLink::writer_loop() {
        for (;;) {
            std::string line;
            {
                std::unique_lock<std::mutex> lk(write_queue_mu_);
                write_cv_.wait(lk, [&] { return writer_stop_ || !write_queue_.empty(); });
                if (writer_stop_ || write_queue_.empty()) {
                    if (writer_stop_) return;
                    continue;
                }
                line = std::move(write_queue_.front());
            }
            // 网络 IO 只在专用 writer 线程执行，绝不占用 UI 或调用线程。
            std::size_t written = 0;
            bool failed = false;
            while (written < line.size() && !stopping_.load()) {
                const int fd = write_fd_.load();
                if (fd < 0) { failed = true; break; }
                pollfd pfd{};
                pfd.fd = fd;
                pfd.events = POLLOUT;
                const int ready = ::poll(&pfd, 1, 200); // 200ms 短 tick 及时响应 stop
                if (ready == 0) {
                    continue; // 短轮询后继续等（累计超时由对端 EOF 或 stop 兜底）
                }
                if (ready < 0) {
                    if (errno == EINTR) continue;
                    failed = true;
                    break;
                }
                if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                    failed = true;
                    break;
                }
                const std::size_t chunk = std::min<std::size_t>(line.size() - written, 4096);
                const ssize_t n = ::write(fd, line.data() + written, chunk);
                if (n <= 0) {
                    if (n < 0 && errno == EINTR) continue;
                    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) continue;
                    failed = true;
                    break;
                }
                written += static_cast<std::size_t>(n);
            }
            {
                std::lock_guard<std::mutex> lk(write_queue_mu_);
                if (!write_queue_.empty()) write_queue_.pop_front();
            }
            if (failed) {
                report_link_closed();
                // 管道写已断：继续消费清空剩余队列避免 writer 死循环退出后积压
            }
        }
    }

bool RemoteSessionLink::send(const nlohmann::json &command) {
        const std::string line = command.dump(
            -1, ' ', false,
            nlohmann::json::error_handler_t::replace) + "\n";
        return enqueue_line(std::move(line)); // 仅入队立即返回
    }

std::optional<nlohmann::json> RemoteSessionLink::request(nlohmann::json command, int timeout_ms) {
        if (write_fd_.load() < 0 || read_eof_.load()) {
            return std::nullopt;
        }
        const long long id = ++request_id_;
        command["id"] = id;
        if (!send(command)) {
            return std::nullopt;
        }
        std::unique_lock lock(pending_mutex_);
        const bool ready = pending_cv_.wait_for(
            lock, std::chrono::milliseconds(timeout_ms),
            [&] { return responses_.contains(id) || read_eof_.load() || stopping_.load(); });
        if (!ready || !responses_.contains(id)) {
            return std::nullopt;
        }
        nlohmann::json value = std::move(responses_[id]);
        responses_.erase(id);
        return value;
    }

long long RemoteSessionLink::send_async(nlohmann::json command) {
        if (write_fd_.load() < 0 || read_eof_.load()) {
            return 0;
        }
        const long long id = ++request_id_;
        command["id"] = id;
        {
            std::lock_guard lock(pending_mutex_);
            async_ids_.insert(id);
        }
        if (!send(command)) {
            std::lock_guard lock(pending_mutex_);
            async_ids_.erase(id);
            return 0;
        }
        return id;
    }

void RemoteSessionLink::reader_loop() {
        // R11：改用 poll(100ms)+非阻塞 read 切行，避免子进程死后孙进程持有 stdout 导致 getline 永久阻塞。
        std::string acc;
        char buf[16384];
        const auto dispatch_text = [this](const char *data, std::size_t len) {
            if (len == 0) return;
            nlohmann::json value;
            try {
                value = nlohmann::json::parse(data, data + len);
            } catch (...) {
                return;
            }
            if (!value.is_object()) return;
            const std::string type = value.value("type", "");
            if (type == rpcmsg::kTypeResponse) {
                bool forward = false;
                {
                    std::lock_guard lock(pending_mutex_);
                    const auto id_it = value.find("id");
                    if (id_it != value.end() && id_it->is_number_integer()) {
                        const long long response_id = id_it->get<long long>();
                        if (async_ids_.erase(response_id) > 0) {
                            forward = true;
                        } else {
                            responses_[response_id] = std::move(value);
                        }
                    }
                }
                if (forward) {
                    if (callback_) callback_(std::move(value));
                } else {
                    pending_cv_.notify_all();
                }
                return;
            }
            if (callback_) callback_(std::move(value));
        };

        for (;;) {
            if (stopping_.load()) break;
            const int fd = read_fd_.load();
            if (fd < 0) break;
            pollfd pfd{};
            pfd.fd = fd;
            pfd.events = POLLIN;
            const int pr = ::poll(&pfd, 1, 100);
            if (pr < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (pr == 0) continue;
            if (pfd.revents & (POLLIN | POLLHUP | POLLERR)) {
                const ssize_t n = ::read(fd, buf, sizeof(buf));
                if (n > 0) {
                    acc.append(buf, static_cast<std::size_t>(n));
                    std::size_t pos = 0;
                    for (;;) {
                        const std::size_t nl = acc.find('\n', pos);
                        if (nl == std::string::npos) break;
                        std::size_t len = nl - pos;
                        if (len > 0 && acc[pos + len - 1] == '\r') --len;
                        dispatch_text(acc.data() + pos, len);
                        pos = nl + 1;
                    }
                    if (pos > 0) acc.erase(0, pos);
                } else if (n == 0) {
                    break; // EOF
                } else if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) {
                    break;
                }
            }
            if (pfd.revents & POLLNVAL) break;
        }
        read_eof_.store(true);
        pending_cv_.notify_all();
        report_link_closed();
    }

void RemoteSessionLink::report_link_closed() {
        if (stopping_.load() || closed_reported_.exchange(true)) {
            return;
        }
        if (callback_) {
            nlohmann::json closed = rpcmsg::encode_link_closed();
            callback_(std::move(closed));
        }
    }

SshTunnel::~SshTunnel() {
    stop();
}

std::string SshTunnel::ensure(const RemoteHostConfig &host) {
        if (host.ssh.empty()) {
            return {};
        }
        if (host.socket.empty() || host.remote_socket.empty()) {
            return "host " + host.name +
                   " 配置了 ssh，需要 socket 与 remote_socket";
        }
        // Already reachable (a user-managed forward or a previous tunnel).
        if (probe(host.socket)) {
            return {};
        }
        // ssh -L fails if the forward socket's directory is missing (e.g.
        // $XDG_RUNTIME_DIR/libliui on a fresh boot); create it first.
        {
            std::error_code dir_error;
            const auto parent =
                std::filesystem::path(host.socket).parent_path();
            if (!parent.empty()) {
                std::filesystem::create_directories(parent, dir_error);
            }
        }
        // A previous tunnel's socket file can outlive its ssh process; ssh
        // refuses to bind over an existing path, so remove the stale node
        // (the probe above already proved nothing is listening).
        (void)::unlink(host.socket.c_str());
        socket_path_ = host.socket;
        std::string forward = host.socket + ":" + host.remote_socket;
        char *c_argv[] = {
            const_cast<char *>("ssh"), const_cast<char *>("-N"),
            const_cast<char *>("-o"), const_cast<char *>("ExitOnForwardFailure=yes"),
            const_cast<char *>("-o"), const_cast<char *>("BatchMode=yes"),
            const_cast<char *>("-L"), forward.data(),
            const_cast<char *>(host.ssh.c_str()), nullptr};
        pid_t pid = -1;
        const int src = posix_spawnp(&pid, "ssh", nullptr, nullptr, c_argv, environ);
        if (src != 0 || pid <= 0) {
            return "不能启动 ssh 隧道（posix_spawn）";
        }
        pid_ = pid;
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::seconds(10);
        for (;;) {
            int status = 0;
            const pid_t reaped = ::waitpid(pid_, &status, WNOHANG);
            if (reaped == pid_) {
                pid_ = -1;
                const int code =
                    WIFEXITED(status) ? WEXITSTATUS(status) : -1;
                return "ssh 隧道退出（code " + std::to_string(code) +
                       "）：" + host.ssh;
            }
            if (probe(host.socket)) {
                return {};
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                stop();
                return "ssh 隧道 10 秒内未就绪：" + host.socket;
            }
            std::this_thread::sleep_for(
                std::chrono::milliseconds(25));
        }
    }

void SshTunnel::stop() {
        if (pid_ <= 0) {
            return;
        }
        ::kill(pid_, SIGTERM);
        int status = 0;
        for (int attempt = 0; attempt < 50; ++attempt) {
            if (::waitpid(pid_, &status, WNOHANG) == pid_) {
                pid_ = -1;
                break;
            }
            std::this_thread::sleep_for(
                std::chrono::milliseconds(20));
        }
        if (pid_ > 0) {
            ::kill(pid_, SIGKILL);
            (void)::waitpid(pid_, &status, 0);
            pid_ = -1;
        }
        if (!socket_path_.empty()) {
            (void)::unlink(socket_path_.c_str());
            socket_path_.clear();
        }
    }

bool SshTunnel::probe(const std::string &socket) {
        auto connected =
            libliui::native::ServiceClient::connect(socket);
        if (connected) (void)connected->set_timeout_ms(1500);
        return connected.has_value();
    }

namespace {

struct RemoteBinReply {
    nlohmann::json result;
    std::string payload;
};

std::expected<RemoteBinReply, std::string> remote_call_bin(
    libliui_unix_client *raw, const nlohmann::json &req,
    std::string_view payload = {}) {
    const std::string js = req.dump();
    char *out_json = nullptr;
    std::uint32_t out_json_len = 0;
    uint8_t *out_bytes = nullptr;
    std::uint32_t out_bytes_len = 0;
    errno = 0;
    const libliui_result rc = libliui_unix_client_request_binary(
        raw, js.data(), static_cast<std::uint32_t>(js.size()),
        reinterpret_cast<const uint8_t *>(payload.data()),
        static_cast<std::uint32_t>(payload.size()),
        &out_json, &out_json_len, &out_bytes, &out_bytes_len);
    const int saved_errno = errno;
    if (rc != LIBLIUI_RESULT_OK) {
        if (out_json) libliui_unix_text_destroy(out_json);
        if (out_bytes) libliui_unix_text_destroy(reinterpret_cast<char *>(out_bytes));
        errno = saved_errno;
        const std::string msg = saved_errno == ETIMEDOUT
            ? std::string("request timed out")
            : std::string(libliui_unix_result_message(rc));
        // 用 errno/code 编码可重试性：ETIMEDOUT 或 PLATFORM 视为传输类错误
        std::string full = msg;
        if (rc == LIBLIUI_RESULT_PLATFORM || saved_errno == ETIMEDOUT) {
            full = "TRANSPORT:" + full;
        }
        return std::unexpected(full);
    }
    RemoteBinReply out;
    try {
        std::string_view jv(out_json ? out_json : "", out_json_len);
        out.result = nlohmann::json::parse(jv);
        out.payload.assign(out_bytes ? reinterpret_cast<const char *>(out_bytes) : "",
                           static_cast<std::size_t>(out_bytes_len));
    } catch (...) {
        if (out_json) libliui_unix_text_destroy(out_json);
        if (out_bytes) libliui_unix_text_destroy(reinterpret_cast<char *>(out_bytes));
        return std::unexpected(std::string("invalid unixd binary JSON response"));
    }
    if (out_json) libliui_unix_text_destroy(out_json);
    if (out_bytes) libliui_unix_text_destroy(reinterpret_cast<char *>(out_bytes));
    return out;
}

} // namespace

jing::ShellRunner make_remote_shell_runner(std::string unix_socket) {
    return [unix_socket = std::move(unix_socket)](
               const jing::ShellRequest &request,
               jing::ShellStream stream,
               jing::ShellContinue continue_run,
               jing::ShellControl &control)
        -> std::expected<libliui::native::RunResult, std::string> {

        // UX-04：会话在 unixd 脱离 socket 并享 60s grace；客户端断线/超时后凭
        // job_id + resume_token + offset 自动重连续拉，输出游标幂等推进零丢失。
        auto connected = libliui::native::ServiceClient::connect(unix_socket);
        if (!connected) {
            return std::unexpected("unixd connect failed: " +
                                   std::string(connected.error().message));
        }
        auto client_sp = std::make_shared<libliui::native::ServiceClient>(std::move(*connected));
        (void)client_sp->set_timeout_ms(15000);

        nlohmann::json start;
        start["op"] = "shell.start";
        start["command"] = request.command;
        start["timeout_ms"] = request.timeout_ms;
        start["stdin"] = request.stdin;
        start["tty"] = request.tty;
        start["rows"] = request.rows;
        start["cols"] = request.cols;
        auto started = remote_call_bin(client_sp->native_handle(), start);
        if (!started) {
            return std::unexpected("unixd shell.start failed: " + started.error());
        }
        std::string job_id = started->result.value("job_id", std::string());
        std::string resume_token = started->result.value("resume_token", std::string());
        if (job_id.empty() || resume_token.empty()) {
            return std::unexpected("unixd shell.start returned no job_id or resume_token");
        }

        // input / signal / stop 直接共享同一多路复用连接并发发送（带 resume_token 属主凭证），无需第二条连接。
        control.input =
            [client_sp, job_id, resume_token](std::string_view data, bool eof)
                -> std::expected<void, std::string> {
            nlohmann::json input;
            input["op"] = "shell.input";
            input["job_id"] = job_id;
            input["resume_token"] = resume_token;
            input["eof"] = eof;
            auto res = remote_call_bin(client_sp->native_handle(), input, data);
            if (!res) return std::unexpected(res.error());
            return {};
        };
        control.signal =
            [client_sp, job_id, resume_token](std::string_view sig)
                -> std::expected<void, std::string> {
            nlohmann::json req;
            req["op"] = "shell.signal";
            req["job_id"] = job_id;
            req["resume_token"] = resume_token;
            req["signal"] = std::string(sig);
            auto res = remote_call_bin(client_sp->native_handle(), req);
            if (!res) return std::unexpected(res.error());
            return {};
        };

        auto send_stop = [&]() {
            nlohmann::json stop;
            stop["op"] = "shell.stop";
            stop["job_id"] = job_id;
            stop["resume_token"] = resume_token;
            (void)remote_call_bin(client_sp->native_handle(), stop);
        };

        std::uint64_t offset = 1;
        bool stop_sent = false;
        bool pid_reported = false;
        const std::uint64_t resume_grace_ms = [] {
            const char *env = std::getenv("JING_REMOTE_RESUME_GRACE_MS");
            if (env != nullptr && *env != '\0') {
                unsigned long v = std::strtoul(env, nullptr, 10);
                if (v >= 1000 && v <= 600000) return static_cast<std::uint64_t>(v);
            }
            return static_cast<std::uint64_t>(60000);
        }();

        for (;;) {
            if (!continue_run() && !stop_sent) {
                send_stop();
                stop_sent = true;
            }
            nlohmann::json poll;
            poll["op"] = "shell.poll";
            poll["job_id"] = job_id;
            poll["resume_token"] = resume_token;
            poll["offset"] = offset;
            poll["wait_ms"] = 200;
            poll["max_events"] = 200;

            auto polled = remote_call_bin(client_sp->native_handle(), poll);
            if (!polled) {
                const std::string err = polled.error();
                const bool transport_err = err.rfind("TRANSPORT:", 0) == 0;
                if (!transport_err) {
                    return std::unexpected("unixd shell.poll failed: " + err);
                }
                // 传输/超时错误：在 grace 内持续重连续传，不因 SSH 瞬断杀死或丢失远端任务。
                const auto grace_deadline = std::chrono::steady_clock::now() +
                                            std::chrono::milliseconds(resume_grace_ms);
                bool recovered = false;
                while (std::chrono::steady_clock::now() < grace_deadline) {
                    if (!continue_run() && !stop_sent) {
                        // 用户已取消：尽力重连后停止任务
                        if (client_sp->reconnect().has_value()) {
                            send_stop();
                            stop_sent = true;
                            recovered = true;
                            break;
                        }
                    }
                    const auto rr = client_sp->reconnect();
                    if (rr.has_value()) {
                        recovered = true;
                        break;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                }
                if (!recovered) {
                    return std::unexpected(
                        "unixd shell.poll reconnect timed out during resume grace: " + err);
                }
                continue;
            }

            const auto &response = polled->result;
            if (!pid_reported && response.contains("pid") &&
                response["pid"].is_number_integer()) {
                const auto remote_pid = response["pid"].get<std::int64_t>();
                if (remote_pid > 0) {
                    pid_reported = true;
                    if (control.started) {
                        control.started(static_cast<std::int32_t>(remote_pid));
                    }
                }
            }
            bool stream_failed = false;
            std::string stream_error;
            for (const auto &event :
                 response.value("events", nlohmann::json::array())) {
                if (!event.is_object() || event.value("event", "") != "shell.output") {
                    continue;
                }
                const std::size_t pos = event.value("offset", static_cast<std::size_t>(0));
                const std::size_t len = event.value("length", static_cast<std::size_t>(0));
                if (pos + len > polled->payload.size()) {
                    stream_failed = true;
                    stream_error = "unixd shell.poll event offset out of bounds";
                    break;
                }
                const bool is_err = event.value("stream", std::string("stdout")) == "stderr";
                if (len > 0) {
                    std::string_view view(polled->payload.data() + pos, len);
                    if (!stream(is_err, view)) {
                        if (!stop_sent) {
                            send_stop();
                            stop_sent = true;
                        }
                    }
                }
            }
            if (stream_failed) {
                return std::unexpected(stream_error);
            }
            // 成功处理本批事件后才推进游标：任何中途断连重发同一 offset 都幂等不丢不重。
            offset = response.value("next_offset", offset);

            if (response.contains("error") && response["error"].is_string() &&
                !response["error"].get<std::string>().empty()) {
                return std::unexpected(
                    "unixd shell.poll error: " + response["error"].get<std::string>());
            }
            if (!response.value("finished", false)) {
                continue;
            }
            if (!response.contains("result") || !response["result"].is_object()) {
                return std::unexpected("unixd shell.poll finished without a result");
            }
            const auto &final = response["result"];
            libliui::native::RunResult result;
            result.exit_code = final.value("exit_code", -1);
            result.term_signal = final.value("term_signal", 0);
            result.timed_out = final.value("timed_out", false);
            result.truncated = final.value("truncated", false);
            const std::size_t so_pos = final.value("stdout_offset", static_cast<std::size_t>(0));
            const std::size_t se_pos = final.value("stderr_offset", static_cast<std::size_t>(0));
            const std::size_t so_len = final.value("stdout_length", static_cast<std::size_t>(0));
            const std::size_t se_len = final.value("stderr_length", static_cast<std::size_t>(0));
            if (so_pos + so_len > polled->payload.size() ||
                se_pos + se_len > polled->payload.size()) {
                return std::unexpected("unixd shell final result payload out of bounds");
            }
            result.stdout_text.assign(polled->payload.data() + so_pos, so_len);
            result.stderr_text.assign(polled->payload.data() + se_pos, se_len);
            return result;
        }
    };
}

jing::ExecHostInfo resolve_exec_host(
    const std::optional<libliui::native::ServiceClient> &unix_client) {
    jing::ExecHostInfo host;
    host.kind = "local";
    host.id = jing::local_machine_id();
    host.hostname = jing::local_hostname();
    host.boot_id = jing::local_boot_id();
    if (!unix_client) {
        return host;
    }
    host.kind = "remote";
    // 0.2 不再重复发 0.1 hello，使用轻量 host.info 获取远端机器归因信息。
    nlohmann::json info{{"op", "host.info"}};
    const auto response = unix_client->request_json(info.dump());
    if (!response) {
        return host;
    }
    try {
        const nlohmann::json parsed = nlohmann::json::parse(*response);
        host.id = parsed.value("host_id", std::string());
        host.hostname = parsed.value("hostname", std::string());
        host.boot_id = parsed.value("boot_id", std::string());
    } catch (...) {
    }
    return host;
}

} // namespace jing::app
