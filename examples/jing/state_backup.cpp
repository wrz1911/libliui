#include <mutex>
#include <nlohmann/json.hpp>
#include "file_locks.hpp"
#include "storage_capabilities.hpp"
#include "session_store.hpp"
#include "state_backup.hpp"

#include "backup.hpp"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <algorithm>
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
        // DB-10：废除跨备份按 size 硬链接（同 size 不同内容会错链、改前次备份会污染新备份）；
        // 统一用 reflink(FICLONE) 克隆源 blob（COW 独立 inode，不支持时 copy_file_reflink 内部自动回退普通复制）。
        (void)previous_source;
        const auto cloned = copy_file_reflink(iterator->path(), target);
        if (!cloned) {
            error = cloned.error();
            filesystem_error = std::error_code(EIO, std::generic_category());
        }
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

// ===== R12 DB-10 reconcile helpers =====

namespace {

nlohmann::json collect_db_stats_json(const std::filesystem::path &db_path) {
    nlohmann::json out = {{"exists", false}};
    if (!std::filesystem::is_regular_file(db_path)) {
        return out;
    }
    sqlite3 *db = nullptr;
    if (sqlite3_open_v2(db_path.c_str(), &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr) != SQLITE_OK || db == nullptr) {
        if (db) sqlite3_close(db);
        out["open_error"] = true;
        return out;
    }
    out["exists"] = true;
    std::string integrity = "failed";
    int user_version = 0;
    {
        sqlite3_stmt *st = nullptr;
        if (sqlite3_prepare_v2(db, "PRAGMA integrity_check;", -1, &st, nullptr) == SQLITE_OK && st) {
            if (sqlite3_step(st) == SQLITE_ROW) {
                const auto *t = sqlite3_column_text(st, 0);
                if (t) integrity = reinterpret_cast<const char *>(t);
            }
        }
        if (st) sqlite3_finalize(st);
        st = nullptr;
        if (sqlite3_prepare_v2(db, "PRAGMA user_version;", -1, &st, nullptr) == SQLITE_OK && st) {
            if (sqlite3_step(st) == SQLITE_ROW) user_version = sqlite3_column_int(st, 0);
        }
        if (st) sqlite3_finalize(st);
    }
    out["integrity_check"] = integrity;
    out["user_version"] = user_version;
    nlohmann::json tables = nlohmann::json::object();
    sqlite3_stmt *ts = nullptr;
    if (sqlite3_prepare_v2(db,
            "SELECT name FROM sqlite_master WHERE type='table' "
            "AND name NOT LIKE 'sqlite_%' AND name NOT LIKE '%_fts_%' ORDER BY name",
            -1, &ts, nullptr) == SQLITE_OK && ts) {
        std::vector<std::string> names;
        while (sqlite3_step(ts) == SQLITE_ROW) {
            const auto *t = sqlite3_column_text(ts, 0);
            if (t) names.emplace_back(reinterpret_cast<const char *>(t));
        }
        sqlite3_finalize(ts);
        ts = nullptr;
        for (const auto &name : names) {
            const std::string sql = "SELECT COUNT(*) FROM \"" + name + "\"";
            sqlite3_stmt *cs = nullptr;
            std::int64_t cnt = -1;
            if (sqlite3_prepare_v2(db, sql.c_str(), -1, &cs, nullptr) == SQLITE_OK && cs) {
                if (sqlite3_step(cs) == SQLITE_ROW) cnt = sqlite3_column_int64(cs, 0);
            }
            if (cs) sqlite3_finalize(cs);
            tables[name] = cnt;
        }
    }
    if (ts) sqlite3_finalize(ts);
    out["tables"] = std::move(tables);
    sqlite3_close(db);
    return out;
}

nlohmann::json collect_blobs_stats_json(const std::filesystem::path &dir) {
    std::uint64_t count = 0;
    std::uint64_t bytes = 0;
    std::vector<std::pair<std::string, std::uintmax_t>> files;
    if (std::filesystem::is_directory(dir)) {
        for (const auto &entry : std::filesystem::recursive_directory_iterator(dir)) {
            std::error_code ec;
            if (!entry.is_regular_file(ec)) continue;
            const auto sz = entry.file_size(ec);
            if (ec) continue;
            files.emplace_back(entry.path().lexically_relative(dir).generic_string(), sz);
            count += 1;
            bytes += static_cast<std::uint64_t>(sz);
        }
    }
    std::sort(files.begin(), files.end());
    std::uint64_t fnv = 1469598103934665603ULL;
    for (const auto &[rel, sz] : files) {
        const std::string line = rel + ":" + std::to_string(sz) + "\n";
        for (unsigned char c : line) {
            fnv ^= static_cast<std::uint64_t>(c);
            fnv *= 1099511628211ULL;
        }
    }
    return {{"count", count}, {"bytes", bytes}, {"fnv1a64", fnv}};
}

nlohmann::json build_reconcile_sections(const std::filesystem::path &dir) {
    const auto main_db = collect_db_stats_json(dir / "jing.sqlite3");
    const auto arch_db = collect_db_stats_json(dir / "archive" / "jing-archive.sqlite3");
    return {
        {"main", main_db}, {"archive", arch_db},
        {"blobs", collect_blobs_stats_json(dir / "blobs")},
        {"archive_blobs", collect_blobs_stats_json(dir / "archive" / "blobs")},
    };
}

} // namespace

