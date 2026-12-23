#pragma once

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <expected>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "libliui/unix/file.h"
#include "libliui/unix/unix.h"
#include "libliui/unix/unix.hpp"

namespace libliui::native {

struct FileError {
    libliui_result code = LIBLIUI_RESULT_INTERNAL;
    int system_error = 0;
    std::string message;
};

inline FileError make_file_error(libliui_result code) {
    const int error = errno;
    FileError result;
    result.code = code;
    result.system_error = error;
    if (code != LIBLIUI_RESULT_OK && error != 0) {
        result.message = std::strerror(error);
    } else {
        result.message = libliui_unix_result_message(code);
    }
    return result;
}

struct FileOpenOptions {
    bool read = true;
    bool write = false;
    bool create = false;
    bool truncate = false;
    bool exclusive = false;
    bool nofollow = false;
    bool no_symlinks = false;
    bool private_mode = false;
};

inline std::uint32_t file_open_flags(const FileOpenOptions &options) {
    std::uint32_t flags = 0;
    if (options.read) {
        flags |= LIBLIUI_UNIX_FILE_READ;
    }
    if (options.write) {
        flags |= LIBLIUI_UNIX_FILE_WRITE;
    }
    if (options.create) {
        flags |= LIBLIUI_UNIX_FILE_CREATE;
    }
    if (options.truncate) {
        flags |= LIBLIUI_UNIX_FILE_TRUNCATE;
    }
    if (options.exclusive) {
        flags |= LIBLIUI_UNIX_FILE_EXCLUSIVE;
    }
    if (options.nofollow) {
        flags |= LIBLIUI_UNIX_FILE_NOFOLLOW;
    }
    if (options.no_symlinks) {
        flags |= LIBLIUI_UNIX_FILE_NO_SYMLINKS;
    }
    if (options.private_mode) {
        flags |= LIBLIUI_UNIX_FILE_PRIVATE;
    }
    return flags;
}

struct FileStat {
    std::uint32_t kind = LIBLIUI_UNIX_FILE_OTHER;
    std::uint32_t mode = 0;
    std::uint32_t uid = 0;
    std::uint32_t gid = 0;
    std::uint64_t size = 0;
    std::int64_t mtime_ms = 0;
    std::uint64_t inode = 0;
    std::uint64_t device = 0;
    std::int64_t ctime_ms = 0;
    std::int64_t mtime_ns = 0;
};

struct FileReadResult {
    std::string data;
    bool eof = false;
};

/*
 * Move-only native file handle. Every operation is pread/pwrite/fstat on the
 * underlying fd; no whole-file content is held by this wrapper.
 */
class File {
public:
    static std::expected<File, FileError>
    open(std::string_view path,
         FileOpenOptions options = FileOpenOptions{}) {
        if (path.size() >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_file_error(
                LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        const std::uint32_t flags = file_open_flags(options);
        libliui_unix_file *handle = nullptr;
        const libliui_result result = libliui_unix_file_open(
            path.data(), static_cast<std::uint32_t>(path.size()),
            flags, &handle);
        if (result != LIBLIUI_RESULT_OK || handle == nullptr) {
            return std::unexpected(
                make_file_error(result == LIBLIUI_RESULT_OK
                                    ? LIBLIUI_RESULT_PLATFORM
                                    : result));
        }
        return File(handle);
    }

    static std::expected<File, FileError>
    open_beneath(std::string_view root, std::string_view path,
                 FileOpenOptions options = FileOpenOptions{}) {
        if (root.size() > std::numeric_limits<std::uint32_t>::max() ||
            path.size() > std::numeric_limits<std::uint32_t>::max() ||
            root.empty() || path.empty()) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_unix_file *handle = nullptr;
        const libliui_result result = libliui_unix_file_open_beneath(
            root.data(), static_cast<std::uint32_t>(root.size()),
            path.data(), static_cast<std::uint32_t>(path.size()),
            file_open_flags(options), &handle);
        if (result != LIBLIUI_RESULT_OK || handle == nullptr) {
            return std::unexpected(
                make_file_error(result == LIBLIUI_RESULT_OK
                                    ? LIBLIUI_RESULT_PLATFORM
                                    : result));
        }
        return File(handle);
    }

    File(File &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)) {}

    File &operator=(File &&other) noexcept {
        if (this != &other) {
            reset();
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    File(const File &) = delete;
    File &operator=(const File &) = delete;

    ~File() { reset(); }

    [[nodiscard]] std::expected<FileReadResult, FileError>
    read(std::uint64_t offset, std::uint32_t capacity) const {
        if (handle_ == nullptr) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        if (capacity >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        std::string data(capacity, '\0');
        std::uint32_t length = 0;
        bool eof = false;
        const libliui_result result = libliui_unix_file_read(
            handle_, offset,
            reinterpret_cast<std::uint8_t *>(data.data()), capacity,
            &length, &eof);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_file_error(result));
        }
        data.resize(length);
        return FileReadResult{std::move(data), eof};
    }

    [[nodiscard]] std::expected<std::uint32_t, FileError>
    write(std::uint64_t offset,
          std::span<const std::uint8_t> bytes) const {
        if (handle_ == nullptr) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        if (bytes.size() >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        std::uint32_t written = 0;
        const libliui_result result = libliui_unix_file_write(
            handle_, offset, bytes.data(),
            static_cast<std::uint32_t>(bytes.size()), &written);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_file_error(result));
        }
        return written;
    }

    [[nodiscard]] std::expected<void, FileError>
    truncate(std::uint64_t length) const {
        if (handle_ == nullptr) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        const libliui_result result =
            libliui_unix_file_truncate(handle_, length);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_file_error(result));
        }
        return {};
    }

