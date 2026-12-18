#include "storage_capabilities.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/btrfs.h>
#include <linux/fs.h>
#include <linux/magic.h>
#include <spawn.h>
#include <string>
#include <string_view>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

extern char **environ;

namespace jing {
namespace {

std::string fs_type_name(long type) {
    switch (type) {
        case EXT4_SUPER_MAGIC:
            return "ext4";
        case BTRFS_SUPER_MAGIC:
            return "btrfs";
        case XFS_SUPER_MAGIC:
            return "xfs";
        case 0x2FC12FC1L:
            return "zfs";
        case TMPFS_MAGIC:
            return "tmpfs";
        case 0x794C7630L:
            return "overlay";
        default:
            return "unknown";
    }
}

int run_quiet(const char *program, std::vector<std::string> args) {
    std::vector<char *> argv;
    argv.reserve(args.size() + 1);
    for (std::string &argument : args) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    if (::posix_spawn_file_actions_init(&actions) != 0) {
        return -1;
    }
    bool ok =
        ::posix_spawn_file_actions_addopen(
            &actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0) == 0 &&
        ::posix_spawn_file_actions_addopen(
            &actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0) == 0;
    pid_t pid = -1;
    int result = -1;
    if (ok) {
        result = ::posix_spawnp(&pid, program, &actions, nullptr,
                                argv.data(), environ);
    }
    ::posix_spawn_file_actions_destroy(&actions);
    if (!ok || result != 0 || pid <= 0) {
        return -1;
    }
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            return -1;
        }
    }
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return -1;
}

bool probe_reflink(const std::filesystem::path &directory) {
    const std::filesystem::path source =
        directory / (".jing-reflink-src-" +
                     std::to_string(static_cast<long long>(::getpid())));
    const std::filesystem::path target =
        directory / (".jing-reflink-dst-" +
                     std::to_string(static_cast<long long>(::getpid())));
    std::error_code error;
    std::filesystem::remove(source, error);
    std::filesystem::remove(target, error);
    int source_fd = -1;
    int target_fd = -1;
    bool supported = false;
    {
        source_fd = ::open(source.c_str(),
                           O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0600);
        target_fd = ::open(target.c_str(),
                           O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0600);
        if (source_fd >= 0 && target_fd >= 0) {
            const char byte = 'x';
            if (::write(source_fd, &byte, 1) == 1) {
                supported = ::ioctl(target_fd, FICLONE, source_fd) == 0;
            }
        }
    }
    if (source_fd >= 0) {
        (void)::close(source_fd);
    }
    if (target_fd >= 0) {
        (void)::close(target_fd);
    }
    std::filesystem::remove(source, error);
    std::filesystem::remove(target, error);
    return supported;
}

} // namespace

bool is_btrfs_subvolume_root(const std::filesystem::path &directory) {
    const int fd = ::open(directory.c_str(),
                          O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    btrfs_ioctl_get_subvol_info_args info{};
    const bool has_info =
        ::ioctl(fd, BTRFS_IOC_GET_SUBVOL_INFO, &info) == 0;
    struct stat status {};
    const bool has_stat = has_info && ::fstat(fd, &status) == 0;
    (void)::close(fd);
    if (!has_info || !has_stat) {
        return false;
    }
    // Btrfs reserves inode 256 for a subvolume root; treeid 5 is the
    // filesystem's top-level subvolume, which we do not snapshot.
    if (info.treeid == 5) {
        return false;
    }
    if (status.st_ino == 256) {
        return true;
    }
    // Compatibility fallback: some test/helper environments expose a
    // subvolume through the command even when the ioctl reports a parent
    // tree. On a real non-root directory the command rejects it.
    return run_quiet("btrfs", {"btrfs", "subvolume", "show",
                                directory.string()}) == 0;
}

std::expected<StorageCapabilities, std::string>
detect_storage_capabilities(const std::filesystem::path &directory) {
    struct statfs info {};
    if (::statfs(directory.c_str(), &info) != 0) {
        return std::unexpected(
            std::string("statfs failed: ") + std::strerror(errno));
    }
    StorageCapabilities capabilities;
    capabilities.fs_type = fs_type_name(
        static_cast<long>(info.f_type));
    capabilities.reflink = probe_reflink(directory);
    if (capabilities.fs_type == "btrfs") {
        capabilities.btrfs_subvolume =
            is_btrfs_subvolume_root(directory);
        capabilities.snapshot_supported =
            capabilities.btrfs_subvolume;
        capabilities.snapshot_kind =
            capabilities.snapshot_supported ? "btrfs" : "";
    }
    return capabilities;
}

std::expected<void, std::string>
create_storage_snapshot(const std::filesystem::path &source,
                        const std::filesystem::path &destination) {
    auto capabilities = detect_storage_capabilities(source);
    if (!capabilities) {
        return std::unexpected(capabilities.error());
    }
    if (!capabilities->snapshot_supported) {
        return std::unexpected(
            "当前状态目录不支持文件系统快照（需要 btrfs 子卷）");
    }
    std::error_code error;
    const std::filesystem::path parent = destination.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, error);
        if (error) {
            return std::unexpected(
                "不能创建快照父目录: " + error.message());
        }
    }
    if (std::filesystem::exists(destination, error)) {
        return std::unexpected("快照目标已存在: " +
                               destination.string());
    }
    if (capabilities->snapshot_kind == "btrfs") {
        const int source_fd = ::open(
            source.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (source_fd >= 0) {
            const int synced = ::syncfs(source_fd);
            const int sync_error = errno;
            (void)::close(source_fd);
            if (synced != 0) {
                return std::unexpected(
                    std::string("syncfs failed: ") +
                    std::strerror(sync_error));
            }
        }
        if (const int status =
                run_quiet("btrfs",
                          {"btrfs", "subvolume", "snapshot", "-r",
                           source.string(), destination.string()});
            status != 0) {
            return std::unexpected("btrfs 快照失败");
        }
        return {};
    }
    return std::unexpected("没有可用的快照 provider");
}

std::expected<bool, std::string>
copy_file_reflink(const std::filesystem::path &source,
                  const std::filesystem::path &destination) {
    const int source_fd =
        ::open(source.c_str(), O_RDONLY | O_CLOEXEC);
    if (source_fd < 0) {
        return std::unexpected(
            std::string("不能读取源文件: ") + std::strerror(errno));
    }
    std::error_code error;
    std::filesystem::remove(destination, error);
    const int destination_fd =
        ::open(destination.c_str(),
               O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (destination_fd < 0) {
        const int open_error = errno;
        (void)::close(source_fd);
        return std::unexpected(
            std::string("不能创建目标文件: ") +
            std::strerror(open_error));
    }
    const int cloned = ::ioctl(destination_fd, FICLONE, source_fd);
    (void)::close(source_fd);
    if (cloned == 0) {
        (void)::close(destination_fd);
        return true;
    }
    (void)::close(destination_fd);
    std::filesystem::remove(destination, error);
    std::filesystem::copy_file(
        source, destination,
        std::filesystem::copy_options::overwrite_existing, error);
    if (error) {
        return std::unexpected("文件复制失败: " + error.message());
    }
    return false;
}

std::expected<void, std::string>
delete_storage_snapshot(const std::filesystem::path &snapshot) {
    if (run_quiet("btrfs",
                  {"btrfs", "subvolume", "delete",
                   snapshot.string()}) != 0) {
        return std::unexpected("btrfs 快照删除失败");
    }
    return {};
}

} // namespace jing
