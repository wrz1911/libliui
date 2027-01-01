#include "backup.hpp"
#include "file_locks.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace jing {
namespace {

constexpr std::size_t max_process_output_bytes = 16u * 1024u * 1024u;

std::mutex &git_backup_mutex() {
    static std::mutex mutex;
    return mutex;
}

std::string trim_git_output(std::string value) {
    while (!value.empty() &&
           (value.back() == '\n' || value.back() == '\r' ||
            value.back() == ' ')) {
        value.pop_back();
    }
    return value;
}

std::string process_error(std::string_view prefix,
                          const ProcessResult &result) {
    std::string message(prefix);
    if (!result.output.empty()) {
        message += ": ";
        message += result.output;
    }
    return message;
}

std::vector<std::string> git_args(const std::filesystem::path &source,
                                  const std::filesystem::path &repository,
                                  std::vector<std::string> tail) {
    std::vector<std::string> args = {
        "git", "-C", source.string(),
        "--git-dir=" + repository.string(),
        "--work-tree=" + source.string(),
    };
    args.insert(args.end(), tail.begin(), tail.end());
    return args;
}

std::expected<std::string, std::string>
head_commit(const std::filesystem::path &repository) {
    auto head = run_process({"git", "--git-dir=" + repository.string(),
                             "rev-parse", "--verify", "HEAD"});
    if (!head) {
        return std::unexpected(head.error());
    }
    if (head->exit_code != 0) {
        return std::unexpected(
            process_error("Git 没有 HEAD", *head));
    }
    return trim_git_output(head->output);
}

} // namespace