    [[nodiscard]] std::expected<FileStat, FileError> stat() const {
        if (handle_ == nullptr) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        libliui_unix_file_stat value{};
        value.struct_size = sizeof(value);
        const libliui_result result =
            libliui_unix_file_get_stat(handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_file_error(result));
        }
        FileStat output;
        output.kind = value.kind;
        output.mode = value.mode;
        output.uid = value.uid;
        output.gid = value.gid;
        output.size = value.size;
        output.mtime_ms = value.mtime_ms;
        output.inode = value.inode;
        output.device = value.device;
        output.ctime_ms = value.ctime_ms;
        output.mtime_ns = value.mtime_ns;
        return output;
    }

    [[nodiscard]] std::expected<void, FileError>
    sync(bool data_only = false) const {
        if (handle_ == nullptr) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        const libliui_result result =
            libliui_unix_file_sync(handle_, data_only);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_file_error(result));
        }
        return {};
    }

private:
    explicit File(libliui_unix_file *handle) noexcept
        : handle_(handle) {}

    void reset() noexcept {
        if (handle_ != nullptr) {
            (void)libliui_unix_file_close(handle_);
            handle_ = nullptr;
        }
    }

    libliui_unix_file *handle_ = nullptr;
};

struct DirectoryEntry {
    std::uint32_t kind = LIBLIUI_UNIX_FILE_OTHER;
    std::string name;
};

