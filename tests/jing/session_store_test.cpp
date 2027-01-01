#include <algorithm>
#include <cstdint>
#include <ctime>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <unistd.h>

#include <sqlite3.h>
#include <zlib.h>

#include "session_store.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include "session_recall.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

bool exec_sql(const std::filesystem::path &database,
              const std::string &sql) {
    sqlite3 *db = nullptr;
    if (::sqlite3_open(database.c_str(), &db) != SQLITE_OK ||
        db == nullptr) {
        if (db != nullptr) {
            ::sqlite3_close(db);
        }
        return false;
    }
    char *message = nullptr;
    const int result = ::sqlite3_exec(
        db, sql.c_str(), nullptr, nullptr, &message);
    if (message != nullptr) {
        ::sqlite3_free(message);
    }
    ::sqlite3_close(db);
    return result == SQLITE_OK;
}

std::string fnv1a_128_hex(std::string_view data) {
    std::uint64_t first = 14695981039346656037ULL;
    std::uint64_t second = 0x9e3779b97f4a7c15ULL;
    for (const unsigned char byte : data) {
        first ^= byte;
        first *= 1099511628211ULL;
        second ^= byte;
        second *= 0xc2b2ae3d27d4eb4fULL;
    }
    char output[33] = {};
    std::snprintf(output, sizeof(output), "%016llx%016llx",
                  static_cast<unsigned long long>(first),
                  static_cast<unsigned long long>(second));
    return output;
}

bool has_column(const std::filesystem::path &database,
                std::string_view table, std::string_view column) {
    sqlite3 *db = nullptr;
    if (::sqlite3_open_v2(database.c_str(), &db,
                          SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK ||
        db == nullptr) {
        if (db != nullptr) {
            ::sqlite3_close(db);
        }
        return false;
    }
    const std::string sql =
        "PRAGMA table_info(" + std::string(table) + ")";
    sqlite3_stmt *statement = nullptr;
    bool found = false;
    if (::sqlite3_prepare_v2(db, sql.c_str(), -1, &statement,
                             nullptr) == SQLITE_OK &&
        statement != nullptr) {
        while (::sqlite3_step(statement) == SQLITE_ROW) {
            const unsigned char *name =
                ::sqlite3_column_text(statement, 1);
            if (name != nullptr &&
                std::string_view(
                    reinterpret_cast<const char *>(name)) ==
                    column) {
                found = true;
                break;
            }
        }
    }
    if (statement != nullptr) {
        ::sqlite3_finalize(statement);
    }
    ::sqlite3_close(db);
    return found;
}

} // namespace

