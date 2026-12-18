#include "backup.hpp"
#include "storage_capabilities.hpp"

#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <limits>
#include <pwd.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

using Path = std::filesystem::path;

struct Identity {
    uid_t uid = 0;
    gid_t gid = 0;
    Path home;
};

struct SnapshotRoot {
    Path path;
};

std::string program_path(const char *fallback) {
    std::error_code error;
    for (const char *candidate :
         {"/usr/bin/btrfs", "/usr/sbin/btrfs"}) {
        if (std::filesystem::exists(candidate, error)) {
            return candidate;
        }
    }
    return fallback;
}

std::expected<Identity, std::string> current_identity() {
    if (::geteuid() != 0) {
        return std::unexpected("快照 helper 需要以 root 身份运行");
    }
    const char *uid_text = std::getenv("PKEXEC_UID");
    if (uid_text == nullptr || *uid_text == '\0') {
        return std::unexpected(
            "缺少 PKEXEC_UID；请通过 pkexec 启动 helper");
    }
    unsigned long value = 0;
    const std::string_view text(uid_text);
    const auto [end, error] =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc() || end != text.data() + text.size() ||
        value > static_cast<unsigned long>(
                    std::numeric_limits<uid_t>::max())) {
        return std::unexpected("PKEXEC_UID 无效");
    }
    const uid_t uid = static_cast<uid_t>(value);
    const passwd *password = ::getpwuid(uid);
    if (password == nullptr || password->pw_dir == nullptr ||
        *password->pw_dir == '\0') {
        return std::unexpected("找不到调用者的家目录");
    }
    std::error_code filesystem_error;
    const Path home =
        std::filesystem::weakly_canonical(Path(password->pw_dir),
                                          filesystem_error);
    if (filesystem_error) {
        return std::unexpected("不能解析调用者家目录: " +
                               filesystem_error.message());
    }
    return Identity{uid, password->pw_gid, home};
}

bool under_home(const Identity &identity, const Path &path) {
    return path != identity.home &&
           jing::path_is_within(identity.home, path);
}

std::expected<Path, std::string>
canonical_existing(const Path &path) {
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        return std::unexpected("路径不存在: " + path.string());
    }
    if (error) {
        return std::unexpected("不能检查路径: " + error.message());
    }
    const auto canonical =
        std::filesystem::weakly_canonical(path, error);
    if (error) {
        return std::unexpected("不能解析路径: " + error.message());
    }
    return canonical;
}

std::expected<SnapshotRoot, std::string>
prepare_snapshot_root(const Identity &identity, const Path &path) {
    std::error_code error;
    const auto canonical =
        std::filesystem::weakly_canonical(path, error);
    if (error || !under_home(identity, canonical)) {
        return std::unexpected(
            "快照目录必须位于调用者家目录内");
    }
    std::filesystem::create_directories(canonical, error);
    if (error) {
        return std::unexpected("不能创建快照目录: " +
                               error.message());
    }
    struct stat status {};
    if (::lstat(canonical.c_str(), &status) != 0 ||
        !S_ISDIR(status.st_mode)) {
        return std::unexpected("快照目录不是普通目录");
    }
    if (::chown(canonical.c_str(), 0, 0) != 0 ||
        ::chmod(canonical.c_str(), 0755) != 0) {
        return std::unexpected(
            std::string("不能设置快照目录权限: ") +
            std::strerror(errno));
    }
    return SnapshotRoot{canonical};
}

std::expected<Path, std::string>
ensure_subvolume(const Identity &identity, const Path &input) {
    std::error_code error;
    const auto status = std::filesystem::symlink_status(input, error);
    if (error || status.type() == std::filesystem::file_type::not_found) {
        return std::unexpected("路径不存在: " + input.string());
    }
    if (std::filesystem::is_symlink(status)) {
        return std::unexpected("工作区路径不能是符号链接");
    }
    if (!std::filesystem::is_directory(status)) {
        return std::unexpected("工作区路径不是目录");
    }
    const auto canonical =
        std::filesystem::weakly_canonical(input, error);
    if (error || !under_home(identity, canonical)) {
        return std::unexpected(
            "工作区路径必须位于调用者家目录内");
    }
    struct stat directory_status {};
    if (::stat(canonical.c_str(), &directory_status) != 0) {
        return std::unexpected(
            std::string("不能读取工作区状态: ") +
            std::strerror(errno));
    }
    if (directory_status.st_uid != identity.uid) {
        return std::unexpected(
            "工作区目录不属于调用者");
    }
    if (jing::is_btrfs_subvolume_root(canonical)) {
        return canonical;
    }
    if (!std::filesystem::is_empty(canonical, error) || error) {
        return std::unexpected(
            "只有空目录才能初始化为 btrfs 子卷");
    }

    const Path temporary =
        canonical.parent_path() /
        (canonical.filename().string() + ".jing-subvolume-old");
    if (std::filesystem::exists(temporary, error)) {
        return std::unexpected("临时回退路径已存在: " +
                               temporary.string());
    }
    std::filesystem::rename(canonical, temporary, error);
    if (error) {
        return std::unexpected("不能重命名工作区目录: " +
                               error.message());
    }
    const std::string btrfs = program_path("btrfs");
    auto created = jing::run_process(
        {btrfs, "subvolume", "create", canonical.string()});
    if (!created) {
        std::filesystem::rename(temporary, canonical, error);
        return std::unexpected(created.error());
    }
    if (created->exit_code != 0) {
        std::filesystem::rename(temporary, canonical, error);
        std::string message =
            "btrfs subvolume create 失败";
        if (!created->output.empty()) {
            message += ": " + created->output;
        }
        return std::unexpected(message);
    }
    if (::chown(canonical.c_str(), identity.uid, identity.gid) != 0 ||
        ::chmod(canonical.c_str(),
                directory_status.st_mode & 07777) != 0) {
        const int change_error = errno;
        (void)jing::run_process(
            {btrfs, "subvolume", "delete", canonical.string()});
        std::filesystem::rename(temporary, canonical, error);
        return std::unexpected(
            std::string("不能恢复工作区所有权: ") +
            std::strerror(change_error));
    }
    std::filesystem::remove(temporary, error);
    return canonical;
}