class Directory {
public:
    static std::expected<Directory, FileError>
    open(std::string_view path) {
        if (path.size() >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(make_file_error(
                LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_unix_directory *handle = nullptr;
        const libliui_result result = libliui_unix_directory_open(
            path.data(), static_cast<std::uint32_t>(path.size()),
            &handle);
        if (result != LIBLIUI_RESULT_OK || handle == nullptr) {
            return std::unexpected(
                make_file_error(result == LIBLIUI_RESULT_OK
                                    ? LIBLIUI_RESULT_PLATFORM
                                    : result));
        }
        return Directory(handle);
    }

    Directory(Directory &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)) {}

    Directory &operator=(Directory &&other) noexcept {
        if (this != &other) {
            reset();
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    Directory(const Directory &) = delete;
    Directory &operator=(const Directory &) = delete;

    ~Directory() { reset(); }

    [[nodiscard]] std::expected<std::optional<DirectoryEntry>, FileError>
    next() const {
        if (handle_ == nullptr) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        char name[1024];
        std::uint32_t length = 0;
        std::uint32_t kind = LIBLIUI_UNIX_FILE_OTHER;
        const libliui_result result = libliui_unix_directory_next(
            handle_, name, sizeof(name), &length, &kind);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_file_error(result));
        }
        if (length == 0) {
            return std::optional<DirectoryEntry>{};
        }
        if (length > sizeof(name)) {
            return std::unexpected(make_file_error(
                LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        DirectoryEntry entry;
        entry.kind = kind;
        entry.name.assign(name, length);
        return entry;
    }

private:
    explicit Directory(libliui_unix_directory *handle) noexcept
        : handle_(handle) {}

    void reset() noexcept {
        if (handle_ != nullptr) {
            (void)libliui_unix_directory_close(handle_);
            handle_ = nullptr;
        }
    }

    libliui_unix_directory *handle_ = nullptr;
};

/*
 * Remote handles on a libliui-unixd client connection. The client must outlive
 * every RemoteFile/RemoteDirectory created from it; destroying the client also
 * releases its server-side handles.
 */
class RemoteFile {
public:
    static std::expected<RemoteFile, FileError>
    open(const ServiceClient &client, std::string_view path,
         FileOpenOptions options = FileOpenOptions{}) {
        if (path.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            client.native_handle() == nullptr) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        const std::uint32_t flags = file_open_flags(options);
        std::uint64_t handle = 0;
        const libliui_result result = libliui_unix_client_file_open(
            client.native_handle(), path.data(),
            static_cast<std::uint32_t>(path.size()), flags, &handle);
        if (result != LIBLIUI_RESULT_OK || handle == 0) {
            return std::unexpected(make_file_error(
                result == LIBLIUI_RESULT_OK
                    ? LIBLIUI_RESULT_PLATFORM
                    : result));
        }
        return RemoteFile(client.native_handle(), handle);
    }

    static std::expected<RemoteFile, FileError>
    open_beneath(const ServiceClient &client, std::string_view root,
                 std::string_view path,
                 FileOpenOptions options = FileOpenOptions{}) {
        if (root.size() > std::numeric_limits<std::uint32_t>::max() ||
            path.size() > std::numeric_limits<std::uint32_t>::max() ||
            root.empty() || path.empty() ||
            client.native_handle() == nullptr) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        std::uint64_t handle = 0;
        const libliui_result result =
            libliui_unix_client_file_open_beneath(
                client.native_handle(), root.data(),
                static_cast<std::uint32_t>(root.size()), path.data(),
                static_cast<std::uint32_t>(path.size()),
                file_open_flags(options), &handle);
        if (result != LIBLIUI_RESULT_OK || handle == 0) {
            return std::unexpected(make_file_error(
                result == LIBLIUI_RESULT_OK
                    ? LIBLIUI_RESULT_PLATFORM
                    : result));
        }
        return RemoteFile(client.native_handle(), handle);
    }

    static std::expected<RemoteFile, FileError>
    adopt(const ServiceClient &client, std::uint64_t handle) {
        if (client.native_handle() == nullptr || handle == 0) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return RemoteFile(client.native_handle(), handle);
    }

    RemoteFile(RemoteFile &&other) noexcept
        : client_(std::exchange(other.client_, nullptr)),
          handle_(std::exchange(other.handle_, 0)) {}

    RemoteFile &operator=(RemoteFile &&other) noexcept {
        if (this != &other) {
            reset();
            client_ = std::exchange(other.client_, nullptr);
            handle_ = std::exchange(other.handle_, 0);
        }
        return *this;
    }

    RemoteFile(const RemoteFile &) = delete;
    RemoteFile &operator=(const RemoteFile &) = delete;

    ~RemoteFile() { reset(); }

    [[nodiscard]] std::expected<FileReadResult, FileError>
    read(std::uint64_t offset, std::uint32_t capacity) const {
        if (client_ == nullptr || handle_ == 0) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        if (capacity >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        std::string data(capacity, '\0');
        std::uint32_t length = 0;
        bool eof = false;
        const libliui_result result = libliui_unix_client_file_read(
            client_, handle_, offset,
            reinterpret_cast<std::uint8_t *>(data.data()), capacity,
            &length, &eof);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_file_error(result));
        }
        data.resize(length);
        return FileReadResult{std::move(data), eof};
    }

    [[nodiscard]] std::expected<std::uint32_t, FileError>
    write(std::uint64_t offset,
          std::span<const std::uint8_t> bytes) const {
        if (client_ == nullptr || handle_ == 0) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        if (bytes.size() >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        std::uint32_t written = 0;
        const libliui_result result = libliui_unix_client_file_write(
            client_, handle_, offset, bytes.data(),
            static_cast<std::uint32_t>(bytes.size()), &written);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_file_error(result));
        }
        return written;
    }

    [[nodiscard]] std::expected<void, FileError>
    truncate(std::uint64_t length) const {
        if (client_ == nullptr || handle_ == 0) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        const libliui_result result =
            libliui_unix_client_file_truncate(client_, handle_, length);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_file_error(result));
        }
        return {};
    }

    [[nodiscard]] std::expected<FileStat, FileError> stat() const {
        if (client_ == nullptr || handle_ == 0) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        libliui_unix_file_stat value{};
        value.struct_size = sizeof(value);
        const libliui_result result =
            libliui_unix_client_file_get_stat(client_, handle_, &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_file_error(result));
        }
        FileStat output;
        output.kind = value.kind;
        output.mode = value.mode;
        output.uid = value.uid;
        output.gid = value.gid;
        output.size = value.size;
        output.mtime_ms = value.mtime_ms;
        output.inode = value.inode;
        output.device = value.device;
        output.ctime_ms = value.ctime_ms;
        output.mtime_ns = value.mtime_ns;
        return output;
    }

