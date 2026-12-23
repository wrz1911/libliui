// libliui optional native UNIX capability module.
// Direct POSIX primitives; this module does not depend on UI, Agency or a
// JavaScript runtime.

#include "libliui/unix/unix.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <string>
#include <string_view>
#include <vector>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include <nlohmann/json.hpp>

extern char **environ;

namespace {

constexpr std::uint32_t default_timeout_ms = 30000;
constexpr std::size_t max_stream_bytes = 4u * 1024u * 1024u;

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return text != nullptr || length == 0;
}

char *allocate_text(const std::string &text, std::uint32_t *out_length) {
    if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
        return nullptr;
    }
    char *memory = static_cast<char *>(std::malloc(text.size() + 1));
    if (memory == nullptr) {
        return nullptr;
    }
    std::memcpy(memory, text.data(), text.size());
    memory[text.size()] = '\0';
    *out_length = static_cast<std::uint32_t>(text.size());
    return memory;
}

std::string path_value() {
    const char *path = std::getenv("PATH");
    if (path == nullptr || *path == '\0') {
        return "/usr/local/bin:/usr/bin:/bin";
    }
    return path;
}

std::string find_executable(std::string_view name) {
    if (name.empty()) {
        return {};
    }
    if (name.find('/') != std::string_view::npos) {
        std::string candidate(name);
        return ::access(candidate.c_str(), X_OK) == 0 ? candidate
                                                       : std::string{};
    }
    const std::string path = path_value();
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t end = path.find(':', start);
        const std::string_view directory =
            std::string_view(path).substr(
                start, end == std::string::npos ? std::string::npos
                                                : end - start);
        std::string candidate(directory);
        if (!candidate.empty()) {
            candidate += '/';
        }
        candidate.append(name);
        if (::access(candidate.c_str(), X_OK) == 0) {
            return candidate;
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return {};
}

bool available(std::string_view name) {
    return !find_executable(name).empty();
}

struct UserInfo {
    std::string name;
    std::string shell;
    uid_t uid = 0;
    gid_t gid = 0;
};

std::optional<UserInfo> current_user() {
    UserInfo info;
    info.uid = ::getuid();
    info.gid = ::getgid();
    passwd entry{};
    passwd *result = nullptr;
    std::array<char, 16384> buffer{};
    if (::getpwuid_r(info.uid, &entry, buffer.data(), buffer.size(),
                     &result) != 0 ||
        result == nullptr) {
        return std::nullopt;
    }
    info.name = result->pw_name != nullptr ? result->pw_name : "";
    info.shell = result->pw_shell != nullptr ? result->pw_shell : "";
    info.gid = result->pw_gid;
    return info;
}

std::string shell_path(const UserInfo &user) {
    if (!user.shell.empty() && ::access(user.shell.c_str(), X_OK) == 0) {
        return user.shell;
    }
    std::string bash = find_executable("bash");
    if (!bash.empty()) {
        return bash;
    }
    return "/bin/sh";
}

void append_group(std::string &text, std::string_view label,
                  std::initializer_list<std::string_view> candidates) {
    std::string line;
    for (const std::string_view name : candidates) {
        if (!available(name)) {
            continue;
        }
        if (!line.empty()) {
            line += ", ";
        }
        line.append(name);
    }
    if (!line.empty()) {
        text += "  ";
        text.append(label);
        text += ": ";
        text += line;
        text += '\n';
    }
}

struct CapabilityDescriptor {
    std::string id;
    std::string title;
    std::string description;
    std::string prompt;
    std::vector<std::string> commands;
};

std::vector<std::filesystem::path> capability_directories() {
    std::vector<std::filesystem::path> directories;
    const auto add = [&](std::string_view value) {
        if (value.empty()) {
            return;
        }
        const std::filesystem::path path{std::string(value)};
        if (std::find(directories.begin(), directories.end(), path) ==
            directories.end()) {
            directories.push_back(path);
        }
    };
    if (const char *value = std::getenv("LIBLIUI_UNIX_CAPABILITY_DIR")) {
        const std::string_view list(value);
        std::size_t start = 0;
        while (start <= list.size()) {
            const std::size_t end = list.find(':', start);
            add(list.substr(
                start, end == std::string_view::npos
                           ? std::string_view::npos
                           : end - start));
            if (end == std::string_view::npos) {
                break;
            }
            start = end + 1;
        }
    }
    const std::string home =
        [&] {
            const char *value = std::getenv("HOME");
            return value != nullptr ? std::string(value) : std::string();
        }();
    if (const char *value = std::getenv("XDG_CONFIG_HOME")) {
        if (*value != '\0') {
            add(std::string(value) + "/libliui/unix/capabilities");
        }
    } else if (!home.empty()) {
        add(home + "/.config/libliui/unix/capabilities");
    }
    if (!home.empty()) {
        add(home + "/.local/share/libliui/unix/capabilities");
    }
#ifdef LIBLIUI_UNIX_BUILD_CAPABILITY_DIR
    add(LIBLIUI_UNIX_BUILD_CAPABILITY_DIR);
#endif
    add("/usr/local/share/libliui/unix/capabilities");
    add("/usr/share/libliui/unix/capabilities");
    return directories;
}

std::optional<CapabilityDescriptor>
read_capability_descriptor(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return std::nullopt;
    }
    std::string content((std::istreambuf_iterator<char>(file)),
                        std::istreambuf_iterator<char>());
    if (content.empty()) {
        return std::nullopt;
    }
    try {
        const nlohmann::json value = nlohmann::json::parse(content);
        if (!value.is_object() ||
            !value.contains("id") || !value["id"].is_string() ||
            value["id"].get<std::string>().empty() ||
            !value.contains("commands") ||
            !value["commands"].is_array()) {
            return std::nullopt;
        }
        CapabilityDescriptor descriptor;
        descriptor.id = value["id"].get<std::string>();
        descriptor.title = value.value("title", descriptor.id);
        descriptor.description =
            value.value("description", std::string());
        descriptor.prompt = value.value("prompt", std::string());
        for (const auto &command : value["commands"]) {
            if (!command.is_string() ||
                command.get<std::string>().empty()) {
                return std::nullopt;
            }
            descriptor.commands.push_back(command.get<std::string>());
        }
        if (descriptor.commands.empty()) {
            return std::nullopt;
        }
        return descriptor;
    } catch (...) {
        return std::nullopt;
    }
}

