#include "file_provider.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <optional>
#include <system_error>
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
    std::string temp(path);
    temp += ".jing-tmp-";
    temp += std::to_string(static_cast<long long>(::getpid()));
    temp += "-";
    temp += std::to_string(counter.fetch_add(1, std::memory_order_relaxed));
    return temp;
}

std::string parent_directory(const std::string &path) {
    const std::size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) {
        return ".";
    }
    return slash == 0 ? std::string("/") : path.substr(0, slash);
}

void fsync_directory(const std::string &directory) {
    const int fd = ::open(directory.c_str(),
                          O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        return;
    }
    (void)::fsync(fd);
    (void)::close(fd);
}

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
    std::string temp;
    int fd = -1;
    for (int attempt = 0; attempt < 8 && fd < 0; ++attempt) {
        temp = temp_path_for(path);
        fd = ::open(temp.c_str(),
                    O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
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
        (void)::unlink(temp.c_str());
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
        (void)::unlink(temp.c_str());
        return std::unexpected(platform_file_error(error));
    }
    fd = -1;
    if (::rename(temp.c_str(), target.c_str()) != 0) {
        const int error = errno;
        (void)::unlink(temp.c_str());
        return std::unexpected(platform_file_error(error));
    }
    fsync_directory(parent_directory(target));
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
    const std::string temp = temp_path_for(path);
    auto remove_temp = [&]() {
        nlohmann::json request;
        request["op"] = "file.remove";
        request["path"] = temp;
        (void)client->request_json(request.dump());
    };
    libliui::native::FileOpenOptions options;
    options.read = false;
    options.write = true;
    options.create = true;
    options.truncate = true;
    std::optional<libliui::native::RemoteFile> file;
    {
        auto opened =
            libliui::native::RemoteFile::open(*client, temp, options);
        if (!opened) {
            return std::unexpected(opened.error());
        }
        file.emplace(std::move(*opened));
    }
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
