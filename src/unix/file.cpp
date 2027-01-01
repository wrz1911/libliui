#include "libliui/unix/file.h"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/openat2.h>
#include <limits>
#include <new>
#include <string>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

struct libliui_unix_file {
    int fd = -1;
};

struct libliui_unix_directory {
    DIR *dir = nullptr;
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

std::uint32_t file_kind_from_mode(mode_t mode) noexcept {
    if (S_ISREG(mode)) {
        return LIBLIUI_UNIX_FILE_REGULAR;
    }
    if (S_ISDIR(mode)) {
        return LIBLIUI_UNIX_FILE_DIRECTORY;
    }
    if (S_ISLNK(mode)) {
        return LIBLIUI_UNIX_FILE_SYMLINK;
    }
    return LIBLIUI_UNIX_FILE_OTHER;
}

libliui_result open_file(int dirfd, const char *path,
                         uint32_t path_length, uint32_t flags,
                         bool beneath, libliui_unix_file **out_file) {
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
    const bool exclusive = (flags & LIBLIUI_UNIX_FILE_EXCLUSIVE) != 0;
    const bool nofollow = (flags & LIBLIUI_UNIX_FILE_NOFOLLOW) != 0;
    const bool no_symlinks =
        (flags & LIBLIUI_UNIX_FILE_NO_SYMLINKS) != 0;
    const bool private_mode =
        (flags & LIBLIUI_UNIX_FILE_PRIVATE) != 0;
    if ((!read && !write) || (create && !write) ||
        (exclusive && !create) ||
        (truncate && !write)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    // UX-05：O_NONBLOCK 预开，避免 FIFO/设备在内核永久阻塞线程；fstat 白名单后再恢复同步标志。
    int posix_flags = O_CLOEXEC | O_NONBLOCK;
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
    if (exclusive) {
        posix_flags |= O_EXCL;
    }
    if (nofollow) {
        posix_flags |= O_NOFOLLOW;
    }
    if (truncate) {
        posix_flags |= O_TRUNC;
    }
    try {
        const std::string path_string(path, path_length);
        int fd = -1;
        if (beneath) {
            if (path_string.empty() || path_string.front() == '/') {
                errno = EINVAL;
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            struct open_how how {};
            how.flags = static_cast<std::uint64_t>(posix_flags);
            how.mode = create ? (private_mode ? 0600u : 0666u) : 0u;
            how.resolve = RESOLVE_BENEATH | RESOLVE_NO_MAGICLINKS;
            if (no_symlinks) {
                how.resolve |= RESOLVE_NO_SYMLINKS;
            }
            fd = static_cast<int>(::syscall(
                SYS_openat2, dirfd, path_string.c_str(), &how,
                sizeof(how)));
        } else if (no_symlinks) {
            struct open_how how {};
            how.flags = static_cast<std::uint64_t>(posix_flags);
            how.mode = create ? (private_mode ? 0600u : 0666u) : 0u;
            how.resolve = RESOLVE_NO_SYMLINKS;
            fd = static_cast<int>(::syscall(
                SYS_openat2, AT_FDCWD, path_string.c_str(), &how,
                sizeof(how)));
            if (fd < 0 && errno == ENOSYS) {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
        } else {
            fd = ::openat(AT_FDCWD, path_string.c_str(), posix_flags,
                          private_mode ? 0600 : 0666);
        }
        if (fd < 0) {
            return platform_error(errno);
        }
        // UX-05：fstat 类型白名单只放行常规文件与目录，拒绝 FIFO/字符设备/socket。
        struct stat open_st {};
        if (::fstat(fd, &open_st) != 0) {
            const int saved_err = errno;
            (void)::close(fd);
            return platform_error(saved_err);
        }
        if (!S_ISREG(open_st.st_mode) && !S_ISDIR(open_st.st_mode)) {
            (void)::close(fd);
            errno = EINVAL;
            return platform_error(EINVAL);
        }
        const int fl_now = ::fcntl(fd, F_GETFL, 0);
        if (fl_now >= 0) {
            (void)::fcntl(fd, F_SETFL, fl_now & ~O_NONBLOCK);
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

} // namespace

extern "C" libliui_result
libliui_unix_file_open(const char *path, uint32_t path_length,
                       uint32_t flags, libliui_unix_file **out_file) {
    return open_file(AT_FDCWD, path, path_length, flags, false, out_file);
}

extern "C" libliui_result
libliui_unix_file_open_beneath(const char *root, uint32_t root_length,
                               const char *path, uint32_t path_length,
                               uint32_t flags,
                               libliui_unix_file **out_file) {
    if (out_file == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_file = nullptr;
    if (!valid_path(root, root_length) ||
        !valid_path(path, path_length)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::string root_string(root, root_length);
    if (root_string.empty() || root_string.front() != '/') {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    struct open_how root_how {};
    root_how.flags =
        static_cast<std::uint64_t>(O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    root_how.mode = 0;
    root_how.resolve = RESOLVE_NO_SYMLINKS;
    const int root_fd = static_cast<int>(::syscall(
        SYS_openat2, AT_FDCWD, root_string.c_str(), &root_how,
        sizeof(root_how)));
    if (root_fd < 0) {
        return platform_error(errno);
    }
    const libliui_result result =
        open_file(root_fd, path, path_length, flags, true, out_file);
    const int error = errno;
    (void)::close(root_fd);
    errno = error;
    return result;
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
        // UX-10：procfs 等虚拟文件 st_size 常为 0，不能按 st_size 误判 EOF，按实际读到 0 字节判结束
        if (info.st_size == 0) {
            *out_eof = (received == 0);
        } else {
            *out_eof = static_cast<std::uint64_t>(offset) +
                           static_cast<std::uint64_t>(received) >=
                       static_cast<std::uint64_t>(info.st_size);
        }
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
    constexpr std::size_t base_size =
        offsetof(libliui_unix_file_stat, inode);
    if (file == nullptr || file->fd < 0 || out_stat == nullptr ||
        out_stat->struct_size < base_size) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    struct stat info {};
    if (::fstat(file->fd, &info) != 0) {
        return platform_error(errno);
    }
    out_stat->kind = file_kind_from_mode(info.st_mode);
    out_stat->mode = static_cast<std::uint32_t>(info.st_mode);
    out_stat->uid = static_cast<std::uint32_t>(info.st_uid);
    out_stat->gid = static_cast<std::uint32_t>(info.st_gid);
    out_stat->size = static_cast<std::uint64_t>(info.st_size);
    out_stat->mtime_ms =
        static_cast<std::int64_t>(info.st_mtim.tv_sec) * 1000 +
        static_cast<std::int64_t>(info.st_mtim.tv_nsec / 1000000);
    if (out_stat->struct_size >=
        offsetof(libliui_unix_file_stat, inode) + sizeof(out_stat->inode)) {
        out_stat->inode = static_cast<std::uint64_t>(info.st_ino);
    }
    if (out_stat->struct_size >=
        offsetof(libliui_unix_file_stat, device) + sizeof(out_stat->device)) {
        out_stat->device = static_cast<std::uint64_t>(info.st_dev);
    }
    if (out_stat->struct_size >=
        offsetof(libliui_unix_file_stat, ctime_ms) +
            sizeof(out_stat->ctime_ms)) {
        out_stat->ctime_ms =
            static_cast<std::int64_t>(info.st_ctim.tv_sec) * 1000 +
            static_cast<std::int64_t>(info.st_ctim.tv_nsec / 1000000);
    }
    if (out_stat->struct_size >=
        offsetof(libliui_unix_file_stat, mtime_ns) +
            sizeof(out_stat->mtime_ns)) {
        out_stat->mtime_ns =
            static_cast<std::int64_t>(info.st_mtim.tv_sec) * 1000000000 +
            static_cast<std::int64_t>(info.st_mtim.tv_nsec);
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_unix_file_sync(libliui_unix_file *file, bool data_only) {
    if (file == nullptr || file->fd < 0) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    for (;;) {
        const int result =
            data_only ? ::fdatasync(file->fd) : ::fsync(file->fd);
        if (result == 0) {
            return LIBLIUI_RESULT_OK;
        }
        if (errno == EINTR) {
            continue;
        }
        return platform_error(errno);
    }
}

extern "C" libliui_result
libliui_unix_directory_open(const char *path, uint32_t path_length,
                            libliui_unix_directory **out_directory) {
    if (out_directory == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_directory = nullptr;
    if (!valid_path(path, path_length)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const std::string path_string(path, path_length);
        DIR *dir = ::opendir(path_string.c_str());
        if (dir == nullptr) {
            return platform_error(errno);
        }
        auto *handle = new (std::nothrow) libliui_unix_directory;
        if (handle == nullptr) {
            (void)::closedir(dir);
            return platform_error(ENOMEM);
        }
        handle->dir = dir;
        *out_directory = handle;
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return platform_error(ENOMEM);
    }
}

extern "C" libliui_result
libliui_unix_directory_next(libliui_unix_directory *directory,
                            char *out_name, uint32_t name_capacity,
                            uint32_t *out_name_length,
                            uint32_t *out_kind) {
    if (directory == nullptr || directory->dir == nullptr ||
        out_name_length == nullptr || out_kind == nullptr ||
        (out_name == nullptr && name_capacity != 0)) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_name_length = 0;
    *out_kind = LIBLIUI_UNIX_FILE_OTHER;
    for (;;) {
        errno = 0;
        const dirent *entry = ::readdir(directory->dir);
        if (entry == nullptr) {
            if (errno != 0) {
                return platform_error(errno);
            }
            return LIBLIUI_RESULT_OK;
        }
        if (std::strcmp(entry->d_name, ".") == 0 ||
            std::strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        const std::size_t length = std::strlen(entry->d_name);
        if (length > std::numeric_limits<std::uint32_t>::max()) {
            errno = EOVERFLOW;
            return LIBLIUI_RESULT_PLATFORM;
        }
        if (length > name_capacity) {
            *out_name_length =
                static_cast<std::uint32_t>(length);
            errno = ERANGE;
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (length != 0) {
            std::memcpy(out_name, entry->d_name, length);
        }
        *out_name_length = static_cast<std::uint32_t>(length);
        std::uint32_t kind = LIBLIUI_UNIX_FILE_OTHER;
        if (entry->d_type == DT_REG) {
            kind = LIBLIUI_UNIX_FILE_REGULAR;
        } else if (entry->d_type == DT_DIR) {
            kind = LIBLIUI_UNIX_FILE_DIRECTORY;
        } else if (entry->d_type == DT_LNK) {
            kind = LIBLIUI_UNIX_FILE_SYMLINK;
        } else if (entry->d_type == DT_UNKNOWN) {
            struct stat info {};
            if (::fstatat(::dirfd(directory->dir), entry->d_name,
                          &info, AT_SYMLINK_NOFOLLOW) == 0) {
                kind = file_kind_from_mode(info.st_mode);
            }
        }
        *out_kind = kind;
        return LIBLIUI_RESULT_OK;
    }
}

extern "C" libliui_result
libliui_unix_directory_close(libliui_unix_directory *directory) {
    if (directory == nullptr || directory->dir == nullptr) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    DIR *dir = directory->dir;
    directory->dir = nullptr;
    delete directory;
    if (::closedir(dir) != 0) {
        return platform_error(errno);
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_unix_file_chmod(libliui_unix_file *file, uint32_t mode) {
    if (file == nullptr || file->fd < 0 || (mode & ~07777u) != 0) {
        errno = EINVAL;
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (::fchmod(file->fd, static_cast<mode_t>(mode)) != 0) {
        return platform_error(errno);
    }
    return LIBLIUI_RESULT_OK;
}