std::string capability_prompt() {
    std::map<std::string, CapabilityDescriptor> descriptors;
    std::error_code error;
    for (const std::filesystem::path &directory :
         capability_directories()) {
        if (!std::filesystem::is_directory(directory, error)) {
            error.clear();
            continue;
        }
        for (const std::filesystem::directory_entry &entry :
             std::filesystem::directory_iterator(directory, error)) {
            if (error) {
                break;
            }
            if (entry.path().extension() != ".json") {
                continue;
            }
            auto descriptor =
                read_capability_descriptor(entry.path());
            if (!descriptor) {
                continue;
            }
            if (!descriptors.contains(descriptor->id)) {
                descriptors.emplace(descriptor->id,
                                    std::move(*descriptor));
            }
        }
        error.clear();
    }
    std::string text;
    for (const auto &[id, descriptor] : descriptors) {
        std::string available_commands;
        for (const std::string &command : descriptor.commands) {
            if (!available(command)) {
                continue;
            }
            if (!available_commands.empty()) {
                available_commands += ", ";
            }
            available_commands += command;
        }
        if (available_commands.empty()) {
            continue;
        }
        text += "  ";
        text += id;
        text += " (";
        text += descriptor.title;
        text += "): ";
        text += descriptor.description;
        if (!descriptor.prompt.empty()) {
            text += " ";
            text += descriptor.prompt;
        }
        text += " [commands: ";
        text += available_commands;
        text += "]\n";
    }
    return text;
}

std::string environment_text() {
    std::string text = "Native Linux/UNIX environment.\n";
    utsname name{};
    std::string os = "Linux";
    std::string machine = "unknown";
    if (::uname(&name) == 0) {
        os = name.sysname;
        machine = name.machine;
        text += "os: ";
        text += name.sysname;
        text += ' ';
        text += name.release;
        text += '\n';
        text += "arch: ";
        text += name.machine;
        text += '\n';
    }
    std::array<char, 256> hostname{};
    if (::gethostname(hostname.data(), hostname.size()) == 0) {
        hostname.back() = '\0';
        text += "host: ";
        text += hostname.data();
        text += '\n';
    }
    std::array<char, 4096> cwd{};
    if (::getcwd(cwd.data(), cwd.size()) != nullptr) {
        text += "cwd: ";
        text += cwd.data();
        text += '\n';
    }
    const std::optional<UserInfo> user = current_user();
    const uid_t uid = user ? user->uid : ::getuid();
    const gid_t gid = user ? user->gid : ::getgid();
    text += "user: ";
    text += user && !user->name.empty() ? user->name : "unknown";
    text += " (uid=";
    text += std::to_string(uid);
    text += ", gid=";
    text += std::to_string(gid);
    text += ")\n";
    if (user) {
        text += "shell: ";
        text += shell_path(*user);
        text += '\n';
    }
    text += "detected tools (availability only; permissions still apply):\n";
    append_group(text, "shell", {"bash", "sh", "zsh", "fish"});
    append_group(text, "coreutils",
                 {"ls", "cp", "mv", "rm", "cat", "head", "tail", "grep",
                  "sed", "awk", "find", "xargs", "sort", "uniq", "wc"});
    append_group(text, "binutils",
                 {"as", "ld", "ar", "nm", "objdump", "readelf", "strings"});
    append_group(text, "util-linux",
                 {"lsblk", "findmnt", "mount", "umount", "unshare",
                  "nsenter", "setpriv"});
    append_group(text, "procps",
                 {"ps", "top", "free", "pgrep", "kill"});
    append_group(text, "git", {"git"});
    append_group(text, "build", {"gcc", "clang", "clang++", "make", "cmake"});
    append_group(text, "documents",
                 {"soffice", "libreoffice", "pandoc", "pdftotext"});
    append_group(text, "media", {"ffmpeg", "ffprobe"});
    append_group(text, "network", {"ip", "ss", "curl"});
    const std::string capabilities = capability_prompt();
    if (!capabilities.empty()) {
        text += "detected capabilities:\n";
        text += capabilities;
    }
    (void)os;
    (void)machine;
    return text;
}

