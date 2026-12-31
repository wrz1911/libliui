#include "app_remote_client.hpp"

#include "app_common.hpp"

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include <fcntl.h>
#include <poll.h>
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

} // namespace jing::app