nlohmann::json reconcile_state_backup(const std::filesystem::path &backup_dir) {
    std::ifstream mf(backup_dir / "manifest.json", std::ios::binary);
    if (!mf) {
        return {{"ok", false}, {"error", "manifest.json not found or unreadable"}};
    }
    nlohmann::json manifest;
    try {
        mf >> manifest;
    } catch (const std::exception &e) {
        return {{"ok", false}, {"error", std::string("manifest.json parse failed: ") + e.what()}};
    }
    const auto actual = build_reconcile_sections(backup_dir);
    nlohmann::json mismatches = nlohmann::json::array();

    auto expect_uv = [&](const char *key, int expected_actual) {
        if (!manifest.contains(key) || !manifest[key].is_number_integer() ||
            manifest[key].get<int>() != expected_actual) {
            mismatches.push_back(std::string("manifest ") + key + " mismatch");
        }
    };
    const int main_uv = manifest.contains("user_version") && manifest["user_version"].is_number_integer()
                            ? manifest["user_version"].get<int>() : -1;
    const int arch_uv = manifest.contains("archive_user_version") && manifest["archive_user_version"].is_number_integer()
                            ? manifest["archive_user_version"].get<int>() : -1;

    // 与实际库逐项对比：user_version 对比 manifest 声明值，同时要求与实际一致
    for (const char *sec : {"main", "archive"}) {
        const bool exp_exists = manifest.contains(sec) && manifest[sec].value("exists", false);
        const bool act_exists = actual[sec].value("exists", false);
        if (exp_exists != act_exists) {
            mismatches.push_back(std::string(sec) + " existence mismatch");
            continue;
        }
        if (!exp_exists) continue;
        for (const char *field : {"integrity_check", "user_version"}) {
            if (!manifest[sec].contains(field) || manifest[sec][field] != actual[sec][field]) {
                mismatches.push_back(std::string(sec) + "." + field + " mismatch");
            }
        }
        if (actual[sec].value("integrity_check", std::string{}) != "ok") {
            mismatches.push_back(std::string(sec) + " integrity_check not ok");
        }
        if (!manifest[sec].contains("tables") || manifest[sec]["tables"] != actual[sec]["tables"]) {
            mismatches.push_back(std::string(sec) + " tables row-count mismatch");
        }
    }
    for (const char *bsec : {"blobs", "archive_blobs"}) {
        if (!manifest.contains(bsec) || manifest[bsec] != actual[bsec]) {
            mismatches.push_back(std::string(bsec) + " summary mismatch");
        }
    }
    // manifest 顶层版本声明若存在且与导出库不一致也算错误（防旧硬编码回归）
    if (actual["main"].value("exists", false) &&
        manifest.value("user_version", 0) != actual["main"].value("user_version", -1)) {
        mismatches.push_back("top-level user_version differs from exported main db");
    }
    if (actual["archive"].value("exists", false) &&
        manifest.value("archive_user_version", 0) != actual["archive"].value("user_version", -1)) {
        mismatches.push_back("top-level archive_user_version differs from exported archive db");
    }
    (void)expect_uv; (void)main_uv; (void)arch_uv;

    return {
        {"ok", mismatches.empty()}, {"mismatches", std::move(mismatches)},
        {"expected", {{"main", manifest.value("main", nlohmann::json::object())},
                      {"archive", manifest.value("archive", nlohmann::json::object())},
                      {"blobs", manifest.value("blobs", nlohmann::json::object())},
                      {"archive_blobs", manifest.value("archive_blobs", nlohmann::json::object())}}},
        {"actual", actual},
    };
}