std::expected<ProcessResult, std::string>
run_process(const std::vector<std::string> &arguments,
            std::chrono::milliseconds timeout) {
    if (arguments.empty() || arguments.front().empty()) {
        return std::unexpected("进程参数为空");
    }
    std::vector<char *> argv;
    argv.reserve(arguments.size() + 1);
    for (const std::string &argument : arguments) {
        argv.push_back(const_cast<char *>(argument.c_str()));
    }
    argv.push_back(nullptr);

    int pipe_fds[2];
    if (::pipe2(pipe_fds, O_CLOEXEC) != 0) {
        return std::unexpected(
            std::string("不能创建进程管道: ") +
            std::strerror(errno));
    }
    posix_spawn_file_actions_t actions;
    if (::posix_spawn_file_actions_init(&actions) != 0) {
        ::close(pipe_fds[0]);
        ::close(pipe_fds[1]);
        return std::unexpected("不能初始化 posix_spawn");
    }
    posix_spawnattr_t attributes;
    if (::posix_spawnattr_init(&attributes) != 0) {
        ::posix_spawn_file_actions_destroy(&actions);
        ::close(pipe_fds[0]);
        ::close(pipe_fds[1]);
        return std::unexpected("不能初始化 posix_spawn 属性");
    }
    const bool actions_ok =
        ::posix_spawn_file_actions_addopen(
            &actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0) == 0 &&
        ::posix_spawn_file_actions_adddup2(
            &actions, pipe_fds[1], STDOUT_FILENO) == 0 &&
        ::posix_spawn_file_actions_adddup2(
            &actions, pipe_fds[1], STDERR_FILENO) == 0 &&
        ::posix_spawn_file_actions_addclose(
            &actions, pipe_fds[0]) == 0 &&
        ::posix_spawn_file_actions_addclose(
            &actions, pipe_fds[1]) == 0;
    const bool attributes_ok =
        ::posix_spawnattr_setflags(&attributes,
                                   POSIX_SPAWN_SETPGROUP) == 0 &&
        ::posix_spawnattr_setpgroup(&attributes, 0) == 0;
    pid_t pid = -1;
    int spawn_result = -1;
    if (actions_ok && attributes_ok) {
        spawn_result = ::posix_spawnp(
            &pid, argv.front(), &actions, &attributes, argv.data(),
            environ);
    }
    ::posix_spawnattr_destroy(&attributes);
    ::posix_spawn_file_actions_destroy(&actions);
    ::close(pipe_fds[1]);
    if (!actions_ok || spawn_result != 0 || pid <= 0) {
        ::close(pipe_fds[0]);
        return std::unexpected(
            std::string("不能启动进程: ") +
            std::strerror(spawn_result != 0 ? spawn_result : errno));
    }

    const std::int64_t read_flags = ::fcntl(pipe_fds[0], F_GETFL, 0);
    if (read_flags >= 0) {
        (void)::fcntl(pipe_fds[0], F_SETFL,
                      read_flags | O_NONBLOCK);
    }
    const auto effective_timeout =
        timeout.count() > 0
            ? timeout
            : std::chrono::milliseconds{30 * 60 * 1000};
    const auto deadline =
        std::chrono::steady_clock::now() + effective_timeout;
    std::string output;
    char buffer[4096];
    bool read_ok = true;
    bool output_too_large = false;
    bool timed_out = false;
    bool eof = false;
    while (!eof) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            timed_out = true;
            break;
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - now)
                .count();
        pollfd descriptor{pipe_fds[0], POLLIN | POLLHUP, 0};
        const int waited = ::poll(
            &descriptor, 1,
            static_cast<int>(
                std::clamp<std::int64_t>(remaining, 0, 100)));
        if (waited < 0) {
            if (errno == EINTR) {
                continue;
            }
            read_ok = false;
            break;
        }
        if (waited == 0) {
            continue;
        }
        for (;;) {
            const ssize_t count =
                ::read(pipe_fds[0], buffer, sizeof(buffer));
            if (count > 0) {
                const std::size_t chunk =
                    static_cast<std::size_t>(count);
                if (output.size() < max_process_output_bytes &&
                    chunk <= max_process_output_bytes - output.size()) {
                    output.append(buffer, chunk);
                } else {
                    output_too_large = true;
                }
                continue;
            }
            if (count == 0) {
                eof = true;
                break;
            }
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            read_ok = false;
            eof = true;
            break;
        }
    }
    if (timed_out || !read_ok) {
        (void)::kill(-pid, SIGKILL);
        (void)::kill(pid, SIGKILL);
    }
    ::close(pipe_fds[0]);

    int status = 0;
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            return std::unexpected(
                std::string("等待进程失败: ") +
                std::strerror(errno));
        }
    }
    if (timed_out) {
        return std::unexpected(
            "进程超时（" +
            std::to_string(effective_timeout.count() / 1000) +
            "s）");
    }
    if (!read_ok) {
        return std::unexpected("读取进程输出失败: " +
                               std::string(std::strerror(errno)));
    }
    if (output_too_large) {
        return std::unexpected("进程输出超过 16 MiB 上限");
    }
    ProcessResult result;
    result.output = std::move(output);
    if (WIFEXITED(status)) {
        result.exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        result.exit_code = 128 + WTERMSIG(status);
    }
    return result;
}

bool path_is_within(const std::filesystem::path &root,
                    const std::filesystem::path &candidate) {
    std::error_code error;
    const auto canonical_root =
        std::filesystem::weakly_canonical(root, error);
    if (error) {
        return false;
    }
    const auto absolute_candidate =
        std::filesystem::absolute(candidate, error)
            .lexically_normal();
    if (error) {
        return false;
    }
    const auto relative =
        absolute_candidate.lexically_relative(canonical_root);
    if (relative.empty()) {
        return false;
    }
    const auto first = relative.begin();
    return first != relative.end() && *first != "..";
}

