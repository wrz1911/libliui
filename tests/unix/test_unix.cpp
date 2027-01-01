#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <string>
#include <thread>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "libliui/unix/file.hpp"
#include "libliui/unix/unix.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

bool write_all(int fd, std::string_view data, int timeout_ms) {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(timeout_ms);
    std::size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t n =
            ::write(fd, data.data() + offset, data.size() - offset);
        if (n > 0) {
            offset += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                return false;
            }
            const auto remaining =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    deadline - now)
                    .count();
            pollfd descriptor{fd, POLLOUT, 0};
            (void)::poll(&descriptor, 1,
                         static_cast<int>(std::max<long long>(remaining, 1)));
            continue;
        }
        return false;
    }
    return true;
}

std::string read_until(int fd, std::string_view needle, int timeout_ms,
                       bool *found) {
    if (found != nullptr) {
        *found = false;
    }
    std::string output;
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(timeout_ms);
    while (true) {
        char buffer[4096];
        const ssize_t n = ::read(fd, buffer, sizeof(buffer));
        if (n > 0) {
            output.append(buffer, static_cast<std::size_t>(n));
            if (output.find(needle) != std::string::npos) {
                if (found != nullptr) {
                    *found = true;
                }
                return output;
            }
            continue;
        }
        if (n == 0 || (n < 0 && errno == EIO)) {
            return output;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            return output;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            return output;
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline -
                                                                  now)
                .count();
        pollfd descriptor{fd, POLLIN, 0};
        const int ready = ::poll(
            &descriptor, 1, static_cast<int>(std::max<long long>(remaining, 1)));
        if (ready < 0 && errno != EINTR) {
            return output;
        }
        if (ready == 0) {
            return output;
        }
    }
}

std::string read_until_eof(int fd, int timeout_ms, bool *eof) {
    if (eof != nullptr) {
        *eof = false;
    }
    std::string output;
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(timeout_ms);
    while (true) {
        char buffer[4096];
        const ssize_t n = ::read(fd, buffer, sizeof(buffer));
        if (n > 0) {
            output.append(buffer, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0 || (n < 0 && errno == EIO)) {
            if (eof != nullptr) {
                *eof = true;
            }
            return output;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            return output;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            return output;
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline -
                                                                  now)
                .count();
        pollfd descriptor{fd, POLLIN, 0};
        const int ready = ::poll(
            &descriptor, 1, static_cast<int>(std::max<long long>(remaining, 1)));
        if (ready < 0 && errno != EINTR) {
            return output;
        }
        if (ready == 0) {
            return output;
        }
    }
}

} // namespace