struct Fd {
    int value = -1;
    ~Fd() {
        if (value >= 0) {
            (void)::close(value);
        }
    }
};

bool set_nonblocking(int fd) {
    const int flags = ::fcntl(fd, F_GETFL, 0);
    return flags >= 0 &&
           ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

std::string pty_shell_path() {
    const char *shell = std::getenv("SHELL");
    if (shell != nullptr && *shell != '\0') {
        return shell;
    }
    return "/bin/sh";
}

std::expected<int, std::string> open_pty_master(
    std::uint32_t rows, std::uint32_t cols, std::string &slave_name) {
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
            std::string("ptsname failed: ") +
            std::strerror(name_error));
    }
    slave_name = name_buffer.data();
    winsize window{};
    window.ws_row = static_cast<unsigned short>(rows == 0 ? 24 : rows);
    window.ws_col = static_cast<unsigned short>(cols == 0 ? 80 : cols);
    (void)::ioctl(master, TIOCSWINSZ, &window);
    return master;
}

struct Capture {
    std::string text;
    bool truncated = false;
};

void append_capture(Capture &capture, const char *bytes, std::size_t count) {
    if (count == 0) {
        return;
    }
    if (capture.text.size() >= max_stream_bytes) {
        capture.truncated = true;
        return;
    }
    const std::size_t room = max_stream_bytes - capture.text.size();
    const std::size_t take = std::min(room, count);
    capture.text.append(bytes, take);
    if (take != count) {
        capture.truncated = true;
    }
}

struct CommandOutcome {
    libliui_result result = LIBLIUI_RESULT_OK;
    libliui_unix_run_result value{};
};

void close_if_open(Fd &fd) {
    if (fd.value >= 0) {
        (void)::close(fd.value);
        fd.value = -1;
    }
}

void kill_process_group(pid_t pid, int signal) {
    if (pid > 0) {
        (void)::kill(-pid, signal);
    }
}

bool wait_for_child(pid_t pid, int *status) {
    for (;;) {
        const pid_t waited = ::waitpid(pid, status, 0);
        if (waited == pid) {
            return true;
        }
        if (waited < 0 && errno == EINTR) {
            continue;
        }
        return false;
    }
}

