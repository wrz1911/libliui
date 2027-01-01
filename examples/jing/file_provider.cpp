#include "file_provider.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <linux/openat2.h>
#include <optional>
#include <mutex>
#include <span>
#include <vector>
#include <system_error>
#include <sys/file.h>
#include <sys/random.h>
#include <sys/syscall.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

#include "libliui/unix/unix.hpp"

namespace jing {

namespace {

FileError filesystem_error(const std::error_code &error) {
    return FileError{LIBLIUI_RESULT_PLATFORM, error.value(),
                     error.message()};
}

FileError remote_error(const libliui::native::Error &error) {
    return FileError{error.code, 0, std::string(error.message)};
}

FileError invalid_path() {
    return FileError{LIBLIUI_RESULT_INVALID_ARGUMENT, 0,
                     "invalid path"};
}

bool valid_path(std::string_view path) {
    return !path.empty() &&
           path.find('\0') == std::string_view::npos;
}

FileError platform_file_error(int error) {
    return FileError{LIBLIUI_RESULT_PLATFORM, error,
                     std::strerror(error)};
}

// Sibling temporary path: rename(2) must stay inside one filesystem and the
// pid + counter suffix keeps concurrent editors of the same file apart.
std::string temp_path_for(std::string_view path) {
    static std::atomic<std::uint64_t> counter{0};
    static std::atomic<std::uint64_t> fallback{0};
    std::uint64_t random = 0;
    ssize_t got = -1;
    do {
        got = ::getrandom(&random, sizeof(random), 0);
    } while (got < 0 && errno == EINTR);
    if (got != static_cast<ssize_t>(sizeof(random))) {
        random = fallback.fetch_add(
                     0x9e3779b97f4a7c15ull, std::memory_order_relaxed) ^
                 static_cast<std::uint64_t>(::getpid());
    }
    std::string temp(path);
    temp += ".jing-tmp-";
    temp += std::to_string(static_cast<long long>(::getpid()));
    temp += "-";
    temp += std::to_string(counter.fetch_add(1, std::memory_order_relaxed));
    char suffix[24];
    std::snprintf(suffix, sizeof(suffix), "-%016llx",
                  static_cast<unsigned long long>(random));
    temp += suffix;
    return temp;
}

std::string parent_directory(const std::string &path) {
    const std::size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) {
        return ".";
    }
    return slash == 0 ? std::string("/") : path.substr(0, slash);
}

std::string base_name(const std::string &path) {
    const std::size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) {
        return path;
    }
    return path.substr(slash + 1);
}

std::expected<std::string, FileError>
relative_under(std::string_view root, std::string_view path) {
    if (!valid_path(root) || !valid_path(path)) {
        return std::unexpected(invalid_path());
    }
    const std::filesystem::path root_path(root);
    const std::filesystem::path target(path);
    if (!root_path.is_absolute() || !target.is_absolute()) {
        return std::unexpected(FileError{
            LIBLIUI_RESULT_INVALID_ARGUMENT, EINVAL,
            "beneath 路径要求绝对 root 和 path"});
    }
    const std::filesystem::path relative =
        target.lexically_relative(root_path);
    if (relative.empty()) {
        return std::unexpected(FileError{
            LIBLIUI_RESULT_INVALID_ARGUMENT, EINVAL,
            "目标不在工作区根内"});
    }
    const std::string text = relative.generic_string();
    if (text == ".." || text.starts_with("../")) {
        return std::unexpected(FileError{
            LIBLIUI_RESULT_INVALID_ARGUMENT, EINVAL,
            "目标不在工作区根内"});
    }
    return text;
}

std::uint64_t content_hash(std::span<const std::uint8_t> data) {
    std::uint64_t hash = 1469598103934665603ull;
    for (const std::uint8_t byte : data) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    return hash;
}

bool same_file_version(const FileStat &left, const FileStat &right) {
    return left.size == right.size &&
           left.mtime_ms == right.mtime_ms &&
           left.inode == right.inode &&
           left.device == right.device &&
           left.ctime_ms == right.ctime_ms &&
           left.mtime_ns == right.mtime_ns;
}