int main() {
    using namespace libliui::native;

    const auto environment = environment_description();
    check(environment.has_value(), "environment description succeeds");
    if (environment) {
        check(environment->find("Native Linux/UNIX environment.") !=
                  std::string::npos,
              "environment identifies native UNIX");
        check(environment->find("detected tools") != std::string::npos,
              "environment lists detected tools");
        check(environment->find("user:") != std::string::npos,
              "environment lists the current user");
    }

    {
        const std::filesystem::path directory =
            std::filesystem::temp_directory_path() /
            "libliui-unix-capability-test";
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        const std::filesystem::path descriptor =
            directory / "fixture.json";
        {
            std::ofstream file(descriptor);
            file << R"({
                "id": "test.capability",
                "title": "Fixture capability",
                "description": "A fixture capability for prompt testing.",
                "commands": ["sh"],
                "prompt": "Use sh for fixture work."
            })";
        }
        const std::string previous =
            std::getenv("LIBLIUI_UNIX_CAPABILITY_DIR") != nullptr
                ? std::string(
                      std::getenv("LIBLIUI_UNIX_CAPABILITY_DIR"))
                : std::string();
        (void)::setenv("LIBLIUI_UNIX_CAPABILITY_DIR",
                       directory.c_str(), 1);
        const auto with_capability = environment_description();
        if (previous.empty()) {
            (void)::unsetenv("LIBLIUI_UNIX_CAPABILITY_DIR");
        } else {
            (void)::setenv("LIBLIUI_UNIX_CAPABILITY_DIR",
                           previous.c_str(), 1);
        }
        std::filesystem::remove_all(directory, error);
        check(with_capability.has_value(),
              "capability environment description succeeds");
        if (with_capability) {
            check(with_capability->find("test.capability") !=
                      std::string::npos,
                  "capability descriptor is detected");
            check(with_capability->find("Fixture capability") !=
                      std::string::npos,
                  "capability title is in the prompt");
            check(with_capability->find("sh") != std::string::npos,
                  "capability commands are in the prompt");
        }
    }

    {
        const auto result = shell_run("printf 'hello'");
        check(result.has_value(), "shell run succeeds");
        if (result) {
            check(result->exit_code == 0, "shell hello exit status");
            check(result->stdout_text == "hello", "shell hello stdout");
            check(result->stderr_text.empty(), "shell hello stderr");
            check(!result->timed_out, "shell hello not timed out");
        }
    }
    {
        const std::filesystem::path path =
            std::filesystem::temp_directory_path() /
            ("libliui-unix-file-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::error_code error;
        std::filesystem::remove(path, error);
        FileOpenOptions options;
        options.read = true;
        options.write = true;
        options.create = true;
        options.truncate = true;
        auto file = File::open(path.string(), options);
        check(file.has_value(), "native file open");
        if (file) {
            const std::string payload("abc\0def", 7);
            const std::span<const std::uint8_t> bytes(
                reinterpret_cast<const std::uint8_t *>(
                    payload.data()),
                payload.size());
            const auto written = file->write(0, bytes);
            check(written && *written == payload.size(),
                  "native file pwrite");
            const auto read = file->read(0, 16);
            check(read && read->data == payload,
                  "native file pread");
            const auto info = file->stat();
            check(info && info->kind == LIBLIUI_UNIX_FILE_REGULAR &&
                      info->size == payload.size() &&
                      info->inode != 0 && info->device != 0 &&
                      info->mtime_ns != 0,
                  "native file fstat");
            const std::string replacement = "XY";
            check(file->write(2,
                              std::span<const std::uint8_t>(
                                  reinterpret_cast<const std::uint8_t *>(
                                      replacement.data()),
                                  replacement.size()))
                      .has_value(),
                  "native file offset write");
            const auto modified = file->read(0, 16);
            check(modified && modified->data == "abXYdef",
                  "native file preserves untouched bytes");
            const auto truncated = file->truncate(4);
            check(truncated.has_value(), "native file ftruncate");
            const auto after = file->stat();
            check(after && after->size == 4,
                  "native file truncate size");
            const auto tail = file->read(0, 16);
            check(tail && tail->data == "abXY" && tail->eof,
                  "native file read after truncate");
            check(file->sync().has_value(), "native file fsync");
        }
        std::filesystem::remove(path, error);
    }
    {
        const std::filesystem::path directory =
            std::filesystem::temp_directory_path() /
            ("libliui-unix-flags-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::error_code error;
        std::filesystem::remove_all(directory, error);
        std::filesystem::create_directories(directory, error);
        const std::filesystem::path exclusive_path = directory / "exclusive";
        const std::filesystem::path target = directory / "target";
        {
            std::ofstream out(target);
            out << "target";
        }
        const std::filesystem::path link = directory / "link";
        std::filesystem::create_symlink(target, link, error);
        check(!error, "create symlink for nofollow test");

        FileOpenOptions exclusive;
        exclusive.read = false;
        exclusive.write = true;
        exclusive.create = true;
        exclusive.exclusive = true;
        exclusive.nofollow = true;
        {
            auto first = File::open(exclusive_path.string(), exclusive);
            check(first.has_value(), "exclusive create succeeds once");
        }
        auto duplicate = File::open(exclusive_path.string(), exclusive);
        check(!duplicate &&
                  duplicate.error().system_error == EEXIST,
              "exclusive create rejects an existing entry");

        FileOpenOptions nofollow;
        nofollow.read = true;
        nofollow.nofollow = true;
        auto linked = File::open(link.string(), nofollow);
        check(!linked && linked.error().system_error == ELOOP,
              "nofollow rejects a final symlink");
        FileOpenOptions no_symlinks;
        no_symlinks.read = true;
        no_symlinks.no_symlinks = true;
        auto linked_path = File::open(link.string(), no_symlinks);
        check(!linked_path &&
                  linked_path.error().system_error == ELOOP,
              "no_symlinks rejects a symlink path");
        auto anchored_link = File::open_beneath(
            directory.string(), "link", no_symlinks);
        check(!anchored_link &&
                  anchored_link.error().system_error == ELOOP,
              "beneath open rejects a symlink path");
        FileOpenOptions anchored_read;
        anchored_read.read = true;
        auto escaped = File::open_beneath(
            directory.string(), "../outside", anchored_read);
        check(!escaped, "beneath open rejects .. escape");
        const std::filesystem::path private_path = directory / "private";
        FileOpenOptions private_options;
        private_options.read = false;
        private_options.write = true;
        private_options.create = true;
        private_options.private_mode = true;
        auto private_file = File::open(private_path.string(), private_options);
        check(private_file.has_value(), "private create succeeds");
        if (private_file) {
            const auto info = private_file->stat();
            check(info && (info->mode & 0777u) == 0600u,
                  "private create uses mode 0600");
        }
        std::filesystem::remove_all(directory, error);
    }
    {
        const std::filesystem::path directory_path =
            std::filesystem::temp_directory_path() /
            ("libliui-unix-dir-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::error_code error;
        std::filesystem::remove_all(directory_path, error);
        std::filesystem::create_directories(directory_path, error);
        {
            std::ofstream(directory_path / "a") << "a";
            std::ofstream(directory_path / "b") << "b";
        }
        auto directory = Directory::open(directory_path.string());
        check(directory.has_value(), "native directory open");
        if (directory) {
            std::vector<std::string> names;
            for (;;) {
                const auto entry = directory->next();
                if (!entry) {
                    break;
                }
                if (!*entry) {
                    break;
                }
                names.push_back((*entry)->name);
            }
            std::sort(names.begin(), names.end());
            check(names == std::vector<std::string>({"a", "b"}),
                  "native directory lists entries");
        }
        std::filesystem::remove_all(directory_path, error);
    }
    {
        std::string streamed_stdout;
        std::string streamed_stderr;
        const auto result = shell_run_stream(
            "printf 'stream-out'; printf 'stream-err' >&2", 5000,
            [&](bool stderr, std::string_view chunk) {
                (stderr ? streamed_stderr : streamed_stdout)
                    .append(chunk);
                return true;
            });
        check(result.has_value(), "streaming shell run succeeds");
        if (result) {
            check(result->exit_code == 0,
                  "streaming shell exit status");
        }
        check(streamed_stdout == "stream-out",
              "streaming shell stdout chunks");
        check(streamed_stderr == "stream-err",
              "streaming shell stderr chunks");
    }
    {
        const auto result =
            shell_run("printf 'err' >&2; exit 7");
        check(result.has_value(), "shell failure returns a result");
        if (result) {
            check(result->exit_code == 7, "shell exit code");
            check(result->stderr_text == "err", "shell stderr");
        }
    }
    {
        struct sigaction ignore {};
        ignore.sa_handler = SIG_IGN;
        sigemptyset(&ignore.sa_mask);
        struct sigaction previous {};
        (void)::sigaction(SIGCHLD, &ignore, &previous);
        const auto result = shell_run("exit 7");
        (void)::sigaction(SIGCHLD, &previous, nullptr);
        check(!result.has_value(),
              "shell run reports wait failure when SIGCHLD is ignored");
    }
    {
        const auto started = std::chrono::steady_clock::now();
        const auto result = shell_run("sleep 5", 100);
        const auto elapsed = std::chrono::steady_clock::now() - started;
        check(result.has_value(), "shell timeout returns a result");
        if (result) {
            check(result->timed_out, "shell timeout is reported");
        }
        check(elapsed < std::chrono::seconds(3),
              "shell timeout terminates promptly");
    }
    {
        const auto started = std::chrono::steady_clock::now();
        const auto result = shell_run_stream(
            "sleep 5", 5000,
            [](bool, std::string_view) { return true; },
            [&] {
                return std::chrono::steady_clock::now() - started <
                       std::chrono::milliseconds(100);
            });
        const auto elapsed = std::chrono::steady_clock::now() - started;
        check(result.has_value(), "cancelled shell returns a result");
        check(elapsed < std::chrono::seconds(2),
              "stream cancellation terminates a silent command promptly");
    }
    {
        std::array<int, 2> pipe_fds{-1, -1};
        check(::pipe(pipe_fds.data()) == 0,
              "stdin pipe creation");
        if (pipe_fds[0] >= 0) {
            const std::string_view input = "hello from stdin\n";
            bool wrote = ::write(pipe_fds[1], input.data(),
                                 input.size()) ==
                         static_cast<ssize_t>(input.size());
            (void)::close(pipe_fds[1]);
            std::string output;
            std::int32_t child_pid = 0;
            auto result = shell_run_stream(
                "cat", 5000,
                [&](bool, std::string_view chunk) {
                    output.append(chunk);
                    return true;
                },
                {}, pipe_fds[0],
                [&](std::int32_t pid) { child_pid = pid; });
            check(wrote, "write stdin pipe");
            check(result.has_value() && result->exit_code == 0,
                  "shell stdin pipe reaches cat");
            check(output == input,
                  "shell reads stdin bytes");
            check(child_pid > 0,
                  "shell started callback reports process-group id");
        }
    }
    {
        const char *previous_shell = std::getenv("SHELL");
        const std::string saved_shell =
            previous_shell != nullptr ? previous_shell : "";
        (void)::setenv("SHELL", "/bin/sh", 1);
        std::string captured;
        std::int32_t pty_pid = 0;
        int master_copy = -1;
        bool wrote = false;
        const auto result = shell_run_pty(
            "printf 'ready\\n'; cat", 5000, 24, 80,
            [&](bool stderr, std::string_view chunk) {
                check(!stderr, "pty output is merged stdout");
                captured.append(chunk);
                if (!wrote && captured.find("ready") !=
                                  std::string::npos &&
                    master_copy >= 0) {
                    const std::string_view input = "hello\n\x04";
                    wrote = ::write(master_copy, input.data(),
                                    input.size()) ==
                            static_cast<ssize_t>(input.size());
                }
                return true;
            },
            {},
            [&](std::int32_t pid, std::int32_t master_fd) {
                pty_pid = pid;
                master_copy = ::dup(master_fd);
                check(master_copy >= 0,
                      "pty master can be duplicated");
            });
        if (master_copy >= 0) {
            (void)::close(master_copy);
        }
        if (saved_shell.empty()) {
            (void)::unsetenv("SHELL");
        } else {
            (void)::setenv("SHELL", saved_shell.c_str(), 1);
        }
        check(result.has_value(), "pty shell run succeeds");
        check(pty_pid > 0, "pty started callback reports pid");
        check(wrote, "pty input reaches terminal");
        if (result) {
            check(result->exit_code == 0, "pty exit status");
            check(!result->timed_out, "pty not timed out");
            check(result->stdout_text.find("hello") !=
                      std::string::npos,
                  "pty output includes input echo");
            check(result->stderr_text.empty(),
                  "pty merges stderr into stdout");
        }
    }
    {
        struct sigaction ignore {};
        ignore.sa_handler = SIG_IGN;
        sigemptyset(&ignore.sa_mask);
        struct sigaction previous {};
        (void)::sigaction(SIGCHLD, &ignore, &previous);
        const auto result = shell_run_pty("exit 7", 5000);
        (void)::sigaction(SIGCHLD, &previous, nullptr);
        check(!result.has_value(),
              "pty run reports wait failure when SIGCHLD is ignored");
    }

    {
        PtySessionOptions options;
        options.program = "/bin/cat";
        auto session = PtySession::start(options);
        check(session.has_value(), "pty session starts");
        if (session) {
            check(session->fd() >= 0, "pty session master fd");
            check(session->pid() > 0, "pty session pid");
            char probe = 0;
            errno = 0;
            const ssize_t immediate = ::read(session->fd(), &probe, 1);
            check(immediate == -1 &&
                      (errno == EAGAIN || errno == EWOULDBLOCK),
                  "pty session master fd is non-blocking");
            check(write_all(session->fd(), "hello\n", 3000),
                  "pty session write");
            bool found = false;
            const std::string output =
                read_until(session->fd(), "hello", 3000, &found);
            check(found && output.find("hello") != std::string::npos,
                  "pty session echoes input");
            bool eof = false;
            check(write_all(session->fd(), std::string_view("\x04", 1), 3000),
                  "pty session writes EOF byte");
            (void)read_until_eof(session->fd(), 3000, &eof);
            check(eof, "pty session reaches EOF");
            bool exited = false;
            PtyExit exit{};
            for (int attempt = 0; attempt < 200 && !exited; ++attempt) {
                auto status = session->reap();
                if (status && status->exited) {
                    exit = *status;
                    exited = true;
                    break;
                }
                pollfd dummy{};
                (void)::poll(&dummy, 0, 5);
            }
            check(exited, "pty session reaps the child");
            check(exit.exit_code == 0 && exit.term_signal == 0,
                  "pty session exit status");
        }
    }
    {
        const std::filesystem::path cwd =
            std::filesystem::temp_directory_path() /
            "libliui-pty-session-cwd";
        std::error_code ec;
        std::filesystem::create_directories(cwd, ec);
        std::string expected_cwd = cwd.string();
        const auto canonical = std::filesystem::canonical(cwd, ec);
        if (!ec) {
            expected_cwd = canonical.string();
        }
        PtySessionOptions options;
        options.program = "/bin/sh";
        options.argv = {"sh", "-c",
                        "printf '%s|%s|%s' \"$(pwd)\" \"$TERM\" \"$FOO\"; exit 7"};
        options.cwd = cwd.string();
        options.env = {"PATH=/usr/bin:/bin", "TERM=litty-test", "FOO=bar"};
        options.rows = 30;
        options.cols = 100;
        auto session = PtySession::start(options);
        check(session.has_value(), "pty session with argv/env/cwd starts");
        if (session) {
            bool eof = false;
            const std::string output =
                read_until_eof(session->fd(), 3000, &eof);
            check(eof, "pty session env child reaches EOF");
            check(output.find(expected_cwd) != std::string::npos,
                  "pty session applies cwd");
            check(output.find("litty-test|bar") != std::string::npos,
                  "pty session applies env");
            bool exited = false;
            PtyExit exit{};
            for (int attempt = 0; attempt < 200 && !exited; ++attempt) {
                auto status = session->reap();
                if (status && status->exited) {
                    exit = *status;
                    exited = true;
                    break;
                }
                pollfd dummy{};
                (void)::poll(&dummy, 0, 5);
            }
            check(exited, "pty session env child reaped");
            check(exit.exit_code == 7 && exit.term_signal == 0,
                  "pty session reports exit code");
        }
    }
    {
        PtySessionOptions options;
        options.program = "/bin/sh";
        options.argv = {"sh", "-c",
                        "while read -r line; do stty size; done"};
        options.env = {"PATH=/usr/bin:/bin"};
        options.rows = 24;
        options.cols = 80;
        auto session = PtySession::start(options);
        check(session.has_value(), "pty session resize starts");
        if (session) {
            check(write_all(session->fd(), "ping\n", 3000),
                  "pty session resize writes");
            bool found = false;
            const std::string first =
                read_until(session->fd(), "24 80", 3000, &found);
            check(found && first.find("24 80") != std::string::npos,
                  "pty session initial window size");
            check(session->resize(40, 120).has_value(),
                  "pty session resize call");
            check(write_all(session->fd(), "ping\n", 3000),
                  "pty session resize writes again");
            found = false;
            const std::string second =
                read_until(session->fd(), "40 120", 3000, &found);
            check(found && second.find("40 120") != std::string::npos,
                  "pty session reports resized window");
            check(write_all(session->fd(), std::string_view("\x04", 1), 3000),
                  "pty session resize EOF byte");
            bool eof = false;
            (void)read_until_eof(session->fd(), 3000, &eof);
            check(eof, "pty session resize child exits on EOF");
            bool exited = false;
            PtyExit exit{};
            for (int attempt = 0; attempt < 200 && !exited; ++attempt) {
                auto status = session->reap();
                if (status && status->exited) {
                    exit = *status;
                    exited = true;
                    break;
                }
                pollfd dummy{};
                (void)::poll(&dummy, 0, 5);
            }
            check(exited && exit.exit_code == 0,
                  "pty session resize child exits cleanly");
        }
    }
    {
        PtySessionOptions options;
        options.program = "/bin/sleep";
        options.argv = {"sleep", "30"};
        auto session = PtySession::start(options);
        check(session.has_value(), "pty session sleep starts");
        if (session) {
            check(session->send_signal(SIGTERM).has_value(),
                  "pty session sends signal");
            bool exited = false;
            PtyExit exit{};
            for (int attempt = 0; attempt < 200 && !exited; ++attempt) {
                auto status = session->reap();
                if (status && status->exited) {
                    exit = *status;
                    exited = true;
                    break;
                }
                pollfd dummy{};
                (void)::poll(&dummy, 0, 5);
            }
            check(exited, "pty session signal reaps child");
            check(exit.term_signal == SIGTERM && exit.exit_code == -1,
                  "pty session reports terminating signal");
        }
    }
    {
        libliui_unix_pty_session *session = nullptr;
        libliui_unix_pty_session_desc desc{};
        check(libliui_unix_pty_session_start(nullptr, &session) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "pty session rejects null desc");
        check(libliui_unix_pty_session_start(&desc, &session) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "pty session rejects undersized desc");
        desc.struct_size = sizeof(desc);
        desc.rows = 501;
        check(libliui_unix_pty_session_start(&desc, &session) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "pty session rejects rows above 500");
        check(session == nullptr, "pty session leaves out null on failure");
        desc.rows = 24;
        desc.cols = 80;
        const char *invalid_env[] = {"NO_EQUALS", nullptr};
        desc.envp = invalid_env;
        check(libliui_unix_pty_session_start(&desc, &session) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "pty session rejects malformed env");
        desc.envp = nullptr;
        const char *bad_cwd = "/definitely/not/libliui-cwd";
        desc.cwd = bad_cwd;
        desc.cwd_length = static_cast<uint32_t>(std::strlen(bad_cwd));
        check(libliui_unix_pty_session_start(&desc, &session) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "pty session rejects a missing cwd");
        check(libliui_unix_pty_session_fd(nullptr) == -1,
              "pty session fd null is -1");
        check(libliui_unix_pty_session_pid(nullptr) == -1,
              "pty session pid null is -1");
        check(libliui_unix_pty_session_resize(nullptr, 24, 80) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "pty session resize rejects null");
        check(libliui_unix_pty_session_signal(nullptr, SIGTERM) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "pty session signal rejects null");
        libliui_unix_pty_exit exit{};
        exit.struct_size = sizeof(exit);
        check(libliui_unix_pty_session_reap(nullptr, &exit) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "pty session reap rejects null session");
        libliui_unix_pty_session_destroy(nullptr);
    }

    char *text = nullptr;
    std::uint32_t length = 0;
    check(libliui_unix_environment_describe(&text, &length) ==
                  LIBLIUI_RESULT_OK &&
              text != nullptr && length != 0,
          "C ABI environment description");
    libliui_unix_text_destroy(text);
    check(std::string_view(libliui_unix_result_message(
                              LIBLIUI_RESULT_INVALID_ARGUMENT)) ==
              "invalid argument",
          "C ABI result message");

    libliui_unix_run_result public_result{};
    public_result.struct_size = sizeof(public_result);
    const char command[] = "printf 'c-abi'";
    check(libliui_unix_shell_run(command,
                                 sizeof(command) - 1, 5000,
                                 &public_result) == LIBLIUI_RESULT_OK,
          "C ABI shell run");
    check(public_result.exit_code == 0 &&
              public_result.stdout_length == 5 &&
              std::string_view(public_result.stdout_text,
                               public_result.stdout_length) == "c-abi",
          "C ABI shell output");
    libliui_unix_run_result_destroy(&public_result);
    check(public_result.stdout_text == nullptr &&
              public_result.stderr_text == nullptr &&
              public_result.stdout_length == 0 &&
              public_result.stderr_length == 0,
          "C ABI result destroy");

    libliui_unix_run_result invalid{};
    invalid.struct_size = sizeof(invalid);
    check(libliui_unix_shell_run(nullptr, 1, 1000, &invalid) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "C ABI rejects a null command with non-zero length");
    check(libliui_unix_shell_run(command, sizeof(command) - 1, 1000,
                                 nullptr) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "C ABI rejects a null result");


    // TL-01：正常结束但有 setsid 逃逸孙进程持管时，主动清理孙进程读到 EOF，不误标 truncated、不留孤儿。
    {
        const std::filesystem::path pid_file =
            std::filesystem::temp_directory_path() /
            ("jing-tl01-normal-pid-" + std::to_string(static_cast<long long>(::getpid())) + ".txt");
        std::error_code ec;
        std::filesystem::remove(pid_file, ec);
        const std::string cmd =
            "setsid sh -c 'sleep 30' & echo $! > " + pid_file.string() + "; sleep 0.2";
        const auto t0 = std::chrono::steady_clock::now();
        const auto result = shell_run(cmd, 8000);
        const double elapsed_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();
        check(result.has_value(), "TL-01 escaped-grandchild shell returns result");
        check(elapsed_ms < 5000.0, "TL-01 shell with setsid grandchild returns promptly (<5s, no 30s hang)");
        if (result) {
            check(result->exit_code == 0, "TL-01 normal shell exit_code == 0");
            check(!result->truncated,
                  "TL-01 normal completion is NOT falsely marked truncated");
        }
        long long gpid = -1;
        {
            std::ifstream in(pid_file);
            in >> gpid;
        }
        bool gone = false;
        for (int i = 0; i < 20; ++i) {
            const std::string p = "/proc/" + std::to_string(gpid);
            if (::access(p.c_str(), F_OK) != 0) { gone = true; break; }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        // 若测试进程内也继承了 subreaper 或残留 zombie，做一次显式收割
        if (!gone && gpid > 0) {
            int st = 0;
            (void)::waitpid(static_cast<pid_t>(gpid), &st, WNOHANG);
            const std::string p = "/proc/" + std::to_string(gpid);
            if (::access(p.c_str(), F_OK) != 0) gone = true;
        }
        check(gpid > 0 && gone, "TL-01 setsid escaped grandchild is terminated, not left running");
        std::filesystem::remove(pid_file, ec);
    }

    // TL-01：取消（continue 回调返回 false）时即使主 shell 退出也补杀普通孙进程与 setsid 逃逸孙进程。
    {
        const auto dir = std::filesystem::temp_directory_path();
        const std::string f1 = (dir / ("jing-tl01-c1-" + std::to_string(static_cast<long long>(::getpid())))).string();
        const std::string f2 = (dir / ("jing-tl01-c2-" + std::to_string(static_cast<long long>(::getpid())))).string();
        std::error_code ec;
        std::filesystem::remove(f1, ec);
        std::filesystem::remove(f2, ec);
        const std::string cmd =
            "setsid sh -c 'sleep 30' & echo $! > " + f1 +
            "; sh -c 'sleep 30' & echo $! > " + f2 +
            "; sleep 30";
        const auto t0 = std::chrono::steady_clock::now();
        const auto result = shell_run_stream(
            cmd, 10000,
            [](bool, std::string_view) { return true; },
            [&] {
                return std::chrono::steady_clock::now() - t0 <
                       std::chrono::milliseconds(200);
            });
        const double elapsed_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();
        check(result.has_value(), "TL-01 cancelled stream shell returns result");
        check(elapsed_ms < 3500.0, "TL-01 cancelled shell returns in <3.5s after killing pipe-holding children");
        auto read_pid = [](const std::string &f) -> long long {
            std::ifstream in(f);
            long long v = -1;
            in >> v;
            return v;
        };
        const long long p1 = read_pid(f1);
        const long long p2 = read_pid(f2);
        auto wait_gone = [](long long pid) {
            if (pid <= 0) return false;
            for (int i = 0; i < 30; ++i) {
                const std::string p = "/proc/" + std::to_string(pid);
                if (::access(p.c_str(), F_OK) != 0) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            int st = 0;
            (void)::waitpid(static_cast<pid_t>(pid), &st, WNOHANG);
            return ::access(("/proc/" + std::to_string(pid)).c_str(), F_OK) != 0;
        };
        check(wait_gone(p1), "TL-01 cancel kills escaped setsid grandchild");
        check(wait_gone(p2), "TL-01 cancel kills normal grandchild");
        std::filesystem::remove(f1, ec);
        std::filesystem::remove(f2, ec);
    }

    return failures == 0 ? 0 : 1;
}
