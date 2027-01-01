// R12 ENOSPC 故障注入 LD_PRELOAD shim（仅测试构建产物，不进安装/ABI）
// 仅当 fd 的 /proc/self/fd 路径以 JING_ENOSPC_PREFIX 开头且开关文件 JING_ENOSPC_FLAG 存在时，
// 对 write/pwrite64/writev 返回 -1 且 errno=ENOSPC（模拟磁盘写满）。绕过 libc stdio 缓冲直走真实 syscall。
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

static int should_fail(int fd) {
    if (fd < 0) return 0;
    const char *prefix = getenv("JING_ENOSPC_PREFIX");
    const char *flag = getenv("JING_ENOSPC_FLAG");
    if (!prefix || !*prefix || !flag || !*flag) return 0;
    // 先快速判断开关文件是否存在（开销极小的 faccessat syscall）
    if (syscall(SYS_faccessat, AT_FDCWD, flag, F_OK, 0) != 0) return 0;
    char linkp[64];
    int n = snprintf(linkp, sizeof(linkp), "/proc/self/fd/%d", fd);
    if (n <= 0) return 0;
    char target[1024];
    ssize_t len = readlink(linkp, target, sizeof(target) - 1);
    if (len <= 0) return 0;
    target[len] = '\0';
    size_t plen = strlen(prefix);
    return strncmp(target, prefix, plen) == 0 ? 1 : 0;
}

ssize_t write(int fd, const void *buf, size_t count) {
    if (should_fail(fd)) { errno = ENOSPC; return -1; }
    return (ssize_t)syscall(SYS_write, fd, buf, count);
}

ssize_t pwrite(int fd, const void *buf, size_t count, off_t offset) {
    if (should_fail(fd)) { errno = ENOSPC; return -1; }
    return (ssize_t)syscall(SYS_pwrite64, fd, buf, count, offset);
}

ssize_t pwrite64(int fd, const void *buf, size_t count, off_t offset) {
    if (should_fail(fd)) { errno = ENOSPC; return -1; }
    return (ssize_t)syscall(SYS_pwrite64, fd, buf, count, offset);
}

ssize_t writev(int fd, const struct iovec *iov, int iovcnt) {
    if (should_fail(fd)) { errno = ENOSPC; return -1; }
    return (ssize_t)syscall(SYS_writev, fd, iov, iovcnt);
}

int fsync(int fd) {
    if (should_fail(fd)) { errno = ENOSPC; return -1; }
    return (int)syscall(SYS_fsync, fd);
}

int fdatasync(int fd) {
    if (should_fail(fd)) { errno = ENOSPC; return -1; }
    return (int)syscall(SYS_fdatasync, fd);
}
