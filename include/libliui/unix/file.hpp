#pragma once

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <expected>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "libliui/unix/file.h"
#include "libliui/unix/unix.h"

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
};

struct FileStat {
    std::uint32_t kind = LIBLIUI_UNIX_FILE_OTHER;
    std::uint32_t mode = 0;
    std::uint32_t uid = 0;
    std::uint32_t gid = 0;
    std::uint64_t size = 0;
    std::int64_t mtime_ms = 0;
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
        return output;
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

} // namespace libliui::native
