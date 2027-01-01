#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

#include "session_store.hpp"
#include "state_backup.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

void write_file(const std::filesystem::path &path,
                const std::string &content) {
    std::ofstream output(path, std::ios::binary);
    output.write(content.data(),
                 static_cast<std::streamsize>(content.size()));
}

} // namespace

int main() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("libliui-jing-state-backup-test-" +
         std::to_string(static_cast<long long>(::getpid())));
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root / "state");
    const auto state = root / "state";
    auto opened = jing::SessionStore::open(state.string());
    check(opened.has_value(), "open source state store");
    if (!opened) {
        return 1;
    }
    jing::SessionStore store = std::move(*opened);
    check(store.create_new(), "create session");
    check(store.append(jing::Entry::Channel::conversation,
                       jing::Entry::Kind::user, "你",
                       "state backup test"),
          "append source event");
    const std::string archived_session = store.current_id();
    (void)store.set_agent_history(
        nlohmann::json::array({{{"role", "user"},
                                {"content", "state backup test"}}}));
    check(store.save_agent_history(),
          "save source agent history");
    check(store.create_new(),
          "create second session for state archive");
    check(store.append(jing::Entry::Channel::conversation,
                       jing::Entry::Kind::user, "你",
                       "current session"),
          "append second session event");
    check(store.archive_idle_sessions(
              std::time(nullptr) + 100 * 86400) == 1,
          "archive old session before state backup");
    std::filesystem::create_directories(state / "tools" / "nested");
    write_file(state / "tools" / "nested" / "tool.sh", "echo ok\n");
    std::filesystem::create_directories(state / "blobs");
    write_file(state / "blobs" / "blob-1", "blob content\n");
    write_file(state / "deepseek-account.json", "{\"token\":\"secret\"}\n");
    write_file(state / "deepseek-device.json", "{\"id\":\"secret\"}\n");
    write_file(state / "unknown.txt", "not included\n");
    std::filesystem::create_directories(state / "exports");
    write_file(state / "exports" / "report.html", "export\n");
    std::filesystem::create_directories(state / "snapshots");
    write_file(state / "snapshots" / "snap", "snapshot\n");

    const auto result =
        jing::create_state_backup(state, root / "state-backups", &store);
    check(result.has_value(), "create selective state backup");
    if (result) {
        const std::filesystem::path backup = result->path;
        check(std::filesystem::is_regular_file(backup / "jing.sqlite3"),
              "state backup contains database");
        check(std::filesystem::is_regular_file(backup / "README.txt"),
              "state backup contains readme");
        check(std::filesystem::is_regular_file(
                  backup / "archive" / "jing-archive.sqlite3"),
              "state backup contains cold archive database");
        check(std::filesystem::is_regular_file(
                  backup / "tools" / "nested" / "tool.sh"),
              "state backup contains tools");
        check(std::filesystem::is_regular_file(
                  backup / "blobs" / "blob-1"),
              "state backup contains blobs");
        check(!std::filesystem::exists(backup / "deepseek-account.json"),
              "state backup excludes account token");
        check(!std::filesystem::exists(backup / "deepseek-device.json"),
              "state backup excludes device token");
        check(!std::filesystem::exists(backup / "exports"),
              "state backup excludes exports");
        check(!std::filesystem::exists(backup / "snapshots"),
              "state backup excludes snapshots");
        check(!std::filesystem::exists(backup / "unknown.txt"),
              "state backup excludes unknown files");
        auto restored =
            jing::SessionStore::open(backup.string());
        check(restored.has_value(), "open backed up database");
        if (restored) {
            check(!restored->sessions().empty(),
                  "backed up database has sessions");
            check(restored->storage_stats().archived_sessions == 1,
                  "backed up database keeps archived session");
            check(!restored->read_entries(archived_session).empty(),
                  "backed up archive keeps cold events");
        }
    }
    const auto second = jing::create_state_backup(
        state, root / "state-backups", &store);
    check(second.has_value(), "create second state backup");
    {
        bool hidden_left = false;
        for (std::filesystem::directory_iterator iterator(
                 root / "state-backups", error),
             end;
             !error && iterator != end; iterator.increment(error)) {
            if (iterator->path().filename().string().starts_with(".")) {
                hidden_left = true;
            }
        }
        check(!hidden_left,
              "state backup leaves no hidden staging directory");
    }
    if (result && second) {
        std::error_code equivalent_error;
        const bool shared_blob = std::filesystem::equivalent(
            std::filesystem::path(result->path) / "blobs" / "blob-1",
            std::filesystem::path(second->path) / "blobs" / "blob-1",
            equivalent_error);
        // DB-10：废除跨备份按 size 硬链接，reflink/复制后两份备份独立 inode（equivalent 应为 false）且内容一致。
        check(!equivalent_error && !shared_blob,
              "blobs are reflinked/copied with independent inodes (no cross-backup hardlink sharing)");
    }
    const auto nested = jing::create_state_backup(
        state, state / "inside");
    check(!nested.has_value(), "reject state backup inside state dir");
    std::filesystem::remove_all(root, error);
    return failures == 0 ? 0 : 1;
}