std::expected<void, FileError>
replace_in_directory(int dir_fd, const std::string &target_name,
                     std::span<const std::uint8_t> data,
                     std::uint32_t mode,
                     const FileStat *expected = nullptr) {
    if (target_name.empty()) {
        return std::unexpected(FileError{
            LIBLIUI_RESULT_INVALID_ARGUMENT, EINVAL,
            "替换目标没有文件名"});
    }
    std::string temp_name;
    int fd = -1;
    for (int attempt = 0; attempt < 8 && fd < 0; ++attempt) {
        temp_name = base_name(temp_path_for(target_name));
        fd = ::openat(dir_fd, temp_name.c_str(),
                      O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                      0600);
        if (fd < 0 && errno != EEXIST) {
            return std::unexpected(platform_file_error(errno));
        }
    }
    if (fd < 0) {
        return std::unexpected(platform_file_error(errno));
    }
    auto discard = [&](int error) -> std::expected<void, FileError> {
        if (fd >= 0) {
            const int saved = errno;
            (void)::close(fd);
            fd = -1;
            errno = saved;
        }
        (void)::unlinkat(dir_fd, temp_name.c_str(), 0);
        return std::unexpected(platform_file_error(error));
    };
    std::size_t written = 0;
    while (written < data.size()) {
        const std::size_t remaining = data.size() - written;
        const std::size_t chunk = std::min<std::size_t>(remaining, 1u << 20);
        const ssize_t step = ::write(fd, data.data() + written, chunk);
        if (step < 0) {
            if (errno == EINTR) {
                continue;
            }
            return discard(errno);
        }
        if (step == 0) {
            return discard(EIO);
        }
        written += static_cast<std::size_t>(step);
    }
    if ((mode & 07777u) != 0 &&
        ::fchmod(fd, static_cast<mode_t>(mode & 07777u)) != 0) {
        return discard(errno);
    }
    if (::fsync(fd) != 0) {
        return discard(errno);
    }
    if (::close(fd) != 0) {
        const int error = errno;
        fd = -1;
        (void)::unlinkat(dir_fd, temp_name.c_str(), 0);
        return std::unexpected(platform_file_error(error));
    }
    fd = -1;
    // TL-08：紧贴 renameat 前最后复核目标 fstat 版本，封住 fsync/close 到 rename 之间的覆盖窗口。
    if (expected != nullptr && expected->inode != 0) {
        struct stat st_now {};
        bool same = false;
        if (::fstatat(dir_fd, target_name.c_str(), &st_now,
                      AT_SYMLINK_NOFOLLOW) == 0) {
            FileStat cur{};
            cur.size = static_cast<std::uint64_t>(st_now.st_size);
            cur.inode = static_cast<std::uint64_t>(st_now.st_ino);
            cur.device = static_cast<std::uint64_t>(st_now.st_dev);
            cur.mtime_ms = static_cast<std::int64_t>(st_now.st_mtim.tv_sec) * 1000 +
                           static_cast<std::int64_t>(st_now.st_mtim.tv_nsec / 1000000);
            cur.ctime_ms = static_cast<std::int64_t>(st_now.st_ctim.tv_sec) * 1000 +
                           static_cast<std::int64_t>(st_now.st_ctim.tv_nsec / 1000000);
            cur.mtime_ns = static_cast<std::int64_t>(st_now.st_mtim.tv_sec) * 1000000000 +
                           static_cast<std::int64_t>(st_now.st_mtim.tv_nsec);
            same = same_file_version(cur, *expected);
        }
        if (!same) {
            (void)::unlinkat(dir_fd, temp_name.c_str(), 0);
            return std::unexpected(FileError{
                LIBLIUI_RESULT_INVALID_STATE, ESTALE,
                "文件在 rename 前已被其他写入修改，拒绝覆盖"});
        }
    }
    if (::renameat(dir_fd, temp_name.c_str(), dir_fd,
                   target_name.c_str()) != 0) {
        const int error = errno;
        (void)::unlinkat(dir_fd, temp_name.c_str(), 0);
        return std::unexpected(platform_file_error(error));
    }
    if (::fsync(dir_fd) != 0) {
        return std::unexpected(platform_file_error(errno));
    }
    return {};
}

std::string lock_key_hex(std::string_view key) {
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

// Shared per-user lock directory (0700). Falls back to /tmp with the uid in
// the name when XDG_RUNTIME_DIR is unset (cron/CI). The ownership/mode
// check refuses a pre-created directory owned by another user.
std::string lock_directory() {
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
        !S_ISDIR(info.st_mode) ||
        info.st_uid != ::geteuid() ||
        (info.st_mode & 0777) != 0700) {
        return {};
    }
    return directory;
}