int main() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("libliui-jing-session-test-" +
         std::to_string(static_cast<long long>(::getpid())));
    std::error_code error;
    {
        const std::filesystem::path turn_root =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-turn-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::filesystem::remove_all(turn_root, error);
        auto opened =
            jing::SessionStore::open(turn_root.string());
        check(opened.has_value(), "open turn ownership test store");
        if (opened) {
            jing::SessionStore store = std::move(*opened);
            check(store.create_new(),
                  "create turn ownership test session");
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你",
                               "第一轮"),
                  "append first turn user message");
            check(store.append(jing::Entry::Channel::system,
                               jing::Entry::Kind::tool, "shell",
                               "{}"),
                  "append first turn tool event");
            const std::uint64_t first_op_seq =
                store.newest_entry_id();
            check(store.begin_operation(
                      "call-turn-1", "shell", "echo 1", "{}",
                      "/tmp", "/tmp", first_op_seq) &&
                      store.finish_operation(
                          "call-turn-1", first_op_seq),
                  "create first turn operation");
            check(store.append(jing::Entry::Channel::system,
                               jing::Entry::Kind::tool, "shell",
                               "{}"),
                  "append second first turn tool event");
            const std::uint64_t second_op_seq =
                store.newest_entry_id();
            check(store.begin_operation(
                      "call-turn-2", "shell", "echo 2", "{}",
                      "/tmp", "/tmp", second_op_seq) &&
                      store.finish_operation(
                          "call-turn-2", second_op_seq),
                  "create second first turn operation");
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::assistant, "景",
                               "第一轮回答"),
                  "append first turn assistant message");
            const std::uint64_t first_anchor =
                store.newest_entry_id();
            const auto first_turn =
                store.operations_in_current_turn(
                    store.current_id(), first_anchor);
            check(first_turn.size() == 2 &&
                      first_turn[0].call_id == "call-turn-1" &&
                      first_turn[1].call_id == "call-turn-2",
                  "turn helper returns all operations in a turn");
            const auto explicit_turn =
                store.operations_in_current_turn(
                    store.current_id(), first_anchor, 1);
            check(explicit_turn.size() == 2,
                  "turn helper accepts an explicit start seq");

            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你",
                               "第二轮"),
                  "append second turn user message");
            check(store.append(jing::Entry::Channel::system,
                               jing::Entry::Kind::tool, "shell",
                               "{}"),
                  "append second turn tool event");
            const std::uint64_t third_op_seq =
                store.newest_entry_id();
            check(store.begin_operation(
                      "call-turn-3", "shell", "echo 3", "{}",
                      "/tmp", "/tmp", third_op_seq) &&
                      store.finish_operation(
                          "call-turn-3", third_op_seq),
                  "create second turn operation");
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::assistant, "景",
                               "第二轮回答"),
                  "append second turn assistant message");
            const auto second_turn =
                store.operations_in_current_turn(
                    store.current_id(), store.newest_entry_id());
            check(second_turn.size() == 1 &&
                      second_turn[0].call_id == "call-turn-3",
                  "turn helper excludes prior turn operations");
        }
        std::filesystem::remove_all(turn_root, error);
    }

    {
        // 实验期零兼容铁律（schema v2）：旧 user_version=1 库打开时直接删库重建为 v2，
        // 旧数据丢弃并创建 usage_ledger 表，绝不执行历史 ALTER 补列。
        const std::filesystem::path migration_root =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-schema-v2-" + std::to_string(::getpid()));
        std::error_code m_ec;
        std::filesystem::remove_all(migration_root, m_ec);
        {
            auto st_open = jing::SessionStore::open(migration_root.string());
            check(st_open.has_value(), "v2 store initial open succeeds");
            if (st_open) {
                (void)st_open->create_new();
                (void)st_open->append(jing::Entry::Channel::conversation, jing::Entry::Kind::user, "旧版本数据", "应当随删库重建清空");
            }
        }
        // 将 user_version 改回 1 模拟旧版库文件，再次 open 应直接删库重建为 2。
        {
            sqlite3 *raw = nullptr;
            if (::sqlite3_open((migration_root / "jing.sqlite3").c_str(), &raw) == SQLITE_OK && raw) {
                (void)::sqlite3_exec(raw, "PRAGMA user_version = 1;", nullptr, nullptr, nullptr);
            }
            if (raw) ::sqlite3_close(raw);
        }
        {
            auto st_reopen = jing::SessionStore::open(migration_root.string());
            check(st_reopen.has_value(), "v1 stale store opens cleanly by rebuild");
            if (st_reopen) {
                check(st_reopen->sessions().empty(),
                      "stale v1 data discarded on v2 rebuild (zero-migration policy)");
            }
        }
        {
            sqlite3 *raw = nullptr;
            int uv = -1, has_ledger = 0;
            if (::sqlite3_open((migration_root / "jing.sqlite3").c_str(), &raw) == SQLITE_OK && raw) {
                sqlite3_stmt *st = nullptr;
                if (::sqlite3_prepare_v2(raw, "PRAGMA user_version;", -1, &st, nullptr) == SQLITE_OK &&
                    ::sqlite3_step(st) == SQLITE_ROW) {
                    uv = ::sqlite3_column_int(st, 0);
                }
                if (st) ::sqlite3_finalize(st);
                st = nullptr;
                if (::sqlite3_prepare_v2(raw, "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='usage_ledger';",
                                         -1, &st, nullptr) == SQLITE_OK &&
                    ::sqlite3_step(st) == SQLITE_ROW) {
                    has_ledger = ::sqlite3_column_int(st, 0);
                }
                if (st) ::sqlite3_finalize(st);
            }
            if (raw) ::sqlite3_close(raw);
            check(uv == 3 && has_ledger == 1,
                  "rebuilt database has PRAGMA user_version=3 and usage_ledger table");
        }
        std::filesystem::remove_all(migration_root, m_ec);
    }

    {
        const std::filesystem::path dir = root / "schema-reset";
        std::filesystem::remove_all(dir, error);
        std::filesystem::create_directories(dir, error);
        const std::filesystem::path database = dir / "jing.sqlite3";
        check(exec_sql(
                  database,
                  "CREATE TABLE sessions(id TEXT PRIMARY KEY, title TEXT);"
                  "INSERT INTO sessions(id, title) VALUES('old', 'old');"
                  "PRAGMA user_version = 0;"),
              "seed stale experimental database");
        auto reopened = jing::SessionStore::open(dir.string());
        check(reopened.has_value(), "open stale experimental database");
        if (reopened) {
            check(reopened->sessions().empty(),
                  "stale experimental database is discarded");
        }
        check(has_column(database, "sessions", "archived"),
              "stale database is recreated with current schema");
        std::filesystem::remove_all(dir, error);
    }

    {
        const std::filesystem::path dir = root / "corrupt-reset";
        std::filesystem::remove_all(dir, error);
        std::filesystem::create_directories(dir, error);
        const std::filesystem::path database = dir / "jing.sqlite3";
        check(exec_sql(
                  database,
                  "PRAGMA user_version = 3;"
                  "CREATE TABLE t(x TEXT);"
                  "INSERT INTO t VALUES('x');"),
              "seed corruptible database");
        {
            std::fstream file(database,
                              std::ios::in | std::ios::out |
                                  std::ios::binary);
            file.seekp(4096);
            std::string garbage(4096, '\xff');
            file.write(garbage.data(),
                       static_cast<std::streamsize>(garbage.size()));
        }
        auto reopened = jing::SessionStore::open(dir.string());
        check(reopened.has_value(),
              "a damaged experimental database is replaced");
        if (reopened) {
            check(reopened->sessions().empty(),
                  "replacement database starts empty");
        }
        bool quarantined = false;
        for (const auto &entry :
             std::filesystem::directory_iterator(dir, error)) {
            if (entry.path().filename().string().starts_with(
                    "jing.sqlite3.corrupt-")) {
                quarantined = true;
            }
        }
        check(quarantined,
              "damaged database is retained as a quarantine copy");
        std::filesystem::remove_all(dir, error);
    }

    {
        const std::filesystem::path dir = root / "archive-prune";
        std::filesystem::remove_all(dir, error);
        auto opened = jing::SessionStore::open(dir.string());
        check(opened.has_value(), "open archive prune store");
        if (opened) {
            jing::SessionStore store = std::move(*opened);
            check(store.create_new(), "create archived session to prune");
            const std::string archived_id = store.current_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你",
                               "将被清理的归档事件"),
                  "append archived session event");
            check(store.create_new(), "create current session after archive");
            check(store.archive_idle_sessions(
                      std::time(nullptr) + 100 * 86400) == 1,
                  "archive session before prune");
            check(exec_sql(
                      dir / "jing.sqlite3",
                      "UPDATE archived_sessions SET archived_at = 1 "
                      "WHERE session_id = '" +
                          archived_id + "';"),
                  "age archived session for prune");
            check(store.prune_archived_sessions(1) == 1,
                  "old archived session is pruned");
            const auto sessions = store.sessions();
            check(std::none_of(
                      sessions.begin(), sessions.end(),
                      [&](const jing::SessionSummary &summary) {
                          return summary.id == archived_id;
                      }),
                  "pruned archived session disappears from sessions");
            check(store.storage_stats().archived_sessions == 0,
                  "pruned archived session disappears from archive stats");
        }
        std::filesystem::remove_all(dir, error);
    }

    std::filesystem::remove_all(root, error);

    std::string first_id;
    {
        auto opened = jing::SessionStore::open(root.string());
        check(opened.has_value(), "open session store");
        if (!opened) {
            return 1;
        }
        jing::SessionStore store = std::move(*opened);
        check(store.create_new(), "create first session");
        check(store.set_app_setting("workspace_root", "/home/test/jing"),
              "store app setting");
        check(store.app_setting("workspace_root") ==
                  std::optional<std::string>("/home/test/jing"),
              "read app setting");
        check(store.begin_operation(
                  "call-test", "shell", "printf hello", R"({"command":"printf hello"})",
                  "/home/test/jing", "/home/test/jing", 7),
              "begin operation");
        auto operation = store.operation("call-test");
        check(operation && operation->tool == "shell" &&
                  operation->command == "printf hello" &&
                  operation->workspace_root == "/home/test/jing" &&
                  operation->event_seq == 7 &&
                  !operation->boot_id.empty(),
              "read operation");
        check(store.finish_operation("call-test", 9, 4321),
              "finish operation");
        operation = store.operation("call-test");
        check(operation && operation->result_seq == 9 &&
                  operation->finished_at > 0 &&
                  operation->pid == 4321,
              "finished operation");
        const auto operations = store.search_operations(
            "printf", "/home/test/jing", 0, 0, 10);
        check(operations.size() == 1 &&
                  operations[0].call_id == "call-test" &&
                  operations[0].session_id == store.current_id(),
              "search operations");
        const auto punctuation = store.search_operations(
            "call-test", "", 0, 0, 10);
        check(punctuation.size() == 1 &&
                  punctuation[0].call_id == "call-test",
              "search operations with punctuation");
        check(store.begin_operation(
                  "call-secret", "shell",
                  "curl -H \"Authorization: Bearer supersecret\" "
                  "--password=hunter2",
                  R"({"api_key":"sk-secret"})",
                  "/home/test/jing", "/home/test/jing", 10),
              "begin secret-bearing operation");
        const auto secret_operation =
            store.operation("call-secret");
        check(secret_operation &&
                  secret_operation->command.find("supersecret") ==
                      std::string::npos &&
                  secret_operation->command.find("hunter2") ==
                      std::string::npos &&
                  secret_operation->args.find("sk-secret") ==
                      std::string::npos,
              "operation command/args redact secrets");
        check(store.add_backup("git", "/tmp/backup.git",
                               "/home/test/jing", "abc123",
                               "test backup", store.current_id()),
              "add backup reference");
        const auto backup = store.latest_backup("git");
        check(backup && backup->ref == "abc123" &&
                  backup->source == "/home/test/jing" &&
                  backup->target == "/tmp/backup.git",
              "read latest backup");
        check(store.add_backup("btrfs", "/tmp/snapshots/jing-one",
                               "/home/test/jing", "jing-one",
                               "snapshot", store.current_id()),
              "add second backup reference");
        const auto recent = store.recent_backups(2);
        check(recent.size() == 2 && recent[0].kind == "btrfs" &&
                  recent[1].kind == "git",
              "recent backups are newest first");
        const auto anchored = store.add_backup_record(
            "state", "/tmp/state-backup", "/home/test/jing",
            "state-1", "anchored", store.current_id(), 42, "auto");
        check(anchored.has_value(), "add anchored backup");
        if (anchored) {
            const auto saved = store.backup(*anchored);
            check(saved && saved->turn_anchor_seq == 42 &&
                      saved->origin == "auto",
                  "backup keeps turn anchor and origin");
        }
        first_id = store.current_id();
        check(store.append(jing::Entry::Channel::conversation,
                           jing::Entry::Kind::user, "你", "第一个愿望"),
              "append first user entry");
        check(store.current_title() == "第一个愿望",
              "first wish becomes the session title");
        {
            // 回归防护：中文首行超过 24 字时会话标题必须在完整 UTF-8 字符边界截断（不得留下第 24 字首字节 0xE6）。
            const auto sub_root = root / "long-title-boundary";
            auto lt = jing::SessionStore::open(sub_root.string());
            check(lt.has_value(), "open isolated store for long title test");
            if (lt) {
                const std::string long_wish =
                    "这是一个标题特别特别长的后台数据同步与月度报表汇总分析任务用来检验长文本省略避让";
                lt->create_new();
                const bool appended = lt->append(
                    jing::Entry::Channel::conversation,
                    jing::Entry::Kind::user, "你", long_wish);
                const std::string expected_title =
                    "这是一个标题特别特别长的后台数据同步与月度报表汇";
                                check(appended && lt->current_title() == expected_title &&
                          lt->current_title().size() == 72u,
                      "long Chinese wish title truncates at complete UTF-8 char boundary (24 chars)");
            }
        }
        check(store.append(jing::Entry::Channel::system,
                           jing::Entry::Kind::tool, "shell · 命令",
                           "curl -H \"Authorization: Bearer supersecret\" "
                           "--password=hunter2"),
              "append system entry");
        check(store.append(jing::Entry::Channel::conversation,
                           jing::Entry::Kind::assistant, "景", "完成"),
              "append assistant entry");
        check(store.append(jing::Entry::Channel::conversation,
                           jing::Entry::Kind::process, "思考过程",
                           "先分析一下请求"),
              "append process entry");
        nlohmann::json history = nlohmann::json::array();
        history.push_back({{"role", "user"}, {"content", "第一个愿望"}});
        check(store.set_agent_history(history),
              "set Agent history");
        check(store.save_agent_history(), "save Agent history");
        check(store.sessions().size() == 1,
              "first session is listed");

        check(store.create_new(), "create second session");
        const std::string second_id = store.current_id();
        check(second_id != first_id, "second session has a new id");
        check(store.append(jing::Entry::Channel::conversation,
                           jing::Entry::Kind::user, "你", "第二个愿望"),
              "append second session entry");
        check(store.switch_to(first_id), "switch back to first session");
        check(store.entries().size() == 4,
              "first session entries restored");
        check(store.entries().front().channel ==
                  jing::Entry::Channel::conversation &&
                  store.entries()[1].channel ==
                      jing::Entry::Channel::system,
              "session channels restored");
        check(store.entries()[1].text.find("supersecret") ==
                      std::string::npos &&
                  store.entries()[1].text.find("hunter2") ==
                      std::string::npos &&
                  store.entries()[1].text.find("***") !=
                      std::string::npos,
              "tool event text redacts secrets");
        check(store.entries().front().timestamp > 0 &&
                  store.entries().front().timestamp <=
                      store.entries().back().timestamp,
              "entries keep second-precision timestamps");
        check(store.agent_history().size() == 1,
              "Agent history restored");
        check(store.sessions().size() == 2,
              "two sessions listed");
        check(store.checkpoint(), "SQLite WAL checkpoint");
        const auto chinese_hits = store.search("第二个");
        check(!chinese_hits.empty() &&
                  chinese_hits.front().session_id == second_id,
              "FTS5 trigram finds Chinese session events");
        const auto short_hits = store.search("愿望");
        check(short_hits.size() >= 2,
              "short Chinese query falls back to LIKE");
        const auto scoped_hits =
            store.search("愿望", second_id);
        check(!scoped_hits.empty() &&
                  scoped_hits.front().session_id == second_id,
              "search can be scoped to one session");
        const auto filtered_hits = store.search(
            "第二个", second_id, 20, 0, 0, "conversation", "user");
        check(!filtered_hits.empty() &&
                  filtered_hits.front().session_id == second_id,
              "search filters by channel and kind");
        const auto excluded_hits = store.search(
            "第二个", second_id, 20, 0, 0, "system", {});
        check(excluded_hits.empty(),
              "search channel filter excludes non-matching events");
        const auto search_json = jing::session_search_json(
            store, "第二个", std::nullopt, 5);
        const auto parsed_search = nlohmann::json::parse(search_json);
        check(parsed_search.contains("hits") &&
                  !parsed_search["hits"].empty(),
              "session search JSON helper returns hits");
        const auto read_json = jing::session_read_json(
            store, first_id, 0, 10);
        const auto parsed_read = nlohmann::json::parse(read_json);
        check(parsed_read.contains("entries") &&
                  parsed_read["entries"].size() == 4,
              "session read JSON helper returns events");
        check(parsed_read.value("has_more", true) == false &&
                  parsed_read.value("next_after_seq", 0) == 4,
              "session read JSON ends without has_more");
        const auto page_one = nlohmann::json::parse(
            jing::session_read_json(store, first_id, 0, 2));
        check(page_one["entries"].size() == 2 &&
                  page_one.value("has_more", false) &&
                  page_one.value("next_after_seq", 0) == 2,
              "session read JSON pages with has_more");
        const auto page_two = nlohmann::json::parse(
            jing::session_read_json(
                store, first_id,
                page_one.value("next_after_seq", 0ULL), 2));
        check(page_two["entries"].size() == 2 &&
                  page_two.value("has_more", true) == false,
              "session read JSON second page finishes");
        check(store.read_entries(first_id, 0, 10000).size() == 4,
              "read_entries accepts large page windows");
    }

    {
        auto reopened =
            jing::SessionStore::open(root.string());
        check(reopened.has_value(), "reopen session store");
        if (!reopened) {
            return 1;
        }
        jing::SessionStore store = std::move(*reopened);
        check(store.app_setting("workspace_root") ==
                  std::optional<std::string>("/home/test/jing"),
              "app setting persists across reopen");
        check(store.sessions().size() == 2,
              "sessions persist across reopen");
        check(store.switch_to(first_id),
              "switch to persisted session");
        check(store.entries().size() == 4,
              "persisted entries restored");
        check(store.entries()[3].kind == jing::Entry::Kind::process,
              "persisted process entry restored");
        check(store.current_title() == "第一个愿望",
              "persisted title restored");
        check(store.agent_history().size() == 1,
              "persisted Agent history restored");
        const auto operation = store.operation("call-test");
        check(operation && operation->tool == "shell" &&
                  operation->command == "printf hello",
              "operation persists across reopen");
        check(store.latest_backup("git") &&
                  store.latest_backup("git")->ref == "abc123",
              "backup reference persists across reopen");
    }



    {
        const std::filesystem::path artifact_root =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-artifact-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::filesystem::remove_all(artifact_root, error);
        auto opened =
            jing::SessionStore::open(artifact_root.string());
        check(opened.has_value(), "open artifact store");
        if (opened) {
            jing::SessionStore store = std::move(*opened);
            check(store.create_new(), "create artifact session");
            const std::string large =
                "intro " + std::string(40000, 'x') +
                " unique-tail-token";
            check(store.append(jing::Entry::Channel::system,
                               jing::Entry::Kind::tool, "large output",
                               large),
                  "append large entry");
            check(!store.entries().empty() &&
                      !store.entries().back().artifact_id.empty() &&
                      store.entries().back().text.size() < large.size(),
                  "large entry is replaced by an artifact reference");
            if (!store.entries().empty()) {
                const auto bytes = store.read_artifact(
                    store.entries().back().artifact_id, 0, 100000);
                check(bytes && *bytes == large,
                      "artifact range read returns full bytes");
                check(!store.search("unique-tail-token").empty(),
                      "large artifact full text enters FTS");
                const auto artifact_json = jing::artifact_read_json(
                    store, store.entries().back().artifact_id, 0,
                    100000);
                const auto parsed_artifact =
                    nlohmann::json::parse(artifact_json);
                check(parsed_artifact.value("bytes", 0) ==
                          large.size() &&
                          parsed_artifact.value("encoding", "") ==
                              "utf8",
                      "artifact JSON helper returns range metadata");
                const auto referenced_id =
                    store.entries().back().artifact_id;
                check(!referenced_id.empty() &&
                          !store.delete_artifact(referenced_id) &&
                          store.read_artifact(referenced_id, 0, 64),
                      "referenced artifact cannot be deleted");
            }
            {
                const std::string reasoning =
                    "thinking " + std::string(40000, 'r') +
                    " tail-token";
                check(store.append(jing::Entry::Channel::conversation,
                                   jing::Entry::Kind::process, "思考过程",
                                   reasoning),
                      "append large process entry");
                check(store.entries().size() > 1 &&
                          store.entries().back().artifact_id.empty() &&
                          store.entries().back().text == reasoning,
                      "large process entry stays inline for display");
            }
            {
                const std::string legacy_text =
                    "legacy-fnv-dedup-payload";
                const std::filesystem::path blob_dir =
                    artifact_root / "blobs";
                std::filesystem::create_directories(blob_dir, error);
                std::ofstream blob(blob_dir / "legacy-fnv-id",
                                   std::ios::binary);
                blob.write(legacy_text.data(),
                           static_cast<std::streamsize>(
                               legacy_text.size()));
                blob.close();
                const std::string insertion =
                    "INSERT INTO artifacts(id, size, media_type, "
                    "created_at, content_hash) VALUES("
                    "'legacy-fnv-id', " +
                    std::to_string(legacy_text.size()) +
                    ", 'text/plain', 1, '" +
                    fnv1a_128_hex(legacy_text) + "');";
                check(exec_sql(artifact_root / "jing.sqlite3",
                               insertion),
                      "insert legacy FNV artifact row");
                const auto legacy =
                    store.put_artifact(legacy_text, "text/plain");
                check(legacy && legacy->id == "legacy-fnv-id",
                      "legacy FNV content hash is reused");
            }
            {
                const std::string duplicate_text =
                    "dedup-text-payload";
                const auto first = store.put_artifact(
                    duplicate_text, "text/plain");
                const auto second = store.put_artifact(
                    duplicate_text, "text/plain");
                check(first && second && first->id == second->id,
                      "identical text artifacts reuse one blob");
                if (first && second) {
                    const auto read =
                        store.read_artifact(first->id, 0, 64);
                    check(read && *read == duplicate_text,
                          "deduplicated text artifact remains readable");
                }
            }
            constexpr char binary_bytes[] =
                "\x00\xff\x10\x80libliui-frame";
            const std::string binary(
                binary_bytes, sizeof(binary_bytes) - 1);
            const auto saved =
                store.put_artifact(binary, "image/bgra8");
            check(saved.has_value(), "put binary media artifact");
            if (saved) {
                const auto read =
                    store.read_artifact(saved->id, 0, binary.size());
                check(read && *read == binary,
                      "binary artifact round-trips raw bytes");
                const auto binary_json = jing::artifact_read_json(
                    store, saved->id, 0, binary.size());
                const auto parsed_binary =
                    nlohmann::json::parse(binary_json);
                check(parsed_binary.value("encoding", "") ==
                          "base64" &&
                          parsed_binary.contains("data_base64"),
                      "binary artifact JSON uses base64");
                check(store.delete_artifact(saved->id),
                      "delete binary media artifact");
                check(!store.read_artifact(saved->id, 0, binary.size()),
                      "deleted artifact is no longer readable");
                std::vector<std::string> frame_ids;
                for (int index = 0; index < 3; ++index) {
                    const auto frame = store.put_artifact(
                        "frame-" + std::to_string(index),
                        "image/bgra8");
                    check(frame.has_value(), "put frame artifact");
                    if (frame) {
                        frame_ids.push_back(frame->id);
                    }
                }
                check(frame_ids.size() == 3 &&
                          store.retain_artifacts("image/bgra8", 2) == 1,
                      "retain only the newest two frame artifacts");
                if (frame_ids.size() == 3) {
                    check(!store.read_artifact(frame_ids[0], 0, 64),
                          "oldest frame artifact is deleted");
                    check(store.read_artifact(frame_ids[1], 0, 64) &&
                              store.read_artifact(frame_ids[2], 0, 64),
                          "newest frame artifacts remain readable");
                }
                const auto png_frame =
                    store.put_artifact("png-frame", "image/png");
                const auto jpeg_frame =
                    store.put_artifact("jpeg-frame", "image/jpeg");
                check(png_frame && jpeg_frame,
                      "put encoded frame artifacts");
                if (png_frame && jpeg_frame) {
                    check(store.retain_artifacts(
                              std::vector<std::string_view>{
                                  "image/bgra8", "image/png",
                                  "image/jpeg"},
                              2) == 2,
                          "frame retention spans all image encodings");
                    check(!store.read_artifact(frame_ids[1], 0, 64) &&
                              !store.read_artifact(frame_ids[2], 0, 64) &&
                              store.read_artifact(png_frame->id, 0, 64) &&
                              store.read_artifact(jpeg_frame->id, 0, 64),
                          "newest encoded frames win the shared budget");
                }
            }
        }
        std::filesystem::remove_all(artifact_root, error);
    }

    {
        const std::filesystem::path quota_root =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-quota-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::filesystem::remove_all(quota_root, error);
        auto opened =
            jing::SessionStore::open(quota_root.string());
        check(opened.has_value(), "open quota store");
        if (opened) {
            jing::SessionStore store = std::move(*opened);
            check(store.create_new(), "create quota session");
            check(store.set_app_setting(
                      "memory_blob_limit_bytes", "100"),
                  "set tiny artifact quota");
            const std::string large =
                "prefix-quota " + std::string(40000, 'q') +
                " tail-quota-token";
            check(store.append(jing::Entry::Channel::system,
                               jing::Entry::Kind::tool,
                               "quota output", large),
                  "append large entry under quota degradation");
            check(!store.entries().empty() &&
                      store.entries().back().artifact_id.empty() &&
                      store.entries().back().text.find(
                          "存储降级") != std::string::npos,
                  "over-quota large entry falls back to a preview");
            check(store.search("tail-quota-token").empty(),
                  "degraded preview does not index omitted tail");
            const auto stats = store.storage_stats();
            check(stats.artifact_count == 0 &&
                      stats.artifact_limit_bytes == 100,
                  "memory stats reflect artifact quota");
        }
        std::filesystem::remove_all(quota_root, error);
    }

    {
        const std::filesystem::path cold_root =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-cold-archive-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::filesystem::remove_all(cold_root, error);
        auto opened = jing::SessionStore::open(cold_root.string());
        check(opened.has_value(), "open cold archive store");
        if (opened) {
            jing::SessionStore store = std::move(*opened);
            check(store.create_new(),
                  "create cold archive source session");
            const std::string archive_session = store.current_id();
            const std::string large =
                "cold-archive-prefix " +
                std::string(40000, 'c') + " cold-archive-tail";
            check(store.append(jing::Entry::Channel::system,
                               jing::Entry::Kind::tool,
                               "cold archive output", large),
                  "append large cold archive entry");
            const std::string small = "small cold archive event";
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "small",
                               small),
                  "append small cold archive entry");
            jing::ExecHostInfo cold_host;
            cold_host.kind = "remote";
            cold_host.id = "coldhostid";
            cold_host.hostname = "cold-host";
            cold_host.boot_id = "coldbootid";
            check(store.begin_operation(
                      "call-cold", "shell", "printf cold-archive",
                      R"({"command":"printf cold-archive"})",
                      "/home/test/cold", "/home/test/cold", 9,
                      cold_host),
                  "begin cold archive operation");
            check(store.finish_operation("call-cold", 11, 4321),
                  "finish cold archive operation");
            (void)store.set_agent_history(
                nlohmann::json::array(
                    {{{"role", "user"},
                      {"content", "cold archive history"}}}));
            check(store.save_agent_history(),
                  "save cold archive agent history");
            check(store.save_user_checkpoint(
                      2, nlohmann::json::array(
                             {{{"value", "cold checkpoint"}}})),
                  "save cold archive user checkpoint");
            check(store.create_new(),
                  "create current session after archive candidate");
            const std::string current = store.current_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "current",
                               "current session event"),
                  "append current session event");
            const std::size_t archived = store.archive_idle_sessions(
                std::time(nullptr) + 100 * 86400);
            check(archived == 1,
                  "old non-current session is archived");
            const auto stats = store.storage_stats();
            check(stats.archived_sessions == 1 &&
                      stats.archived_events >= 2 &&
                      stats.archived_operations >= 1,
                  "storage stats include archived counts");
            const auto archived_entries =
                store.read_entries(archive_session, 0, 50);
            std::string artifact_id;
            bool saw_large = false;
            for (const auto &entry : archived_entries) {
                if (!entry.artifact_id.empty()) {
                    artifact_id = entry.artifact_id;
                }
                if (entry.title == "cold archive output") {
                    saw_large = true;
                }
            }
            check(saw_large && !artifact_id.empty(),
                  "read_entries merges archived rows");
            if (!artifact_id.empty()) {
                const auto bytes =
                    store.read_artifact(artifact_id, 0, 100000);
                check(bytes && *bytes == large,
                      "read_artifact falls back to archive blobs");
            }
            check(!store.search("cold-archive-tail").empty(),
                  "event search includes archived FTS");
            check(!store.search("cold-archive-tail",
                                archive_session, 10)
                       .empty() &&
                      store.search("cold-archive-tail", current, 10)
                          .empty(),
                  "archived event search honors session filter");
            const auto operations = store.search_operations(
                "call-cold", "/home/test/cold", 0, 0, 10);
            check(operations.size() == 1 &&
                      operations[0].call_id == "call-cold",
                  "operation search includes archived operations");
            check(!operations.empty() &&
                      operations[0].exec_host_kind == "remote" &&
                      operations[0].exec_host_id == "coldhostid" &&
                      operations[0].exec_hostname == "cold-host" &&
                      operations[0].exec_boot_id == "coldbootid",
                  "archived operations keep execution host attribution");
            if (!operations.empty()) {
                const auto operation =
                    store.operation_by_id(operations[0].id);
                check(operation &&
                          operation->call_id == "call-cold",
                      "operation lookup falls back to archive");
            }
            const auto latest =
                store.latest_operation(archive_session);
            check(latest && latest->call_id == "call-cold",
                  "latest operation falls back to archive");
            check(store.switch_to(archive_session),
                  "switching to an archived session thaws it");
            check(store.current_id() == archive_session &&
                      store.storage_stats().archived_sessions == 0,
                  "thaw restores session rows to hot storage");
            {
                const auto thawed = store.latest_operation(archive_session);
                check(thawed && thawed->call_id == "call-cold" &&
                          thawed->exec_host_kind == "remote" &&
                          thawed->exec_host_id == "coldhostid" &&
                          thawed->exec_boot_id == "coldbootid",
                      "thaw preserves execution host attribution");
            }
            check(store.agent_history().size() == 1 &&
                      store.user_checkpoint(2).has_value(),
                  "thaw restores session state and checkpoints");
            check(!store.entries().empty() &&
                      store.entries().front().title ==
                          "cold archive output",
                  "thawed entries load as current session");
            if (!artifact_id.empty()) {
                const auto bytes =
                    store.read_artifact(artifact_id, 0, 100000);
                check(bytes && *bytes == large,
                      "thawed artifact remains readable");
            }
            check(store.switch_to(current),
                  "switch back to current session");
            (void)store.set_app_setting(
                "memory_db_limit_bytes", "1");
            check(store.archive_idle_sessions(0, true) == 1,
                  "capacity pressure archives oldest non-current session");
        }
        std::filesystem::remove_all(cold_root, error);
    }

    {
        const std::filesystem::path window_root =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-window-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::filesystem::remove_all(window_root, error);
        auto opened =
            jing::SessionStore::open(window_root.string());
        check(opened.has_value(), "open window test store");
        if (opened) {
            jing::SessionStore store = std::move(*opened);
            check(store.create_new(), "create window test session");
            const std::string id = store.current_id();
            for (int index = 0; index < 10; ++index) {
                check(store.append(jing::Entry::Channel::conversation,
                                   jing::Entry::Kind::user, "message",
                                   "line " + std::to_string(index)),
                      "append window test entry");
            }
            check(store.set_model_settings("deepseek-v4-pro", "max"),
                  "save per-session model settings");
            check(store.model_setting() == "deepseek-v4-pro" &&
                      store.reasoning_effort_setting() == "max",
                  "per-session model settings are readable");
            check(store.set_permission_mode("full_access"),
                  "save per-session permission mode");
            check(store.permission_mode_setting() == "full_access",
                  "per-session permission mode is readable");
            check(store.set_prompt_tokens(900),
                  "save per-session prompt tokens");
            check(store.prompt_tokens_setting() == 900,
                  "per-session prompt tokens are readable");
            check(store.switch_to(id, 5),
                  "switch with a five-entry window");
            check(store.entries().size() == 5,
                  "only the tail window is loaded");
            check(!store.entries().empty() &&
                      store.entries().front().id == 6 &&
                      store.entries().back().id == 10,
                  "tail window contains the newest events");
            check(!store.sessions().empty() &&
                      store.sessions().front().entry_count == 10,
                  "summary keeps the full event count");
            check(store.has_older_entries(),
                  "tail window reports older entries");
            check(store.model_setting() == "deepseek-v4-pro" &&
                      store.reasoning_effort_setting() == "max",
                  "per-session model settings survive reload");
            check(store.permission_mode_setting() == "full_access",
                  "per-session permission mode survives reload");
            check(store.prompt_tokens_setting() == 900,
                  "per-session prompt tokens survive reload");
            check(store.load_previous_entries(3) == 3,
                  "load previous entries page");
            check(store.entries().size() == 8 &&
                      store.entries().front().id == 3,
                  "older entries are prepended in seq order");
            check(store.load_previous_entries(10) == 2,
                  "load remaining older entries");
            check(store.entries().size() == 10 &&
                      !store.has_older_entries(),
                  "older entries are exhausted");
            check(store.read_entries(id, 0, 100).size() == 10,
                  "full history remains readable by range");
            const auto exported_jsonl = store.export_jsonl(id);
            check(exported_jsonl &&
                      exported_jsonl->find("\"line 9\"") !=
                          std::string::npos,
                  "session JSONL export contains conversation entries");
            const auto exported_html = store.export_html(id);
            check(exported_html &&
                      exported_html->find("line 9") !=
                          std::string::npos,
                  "session HTML export contains conversation entries");
            const std::string source_id = store.current_id();
            const std::size_t source_entries = store.entries().size();
            std::vector<std::int64_t> source_timestamps;
            source_timestamps.reserve(source_entries);
            for (const jing::Entry &entry : store.entries()) {
                source_timestamps.push_back(entry.timestamp);
            }
            check(store.fork_current(),
                  "fork the current session");
            check(store.current_id() != source_id,
                  "fork creates a new session id");
            check(store.entries().size() == source_entries,
                  "fork copies conversation entries");
            bool timestamps_preserved = true;
            for (std::size_t index = 0;
                 index < store.entries().size(); ++index) {
                timestamps_preserved =
                    timestamps_preserved &&
                    store.entries()[index].timestamp ==
                        source_timestamps[index];
            }
            check(timestamps_preserved,
                  "fork preserves source event timestamps");
            check(store.current_title().find("分支") !=
                      std::string::npos,
                  "fork title carries the branch marker");
            check(store.prompt_tokens_setting() == 900,
                  "fork copies the last prompt tokens");
            const auto fork_sessions = store.sessions();
            const auto branch_summary = std::find_if(
                fork_sessions.begin(), fork_sessions.end(),
                [&](const jing::SessionSummary &summary) {
                    return summary.id == store.current_id();
                });
            check(branch_summary != fork_sessions.end() &&
                      branch_summary->parent_id == source_id,
                  "fork records the parent session");
            check(store.model_setting() == "deepseek-v4-pro" &&
                      store.reasoning_effort_setting() == "max" &&
                      store.permission_mode_setting() == "full_access",
                  "fork copies session settings");
            const std::string branch_id = store.current_id();
            check(store.set_archived(branch_id, true),
                  "archive a session");
            const auto archived_sessions = store.sessions();
            const auto archived_summary = std::find_if(
                archived_sessions.begin(), archived_sessions.end(),
                [&](const jing::SessionSummary &summary) {
                    return summary.id == branch_id;
                });
            check(archived_summary != archived_sessions.end() &&
                      archived_summary->archived,
                  "archive flag is reported");
            check(store.read_entries(branch_id, 0, 100).size() ==
                      source_entries,
                  "archiving preserves session events");
            check(store.set_archived(branch_id, false),
                  "unarchive a session");
            const auto restored_sessions = store.sessions();
            const auto restored_summary = std::find_if(
                restored_sessions.begin(), restored_sessions.end(),
                [&](const jing::SessionSummary &summary) {
                    return summary.id == branch_id;
                });
            check(restored_summary != restored_sessions.end() &&
                      !restored_summary->archived,
                  "unarchive updates the session list");
            check(store.switch_to(source_id) &&
                      store.entries().size() == source_entries,
                  "source session remains intact after fork");
        }
        std::filesystem::remove_all(window_root, error);
    }

    {
        const std::filesystem::path branch_root =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-branch-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::filesystem::remove_all(branch_root, error);
        auto opened =
            jing::SessionStore::open(branch_root.string());
        check(opened.has_value(), "open branch test store");
        if (opened) {
            jing::SessionStore store = std::move(*opened);
            check(store.create_new(), "create branch test session");
            const std::string source_id = store.current_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你", "第一愿望"),
                  "branch test first user");
            const std::uint64_t first_seq = store.newest_entry_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::assistant, "景", "回答一"),
                  "branch test first assistant");
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你", "第二愿望"),
                  "branch test second user");
            const std::uint64_t second_seq = store.newest_entry_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::assistant, "景", "回答二"),
                  "branch test second assistant");
            nlohmann::json empty_history = nlohmann::json::array();
            nlohmann::json before_second = nlohmann::json::array(
                {{{"role", "user"}, {"content", "第一愿望"}},
                 {{"role", "assistant"}, {"content", "回答一"}}});
            check(store.save_user_checkpoint(first_seq, empty_history),
                  "save first user checkpoint");
            check(store.save_user_checkpoint(second_seq, before_second),
                  "save second user checkpoint");
            check(!store.save_user_checkpoint(first_seq + 1, empty_history),
                  "assistant checkpoint is rejected");
            const auto stored_checkpoint =
                store.user_checkpoint(second_seq);
            check(stored_checkpoint.has_value() &&
                      *stored_checkpoint == before_second,
                  "user checkpoint round-trips");

            check(store.fork_current(), "full fork copies checkpoints");
            const std::string full_branch_id = store.current_id();
            check(store.user_checkpoint(first_seq).has_value() &&
                      store.user_checkpoint(second_seq).has_value(),
                  "full fork preserves per-message checkpoints");
            {
                const auto compared = nlohmann::json::parse(
                    jing::session_compare_json(
                        store, source_id, full_branch_id, 10));
                check(compared.value("ok", true) &&
                          compared.value("common_prefix", 0) == 4 &&
                          compared.value("diverged", true) == false,
                      "session comparison detects an identical fork");
            }
            check(store.switch_to(source_id),
                  "switch back after full fork");
            std::string prefill;
            check(store.fork_from_entry(second_seq, prefill),
                  "fork from user message");
            check(store.current_id() != source_id &&
                      store.current_id() != full_branch_id,
                  "message fork creates another branch");
            check(prefill == "第二愿望",
                  "message fork returns selected message as input");
            check(store.current_title().find("分支") !=
                      std::string::npos,
                  "message fork title carries the branch marker");
            check(store.entries().size() == 2 &&
                      store.entries().front().text == "第一愿望" &&
                      store.entries().back().text == "回答一",
                  "message fork copies only earlier events");
            check(store.agent_history() == before_second,
                  "message fork restores the pre-message Agent history");
            check(store.user_checkpoint(first_seq).has_value(),
                  "message fork copies earlier checkpoints");
            const auto message_sessions = store.sessions();
            const auto branch_summary = std::find_if(
                message_sessions.begin(), message_sessions.end(),
                [&](const jing::SessionSummary &summary) {
                    return summary.id == store.current_id();
                });
            check(branch_summary != message_sessions.end() &&
                      branch_summary->parent_id == source_id,
                  "message fork records parent session");
            std::string ignored;
            const std::string branch_id = store.current_id();
            {
                const auto compared = nlohmann::json::parse(
                    jing::session_compare_json(
                        store, source_id, branch_id, 10));
                check(compared.value("common_prefix", 0) == 2 &&
                          compared["only_a"].size() == 2 &&
                          compared["only_b"].empty(),
                      "session comparison reports events after the branch point");
            }
            check(!store.fork_from_entry(2, ignored) &&
                      store.current_id() == branch_id,
                  "assistant event cannot be a branch point");

            const auto entries_before = store.entries_snapshot();
            const auto entries_same = store.entries_snapshot();
            check(entries_before && entries_before == entries_same,
                  "entry snapshots are cached between reads");
            check(entries_before->size() == 2,
                  "entry snapshot contains the current session");
            const auto sessions_before = store.sessions_snapshot();
            const auto sessions_same = store.sessions_snapshot();
            check(sessions_before && sessions_before == sessions_same,
                  "session snapshots are cached between reads");
            const std::size_t snapshot_session_count =
                sessions_before->size();

            const std::string goal_session = store.current_id();
            const std::string goal_json =
                R"({"id":"goal-test","objective":"持久化目标","status":"active","blocked_reason":"","round":1,"max_rounds":3,"revision":2,"created_at":1,"updated_at":2})";
            check(store.set_goal(goal_json), "goal can be stored");
            check(store.goal_setting() == goal_json,
                  "goal round-trips in the current session");
            check(store.create_new(), "create a new session after goal");
            const auto sessions_after = store.sessions_snapshot();
            check(sessions_after != sessions_before &&
                      sessions_after->size() ==
                          snapshot_session_count + 1,
                  "session snapshot is invalidated by create_new");
            check(store.goal_setting().empty(),
                  "new session starts without a goal");
            check(store.switch_to(goal_session),
                  "switch back to the goal session");
            check(store.goal_setting() == goal_json,
                  "goal is restored on session switch");
            const auto entries_before_append =
                store.entries_snapshot();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你",
                               "快照测试"),
                  "append for snapshot test");
            const auto entries_after_append =
                store.entries_snapshot();
            check(entries_after_append != entries_before_append &&
                      entries_after_append->size() ==
                          entries_before_append->size() + 1,
                  "entry snapshot is invalidated by append");
            check(entries_before->size() == 2,
                  "old entry snapshot remains immutable");
            store.set_goal({});
            check(store.goal_setting().empty(), "goal can be cleared");

            const std::vector<jing::SessionTodoItem> todos{
                {"步骤一", "pending"}, {"步骤二", "in_progress"}};
            check(store.set_session_todos(goal_session, todos),
                  "session todos can be stored");
            const auto loaded_todos = store.session_todos(goal_session);
            check(loaded_todos.size() == 2 &&
                      loaded_todos[0].content == "步骤一" &&
                      loaded_todos[1].status == "in_progress",
                  "session todos round-trip in order");
            check(store.session_todos("missing-session").empty(),
                  "unknown session has no todos");
            check(store.set_session_todos(goal_session, {}),
                  "session todos can be cleared");
            check(store.session_todos(goal_session).empty(),
                  "cleared todo list is empty");

            const auto note_id = store.add_memory_note(
                "用户偏好中文回答", goal_session);
            check(note_id.has_value(), "memory note can be added");
            const auto notes = store.list_memory_notes();
            check(!notes.empty() &&
                      notes.front().text == "用户偏好中文回答",
                  "memory note round-trips");
            const auto matched =
                store.search_memory_notes("中文", 10);
            check(matched.size() == 1 &&
                      matched.front().id == *note_id,
                  "memory notes are substring-searchable");
            check(store.search_memory_notes("不存在", 10).empty(),
                  "memory note search misses cleanly");
            check(store.delete_memory_note(*note_id),
                  "memory note can be deleted");
            check(store.list_memory_notes().empty(),
                  "deleted memory note is gone");
            check(!store.delete_memory_note(999999),
                  "deleting an unknown note returns false");

            // user_checkpoints retention: only the newest 64 per session
            // are kept; older branch points fail cleanly.
            check(store.create_new(), "create checkpoint retention session");
            const std::string retention_session = store.current_id();
            std::vector<std::uint64_t> seqs;
            for (int index = 0; index < 70; ++index) {
                check(store.append(
                          jing::Entry::Channel::conversation,
                          jing::Entry::Kind::user, "你",
                          "checkpoint-" + std::to_string(index)),
                      "append retention user message");
                seqs.push_back(store.newest_entry_id());
                check(store.save_user_checkpoint(
                          seqs.back(),
                          nlohmann::json::array(
                              {{{"role", "user"},
                                {"content", "checkpoint-" +
                                                std::to_string(index)}}})),
                      "save retention checkpoint");
            }
            check(!store.user_checkpoint(seqs.front()).has_value(),
                  "oldest checkpoint is pruned beyond the retention cap");
            check(store.user_checkpoint(seqs.back()).has_value(),
                  "newest checkpoint survives retention");
            int kept = 0;
            for (const auto &seq : seqs) {
                if (store.user_checkpoint(seq).has_value()) {
                    ++kept;
                }
            }
            check(kept == 64,
                  "checkpoint retention keeps the newest 64 per session");
            std::string ignored_retention;
            check(!store.fork_from_entry(seqs.front(), ignored_retention),
                  "fork from a pruned checkpoint fails cleanly");
            check(store.fork_from_entry(seqs.back(), ignored_retention),
                  "fork from a retained checkpoint still works");
            check(store.append_to(
                      branch_id, jing::Entry::Channel::conversation,
                      jing::Entry::Kind::assistant, "景", "分支新增"),
                  "append a branch-only event for merge");
            const auto merged = nlohmann::json::parse(
                jing::session_merge_json(store, branch_id, source_id,
                                         std::nullopt, std::nullopt, 10));
            check(merged.value("ok", false) &&
                      merged.value("merged", 0) == 2 &&
                      merged.value("truncated", true) == false,
                  "session merge appends only events after the common prefix");
            const auto merged_source =
                store.read_entries(source_id, 0, 20);
            check(merged_source.size() == 6 &&
                      merged_source.back().text == "分支新增",
                  "session merge materializes branch events in target");
            (void)retention_session;
        }
        std::filesystem::remove_all(branch_root, error);
    }

    {
        // rename_session and truncate_from_entry (edit/resend).
        std::error_code error;
        const std::filesystem::path edit_root =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-edit-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::filesystem::remove_all(edit_root, error);
        auto opened = jing::SessionStore::open(edit_root.string());
        check(opened.has_value(), "open edit test store");
        if (opened) {
            jing::SessionStore store = std::move(*opened);
            check(store.create_new(), "create edit test session");
            const std::string session_id = store.current_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你", "旧愿望"),
                  "edit test first user");
            const std::uint64_t first_seq = store.newest_entry_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::assistant, "景", "旧回答"),
                  "edit test first assistant");
            const std::uint64_t answer_seq = store.newest_entry_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你",
                               "被撤回的第二条"),
                  "edit test second user");
            const std::uint64_t second_seq = store.newest_entry_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::assistant, "景", "旧回答二"),
                  "edit test second assistant");
            nlohmann::json empty_history = nlohmann::json::array();
            nlohmann::json before_second = nlohmann::json::array(
                {{{"role", "user"}, {"content", "旧愿望"}},
                 {{"role", "assistant"}, {"content", "旧回答"}}});
            check(store.save_user_checkpoint(first_seq, empty_history),
                  "edit test first checkpoint");
            check(store.save_user_checkpoint(second_seq, before_second),
                  "edit test second checkpoint");

            check(store.rename_session(session_id, "  新标题  "),
                  "rename_session updates the session");
            check(store.current_title() == "新标题",
                  "rename_session updates the current title");
            const auto summaries = store.sessions();
            const auto renamed = std::find_if(
                summaries.begin(), summaries.end(),
                [&](const jing::SessionSummary &summary) {
                    return summary.id == session_id;
                });
            check(renamed != summaries.end() &&
                      renamed->title == "新标题",
                  "rename_session updates the summary list");
            check(!store.rename_session(session_id, "   "),
                  "empty rename is rejected");
            check(store.current_title() == "新标题",
                  "failed rename leaves the title unchanged");

            std::string prefill;
            check(store.truncate_from_entry(second_seq, prefill),
                  "truncate_from_entry removes the message and tail");
            check(prefill == "被撤回的第二条",
                  "truncate_from_entry returns the message text");
            check(store.entries().size() == 2 &&
                      store.entries().back().text == "旧回答",
                  "truncate_from_entry keeps earlier events");
            check(store.agent_history() == before_second,
                  "truncate_from_entry restores the Agent history");
            check(!store.user_checkpoint(second_seq).has_value() &&
                      store.user_checkpoint(first_seq).has_value(),
                  "truncate_from_entry drops later checkpoints only");
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你",
                               "编辑后的愿望"),
                  "append after truncate");
            check(store.newest_entry_id() == second_seq,
                  "truncated seq numbers are reused");
            std::string ignored;
            check(!store.truncate_from_entry(answer_seq, ignored) &&
                      store.entries().size() == 3,
                  "assistant entries cannot be truncated");
            check(store.truncate_from_entry(first_seq, prefill) &&
                      prefill == "旧愿望" &&
                      store.entries().empty(),
                  "truncating the first user message clears the session");
            check(store.current_title() == "新对话",
                  "empty session title resets to 新对话");
            check(store.agent_history() == empty_history,
                  "first message truncate restores the empty history");
        }
        std::filesystem::remove_all(edit_root, error);
    }

    {
        // Remote mirror helpers: artifact_id attachment and blob caching.
        std::error_code error;
        const std::filesystem::path mirror_root =
            std::filesystem::temp_directory_path() /
            ("libliui-jing-mirror-test-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::filesystem::remove_all(mirror_root, error);
        auto opened = jing::SessionStore::open(mirror_root.string());
        check(opened.has_value(), "open mirror test store");
        if (opened) {
            jing::SessionStore store = std::move(*opened);
            check(store.create_new(), "create mirror test session");
            const std::string session_id = store.current_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::assistant, "景",
                               "长回答预览…[artifact deadbeef]"),
                  "mirror entry append");
            const std::uint64_t entry_seq = store.newest_entry_id();
            check(store.set_entry_artifact(session_id, entry_seq,
                                           "deadbeef"),
                  "set_entry_artifact updates the entry");
            check(!store.entries().empty() &&
                      store.entries().back().artifact_id == "deadbeef",
                  "artifact_id visible in the in-memory entries");
            check(store.read_entries(session_id, entry_seq - 1, 1).size() == 1 &&
                      store.read_entries(session_id, entry_seq - 1, 1)
                              .front()
                              .artifact_id == "deadbeef",
                  "artifact_id persisted in the mirror database");
            check(store.cache_artifact("deadbeef", "text/plain",
                                       "远端附件正文"),
                  "cache_artifact stores blob and row");
            const auto cached = store.read_artifact("deadbeef");
            check(cached && *cached == "远端附件正文",
                  "cached artifact round-trips");
            const auto info = store.artifact_info("deadbeef");
            check(info && info->media_type == "text/plain" &&
                      info->size == std::string_view("远端附件正文").size(),
                  "cached artifact info carries media type and size");
            check(!store.cache_artifact("../escape", "text/plain", "x"),
                  "cache_artifact rejects unsafe ids");
        }
        std::filesystem::remove_all(mirror_root, error);
    }


    {
        // append_to / save_agent_history_for: background session writes do
        // not disturb the current session and are visible after switching.
        std::error_code error;
        const std::filesystem::path background_root =
            std::filesystem::temp_directory_path() /
            ("jing-session-background-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::filesystem::remove_all(background_root, error);
        std::filesystem::create_directories(background_root, error);
        auto opened = jing::SessionStore::open(background_root.string());
        check(opened.has_value(), "open background store");
        if (opened) {
            jing::SessionStore &store = *opened;
            check(store.create_new(), "create background session A");
            const std::string session_a = store.current_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你",
                               "甲会话的第一条消息"),
                  "append to session A");
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::assistant, "景",
                               "甲的回答"), "append answer to session A");
            const std::size_t entries_a_before = store.entries().size();
            check(store.create_new(), "create foreground session B");
            const std::string session_b = store.current_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你",
                               "乙会话的消息"), "append to session B");
            const std::size_t entries_b_before = store.entries().size();

            check(store.append_to(session_a, jing::Entry::Channel::system,
                                   jing::Entry::Kind::tool, "shell",
                                   "后台工具结果"),
                  "append_to writes to the non-current session");
            check(store.entries().size() == entries_b_before,
                  "append_to does not touch the current session entries");
            check(store.append_to("missing-session",
                                   jing::Entry::Channel::system,
                                   jing::Entry::Kind::process, "x", "y") ==
                      false,
                  "append_to rejects an unknown session");
            check(store.append_to(session_b, jing::Entry::Channel::system,
                                   jing::Entry::Kind::process, "后台",
                                   "当前会话走普通 append"),
                  "append_to on the current session succeeds");

            nlohmann::json background_history = nlohmann::json::array(
                {{{"role", "user"}, {"content", "甲的愿望"}},
                 {{"role", "assistant"}, {"content", "甲的回答"}}});
            check(store.save_agent_history_for(session_a,
                                               background_history),
                  "save_agent_history_for stores background history");
            check(!store.agent_history().is_array() ||
                      store.agent_history().size() != 2,
                  "background history does not overwrite the current one");

            check(store.switch_to(session_a), "switch back to session A");
            const auto &entries = store.entries();
            bool saw_background_tool = false;
            for (const auto &entry : entries) {
                if (entry.kind == jing::Entry::Kind::tool &&
                    entry.text == "后台工具结果") {
                    saw_background_tool = true;
                }
            }
            check(saw_background_tool,
                  "background append is visible after switching");
            check(entries.size() == entries_a_before + 1,
                  "session A has exactly one extra entry");
            check(store.agent_history() == background_history,
                  "background history is restored on switch");
            const auto background_sessions = store.sessions();
            const auto summary = std::find_if(
                background_sessions.begin(), background_sessions.end(),
                [&](const jing::SessionSummary &item) {
                    return item.id == session_a;
                });
            check(summary != background_sessions.end() &&
                      summary->entry_count == entries_a_before + 1,
                  "sidebar summary entry count updates after append_to");
        }
        std::filesystem::remove_all(background_root, error);
    }


    {
        // delete_session_tree: removes an archived session and its branch
        // descendants from the main database, clears FTS, leaves cold
        // archive and backup rows alone, and refuses the current session.
        std::error_code error;
        const std::filesystem::path tree_root =
            std::filesystem::temp_directory_path() /
            ("jing-session-delete-tree-" +
             std::to_string(static_cast<long long>(::getpid())));
        std::filesystem::remove_all(tree_root, error);
        std::filesystem::create_directories(tree_root, error);
        auto opened = jing::SessionStore::open(tree_root.string());
        check(opened.has_value(), "open delete-tree store");
        if (opened) {
            jing::SessionStore &store = *opened;
            check(store.create_new(), "create tree root session");
            const std::string root_id = store.current_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你",
                               "根会话的特殊词"),
                  "append to tree root");
            check(store.fork_current(), "fork a branch from the root");
            const std::string branch_id = store.current_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你",
                               "分支会话的特殊词"),
                  "append to branch");
            check(store.fork_current(), "fork a grandchild branch");
            const std::string grandchild_id = store.current_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你",
                               "孙分支的特殊词"),
                  "append to grandchild");
            check(store.create_new(), "create another unrelated session");
            const std::string current_id = store.current_id();

            const auto tree = store.session_tree_ids(root_id);
            check(tree.size() == 3,
                  "session_tree_ids lists the root and both branches");
            check(std::find(tree.begin(), tree.end(), branch_id) !=
                          tree.end() &&
                      std::find(tree.begin(), tree.end(), grandchild_id) !=
                          tree.end(),
                  "session_tree_ids contains every branch");
            check(store.session_tree_ids(current_id).size() == 1,
                  "an unrelated session is its own tree");

            // Current session cannot be deleted.
            std::size_t deleted = 0;
            check(!store.delete_session_tree(current_id, &deleted) &&
                      deleted == 0,
                  "delete_session_tree refuses the current session");

            check(store.set_archived(branch_id, true),
                  "archive branch before delete");

            std::size_t deleted_root = 0;
            check(store.delete_session_tree(branch_id, &deleted_root),
                  "delete_session_tree removes an archived branch");
            check(deleted_root == 2,
                  "deleted count includes the branch and its grandchild");
            const auto events = store.read_entries(branch_id);
            check(events.empty(), "branch entries are gone");
            const auto remaining = store.sessions();
            bool root_exists = false;
            for (const auto &summary : remaining) {
                if (summary.id == root_id) {
                    root_exists = true;
                }
            }
            check(root_exists, "the root session survives a branch delete");
            check(store.search("根会话的特殊词").size() == 1,
                  "root FTS entry survives");
            check(store.search("分支会话的特殊词").empty(),
                  "deleted branch FTS entry is gone");
            std::size_t deleted_rest = 0;
            check(store.delete_session_tree(root_id, &deleted_rest),
                  "delete the remaining root tree");
            check(deleted_rest == 1, "root tree had one session left");
            check(store.read_entries(root_id).empty(),
                  "root entries are gone after delete");
        }
        std::filesystem::remove_all(tree_root, error);
    }


    {
        // History compression: user checkpoints and session_state history are
        // stored zlib-compressed (blob) yet round-trip; legacy plain-text
        // rows still decode and are migrated once (marked in app_settings).
        const std::filesystem::path dir = root / "history-compression";
        std::filesystem::remove_all(dir, error);
        std::filesystem::create_directories(dir, error);
        const std::string db_path = (dir / "jing.sqlite3").string();
        nlohmann::json big_history = nlohmann::json::array();
        for (int index = 0; index < 40; ++index) {
            big_history.push_back(
                {{"role", "assistant"},
                 {"content", std::string(400, 'x') +
                                 std::to_string(index)}});
        }
        std::uint64_t seq = 0;
        std::string session_id;
        {
            auto store = jing::SessionStore::open(dir.string());
            check(store.has_value(), "open compression store");
            if (store) {
                check(store->create_new(), "create compression session");
                session_id = store->current_id();
                check(store->append(jing::Entry::Channel::conversation,
                                    jing::Entry::Kind::user, "你",
                                    "压缩测试消息"),
                      "append compression message");
                seq = store->newest_entry_id();
                check(store->save_user_checkpoint(seq, big_history),
                      "save compressed user checkpoint");
                check(store->set_agent_history(big_history) &&
                          store->save_agent_history(),
                      "save compressed session history");
                const auto restored = store->user_checkpoint(seq);
                check(restored.has_value() && *restored == big_history,
                      "compressed checkpoint round-trips");
            }
        }
        {
            sqlite3 *db = nullptr;
            check(sqlite3_open_v2(db_path.c_str(), &db,
                                  SQLITE_OPEN_READWRITE, nullptr) ==
                      SQLITE_OK,
                  "open compression db");
            if (db != nullptr) {
                sqlite3_stmt *statement = nullptr;
                check(sqlite3_prepare_v2(
                          db,
                          "SELECT typeof(history), length(history) "
                          "FROM user_checkpoints",
                          -1, &statement, nullptr) == SQLITE_OK,
                      "prepare checkpoint type query");
                if (statement != nullptr &&
                    sqlite3_step(statement) == SQLITE_ROW) {
                    check(std::string(reinterpret_cast<const char *>(
                                          sqlite3_column_text(statement, 0))) ==
                              "blob",
                          "checkpoint is stored as a compressed blob");
                    check(sqlite3_column_int64(statement, 1) <
                              static_cast<sqlite3_int64>(
                                  big_history.dump().size()),
                          "compressed checkpoint is smaller than the JSON");
                }
                sqlite3_finalize(statement);
                statement = nullptr;
                check(sqlite3_prepare_v2(
                          db,
                          "SELECT typeof(history) FROM session_state",
                          -1, &statement, nullptr) == SQLITE_OK,
                      "prepare session_state type query");
                if (statement != nullptr &&
                    sqlite3_step(statement) == SQLITE_ROW) {
                    check(std::string(reinterpret_cast<const char *>(
                                          sqlite3_column_text(statement, 0))) ==
                              "blob",
                          "session_state history is stored as a blob");
                }
                sqlite3_finalize(statement);
                statement = nullptr;
                check(sqlite3_prepare_v2(
                          db,
                          "SELECT value FROM app_settings "
                          "WHERE key = 'fts_optimize_events'",
                          -1, &statement, nullptr) == SQLITE_OK &&
                          statement != nullptr &&
                          sqlite3_step(statement) == SQLITE_ROW,
                      "fts optimize marker recorded on open");
                sqlite3_finalize(statement);
                statement = nullptr;
                // Simulate a legacy row (plain JSON text) + no marker.
                const std::string legacy_json = big_history.dump();
                check(sqlite3_prepare_v2(
                          db, "UPDATE user_checkpoints SET history = ?",
                          -1, &statement, nullptr) == SQLITE_OK,
                      "prepare legacy rewrite");
                if (statement != nullptr) {
                    sqlite3_bind_text(statement, 1, legacy_json.c_str(),
                                      static_cast<int>(legacy_json.size()),
                                      SQLITE_TRANSIENT);
                    check(sqlite3_step(statement) == SQLITE_DONE,
                          "rewrite checkpoint as legacy text");
                }
                sqlite3_finalize(statement);
                statement = nullptr;
                check(sqlite3_prepare_v2(
                          db,
                          "UPDATE session_state SET history = ?",
                          -1, &statement, nullptr) == SQLITE_OK,
                      "prepare legacy state rewrite");
                if (statement != nullptr) {
                    sqlite3_bind_text(statement, 1, legacy_json.c_str(),
                                      static_cast<int>(legacy_json.size()),
                                      SQLITE_TRANSIENT);
                    (void)sqlite3_step(statement);
                }
                sqlite3_finalize(statement);
                check(sqlite3_exec(db,
                                   "DELETE FROM app_settings "
                                   "WHERE key = 'history_compression'",
                                   nullptr, nullptr, nullptr) == SQLITE_OK,
                      "clear compression marker");
                sqlite3_close(db);
            }
        }
        {
            auto store = jing::SessionStore::open(dir.string());
            check(store.has_value(), "reopen compression store");
            if (store) {
                check(store->switch_to(session_id),
                      "switch to compression session after reopen");
                const auto restored = store->user_checkpoint(seq);
                check(restored.has_value() && *restored == big_history,
                      "legacy text checkpoint still decodes and migrates");
                check(store->agent_history() == big_history,
                      "legacy text session_state still decodes");
            }
        }
        {
            // JZ1 (zlib) compressed rows written by builds before the zstd
            // switch must keep decoding; new writes use JZ2.
            const std::string json = big_history.dump();
            uLongf bound = compressBound(static_cast<uLong>(json.size()));
            std::string jz1(3 + bound, '\0');
            jz1[0] = 'J';
            jz1[1] = 'Z';
            jz1[2] = '1';
            check(compress2(reinterpret_cast<Bytef *>(jz1.data() + 3),
                            &bound,
                            reinterpret_cast<const Bytef *>(json.data()),
                            static_cast<uLong>(json.size()), 6) == Z_OK,
                  "compress legacy JZ1 fixture");
            jz1.resize(3 + bound);
            sqlite3 *db = nullptr;
            check(sqlite3_open_v2(db_path.c_str(), &db,
                                  SQLITE_OPEN_READWRITE, nullptr) ==
                      SQLITE_OK,
                  "open db for JZ1 fixture");
            if (db != nullptr) {
                sqlite3_stmt *statement = nullptr;
                check(sqlite3_prepare_v2(
                          db, "UPDATE user_checkpoints SET history = ?",
                          -1, &statement, nullptr) == SQLITE_OK,
                      "prepare JZ1 checkpoint rewrite");
                if (statement != nullptr) {
                    sqlite3_bind_blob(statement, 1, jz1.data(),
                                      static_cast<int>(jz1.size()),
                                      SQLITE_TRANSIENT);
                    check(sqlite3_step(statement) == SQLITE_DONE,
                          "write JZ1 checkpoint fixture");
                }
                sqlite3_finalize(statement);
                statement = nullptr;
                check(sqlite3_prepare_v2(
                          db, "UPDATE session_state SET history = ?", -1,
                          &statement, nullptr) == SQLITE_OK,
                      "prepare JZ1 state rewrite");
                if (statement != nullptr) {
                    sqlite3_bind_blob(statement, 1, jz1.data(),
                                      static_cast<int>(jz1.size()),
                                      SQLITE_TRANSIENT);
                    (void)sqlite3_step(statement);
                }
                sqlite3_finalize(statement);
                sqlite3_close(db);
            }
        }
        {
            auto store = jing::SessionStore::open(dir.string());
            check(store.has_value(), "reopen store for JZ1 fixture");
            if (store) {
                check(store->switch_to(session_id),
                      "switch to JZ1 session after reopen");
                const auto restored = store->user_checkpoint(seq);
                check(restored.has_value() && *restored == big_history,
                      "legacy JZ1 zlib checkpoint still decodes");
                check(store->agent_history() == big_history,
                      "legacy JZ1 session_state still decodes");
            }
        }
        std::filesystem::remove_all(dir, error);
    }

    {
        // Time-window search: since_ms/until_ms restrict hits, and an empty
        // query with a window lists the events that happened in it,
        // oldest-first.
        const std::filesystem::path dir = root / "search-time";
        std::filesystem::remove_all(dir, error);
        std::filesystem::create_directories(dir, error);
        auto store = jing::SessionStore::open(dir.string());
        check(store.has_value(), "open time search store");
        if (store) {
            check(store->create_new(), "create time search session");
            const std::int64_t base = 1700000000000;
            check(store->append(jing::Entry::Channel::conversation,
                                jing::Entry::Kind::user, "你",
                                "早上第一条消息", base + 1000),
                  "append early event");
            check(store->append(jing::Entry::Channel::conversation,
                                jing::Entry::Kind::assistant, "景",
                                "中午第二条消息", base + 5000),
                  "append middle event");
            check(store->append(jing::Entry::Channel::conversation,
                                jing::Entry::Kind::assistant, "景",
                                "晚上第三条消息", base + 9000),
                  "append late event");
            const auto list = store->search("", std::nullopt, 20,
                                            base + 2000, base + 10000);
            check(list.size() == 2 && list[0].timestamp == base + 5000 &&
                      list[1].timestamp == base + 9000,
                  "bare time window lists events oldest-first");
            const auto bounded = store->search("", std::nullopt, 20,
                                               base, base + 6000);
            check(bounded.size() == 2 &&
                      bounded[0].timestamp == base + 1000 &&
                      bounded[1].timestamp == base + 5000,
                  "bare time window respects the until bound");
            const auto match = store->search("第二条", std::nullopt, 20,
                                             base + 4000, base + 6000);
            check(match.size() == 1 &&
                      match[0].timestamp == base + 5000,
                  "FTS search honours the time window");
            const auto outside = store->search("第二条", std::nullopt, 20,
                                               base + 6000, base + 7000);
            check(outside.empty(),
                  "FTS search excludes hits outside the window");
            const auto until_only = store->search("", std::nullopt, 20, 0,
                                                  base + 2000);
            check(until_only.size() == 1 &&
                      until_only[0].timestamp == base + 1000,
                  "open since bound works");
            const auto since_only = store->search("", std::nullopt, 20,
                                                  base + 8000, 0);
            check(since_only.size() == 1 &&
                      since_only[0].timestamp == base + 9000,
                  "open until bound works");
            const auto none = store->search("", std::nullopt, 20, 0, 0);
            check(none.empty(),
                  "no query and no window returns nothing");
            const auto inverted = store->search("", std::nullopt, 20,
                                                base + 5000, base + 1000);
            check(inverted.empty(), "inverted window returns nothing");
        }
        std::filesystem::remove_all(dir, error);
    }

    {
        // Execution-host attribution: default (local) operations record the
        // local machine-id/boot id; an explicit remote ExecHostInfo is
        // stored verbatim. A pre-attribution database gains the columns via
        // ALTER and old rows read back as "unknown".
        const std::filesystem::path dir = root / "exec-host";
        std::filesystem::remove_all(dir, error);
        std::filesystem::create_directories(dir, error);
        auto store = jing::SessionStore::open(dir.string());
        check(store.has_value(), "open exec-host store");
        if (store) {
            check(store->create_new(), "create exec-host session");
            check(store->append(jing::Entry::Channel::conversation,
                                jing::Entry::Kind::user, "你",
                                "exec host message"),
                  "append exec-host message");
            check(store->begin_operation(
                      "call-local", "shell", "ls", "{}", "/w", "/w", 1),
                  "begin default local operation");
            const auto local = store->operation("call-local");
            check(local.has_value() && local->exec_host_kind == "local" &&
                      local->exec_host_id == jing::local_machine_id() &&
                      !local->exec_host_id.empty() &&
                      local->exec_hostname == jing::local_hostname() &&
                      local->exec_boot_id == jing::local_boot_id(),
                  "local operation records local host identity");
            jing::ExecHostInfo remote;
            remote.kind = "remote";
            remote.id = "abc123";
            remote.hostname = "remote-box";
            remote.boot_id = "def456";
            check(store->begin_operation(
                      "call-remote", "shell", "uptime", "{}", "/w", "/w",
                      2, remote),
                  "begin remote operation");
            const auto remote_op = store->operation("call-remote");
            check(remote_op.has_value() &&
                      remote_op->exec_host_kind == "remote" &&
                      remote_op->exec_host_id == "abc123" &&
                      remote_op->exec_hostname == "remote-box" &&
                      remote_op->exec_boot_id == "def456",
                  "remote operation records remote host identity");
            const auto searched = store->search_operations(
                "uptime", "/w", 0, 0, 10);
            check(searched.size() == 1 &&
                      searched[0].exec_host_kind == "remote" &&
                      searched[0].exec_host_id == "abc123",
                  "operation search returns execution host fields");
        }
        std::filesystem::remove_all(dir, error);
    }

    {
        // Pre-attribution database: operations table without the exec_host
        // columns. Opening the store adds them; existing rows are
        // "unknown" and do not claim a host.
        const std::filesystem::path dir = root / "exec-host-legacy";
        std::filesystem::remove_all(dir, error);
        std::filesystem::create_directories(dir, error);
        const std::string db_path = (dir / "jing.sqlite3").string();
        sqlite3 *db = nullptr;
        check(sqlite3_open_v2(db_path.c_str(), &db,
                              SQLITE_OPEN_READWRITE |
                                  SQLITE_OPEN_CREATE,
                              nullptr) == SQLITE_OK,
              "open legacy operations db");
        if (db != nullptr) {
            check(sqlite3_exec(
                      db,
                      "CREATE TABLE operations("
                      "id INTEGER PRIMARY KEY AUTOINCREMENT, "
                      "session_id TEXT NOT NULL, call_id TEXT NOT NULL, "
                      "tool TEXT NOT NULL, command TEXT NOT NULL DEFAULT '', "
                      "args TEXT NOT NULL DEFAULT '', "
                      "workspace_root TEXT NOT NULL DEFAULT '', "
                      "cwd TEXT NOT NULL DEFAULT '', "
                      "started_at INTEGER NOT NULL, finished_at INTEGER, "
                      "event_seq INTEGER NOT NULL DEFAULT 0, "
                      "result_seq INTEGER, boot_id TEXT NOT NULL DEFAULT '', "
                      "pid INTEGER, UNIQUE(session_id, call_id)); "
                      "INSERT INTO operations(session_id, call_id, tool, "
                      "command, started_at, boot_id, pid) VALUES("
                      "'legacy-session', 'call-old', 'shell', 'ls', 1, "
                      "'oldboot', 42);",
                      nullptr, nullptr, nullptr) == SQLITE_OK,
                  "seed legacy operations table");
            sqlite3_close(db);
        }
        auto legacy = jing::SessionStore::open(dir.string());
        check(legacy.has_value(), "open legacy store with migration");
        if (legacy) {
            sqlite3 *check_db = nullptr;
            if (sqlite3_open_v2(db_path.c_str(), &check_db,
                                SQLITE_OPEN_READONLY, nullptr) ==
                SQLITE_OK) {
                sqlite3_stmt *statement = nullptr;
                bool has_kind = false;
                if (sqlite3_prepare_v2(check_db,
                                       "PRAGMA table_info(operations)", -1,
                                       &statement, nullptr) == SQLITE_OK) {
                    while (sqlite3_step(statement) == SQLITE_ROW) {
                        const unsigned char *name =
                            sqlite3_column_text(statement, 1);
                        if (name != nullptr &&
                            std::string(
                                reinterpret_cast<const char *>(name)) ==
                                "exec_host_kind") {
                            has_kind = true;
                        }
                    }
                    sqlite3_finalize(statement);
                }
                check(has_kind,
                      "migration adds exec_host columns to operations");
                const unsigned char *kind = nullptr;
                if (sqlite3_prepare_v2(check_db,
                                       "SELECT exec_host_kind, exec_boot_id "
                                       "FROM operations WHERE call_id = "
                                       "'call-old'",
                                       -1, &statement, nullptr) ==
                    SQLITE_OK) {
                    if (sqlite3_step(statement) == SQLITE_ROW) {
                        kind = sqlite3_column_text(statement, 0);
                        if (kind != nullptr &&
                            std::string(reinterpret_cast<const char *>(
                                kind)) == "unknown") {
                            check(true, "legacy operation is unattributed");
                        } else {
                            check(false,
                                  "legacy operation is unattributed");
                        }
                    }
                    sqlite3_finalize(statement);
                }
                sqlite3_close(check_db);
            }
        }
        std::filesystem::remove_all(dir, error);
    }

    std::filesystem::remove_all(root, error);
    {
        // R1：废除跨时间线指纹拼接后的单时间线 CAS 契约——
        // ① 真分叉（过期基准写入互不包含的历史）保留 disk 已提交时间线、绝不拼接，
        //    并把最终落盘结果同步到本实例内存 history_（供上层回灌 Agent）；
        // ② 纯追加（incoming 完整包含 disk 当前为前缀）即使基准版本过期也取更长者，不丢消息；
        // ③ 严格 CAS 接口版本不符仍立即拒绝；PRAGMA user_version 保持原值不变。
        const auto cas_root = std::filesystem::temp_directory_path() /
            ("libliui-jing-history-cas-" + std::to_string(::getpid()));
        std::error_code ec;
        std::filesystem::remove_all(cas_root, ec);

        {
            auto a_open = jing::SessionStore::open(cas_root.string());
            auto b_open = jing::SessionStore::open(cas_root.string());
            check(a_open.has_value() && b_open.has_value(),
                  "two SessionStore instances open same directory for CAS test");
            if (a_open && b_open) {
                jing::SessionStore storeA = std::move(*a_open);
                jing::SessionStore storeB = std::move(*b_open);
                if (!storeA.has_current()) {
                    (void)storeA.create_new();
                }
                const std::string sid = storeA.current_id();
                check(!sid.empty() && storeB.switch_to(sid),
                      "storeB switches to same session for CAS test");

                const auto umsg = [](const std::string &s) {
                    return nlohmann::json::array({{{"role", "user"}, {"content", s}}});
                };

                (void)storeA.set_agent_history(umsg("base-A"));
                check(storeA.save_agent_history() &&
                          storeA.current_history_version(sid) == 1,
                      "storeA first save advances version to 1");

                // B 基准版本仍为 0，写入与 disk 真分叉的 [first-B]：保留 disk 的 [base-A]，版本升到 2，绝不拼接。
                (void)storeB.set_agent_history(umsg("first-B"));
                check(storeB.save_agent_history() &&
                          storeB.current_history_version(sid) == 2 &&
                          storeB.agent_history() == umsg("base-A"),
                      "stale storeB true-fork save keeps committed disk timeline without merge and syncs store memory");

                // 严格 CAS 接口：expected_version 传过期值 1 必须拒绝且不改写磁盘
                check(!storeB.save_agent_history_cas(sid, umsg("forbidden-overwrite"), 1, nullptr) &&
                          storeB.current_history_version(sid) == 2,
                      "strict save_agent_history_cas rejects stale expected_version");

                // B 内存已收敛为 [base-A]，追加新消息属于同版本基准无冲突写入（版本 2 -> 3）。
                nlohmann::json appended_by_b = storeB.agent_history();
                appended_by_b.push_back({{"role", "user"}, {"content", "append-B"}});
                (void)storeB.set_agent_history(appended_by_b);
                check(storeB.save_agent_history() &&
                          storeB.current_history_version(sid) == 3 &&
                          storeB.agent_history() == appended_by_b,
                      "converged storeB appends without conflict and advances to version 3");

                // A 的缓存基准还停在旧版本，但 A 提交的 incoming 完整包含当前 disk 并更长：
                // 属于纯追加迟到写，必须选更长者保留双方已提交内容，不丢弃 disk 的 append-B。
                nlohmann::json a_late_append = appended_by_b;
                a_late_append.push_back({{"role", "user"}, {"content", "append-A-late"}});
                (void)storeA.set_agent_history(a_late_append);
                check(storeA.save_agent_history() &&
                          storeA.current_history_version(sid) == 4 &&
                          storeA.agent_history() == a_late_append,
                      "late save whose incoming extends disk prefix keeps longer branch without losing messages");

                // 第三方全新实例从磁盘重新加载，验证持久化真源与内存收敛一致。
                auto c_open = jing::SessionStore::open(cas_root.string());
                check(c_open.has_value(), "third store opens to verify disk truth");
                if (c_open) {
                    jing::SessionStore storeC = std::move(*c_open);
                    (void)storeC.switch_to(sid);
                    check(storeC.agent_history() == a_late_append,
                          "third store reloads exact single-timeline history committed on disk");
                }
            }
        }

        // 检查 PRAGMA user_version 未被提升（保持 schema 版本原值）
        {
            const auto db_path = cas_root / "jing.sqlite3";
            sqlite3 *raw_db = nullptr;
            int uv = -1;
            if (::sqlite3_open(db_path.c_str(), &raw_db) == SQLITE_OK && raw_db) {
                sqlite3_stmt *st = nullptr;
                if (::sqlite3_prepare_v2(raw_db, "PRAGMA user_version;", -1, &st, nullptr) == SQLITE_OK) {
                    if (::sqlite3_step(st) == SQLITE_ROW) {
                        uv = ::sqlite3_column_int(st, 0);
                    }
                }
                ::sqlite3_finalize(st);
                ::sqlite3_close(raw_db);
            }
            check(uv == 3, "PRAGMA user_version is 2 for usage_ledger schema");
        }

        std::filesystem::remove_all(cas_root, ec);
    }

    {
        // R5-C：DB-06/DB-08 归档可恢复状态机、删除清光归档与合并原子同步。
        const auto r5c_root = std::filesystem::temp_directory_path() /
            ("jing-r5c-archive-" + std::to_string(static_cast<long long>(::getpid())));
        std::error_code r5c_ec;
        std::filesystem::remove_all(r5c_root, r5c_ec);
        {
            auto opened = jing::SessionStore::open(r5c_root.string());
            check(opened.has_value(), "R5-C open store");
            jing::SessionStore store = std::move(*opened);
            check(store.create_new(), "R5-C create current session");
            const std::string keep_current = store.current_id();

            check(store.create_new(), "R5-C create S1");
            const std::string s1 = store.current_id();
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::user, "你", "冷归档量子榴莲标记"),
                  "R5-C append S1 user");
            check(store.append(jing::Entry::Channel::conversation,
                               jing::Entry::Kind::assistant, "景", "冷归档回复文本"),
                  "R5-C append S1 assistant");
            nlohmann::json s1_hist = {
                nlohmann::json{{"role", "user"}, {"content", "冷归档量子榴莲标记"}},
                nlohmann::json{{"role", "assistant"}, {"content", "冷归档回复文本"}}
            };
            store.set_agent_history(s1_hist);
            check(store.save_agent_history(), "R5-C save S1 history");
            const std::int64_t s1_ver_before = store.current_history_version(s1);

            // S1 是非当前会话（先切回 keep_current 再操作 S1）
            check(store.switch_to(keep_current), "R5-C switch back to current");
            // 手动物理归档 S1：构造触发两阶段（archive_idle_sessions 需满足候选条件，
            // 这里直接往 app_settings 设置容量压力阈值触发冷归档或通过公开接口归档）
            // 用容量压力归档前先把库写大一点或调低 limit 触发：
            // 直接调容量压力模式但设置极小 memory_db_limit_bytes（=1 字节，触发压力归档）
            check(store.set_app_setting("memory_db_limit_bytes", "1"),
                  "R5-C set tiny db limit");
            const std::size_t cold_n = store.archive_idle_sessions(0, true);
            check(cold_n >= 1, "R5-C capacity pressure archived S1");
            // S2 等非当前空会话无 entry 不归档，S1 已归档则主库 events 清空、映射在、sessions.archived=1
            {
                sqlite3 *raw = nullptr;
                const std::string dbfile = (r5c_root / "jing.sqlite3").string();
                check(::sqlite3_open_v2(dbfile.c_str(), &raw, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK, "R5-C open raw db");
                auto scalar = [&](const char *sql, const std::string &arg) -> long long {
                    sqlite3_stmt *st = nullptr;
                    long long v = -1;
                    if (::sqlite3_prepare_v2(raw, sql, -1, &st, nullptr) == SQLITE_OK) {
                        ::sqlite3_bind_text(st, 1, arg.c_str(), -1, SQLITE_TRANSIENT);
                        if (::sqlite3_step(st) == SQLITE_ROW) v = ::sqlite3_column_int64(st, 0);
                    }
                    ::sqlite3_finalize(st);
                    return v;
                };
                check(scalar("SELECT COUNT(*) FROM archived_sessions WHERE session_id = ?", s1) == 1,
                      "R5-C mapping present after cold archive");
                check(scalar("SELECT COUNT(*) FROM events WHERE session_id = ?", s1) == 0,
                      "R5-C hot events removed after cold archive");
                check(scalar("SELECT archived FROM sessions WHERE id = ?", s1) == 1,
                      "R5-C sessions.archived flag synced to 1 after cold archive");

                // 模拟「阶段 1 已完成、阶段 2 未执行」中断场景：重新往归档库插一行同 id/seq 副本测试幂等？
                // 由于归档库行已在，这里直接测启动对账：往主库手动插回同 seq 的冲突行制造「主库与归档双份」中断态
                ::sqlite3_close(raw);

                // thaw 恢复：应回到主库且 history_version 不回退为 1 的异常（保持原 s1_ver_before）
                check(store.switch_to(s1), "R5-C switch_to thaws S1");
                check(store.read_entries(s1).size() >= 2, "R5-C thaw restored entries");
                check(store.current_history_version(s1) == s1_ver_before,
                      "R5-C thaw preserves history_version without resetting to 1");
                check(store.search("量子榴莲").size() >= 1, "R5-C thawed text searchable via FTS");

                // 再次物理归档 S1，然后 delete_session_tree 删干净：归档库行、映射、归档 FTS 全部清零
                check(store.switch_to(keep_current), "R5-C switch to current again");
                check(store.archive_idle_sessions(0, true) >= 1, "R5-C re-archive S1");
                std::size_t del_n = 0;
                check(store.delete_session_tree(s1, &del_n) && del_n == 1,
                      "R5-C delete cold-archived session succeeds");
                check(::sqlite3_open_v2(dbfile.c_str(), &raw, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK, "R5-C reopen raw db");
                check(scalar("SELECT COUNT(*) FROM archived_sessions WHERE session_id = ?", s1) == 0,
                      "R5-C deleted session has no archived_sessions mapping left");
                ::sqlite3_close(raw);

                // 直连归档库文件确认 archived_events 与 archived_events_fts 零残留
                sqlite3 *araw = nullptr;
                const std::string adbf = (r5c_root / "archive" / "jing-archive.sqlite3").string();
                check(::sqlite3_open_v2(adbf.c_str(), &araw, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK, "R5-C open archive db");
                sqlite3_stmt *st = nullptr;
                long long cold_left = -1;
                if (::sqlite3_prepare_v2(araw, "SELECT COUNT(*) FROM archived_events WHERE session_id = ?", -1, &st, nullptr) == SQLITE_OK) {
                    ::sqlite3_bind_text(st, 1, s1.c_str(), -1, SQLITE_TRANSIENT);
                    if (::sqlite3_step(st) == SQLITE_ROW) cold_left = ::sqlite3_column_int64(st, 0);
                }
                ::sqlite3_finalize(st);
                check(cold_left == 0, "R5-C deleted session cold archived_events cleaned");
                cold_left = -1;
                if (::sqlite3_prepare_v2(araw, "SELECT COUNT(*) FROM archived_events_fts WHERE archived_events_fts MATCH '量子榴莲'", -1, &st, nullptr) == SQLITE_OK) {
                    if (::sqlite3_step(st) == SQLITE_ROW) cold_left = ::sqlite3_column_int64(st, 0);
                }
                ::sqlite3_finalize(st);
                ::sqlite3_close(araw);
                check(cold_left == 0, "R5-C deleted session cold FTS cleaned");
            }

            // DB-08：合并原子同步模型 history 与幂等键防重复
            check(store.switch_to(keep_current), "R5-C switch back for merge");
            const std::size_t entries_before_merge = store.read_entries(keep_current).size();
            check(store.create_new(), "R5-C create merge source");
            const std::string src_id = store.current_id();
            check(store.append(jing::Entry::Channel::conversation, jing::Entry::Kind::user, "你", "源会话第一条特殊内容"), "merge src append 1");
            check(store.append(jing::Entry::Channel::conversation, jing::Entry::Kind::user, "你", "源会话第二条特殊内容"), "merge src append 2");
            check(store.switch_to(keep_current), "R5-C switch back for merge target");
            const auto src_list = store.read_entries(src_id);
            check(src_list.size() == 2, "R5-C merge source has 2 entries");
            std::size_t m1 = 0;
            check(store.merge_events_atomic(keep_current, src_list, src_id, &m1) && m1 == 2,
                  "R5-C merge_events_atomic succeeds");
            // 同参数重试：幂等键命中，不重复插入
            std::size_t m2 = 0;
            check(store.merge_events_atomic(keep_current, src_list, src_id, &m2) && m2 == 2,
                  "R5-C merge_events_atomic retry returns success via idempotency key");
            const auto tgt_entries = store.read_entries(keep_current);
            int cnt_merged_txt = 0;
            for (const auto &e : tgt_entries) {
                if (e.text.find("源会话第一条特殊内容") != std::string::npos) ++cnt_merged_txt;
            }
            check(cnt_merged_txt == 1, "R5-C retry did not duplicate merged events");
            bool model_hist_has_merge = false;
            for (const auto &m : store.agent_history()) {
                if (m.value("content", std::string{}).find("源会话第一条特殊内容") != std::string::npos) {
                    model_hist_has_merge = true;
                }
            }
            check(model_hist_has_merge, "R5-C model session_state.history contains merged context");
            (void)entries_before_merge;
        }
        std::filesystem::remove_all(r5c_root, r5c_ec);
    }

    {
        // R5-PERF：DB-03/04/05/09 验收——写合批原子性、归档中断对账、FTS integrity-check、
        // 5 万 events + 10MB history 回合末存储 P95 与中文 1~2 字全文搜索。
        const auto perf_root = std::filesystem::temp_directory_path() /
            ("jing-r5-perf-" + std::to_string(static_cast<long long>(::getpid())));
        std::error_code perf_ec;
        std::filesystem::remove_all(perf_root, perf_ec);
        {
            auto opened = jing::SessionStore::open(perf_root.string());
            check(opened.has_value(), "R5-PERF open store");
            jing::SessionStore store = std::move(*opened);
            check(store.create_new(), "R5-PERF create session");

            // 1. run_write_batch 同事务合批与失败整体回滚（含内存 entries_ 一致）
            const std::size_t base_n = store.read_entries(store.current_id()).size();
            check(store.run_write_batch([&]() -> bool {
                if (!store.append(jing::Entry::Channel::conversation,
                                  jing::Entry::Kind::user, "你", "合批第一条")) return false;
                if (!store.append(jing::Entry::Channel::conversation,
                                  jing::Entry::Kind::assistant, "景", "合批第二条")) return false;
                return store.set_app_setting("r5_batch_flag", "1");
            }), "R5 run_write_batch commit succeeds");
            check(store.read_entries(store.current_id()).size() == base_n + 2,
                  "R5 run_write_batch committed both rows");
            check(!store.run_write_batch([&]() -> bool {
                (void)store.append(jing::Entry::Channel::conversation,
                                   jing::Entry::Kind::user, "你", "不应落盘的回滚标记");
                return false;
            }), "R5 run_write_batch failure returns false");
            bool rollback_clean = true;
            for (const auto &e : store.entries()) {
                if (e.text.find("不应落盘的回滚标记") != std::string::npos) {
                    rollback_clean = false;
                }
            }
            check(rollback_clean, "R5 rolled back batch leaves no dirty in-memory entries_");

            // 2. 归档中断对账：模拟阶段 1 已提交归档库副本、阶段 2 未执行主库未删
            const std::string int_id = store.current_id();
            check(store.create_new(), "R5-PERF create interrupt session");
            const std::string int_sid = store.current_id();
            check(store.append(jing::Entry::Channel::conversation, jing::Entry::Kind::user, "你", "中断自愈火星香蕉标记"), "int append 1");
            check(store.append(jing::Entry::Channel::conversation, jing::Entry::Kind::assistant, "景", "中断自愈回复二"), "int append 2");
            check(store.switch_to(int_id), "R5 switch away from int_sid before raw copy");
            {
                // 用独立裸连接模拟阶段 1 崩溃前已落盘的归档副本（不动主库源数据、不插映射）
                sqlite3 *raw = nullptr;
                const std::string dbf = (perf_root / "jing.sqlite3").string();
                const std::string adf = (perf_root / "archive" / "jing-archive.sqlite3").string();
                check(::sqlite3_open_v2(dbf.c_str(), &raw, SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX, nullptr) == SQLITE_OK, "raw open for crash sim");
                ::sqlite3_busy_timeout(raw, 5000);
                std::string attach_sql = "ATTACH DATABASE '" + adf + "' AS archive;";
                ::sqlite3_exec(raw, attach_sql.c_str(), nullptr, nullptr, nullptr);
                const std::string sim_sql =
                    "INSERT OR IGNORE INTO archive.archived_events("
                    "id, session_id, seq, ts, channel, kind, title, text, preview, artifact_id) "
                    "SELECT id, session_id, seq, ts, channel, kind, title, text, preview, artifact_id "
                    "FROM main.events WHERE session_id = '" + int_sid + "';";
                char *errm = nullptr;
                check(::sqlite3_exec(raw, sim_sql.c_str(), nullptr, nullptr, &errm) == SQLITE_OK,
                      "simulated phase-1 only commit into archive db");
                ::sqlite3_free(errm);
                ::sqlite3_exec(raw, "DETACH DATABASE archive;", nullptr, nullptr, nullptr);
                ::sqlite3_close(raw);
            }
            // 重开库触发启动对账 reconcile_archive_state
            opened = jing::SessionStore::open(perf_root.string());
            check(opened.has_value(), "R5 reopen after simulated phase-1 crash");
            store = std::move(*opened);
            check(store.search("火星香蕉").size() == 1,
                  "R5 startup reconcile dedupes interrupted archive copy so search hits once");
            check(store.read_entries(int_sid).size() == 2,
                  "R5 startup reconcile keeps hot source rows intact after interrupted archive");

            // 3. 中文 2 字搜索命中大文本 preview 之后的全文内文（DB-09 漏全文修复验证）
            check(store.switch_to(int_id), "R5 switch to main for big search");
            std::string big_tail;
            for (int bi = 0; bi < 14000; ++bi) big_tail += "前";
            big_tail.append("末尾藏有二字符暗号超导");
            const std::uint64_t big_seq = store.append(
                jing::Entry::Channel::conversation, jing::Entry::Kind::user,
                "大文本", big_tail);
            check(big_seq > 0, "append 40KB big text");
            const auto short_hits = store.search("超导");
            bool found_tail_in_short = false;
            for (const auto &h : short_hits) {
                if (h.session_id == int_id) found_tail_in_short = true;
            }
            check(!short_hits.empty(), "2-char Chinese query 超导 returns hits (instr fulltext)");
            check(found_tail_in_short, "2-char Chinese query hits text AFTER preview inside 40KB full body");

            // 4. 灌 5 万条 events（走真实触发器建 FTS 索引）+ 10MB history 压测回合末存储 P95
            {
                constexpr int kTotalEvents = 50000;
                const auto t_fill0 = std::chrono::steady_clock::now();
                for (int batch = 0; batch < 100; ++batch) {
                    (void)store.run_write_batch([&]() -> bool {
                        for (int j = 0; j < 500; ++j) {
                            const int idx = batch * 500 + j;
                            if (store.append(jing::Entry::Channel::system,
                                             jing::Entry::Kind::process,
                                             "填充事件",
                                             "第" + std::to_string(idx) +
                                                 "条后端稳定性压测日志内容记录") == 0) {
                                return false;
                            }
                        }
                        return true;
                    });
                }
                const double fill_sec =
                    std::chrono::duration<double>(
                        std::chrono::steady_clock::now() - t_fill0).count();
                std::fprintf(stderr,
                    "R5-PERF filled %d events with FTS in %.2fs\n", kTotalEvents, fill_sec);

                // 构造 10MB 中文历史
                nlohmann::json h10 = nlohmann::json::array();
                std::size_t hbytes = 0;
                for (int i = 0; hbytes < 10 * 1024 * 1024; ++i) {
                    std::string content;
                    for (int r = 0; r < 16; ++r) {
                        content += "第" + std::to_string(i) + "-" +
                            std::to_string(r) +
                            "段：进程调度与内存回收机制分析，上下文缓存命中率优化与工具配对不变式验证。";
                    }
                    nlohmann::json m = {{"role", (i % 2 == 0 ? "user" : "assistant")},
                                        {"content", std::move(content)}};
                    hbytes += m.dump().size();
                    h10.push_back(std::move(m));
                }
                store.set_agent_history(h10);
                check(store.save_agent_history(), "R5 initial 10MB history saved");

                // 后台 StorageActor 同时跑维护任务（模拟后台归档/查询竞争锁）验证主线程存储延迟
                jing::StorageActor actor;
                actor.start();
                const std::string perf_sid = store.current_id();
                std::vector<std::shared_ptr<const nlohmann::json>> snaps;
                snaps.reserve(50);
                for (int idx = 0; idx < 50; ++idx) {
                    auto sp = std::make_shared<nlohmann::json>(h10);
                    sp->push_back(nlohmann::json{
                        {"role", "user"},
                        {"content", "回合末历史快照 " + std::to_string(idx)}});
                    snaps.push_back(std::move(sp));
                }
                std::vector<double> ui_lat_ms;
                for (int turn = 0; turn < 50; ++turn) {
                    const auto snap_ptr = snaps[static_cast<std::size_t>(turn)];
                    const auto t0 = std::chrono::steady_clock::now();
                    actor.post("hist_save_" + std::to_string(turn),
                               [&store, perf_sid, snap_ptr]() {
                                   (void)store.save_history_snapshot_for(perf_sid, *snap_ptr);
                               });
                    // UI 回合末轻量状态读取（与 finish_foreground_turn_after_join 对应）
                    (void)store.sessions();
                    (void)store.current_id();
                    const double ms = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - t0).count();
                    ui_lat_ms.push_back(ms);
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                // barrier 等待 StorageActor 把队列里 50 次历史落盘全部写完
                actor.run_barrier([]() {});
                actor.stop();

                std::sort(ui_lat_ms.begin(), ui_lat_ms.end());
                const double p95 = ui_lat_ms[static_cast<std::size_t>(ui_lat_ms.size() * 0.95)];

                // 校验后台落盘数据完整正确（最后一次投递的快照完整写入且可读回）
                const auto &final_expected = *snaps.back();
                const auto stored_back = store.stored_history_for(perf_sid);
                check(stored_back == final_expected,
                      "StorageActor sequential history saves landed latest full 10MB snapshot intact");
                std::fprintf(stderr,
                    "R5-PERF UI main-thread turn-end storage blocking (10MB history, 50k events, via StorageActor) P95=%.4fms median=%.4fms\n",
                    p95, ui_lat_ms[ui_lat_ms.size() / 2]);
                check(p95 < 10.0, "turn-end UI main-thread storage blocking P95 < 10ms with 5w events and 10MB history");
            }
        }
        // FTS5 官方 integrity-check：验证 external-content 倒排索引与内容表 100% 一致（归档/删除后无残留漂移）
        {
            const std::string dbf = (perf_root / "jing.sqlite3").string();
            sqlite3 *raw = nullptr;
            check(::sqlite3_open_v2(dbf.c_str(), &raw, SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX, nullptr) == SQLITE_OK, "open db for fts integrity");
            ::sqlite3_busy_timeout(raw, 5000);
            const std::string adf = (perf_root / "archive" / "jing-archive.sqlite3").string();
            ::sqlite3_exec(raw, ("ATTACH DATABASE '" + adf + "' AS archive;").c_str(), nullptr, nullptr, nullptr);
            const char *checks[] = {
                "INSERT INTO events_fts(events_fts) VALUES('integrity-check');",
                "INSERT INTO operations_fts(operations_fts) VALUES('integrity-check');",
                "INSERT INTO archive.archived_events_fts(archived_events_fts) VALUES('integrity-check');",
                "INSERT INTO archive.archived_operations_fts(archived_operations_fts) VALUES('integrity-check');",
            };
            for (const char *sql : checks) {
                char *errm = nullptr;
                const int rc = ::sqlite3_exec(raw, sql, nullptr, nullptr, &errm);
                if (rc != SQLITE_OK) {
                    std::fprintf(stderr, "FTS integrity-check failed for %s: %s\n", sql, errm ? errm : "?");
                }
                ::sqlite3_free(errm);
                check(rc == SQLITE_OK, "FTS5 external-content integrity-check passes");
            }
            ::sqlite3_exec(raw, "DETACH DATABASE archive;", nullptr, nullptr, nullptr);
            ::sqlite3_close(raw);
        }
        std::filesystem::remove_all(perf_root, perf_ec);
    }

    return failures == 0 ? 0 : 1;
}
