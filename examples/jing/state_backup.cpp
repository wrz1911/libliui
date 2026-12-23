#include "state_backup.hpp"

#include "backup.hpp"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <unistd.h>

#include <sqlite3.h>

namespace jing {
namespace {

std::string sqlite_message(sqlite3 *database, std::string_view fallback) {
    if (database != nullptr) {
        const char *message = ::sqlite3_errmsg(database);
        if (message != nullptr && *message != '\0') {
            return message;
        }
    }
    return std::string(fallback);
}

bool backup_sqlite(const std::filesystem::path &source,
                   const std::filesystem::path &destination,
                   std::string &error) {
    sqlite3 *source_db = nullptr;
    sqlite3 *destination_db = nullptr;
    const int source_result = ::sqlite3_open_v2(
        source.c_str(), &source_db,
        SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr);
    if (source_result != SQLITE_OK) {
        error = "不能打开状态数据库: " +
                sqlite_message(source_db, "sqlite3_open 失败");
        if (source_db != nullptr) {
            ::sqlite3_close(source_db);
        }
        return false;
    }
    const int destination_result = ::sqlite3_open_v2(
        destination.c_str(), &destination_db,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX,
        nullptr);
    if (destination_result != SQLITE_OK) {
        error = "不能创建状态备份数据库: " +
                sqlite_message(destination_db, "sqlite3_open 失败");
        ::sqlite3_close(source_db);
        if (destination_db != nullptr) {
            ::sqlite3_close(destination_db);
        }
        return false;
    }
    ::sqlite3_busy_timeout(source_db, 5000);
    ::sqlite3_busy_timeout(destination_db, 5000);
    sqlite3_backup *backup = ::sqlite3_backup_init(
        destination_db, "main", source_db, "main");
    if (backup == nullptr) {
        error = "不能启动 SQLite 在线备份: " +
                sqlite_message(destination_db, "sqlite3_backup_init 失败");
        ::sqlite3_close(source_db);
        ::sqlite3_close(destination_db);
        return false;
    }
    int step = SQLITE_OK;
    int busy_retries = 0;
    for (;;) {
        step = ::sqlite3_backup_step(backup, 1000);
        if (step == SQLITE_OK) {
            continue;
        }
        if ((step == SQLITE_BUSY || step == SQLITE_LOCKED) &&
            busy_retries++ < 100) {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(50));
            continue;
        }
        break;
    }
    if (step != SQLITE_DONE) {
        error = "SQLite 在线备份失败: " +
                sqlite_message(destination_db, "sqlite3_backup_step 失败");
        (void)::sqlite3_backup_finish(backup);
        ::sqlite3_close(source_db);
        ::sqlite3_close(destination_db);
        return false;
    }
    const int finish_result = ::sqlite3_backup_finish(backup);
    ::sqlite3_close(source_db);
    ::sqlite3_close(destination_db);
    if (finish_result != SQLITE_OK) {
        error = "SQLite 在线备份收尾失败";
        return false;
    }
    return true;
}

std::expected<std::string, std::string>
unique_name(const std::filesystem::path &directory) {
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds =
        std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    ::localtime_r(&seconds, &local);
    char buffer[32];
    if (std::strftime(buffer, sizeof(buffer),
                      "%Y%m%d-%H%M%S", &local) == 0) {
        return std::unexpected("不能生成状态备份名称");
    }
    const std::string base = std::string("jing-state-") + buffer;
    for (int suffix = 0; suffix < 100; ++suffix) {
        const std::string name =
            suffix == 0
                ? base
                : base + "-" + std::to_string(suffix);
        std::error_code error;
        if (!std::filesystem::exists(directory / name, error) &&
            !error) {
            return name;
        }
    }
    return std::unexpected("不能生成唯一的状态备份名称");
}

bool copy_tree(const std::filesystem::path &source,
               const std::filesystem::path &destination,
               std::string &error) {
    std::error_code filesystem_error;
    if (!std::filesystem::exists(source, filesystem_error) ||
        filesystem_error) {
        return true;
    }
    std::filesystem::copy(
        source, destination,
        std::filesystem::copy_options::recursive |
            std::filesystem::copy_options::copy_symlinks |
            std::filesystem::copy_options::overwrite_existing,
        filesystem_error);
    if (filesystem_error) {
        error = "不能复制 " + source.string() + ": " +
                filesystem_error.message();
        return false;
    }
    return true;
}

std::filesystem::path previous_state_backup(
    const std::filesystem::path &directory,
    std::string_view current_name) {
    std::filesystem::path previous;
    std::string previous_name;
    std::error_code error;
    for (std::filesystem::directory_iterator iterator(
             directory, error),
         end;
         !error && iterator != end; iterator.increment(error)) {
        const std::string name =
            iterator->path().filename().string();
        if (name == current_name ||
            !name.starts_with("jing-state-") ||
            !iterator->is_directory(error) || error) {
            error.clear();
            continue;
        }
        if (previous_name.empty() || name > previous_name) {
            previous = iterator->path();
            previous_name = name;
        }
    }
    return previous;
}

bool copy_blobs(const std::filesystem::path &source,
                const std::filesystem::path &destination,
                const std::filesystem::path &previous_source,
                std::string &error) {
    std::error_code filesystem_error;
    if (!std::filesystem::exists(source, filesystem_error) ||
        filesystem_error) {
        return true;
    }
    if (previous_source.empty()) {
        return copy_tree(source, destination, error);
    }
    std::filesystem::create_directories(destination,
                                        filesystem_error);
    if (filesystem_error) {
        error = "不能创建状态备份 blobs 目录: " +
                filesystem_error.message();
        return false;
    }
    std::filesystem::recursive_directory_iterator iterator(
        source,
        std::filesystem::directory_options::skip_permission_denied,
        filesystem_error);
    const std::filesystem::recursive_directory_iterator end;
    for (; !filesystem_error && iterator != end;
         iterator.increment(filesystem_error)) {
        const auto relative =
            std::filesystem::relative(iterator->path(), source,
                                      filesystem_error);
        if (filesystem_error) {
            break;
        }
        const auto target = destination / relative;
        const auto status = iterator->symlink_status(filesystem_error);
        if (filesystem_error) {
            break;
        }
        if (std::filesystem::is_directory(status)) {
            std::filesystem::create_directories(target,
                                                filesystem_error);
            if (filesystem_error) {
                break;
            }
            continue;
        }
        if (std::filesystem::is_symlink(status)) {
            std::filesystem::create_symlink(
                std::filesystem::read_symlink(iterator->path(),
                                               filesystem_error),
                target, filesystem_error);
            if (filesystem_error) {
                break;
            }
            continue;
        }
        if (!std::filesystem::is_regular_file(status)) {
            continue;
        }
        const auto previous = previous_source / relative;
        const auto current_size =
            iterator->file_size(filesystem_error);
        if (filesystem_error) {
            break;
        }
        const auto previous_size =
            std::filesystem::is_regular_file(previous,
                                             filesystem_error)
                ? std::filesystem::file_size(previous,
                                             filesystem_error)
                : 0;
        if (!filesystem_error &&
            previous_size == current_size &&
            std::filesystem::is_regular_file(previous,
                                             filesystem_error)) {
            std::filesystem::create_hard_link(
                previous, target, filesystem_error);
            if (!filesystem_error) {
                continue;
            }
            filesystem_error.clear();
        }
        std::filesystem::copy_file(
            iterator->path(), target,
            std::filesystem::copy_options::overwrite_existing,
            filesystem_error);
        if (filesystem_error) {
            break;
        }
        std::filesystem::permissions(
            target, std::filesystem::status(iterator->path()).permissions(),
            std::filesystem::perm_options::replace,
            filesystem_error);
        if (filesystem_error) {
            break;
        }
    }
    if (filesystem_error) {
        error = "不能复制状态 blobs: " +
                filesystem_error.message();
        return false;
    }
    return true;
}

std::string readme_text(
    const std::filesystem::path &state_root,
    const std::filesystem::path &backup_root) {
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds =
        std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    ::localtime_r(&seconds, &local);
    char timestamp[32] = {};
    (void)std::strftime(timestamp, sizeof(timestamp),
                        "%Y-%m-%d %H:%M:%S", &local);
    return
        "Jing selective state backup\n"
        "Created: " + std::string(timestamp) + "\n"
        "Source state: " + state_root.string() + "\n"
        "Backup directory: " + backup_root.string() + "\n\n"
        "Included: jing.sqlite3 (SQLite online backup), archive/, "
        "blobs/, tools/.\n"
        "Excluded: deepseek-account.json, deepseek-device.json, exports/, "
        "snapshots/, keys and any unknown files.\n\n"
        "Restore offline with Jing stopped: copy jing.sqlite3, archive/, "
        "blobs/ and tools/ back to the state directory. Do not replace the "
        "live database while Jing is running.\n";
}

} // namespace