std::expected<int, FileError> acquire_path_flock(std::string_view key) {
    const std::string directory = lock_directory();
    if (directory.empty()) {
        return std::unexpected(FileError{
            LIBLIUI_RESULT_PLATFORM, EACCES,
            "cannot create lock directory for " + std::string(key)});
    }
    const std::string lock_path =
        directory + "/edit-" + lock_key_hex(key) + ".lock";
    const int lock_fd =
        ::open(lock_path.c_str(),
               O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (lock_fd < 0) {
        return std::unexpected(platform_file_error(errno));
    }
    for (;;) {
        if (::flock(lock_fd, LOCK_EX) == 0) {
            return lock_fd;
        }
        if (errno == EINTR) {
            continue;
        }
        const int error = errno;
        (void)::close(lock_fd);
        return std::unexpected(platform_file_error(error));
    }
}

class FlockEditLock final : public FileEditLock {
public:
    explicit FlockEditLock(int fd) : fd_(fd) {}
    FlockEditLock(const FlockEditLock &) = delete;
    FlockEditLock &operator=(const FlockEditLock &) = delete;
    ~FlockEditLock() override {
        if (fd_ >= 0) {
            (void)::flock(fd_, LOCK_UN);
            (void)::close(fd_);
        }
    }

private:
    int fd_ = -1;
};


// R8③：RemoteFileProvider 常驻多路复用连接池（默认 4 条，JING_REMOTE_UNIXD_POOL_SIZE 可配 4~8）。
// 每条底层 libliui_unix_client 自身已是线程安全多路复用连接；文件/锁句柄绑定其中一条连接（句柄亲和），
// 持 shared_ptr<ServiceClient> 保证句柄存活期间该池连接不被销毁。
class RemotePool {
public:
    explicit RemotePool(std::string socket_path) : socket_path_(std::move(socket_path)) {}

    std::size_t target_size() const {
        const char *env = std::getenv("JING_REMOTE_UNIXD_POOL_SIZE");
        if (env != nullptr && *env != '\0') {
            long v = std::strtol(env, nullptr, 10);
            if (v >= 4 && v <= 8) return static_cast<std::size_t>(v);
        }
        return 4;
    }

    std::shared_ptr<libliui::native::ServiceClient> acquire() {
        std::lock_guard lock(mutex_);
        if (clients_.empty()) {
            const std::size_t want = target_size();
            for (std::size_t i = 0; i < want; ++i) {
                auto c = libliui::native::ServiceClient::connect(socket_path_);
                if (c) {
                    (void)c->set_timeout_ms(15000);
                    clients_.push_back(std::make_shared<libliui::native::ServiceClient>(std::move(*c)));
                } else if (clients_.empty() && i == 0) {
                    last_error_ = c.error().message;
                }
            }
        }
        if (clients_.empty()) return nullptr;
        const std::size_t idx = rr_.fetch_add(1, std::memory_order_relaxed) % clients_.size();
        return clients_[idx];
    }

    std::string last_error() const {
        std::lock_guard lock(mutex_);
        return last_error_.empty() ? std::string("cannot connect unixd pool") : last_error_;
    }

private:
    std::string socket_path_;
    mutable std::mutex mutex_;
    std::vector<std::shared_ptr<libliui::native::ServiceClient>> clients_;
    std::atomic<std::size_t> rr_{0};
    std::string last_error_;
};

std::expected<std::pair<nlohmann::json, std::string>, FileError>
pool_call_binary(const libliui::native::ServiceClient &client,
                 const nlohmann::json &request,
                 std::string_view payload = {}) {
    const std::string js = request.dump();
    char *out_json = nullptr;
    std::uint32_t out_json_len = 0;
    uint8_t *out_bytes = nullptr;
    std::uint32_t out_bytes_len = 0;
    errno = 0;
    const libliui_result rc = libliui_unix_client_request_binary(
        client.native_handle(), js.data(), static_cast<std::uint32_t>(js.size()),
        reinterpret_cast<const uint8_t *>(payload.data()),
        static_cast<std::uint32_t>(payload.size()),
        &out_json, &out_json_len, &out_bytes, &out_bytes_len);
    const int saved_errno = errno;
    if (rc != LIBLIUI_RESULT_OK) {
        if (out_json != nullptr) libliui_unix_text_destroy(out_json);
        if (out_bytes != nullptr) libliui_unix_text_destroy(reinterpret_cast<char *>(out_bytes));
        errno = saved_errno;
        std::string msg = (saved_errno == ETIMEDOUT)
            ? std::string("request timed out")
            : std::string(libliui_unix_result_message(rc));
        return std::unexpected(FileError{rc, saved_errno, std::move(msg)});
    }
    try {
        std::string_view jview(out_json != nullptr ? out_json : "",
                               static_cast<std::size_t>(out_json_len));
        nlohmann::json parsed = nlohmann::json::parse(jview);
        std::string body(out_bytes != nullptr ? reinterpret_cast<const char *>(out_bytes) : "",
                         static_cast<std::size_t>(out_bytes_len));
        if (out_json != nullptr) libliui_unix_text_destroy(out_json);
        if (out_bytes != nullptr) libliui_unix_text_destroy(reinterpret_cast<char *>(out_bytes));
        return std::make_pair(std::move(parsed), std::move(body));
    } catch (...) {
        if (out_json != nullptr) libliui_unix_text_destroy(out_json);
        if (out_bytes != nullptr) libliui_unix_text_destroy(reinterpret_cast<char *>(out_bytes));
        return std::unexpected(FileError{LIBLIUI_RESULT_INTERNAL, 0,
                                         "invalid binary response JSON"});
    }
}

class RemoteEditLock final : public FileEditLock {
public:
    RemoteEditLock(std::shared_ptr<libliui::native::ServiceClient> client,
                   std::uint64_t handle)
        : client_(std::move(client)), handle_(handle) {}
    RemoteEditLock(const RemoteEditLock &) = delete;
    RemoteEditLock &operator=(const RemoteEditLock &) = delete;
    ~RemoteEditLock() override {
        if (handle_ != 0 && client_) {
            nlohmann::json request;
            request["op"] = "file.unlock";
            request["handle"] = handle_;
            (void)client_->request_json(request.dump());
        }
    }

private:
    std::shared_ptr<libliui::native::ServiceClient> client_;
    std::uint64_t handle_ = 0;
};

class LocalFileHandle final : public FileHandle {
public:
    explicit LocalFileHandle(libliui::native::File file)
        : file_(std::move(file)) {}

    LocalFileHandle(const LocalFileHandle &) = delete;
    LocalFileHandle &operator=(const LocalFileHandle &) = delete;
    LocalFileHandle(LocalFileHandle &&) = default;
    LocalFileHandle &operator=(LocalFileHandle &&) = default;

    [[nodiscard]] std::expected<FileReadResult, FileError>
    read(std::uint64_t offset, std::uint32_t capacity) const override {
        return file_.read(offset, capacity);
    }

    [[nodiscard]] std::expected<std::uint32_t, FileError>
    write(std::uint64_t offset,
          std::span<const std::uint8_t> bytes) const override {
        return file_.write(offset, bytes);
    }

    [[nodiscard]] std::expected<void, FileError>
    truncate(std::uint64_t length) const override {
        return file_.truncate(length);
    }

    [[nodiscard]] std::expected<FileStat, FileError>
    stat() const override {
        return file_.stat();
    }

    [[nodiscard]] std::expected<void, FileError>
    sync(bool data_only) const override {
        return file_.sync(data_only);
    }

private:
    libliui::native::File file_;
};

class RemoteFileHandle final : public FileHandle {
public:
    RemoteFileHandle(std::shared_ptr<libliui::native::ServiceClient> client,
                     libliui::native::RemoteFile file)
        : client_(std::move(client)), file_(std::move(file)) {}

    RemoteFileHandle(const RemoteFileHandle &) = delete;
    RemoteFileHandle &operator=(const RemoteFileHandle &) = delete;
    RemoteFileHandle(RemoteFileHandle &&) = default;
    RemoteFileHandle &operator=(RemoteFileHandle &&) = default;

    [[nodiscard]] std::expected<FileReadResult, FileError>
    read(std::uint64_t offset, std::uint32_t capacity) const override {
        return file_.read(offset, capacity);
    }

    [[nodiscard]] std::expected<std::uint32_t, FileError>
    write(std::uint64_t offset,
          std::span<const std::uint8_t> bytes) const override {
        return file_.write(offset, bytes);
    }

    [[nodiscard]] std::expected<void, FileError>
    truncate(std::uint64_t length) const override {
        return file_.truncate(length);
    }

    [[nodiscard]] std::expected<FileStat, FileError>
    stat() const override {
        return file_.stat();
    }

    [[nodiscard]] std::expected<void, FileError>
    sync(bool data_only) const override {
        return file_.sync(data_only);
    }

private:
    // client_ 先声明后析构，保证 file_ 析构发送 file.close 时底层多路复用连接仍存活。
    std::shared_ptr<libliui::native::ServiceClient> client_;
    libliui::native::RemoteFile file_;
};

} // namespace