bool valid_label(std::string_view label) {
    if (label.empty() || label.size() > 32) {
        return false;
    }
    for (const char character : label) {
        const bool allowed =
            (character >= 'a' && character <= 'z') ||
            (character >= 'A' && character <= 'Z') ||
            (character >= '0' && character <= '9') ||
            character == '-' || character == '_';
        if (!allowed) {
            return false;
        }
    }
    return true;
}

bool valid_snapshot_name(std::string_view name) {
    if (name.size() <= 5 || name.size() > 128 ||
        name.starts_with("jing-") == false) {
        return false;
    }
    return valid_label(name.substr(5));
}

std::string timestamp_name(std::string_view label) {
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds =
        std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    ::localtime_r(&seconds, &local);
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S",
                  &local);
    return "jing-" + std::string(label) + "-" + buffer;
}

std::expected<Path, std::string>
snapshot_workspace(const Identity &identity, const Path &source_input,
                   const Path &root_input, std::string_view label) {
    if (!valid_label(label)) {
        return std::unexpected(
            "快照标签只能包含字母、数字、横线和下划线");
    }
    auto source = canonical_existing(source_input);
    if (!source) {
        return std::unexpected(source.error());
    }
    struct stat source_status {};
    if (::stat(source->c_str(), &source_status) != 0 ||
        !S_ISDIR(source_status.st_mode)) {
        return std::unexpected("快照源不是目录");
    }
    if (source_status.st_uid != identity.uid) {
        return std::unexpected("快照源不属于调用者");
    }
    if (!jing::is_btrfs_subvolume_root(*source)) {
        return std::unexpected(
            "快照源不是 btrfs 子卷；请先在设置中初始化工作区子卷");
    }
    std::error_code root_error;
    const auto root_canonical =
        std::filesystem::weakly_canonical(root_input, root_error);
    if (root_error || !under_home(identity, root_canonical)) {
        return std::unexpected(
            "快照目录必须位于调用者家目录内");
    }
    if (jing::path_is_within(*source, root_canonical) ||
        jing::path_is_within(root_canonical, *source)) {
        return std::unexpected(
            "快照目录不能与快照源互相包含");
    }
    auto root = prepare_snapshot_root(identity, root_input);
    if (!root) {
        return std::unexpected(root.error());
    }
    const std::string base = timestamp_name(label);
    Path destination;
    std::error_code error;
    for (int suffix = 0; suffix < 100; ++suffix) {
        std::string name = base;
        if (suffix > 0) {
            name += "-" + std::to_string(suffix);
        }
        destination = root->path / name;
        if (!std::filesystem::exists(destination, error)) {
            break;
        }
    }
    if (std::filesystem::exists(destination, error)) {
        return std::unexpected("不能生成唯一的快照名称");
    }

    const int source_fd = ::open(
        source->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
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
    const std::string btrfs = program_path("btrfs");
    auto created = jing::run_process(
        {btrfs, "subvolume", "snapshot", "-r",
         source->string(), destination.string()});
    if (!created) {
        return std::unexpected(created.error());
    }
    if (created->exit_code != 0) {
        std::string message = "btrfs 快照失败";
        if (!created->output.empty()) {
            message += ": " + created->output;
        }
        return std::unexpected(message);
    }
    return destination;
}

std::expected<void, std::string>
delete_snapshot(const Identity &identity, const Path &root_input,
                std::string_view name) {
    if (!valid_snapshot_name(name)) {
        return std::unexpected("无效的快照名称");
    }
    std::error_code error;
    const auto root =
        std::filesystem::weakly_canonical(root_input, error);
    if (error || !under_home(identity, root)) {
        return std::unexpected(
            "快照目录必须位于调用者家目录内");
    }
    const Path snapshot = root / Path(std::string(name));
    if (!jing::is_btrfs_subvolume_root(snapshot)) {
        return std::unexpected("目标不是 btrfs 快照");
    }
    const std::string btrfs = program_path("btrfs");
    auto removed = jing::run_process(
        {btrfs, "subvolume", "delete", snapshot.string()});
    if (!removed) {
        return std::unexpected(removed.error());
    }
    if (removed->exit_code != 0) {
        std::string message = "删除 btrfs 快照失败";
        if (!removed->output.empty()) {
            message += ": " + removed->output;
        }
        return std::unexpected(message);
    }
    return {};
}

std::vector<std::string> prune_snapshots(
    const Identity &identity, const Path &root_input,
    int argc, char **argv, int first_name) {
    std::vector<std::string> failures;
    for (int index = first_name; index < argc; ++index) {
        const std::string name = argv[index];
        auto removed =
            delete_snapshot(identity, root_input, name);
        if (!removed) {
            failures.push_back(name + ": " + removed.error());
        }
    }
    return failures;
}

void print_usage(const char *program) {
    std::printf(
        "usage: %s <operation> [arguments]\n"
        "  ensure-subvolume <path>\n"
        "  snapshot <source> <snapshot-root> [label]\n"
        "  snapshot-prune <source> <snapshot-root> <label> "
        "<delete-name>...\n"
        "  prune <snapshot-root> <delete-name>...\n"
        "  delete <snapshot-root> <snapshot-name>\n"
        "  list <snapshot-root>\n",
        program);
}

} // namespace

