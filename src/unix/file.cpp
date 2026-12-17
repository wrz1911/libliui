#include "libliui/unix/file.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <new>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

struct libliui_unix_file {
    int fd = -1;
};

namespace {

libliui_result platform_error(int error) {
    errno = error;
    return LIBLIUI_RESULT_PLATFORM;
}

bool valid_path(const char *path, std::uint32_t length) noexcept {
    return path != nullptr && length != 0 &&
           std::memchr(path, '\0', length) == nullptr;
}

} // namespace

extern "C" libliui_result
libliui_unix_file_open(const char *path, uint32_t path_length,
                       uint32_t flags, libliui_unix_file **out_file) {
    if (out_file == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_file = nullptr;
    if (!valid_path(path, path_length)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool read = (flags & LIBLIUI_UNIX_FILE_READ) != 0;
    const bool write = (flags & LIBLIUI_UNIX_FILE_WRITE) != 0;
    const bool create = (flags & LIBLIUI_UNIX_FILE_CREATE) != 0;
    const bool truncate = (flags & LIBLIUI_UNIX_FILE_TRUNCATE) != 0;
    if ((!read && !write) || (create && !write) ||
        (truncate && !write)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    int posix_flags = O_CLOEXEC;
    if (read && write) {
        posix_flags |= O_RDWR;
    } else if (read) {
        posix_flags |= O_RDONLY;
    } else {
        posix_flags |= O_WRONLY;
    }
    if (create) {
        posix_flags |= O_CREAT;
    }
    if (truncate) {
        posix_flags |= O_TRUNC;
    }
    try {
        const std::string path_string(path, path_length);
        const int fd =
            ::openat(AT_FDCWD, path_string.c_str(), posix_flags, 0666);
        if (fd < 0) {
            return platform_error(errno);
        }
        auto *file = new (std::nothrow) libliui_unix_file;
        if (file == nullptr) {
            (void)::close(fd);
            return platform_error(ENOMEM);
        }
        file->fd = fd;
        *out_file = file;
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return platform_error(ENOMEM);
    }
}

extern "C" libliui_result
libliui_unix_file_close(libliui_unix_file *file) {
    if (file == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const int fd = file->fd;
    file->fd = -1;
    delete file;
    if (::close(fd) != 0) {
        return platform_error(errno);
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_unix_file_read(libliui_unix_file *file, uint64_t offset,
                       uint8_t *out_data, uint32_t capacity,
                       uint32_t *out_length, bool *out_eof) {
    if (file == nullptr || file->fd < 0 || out_length == nullptr ||
        out_eof == nullptr ||
        (capacity != 0 && out_data == nullptr)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_length = 0;
    *out_eof = false;
    if (offset > static_cast<uint64_t>(
                     std::numeric_limits<off_t>::max())) {
        errno = EOVERFLOW;
        return LIBLIUI_RESULT_PLATFORM;
    }
    ssize_t received = 0;
    do {
        received = ::pread(file->fd, out_data, capacity,
                           static_cast<off_t>(offset));
    } while (received < 0 && errno == EINTR);
    if (received < 0) {
        return platform_error(errno);
    }
    *out_length = static_cast<std::uint32_t>(received);
    struct stat info {};
    if (::fstat(file->fd, &info) == 0) {
        *out_eof = static_cast<std::uint64_t>(offset) +
                       static_cast<std::uint64_t>(received) >=
                   static_cast<std::uint64_t>(info.st_size);
    } else {
        *out_eof = received == 0;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_unix_file_write(libliui_unix_file *file, uint64_t offset,
                        const uint8_t *data, uint32_t length,
                        uint32_t *out_written) {
    if (file == nullptr || file->fd < 0 || out_written == nullptr ||
        (length != 0 && data == nullptr)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_written = 0;
    if (offset > static_cast<uint64_t>(
                     std::numeric_limits<off_t>::max())) {
        errno = EOVERFLOW;
        return LIBLIUI_RESULT_PLATFORM;
    }
    std::uint32_t written = 0;
    while (written < length) {
        const ssize_t count = ::pwrite(
            file->fd, data + written, length - written,
            static_cast<off_t>(offset + written));
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            return platform_error(errno);
        }
        if (count == 0) {
            return platform_error(EIO);
        }
        written += static_cast<std::uint32_t>(count);
    }
    *out_written = written;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_unix_file_truncate(libliui_unix_file *file, uint64_t length) {
    if (file == nullptr || file->fd < 0) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (length > static_cast<uint64_t>(
                     std::numeric_limits<off_t>::max())) {
        errno = EOVERFLOW;
        return LIBLIUI_RESULT_PLATFORM;
    }
    while (::ftruncate(file->fd, static_cast<off_t>(length)) != 0) {
        if (errno == EINTR) {
            continue;
        }
        return platform_error(errno);
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_unix_file_get_stat(libliui_unix_file *file,
                           libliui_unix_file_stat *out_stat) {
    if (file == nullptr || file->fd < 0 || out_stat == nullptr ||
        out_stat->struct_size < sizeof(*out_stat)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    struct stat info {};
    if (::fstat(file->fd, &info) != 0) {
        return platform_error(errno);
    }
    std::uint32_t kind = LIBLIUI_UNIX_FILE_OTHER;
    if (S_ISREG(info.st_mode)) {
        kind = LIBLIUI_UNIX_FILE_REGULAR;
    } else if (S_ISDIR(info.st_mode)) {
        kind = LIBLIUI_UNIX_FILE_DIRECTORY;
    } else if (S_ISLNK(info.st_mode)) {
        kind = LIBLIUI_UNIX_FILE_SYMLINK;
    }
    out_stat->kind = kind;
    out_stat->mode = static_cast<std::uint32_t>(info.st_mode);
    out_stat->uid = static_cast<std::uint32_t>(info.st_uid);
    out_stat->gid = static_cast<std::uint32_t>(info.st_gid);
    out_stat->size = static_cast<std::uint64_t>(info.st_size);
    out_stat->mtime_ms =
        static_cast<std::int64_t>(info.st_mtim.tv_sec) * 1000 +
        static_cast<std::int64_t>(info.st_mtim.tv_nsec / 1000000);
    return LIBLIUI_RESULT_OK;
}