CommandOutcome run_shell(std::string_view command, std::uint32_t timeout_ms,
                         libliui_unix_shell_stream_fn callback = nullptr,
                         void *userdata = nullptr,
                         libliui_unix_shell_continue_fn continue_fn = nullptr,
                         void *continue_userdata = nullptr,
                         int32_t stdin_fd = -1,
                         libliui_unix_shell_started_fn started_fn = nullptr,
                         void *started_userdata = nullptr) {
    CommandOutcome outcome;
    outcome.value.struct_size = sizeof(outcome.value);
    outcome.value.exit_code = -1;
    outcome.value.term_signal = 0;

    std::string command_copy(command);
    const std::optional<UserInfo> user = current_user();
    const std::string shell =
        user ? shell_path(*user) : std::string("/bin/sh");
    std::string shell_copy = shell;
    std::array<char *, 4> argv{
        shell_copy.data(), const_cast<char *>("-c"),
        command_copy.data(), nullptr};

    std::array<int, 2> out_pipe{-1, -1};
    std::array<int, 2> err_pipe{-1, -1};
    Fd stdin_owner{stdin_fd};
    if (::pipe(out_pipe.data()) != 0) {
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }
    Fd out_read{out_pipe[0]};
    Fd out_write{out_pipe[1]};
    if (::pipe(err_pipe.data()) != 0) {
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }
    Fd err_read{err_pipe[0]};
    Fd err_write{err_pipe[1]};
    for (const int fd : {out_read.value, out_write.value, err_read.value,
                         err_write.value}) {
        const int flags = ::fcntl(fd, F_GETFD, 0);
        if (flags < 0 || ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC) != 0) {
            outcome.result = LIBLIUI_RESULT_PLATFORM;
            return outcome;
        }
    }

    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    if (::posix_spawn_file_actions_init(&actions) != 0) {
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }
    if (::posix_spawnattr_init(&attributes) != 0) {
        ::posix_spawn_file_actions_destroy(&actions);
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }
    const auto destroy_spawn = [&] {
        ::posix_spawn_file_actions_destroy(&actions);
        ::posix_spawnattr_destroy(&attributes);
    };
    bool spawn_ready = true;
    if (stdin_owner.value >= 0) {
        spawn_ready =
            spawn_ready &&
            ::posix_spawn_file_actions_adddup2(
                &actions, stdin_owner.value, STDIN_FILENO) == 0;
        if (stdin_owner.value > STDERR_FILENO) {
            spawn_ready =
                spawn_ready &&
                ::posix_spawn_file_actions_addclose(
                    &actions, stdin_owner.value) == 0;
        }
    } else {
        spawn_ready =
            spawn_ready &&
            ::posix_spawn_file_actions_addopen(
                &actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0) == 0;
    }
    spawn_ready =
        spawn_ready &&
        ::posix_spawn_file_actions_adddup2(&actions, out_write.value,
                                           STDOUT_FILENO) == 0;
    spawn_ready =
        spawn_ready &&
        ::posix_spawn_file_actions_adddup2(&actions, err_write.value,
                                           STDERR_FILENO) == 0;
    for (const int fd : {out_read.value, out_write.value, err_read.value,
                         err_write.value}) {
        spawn_ready =
            spawn_ready &&
            ::posix_spawn_file_actions_addclose(&actions, fd) == 0;
    }
    sigset_t default_signals{};
    sigemptyset(&default_signals);
    sigaddset(&default_signals, SIGPIPE);
    sigset_t empty_mask{};
    sigemptyset(&empty_mask);
    spawn_ready =
        spawn_ready &&
        ::posix_spawnattr_setsigdefault(&attributes, &default_signals) == 0 &&
        ::posix_spawnattr_setsigmask(&attributes, &empty_mask) == 0 &&
        ::posix_spawnattr_setflags(
            &attributes, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF |
                             POSIX_SPAWN_SETSIGMASK) == 0 &&
        ::posix_spawnattr_setpgroup(&attributes, 0) == 0;
    if (!spawn_ready) {
        destroy_spawn();
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }

    pid_t pid = -1;
    std::vector<std::string> environment_storage;
    std::vector<char *> environment;
    for (char **entry = environ; entry != nullptr && *entry != nullptr;
         ++entry) {
        const std::string_view text(*entry);
        if (text.starts_with("LIBLIUI_UNIX_TOKEN=") ||
            text.starts_with("LIBLIUI_UNIXD_TOKEN=") ||
            text.starts_with("LIBLIUI_UNIXD_TOKENS=")) {
            continue;
        }
        environment_storage.emplace_back(*entry);
    }
    environment.reserve(environment_storage.size() + 1);
    for (std::string &entry : environment_storage) {
        environment.push_back(entry.data());
    }
    environment.push_back(nullptr);
    const int spawn_result = ::posix_spawn(
        &pid, shell.c_str(), &actions, &attributes, argv.data(),
        environment.data());
    destroy_spawn();
    if (spawn_result != 0 || pid <= 0) {
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }
    close_if_open(stdin_owner);
    if (started_fn != nullptr) {
        started_fn(started_userdata, static_cast<std::int32_t>(pid));
    }
    close_if_open(out_write);
    close_if_open(err_write);
    if (!set_nonblocking(out_read.value) ||
        !set_nonblocking(err_read.value)) {
        kill_process_group(pid, SIGKILL);
        (void)wait_for_child(pid, nullptr);
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }

    const auto started = std::chrono::steady_clock::now();
    const std::uint32_t requested_timeout =
        timeout_ms == 0 ? default_timeout_ms : timeout_ms;
    const auto deadline =
        started + std::chrono::milliseconds(requested_timeout);
    Capture stdout_capture;
    Capture stderr_capture;
    bool out_open = true;
    bool err_open = true;
    bool reaped = false;
    bool wait_failed = false;
    bool timed_out = false;
    bool stop_requested = false;
    bool cancel_started = false;
    bool kill_sent = false;
    int status = 0;
    std::chrono::steady_clock::time_point kill_deadline{};
    std::chrono::steady_clock::time_point drain_deadline{};

    while (!(reaped && !out_open && !err_open)) {
        const auto now = std::chrono::steady_clock::now();
        if (!reaped && !stop_requested && continue_fn != nullptr &&
            !continue_fn(continue_userdata)) {
            stop_requested = true;
        }
        if (!reaped) {
            const pid_t waited = ::waitpid(pid, &status, WNOHANG);
            if (waited == pid) {
                reaped = true;
                drain_deadline =
                    now + std::chrono::milliseconds(500);
            } else if (waited < 0 && errno != EINTR) {
                reaped = true;
                wait_failed = true;
                drain_deadline =
                    now + std::chrono::milliseconds(500);
            }
        }
        if (!reaped && !timed_out && now >= deadline) {
            timed_out = true;
            kill_deadline = now + std::chrono::milliseconds(200);
            kill_process_group(pid, SIGTERM);
        }
        if (!reaped && timed_out && now >= kill_deadline) {
            if (!kill_sent) {
                kill_process_group(pid, SIGKILL);
                kill_sent = true;
            }
        }
        if (!reaped && stop_requested) {
            if (!cancel_started) {
                cancel_started = true;
                kill_deadline = now + std::chrono::milliseconds(200);
                kill_process_group(pid, SIGTERM);
            }
            if (now >= kill_deadline && !kill_sent) {
                kill_process_group(pid, SIGKILL);
                kill_sent = true;
            }
        }
        if (reaped && (timed_out || stop_requested)) {
            break;
        }
        if (reaped && (out_open || err_open) &&
            now >= drain_deadline) {
            close_if_open(out_read);
            close_if_open(err_read);
            out_open = false;
            err_open = false;
            stdout_capture.truncated = true;
            stderr_capture.truncated = true;
            break;
        }
        std::array<pollfd, 2> poll_fds{};
        nfds_t count = 0;
        if (out_open) {
            poll_fds[count++] = pollfd{out_read.value, POLLIN | POLLHUP, 0};
        }
        if (err_open) {
            poll_fds[count++] = pollfd{err_read.value, POLLIN | POLLHUP, 0};
        }
        const int poll_timeout = 20;
        const int poll_result =
            ::poll(count == 0 ? nullptr : poll_fds.data(), count,
                   poll_timeout);
        if (poll_result < 0 && errno != EINTR) {
            break;
        }
        const auto drain = [&](Fd &fd, bool &open, Capture &capture,
                               libliui_unix_stream_kind stream) {
            if (!open) {
                return;
            }
            std::array<char, 8192> buffer{};
            while (true) {
                const ssize_t count_read =
                    ::read(fd.value, buffer.data(), buffer.size());
                if (count_read > 0) {
                    append_capture(capture, buffer.data(),
                                   static_cast<std::size_t>(count_read));
                    if (callback != nullptr) {
                        if (!callback(
                                userdata, stream, buffer.data(),
                                static_cast<std::uint32_t>(
                                    count_read))) {
                            stop_requested = true;
                            return;
                        }
                    }
                } else if (count_read == 0) {
                    close_if_open(fd);
                    open = false;
                    return;
                } else if (errno == EINTR) {
                    continue;
                } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    return;
                } else {
                    close_if_open(fd);
                    open = false;
                    return;
                }
            }
        };
        if (out_open && poll_fds[0].revents != 0) {
            drain(out_read, out_open, stdout_capture,
                  LIBLIUI_UNIX_STREAM_STDOUT);
        }
        if (err_open) {
            const pollfd &entry =
                count == 2 ? poll_fds[1] : poll_fds[0];
            if (entry.revents != 0) {
                drain(err_read, err_open, stderr_capture,
                      LIBLIUI_UNIX_STREAM_STDERR);
            }
        }
    }
    if (!reaped) {
        kill_process_group(pid, SIGKILL);
        wait_failed = !wait_for_child(pid, &status);
        reaped = true;
    }
    close_if_open(out_read);
    close_if_open(err_read);

    if (wait_failed) {
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }
    if (reaped) {
        if (WIFEXITED(status)) {
            outcome.value.exit_code = WEXITSTATUS(status);
            outcome.value.term_signal = 0;
        } else if (WIFSIGNALED(status)) {
            outcome.value.exit_code = -1;
            outcome.value.term_signal = WTERMSIG(status);
        }
    }
    outcome.value.timed_out = timed_out;
    outcome.value.truncated =
        stdout_capture.truncated || stderr_capture.truncated;
    std::uint32_t stdout_length = 0;
    std::uint32_t stderr_length = 0;
    outcome.value.stdout_text =
        allocate_text(stdout_capture.text, &stdout_length);
    outcome.value.stderr_text =
        allocate_text(stderr_capture.text, &stderr_length);
    if (outcome.value.stdout_text == nullptr ||
        outcome.value.stderr_text == nullptr) {
        libliui_unix_run_result_destroy(&outcome.value);
        outcome.result = LIBLIUI_RESULT_OUT_OF_MEMORY;
        return outcome;
    }
    outcome.value.stdout_length = stdout_length;
    outcome.value.stderr_length = stderr_length;
    return outcome;
}

