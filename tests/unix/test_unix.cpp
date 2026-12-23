#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <signal.h>
#include <string>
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

    return failures == 0 ? 0 : 1;
}
