// libliui optional native UNIX capability module.
// Direct POSIX primitives; this module does not depend on UI, Agency or a
// JavaScript runtime.

#include "libliui/unix/unix.h"
#include "shell_internal.hpp"
#include <dirent.h>
#include <sys/prctl.h>
#include <unordered_map>
#include <mutex>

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
#include <new>
#include <optional>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <string>
#include <string_view>
#include <vector>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <termios.h>
#include <thread>
#include <sstream>
#include <unistd.h>

#include <nlohmann/json.hpp>

extern char **environ;

struct libliui_unix_pty_session {
    pid_t pid = -1;
    int master_fd = -1;
    bool reaped = false;
    std::int32_t exit_code = -1;
    std::int32_t term_signal = 0;
};

namespace {

constexpr std::uint32_t default_timeout_ms = 30000;
constexpr std::size_t max_stream_bytes = 4u * 1024u * 1024u;

// UX-09 / UX-11：cgroup 迁移只沿 /proc/<pid>/task/<tid>/children BFS 遍历本任务后代，
// 不再每次 attach 全扫 /proc 所有系统进程。
void collect_descendants_bfs(pid_t root_pid, std::vector<pid_t> &out) {
    std::vector<pid_t> frontier{root_pid};
    for (int depth = 0; depth < 16 && !frontier.empty(); ++depth) {
        std::vector<pid_t> next;
        for (const pid_t pid : frontier) {
            if (out.size() >= 512) return;
            const std::string task_dir =
                "/proc/" + std::to_string(pid) + "/task";
            DIR *dir = ::opendir(task_dir.c_str());
            if (dir == nullptr) continue;
            while (struct dirent *ent = ::readdir(dir)) {
                const char *tn = ent->d_name;
                if (tn[0] < '0' || tn[0] > '9') continue;
                const std::string cpath =
                    task_dir + "/" + tn + "/children";
                int fd = ::open(cpath.c_str(), O_RDONLY | O_CLOEXEC);
                if (fd < 0) continue;
                char buf[8192];
                const ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
                ::close(fd);
                if (n <= 0) continue;
                buf[n] = '\0';
                const char *cur = buf;
                while (*cur != '\0') {
                    while (*cur == ' ' || *cur == '\n' || *cur == '\t') ++cur;
                    if (*cur < '0' || *cur > '9') break;
                    char *end = nullptr;
                    const long child = std::strtol(cur, &end, 10);
                    if (child > 0 && child <= 2147483647L) {
                        next.push_back(static_cast<pid_t>(child));
                        out.push_back(static_cast<pid_t>(child));
                        if (out.size() >= 512) {
                            ::closedir(dir);
                            return;
                        }
                    }
                    cur = end != nullptr ? end : cur + 1;
                }
            }
            ::closedir(dir);
        }
        frontier = std::move(next);
    }
}

struct CgroupHooksState {
    std::mutex mutex;
    libliui_unix_internal_cg_create_fn create_fn = nullptr;
    libliui_unix_internal_cg_attach_fn attach_fn = nullptr;
    libliui_unix_internal_cg_release_fn release_fn = nullptr;
    void *userdata = nullptr;
    std::atomic<bool> builtin_enabled{true};
};
CgroupHooksState g_cgroup_hooks;

std::string builtin_cg_read_file(const std::filesystem::path &p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return s;
}

bool builtin_cg_write(const std::filesystem::path &p, const std::string &v) {
    int fd = ::open(p.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    size_t off = 0;
    bool ok = true;
    while (off < v.size()) {
        ssize_t n = ::write(fd, v.data() + off, v.size() - off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = false; break; }
        off += static_cast<size_t>(n);
    }
    ::close(fd);
    return ok;
}

std::filesystem::path find_builtin_cgroup_parent() {
    std::ifstream cg("/proc/self/cgroup");
    std::string line, rel;
    while (std::getline(cg, line)) {
        if (line.starts_with("0::")) { rel = line.substr(3); break; }
    }
    if (rel.empty() || rel[0] != '/') return {};
    std::filesystem::path base = std::filesystem::path("/sys/fs/cgroup") / rel.substr(1);
    for (int i = 0; i < 8; ++i) {
        std::string sub = builtin_cg_read_file(base / "cgroup.subtree_control");
        if (!sub.empty() && ::access((base / "cgroup.procs").c_str(), W_OK) == 0) {
            return base;
        }
        if (base == base.parent_path()) break;
        base = base.parent_path();
    }
    return {};
}

char *builtin_cg_create(void *) {
    if (!g_cgroup_hooks.builtin_enabled.load(std::memory_order_relaxed)) return nullptr;
    auto env_u64 = [](const char *name, std::uint64_t def) -> std::uint64_t {
        const char *v = std::getenv(name);
        if (!v || !*v) return def;
        char *end = nullptr;
        unsigned long long r = std::strtoull(v, &end, 10);
        if (errno != 0 || end == v || *end != '\0') return def;
        return static_cast<std::uint64_t>(r);
    };
    const std::uint64_t mem = env_u64("LIBLIUI_UNIX_SHELL_MEMORY_MAX", 4ull << 30);
    const std::uint64_t pids = env_u64("LIBLIUI_UNIX_SHELL_PIDS_MAX", 512);
    if (mem == 0 && pids == 0) return nullptr;
    const auto parent = find_builtin_cgroup_parent();
    if (parent.empty()) return nullptr;
    static std::atomic<std::uint64_t> seq{0};
    std::filesystem::path dir;
    for (int i = 0; i < 8; ++i) {
        dir = parent / ("unix-shell-" + std::to_string(::getpid()) + "-" + std::to_string(seq.fetch_add(1)));
        if (::mkdir(dir.c_str(), 0755) == 0) break;
        dir.clear();
    }
    if (dir.empty()) return nullptr;
    if (mem > 0) {
        builtin_cg_write(dir / "memory.max", std::to_string(mem));
        builtin_cg_write(dir / "memory.swap.max", "0");
    }
    if (pids > 0) {
        builtin_cg_write(dir / "pids.max", std::to_string(pids));
    }
    return ::strdup(dir.c_str());
}

void builtin_cg_attach(const char *path, int32_t pid, void *) {
    if (!path || !*path || pid <= 0) return;
    const auto dir = std::filesystem::path(path);
    const std::string procs_file = (dir / "cgroup.procs").string();
    const std::string self = std::to_string(pid);
    auto write_procs = [&](const std::string &val) {
        int fd = ::open(procs_file.c_str(), O_WRONLY | O_CLOEXEC);
        if (fd < 0) return;
        (void)::write(fd, val.data(), val.size());
        ::close(fd);
    };
    write_procs(self);
    for (int pass = 0; pass < 3; ++pass) {
        std::vector<pid_t> kids;
        collect_descendants_bfs(pid, kids);
        for (pid_t k : kids) {
            if (k > 0 && k != pid) write_procs(std::to_string(k));
        }
        if (pass < 2) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void builtin_cg_release(const char *path, bool kill_remaining, void *) {
    if (!path || !*path) return;
    const auto dir = std::filesystem::path(path);
    if (kill_remaining) {
        builtin_cg_write(dir / "cgroup.kill", "1");
    } else {
        // 正常结束不杀后台守护：把残留 pid 迁回父 cgroup 再删目录。
        const auto parent = dir.parent_path();
        const std::string procs = builtin_cg_read_file(dir / "cgroup.procs");
        std::istringstream iss(procs);
        std::string pid_s;
        while (iss >> pid_s) {
            builtin_cg_write(parent / "cgroup.procs", pid_s);
        }
    }
    std::error_code ec;
    std::filesystem::remove(dir, ec);
}

struct ManagedCgroup {
    std::string path;
    std::filesystem::path current_pgrp_ignored;
    bool active = false;
    bool should_kill = false;
    libliui_unix_internal_cg_create_fn create_fn = nullptr;
    libliui_unix_internal_cg_release_fn release_fn = nullptr;
    void *userdata = nullptr;

    ~ManagedCgroup() {
        if (!active) return;
        if (release_fn != nullptr) {
            release_fn(path.c_str(), should_kill, userdata);
        } else {
            builtin_cg_release(path.c_str(), should_kill, nullptr);
        }
    }
};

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
    // TL-09：缓存 PATH 查找结果减少重复 access（正缓存命中复核 1 次 access，负缓存 1s TTL）。
    static thread_local std::string cached_path_value;
    struct CacheEntry { std::string resolved; long long neg_until_ms = 0; };
    static thread_local std::unordered_map<std::string, CacheEntry> find_cache;
    const std::string path = path_value();
    if (path != cached_path_value) {
        cached_path_value = path;
        find_cache.clear();
    }
    if (const auto it = find_cache.find(std::string(name)); it != find_cache.end()) {
        const auto now_ms_c = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        if (!it->second.resolved.empty()) {
            if (::access(it->second.resolved.c_str(), X_OK) == 0) return it->second.resolved;
        } else if (now_ms_c < it->second.neg_until_ms) {
            return {};
        }
    }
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
            find_cache[std::string(name)] = CacheEntry{candidate, 0};
            return candidate;
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    {
        const auto now_ms_c = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        find_cache[std::string(name)] = CacheEntry{{}, now_ms_c + 1000};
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

// 执行脚本命令（-c）专用 shell：大模型生成的命令以 bash/POSIX 语法为主，
// 固定优先 bash（PATH 中的 bash 或 /bin/bash），检测不到 bash 才回退 /bin/sh，
// 不使用用户交互登录 shell（如 fish），避免交互 shell 方言导致命令语法报错。
std::string bash_command_shell_path() {
    std::string bash = find_executable("bash");
    if (!bash.empty()) {
        return bash;
    }
    if (::access("/bin/bash", X_OK) == 0) {
        return "/bin/bash";
    }
    return "/bin/sh";
}

std::string shell_path(const UserInfo &user) {
    (void)user;
    return bash_command_shell_path();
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

// TL-01：subreaper 收养 setsid 逃逸后父先退出的孤儿孙进程，本进程可显式 pid waitpid 回收。
void ensure_child_subreaper() {
    static std::once_flag once;
    std::call_once(once, [] {
        (void)::prctl(PR_SET_CHILD_SUBREAPER, 1, 0, 0, 0);
    });
}

struct TrackedPid {
    pid_t pid = -1;
    unsigned long long start_time = 0;
};

bool read_pid_ppid_start(pid_t pid, long long &ppid, unsigned long long &start_time) {
    const std::string path = "/proc/" + std::to_string(pid) + "/stat";
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    char buf[512];
    const ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
    (void)::close(fd);
    if (n <= 0) return false;
    buf[n] = '\0';
    const std::string_view sv(buf, static_cast<std::size_t>(n));
    const std::size_t close_paren = sv.rfind(')');
    if (close_paren == std::string_view::npos || close_paren + 2 >= sv.size()) return false;
    const std::string_view rest = sv.substr(close_paren + 2);
    std::size_t pos = 0;
    int field = 0;
    while (pos < rest.size()) {
        while (pos < rest.size() && rest[pos] == ' ') ++pos;
        std::size_t end = pos;
        while (end < rest.size() && rest[end] != ' ') ++end;
        if (end == pos) break;
        ++field;
        if (field == 2) {
            ppid = std::strtoll(std::string(rest.substr(pos, end - pos)).c_str(), nullptr, 10);
        } else if (field == 20) {
            start_time = std::strtoull(std::string(rest.substr(pos, end - pos)).c_str(), nullptr, 10);
            return true;
        }
        pos = end;
    }
    return false;
}

void collect_tracked_descendants(pid_t root_pid, std::vector<TrackedPid> &tracked) {
    struct ProcNode { pid_t pid; long long ppid; unsigned long long st; };
    std::vector<ProcNode> all;
    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator("/proc", ec)) {
        if (ec) break;
        const std::string name = entry.path().filename().string();
        if (name.empty() || !std::all_of(name.begin(), name.end(),
                                          [](unsigned char c) { return c >= '0' && c <= '9'; })) {
            continue;
        }
        const pid_t pid = static_cast<pid_t>(std::strtol(name.c_str(), nullptr, 10));
        long long ppid = -1;
        unsigned long long st = 0;
        if (read_pid_ppid_start(pid, ppid, st)) {
            all.push_back(ProcNode{pid, ppid, st});
        }
    }
    std::unordered_map<pid_t, unsigned long long> known;
    for (const auto &t : tracked) known.emplace(t.pid, t.start_time);
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto &node : all) {
            if (known.count(node.pid) > 0) continue;
            if (node.ppid == root_pid || known.count(static_cast<pid_t>(node.ppid)) > 0) {
                known.emplace(node.pid, node.st);
                changed = true;
            }
        }
    }
    tracked.clear();
    for (const auto &kv : known) tracked.push_back(TrackedPid{kv.first, kv.second});
}

// 发信号前核对 start_time 防 PID 复用误杀无关进程。
void signal_tracked_pids(const std::vector<TrackedPid> &tracked, int sig) {
    for (const auto &t : tracked) {
        if (t.pid <= 0 || t.pid == ::getpid()) continue;
        long long ppid_now = -1;
        unsigned long long st_now = 0;
        if (read_pid_ppid_start(t.pid, ppid_now, st_now) && st_now == t.start_time) {
            (void)::kill(t.pid, sig);
        }
    }
}

// 只对已知 tracked pid 非阻塞 waitpid 收割，绝不 waitpid(-1) 误收其它并发 ShellJob 子进程。
void reap_tracked_pids(const std::vector<TrackedPid> &tracked) {
    for (const auto &t : tracked) {
        for (int round = 0; round < 4; ++round) {
            int st = 0;
            if (::waitpid(t.pid, &st, WNOHANG) <= 0) break;
        }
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
                         void *started_userdata = nullptr,
                         libliui_unix_internal_read_gate_fn read_gate = nullptr,
                         void *gate_ud = nullptr) {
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
    if (::pipe2(out_pipe.data(), O_CLOEXEC) != 0) {
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }
    Fd out_read{out_pipe[0]};
    Fd out_write{out_pipe[1]};
    if (::pipe2(err_pipe.data(), O_CLOEXEC) != 0) {
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }
    Fd err_read{err_pipe[0]};
    Fd err_write{err_pipe[1]};
    // UX-09：pipe2(O_CLOEXEC) 已原子设置 close-on-exec，去掉每 spawn 8 次冗余 fcntl。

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
    // UX-09：只过滤敏感 token 并构造指针数组（不深拷字符串、不分配 N 个 string）。
    std::vector<char *> environment;
    environment.reserve(64);
    for (char **entry = environ; entry != nullptr && *entry != nullptr;
         ++entry) {
        const std::string_view text(*entry);
        if (text.starts_with("LIBLIUI_UNIX_TOKEN=") ||
            text.starts_with("LIBLIUI_UNIXD_TOKEN=") ||
            text.starts_with("LIBLIUI_UNIXD_TOKENS=")) {
            continue;
        }
        environment.push_back(*entry);
    }
    environment.push_back(nullptr);
    libliui_unix_internal_cg_create_fn cg_create = nullptr;
    libliui_unix_internal_cg_attach_fn cg_attach = nullptr;
    libliui_unix_internal_cg_release_fn cg_release = nullptr;
    void *cg_ud = nullptr;
    {
        std::lock_guard lock(g_cgroup_hooks.mutex);
        cg_create = g_cgroup_hooks.create_fn;
        cg_attach = g_cgroup_hooks.attach_fn;
        cg_release = g_cgroup_hooks.release_fn;
        cg_ud = g_cgroup_hooks.userdata;
    }
    ManagedCgroup managed_cg;
    managed_cg.create_fn = cg_create;
    managed_cg.release_fn = cg_release;
    managed_cg.userdata = cg_ud;
    char *created_cg = nullptr;
    if (cg_create != nullptr) {
        created_cg = cg_create(cg_ud);
        if (created_cg != nullptr) {
            managed_cg.path = created_cg;
            std::free(created_cg);
            managed_cg.active = true;
        }
    } else {
        created_cg = builtin_cg_create(nullptr);
        if (created_cg != nullptr) {
            managed_cg.path = created_cg;
            std::free(created_cg);
            managed_cg.active = true;
        }
    }

    const int spawn_result = ::posix_spawn(
        &pid, shell.c_str(), &actions, &attributes, argv.data(),
        environment.data());
    destroy_spawn();
    if (spawn_result != 0 || pid <= 0) {
        outcome.result = LIBLIUI_RESULT_PLATFORM;
        return outcome;
    }
    close_if_open(stdin_owner);
    if (managed_cg.active) {
        if (cg_attach != nullptr) {
            cg_attach(managed_cg.path.c_str(), static_cast<std::int32_t>(pid), cg_ud);
        } else {
            builtin_cg_attach(managed_cg.path.c_str(), static_cast<std::int32_t>(pid), nullptr);
        }
    }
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
    std::chrono::steady_clock::time_point orphan_term_at{};
    std::chrono::steady_clock::time_point hard_stop_deadline{};
    std::vector<TrackedPid> tracked;

    ensure_child_subreaper();
    collect_tracked_descendants(pid, tracked);
    int loop_iter = 0;

    // TL-01：循环严格以管道 EOF（out_open/err_open）退出；超时/取消即使主进程已回收
    // 也对进程组与 tracked 孙进程升级 SIGKILL，绝不提前 break 漏杀或误标 truncated。
    while (out_open || err_open) {
        const auto now = std::chrono::steady_clock::now();
        if ((++loop_iter % 3 == 0) || timed_out || stop_requested) {
            collect_tracked_descendants(pid, tracked);
        }
        if (!stop_requested && continue_fn != nullptr &&
            !continue_fn(continue_userdata)) {
            stop_requested = true;
        }
        if (!reaped) {
            const pid_t waited = ::waitpid(pid, &status, WNOHANG);
            if (waited == pid) {
                reaped = true;
                drain_deadline = now + std::chrono::milliseconds(300);
            } else if (waited < 0 && errno != EINTR) {
                reaped = true;
                wait_failed = true;
                drain_deadline = now + std::chrono::milliseconds(300);
            }
        }
        if (!reaped && !timed_out && now >= deadline) {
            timed_out = true;
        }
        if ((timed_out || stop_requested) && !cancel_started) {
            cancel_started = true;
            kill_deadline = now + std::chrono::milliseconds(200);
            kill_process_group(pid, SIGTERM);
            signal_tracked_pids(tracked, SIGTERM);
        }
        if (cancel_started && now >= kill_deadline && !kill_sent) {
            collect_tracked_descendants(pid, tracked);
            kill_process_group(pid, SIGKILL);
            signal_tracked_pids(tracked, SIGKILL);
            kill_sent = true;
            hard_stop_deadline = now + std::chrono::milliseconds(3000);
        }
        if (kill_sent && (out_open || err_open) && now - kill_deadline > std::chrono::milliseconds(500)) {
            signal_tracked_pids(tracked, SIGKILL);
            kill_deadline = now;
        }

        // L3 背压：read_gate 返回 false 时本轮不把对应 fd 放进 poll，暂停读子进程管道。
        const bool out_paused = out_open && read_gate != nullptr && !read_gate(gate_ud, 0);
        const bool err_paused = err_open && read_gate != nullptr && !read_gate(gate_ud, 1);
        static thread_local std::chrono::steady_clock::time_point pause_since{};
        if (out_paused || err_paused) {
            if (pause_since == std::chrono::steady_clock::time_point{}) pause_since = now;
            if (now - pause_since > std::chrono::seconds(10)) {
                stop_requested = true;
            }
        } else {
            pause_since = std::chrono::steady_clock::time_point{};
        }

        // 正常结束（非超时取消）：宽限 300ms 后若 tracked 孙进程仍活持管则主动清理释放管道读 EOF。
        if (reaped && !timed_out && !stop_requested && !kill_sent &&
            (out_open || err_open) && now >= drain_deadline) {
            collect_tracked_descendants(pid, tracked);
            bool any_tracked_alive = false;
            for (const auto &t : tracked) {
                if (t.pid == pid || t.pid <= 0) continue;
                long long pp = -1;
                unsigned long long st = 0;
                if (read_pid_ppid_start(t.pid, pp, st) && st == t.start_time &&
                    ::kill(t.pid, 0) == 0) {
                    any_tracked_alive = true;
                    break;
                }
            }
            if (any_tracked_alive) {
                if (orphan_term_at == std::chrono::steady_clock::time_point{}) {
                    orphan_term_at = now;
                    kill_process_group(pid, SIGTERM);
                    signal_tracked_pids(tracked, SIGTERM);
                    hard_stop_deadline = now + std::chrono::milliseconds(2000);
                } else if (now - orphan_term_at >= std::chrono::milliseconds(200)) {
                    kill_process_group(pid, SIGKILL);
                    signal_tracked_pids(tracked, SIGKILL);
                }
            } else if (!out_paused && !err_paused) {
                // 仅在未处于背压暂停时执行无孙进程清读端（已 drain 完毕）。
                close_if_open(out_read);
                close_if_open(err_read);
                out_open = false;
                err_open = false;
                break;
            }
        }
        if (hard_stop_deadline != std::chrono::steady_clock::time_point{} &&
            now >= hard_stop_deadline && (out_open || err_open)) {
            close_if_open(out_read);
            close_if_open(err_read);
            out_open = false;
            err_open = false;
            break;
        }

        std::array<pollfd, 2> poll_fds{};
        int idx_out = -1;
        int idx_err = -1;
        nfds_t count = 0;
        if (out_open && !out_paused) {
            idx_out = static_cast<int>(count);
            poll_fds[count++] = pollfd{out_read.value, POLLIN | POLLHUP, 0};
        }
        if (err_open && !err_paused) {
            idx_err = static_cast<int>(count);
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
                if (read_gate != nullptr &&
                    !read_gate(gate_ud,
                               stream == LIBLIUI_UNIX_STREAM_STDERR ? 1 : 0)) {
                    return;
                }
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
        if (idx_out >= 0 && out_open && poll_fds[idx_out].revents != 0) {
            drain(out_read, out_open, stdout_capture,
                  LIBLIUI_UNIX_STREAM_STDOUT);
        }
        if (idx_err >= 0 && err_open && poll_fds[idx_err].revents != 0) {
            drain(err_read, err_open, stderr_capture,
                  LIBLIUI_UNIX_STREAM_STDERR);
        }
    }
    if (!reaped) {
        kill_process_group(pid, SIGKILL);
        signal_tracked_pids(tracked, SIGKILL);
        wait_failed = !wait_for_child(pid, &status);
        reaped = true;
    } else {
        kill_process_group(pid, SIGKILL);
        signal_tracked_pids(tracked, SIGKILL);
    }
    reap_tracked_pids(tracked);
    managed_cg.should_kill = timed_out || stop_requested || cancel_started;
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
                                libliui_unix_run_result *out_result,
                                libliui_unix_internal_read_gate_fn read_gate = nullptr,
                                void *gate_ud = nullptr) {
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
                      started_userdata, read_gate, gate_ud);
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
    const std::string shell = bash_command_shell_path();
    std::vector<char *> environment;
    for (char **entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
        const std::string_view text(*entry);
        if (text.starts_with("LIBLIUI_UNIX_TOKEN=") ||
            text.starts_with("LIBLIUI_UNIXD_TOKEN=") ||
            text.starts_with("LIBLIUI_UNIXD_TOKENS=")) continue;
        environment.push_back(*entry);
    }
    environment.push_back(nullptr);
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
#if defined(__linux__) && defined(SYS_close_range)
        (void)::syscall(SYS_close_range, 3u, ~0u, 0u);
#endif
        char *pty_argv[] = {const_cast<char *>(shell.c_str()),
                            const_cast<char *>("-c"),
                            const_cast<char *>(command_copy.c_str()), nullptr};
        ::execve(shell.c_str(), pty_argv, environment.data());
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

void decode_pty_wait_status(int status, libliui_unix_pty_session &session) {
    session.reaped = true;
    if (WIFEXITED(status)) {
        session.exit_code = WEXITSTATUS(status);
        session.term_signal = 0;
    } else if (WIFSIGNALED(status)) {
        session.exit_code = -1;
        session.term_signal = WTERMSIG(status);
    } else {
        session.exit_code = -1;
        session.term_signal = 0;
    }
}

libliui_result try_reap_pty_session(libliui_unix_pty_session &session) {
    if (session.reaped) {
        return LIBLIUI_RESULT_OK;
    }
    int status = 0;
    pid_t waited = 0;
    do {
        waited = ::waitpid(session.pid, &status, WNOHANG);
    } while (waited < 0 && errno == EINTR);
    if (waited == 0) {
        return LIBLIUI_RESULT_OK;
    }
    if (waited < 0) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    decode_pty_wait_status(status, session);
    return LIBLIUI_RESULT_OK;
}

void reset_child_signal_state() {
    sigset_t empty{};
    sigemptyset(&empty);
    (void)::sigprocmask(SIG_SETMASK, &empty, nullptr);
    for (int sig = 1; sig < NSIG; ++sig) {
        if (sig == SIGKILL || sig == SIGSTOP) {
            continue;
        }
        (void)::signal(sig, SIG_DFL);
    }
}

std::string find_executable_path(std::string_view program,
                                 char *const *envp) {
    if (program.empty()) {
        return {};
    }
    if (program.find('/') != std::string_view::npos) {
        return std::string(program);
    }
    std::string_view path;
    if (envp != nullptr) {
        for (char *const *entry = envp; *entry != nullptr; ++entry) {
            const std::string_view value(*entry);
            if (value.size() > 5 && value.substr(0, 5) == "PATH=") {
                path = value.substr(5);
                break;
            }
        }
    }
    if (path.empty()) {
        const char *inherited = std::getenv("PATH");
        if (inherited != nullptr) {
            path = inherited;
        }
    }
    if (path.empty()) {
        path = "/usr/local/bin:/usr/bin:/bin";
    }
    std::string_view rest = path;
    for (;;) {
        const auto colon = rest.find(':');
        std::string_view directory =
            colon == std::string_view::npos ? rest : rest.substr(0, colon);
        if (directory.empty()) {
            directory = ".";
        }
        std::string candidate;
        candidate.reserve(directory.size() + program.size() + 1);
        candidate.append(directory);
        candidate.push_back('/');
        candidate.append(program);
        struct stat info {};
        if (::stat(candidate.c_str(), &info) == 0 &&
            S_ISREG(info.st_mode) &&
            ::access(candidate.c_str(), X_OK) == 0) {
            return candidate;
        }
        if (colon == std::string_view::npos) {
            break;
        }
        rest.remove_prefix(colon + 1);
    }
    return {};
}

bool valid_env_entry(std::string_view entry) {
    const auto equals = entry.find('=');
    return equals != std::string_view::npos && equals != 0;
}

std::expected<std::unique_ptr<libliui_unix_pty_session>, libliui_result>
start_pty_session(const libliui_unix_pty_session_desc &desc) {
    if (!valid_text(desc.program, desc.program_length) ||
        !valid_text(desc.cwd, desc.cwd_length)) {
        return std::unexpected(
            libliui_result(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    const uint32_t rows = desc.rows == 0 ? 24 : desc.rows;
    const uint32_t cols = desc.cols == 0 ? 80 : desc.cols;
    if (rows > 500 || cols > 500) {
        return std::unexpected(
            libliui_result(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }

    std::vector<std::string> argv_storage;
    if (desc.argv != nullptr) {
        if (desc.argv[0] == nullptr || desc.argv[0][0] == '\0') {
            return std::unexpected(
                libliui_result(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        for (const char *const *item = desc.argv; *item != nullptr; ++item) {
            argv_storage.emplace_back(*item);
        }
    } else {
        std::string program =
            desc.program != nullptr && desc.program_length > 0
                ? std::string(desc.program, desc.program_length)
                : pty_shell_path();
        if (program.empty()) {
            program = "/bin/sh";
        }
        argv_storage.push_back(std::move(program));
    }
    std::vector<char *> argv_ptrs;
    argv_ptrs.reserve(argv_storage.size() + 1);
    for (auto &argument : argv_storage) {
        argv_ptrs.push_back(argument.data());
    }
    argv_ptrs.push_back(nullptr);

    const std::string cwd =
        desc.cwd_length > 0 ? std::string(desc.cwd, desc.cwd_length)
                            : std::string();
    if (!cwd.empty()) {
        struct stat info {};
        if (::stat(cwd.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) ||
            ::access(cwd.c_str(), X_OK) != 0) {
            return std::unexpected(
                libliui_result(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
    }

    const bool custom_env = desc.envp != nullptr;
    std::vector<std::string> env_storage;
    std::vector<char *> env_ptrs;
    if (custom_env) {
        for (const char *const *item = desc.envp; *item != nullptr; ++item) {
            const std::string_view value(*item);
            if (!valid_env_entry(value)) {
                return std::unexpected(
                    libliui_result(LIBLIUI_RESULT_INVALID_ARGUMENT));
            }
            env_storage.emplace_back(value);
        }
        env_ptrs.reserve(env_storage.size() + 1);
        for (auto &entry : env_storage) {
            env_ptrs.push_back(entry.data());
        }
        env_ptrs.push_back(nullptr);
    }

    const std::string exec_path = find_executable_path(
        argv_storage.front(), custom_env ? env_ptrs.data() : nullptr);
    if (exec_path.empty() ||
        (exec_path[0] == '/' && ::access(exec_path.c_str(), X_OK) != 0)) {
        errno = ENOENT;
        return std::unexpected(libliui_result(LIBLIUI_RESULT_PLATFORM));
    }

    std::string slave_name;
    const auto master_result = open_pty_master(rows, cols, slave_name);
    if (!master_result) {
        return std::unexpected(libliui_result(LIBLIUI_RESULT_PLATFORM));
    }
    Fd master{*master_result};
    auto session = std::make_unique<libliui_unix_pty_session>();

    int sync_pipe[2] = {-1, -1};
    if (::pipe2(sync_pipe, O_CLOEXEC) != 0) {
        return std::unexpected(libliui_result(LIBLIUI_RESULT_PLATFORM));
    }
    Fd sync_read{sync_pipe[0]};
    Fd sync_write{sync_pipe[1]};

    const pid_t pid = ::fork();
    if (pid < 0) {
        return std::unexpected(libliui_result(LIBLIUI_RESULT_PLATFORM));
    }
    if (pid == 0) {
        (void)::close(sync_read.value);
        sync_read.value = -1;
        (void)::setsid();
        reset_child_signal_state();
        const int slave = ::open(slave_name.c_str(), O_RDWR | O_NOCTTY);
        if (slave < 0) {
            ::_exit(127);
        }
        (void)::ioctl(slave, TIOCSCTTY, 0);
        if (::dup2(slave, STDIN_FILENO) < 0 ||
            ::dup2(slave, STDOUT_FILENO) < 0 ||
            ::dup2(slave, STDERR_FILENO) < 0) {
            ::_exit(127);
        }
        if (slave > STDERR_FILENO) {
            (void)::close(slave);
        }
        if (master.value > STDERR_FILENO &&
            master.value != slave) {
            (void)::close(master.value);
        }
        if (!cwd.empty() && ::chdir(cwd.c_str()) != 0) {
            const char failed = 1;
            (void)::write(sync_write.value, &failed, 1);
            ::_exit(127);
        }
        const char ready = 0;
        (void)::write(sync_write.value, &ready, 1);
        (void)::close(sync_write.value);
        sync_write.value = -1;
#if defined(__linux__) && defined(SYS_close_range)
        (void)::syscall(SYS_close_range, 3u, ~0u, 0u);
#endif
        char *const *exec_env = custom_env ? env_ptrs.data() : environ;
        ::execve(exec_path.c_str(), argv_ptrs.data(), exec_env);
        ::_exit(127);
    }

    (void)::close(sync_write.value);
    sync_write.value = -1;
    char ready_byte = 1;
    ssize_t handshake = 0;
    do {
        handshake = ::read(sync_read.value, &ready_byte, 1);
    } while (handshake < 0 && errno == EINTR);
    if (handshake != 1 || ready_byte != 0) {
        kill_process_group(pid, SIGKILL);
        (void)wait_for_child(pid, nullptr);
        return std::unexpected(libliui_result(LIBLIUI_RESULT_PLATFORM));
    }
    (void)::close(sync_read.value);
    sync_read.value = -1;

    if (!set_nonblocking(master.value)) {
        kill_process_group(pid, SIGKILL);
        (void)wait_for_child(pid, nullptr);
        return std::unexpected(libliui_result(LIBLIUI_RESULT_PLATFORM));
    }
    session->pid = pid;
    session->master_fd = master.value;
    master.value = -1;
    return session;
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
libliui_unix_internal_shell_run_gated(
    const char *command, uint32_t command_length, uint32_t timeout_ms,
    int32_t stdin_fd, libliui_unix_shell_stream_fn callback, void *userdata,
    libliui_unix_shell_continue_fn continue_fn, void *continue_userdata,
    libliui_unix_shell_started_fn started_fn, void *started_userdata,
    libliui_unix_internal_read_gate_fn read_gate, void *gate_ud,
    libliui_unix_run_result *out_result) {
    return run_shell_result(
        command, command_length, timeout_ms, callback, userdata,
        continue_fn, continue_userdata, stdin_fd, started_fn,
        started_userdata, out_result, read_gate, gate_ud);
}

extern "C" void libliui_unix_internal_set_cgroup_hooks(
    libliui_unix_internal_cg_create_fn create_fn,
    libliui_unix_internal_cg_attach_fn attach_fn,
    libliui_unix_internal_cg_release_fn release_fn,
    void *userdata) {
    std::lock_guard lock(g_cgroup_hooks.mutex);
    g_cgroup_hooks.create_fn = create_fn;
    g_cgroup_hooks.attach_fn = attach_fn;
    g_cgroup_hooks.release_fn = release_fn;
    g_cgroup_hooks.userdata = userdata;
}

extern "C" LIBLIUI_UNIX_API void libliui_unix_shell_set_builtin_cgroup_enabled(int enabled) {
    g_cgroup_hooks.builtin_enabled.store(enabled != 0, std::memory_order_relaxed);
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

extern "C" libliui_result
libliui_unix_pty_session_start(const libliui_unix_pty_session_desc *desc,
                               libliui_unix_pty_session **out_session) {
    if (out_session != nullptr) {
        *out_session = nullptr;
    }
    if (desc == nullptr || out_session == nullptr ||
        desc->struct_size < sizeof(*desc)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        auto session = start_pty_session(*desc);
        if (!session) {
            return session.error();
        }
        *out_session = session->release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_unix_pty_session_destroy(libliui_unix_pty_session *session) {
    if (session == nullptr) {
        return;
    }
    if (session->master_fd >= 0) {
        (void)::close(session->master_fd);
        session->master_fd = -1;
    }
    if (!session->reaped) {
        const libliui_result first = try_reap_pty_session(*session);
        if (first == LIBLIUI_RESULT_OK && !session->reaped) {
            kill_process_group(session->pid, SIGTERM);
            const auto deadline =
                std::chrono::steady_clock::now() +
                std::chrono::milliseconds(50);
            bool may_signal = true;
            while (std::chrono::steady_clock::now() < deadline) {
                const libliui_result result =
                    try_reap_pty_session(*session);
                if (result != LIBLIUI_RESULT_OK) {
                    may_signal = false;
                    break;
                }
                if (session->reaped) {
                    break;
                }
                pollfd descriptor{};
                (void)::poll(&descriptor, 0, 5);
            }
            if (!session->reaped && may_signal) {
                kill_process_group(session->pid, SIGKILL);
                int status = 0;
                if (wait_for_child(session->pid, &status)) {
                    decode_pty_wait_status(status, *session);
                }
            }
        }
    }
    delete session;
}

extern "C" int32_t
libliui_unix_pty_session_fd(const libliui_unix_pty_session *session) {
    return session == nullptr ? -1 : session->master_fd;
}

extern "C" int32_t
libliui_unix_pty_session_pid(const libliui_unix_pty_session *session) {
    return session == nullptr ? -1
                              : static_cast<std::int32_t>(session->pid);
}

extern "C" libliui_result
libliui_unix_pty_session_resize(libliui_unix_pty_session *session,
                                uint32_t rows, uint32_t cols) {
    if (session == nullptr || session->master_fd < 0 || rows == 0 ||
        cols == 0 || rows > 500 || cols > 500) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    winsize window{};
    window.ws_row = static_cast<unsigned short>(rows);
    window.ws_col = static_cast<unsigned short>(cols);
    if (::ioctl(session->master_fd, TIOCSWINSZ, &window) != 0) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_unix_pty_session_signal(libliui_unix_pty_session *session,
                                int32_t signal_number) {
    if (session == nullptr || signal_number < 0 || signal_number >= NSIG) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (session->pid <= 0) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (session->reaped) {
        return LIBLIUI_RESULT_OK;
    }
    if (::kill(-session->pid, signal_number) != 0 && errno != ESRCH) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_unix_pty_session_reap(libliui_unix_pty_session *session,
                              libliui_unix_pty_exit *out_exit) {
    if (session == nullptr || out_exit == nullptr ||
        out_exit->struct_size < sizeof(*out_exit)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_exit->exited = false;
    out_exit->exit_code = -1;
    out_exit->term_signal = 0;
    const libliui_result result = try_reap_pty_session(*session);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (session->reaped) {
        out_exit->exited = true;
        out_exit->exit_code = session->exit_code;
        out_exit->term_signal = session->term_signal;
    }
    return LIBLIUI_RESULT_OK;
}