    [[nodiscard]] std::expected<void, FileError>
    sync(bool data_only = false) const {
        if (client_ == nullptr || handle_ == 0) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        const libliui_result result =
            libliui_unix_client_file_sync(client_, handle_, data_only);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_file_error(result));
        }
        return {};
    }

private:
    RemoteFile(libliui_unix_client *client, std::uint64_t handle) noexcept
        : client_(client), handle_(handle) {}

    void reset() noexcept {
        if (client_ != nullptr && handle_ != 0) {
            (void)libliui_unix_client_file_close(client_, handle_);
        }
        client_ = nullptr;
        handle_ = 0;
    }

    libliui_unix_client *client_ = nullptr;
    std::uint64_t handle_ = 0;
};

class RemoteDirectory {
public:
    static std::expected<RemoteDirectory, FileError>
    open(const ServiceClient &client, std::string_view path) {
        if (path.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            client.native_handle() == nullptr) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        std::uint64_t handle = 0;
        const libliui_result result = libliui_unix_client_directory_open(
            client.native_handle(), path.data(),
            static_cast<std::uint32_t>(path.size()), &handle);
        if (result != LIBLIUI_RESULT_OK || handle == 0) {
            return std::unexpected(make_file_error(
                result == LIBLIUI_RESULT_OK
                    ? LIBLIUI_RESULT_PLATFORM
                    : result));
        }
        return RemoteDirectory(client.native_handle(), handle);
    }

    RemoteDirectory(RemoteDirectory &&other) noexcept
        : client_(std::exchange(other.client_, nullptr)),
          handle_(std::exchange(other.handle_, 0)) {}

    RemoteDirectory &operator=(RemoteDirectory &&other) noexcept {
        if (this != &other) {
            reset();
            client_ = std::exchange(other.client_, nullptr);
            handle_ = std::exchange(other.handle_, 0);
        }
        return *this;
    }

    RemoteDirectory(const RemoteDirectory &) = delete;
    RemoteDirectory &operator=(const RemoteDirectory &) = delete;

    ~RemoteDirectory() { reset(); }

    [[nodiscard]] std::expected<std::optional<DirectoryEntry>, FileError>
    next() const {
        if (client_ == nullptr || handle_ == 0) {
            return std::unexpected(
                make_file_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        char name[4096];
        std::uint32_t length = 0;
        std::uint32_t kind = LIBLIUI_UNIX_FILE_OTHER;
        const libliui_result result =
            libliui_unix_client_directory_next(
                client_, handle_, name, sizeof(name), &length, &kind);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_file_error(result));
        }
        if (length == 0) {
            return std::optional<DirectoryEntry>{};
        }
        if (length > sizeof(name)) {
            return std::unexpected(make_file_error(
                LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        DirectoryEntry entry;
        entry.kind = kind;
        entry.name.assign(name, length);
        return entry;
    }

private:
    RemoteDirectory(libliui_unix_client *client,
                    std::uint64_t handle) noexcept
        : client_(client), handle_(handle) {}

    void reset() noexcept {
        if (client_ != nullptr && handle_ != 0) {
            (void)libliui_unix_client_directory_close(client_, handle_);
        }
        client_ = nullptr;
        handle_ = 0;
    }

    libliui_unix_client *client_ = nullptr;
    std::uint64_t handle_ = 0;
};

} // namespace libliui::native
