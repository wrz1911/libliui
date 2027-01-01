#include "app_remote_client.hpp"

#include "app_common.hpp"
#include "session_store.hpp"
#include "core/base64.hpp"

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
        const pid_t pid = ::fork();
        if (pid < 0) {
            error = std::string("fork 失败：") + std::strerror(errno);
            (void)::close(to_child[0]);
            (void)::close(to_child[1]);
            (void)::close(from_child[0]);
            (void)::close(from_child[1]);
            return false;
        }
        if (pid == 0) {
            (void)::dup2(to_child[0], STDIN_FILENO);
            (void)::dup2(from_child[1], STDOUT_FILENO);
            (void)::close(to_child[0]);
            (void)::close(to_child[1]);
            (void)::close(from_child[0]);
            (void)::close(from_child[1]);
            std::vector<char *> raw;
            raw.reserve(argv.size() + 1);
            for (const std::string &item : argv) {
                raw.push_back(const_cast<char *>(item.c_str()));
            }
            raw.push_back(nullptr);
            ::execvp(raw[0], raw.data());
            ::_exit(127);
        }
        (void)::close(to_child[0]);
        (void)::close(from_child[1]);
        pid_ = pid;
        write_fd_ = to_child[1];
        read_fd_ = from_child[0];
        stopping_.store(false);
        reader_ = std::thread([this] { reader_loop(); });
        return true;
    }

void RemoteSessionLink::stop() {
        if (pid_ <= 0) {
            return;
        }
        stopping_.store(true);
        if (write_fd_ >= 0) {
            (void)::close(write_fd_);
            write_fd_ = -1;
        }
        if (pid_ > 0) {
            ::kill(pid_, SIGTERM);
        }
        if (reader_.joinable()) {
            reader_.join();
        }
        if (read_fd_ >= 0) {
            (void)::close(read_fd_);
            read_fd_ = -1;
        }
        int status = 0;
        (void)::waitpid(pid_, &status, 0);
        pid_ = -1;
        pending_cv_.notify_all();
    }

bool RemoteSessionLink::send(const nlohmann::json &command) {
        if (write_fd_ < 0) {
            return false;
        }
        const std::string line = command.dump(
            -1, ' ', false,
            nlohmann::json::error_handler_t::replace) + "\n";
        std::lock_guard lock(write_mutex_);
        if (write_fd_ < 0) {
            return false;
        }
        std::size_t written = 0;
        while (written < line.size()) {
            // 僵死的 ssh 连接 / 满的管道不能让窗口主线程阻塞在 write 上：
            // 先 poll(POLLOUT, 5s) 等可写，再按 <= PIPE_BUF（4096）分块写
            // （POLLOUT 之后的这种小块写不会阻塞）。
            pollfd pfd{};
            pfd.fd = write_fd_;
            pfd.events = POLLOUT;
            const int ready = ::poll(&pfd, 1, kSendTimeoutMs);
            if (ready == 0) {
                report_link_closed();
                return false;
            }
            if (ready < 0) {
                if (errno == EINTR) {
                    continue;
                }
                report_link_closed();
                return false;
            }
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                report_link_closed();
                return false;
            }
            const std::size_t chunk = std::min<std::size_t>(
                line.size() - written, 4096);
            const ssize_t n =
                ::write(write_fd_, line.data() + written, chunk);
            if (n <= 0) {
                if (n < 0 && errno == EINTR) {
                    continue;
                }
                report_link_closed();
                return false;
            }
            written += static_cast<std::size_t>(n);
        }
        return true;
    }

std::optional<nlohmann::json> RemoteSessionLink::request(nlohmann::json command, int timeout_ms) {
        if (write_fd_ < 0) {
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
            [&] { return responses_.contains(id) || read_fd_ < 0; });
        if (!ready || !responses_.contains(id)) {
            return std::nullopt;
        }
        nlohmann::json value = std::move(responses_[id]);
        responses_.erase(id);
        return value;
    }

long long RemoteSessionLink::send_async(nlohmann::json command) {
        if (write_fd_ < 0) {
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
        FILE *stream = ::fdopen(read_fd_, "r");
        if (stream == nullptr) {
            return;
        }
        char *buffer = nullptr;
        std::size_t capacity = 0;
        ssize_t length = 0;
        while ((length = ::getline(&buffer, &capacity, stream)) > 0) {
            if (length > 0 && buffer[length - 1] == '\n') {
                buffer[--length] = '\0';
            }
            if (length == 0) {
                continue;
            }
            nlohmann::json value;
            try {
                value = nlohmann::json::parse(buffer, buffer + length);
            } catch (...) {
                continue;
            }
            if (!value.is_object()) {
                continue;
            }
            const std::string type = value.value("type", "");
            if (type == rpcmsg::kTypeResponse) {
                bool forward = false;
                {
                    std::lock_guard lock(pending_mutex_);
                    const auto id_it = value.find("id");
                    if (id_it != value.end() &&
                        id_it->is_number_integer()) {
                        const long long response_id =
                            id_it->get<long long>();
                        if (async_ids_.erase(response_id) > 0) {
                            forward = true;
                        } else {
                            responses_[response_id] = std::move(value);
                        }
                    }
                }
                if (forward) {
                    if (callback_) {
                        callback_(std::move(value));
                    }
                    continue;
                }
                pending_cv_.notify_all();
                continue;
            }
            if (callback_) {
                callback_(std::move(value));
            }
        }
        ::free(buffer);
        ::fclose(stream);
        read_fd_ = -1;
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
        const pid_t pid = ::fork();
        if (pid < 0) {
            return "不能启动 ssh 隧道";
        }
        if (pid == 0) {
            const std::string forward =
                host.socket + ":" + host.remote_socket;
            ::execlp("ssh", "ssh", "-N", "-o",
                     "ExitOnForwardFailure=yes", "-o", "BatchMode=yes",
                     "-L", forward.c_str(), host.ssh.c_str(),
                     static_cast<char *>(nullptr));
            ::_exit(127);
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
                std::chrono::milliseconds(100));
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