std::expected<GitBackupResult, std::string>
create_git_backup(const std::filesystem::path &source,
                  const std::filesystem::path &repository,
                  const std::string &message) {
    std::lock_guard lock(git_backup_mutex());
    std::error_code error;
    if (!std::filesystem::is_directory(source, error)) {
        return std::unexpected("Git 备份源不是目录");
    }
    const auto canonical_source =
        std::filesystem::weakly_canonical(source, error);
    if (error) {
        return std::unexpected("不能解析 Git 备份源: " +
                               error.message());
    }
    auto absolute_repo =
        std::filesystem::absolute(repository, error)
            .lexically_normal();
    if (error) {
        return std::unexpected("不能解析 Git 备份库: " +
                               error.message());
    }
    if (path_is_within(canonical_source, absolute_repo)) {
        return std::unexpected("Git 备份库不能位于备份源目录内");
    }
    if (!absolute_repo.parent_path().empty()) {
        std::filesystem::create_directories(
            absolute_repo.parent_path(), error);
        if (error) {
            return std::unexpected(
                "不能创建 Git 备份库父目录: " + error.message());
        }
    }

    // DB-10：跨进程 flock（放在不被 rename 的 bare 库同级固定文件 <repo>.lock，O_CLOEXEC 防泄漏给 git 子进程）。
    jing::detail::FlockGuard cross_repo_lock(
        jing::detail::git_repo_flock_path(absolute_repo), 15000);
    if (!cross_repo_lock) {
        return std::unexpected("Git 备份仓库正被其它进程占用（跨进程 flock 超时）");
    }
    std::error_code repository_error;
    const bool repository_ready =
        std::filesystem::is_regular_file(
            absolute_repo / "HEAD", repository_error) &&
        !repository_error;
    if (!repository_ready) {
        auto initialized = run_process(
            {"git", "init", "--bare", absolute_repo.string()});
        if (!initialized) {
            return std::unexpected(initialized.error());
        }
        if (initialized->exit_code != 0) {
            return std::unexpected(
                process_error("git init --bare 失败", *initialized));
        }
    }

    auto staged = run_process(
        git_args(canonical_source, absolute_repo, {"add", "-A"}));
    if (!staged) {
        return std::unexpected(staged.error());
    }
    if (staged->exit_code != 0) {
        return std::unexpected(process_error("git add 失败", *staged));
    }

    auto diff = run_process(git_args(
        canonical_source, absolute_repo,
        {"diff", "--cached", "--quiet"}));
    if (!diff) {
        return std::unexpected(diff.error());
    }
    const bool changed = diff->exit_code == 1;
    if (diff->exit_code != 0 && diff->exit_code != 1) {
        return std::unexpected(
            process_error("git diff 失败", *diff));
    }
    const std::string commit_message =
        message.empty() ? "jing backup" : message;
    std::string commit;
    if (changed) {
        auto committed = run_process(git_args(
            canonical_source, absolute_repo,
            {"-c", "user.name=Jing",
             "-c", "user.email=jing@localhost", "commit",
             "-m", commit_message}));
        if (!committed) {
            return std::unexpected(committed.error());
        }
        if (committed->exit_code != 0) {
            return std::unexpected(
                process_error("git commit 失败", *committed));
        }
        auto head = head_commit(absolute_repo);
        if (!head) {
            return std::unexpected(head.error());
        }
        commit = std::move(*head);
    } else {
        auto head = head_commit(absolute_repo);
        if (!head) {
            auto empty_commit = run_process(git_args(
                canonical_source, absolute_repo,
                {"-c", "user.name=Jing",
                 "-c", "user.email=jing@localhost", "commit",
                 "--allow-empty", "-m", commit_message}));
            if (!empty_commit) {
                return std::unexpected(empty_commit.error());
            }
            if (empty_commit->exit_code != 0) {
                return std::unexpected(
                    process_error("Git 初始提交失败", *empty_commit));
            }
            head = head_commit(absolute_repo);
            if (!head) {
                return std::unexpected(head.error());
            }
        }
        commit = std::move(*head);
    }
    (void)run_process(
        {"git", "--git-dir=" + absolute_repo.string(),
         "maintenance", "run", "--auto"});
    return GitBackupResult{std::move(commit), changed};
}

} // namespace jing
