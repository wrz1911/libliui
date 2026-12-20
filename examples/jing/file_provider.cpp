#include "file_provider.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <system_error>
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