int main(int argc, char **argv) {
    if (argc >= 2 &&
        (std::string_view(argv[1]) == "--help" ||
         std::string_view(argv[1]) == "-h")) {
        print_usage(argv[0]);
        return 0;
    }
    if (argc < 2) {
        print_usage(argv[0]);
        return 2;
    }
    auto identity = current_identity();
    if (!identity) {
        std::fprintf(stderr, "jing-backup-helper: %s\n",
                     identity.error().c_str());
        return 1;
    }
    const std::string_view operation = argv[1];
    if (operation == "ensure-subvolume" && argc == 3) {
        auto result = ensure_subvolume(*identity, argv[2]);
        if (!result) {
            std::fprintf(stderr, "jing-backup-helper: %s\n",
                         result.error().c_str());
            return 1;
        }
        std::printf("%s\n", result->c_str());
        return 0;
    }
    if (operation == "snapshot" && (argc == 4 || argc == 5)) {
        const std::string label = argc == 5 ? argv[4] : "snapshot";
        auto result = snapshot_workspace(*identity, argv[2], argv[3],
                                         label);
        if (!result) {
            std::fprintf(stderr, "jing-backup-helper: %s\n",
                         result.error().c_str());
            return 1;
        }
        std::printf("%s\n", result->c_str());
        return 0;
    }
    if (operation == "snapshot-prune" && argc >= 6) {
        auto created = snapshot_workspace(
            *identity, argv[2], argv[3], argv[4]);
        if (!created) {
            std::fprintf(stderr, "jing-backup-helper: %s\n",
                         created.error().c_str());
            return 1;
        }
        std::printf("%s\n", created->c_str());
        const auto failures = prune_snapshots(
            *identity, argv[3], argc, argv, 5);
        for (const std::string &failure : failures) {
            std::printf("prune-failed %s\n", failure.c_str());
        }
        return 0;
    }
    if (operation == "prune" && argc >= 4) {
        const auto failures = prune_snapshots(
            *identity, argv[2], argc, argv, 3);
        for (const std::string &failure : failures) {
            std::fprintf(stderr, "jing-backup-helper: %s\n",
                         failure.c_str());
        }
        if (!failures.empty()) {
            return 1;
        }
        std::printf("pruned\n");
        return 0;
    }
    if (operation == "delete" && argc == 4) {
        auto result = delete_snapshot(*identity, argv[2], argv[3]);
        if (!result) {
            std::fprintf(stderr, "jing-backup-helper: %s\n",
                         result.error().c_str());
            return 1;
        }
        std::printf("deleted\n");
        return 0;
    }
    if (operation == "list" && argc == 3) {
        std::error_code error;
        const auto root =
            std::filesystem::weakly_canonical(argv[2], error);
        if (error || !under_home(*identity, root)) {
            std::fprintf(stderr,
                         "jing-backup-helper: 快照目录必须位于家目录内\n");
            return 1;
        }
        if (std::filesystem::exists(root, error)) {
            for (const auto &entry :
                 std::filesystem::directory_iterator(root, error)) {
                if (error) {
                    break;
                }
                const std::string name =
                    entry.path().filename().string();
                if (valid_snapshot_name(name)) {
                    std::printf("%s\n", name.c_str());
                }
            }
        }
        return error ? 1 : 0;
    }
    print_usage(argv[0]);
    return 2;
}
