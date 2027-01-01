#include "landlock_sandbox.hpp"

#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <linux/landlock.h>
#include <poll.h>
#include <pwd.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <thread>
#include <filesystem>
#include <vector>

#ifndef SYS_landlock_create_ruleset
#define SYS_landlock_create_ruleset 444
#endif
#ifndef SYS_landlock_add_rule
#define SYS_landlock_add_rule 445
#endif
#ifndef SYS_landlock_restrict_self
#define SYS_landlock_restrict_self 446
#endif

namespace jing {
namespace {

constexpr std::uint64_t kReadExecRights =
    LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_READ_DIR |
    LANDLOCK_ACCESS_FS_EXECUTE;

constexpr std::uint64_t kWriteRights =
    LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_TRUNCATE |
    LANDLOCK_ACCESS_FS_REMOVE_DIR | LANDLOCK_ACCESS_FS_REMOVE_FILE |
    LANDLOCK_ACCESS_FS_MAKE_CHAR | LANDLOCK_ACCESS_FS_MAKE_DIR |
    LANDLOCK_ACCESS_FS_MAKE_REG | LANDLOCK_ACCESS_FS_MAKE_SOCK |
    LANDLOCK_ACCESS_FS_MAKE_FIFO | LANDLOCK_ACCESS_FS_MAKE_BLOCK |
    LANDLOCK_ACCESS_FS_MAKE_SYM | LANDLOCK_ACCESS_FS_REFER;

bool add_path_rule_fd(int ruleset_fd, const char *path,
                      std::uint64_t allowed_access,
                      std::uint64_t handled_access, std::string &error) {
    const int parent_fd = ::open(path, O_PATH | O_CLOEXEC);
    if (parent_fd < 0) {
        error = std::string("Landlock 无法打开规则路径: ") + path +
                " (" + std::strerror(errno) + ")";
        return false;
    }
    struct landlock_path_beneath_attr pb {};
    pb.allowed_access = allowed_access & handled_access;
    pb.parent_fd = parent_fd;
    const long r = ::syscall(SYS_landlock_add_rule, ruleset_fd,
                             LANDLOCK_RULE_PATH_BENEATH, &pb, 0u);
    const int saved_errno = errno;
    ::close(parent_fd);
    if (r != 0) {
        error = std::string("Landlock 添加规则失败 (") + path + "): " +
                std::strerror(saved_errno);
        return false;
    }
    return true;
}

void close_if_valid(int &fd) {
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

void terminate_group(pid_t pid) noexcept {
    if (pid <= 0) return;
    ::kill(-pid, SIGTERM);
    ::kill(pid, SIGTERM);
}

void kill_group_hard(pid_t pid) noexcept {
    if (pid <= 0) return;
    ::kill(-pid, SIGKILL);
    ::kill(pid, SIGKILL);
}

} // namespace

int landlock_abi_version() {
    static const int cached_abi = []() -> int {
        const long r = ::syscall(SYS_landlock_create_ruleset, nullptr,
                                 static_cast<std::size_t>(0),
                                 static_cast<unsigned int>(
                                     LANDLOCK_CREATE_RULESET_VERSION));
        return r > 0 ? static_cast<int>(r) : 0;
    }();
    return cached_abi;
}

bool landlock_sandbox_supported() {
    // 要求 ABI >= 3：ABI < 3 不支持 TRUNCATE 权限，存在 O_RDONLY|O_TRUNC 截断绕过，不能作为只读安全边界。
    return landlock_abi_version() >= 3;
}

int prepare_landlock_ruleset(ShellSandboxMode mode,
                             std::string_view workspace_root,
                             std::string &error) {
    error.clear();
    if (mode == ShellSandboxMode::none) {
        return -1;
    }
    if (!landlock_sandbox_supported()) {
        error = "当前内核未启用 Landlock 或 ABI < 3（缺少 TRUNCATE 权限保护）";
        return -1;
    }

    // 只把 handled_access_fs 作为有效载荷大小传入（8 字节），避免旧内核因未知扩展字段返回 E2BIG。
    struct landlock_ruleset_attr attr {};
    attr.handled_access_fs = kReadExecRights | kWriteRights;
    const int ruleset_fd = static_cast<int>(::syscall(
        SYS_landlock_create_ruleset, &attr,
        sizeof(attr.handled_access_fs), 0u));
    if (ruleset_fd < 0) {
        error = std::string("Landlock create_ruleset 失败: ") +
                std::strerror(errno);
        return -1;
    }

    bool ok = add_path_rule_fd(ruleset_fd, "/", kReadExecRights,
                               attr.handled_access_fs, error);
    // /dev/null 与 /dev/zero 单独给写权限：保证命令重定向 > /dev/null、2>/dev/null 不被拒；
    // 同一 policy layer 内路径上规则取并集（内核官方语义），根目录只读不阻塞这两个设备文件写。
    if (ok) {
        ok = add_path_rule_fd(ruleset_fd, "/dev/null",
                              LANDLOCK_ACCESS_FS_WRITE_FILE,
                              attr.handled_access_fs, error);
    }
    if (ok) {
        ok = add_path_rule_fd(ruleset_fd, "/dev/zero",
                              LANDLOCK_ACCESS_FS_WRITE_FILE,
                              attr.handled_access_fs, error);
    }
    if (ok && mode == ShellSandboxMode::workspace_write) {
        std::string ws_str(workspace_root);
        if (ws_str.empty()) {
            std::error_code ec;
            ws_str = std::filesystem::current_path(ec).string();
        }
        if (ws_str.empty()) {
            error = "工作区写沙箱缺少有效工作目录路径";
            ok = false;
        } else {
            const std::string &ws_path = ws_str;
            ok = add_path_rule_fd(ruleset_fd, ws_path.c_str(),
                                  kReadExecRights | kWriteRights,
                                  attr.handled_access_fs, error);
        }
    }
    if (!ok) {
        ::close(ruleset_fd);
        return -1;
    }
    return ruleset_fd;
}

bool enforce_landlock_fd_in_child(int ruleset_fd) noexcept {
    if (ruleset_fd < 0) {
        return false;
    }
    // 子进程内仅调用纯 syscall（不分配内存），无多线程 fork 锁风险。
    if (::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) {
        ::close(ruleset_fd);
        return false;
    }
    const long r = ::syscall(SYS_landlock_restrict_self, ruleset_fd, 0u);
    ::close(ruleset_fd);
    return r == 0;
}

std::expected<libliui::native::RunResult, std::string> run_shell_sandboxed(
    std::string_view command, std::uint32_t timeout_ms,
    ShellSandboxMode mode, std::string_view workspace_root,
    const libliui::native::StreamCallback &stream,
    const libliui::native::ContinueCallback &continue_run,
    const libliui::native::StartedCallback &started,
    std::string_view working_directory) {
    if (command.empty()) {
        return std::unexpected(std::string("shell 命令为空"));
    }

    // 父进程预先完成所有内存分配（ruleset fd、argv、环境数组），子进程 fork 后零 malloc。
    std::string ruleset_err;
    const int ruleset_fd =
        prepare_landlock_ruleset(mode, workspace_root, ruleset_err);
    if (ruleset_fd < 0) {
        return std::unexpected(ruleset_err.empty()
                                   ? std::string("创建 Landlock 沙箱失败")
                                   : ruleset_err);
    }

    // 沙箱内执行命令同样固定优先 bash、检测不到 bash 回退 /bin/sh（不取登录 fish）。
    std::string shell_path;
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
                    shell_path = cand;
                    break;
                }
            }
            if (colon == std::string::npos) break;
            start = colon + 1;
        }
    }
    if (shell_path.empty() && ::access("/bin/bash", X_OK) == 0) {
        shell_path = "/bin/bash";
    }
    if (shell_path.empty()) {
        shell_path = "/bin/sh";
    }
    std::string shell_arg0 = shell_path;
    if (const auto slash = shell_arg0.find_last_of('/'); slash != std::string::npos) {
        shell_arg0 = shell_arg0.substr(slash + 1);
    }

    std::vector<std::string> argv_strings{shell_arg0, "-c", std::string(command)};
    std::vector<char *> argv;
    for (auto &s : argv_strings) {
        argv.push_back(s.data());
    }
    argv.push_back(nullptr);

    std::vector<std::string> env_storage;
    for (char **entry = ::environ; entry != nullptr && *entry != nullptr; ++entry) {
        const std::string_view text(*entry);
        if (text.starts_with("LIBLIUI_UNIX_TOKEN=") ||
            text.starts_with("LIBLIUI_UNIXD_TOKEN=") ||
            text.starts_with("LIBLIUI_UNIXD_TOKENS=")) {
            continue;
        }
        env_storage.emplace_back(text);
    }
    std::vector<char *> envp;
    for (auto &s : env_storage) {
        envp.push_back(s.data());
    }
    envp.push_back(nullptr);

    std::string workdir_str(working_directory);
    std::string shell_str = shell_path;

    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    if (::pipe2(out_pipe, O_CLOEXEC) != 0) {
        ::close(ruleset_fd);
        return std::unexpected(std::string("沙箱管道创建失败: ") + std::strerror(errno));
    }
    if (::pipe2(err_pipe, O_CLOEXEC) != 0) {
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        ::close(ruleset_fd);
        return std::unexpected(std::string("沙箱 stderr 管道创建失败: ") + std::strerror(errno));
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        ::close(err_pipe[0]);
        ::close(err_pipe[1]);
        ::close(ruleset_fd);
        return std::unexpected(std::string("沙箱 fork 失败: ") + std::strerror(errno));
    }

    if (pid == 0) {
        // 子进程：仅 async-signal-safe 系统调用与 execve，绝不调用 malloc/C++ 分配。
        (void)::setpgid(0, 0);
        sigset_t empty_mask;
        ::sigemptyset(&empty_mask);
        ::sigprocmask(SIG_SETMASK, &empty_mask, nullptr);
        ::signal(SIGPIPE, SIG_DFL);
        ::signal(SIGTERM, SIG_DFL);
        ::signal(SIGINT, SIG_DFL);

        const int devnull = ::open("/dev/null", O_RDONLY);
        if (devnull >= 0) {
            (void)::dup2(devnull, STDIN_FILENO);
            if (devnull > STDERR_FILENO) ::close(devnull);
        } else {
            (void)::close(STDIN_FILENO);
        }
        (void)::dup2(out_pipe[1], STDOUT_FILENO);
        (void)::dup2(err_pipe[1], STDERR_FILENO);
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        ::close(err_pipe[0]);
        ::close(err_pipe[1]);

        if (!workdir_str.empty()) {
            if (::chdir(workdir_str.c_str()) != 0) {
                static constexpr char m1[] = "[沙箱工作目录不可访问，已拒绝执行]\n";
                (void)::write(STDERR_FILENO, m1, sizeof(m1) - 1);
                _exit(126);
            }
        }

        if (!enforce_landlock_fd_in_child(ruleset_fd)) {
            static constexpr char m2[] = "[Landlock 沙箱施加失败，已拒绝执行命令]\n";
            (void)::write(STDERR_FILENO, m2, sizeof(m2) - 1);
            _exit(126);
        }

        ::execve(shell_str.c_str(), argv.data(), envp.data());
        _exit(127);
    }

    // 父进程：关闭写端，调用 started 回调挂载 cgroup，非阻塞流式收集输出并监管超时。
    ::close(out_pipe[1]);
    ::close(err_pipe[1]);
    int out_read = out_pipe[0];
    int err_read = err_pipe[0];
    (void)::fcntl(out_read, F_SETFL, ::fcntl(out_read, F_GETFL, 0) | O_NONBLOCK);
    (void)::fcntl(err_read, F_SETFL, ::fcntl(err_read, F_GETFL, 0) | O_NONBLOCK);
    if (started) {
        started(static_cast<std::int32_t>(pid));
    }

    libliui::native::RunResult result;
    result.exit_code = -1;
    constexpr std::size_t kMaxCaptureBytes = 8u * 1024u * 1024u;
    bool timed_out = false;
    bool stopped_by_callback = false;
    bool exited = false;
    int status = 0;
    bool out_eof = false;
    bool err_eof = false;
    bool term_sent = false;
    bool exit_time_recorded = false;
    auto exited_at = std::chrono::steady_clock::now();
    auto term_sent_at = std::chrono::steady_clock::now();

    const auto started_at = std::chrono::steady_clock::now();
    const bool has_timeout = timeout_ms != 0 &&
                             timeout_ms != std::numeric_limits<std::uint32_t>::max();

    const auto drain_fd = [&](int &fd, bool &eof, bool is_err,
                              std::string &sink) {
        if (fd < 0 || eof) return;
        char buf[8192];
        for (;;) {
            const ssize_t n = ::read(fd, buf, sizeof(buf));
            if (n > 0) {
                if (sink.size() < kMaxCaptureBytes) {
                    const std::size_t room = kMaxCaptureBytes - sink.size();
                    const std::size_t take =
                        static_cast<std::size_t>(n) < room ? static_cast<std::size_t>(n) : room;
                    sink.append(buf, take);
                    if (take < static_cast<std::size_t>(n)) result.truncated = true;
                } else {
                    result.truncated = true;
                }
                if (stream) {
                    if (!stream(is_err, std::string_view(buf, static_cast<std::size_t>(n)))) {
                        stopped_by_callback = true;
                    }
                }
            } else if (n == 0) {
                eof = true;
                break;
            } else {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                    break;
                }
                eof = true;
                break;
            }
        }
    };

    while (true) {
        drain_fd(out_read, out_eof, false, result.stdout_text);
        drain_fd(err_read, err_eof, true, result.stderr_text);

        if (!exited) {
            const pid_t w = ::waitpid(pid, &status, WNOHANG);
            if (w == pid) {
                exited = true;
            } else if (w < 0 && errno == ECHILD) {
                exited = true;
            }
        }

        const auto now = std::chrono::steady_clock::now();
        if (!exited) {
            if (has_timeout &&
                now - started_at >= std::chrono::milliseconds(timeout_ms)) {
                timed_out = true;
            }
            if (continue_run && !continue_run()) {
                stopped_by_callback = true;
            }
        }
        // TL-01：超时/取消即使主进程已退出也继续对进程组发信号清理残留孙进程
        if (timed_out || stopped_by_callback) {
            if (!term_sent) {
                terminate_group(pid);
                term_sent = true;
                term_sent_at = now;
            } else if (now - term_sent_at > std::chrono::milliseconds(200)) {
                kill_group_hard(pid);
            }
        }

        if (exited && !exit_time_recorded) {
            exit_time_recorded = true;
            exited_at = now;
        }
        // 子进程退出后给输出排干；150ms 后若仍持管则先杀进程组释放写端继续读 EOF，不静默强关丢尾部。
        if (exited && (!out_eof || !err_eof) &&
            now - exited_at > std::chrono::milliseconds(150)) {
            kill_group_hard(pid);
            if (now - exited_at > std::chrono::milliseconds(1500)) {
                out_eof = true;
                err_eof = true;
            }
        }
        if (exited && out_eof && err_eof) {
            break;
        }
        struct pollfd fds[2];
        int nfds = 0;
        if (!out_eof && out_read >= 0) {
            fds[nfds].fd = out_read;
            fds[nfds].events = POLLIN;
            fds[nfds].revents = 0;
            ++nfds;
        }
        if (!err_eof && err_read >= 0) {
            fds[nfds].fd = err_read;
            fds[nfds].events = POLLIN;
            fds[nfds].revents = 0;
            ++nfds;
        }
        if (nfds > 0 && !exited) {
            (void)::poll(fds, static_cast<nfds_t>(nfds), 50);
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    close_if_valid(out_read);
    close_if_valid(err_read);
    if (!exited) {
        kill_group_hard(pid);
        (void)::waitpid(pid, &status, 0);
    }

    if (WIFEXITED(status)) {
        result.exit_code = WEXITSTATUS(status);
        result.term_signal = 0;
    } else if (WIFSIGNALED(status)) {
        result.exit_code = -1;
        result.term_signal = WTERMSIG(status);
    } else {
        result.exit_code = -1;
    }
    result.timed_out = timed_out;
    return result;
}

} // namespace jing
