#include "file_locks.hpp"
#include "git_history.hpp"

#include "backup.hpp"
#include "session_store.hpp"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace jing {
namespace {

long long setting_number(const SessionStore &store,
                         std::string_view key,
                         long long fallback) {
    const auto value = store.app_setting(std::string(key));
    if (!value || value->empty()) {
        return fallback;
    }
    errno = 0;
    char *end = nullptr;
    const long long parsed =
        std::strtoll(value->c_str(), &end, 10);
    if (errno != 0 || end == value->c_str() || *end != '\0' ||
        parsed < 0) {
        return fallback;
    }
    return parsed;
}

std::filesystem::path normalized_repository(
    const BackupAgentConfig &config) {
    std::error_code error;
    return std::filesystem::absolute(
               config.git_repository, error)
        .lexically_normal();
}

std::filesystem::path archive_root_for(
    const std::filesystem::path &repository) {
    return repository.parent_path() /
           (repository.filename().string() + ".archives");
}

std::string stamp(std::time_t value) {
    std::tm local{};
    ::localtime_r(&value, &local);
    char buffer[32];
    if (std::strftime(buffer, sizeof(buffer),
                      "%Y%m%d-%H%M%S", &local) == 0) {
        return {};
    }
    return buffer;
}

std::optional<std::time_t>
parse_archive_stamp(std::string_view suffix) {
    if (suffix.size() < 15) {
        return std::nullopt;
    }
    int year = 0;
    int month = 0;
    int day = 0;
    int hour = 0;
    int minute = 0;
    int second = 0;
    const std::string text(suffix.substr(0, 15));
    if (std::sscanf(text.c_str(), "%4d%2d%2d-%2d%2d%2d",
                    &year, &month, &day, &hour, &minute,
                    &second) != 6) {
        return std::nullopt;
    }
    std::tm local{};
    local.tm_year = year - 1900;
    local.tm_mon = month - 1;
    local.tm_mday = day;
    local.tm_hour = hour;
    local.tm_min = minute;
    local.tm_sec = second;
    local.tm_isdst = -1;
    const std::time_t parsed = std::mktime(&local);
    if (parsed < 0) {
        return std::nullopt;
    }
    return parsed;
}

std::vector<std::string> git_command(
    const std::filesystem::path &repository,
    std::initializer_list<std::string_view> arguments) {
    std::vector<std::string> command{
        "git", "--git-dir=" + repository.string()};
    for (const auto argument : arguments) {
        command.emplace_back(argument);
    }
    return command;
}

bool parse_timestamp_line(std::string_view line,
                          std::time_t &out) {
    const auto space = line.find(' ');
    const std::string_view first =
        space == std::string_view::npos ? line
                                       : line.substr(0, space);
    long long value = 0;
    const auto [end, error] = std::from_chars(
        first.data(), first.data() + first.size(), value);
    if (error != std::errc() || end != first.data() + first.size() ||
        value < 0) {
        return false;
    }
    out = static_cast<std::time_t>(value);
    return true;
}

struct RepositoryState {
    bool exists = false;
    long long commit_count = 0;
    std::time_t oldest = 0;
};

RepositoryState inspect_repository(
    const std::filesystem::path &repository) {
    RepositoryState state;
    std::error_code error;
    if (!std::filesystem::is_regular_file(
            repository / "HEAD", error) ||
        error) {
        return state;
    }
    state.exists = true;
    // One `git rev-list --timestamp HEAD` yields every commit as
    // "<unix-time> <sha>", newest first: the line count is the commit count
    // and the last line is the oldest commit. This replaces the former
    // `--count` + `--timestamp` pair (two process spawns per startup).
    auto listing = run_process(git_command(
        repository, {"rev-list", "--timestamp", "HEAD"}));
    if (!listing || listing->exit_code != 0) {
        return state;
    }
    std::string_view text = listing->output;
    while (!text.empty() &&
           (text.back() == '\n' || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    if (text.empty()) {
        return state;
    }
    long long count = 0;
    std::string_view last;
    for (std::size_t begin = 0; begin <= text.size();) {
        const auto newline = text.find('\n', begin);
        last = newline == std::string_view::npos
                   ? text.substr(begin)
                   : text.substr(begin, newline - begin);
        ++count;
        if (newline == std::string_view::npos) {
            break;
        }
        begin = newline + 1;
    }
    if (count <= 0) {
        return state;
    }
    state.commit_count = count;
    if (!parse_timestamp_line(last, state.oldest)) {
        state.oldest = 0;
    }
    return state;
}

bool automatic_origin(std::string_view origin) {
    return origin == "auto" || origin == "checkpoint";
}

bool archive_is_repository(const std::filesystem::path &path) {
    std::error_code error;
    return std::filesystem::is_directory(path, error) &&
           std::filesystem::is_regular_file(path / "HEAD",
                                             error) &&
           !error;
}

struct ArchiveRemoval {
    std::filesystem::path path;
    std::vector<std::uint64_t> records;
};

} // namespace

std::string retain_git_history_json(
    SessionStore &store, const BackupAgentConfig &config,
    std::time_t now) {
    nlohmann::json result{
        {"ok", true},
        {"rotated", false},
        {"archive", nullptr},
        {"archives_removed", nlohmann::json::array()},
        {"backups_removed", nlohmann::json::array()},
        {"errors", nlohmann::json::array()},
    };
    if (config.git_repository.empty()) {
        result["skipped"] = "git repository not configured";
        return result.dump();
    }
    if (store.app_setting("git_history_retention_enabled")
            .value_or(std::string("1")) == "0") {
        result["disabled"] = true;
        return result.dump();
    }
    const std::filesystem::path repository =
        normalized_repository(config);
    if (repository.empty()) {
        result["ok"] = false;
        result["errors"].push_back("不能解析 Git 备份库路径");
        return result.dump();
    }
    // DB-10：在 inspect/rotate(rename 活动 bare 库)/prune 全程持同一把跨进程 flock，与 create_git_backup 互斥。
    jing::detail::FlockGuard cross_repo_lock(
        jing::detail::git_repo_flock_path(repository), 15000);
    if (!cross_repo_lock) {
        result["ok"] = false;
        result["errors"].push_back("Git 备份仓库被其它进程锁定（轮转获取跨进程 flock 超时）");
        return result.dump();
    }
    const long long max_commits =
        setting_number(store, "git_history_rotation_max_commits",
                       2000);
    const long long max_age_days =
        setting_number(store, "git_history_rotation_max_age_days",
                       180);
    const long long archive_retention_days =
        setting_number(
            store, "git_history_archive_retention_days", 180);
    const std::time_t effective_now =
        now > 0 ? now : std::time(nullptr);
    const std::filesystem::path archive_root =
        archive_root_for(repository);

    const RepositoryState state = inspect_repository(repository);
    bool rotate = false;
    if (state.exists) {
        if (max_commits > 0 &&
            state.commit_count >= max_commits) {
            rotate = true;
        }
        if (max_age_days > 0 && state.oldest > 0 &&
            effective_now >= state.oldest &&
            effective_now - state.oldest >=
                max_age_days * 86400) {
            rotate = true;
        }
    }
    if (rotate) {
        std::error_code error;
        std::filesystem::create_directories(archive_root, error);
        if (error) {
            result["ok"] = false;
            result["errors"].push_back(
                "不能创建 Git 归档目录: " + error.message());
            return result.dump();
        }
        const auto root_status =
            std::filesystem::symlink_status(archive_root, error);
        if (error ||
            !std::filesystem::is_directory(root_status)) {
            result["ok"] = false;
            result["errors"].push_back(
                "Git 归档目录不可用");
            return result.dump();
        }
        const std::string timestamp = stamp(effective_now);
        if (timestamp.empty()) {
            result["ok"] = false;
            result["errors"].push_back("不能生成 Git 归档时间");
            return result.dump();
        }
        std::filesystem::path archive;
        for (int suffix = 0; suffix < 100; ++suffix) {
            const std::string name =
                suffix == 0
                    ? timestamp
                    : timestamp + "-" +
                          std::to_string(suffix);
            archive = archive_root / name;
            if (!std::filesystem::exists(archive, error) &&
                !error) {
                break;
            }
            error.clear();
        }
        if (archive.empty() ||
            std::filesystem::exists(archive, error)) {
            result["ok"] = false;
            result["errors"].push_back(
                "不能生成唯一的 Git 归档目录");
            return result.dump();
        }
        std::filesystem::rename(repository, archive, error);
        if (error) {
            result["ok"] = false;
            result["errors"].push_back(
                "不能归档 Git 备份库: " + error.message());
            return result.dump();
        }
        auto initialize = run_process(
            {"git", "init", "--bare", repository.string()});
        if (!initialize || initialize->exit_code != 0) {
            std::error_code rollback;
            std::filesystem::rename(archive, repository, rollback);
            result["ok"] = false;
            result["errors"].push_back(
                initialize
                    ? "不能初始化新的 Git 备份库: " +
                          initialize->output
                    : initialize.error());
            return result.dump();
        }
        if (!store.repoint_backups(
                "git", repository.string(), archive.string())) {
            std::error_code cleanup;
            std::filesystem::remove_all(repository, cleanup);
            std::filesystem::rename(archive, repository, cleanup);
            result["ok"] = false;
            result["errors"].push_back(
                "Git 归档后不能更新备份记录，已回滚");
            return result.dump();
        }
        result["rotated"] = true;
        result["archive"] = archive.string();
    }

    if (archive_retention_days > 0) {
        std::error_code error;
        const auto archive_root_status =
            std::filesystem::symlink_status(archive_root, error);
        if (error == std::errc::no_such_file_or_directory) {
            error.clear();
        }
        if (!error &&
            std::filesystem::is_directory(archive_root_status)) {
            const auto newest =
                store.latest_live_backup("git");
            std::vector<ArchiveRemoval> removals;
            for (std::filesystem::directory_iterator iterator(
                     archive_root, error),
                 end;
                 !error && iterator != end;
                 iterator.increment(error)) {
                if (!iterator->is_directory(error) || error) {
                    error.clear();
                    continue;
                }
                const std::filesystem::path archive =
                    iterator->path();
                const std::string name =
                    archive.filename().string();
                const auto timestamp =
                    parse_archive_stamp(name);
                if (!timestamp) {
                    continue;
                }
                if (effective_now < *timestamp ||
                    effective_now - *timestamp <
                        archive_retention_days * 86400) {
                    continue;
                }
                if (!archive_is_repository(archive)) {
                    continue;
                }
                auto records =
                    store.backups_for_target(archive.string(),
                                             "git");
                std::vector<BackupInfo> live;
                bool protected_archive = false;
                for (const auto &backup : records) {
                    if (backup.deleted_at != 0) {
                        continue;
                    }
                    live.push_back(backup);
                    if (!automatic_origin(backup.origin) ||
                        (newest && newest->id == backup.id)) {
                        protected_archive = true;
                    }
                }
                if (protected_archive) {
                    continue;
                }
                removals.push_back(ArchiveRemoval{
                    archive, {}});
                auto &removal = removals.back();
                for (const auto &backup : live) {
                    removal.records.push_back(backup.id);
                }
            }
            if (!error) {
                for (auto &removal : removals) {
                    std::uintmax_t removed = 0;
                    std::error_code remove_error;
                    try {
                        removed = std::filesystem::remove_all(
                            removal.path, remove_error);
                    } catch (const std::exception &exception) {
                        result["errors"].push_back(
                            std::string("删除 Git 归档失败: ") +
                            exception.what());
                        continue;
                    }
                    if (remove_error || removed == 0) {
                        result["errors"].push_back(
                            "删除 Git 归档失败: " +
                            (remove_error
                                 ? remove_error.message()
                                 : std::string(
                                       "没有删除任何文件")));
                        continue;
                    }
                    result["archives_removed"].push_back(
                        removal.path.string());
                    for (const auto id : removal.records) {
                        if (store.mark_backup_deleted(
                                id, "git history retention")) {
                            result["backups_removed"].push_back(id);
                        } else {
                            result["errors"].push_back(
                                "Git 归档已删但备份记录标记失败");
                        }
                    }
                }
            }
        }
        if (error) {
            result["errors"].push_back(
                "枚举 Git 归档失败: " + error.message());
        }
    }
    result["ok"] = result["errors"].empty();
    return result.dump();
}

} // namespace jing
