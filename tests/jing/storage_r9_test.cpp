// R9 存储事件溯源增量历史、artifact_refs 宽限 GC 与单写者专项验收（jing.storage_r9）。
#include "session_store.hpp"
#include "message_invariants.hpp"

#include <sqlite3.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

static int failures = 0;
static void check(bool ok, const std::string &msg) {
    if (!ok) {
        std::cerr << "FAIL: " << msg << "\n";
        ++failures;
    } else {
        std::cout << "ok: " << msg << "\n";
    }
}

static nlohmann::json umsg(const std::string &t) {
    return nlohmann::json{{"role", "user"}, {"content", t}};
}

static long long sql_scalar_int(const std::string &dbp, const std::string &sql) {
    sqlite3 *db = nullptr;
    long long out = -1;
    if (sqlite3_open_v2(dbp.c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK) {
        sqlite3_stmt *st = nullptr;
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK) {
            if (sqlite3_step(st) == SQLITE_ROW) out = sqlite3_column_int64(st, 0);
        }
        if (st) sqlite3_finalize(st);
    }
    if (db) sqlite3_close(db);
    return out;
}

int main() {
    const auto root = std::filesystem::temp_directory_path() /
                      ("jing-storage-r9-" + std::to_string(::getpid()));
    std::error_code ec;
    std::filesystem::remove_all(root, ec);

    // ========== 1. 增量 append-only 与 compact/截断屏障、重启逐条一致 ==========
    const std::string hdir = (root / "hist").string();
    {
        auto s = jing::SessionStore::open(hdir);
        check(s.has_value(), "open R9 store");
        check(s->create_new(), "create first session");
        const std::string dbp = hdir + "/jing.sqlite3";
        const std::string sid = s->current_id();


        std::vector<nlohmann::json> h1;
        for (int i = 0; i < 6; ++i) {
            h1.push_back(umsg("user-" + std::to_string(i)));
            h1.push_back(nlohmann::json{
                {"role", "assistant"},
                {"content", "reply-" + std::to_string(i)},
                {"tool_calls", nlohmann::json::array({{
                    {"id", "tc-" + std::to_string(i)}, {"type", "function"},
                    {"function", {{"name", "shell"}, {"arguments", "{}"}}}}})}});
            h1.push_back(nlohmann::json{
                {"role", "tool"}, {"tool_call_id", "tc-" + std::to_string(i)},
                {"content", "out-" + std::to_string(i)}});
        }
        nlohmann::json ha = nlohmann::json(h1);
        s->set_agent_history(ha);
        check(s->save_agent_history(), "first incremental save");
        check(s->current_history_version(sid) == 1, "first save version=1");
        const long long rows1 = sql_scalar_int(dbp, "SELECT count(*) FROM session_messages WHERE is_barrier=0");
        check(rows1 == static_cast<long long>(ha.size()),
              "first save inserts exactly one session_messages row per message");
        check(sql_scalar_int(dbp, "SELECT count(*) FROM history_snapshots") == 0,
              "pure initial append needs no full-blob snapshot");

        // 记录首批 rowid 与 msg_id 证明 append-only 不重写旧行
        sqlite3 *raw = nullptr;
        sqlite3_open_v2(dbp.c_str(), &raw, SQLITE_OPEN_READONLY, nullptr);
        std::vector<std::string> first_ids;
        {
            sqlite3_stmt *st = nullptr;
            sqlite3_prepare_v2(raw, "SELECT msg_id FROM session_messages WHERE is_barrier=0 ORDER BY msg_seq", -1, &st, nullptr);
            while (sqlite3_step(st) == SQLITE_ROW) {
                first_ids.push_back(reinterpret_cast<const char *>(sqlite3_column_text(st, 0)));
            }
            sqlite3_finalize(st);
        }

        // 纯追加 2 条消息
        ha.push_back(umsg("user-append-1"));
        ha.push_back(nlohmann::json{{"role", "assistant"}, {"content", "reply-append-1"}});
        s->set_agent_history(ha);
        check(s->save_agent_history(), "second pure append save");
        const long long rows2 = sql_scalar_int(dbp, "SELECT count(*) FROM session_messages WHERE is_barrier=0");
        check(rows2 == rows1 + 2, "pure append adds ONLY 2 new rows (no full rewrite)");
        check(sql_scalar_int(dbp, "SELECT count(*) FROM session_messages WHERE content_json='[]'") == 0, "no placeholder message rows");
        std::vector<std::string> ids_after;
        {
            sqlite3_stmt *st = nullptr;
            sqlite3_prepare_v2(raw, "SELECT msg_id FROM session_messages WHERE is_barrier=0 ORDER BY msg_seq LIMIT 18", -1, &st, nullptr);
            while (sqlite3_step(st) == SQLITE_ROW) {
                ids_after.push_back(reinterpret_cast<const char *>(sqlite3_column_text(st, 0)));
            }
            sqlite3_finalize(st);
        }
        sqlite3_close(raw);
        check(ids_after == first_ids, "existing messages msg_id unchanged (append-only log)");

        // 重启后读取逐条一致
        {
            auto s2 = jing::SessionStore::open(hdir);
            check(s2.has_value() && s2->switch_to(sid), "reopen after pure append and switch");
            check(s2->agent_history() == ha, "reopen after pure append matches history item-by-item");
        }

        // 模拟 compact 屏障（摘要替换前缀 + 尾部 tool content 原地瘦身改写）
        nlohmann::json compacted = nlohmann::json::array({
            {{"role", "system"}, {"content", "【较早对话摘要】已压缩 12 条消息"}},
        });
        for (std::size_t i = 12; i < ha.size(); ++i) {
            nlohmann::json m = ha[i];
            if (m.value("role", "") == "tool") m["content"] = "[早期工具结果已折叠]";
            compacted.push_back(m);
        }
        s->set_agent_history(compacted);
        check(s->save_agent_history(), "save compacted history");
        check(sql_scalar_int(dbp, "SELECT count(*) FROM history_snapshots WHERE kind='compact'") >= 1,
              "compact creates history_snapshots barrier row");
        check(sql_scalar_int(dbp, "SELECT count(*) FROM session_messages WHERE is_barrier=1") >= 1,
              "compact creates is_barrier=1 marker row in session_messages");

        // compact 后再纯追加几轮并重启
        nlohmann::json after_compact = compacted;
        for (int i = 0; i < 3; ++i) {
            after_compact.push_back(umsg("post-compact-user-" + std::to_string(i)));
            after_compact.push_back(nlohmann::json{{"role", "assistant"}, {"content", "post-compact-ans-" + std::to_string(i)}});
        }
        s->set_agent_history(after_compact);
        check(s->save_agent_history(), "save incremental messages after compact barrier");
        {
            auto s3 = jing::SessionStore::open(hdir);
            check(s3.has_value() && s3->switch_to(sid), "reopen after compact + append");
            check(s3->agent_history() == after_compact,
                  "compact barrier + incremental replay matches compacted history item-by-item");
            // 再截断回前 2 条（截断屏障）
            nlohmann::json trunc_h = nlohmann::json::array({after_compact[0], after_compact[1]});
            s3->set_agent_history(trunc_h);
            check(s3->save_agent_history(), "save truncated history");
            auto s4 = jing::SessionStore::open(hdir);
            check(s4.has_value() && s4->switch_to(sid) && s4->agent_history() == trunc_h,
                  "truncate barrier + reopen matches truncated history item-by-item");
        }
    }

    // ========== 2. 真 SIGKILL 崩溃恢复满足配对不变式与已提交数据完整 ==========
    {
        const std::string kdir = (root / "kill9").string();
        std::string kill_sid;
        {
            auto s = jing::SessionStore::open(kdir);
            check(s.has_value() && s->create_new(), "open kill9 store and create");
            kill_sid = s->current_id();
        }
        // 先正常提交一批完整配对历史
        const std::string sid = kill_sid;
        nlohmann::json base_h = nlohmann::json::array({umsg("committed-before-kill")});
        {
            auto s = jing::SessionStore::open(kdir);
            check(s->switch_to(sid), "switch to pre-kill session");
            s->set_agent_history(base_h);
            check(s->save_agent_history(), "save pre-kill baseline");
        }
        // fork 子进程：模拟异常写入一条未配对的 assistant(tool_calls) 到日志后直接 SIGKILL（不 close SQLite）
        pid_t pid = ::fork();
        if (pid == 0) {
            // 用原生 sqlite3 连接写 WAL 模拟崩溃半途孤儿 tool_calls（绕过 save 的 repair）
            sqlite3 *db = nullptr;
            sqlite3_open_v2((kdir + "/jing.sqlite3").c_str(), &db, SQLITE_OPEN_READWRITE, nullptr);
            sqlite3_busy_timeout(db, 5000);
            sqlite3_exec(db, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr);
            long long next_seq = 1;
            { sqlite3_stmt *sq = nullptr; sqlite3_prepare_v2(db, "SELECT COALESCE(MAX(msg_seq),0)+1 FROM session_messages WHERE session_id=?", -1, &sq, nullptr); sqlite3_bind_text(sq, 1, sid.c_str(), -1, SQLITE_TRANSIENT); if (sqlite3_step(sq) == SQLITE_ROW) next_seq = sqlite3_column_int64(sq, 0); sqlite3_finalize(sq); }
            char *errm = nullptr;
            const std::string msg_j = R"({"role":"assistant","content":"","tool_calls":[{"id":"orphan-tc-1","type":"function","function":{"name":"shell","arguments":"{\"command\":\"ls\"}"}}]})";
            const std::string ins = "INSERT INTO session_messages(session_id,msg_seq,msg_id,role,content_json,is_barrier,barrier_kind,created_at) VALUES('" +
                                    sid + "'," + std::to_string(next_seq) + ",'orphanmsg1','assistant','" + msg_j + "',0,'',12345)";
            sqlite3_exec(db, ins.c_str(), nullptr, nullptr, &errm);
            sqlite3_exec(db, ("UPDATE session_state SET head_msg_seq=" + std::to_string(next_seq) + " WHERE session_id='" + sid + "'").c_str(), nullptr, nullptr, nullptr);
            sqlite3_exec(db, "COMMIT;", nullptr, nullptr, &errm);
            // 立即 SIGKILL 自杀，不走任何析构/close
            ::kill(::getpid(), SIGKILL);
            _exit(99);
        }
        int status = 0;
        ::waitpid(pid, &status, 0);
        check(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL, "child died by real SIGKILL");
        {
            auto s = jing::SessionStore::open(kdir);
            check(s.has_value() && s->switch_to(sid), "reopen after SIGKILL");
            const auto h = s->agent_history();
            check(h.size() == base_h.size() + 2 && h[0] == base_h[0], "committed pre-kill rows survived SIGKILL, orphan assistant replayed and paired with placeholder tool");
            std::string reason;
            check(jing::has_valid_tool_pairing(h, &reason),
                  "after SIGKILL recovered history satisfies tool pairing invariant (repair): " + reason);
        }
    }

    // ========== 3. artifact_refs 引用登记、history 引用图片永不误删、宽限 GC 回收孤儿 ==========
    {
        const std::string adir = (root / "art").string();
        auto s = jing::SessionStore::open(adir);
        check(s.has_value() && s->create_new(), "open artifact store and create");
        const std::string png_a(64, '\x89');
        const std::string png_b(64, 'B');
        const std::string png_c(64, 'C');
        auto a0 = s->put_artifact(png_a, "image/png");
        auto a1 = s->put_artifact(png_b, "image/png");
        auto a2 = s->put_artifact(png_c, "image/png");
        check(a0 && a1 && a2, "put 3 image artifacts");
        // a0 被 history media 引用（存于 session_messages，不在 events.artifact_id 列！）
        nlohmann::json h = nlohmann::json::array({
            nlohmann::json{{"role", "user"}, {"content", "看图"},
                           {"media", nlohmann::json::array({{{"type", "image"}, {"artifact_id", a0->id}}})}},
            umsg("结果含 artifact_id: " + a1->id + " 引用"),
        });
        s->set_agent_history(h);
        check(s->save_agent_history(), "save history containing image artifact refs");
        check(sql_scalar_int(adir + "/jing.sqlite3",
                             "SELECT count(*) FROM artifact_refs WHERE artifact_id='" + a0->id + "'") >= 1,
              "artifact_refs registered in same transaction for history media");
        check(sql_scalar_int(adir + "/jing.sqlite3",
                             "SELECT count(*) FROM artifact_refs WHERE artifact_id='" + a1->id + "'") >= 1,
              "artifact_refs registered for inline artifact_id text reference");

        // a1 另建孤儿 artifact a2 完全无引用；宽限期未到的新孤儿 a_new 测试宽限期保护
        auto a_new = s->put_artifact(std::string(64, 'N'), "image/png");
        // 直接把 a0/a1/a2 的 created_at 改老模拟已超宽限期
        {
            sqlite3 *wdb = nullptr;
            // 用 store 内部连接之外不能在持锁时外部写锁冲突，这里未开事务直接短写可成功
            sqlite3_open_v2((adir + "/jing.sqlite3").c_str(), &wdb, SQLITE_OPEN_READWRITE, nullptr);
            sqlite3_busy_timeout(wdb, 5000);
            const std::string upd = "UPDATE artifacts SET created_at = 1 WHERE id IN ('" + a0->id + "','" + a1->id + "','" + a2->id + "')";
            sqlite3_exec(wdb, upd.c_str(), nullptr, nullptr, nullptr);
            sqlite3_close(wdb);
        }
        // a0/a1 被 history 引用保护绝不能删；a2 无引用且超宽限应被 GC 回收；a_new 在宽限期内不删
        check(!s->delete_artifact(a0->id), "delete_artifact rejects history-media referenced image (old hole closed)");
        check(!s->delete_artifact(a1->id), "delete_artifact rejects text-referenced image");
        const std::size_t gc1 = s->gc_unreferenced_artifacts(3600000);
        check(gc1 == 1, "grace GC collects only the 1 unreferenced expired artifact");
        check(s->read_artifact(a0->id, 0, 1024).has_value() && s->read_artifact(a1->id, 0, 1024).has_value(),
              "history-referenced images NEVER deleted by GC");
        check(!s->artifact_info(a2->id).has_value(), "unreferenced expired orphan GC'd from artifacts table");
        check(s->artifact_info(a_new->id).has_value(), "fresh orphan inside grace period NOT GC'd");

        // 删除该会话后 artifact_refs 中本 session 的引用释放，宽限后旧图可被回收
        // 先建另一个会话引用 a1（验证多会话共享引用互不影响）
        const std::string other_sid = s->create_new() ? s->current_id() : "";
        s->set_agent_history(nlohmann::json::array({nlohmann::json{
            {"role", "user"}, {"content", "also ref"},
            {"media", nlohmann::json::array({{{"type", "image"}, {"artifact_id", a1->id}}})}}}));
        s->save_agent_history();
        // 切回原会话并删除原会话树
        // create_new 切换了当前会话，原 sid 可通过 sessions 列表找
        std::string first_sid;
        for (const auto &sm : s->sessions()) {
            if (sm.id != other_sid) { first_sid = sm.id; break; }
        }
        std::size_t deleted_n = 0;
        check(s->switch_to(other_sid), "switch to remaining referencing session");
        check(s->delete_session_tree(first_sid, &deleted_n) && deleted_n == 1,
              "delete_session_tree removes non-current session");
        check(sql_scalar_int(adir + "/jing.sqlite3",
                             "SELECT count(*) FROM session_messages WHERE session_id='" + first_sid + "'") == 0,
              "delete_session_tree cleans session_messages rows");
        (void)s->gc_unreferenced_artifacts(0);
        check(!s->artifact_info(a0->id).has_value(),
              "blob a0 collected once its only referencing session is deleted");
        check(s->read_artifact(a1->id, 0, 64).has_value(),
              "shared image a1 survives because another session still references it");
    }

    // ========== 4. 跨进程单写者 flock 拒绝第二进程直写 ==========
    {
        const std::string sdir = (root / "singlew").string();
        auto owner = jing::SessionStore::open(sdir);
        check(owner.has_value() && owner->create_new(), "owner process opens state root and creates session");
        int pipefd[2];
        ::pipe(pipefd);
        pid_t pid = ::fork();
        if (pid == 0) {
            ::close(pipefd[0]);
            auto second = jing::SessionStore::open(sdir);
            int ok_rejected = 0;
            if (!second && second.error().find("single writer lock held") != std::string::npos) {
                ok_rejected = 42; // 正确拒绝
            }
            const char b = static_cast<char>(ok_rejected);
            (void)!::write(pipefd[1], &b, 1);
            ::close(pipefd[1]);
            _exit(ok_rejected == 42 ? 42 : 1);
        }
        ::close(pipefd[1]);
        char code_b = 0;
        (void)!::read(pipefd[0], &code_b, 1);
        ::close(pipefd[0]);
        int st = 0;
        ::waitpid(pid, &st, 0);
        check(WIFEXITED(st) && WEXITSTATUS(st) == 42 && code_b == 42,
              "second PROCESS SessionStore::open rejected by cross-process writer flock (cannot write SQLite directly)");
        // owner 继续正常写入证明锁仍在 owner 手中
        owner->set_agent_history(nlohmann::json::array({umsg("owner-still-writes")}));
        check(owner->save_agent_history(), "owner continues writing after rejected second process");
    }

    std::filesystem::remove_all(root, ec);
    if (failures == 0) {
        std::cout << "R9 STORAGE ALL TESTS PASSED\n";
        return 0;
    }
    std::cerr << "R9 STORAGE FAILURES=" << failures << "\n";
    return 1;
}