std::expected<std::unique_ptr<FileHandle>, FileError>
LocalFileProvider::open(std::string_view path,
                        FileOpenOptions options) const {
    auto file = libliui::native::File::open(path, options);
    if (!file) {
        return std::unexpected(file.error());
    }
    return std::unique_ptr<FileHandle>(
        std::make_unique<LocalFileHandle>(std::move(*file)));
}

std::expected<std::unique_ptr<FileHandle>, FileError>
LocalFileProvider::open_beneath(std::string_view root,
                                std::string_view path,
                                FileOpenOptions options) const {
    auto relative = relative_under(root, path);
    if (!relative) {
        return std::unexpected(relative.error());
    }
    auto file = libliui::native::File::open_beneath(
        root, *relative, options);
    if (!file) {
        return std::unexpected(file.error());
    }
    return std::unique_ptr<FileHandle>(
        std::make_unique<LocalFileHandle>(std::move(*file)));
}

std::expected<DirectoryListing, FileError>
LocalFileProvider::list(std::string_view path,
                        std::uint32_t limit) const {
    auto directory = libliui::native::Directory::open(path);
    if (!directory) {
        return std::unexpected(directory.error());
    }
    DirectoryListing listing;
    for (;;) {
        const auto entry = directory->next();
        if (!entry) {
            return std::unexpected(entry.error());
        }
        if (!*entry) {
            break;
        }
        if (listing.entries.size() >= limit) {
            listing.truncated = true;
            break;
        }
        listing.entries.push_back(std::move(**entry));
    }
    return listing;
}

std::expected<std::string, FileError>
LocalFileProvider::canonical_path(std::string_view path) const {
    if (!valid_path(path)) {
        return std::unexpected(invalid_path());
    }
    try {
        std::filesystem::path resolved(path);
        std::error_code error;
        if (resolved.is_relative()) {
            const auto base = std::filesystem::current_path(error);
            if (error) {
                return std::unexpected(filesystem_error(error));
            }
            resolved = base / resolved;
        }
        resolved = std::filesystem::weakly_canonical(resolved, error);
        if (error) {
            return std::unexpected(filesystem_error(error));
        }
        return resolved.string();
    } catch (const std::filesystem::filesystem_error &error) {
        return std::unexpected(filesystem_error(error.code()));
    }
}

std::expected<void, FileError>
LocalFileProvider::replace(std::string_view path,
                           std::span<const std::uint8_t> data,
                           std::uint32_t mode) const {
    if (!valid_path(path)) {
        return std::unexpected(invalid_path());
    }
    const std::string target(path);
    const int dir_fd = ::open(
        parent_directory(target).c_str(),
        O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dir_fd < 0) {
        return std::unexpected(platform_file_error(errno));
    }
    const auto result =
        replace_in_directory(dir_fd, base_name(target), data, mode);
    (void)::close(dir_fd);
    return result;
}

std::expected<void, FileError>
LocalFileProvider::replace_checked(std::string_view path,
                                   std::span<const std::uint8_t> data,
                                   std::uint32_t mode,
                                   const FileStat &expected) const {
    if (!valid_path(path)) {
        return std::unexpected(invalid_path());
    }
    const std::string target(path);
    const int dir_fd = ::open(
        parent_directory(target).c_str(),
        O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dir_fd < 0) {
        return std::unexpected(platform_file_error(errno));
    }
    const auto result =
        replace_in_directory(dir_fd, base_name(target), data, mode, &expected);
    (void)::close(dir_fd);
    return result;
}

