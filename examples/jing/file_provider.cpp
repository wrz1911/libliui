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
#include <optional>
#include <system_error>
#include <sys/file.h>
#include <sys/random.h>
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

class RemoteEditLock final : public FileEditLock {
public:
    RemoteEditLock(libliui::native::ServiceClient client,
                   std::uint64_t handle)
        : client_(std::move(client)), handle_(handle) {}
    RemoteEditLock(const RemoteEditLock &) = delete;
    RemoteEditLock &operator=(const RemoteEditLock &) = delete;
    ~RemoteEditLock() override {
        if (handle_ != 0) {
            nlohmann::json request;
            request["op"] = "file.unlock";
            request["handle"] = handle_;
            (void)client_.request_json(request.dump());
        }
    }

private:
    libliui::native::ServiceClient client_;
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
    RemoteFileHandle(libliui::native::ServiceClient client,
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
    // file_ must be destroyed before the connection it uses.
    libliui::native::ServiceClient client_;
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
    // fs_edit already canonicalized the target; replace must not follow a
    // symlink swapped back in after that check.
    const std::string target_name = base_name(target);
    if (target_name.empty()) {
        return std::unexpected(FileError{
            LIBLIUI_RESULT_INVALID_ARGUMENT, EINVAL,
            "替换目标没有文件名"});
    }
    const int dir_fd = ::open(
        parent_directory(target).c_str(),
        O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dir_fd < 0) {
        return std::unexpected(platform_file_error(errno));
    }
    auto close_dir = [&]() {
        if (dir_fd >= 0) {
            (void)::close(dir_fd);
        }
    };
    std::string temp_name;
    int fd = -1;
    for (int attempt = 0; attempt < 8 && fd < 0; ++attempt) {
        temp_name = base_name(temp_path_for(target));
        fd = ::openat(dir_fd, temp_name.c_str(),
                      O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                      0600);
        if (fd < 0 && errno != EEXIST) {
            const int error = errno;
            close_dir();
            return std::unexpected(platform_file_error(error));
        }
    }
    if (fd < 0) {
        const int error = errno;
        close_dir();
        return std::unexpected(platform_file_error(error));
    }
    auto discard = [&](int error) -> std::expected<void, FileError> {
        if (fd >= 0) {
            const int saved = errno;
            (void)::close(fd);
            fd = -1;
            errno = saved;
        }
        (void)::unlinkat(dir_fd, temp_name.c_str(), 0);
        close_dir();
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
        close_dir();
        return std::unexpected(platform_file_error(error));
    }
    fd = -1;
    if (::renameat(dir_fd, temp_name.c_str(), dir_fd,
                   target_name.c_str()) != 0) {
        const int error = errno;
        (void)::unlinkat(dir_fd, temp_name.c_str(), 0);
        close_dir();
        return std::unexpected(platform_file_error(error));
    }
    if (::fsync(dir_fd) != 0) {
        const int error = errno;
        close_dir();
        return std::unexpected(platform_file_error(error));
    }
    close_dir();
    return {};
}

std::expected<std::unique_ptr<FileHandle>, FileError>
RemoteFileProvider::open(std::string_view path,
                         FileOpenOptions options) const {
    auto client = libliui::native::ServiceClient::connect(socket_path_);
    if (!client) {
        return std::unexpected(remote_error(client.error()));
    }
    // Bound a hung unixd instead of blocking the worker indefinitely.
    (void)client->set_timeout_ms(15000);
    auto file = libliui::native::RemoteFile::open(*client, path, options);
    if (!file) {
        return std::unexpected(file.error());
    }
    return std::unique_ptr<FileHandle>(std::make_unique<RemoteFileHandle>(
        std::move(*client), std::move(*file)));
}

std::expected<DirectoryListing, FileError>
RemoteFileProvider::list(std::string_view path,
                         std::uint32_t limit) const {
    auto client = libliui::native::ServiceClient::connect(socket_path_);
    if (!client) {
        return std::unexpected(remote_error(client.error()));
    }
    // Bound a hung unixd instead of blocking the worker indefinitely.
    (void)client->set_timeout_ms(15000);
    auto directory = libliui::native::RemoteDirectory::open(*client, path);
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

std::expected<void, FileError>
RemoteFileProvider::replace(std::string_view path,
                            std::span<const std::uint8_t> data,
                            std::uint32_t mode) const {
    if (!valid_path(path)) {
        return std::unexpected(invalid_path());
    }
    auto client = libliui::native::ServiceClient::connect(socket_path_);
    if (!client) {
        return std::unexpected(remote_error(client.error()));
    }
    (void)client->set_timeout_ms(15000);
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
        auto opened =
            libliui::native::RemoteFile::open(*client, temp, options);
        if (!opened) {
            last_open_error = opened.error();
            if (last_open_error.system_error == EEXIST) {
                continue;
            }
            return std::unexpected(last_open_error);
        }
        file.emplace(std::move(*opened));
    }
    if (!file) {
        return std::unexpected(last_open_error);
    }
    auto remove_temp = [&]() {
        nlohmann::json request;
        request["op"] = "file.remove";
        request["path"] = temp;
        (void)client->request_json(request.dump());
    };
    std::size_t offset = 0;
    constexpr std::size_t chunk = 4u * 1024u * 1024u;
    while (offset < data.size()) {
        const std::size_t take =
            std::min<std::size_t>(chunk, data.size() - offset);
        auto written = file->write(offset, data.subspan(offset, take));
        if (!written || *written == 0) {
            const FileError error =
                written
                    ? FileError{LIBLIUI_RESULT_INTERNAL, 0,
                                "short write to temporary file"}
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
    nlohmann::json request;
    request["op"] = "file.rename";
    request["from"] = temp;
    request["to"] = std::string(path);
    if ((mode & 07777u) != 0) {
        request["mode"] = static_cast<std::uint32_t>(mode & 07777u);
    }
    const auto renamed = client->request_json(request.dump());
    if (!renamed) {
        remove_temp();
        return std::unexpected(remote_error(renamed.error()));
    }
    return {};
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
    if (!valid_path(canonical_path)) {
        return std::unexpected(invalid_path());
    }
    auto client = libliui::native::ServiceClient::connect(socket_path_);
    if (!client) {
        return std::unexpected(remote_error(client.error()));
    }
    (void)client->set_timeout_ms(15000);
    nlohmann::json request;
    request["op"] = "file.lock";
    request["path"] = std::string(canonical_path);
    const auto reply = client->request_json(request.dump());
    if (!reply) {
        return std::unexpected(remote_error(reply.error()));
    }
    try {
        const nlohmann::json result = nlohmann::json::parse(*reply);
        if (!result.is_object() || !result.contains("handle") ||
            !result["handle"].is_number_unsigned()) {
            return std::unexpected(FileError{
                LIBLIUI_RESULT_INTERNAL, 0,
                "invalid file.lock response"});
        }
        return std::unique_ptr<FileEditLock>(
            std::make_unique<RemoteEditLock>(
                std::move(*client),
                result["handle"].get<std::uint64_t>()));
    } catch (...) {
        return std::unexpected(FileError{
            LIBLIUI_RESULT_INTERNAL, 0,
            "invalid file.lock response"});
    }
}

std::expected<std::string, FileError>
RemoteFileProvider::canonical_path(std::string_view path) const {
    if (!valid_path(path)) {
        return std::unexpected(invalid_path());
    }
    auto client = libliui::native::ServiceClient::connect(socket_path_);
    if (!client) {
        return std::unexpected(remote_error(client.error()));
    }
    // Bound a hung unixd instead of blocking the worker indefinitely.
    (void)client->set_timeout_ms(15000);
    nlohmann::json request;
    request["op"] = "file.canonical";
    request["path"] = std::string(path);
    const auto text = client->request_json(request.dump());
    if (!text) {
        return std::unexpected(remote_error(text.error()));
    }
    try {
        const nlohmann::json result = nlohmann::json::parse(*text);
        if (!result.is_object() || !result.contains("path") ||
            !result["path"].is_string()) {
            return std::unexpected(FileError{
                LIBLIUI_RESULT_INTERNAL, 0,
                "invalid file.canonical response"});
        }
        return result["path"].get<std::string>();
    } catch (...) {
        return std::unexpected(FileError{
            LIBLIUI_RESULT_INTERNAL, 0,
            "invalid file.canonical response"});
    }
}

} // namespace jing