libliui_result run_shell_result(const char *command,
                                uint32_t command_length,
                                uint32_t timeout_ms,
                                libliui_unix_shell_stream_fn callback,
                                void *userdata,
                                libliui_unix_shell_continue_fn continue_fn,
                                void *continue_userdata,
                                int32_t stdin_fd,
                                libliui_unix_shell_started_fn started_fn,
                                void *started_userdata,
                                libliui_unix_run_result *out_result) {
    if (out_result == nullptr ||
        out_result->struct_size < sizeof(*out_result) ||
        !valid_text(command, command_length)) {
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
    if (command == nullptr) {
        command = "";
    }
    if (stdin_fd != -1 && stdin_fd < 3) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        CommandOutcome outcome =
            run_shell(std::string_view(command, command_length),
                      timeout_ms, callback, userdata, continue_fn,
                      continue_userdata, stdin_fd, started_fn,
                      started_userdata);
        if (outcome.result != LIBLIUI_RESULT_OK) {
            return outcome.result;
        }
        out_result->exit_code = outcome.value.exit_code;
        out_result->term_signal = outcome.value.term_signal;
        out_result->timed_out = outcome.value.timed_out;
        out_result->truncated = outcome.value.truncated;
        out_result->stdout_text = outcome.value.stdout_text;
        out_result->stdout_length = outcome.value.stdout_length;
        out_result->stderr_text = outcome.value.stderr_text;
        out_result->stderr_length = outcome.value.stderr_length;
        const std::uint32_t struct_size = out_result->struct_size;
        outcome.value.stdout_text = nullptr;
        outcome.value.stderr_text = nullptr;
        out_result->struct_size = struct_size;
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
}

CommandOutcome run_pty(std::string_view command, std::uint32_t timeout_ms,
                       std::uint32_t rows, std::uint32_t cols,
                       libliui_unix_shell_stream_fn callback,
                       void *userdata,
                       libliui_unix_shell_continue_fn continue_fn,
                       void *continue_userdata,
                       libliui_unix_pty_started_fn started_fn,
                       void *started_userdata) {
    CommandOutcome outcome;
    outcome.value.struct_size = sizeof(outcome.value);
    outcome.value.exit_code = -1;
    outcome.value.term_signal = 0;

    std::string command_copy(command);
    std::string slave_name;
    const auto master_result = open_pty_master(rows, cols, slave_name);
    if (!master_result) {
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }
    Fd master{*master_result};
    const std::string shell = pty_shell_path();
    const pid_t pid = ::fork();
    if (pid < 0) {
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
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
        if (::dup2(slave, STDIN_FILENO) < 0 ||
            ::dup2(slave, STDOUT_FILENO) < 0 ||
            ::dup2(slave, STDERR_FILENO) < 0) {
            ::_exit(127);
        }
        if (slave > 2) {
            (void)::close(slave);
        }
        (void)::close(master.value);
        (void)::signal(SIGPIPE, SIG_DFL);
        ::execl(shell.c_str(), shell.c_str(), "-c",
                command_copy.c_str(), static_cast<char *>(nullptr));
        ::_exit(127);
    }
    if (!set_nonblocking(master.value)) {
        kill_process_group(pid, SIGKILL);
        (void)wait_for_child(pid, nullptr);
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }
    if (started_fn != nullptr) {
        started_fn(started_userdata, static_cast<std::int32_t>(pid),
                   master.value);
    }

    const std::uint32_t requested_timeout =
        timeout_ms == 0 ? default_timeout_ms : timeout_ms;
    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::milliseconds(requested_timeout);
    Capture capture;
    bool reaped = false;
    bool wait_failed = false;
    bool master_open = true;
    bool timed_out = false;
    bool stop_requested = false;
    bool term_sent = false;
    bool kill_sent = false;
    int status = 0;
    std::chrono::steady_clock::time_point kill_deadline{};
    std::chrono::steady_clock::time_point drain_deadline{};
    const auto close_master = [&] {
        close_if_open(master);
        master_open = false;
    };
    const auto drain = [&] {
        while (master_open) {
            std::array<char, 8192> buffer{};
            const ssize_t count =
                ::read(master.value, buffer.data(), buffer.size());
            if (count > 0) {
                append_capture(capture, buffer.data(),
                               static_cast<std::size_t>(count));
                if (callback != nullptr &&
                    !callback(userdata, LIBLIUI_UNIX_STREAM_STDOUT,
                              buffer.data(),
                              static_cast<std::uint32_t>(count))) {
                    stop_requested = true;
                    return;
                }
                continue;
            }
            if (count == 0) {
                close_master();
                return;
            }
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return;
            }
            close_master();
            return;
        }
    };

    while (true) {
        const auto now = std::chrono::steady_clock::now();
        if (!reaped) {
            if (continue_fn != nullptr &&
                !continue_fn(continue_userdata)) {
                stop_requested = true;
            }
            const pid_t waited = ::waitpid(pid, &status, WNOHANG);
            if (waited == pid) {
                reaped = true;
                drain_deadline =
                    now + std::chrono::milliseconds(500);
            } else if (waited < 0 && errno != EINTR) {
                reaped = true;
                wait_failed = true;
                drain_deadline =
                    now + std::chrono::milliseconds(500);
            }
            if (!reaped && !timed_out && now >= deadline) {
                timed_out = true;
            }
            if (!reaped && (timed_out || stop_requested)) {
                if (!term_sent) {
                    term_sent = true;
                    kill_sent = false;
                    kill_process_group(pid, SIGTERM);
                    kill_deadline =
                        now + std::chrono::milliseconds(200);
                } else if (!kill_sent && now >= kill_deadline) {
                    kill_sent = true;
                    kill_process_group(pid, SIGKILL);
                }
            }
        }
        if (master_open) {
            drain();
        }
        if (reaped && !master_open) {
            break;
        }
        if (reaped && master_open && now >= drain_deadline) {
            capture.truncated = true;
            close_master();
            break;
        }
        if (!master_open && !reaped) {
            pollfd empty{};
            const int poll_result = ::poll(&empty, 0, 20);
            if (poll_result < 0 && errno != EINTR) {
                break;
            }
            continue;
        }
        if (master_open) {
            pollfd descriptor{};
            descriptor.fd = master.value;
            descriptor.events = POLLIN | POLLHUP | POLLERR;
            const int poll_result = ::poll(&descriptor, 1, 20);
            if (poll_result < 0 && errno != EINTR) {
                break;
            }
            if (poll_result > 0) {
                drain();
            }
        }
    }
    if (!reaped) {
        kill_process_group(pid, SIGKILL);
        wait_failed = !wait_for_child(pid, &status);
    }
    close_master();
    if (wait_failed) {
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }
    if (WIFEXITED(status)) {
        outcome.value.exit_code = WEXITSTATUS(status);
        outcome.value.term_signal = 0;
    } else if (WIFSIGNALED(status)) {
        outcome.value.exit_code = -1;
        outcome.value.term_signal = WTERMSIG(status);
    }
    outcome.value.timed_out = timed_out;
    outcome.value.truncated = capture.truncated;
    std::uint32_t stdout_length = 0;
    std::uint32_t stderr_length = 0;
    outcome.value.stdout_text =
        allocate_text(capture.text, &stdout_length);
    outcome.value.stderr_text = allocate_text("", &stderr_length);
    if (outcome.value.stdout_text == nullptr ||
        outcome.value.stderr_text == nullptr) {
        libliui_unix_run_result_destroy(&outcome.value);
        outcome.result = LIBLIUI_RESULT_OUT_OF_MEMORY;
        return outcome;
    }
    outcome.value.stdout_length = stdout_length;
    outcome.value.stderr_length = stderr_length;
    return outcome;
}

