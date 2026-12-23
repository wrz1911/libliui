#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/unix/export.h"
#include "libliui/unix/unix.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Native file handles. The C ABI talks directly to openat/pread/pwrite/
 * ftruncate/fstat; there is no whole-file bridge or content cache. On
 * failure errno carries the system error when one is available.
 */
typedef struct libliui_unix_file libliui_unix_file;
typedef struct libliui_unix_directory libliui_unix_directory;

typedef enum libliui_unix_file_open_flags {
    LIBLIUI_UNIX_FILE_READ = 1u << 0,
    LIBLIUI_UNIX_FILE_WRITE = 1u << 1,
    LIBLIUI_UNIX_FILE_CREATE = 1u << 2,
    LIBLIUI_UNIX_FILE_TRUNCATE = 1u << 3,
    /* CREATE|EXCLUSIVE maps to O_EXCL; the target must be new. */
    LIBLIUI_UNIX_FILE_EXCLUSIVE = 1u << 4,
    /* Do not follow a final symlink component. */
    LIBLIUI_UNIX_FILE_NOFOLLOW = 1u << 5,
    /* Resolve with openat2(RESOLVE_NO_SYMLINKS); reject any symlink in the path. */
    LIBLIUI_UNIX_FILE_NO_SYMLINKS = 1u << 6,
    /* Create new files with mode 0600 instead of 0666 & ~umask. */
    LIBLIUI_UNIX_FILE_PRIVATE = 1u << 7
} libliui_unix_file_open_flags;

typedef enum libliui_unix_file_kind {
    LIBLIUI_UNIX_FILE_REGULAR = 0,
    LIBLIUI_UNIX_FILE_DIRECTORY = 1,
    LIBLIUI_UNIX_FILE_SYMLINK = 2,
    LIBLIUI_UNIX_FILE_OTHER = 3
} libliui_unix_file_kind;

typedef struct libliui_unix_file_stat {
    uint32_t struct_size;
    uint32_t kind;
    uint32_t mode;
    uint32_t uid;
    uint32_t gid;
    uint64_t size;
    int64_t mtime_ms;
    uint64_t inode;
    uint64_t device;
    int64_t ctime_ms;
    int64_t mtime_ns;
} libliui_unix_file_stat;

LIBLIUI_UNIX_API libliui_result
libliui_unix_file_open(const char *path, uint32_t path_length,
                       uint32_t flags, libliui_unix_file **out_file);

/*
 * Open `path` (relative to the absolute directory `root`) with
 * openat2(RESOLVE_BENEATH|RESOLVE_NO_MAGICLINKS). The root is opened with
 * O_NOFOLLOW, so neither `..` nor a symlink can escape it. The caller still
 * chooses NOFOLLOW/NO_SYMLINKS and the usual read/write flags.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_file_open_beneath(const char *root, uint32_t root_length,
                               const char *path, uint32_t path_length,
                               uint32_t flags, libliui_unix_file **out_file);

LIBLIUI_UNIX_API libliui_result
libliui_unix_file_close(libliui_unix_file *file);

/*
 * pread/pwrite use explicit byte offsets so one handle can serve sequential
 * and random access. read sets *out_eof when the returned range reaches the
 * current end of the file (or the handle is at EOF). capacity is in bytes.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_file_read(libliui_unix_file *file, uint64_t offset,
                       uint8_t *out_data, uint32_t capacity,
                       uint32_t *out_length, bool *out_eof);

LIBLIUI_UNIX_API libliui_result
libliui_unix_file_write(libliui_unix_file *file, uint64_t offset,
                        const uint8_t *data, uint32_t length,
                        uint32_t *out_written);

LIBLIUI_UNIX_API libliui_result
libliui_unix_file_truncate(libliui_unix_file *file, uint64_t length);

LIBLIUI_UNIX_API libliui_result
libliui_unix_file_get_stat(libliui_unix_file *file,
                           libliui_unix_file_stat *out_stat);

LIBLIUI_UNIX_API libliui_result
libliui_unix_file_sync(libliui_unix_file *file, bool data_only);

LIBLIUI_UNIX_API libliui_result
libliui_unix_file_chmod(libliui_unix_file *file, uint32_t mode);

/*
 * Native directory iteration. Names are returned as raw bytes without a NUL
 * terminator; name_capacity is caller-provided. "." and ".." are skipped.
 * next succeeds with *out_name_length == 0 at end of directory, or with
 * INVALID_ARGUMENT and errno=ERANGE when the name does not fit.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_directory_open(const char *path, uint32_t path_length,
                            libliui_unix_directory **out_directory);

LIBLIUI_UNIX_API libliui_result
libliui_unix_directory_next(libliui_unix_directory *directory,
                            char *out_name, uint32_t name_capacity,
                            uint32_t *out_name_length, uint32_t *out_kind);

LIBLIUI_UNIX_API libliui_result
libliui_unix_directory_close(libliui_unix_directory *directory);

/*
 * Remote file handles served by libliui-unixd. Handles belong to one client
 * connection and become invalid when closed or when the client is destroyed.
 * open/read/write/stat/sync/truncate mirror the local file API. One remote
 * read or write transfers at most 8 MiB of payload; larger requests return
 * INVALID_ARGUMENT. errno carries the remote system error when available.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_client_file_open(libliui_unix_client *client,
                              const char *path, uint32_t path_length,
                              uint32_t flags, uint64_t *out_handle);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_file_open_beneath(libliui_unix_client *client,
                                      const char *root, uint32_t root_length,
                                      const char *path, uint32_t path_length,
                                      uint32_t flags,
                                      uint64_t *out_handle);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_file_close(libliui_unix_client *client,
                               uint64_t handle);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_file_read(libliui_unix_client *client, uint64_t handle,
                              uint64_t offset, uint8_t *out_data,
                              uint32_t capacity, uint32_t *out_length,
                              bool *out_eof);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_file_write(libliui_unix_client *client, uint64_t handle,
                               uint64_t offset, const uint8_t *data,
                               uint32_t length, uint32_t *out_written);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_file_truncate(libliui_unix_client *client,
                                  uint64_t handle, uint64_t length);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_file_get_stat(libliui_unix_client *client,
                                  uint64_t handle,
                                  libliui_unix_file_stat *out_stat);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_file_sync(libliui_unix_client *client, uint64_t handle,
                              bool data_only);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_directory_open(libliui_unix_client *client,
                                   const char *path, uint32_t path_length,
                                   uint64_t *out_handle);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_directory_next(libliui_unix_client *client,
                                   uint64_t handle, char *out_name,
                                   uint32_t name_capacity,
                                   uint32_t *out_name_length,
                                   uint32_t *out_kind);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_directory_close(libliui_unix_client *client,
                                    uint64_t handle);

#ifdef __cplusplus
}
#endif