std::expected<StateBackupResult, std::string>
create_state_backup(const std::filesystem::path &state_root,
                    const std::filesystem::path &destination_root) {
    std::error_code error;
    const auto source =
        std::filesystem::weakly_canonical(state_root, error);
    if (error || !std::filesystem::is_directory(source, error)) {
        return std::unexpected("状态目录不存在");
    }
    const auto database = source / "jing.sqlite3";
    if (!std::filesystem::is_regular_file(database, error) || error) {
        return std::unexpected("状态目录缺少 jing.sqlite3");
    }
    std::filesystem::create_directories(destination_root, error);
    if (error) {
        return std::unexpected("不能创建状态备份根目录: " +
                               error.message());
    }
    const auto destination =
        std::filesystem::weakly_canonical(destination_root, error);
    if (error || !std::filesystem::is_directory(destination, error)) {
        return std::unexpected("状态备份路径不是目录");
    }
    if (path_is_within(source, destination)) {
        return std::unexpected("状态备份目录不能位于状态目录内");
    }
    auto name = unique_name(destination);
    if (!name) {
        return std::unexpected(name.error());
    }
    const std::filesystem::path backup =
        destination / *name;
    const std::filesystem::path staging =
        destination / (".tmp-" + *name + "-" +
                       std::to_string(static_cast<long long>(::getpid())));
    const auto previous = previous_state_backup(destination, *name);
    std::filesystem::create_directory(staging, error);
    if (error) {
        return std::unexpected("不能创建状态备份临时目录: " +
                               error.message());
    }
    auto cleanup = [&] {
        std::error_code cleanup_error;
        std::filesystem::remove_all(staging, cleanup_error);
    };

    std::string failure;
    if (!backup_sqlite(database, staging / "jing.sqlite3", failure)) {
        cleanup();
        return std::unexpected(failure);
    }
    if (!copy_blobs(source / "blobs", staging / "blobs",
                    previous.empty() ? std::filesystem::path{}
                                     : previous / "blobs",
                    failure) ||
        !copy_tree(source / "tools", staging / "tools", failure)) {
        cleanup();
        return std::unexpected(failure);
    }
    {
        const auto archive_source = source / "archive";
        if (std::filesystem::is_directory(archive_source, error)) {
            const auto archive_destination = staging / "archive";
            std::filesystem::create_directories(
                archive_destination, error);
            if (error) {
                cleanup();
                return std::unexpected(
                    "不能创建状态归档副本: " + error.message());
            }
            const auto archive_database =
                archive_source / "jing-archive.sqlite3";
            if (std::filesystem::is_regular_file(
                    archive_database, error)) {
                if (!backup_sqlite(
                        archive_database,
                        archive_destination /
                            "jing-archive.sqlite3",
                        failure)) {
                    cleanup();
                    return std::unexpected(failure);
                }
            }
            if (!copy_blobs(
                    archive_source / "blobs",
                    archive_destination / "blobs",
                    previous.empty()
                        ? std::filesystem::path{}
                        : previous / "archive" / "blobs",
                    failure)) {
                cleanup();
                return std::unexpected(failure);
            }
        }
    }
    {
        std::ofstream readme(staging / "README.txt",
                             std::ios::binary | std::ios::trunc);
        if (!readme) {
            cleanup();
            return std::unexpected("不能写入状态备份说明");
        }
        const std::string text = readme_text(source, backup);
        readme.write(text.data(),
                     static_cast<std::streamsize>(text.size()));
        if (!readme) {
            cleanup();
            return std::unexpected("状态备份说明写入失败");
        }
    }
    error.clear();
    std::filesystem::rename(staging, backup, error);
    if (error) {
        cleanup();
        return std::unexpected("不能提交状态备份目录: " +
                               error.message());
    }
    return StateBackupResult{backup.string()};
}

} // namespace jing