libliui_result run_pty_result(
    const char *command, uint32_t command_length, uint32_t timeout_ms,
    uint32_t rows, uint32_t cols, libliui_unix_shell_stream_fn callback,
    void *userdata, libliui_unix_shell_continue_fn continue_fn,
    void *continue_userdata, libliui_unix_pty_started_fn started_fn,
    void *started_userdata, libliui_unix_run_result *out_result) {
    if (out_result == nullptr ||
        out_result->struct_size < sizeof(*out_result) ||
        !valid_text(command, command_length) || rows > 500 || cols > 500) {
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
    if (command == nullptr) {
        command = "";
    }
    try {
        CommandOutcome outcome =
            run_pty(std::string_view(command, command_length),
                    timeout_ms, rows, cols, callback, userdata,
                    continue_fn, continue_userdata, started_fn,
                    started_userdata);
        if (outcome.result != LIBLIUI_RESULT_OK) {
            return outcome.result;
        }
        out_result->exit_code = outcome.value.exit_code;
        out_result->term_signal = outcome.value.term_signal;
        out_result->timed_out = outcome.value.timed_out;
        out_result->truncated = outcome.value.truncated;
        out_result->stdout_text = outcome.value.stdout_text;
        out_result->stdout_length = outcome.value.stdout_length;
        out_result->stderr_text = outcome.value.stderr_text;
        out_result->stderr_length = outcome.value.stderr_length;
        const std::uint32_t struct_size = out_result->struct_size;
        outcome.value.stdout_text = nullptr;
        outcome.value.stderr_text = nullptr;
        out_result->struct_size = struct_size;
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
}

} // namespace

extern "C" const char *
libliui_unix_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "unsupported UNIX operation";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "invalid state";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "UNIX/platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal UNIX error";
    }
    return "unknown UNIX error";
}