std::expected<StateBackupResult, std::string>
create_state_backup(const std::filesystem::path &state_root,
                    const std::filesystem::path &destination_root,
                    SessionStore *store_guard) {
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
    // DB-10：独立状态快照跨进程锁（与 git 锁完全分离，慢 git 不会卡 state 备份）。
    bool state_flock_ok = false;
    jing::detail::FlockGuard state_flock(source / ".state-backup.lock", 15000, &state_flock_ok);
    if (!state_flock_ok) {
        cleanup();
        return std::unexpected("获取状态备份互斥锁超时");
    }
    const std::filesystem::path arch_db_rel = std::filesystem::path("archive") / "jing-archive.sqlite3";
    const auto archive_source = source / "archive";
    auto do_clone_all_blobs = [&](std::string &err) -> bool {
        const std::filesystem::path prev_b = previous.empty() ? std::filesystem::path{} : previous / "blobs";
        if (!copy_blobs(source / "blobs", staging / "blobs", prev_b, err)) return false;
        if (std::filesystem::is_directory(archive_source / "blobs")) {
            std::error_code dec;
            std::filesystem::create_directories(staging / "archive", dec);
            const std::filesystem::path prev_ab = previous.empty() ? std::filesystem::path{}
                : previous / "archive" / "blobs";
            if (!copy_blobs(archive_source / "blobs", staging / "archive" / "blobs", prev_ab, err)) return false;
        }
        return true;
    };
    bool exported = false;
    if (store_guard != nullptr) {
        // 持 SessionStore::store_lock + blob_move_mutex：从同一连接导出 main 与 archive，并立刻在锁内 reflink 克隆 blobs。
        std::error_code mk_ec;
        std::filesystem::create_directories(staging / "archive", mk_ec);
        exported = store_guard->export_consistent_databases(
            staging / "jing.sqlite3", staging / "archive" / "jing-archive.sqlite3", failure,
            [&](std::string &err) { return do_clone_all_blobs(err); });
        if (exported && !std::filesystem::is_regular_file(staging / "archive" / "jing-archive.sqlite3")) {
            std::error_code r_ec;
            std::filesystem::remove(staging / "archive", r_ec); // 无归档库时清理空目录
            if (std::filesystem::is_directory(staging / "archive" / "blobs")) {
                // 极端情况有归档 blobs 但无归档库：保留目录
                std::filesystem::create_directories(staging / "archive", r_ec);
            }
        }
        if (exported) {
            if (!copy_tree(source / "tools", staging / "tools", failure)) exported = false;
        }
    }
    if (!store_guard) {
        // 无 store 指针兜底：在 blob_move_mutex 下冻结 blob 搬移并在锁内依次导出主库/归档库与克隆 blobs。
        std::lock_guard<std::mutex> bm_lk(jing::detail::blob_move_mutex());
        exported = backup_sqlite(database, staging / "jing.sqlite3", failure);
        if (exported && std::filesystem::is_regular_file(archive_source / "jing-archive.sqlite3")) {
            std::error_code dec;
            std::filesystem::create_directories(staging / "archive", dec);
            exported = backup_sqlite(archive_source / "jing-archive.sqlite3",
                                     staging / arch_db_rel, failure);
        }
        if (exported) exported = do_clone_all_blobs(failure);
        if (exported) exported = copy_tree(source / "tools", staging / "tools", failure);
        // 清理无文件的 archive 空目录（若不存在归档 blobs）
        if (exported && !std::filesystem::is_regular_file(staging / arch_db_rel) &&
            !std::filesystem::exists(staging / "archive" / "blobs")) {
            std::error_code r_ec;
            std::filesystem::remove(staging / "archive", r_ec);
        }
    }
    if (!exported) {
        cleanup();
        return std::unexpected(failure.empty() ? std::string("一致性快照导出失败") : failure);
    }
    {
        // DB-10（R12 对账）：写 JSON manifest，实读导出库 PRAGMA user_version（不再硬编码 4），
        // 并记录各业务表行数、blobs 文件数/总字节/FNV-1a 摘要，随后提交前生成完整对账基线。
        const auto sections = build_reconcile_sections(staging);
        const int main_uv = sections["main"].value("user_version", 0);
        const int arch_uv = sections["archive"].value("exists", false)
                                ? sections["archive"].value("user_version", 0) : 0;
        nlohmann::json manifest = {
            {"format", "jing-state-snapshot-v1"},
            {"manifest_format_version", 2},
            {"created_at_ms", static_cast<std::int64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count())},
            {"user_version", main_uv},
            {"archive_user_version", arch_uv},
            {"consistent_snapshot", true},
            {"reflink_blobs", true},
            {"hardlink_by_size", false},
            {"main", sections["main"]},
            {"archive", sections["archive"]},
            {"blobs", sections["blobs"]},
            {"archive_blobs", sections["archive_blobs"]},
        };
        std::ofstream mf(staging / "manifest.json", std::ios::binary | std::ios::trunc);
        mf << manifest.dump(2) << "\n";
        if (!mf) {
            cleanup();
            return std::unexpected("不能写入状态备份 manifest.json");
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
    // R12 DB-10 对账：提交后立即核验 manifest 与备份库/blobs 完全一致；对账失败不视为成功备份。
    const auto recon = reconcile_state_backup(backup);
    if (!recon.value("ok", false)) {
        std::error_code rm_ec;
        std::filesystem::remove_all(backup, rm_ec);
        return std::unexpected("备份对账失败（manifest 与实际库/blob 不一致）");
    }
    return StateBackupResult{backup.string(), true};
}

} // namespace jing
