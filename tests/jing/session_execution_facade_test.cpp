// M1 acceptance: SessionExecutionStore compile-time facade and explicit-sid SQL isolation.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <type_traits>
#include <utility>

#include <sqlite3.h>

#include "session_store.hpp"
#include "session_store_facades.hpp"

namespace {

using jing::Entry;
using jing::SessionExecutionStore;
using jing::SessionStore;
using jing::SessionViewStore;

template <typename T, typename = void>
struct HasCurrentId : std::false_type {};
template <typename T>
struct HasCurrentId<T, std::void_t<decltype(std::declval<T &>().current_id())>> : std::true_type {};

template <typename T, typename = void>
struct HasSwitchTo : std::false_type {};
template <typename T>
struct HasSwitchTo<T, std::void_t<decltype(std::declval<T &>().switch_to("x"))>> : std::true_type {};

template <typename T, typename = void>
struct HasImplicitSaveHistory : std::false_type {};
template <typename T>
struct HasImplicitSaveHistory<T, std::void_t<decltype(std::declval<T &>().save_agent_history())>> : std::true_type {};

template <typename T, typename = void>
struct HasImplicitSetTokens : std::false_type {};
template <typename T>
struct HasImplicitSetTokens<T, std::void_t<decltype(std::declval<T &>().set_prompt_tokens(1))>> : std::true_type {};

template <typename T, typename = void>
struct HasImplicitAppend : std::false_type {};
template <typename T>
struct HasImplicitAppend<T, std::void_t<decltype(std::declval<T &>().append(
    Entry::Channel::conversation, Entry::Kind::user, std::string{}, std::string{}))>> : std::true_type {};

template <typename T, typename = void>
struct HasExplicitAppendTo : std::false_type {};
template <typename T>
struct HasExplicitAppendTo<T, std::void_t<decltype(std::declval<T &>().append_to(
    "sid", Entry::Channel::conversation, Entry::Kind::user, "t", "x"))>> : std::true_type {};

static_assert(!HasCurrentId<SessionExecutionStore>::value, "no current_id() on execution facade");
static_assert(!HasSwitchTo<SessionExecutionStore>::value, "no switch_to() on execution facade");
static_assert(!HasImplicitSaveHistory<SessionExecutionStore>::value, "no implicit save_agent_history()");
static_assert(!HasImplicitSetTokens<SessionExecutionStore>::value, "no implicit set_prompt_tokens()");
static_assert(!HasImplicitAppend<SessionExecutionStore>::value, "no implicit append()");
static_assert(HasExplicitAppendTo<SessionExecutionStore>::value, "explicit append_to must exist");
static_assert(HasCurrentId<SessionViewStore>::value, "view facade exposes current_id()");

int g_fail = 0;
void check(bool ok, const char *msg) {
    if (!ok) {
        ++g_fail;
        std::fprintf(stderr, "FAIL: %s\n", msg);
    }
}

long long query_int(sqlite3 *db, const std::string &sql) {
    sqlite3_stmt *st = nullptr;
    long long v = -999999;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            v = sqlite3_column_int64(st, 0);
        }
    }
    if (st) sqlite3_finalize(st);
    return v;
}

std::string query_text(sqlite3 *db, const std::string &sql) {
    sqlite3_stmt *st = nullptr;
    std::string v;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            const unsigned char *p = sqlite3_column_text(st, 0);
            if (p) v = reinterpret_cast<const char *>(p);
        }
    }
    if (st) sqlite3_finalize(st);
    return v;
}

} // namespace