extern "C" libliui_result
libliui_unix_environment_describe(char **out_text, uint32_t *out_length) {
    if (out_text == nullptr || out_length == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_text = nullptr;
    *out_length = 0;
    try {
        const std::string text = environment_text();
        std::uint32_t length = 0;
        char *memory = allocate_text(text, &length);
        if (memory == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        *out_text = memory;
        *out_length = length;
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
}

extern "C" void libliui_unix_text_destroy(char *text) {
    std::free(text);
}

extern "C" libliui_result
libliui_unix_shell_run(const char *command, uint32_t command_length,
                       uint32_t timeout_ms,
                       libliui_unix_run_result *out_result) {
    return run_shell_result(command, command_length, timeout_ms, nullptr,
                            nullptr, nullptr, nullptr, -1, nullptr, nullptr,
                            out_result);
}

extern "C" libliui_result
libliui_unix_shell_run_stream(const char *command,
                              uint32_t command_length,
                              uint32_t timeout_ms,
                              libliui_unix_shell_stream_fn callback,
                              void *userdata,
                              libliui_unix_run_result *out_result) {
    return run_shell_result(command, command_length, timeout_ms, callback,
                            userdata, nullptr, nullptr, -1, nullptr, nullptr,
                            out_result);
}

extern "C" libliui_result
libliui_unix_shell_run_stream_ex(
    const char *command, uint32_t command_length, uint32_t timeout_ms,
    libliui_unix_shell_stream_fn callback, void *userdata,
    libliui_unix_shell_continue_fn continue_fn, void *continue_userdata,
    libliui_unix_run_result *out_result) {
    return run_shell_result(command, command_length, timeout_ms, callback,
                            userdata, continue_fn, continue_userdata, -1,
                            nullptr, nullptr, out_result);
}

extern "C" libliui_result
libliui_unix_shell_run_stream_io(
    const char *command, uint32_t command_length, uint32_t timeout_ms,
    int32_t stdin_fd, libliui_unix_shell_stream_fn callback,
    void *userdata, libliui_unix_shell_continue_fn continue_fn,
    void *continue_userdata, libliui_unix_shell_started_fn started_fn,
    void *started_userdata, libliui_unix_run_result *out_result) {
    return run_shell_result(
        command, command_length, timeout_ms, callback, userdata,
        continue_fn, continue_userdata, stdin_fd, started_fn,
        started_userdata, out_result);
}

extern "C" libliui_result
libliui_unix_shell_run_pty(
    const char *command, uint32_t command_length, uint32_t timeout_ms,
    uint32_t rows, uint32_t cols,
    libliui_unix_shell_stream_fn callback, void *userdata,
    libliui_unix_shell_continue_fn continue_fn, void *continue_userdata,
    libliui_unix_pty_started_fn started_fn, void *started_userdata,
    libliui_unix_run_result *out_result) {
    return run_pty_result(
        command, command_length, timeout_ms, rows, cols, callback,
        userdata, continue_fn, continue_userdata, started_fn,
        started_userdata, out_result);
}

extern "C" void
libliui_unix_run_result_destroy(libliui_unix_run_result *result) {
    if (result == nullptr) {
        return;
    }
    std::free(result->stdout_text);
    std::free(result->stderr_text);
    result->stdout_text = nullptr;
    result->stdout_length = 0;
    result->stderr_text = nullptr;
    result->stderr_length = 0;
    result->exit_code = -1;
    result->term_signal = 0;
    result->timed_out = false;
    result->truncated = false;
}