static std::expected<void, FileError>
replace_beneath_impl(std::string_view root, std::string_view path,
                     std::span<const std::uint8_t> data, std::uint32_t mode,
                     const FileStat *expected) {
    auto relative = relative_under(root, path);
    if (!relative) {
        return std::unexpected(relative.error());
    }
    const std::filesystem::path relative_path(*relative);
    const std::string target_name = relative_path.filename().string();
    const std::filesystem::path parent = relative_path.parent_path();
    const std::string root_string(root);
    struct open_how root_how {};
    root_how.flags =
        static_cast<std::uint64_t>(O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    root_how.mode = 0;
    root_how.resolve = RESOLVE_NO_SYMLINKS;
    const int root_fd = static_cast<int>(::syscall(
        SYS_openat2, AT_FDCWD, root_string.c_str(), &root_how,
        sizeof(root_how)));
    if (root_fd < 0) {
        return std::unexpected(platform_file_error(errno));
    }
    int dir_fd = -1;
    if (parent.empty() || parent == ".") {
        dir_fd = ::dup(root_fd);
    } else {
        struct open_how parent_how {};
        parent_how.flags = static_cast<std::uint64_t>(
            O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        parent_how.mode = 0;
        parent_how.resolve =
            RESOLVE_BENEATH | RESOLVE_NO_MAGICLINKS | RESOLVE_NO_SYMLINKS;
        dir_fd = static_cast<int>(::syscall(
            SYS_openat2, root_fd, parent.string().c_str(), &parent_how,
            sizeof(parent_how)));
    }
    if (dir_fd < 0) {
        const int error = errno;
        (void)::close(root_fd);
        return std::unexpected(platform_file_error(error));
    }
    (void)::close(root_fd);
    const auto result =
        replace_in_directory(dir_fd, target_name, data, mode, expected);
    (void)::close(dir_fd);
    return result;
}

std::expected<void, FileError>
LocalFileProvider::replace_beneath(std::string_view root,
                                   std::string_view path,
                                   std::span<const std::uint8_t> data,
                                   std::uint32_t mode) const {
    auto relative = relative_under(root, path);
    if (!relative) {
        return std::unexpected(relative.error());
    }
    const std::filesystem::path relative_path(*relative);
    const std::string target_name = relative_path.filename().string();
    const std::filesystem::path parent = relative_path.parent_path();
    const std::string root_string(root);
    struct open_how root_how {};
    root_how.flags =
        static_cast<std::uint64_t>(O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    root_how.mode = 0;
    root_how.resolve = RESOLVE_NO_SYMLINKS;
    const int root_fd = static_cast<int>(::syscall(
        SYS_openat2, AT_FDCWD, root_string.c_str(), &root_how,
        sizeof(root_how)));
    if (root_fd < 0) {
        return std::unexpected(platform_file_error(errno));
    }
    int dir_fd = -1;
    if (parent.empty() || parent == ".") {
        dir_fd = ::dup(root_fd);
    } else {
        struct open_how parent_how {};
        parent_how.flags = static_cast<std::uint64_t>(
            O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        parent_how.mode = 0;
        parent_how.resolve =
            RESOLVE_BENEATH | RESOLVE_NO_MAGICLINKS | RESOLVE_NO_SYMLINKS;
        dir_fd = static_cast<int>(::syscall(
            SYS_openat2, root_fd, parent.string().c_str(), &parent_how,
            sizeof(parent_how)));
    }
    if (dir_fd < 0) {
        const int error = errno;
        (void)::close(root_fd);
        return std::unexpected(platform_file_error(error));
    }
    (void)::close(root_fd);
    return replace_beneath_impl(root, path, data, mode, nullptr);
}

std::expected<void, FileError>
LocalFileProvider::replace_beneath_checked(
    std::string_view root, std::string_view path,
    std::span<const std::uint8_t> data, std::uint32_t mode,
    const FileStat &expected, std::uint64_t expected_hash) const {
    if (expected.inode == 0) {
        return replace_beneath_impl(root, path, data, mode, &expected);
    }
    auto relative = relative_under(root, path);
    if (!relative) {
        return std::unexpected(relative.error());
    }
    libliui::native::FileOpenOptions options;
    options.read = true;
    options.no_symlinks = true;
    auto file = libliui::native::File::open_beneath(
        root, *relative, options);
    if (!file) {
        return std::unexpected(file.error());
    }
    const auto stat = file->stat();
    if (!stat || !same_file_version(*stat, expected)) {
        return std::unexpected(FileError{
            LIBLIUI_RESULT_INVALID_STATE, ESTALE,
            "文件在编辑期间已被修改"});
    }
    std::string content;
    std::uint64_t offset = 0;
    for (;;) {
        const auto chunk = file->read(offset, 1u << 20);
        if (!chunk) {
            return std::unexpected(chunk.error());
        }
        content.append(chunk->data);
        offset += chunk->data.size();
        if (content.size() > expected.size) {
            return std::unexpected(FileError{
                LIBLIUI_RESULT_INVALID_STATE, ESTALE,
                "文件在编辑期间已被修改"});
        }
        if (chunk->eof || chunk->data.empty()) {
            break;
        }
    }
    const auto hash = content_hash(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t *>(content.data()),
        content.size()));
    if (hash != expected_hash) {
        return std::unexpected(FileError{
            LIBLIUI_RESULT_INVALID_STATE, ESTALE,
            "文件内容在编辑期间已被修改"});
    }
    return replace_beneath(root, path, data, mode);
}

namespace {

std::shared_ptr<RemotePool> pool_of(const std::shared_ptr<void> &p) {
    return std::static_pointer_cast<RemotePool>(p);
}

} // namespace

RemoteFileProvider::RemoteFileProvider(std::string socket_path)
    : socket_path_(std::move(socket_path)),
      pool_(std::make_shared<RemotePool>(socket_path_)) {}

std::expected<std::unique_ptr<FileHandle>, FileError>
RemoteFileProvider::open(std::string_view path,
                         FileOpenOptions options) const {
    auto client = pool_of(pool_)->acquire();
    if (!client) {
        return std::unexpected(FileError{LIBLIUI_RESULT_PLATFORM, 0, pool_of(pool_)->last_error()});
    }
    auto file = libliui::native::RemoteFile::open(*client, path, options);
    if (!file) {
        return std::unexpected(file.error());
    }
    return std::unique_ptr<FileHandle>(std::make_unique<RemoteFileHandle>(
        client, std::move(*file)));
}

std::expected<std::unique_ptr<FileHandle>, FileError>
RemoteFileProvider::open_beneath(std::string_view root,
                                 std::string_view path,
                                 FileOpenOptions options) const {
    auto relative = relative_under(root, path);
    if (!relative) {
        return std::unexpected(relative.error());
    }
    auto client = pool_of(pool_)->acquire();
    if (!client) {
        return std::unexpected(FileError{LIBLIUI_RESULT_PLATFORM, 0, pool_of(pool_)->last_error()});
    }
    auto file = libliui::native::RemoteFile::open_beneath(
        *client, root, *relative, options);
    if (!file) {
        return std::unexpected(file.error());
    }
    return std::unique_ptr<FileHandle>(std::make_unique<RemoteFileHandle>(
        client, std::move(*file)));
}

std::expected<DirectoryListing, FileError>
RemoteFileProvider::list(std::string_view path,
                         std::uint32_t limit) const {
    // UX-07：单次 fs.list_batch RPC 完成整目录列表（替代原 open + N+1 next + close 共 N+3 次 RPC）。
    auto client = pool_of(pool_)->acquire();
    if (!client) {
        return std::unexpected(FileError{LIBLIUI_RESULT_PLATFORM, 0, pool_of(pool_)->last_error()});
    }
    const std::uint32_t lim = limit == 0 ? 4096u : std::min<std::uint32_t>(limit, 16384u);
    nlohmann::json req = {{"op", "fs.list_batch"}, {"path", std::string(path)}, {"limit", lim}};
    auto res = pool_call_binary(*client, req);
    if (!res) return std::unexpected(res.error());
    DirectoryListing listing;
    try {
        for (const auto &e : res->first.value("entries", nlohmann::json::array())) {
            const std::size_t off = e.value("offset", static_cast<std::size_t>(0));
            const std::size_t len = e.value("length", static_cast<std::size_t>(0));
            if (off + len > res->second.size()) continue;
            DirectoryEntry de;
            de.name.assign(res->second.data() + off, len);
            de.kind = e.value("kind", static_cast<std::uint32_t>(LIBLIUI_UNIX_FILE_OTHER));
            listing.entries.push_back(std::move(de));
        }
        listing.truncated = res->first.value("truncated", false);
    } catch (...) {
        return std::unexpected(FileError{LIBLIUI_RESULT_INTERNAL, 0, "invalid fs.list_batch response"});
    }
    return listing;
}

std::expected<void, FileError>
RemoteFileProvider::replace(std::string_view path,
                            std::span<const std::uint8_t> data,
                            std::uint32_t mode) const {
    if (!valid_path(path)) {
        return std::unexpected(invalid_path());
    }
    auto client = pool_of(pool_)->acquire();
    if (!client) {
        return std::unexpected(FileError{LIBLIUI_RESULT_PLATFORM, 0, pool_of(pool_)->last_error()});
    }
    std::string temp;
    libliui::native::FileOpenOptions options;
    options.read = false;
    options.write = true;
    options.create = true;
    options.truncate = true;
    options.exclusive = true;
    options.nofollow = true;
    options.no_symlinks = true;
    std::optional<libliui::native::RemoteFile> file;
    FileError last_open_error;
    for (int attempt = 0; attempt < 8 && !file; ++attempt) {
        temp = temp_path_for(path);
        auto opened = libliui::native::RemoteFile::open(*client, temp, options);
        if (!opened) {
            last_open_error = opened.error();
            if (last_open_error.system_error == EEXIST) continue;
            return std::unexpected(last_open_error);
        }
        file.emplace(std::move(*opened));
    }
    if (!file) return std::unexpected(last_open_error);
    auto remove_temp = [&]() {
        nlohmann::json request = {{"op", "file.remove"}, {"path", temp}};
        (void)client->request_json(request.dump());
    };
    std::size_t offset = 0;
    constexpr std::size_t chunk = 4u * 1024u * 1024u;
    while (offset < data.size()) {
        const std::size_t take = std::min<std::size_t>(chunk, data.size() - offset);
        auto written = file->write(offset, data.subspan(offset, take));
        if (!written || *written == 0) {
            const FileError error = written
                ? FileError{LIBLIUI_RESULT_INTERNAL, 0, "short write to temporary file"}
                : written.error();
            file.reset();
            remove_temp();
            return std::unexpected(error);
        }
        offset += *written;
    }
    auto synced = file->sync(false);
    if (!synced) {
        const FileError error = synced.error();
        file.reset();
        remove_temp();
        return std::unexpected(error);
    }
    file.reset();
    nlohmann::json request = {{"op", "file.rename"}, {"from", temp}, {"to", std::string(path)}};
    if ((mode & 07777u) != 0) request["mode"] = static_cast<std::uint32_t>(mode & 07777u);
    const auto renamed = client->request_json(request.dump());
    if (!renamed) {
        remove_temp();
        return std::unexpected(remote_error(renamed.error()));
    }
    return {};
}

std::expected<void, FileError>
RemoteFileProvider::replace_checked(
    std::string_view path, std::span<const std::uint8_t> data,
    std::uint32_t mode, const FileStat &expected) const {
    // 走 stage + commit（commit 在 renameat 前原子校验 expected 元数据），消除 rename 覆盖窗口。
    if (!expected.inode) return replace(path, data, mode);
    std::filesystem::path p(path);
    return replace_beneath_checked(p.parent_path().string(), p.filename().string(),
                                   data, mode, expected, 0);
}

std::expected<void, FileError>
RemoteFileProvider::replace_beneath_checked(
    std::string_view root, std::string_view path,
    std::span<const std::uint8_t> data, std::uint32_t mode,
    const FileStat &expected, std::uint64_t expected_hash) const {
    auto relative = relative_under(root, path);
    if (!relative) return std::unexpected(relative.error());
    auto client = pool_of(pool_)->acquire();
    if (!client) {
        return std::unexpected(FileError{LIBLIUI_RESULT_PLATFORM, 0, pool_of(pool_)->last_error()});
    }
    nlohmann::json stage = {{"op", "file.stage"}, {"root", std::string(root)}, {"path", *relative}};
    const auto staged = client->request_json(stage.dump());
    if (!staged) return std::unexpected(remote_error(staged.error()));
    std::uint64_t handle = 0;
    try {
        const nlohmann::json result = nlohmann::json::parse(*staged);
        if (!result.is_object() || !result.contains("handle") || !result["handle"].is_number_unsigned()) {
            return std::unexpected(FileError{LIBLIUI_RESULT_INTERNAL, 0, "invalid file.stage response"});
        }
        handle = result["handle"].get<std::uint64_t>();
    } catch (...) {
        return std::unexpected(FileError{LIBLIUI_RESULT_INTERNAL, 0, "invalid file.stage response"});
    }
    std::optional<libliui::native::RemoteFile> file;
    {
        auto adopted = libliui::native::RemoteFile::adopt(*client, handle);
        if (!adopted) return std::unexpected(adopted.error());
        file.emplace(std::move(*adopted));
    }
    std::size_t offset = 0;
    constexpr std::size_t chunk = 4u * 1024u * 1024u;
    while (offset < data.size()) {
        const std::size_t take = std::min<std::size_t>(chunk, data.size() - offset);
        auto written = file->write(offset, data.subspan(offset, take));
        if (!written || *written == 0) {
            file.reset();
            nlohmann::json close_req = {{"op", "file.close"}, {"handle", handle}};
            (void)client->request_json(close_req.dump());
            return std::unexpected(written
                ? FileError{LIBLIUI_RESULT_INTERNAL, 0, "short write to staged file"}
                : written.error());
        }
        offset += *written;
    }
    auto synced = file->sync(false);
    if (!synced) return std::unexpected(synced.error());
    nlohmann::json commit = {{"op", "file.commit"}, {"handle", handle}};
    if ((mode & 07777u) != 0) commit["mode"] = static_cast<std::uint32_t>(mode & 07777u);
    if (expected.inode != 0) {
        commit["expected_inode"] = expected.inode;
        commit["expected_device"] = expected.device;
        commit["expected_size"] = expected.size;
        commit["expected_ctime_ms"] = expected.ctime_ms;
        commit["expected_mtime_ns"] = expected.mtime_ns;
        commit["expected_hash"] = expected_hash;
    }
    const auto committed = client->request_json(commit.dump());
    if (!committed) return std::unexpected(remote_error(committed.error()));
    file.reset(); // 主动关闭已提交句柄（释放连接表项）
    return {};
}

std::expected<void, FileError>
RemoteFileProvider::replace_beneath(std::string_view root,
                                    std::string_view path,
                                    std::span<const std::uint8_t> data,
                                    std::uint32_t mode) const {
    return replace_beneath_checked(root, path, data, mode, FileStat{}, 0);
}

std::expected<std::unique_ptr<FileEditLock>, FileError>
LocalFileProvider::lock_path(std::string_view canonical_path) const {
    if (!valid_path(canonical_path)) {
        return std::unexpected(invalid_path());
    }
    auto fd = acquire_path_flock(canonical_path);
    if (!fd) {
        return std::unexpected(fd.error());
    }
    return std::unique_ptr<FileEditLock>(
        std::make_unique<FlockEditLock>(*fd));
}

std::expected<std::unique_ptr<FileEditLock>, FileError>
RemoteFileProvider::lock_path(std::string_view canonical_path) const {
    if (!valid_path(canonical_path)) return std::unexpected(invalid_path());
    auto client = pool_of(pool_)->acquire();
    if (!client) {
        return std::unexpected(FileError{LIBLIUI_RESULT_PLATFORM, 0, pool_of(pool_)->last_error()});
    }
    nlohmann::json request = {{"op", "file.lock"}, {"path", std::string(canonical_path)}};
    const auto reply = client->request_json(request.dump());
    if (!reply) return std::unexpected(remote_error(reply.error()));
    try {
        const nlohmann::json result = nlohmann::json::parse(*reply);
        if (!result.is_object() || !result.contains("handle") || !result["handle"].is_number_unsigned()) {
            return std::unexpected(FileError{LIBLIUI_RESULT_INTERNAL, 0, "invalid file.lock response"});
        }
        return std::unique_ptr<FileEditLock>(
            std::make_unique<RemoteEditLock>(client, result["handle"].get<std::uint64_t>()));
    } catch (...) {
        return std::unexpected(FileError{LIBLIUI_RESULT_INTERNAL, 0, "invalid file.lock response"});
    }
}

std::expected<std::string, FileError>
RemoteFileProvider::process_request(std::string_view operation,
                                    std::string_view arguments) const {
    auto client = pool_of(pool_)->acquire();
    if (!client) {
        return std::unexpected(FileError{LIBLIUI_RESULT_PLATFORM, 0, pool_of(pool_)->last_error()});
    }
    try {
        nlohmann::json request = nlohmann::json::object();
        request["op"] = std::string(operation);
        const nlohmann::json params = nlohmann::json::parse(arguments);
        if (!params.is_object()) {
            return std::unexpected(FileError{LIBLIUI_RESULT_INVALID_ARGUMENT, 0,
                                             "process arguments must be a JSON object"});
        }
        for (const auto &item : params.items()) request[item.key()] = item.value();
        auto reply = client->request_json(request.dump());
        if (!reply) return std::unexpected(remote_error(reply.error()));
        return *reply;
    } catch (const std::exception &error) {
        return std::unexpected(FileError{LIBLIUI_RESULT_INVALID_ARGUMENT, 0, error.what()});
    }
}

std::expected<std::string, FileError>
RemoteFileProvider::canonical_path(std::string_view path) const {
    if (!valid_path(path)) return std::unexpected(invalid_path());
    auto client = pool_of(pool_)->acquire();
    if (!client) {
        return std::unexpected(FileError{LIBLIUI_RESULT_PLATFORM, 0, pool_of(pool_)->last_error()});
    }
    nlohmann::json request = {{"op", "file.canonical"}, {"path", std::string(path)}};
    const auto text = client->request_json(request.dump());
    if (!text) return std::unexpected(remote_error(text.error()));
    try {
        const nlohmann::json result = nlohmann::json::parse(*text);
        if (!result.is_object() || !result.contains("path") || !result["path"].is_string()) {
            return std::unexpected(FileError{LIBLIUI_RESULT_INTERNAL, 0, "invalid file.canonical response"});
        }
        return result["path"].get<std::string>();
    } catch (...) {
        return std::unexpected(FileError{LIBLIUI_RESULT_INTERNAL, 0, "invalid file.canonical response"});
    }
}

namespace {
struct RemoteWatchContext {
    std::shared_ptr<libliui::native::ServiceClient> client;
    std::uint64_t watch_id = 0;
};
} // namespace

std::expected<std::shared_ptr<void>, FileError>
RemoteFileProvider::watch_open(std::string_view path, bool recursive,
                               std::size_t &out_watches) const {
    out_watches = 0;
    auto client = pool_of(pool_)->acquire();
    if (!client) {
        return std::unexpected(FileError{LIBLIUI_RESULT_PLATFORM, 0, pool_of(pool_)->last_error()});
    }
    nlohmann::json req = {{"op", "fs.watch"}, {"path", std::string(path)}, {"recursive", recursive}};
    const auto reply = client->request_json(req.dump());
    if (!reply) return std::unexpected(remote_error(reply.error()));
    try {
        const auto j = nlohmann::json::parse(*reply);
        auto ctx = std::make_shared<RemoteWatchContext>();
        ctx->client = client;
        ctx->watch_id = j.at("watch_id").get<std::uint64_t>();
        out_watches = j.value("watches", static_cast<std::size_t>(0));
        return std::shared_ptr<void>(std::move(ctx));
    } catch (...) {
        return std::unexpected(FileError{LIBLIUI_RESULT_INTERNAL, 0, "invalid fs.watch response"});
    }
}

std::expected<std::string, FileError>
RemoteFileProvider::watch_poll(const std::shared_ptr<void> &ctx, std::uint32_t wait_ms,
                               std::uint32_t max_events) const {
    auto w = std::static_pointer_cast<RemoteWatchContext>(ctx);
    if (!w || !w->client) {
        return std::unexpected(FileError{LIBLIUI_RESULT_INVALID_STATE, 0, "watch context closed"});
    }
    nlohmann::json req = {{"op", "fs.watch_poll"}, {"watch_id", w->watch_id},
                          {"wait_ms", wait_ms}, {"max_events", max_events}};
    // 给客户端 RPC 超时留足服务端长轮询余量。
    const auto reply = w->client->request_json(req.dump());
    if (!reply) return std::unexpected(remote_error(reply.error()));
    return *reply;
}

void RemoteFileProvider::watch_close(const std::shared_ptr<void> &ctx) const {
    auto w = std::static_pointer_cast<RemoteWatchContext>(ctx);
    if (!w || !w->client || w->watch_id == 0) return;
    nlohmann::json req = {{"op", "fs.watch_close"}, {"watch_id", w->watch_id}};
    (void)w->client->request_json(req.dump());
    w->watch_id = 0;
}

} // namespace jing