int main() {
    char tmpl[] = "/tmp/libliui-m1-store-XXXXXX";
    const char *dir = mkdtemp(tmpl);
    if (!dir) return 2;
    {
        auto opened = SessionStore::open(dir);
        if (!opened.has_value()) {
            std::fprintf(stderr, "open failed: %s\n", opened.error().c_str());
            return 2;
        }
        SessionStore store = std::move(*opened);
        check(store.create_new(), "create session A");
        const std::string sid_a = store.current_id();
        check(store.create_new(), "create session B");
        const std::string sid_b = store.current_id();
        check(!sid_a.empty() && !sid_b.empty() && sid_a != sid_b, "A and B distinct");
        check(store.current_id() == sid_b, "store view is currently on B");

        SessionExecutionStore exec(store);
        const std::uint64_t u_seq = exec.append_to_seq(
            sid_a, Entry::Channel::conversation, Entry::Kind::user, "你", "M1-A-USER");
        const std::uint64_t t_seq = exec.append_to_seq(
            sid_a, Entry::Channel::system, Entry::Kind::tool, "shell", "M1-A-TOOL");
        check(u_seq > 0 && t_seq > u_seq, "append_to_seq returned increasing seq on A");

        check(exec.begin_operation_for(sid_a, "call-A1", "shell", "echo hi", "{}",
                                       "/tmp", "/tmp", t_seq),
              "begin_operation_for A");
        check(exec.finish_operation_for(sid_a, "call-A1", t_seq, 4321),
              "finish_operation_for A");

        const nlohmann::json hist_a = nlohmann::json::array(
            {{{"role", "user"}, {"content", "M1-A-USER"}}});
        check(exec.save_user_checkpoint_for(sid_a, u_seq, hist_a),
              "save_user_checkpoint_for A");
        check(exec.save_agent_history_for(sid_a, hist_a), "save_agent_history_for A");
        check(exec.set_prompt_tokens_for(sid_a, 43210), "set_prompt_tokens_for A");
        check(exec.set_context_window_cursor_for(sid_a, 3, 4.5), "cursor_for A");

        std::vector<jing::UsageLedgerRecord> rows;
        for (int i = 0; i < 3; ++i) {
            jing::UsageLedgerRecord r;
            r.session_id = sid_a;
            r.kind = "model";
            r.provider = "fake";
            r.model = "m1-test";
            r.prompt_tokens = 100;
            r.completion_tokens = 10;
            r.total_tokens = 110;
            r.ok = true;
            r.http_status = 200;
            r.request_id = "req-A-" + std::to_string(i);
            rows.push_back(r);
        }
        for (int i = 0; i < 2; ++i) {
            jing::UsageLedgerRecord r;
            r.session_id = "";
            r.kind = "model";
            r.request_id = "req-empty-" + std::to_string(i);
            rows.push_back(r);
        }
        check(exec.record_usage_ledger(rows), "valid A ledger rows committed");

        const std::string db_path = std::string(dir) + "/jing.sqlite3";
        sqlite3 *raw = nullptr;
        check(sqlite3_open_v2(db_path.c_str(), &raw, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK,
              "open sqlite readonly");
        if (raw) {
            check(query_int(raw, "PRAGMA user_version") == 5, "schema user_version remains 5");
            check(query_int(raw, "SELECT COUNT(*) FROM events WHERE session_id = '" + sid_a +
                                 "' AND (text LIKE '%M1-A-%' OR title LIKE '%M1-A-%')") == 2,
                  "A has both M1-A events");
            check(query_int(raw, "SELECT COUNT(*) FROM events WHERE session_id = '" + sid_b + "'") == 0,
                  "B has ZERO leaked events");
            check(query_text(raw, "SELECT session_id FROM operations WHERE call_id='call-A1'") == sid_a,
                  "operation belongs to A");
            check(query_int(raw, "SELECT pid FROM operations WHERE call_id='call-A1'") == 4321,
                  "operation finished pid on A");
            check(query_int(raw, "SELECT COUNT(*) FROM operations WHERE session_id='" + sid_b + "'") == 0,
                  "B has zero operations");
            check(query_int(raw, "SELECT prompt_tokens FROM session_settings WHERE session_id='" + sid_a + "'") == 43210,
                  "A prompt_tokens set");
            check(query_int(raw, "SELECT COALESCE(prompt_tokens, 0) FROM session_settings WHERE session_id='" + sid_b + "'") != 43210,
                  "B prompt_tokens untouched");
            check(query_int(raw, "SELECT COUNT(*) FROM user_checkpoints WHERE session_id='" + sid_a + "'") == 1,
                  "checkpoint belongs to A");
            check(query_int(raw, "SELECT COUNT(*) FROM user_checkpoints WHERE session_id='" + sid_b + "'") == 0,
                  "B has zero checkpoints");
            check(query_int(raw, "SELECT COUNT(*) FROM usage_ledger WHERE session_id = ''") == 0,
                  "usage_ledger has ZERO empty-sid rows");
            check(query_int(raw, "SELECT COUNT(*) FROM usage_ledger WHERE request_id LIKE 'req-empty-%'") == 0,
                  "rejected empty-sid rows were NOT inserted");
            check(query_int(raw, "SELECT COUNT(*) FROM usage_ledger WHERE session_id='" + sid_a + "'") == 3,
                  "all 3 valid ledger rows landed on A");
            check(query_int(raw, "SELECT COUNT(*) FROM usage_ledger WHERE session_id='" + sid_b + "'") == 0,
                  "zero ledger rows leaked to current-view B");
            sqlite3_close(raw);
        }

        const auto stored_a = store.stored_history_for(sid_a).dump();
        const auto stored_b = store.stored_history_for(sid_b).dump();
        check(stored_a.find("M1-A-USER") != std::string::npos, "stored history for A contains A content");
        check(stored_b.find("M1-A-USER") == std::string::npos, "stored history for B untouched");
        check(store.current_id() == sid_b, "store view still on B (not flipped by exec facade writes)");
    }
    {
        std::ifstream in("examples/jing/session_store_facades.hpp");
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto a = text.find("class SessionExecutionStore");
        const auto b = text.find("class SessionViewStore");
        check(a != std::string::npos && b != std::string::npos && b > a, "facade header class blocks found");
        if (a != std::string::npos && b > a) {
            const std::string block = text.substr(a, b - a);
            check(block.find("current_id") == std::string::npos, "header block has no current_id string");
            check(block.find("switch_to") == std::string::npos, "header block has no switch_to");
        }
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::fprintf(stderr, "session_execution_facade_test failures=%d\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
