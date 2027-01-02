// R12 后端可重复压测与不变量 harness（供 release 定点 CTest、1h soak 与 ASan/TSan 压测使用）
// 子命令：
//   concurrent-store <root> <seconds> <threads>
//   multi-agent <root> <endpoint> <seconds> <threads>
//   child-writer <root> <tag>
//   verify-crash <root>
//   fuzz <seed> <iterations>
#include "agent.hpp"
#include <libliui/core/log.hpp>
#include "message_invariants.hpp"
#include "session_store.hpp"

#include <sqlite3.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

static std::atomic<int> g_failures{0};
static void check(bool ok, const std::string &msg) {
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "FAIL: %s\n", msg.c_str());
        std::fflush(stderr);
    }
}

using Clock = std::chrono::steady_clock;
static bool elapsed_s(Clock::time_point t0, double sec) {
    return std::chrono::duration<double>(Clock::now() - t0).count() >= sec;
}

static std::int64_t sql_int(const std::string &dbp, const std::string &sql) {
    sqlite3 *db = nullptr;
    std::int64_t out = -1;
    if (sqlite3_open_v2(dbp.c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK) {
        sqlite3_stmt *st = nullptr;
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK && st) {
            if (sqlite3_step(st) == SQLITE_ROW) out = sqlite3_column_int64(st, 0);
        }
        if (st) sqlite3_finalize(st);
    }
    if (db) sqlite3_close(db);
    return out;
}

static int run_concurrent_store(const std::string &root, double seconds, int nthreads) {
    libliui::log::configure_async_for_test(false, false, 50.0, 200); // 开限流压测令牌桶路径
    auto s = jing::SessionStore::open(root);
    if (!s.has_value()) { std::fprintf(stderr, "open store failed\n"); return 2; }
    if (!s->create_new()) return 2;

    std::atomic<bool> stop{false};
    std::vector<std::string> sids(static_cast<std::size_t>(nthreads));
    // 预先创建每线程专属 sid（切会话只在初始化串行阶段做）
    for (int t = 0; t < nthreads; ++t) {
        s->create_new();
        sids[static_cast<std::size_t>(t)] = s->current_id();
    }
    std::atomic<std::uint64_t> ops{0};
    std::vector<std::thread> ths;
    const auto t0 = Clock::now();
    for (int t = 0; t < nthreads; ++t) {
        ths.emplace_back([&, t] {
            const std::string sid = sids[static_cast<std::size_t>(t)];
            const std::string tag = "TID" + std::to_string(t) + "_SID" + sid;
            nlohmann::json hist = nlohmann::json::array();
            std::mt19937_64 rng(static_cast<std::uint64_t>(t) * 7919 + 17);
            int step = 0;
            while (!stop.load(std::memory_order_relaxed) && !elapsed_s(t0, seconds)) {
                ++step;
                s->append_to(sid, jing::Entry::Channel::system, jing::Entry::Kind::meta,
                             "load", tag + " ev=" + std::to_string(step), 0);
                hist.push_back({{"role", "user"}, {"content", tag + " q" + std::to_string(step)}});
                hist.push_back({{"role", "assistant"}, {"content", tag + " a" + std::to_string(step)}});
                if (step % 40 == 0 && hist.size() > 12) {
                    // 周期 compact barrier：保留后 6 条 + 摘要头
                    nlohmann::json nh = nlohmann::json::array();
                    nh.push_back({{"role", "system"}, {"content", "compact " + tag}});
                    for (std::size_t k = hist.size() - 6; k < hist.size(); ++k) nh.push_back(hist[k]);
                    hist = nh;
                }
                std::string err;
                (void)err;
                jing::UsageLedgerRecord r;
                r.session_id = sid;
                r.kind = "stress_store";
                r.provider = "local";
                r.model = "m";
                r.prompt_tokens = 10;
                r.completion_tokens = 5;
                r.total_tokens = 15;
                r.ok = true;
                r.http_status = 200;
                s->record_usage_ledger({r});
                s->save_history_snapshot_for(sid, hist, nullptr);
                if (rng() % 8 == 0) (void)s->sessions_snapshot();
                if (rng() % 16 == 0) {
                    libliui::log::ContextScope ctx(sid, "turn-" + std::to_string(step));
                    libliui::log::info_mod("stress.store", "step {} sid={}", step, sid);
                }
                ops.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    // 专门日志洪峰线程 + 对账线程并发
    std::thread log_th([&] {
        while (!stop.load(std::memory_order_relaxed) && !elapsed_s(t0, seconds)) {
            for (int i = 0; i < 50; ++i) {
                libliui::log::warn_mod("stress.log", "concurrent log burst {}", i);
            }
        }
    });
    for (auto &th : ths) th.join();
    stop.store(true);
    log_th.join();
    libliui::log::flush_async(5000);
    libliui::log::configure_async_for_test(false, false, 0.0, 0);

    const auto rec = s->reconcile_storage_integrity();
    check(rec.value("ok", false), "concurrent-store final reconcile_storage_integrity ok");
    check(rec["orphan_session_messages"].get<std::int64_t>() == 0, "concurrent-store zero orphan messages");
    const std::string dbp = s->database_path().string();
    check(sql_int(dbp, "PRAGMA integrity_check") != -1, "concurrent-store db readable");
    // 归属核验：每个线程写入的事件 text 含自己的 sid，且 session_id 列等于本 sid
    sqlite3 *db = nullptr;
    std::int64_t cross = 0;
    if (sqlite3_open_v2(dbp.c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK) {
        sqlite3_stmt *st = nullptr;
        sqlite3_prepare_v2(db, "SELECT session_id, text FROM events WHERE kind='meta' AND title='load'", -1, &st, nullptr);
        while (st && sqlite3_step(st) == SQLITE_ROW) {
            const std::string sid = reinterpret_cast<const char *>(sqlite3_column_text(st, 0));
            const std::string txt = reinterpret_cast<const char *>(sqlite3_column_text(st, 1));
            if (txt.find("SID" + sid + " ") == std::string::npos) ++cross;
        }
        if (st) sqlite3_finalize(st);
        sqlite3_close(db);
    }
    check(cross == 0, "concurrent-store zero cross-session writes (cross=" + std::to_string(cross) + ")");
    std::printf("concurrent-store done: ops=%llu cross_session=%lld integrity=%s\n",
                (unsigned long long)ops.load(), (long long)cross, rec.value("main_integrity", std::string{}).c_str());
    return g_failures.load() == 0 ? 0 : 1;
}

static int run_multi_agent(const std::string &root, const std::string &endpoint, double seconds, int nthreads) {
    libliui::log::configure_async_for_test(false, false, 30.0, 120);
    libliui::log::min_level.store(libliui::log::Level::info);
    auto s = jing::SessionStore::open(root);
    if (!s.has_value()) return 2;
    std::vector<std::string> sids(static_cast<std::size_t>(nthreads));
    for (int t = 0; t < nthreads; ++t) {
        s->create_new();
        sids[static_cast<std::size_t>(t)] = s->current_id();
    }
    std::atomic<std::uint64_t> turns_ok{0}, turns_fail{0}, compacts{0}, tool_turns{0};
    const auto t0 = Clock::now();
    std::vector<std::thread> ths;
    for (int t = 0; t < nthreads; ++t) {
        ths.emplace_back([&, t] {
            const std::string sid = sids[static_cast<std::size_t>(t)];
            const std::string nonce = "NONCESID" + std::to_string(t) + "Z";
            jing::AgentSettings st;
            st.endpoint = endpoint;
            st.api_key = "local-fake-key";
            st.model = "deepseek-flash";
            st.permission_mode = jing::PermissionMode::full_access;
            st.model_retry_limit = 2;
            st.model_retry_backoff_ms = 20;
            st.model_retry_max_backoff_ms = 80;
            st.context_byte_budget = 3600;
            st.compaction_enabled = true;
            st.compaction_keep_recent_bytes = 1200;
            st.record_usage = [&](const std::vector<jing::UsageLedgerRecord> &recs) -> bool {
                return s->record_usage_ledger(recs);
            };
            jing::Agent *ag_ptr = nullptr;
            jing::Agent ag(st,
                [st, &ag_ptr](const nlohmann::json &req) -> std::expected<nlohmann::json, std::string> {
                    jing::ModelRequestDiagnostics d;
                    auto r = jing::perform_openai_stream(st, req,
                        [](jing::ModelDeltaKind, std::string_view) {}, [] { return false; }, &d);
                    if (ag_ptr) ag_ptr->record_model_diagnostics(d);
                    return r;
                },
                [](std::string_view) { return true; },
                [](const jing::AgentEvent &) {});
            ag_ptr = &ag;
            nlohmann::json hist = nlohmann::json::array();
            int iter = 0;
            while (!elapsed_s(t0, seconds)) {
                ++iter;
                const bool want_shell = (iter % 4 == 1);
                const std::string prompt = nonce + " iter=" + std::to_string(iter) +
                    (want_shell ? " SHELL_JOB" : " plain question");
                nlohmann::json next = hist;
                next.push_back({{"role", "user"}, {"content", prompt}});
                // 合并当前 Agent 内持久历史一致性：直接用 Agent 自带 run_turn，再取 ag.history() 保存到 sid
                (void)next;
                const bool ok = ag.run_turn(prompt);
                if (ok) turns_ok.fetch_add(1); else turns_fail.fetch_add(1);
                if (want_shell) tool_turns.fetch_add(1);
                nlohmann::json ah = ag.history();
                s->save_history_snapshot_for(sid, ah, nullptr);
                // 随机触发手动 compact（模拟压缩压力）
                if (iter % 5 == 0) {
                    if (ag.compact_now()) compacts.fetch_add(1);
                    s->save_history_snapshot_for(sid, ag.history(), nullptr);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5 + (t % 7) * 3));
            }
            s->save_history_snapshot_for(sid, ag.history(), nullptr);
        });
    }
    for (auto &th : ths) th.join();
    libliui::log::flush_async(5000);
    libliui::log::configure_async_for_test(false, false, 0.0, 0);

    const auto rec = s->reconcile_storage_integrity();
    check(rec.value("ok", false), "multi-agent final reconcile_storage_integrity ok");

    // 零串会话硬核校验：会话 t 的 nonce 为 NONCESID<t>Z（彼此非子串），其它会话 nonce 绝不出现。
    std::vector<std::string> nonces;
    for (int t = 0; t < nthreads; ++t) {
        nonces.push_back("NONCESID" + std::to_string(t) + "Z");
    }
    std::int64_t cross_nonce = 0;
    std::int64_t bad_pairing = 0;
    std::int64_t total_msgs = 0;
    for (int t = 0; t < nthreads; ++t) {
        const std::string sid = sids[static_cast<std::size_t>(t)];
        const auto h = s->stored_history_for(sid);
        total_msgs += static_cast<std::int64_t>(h.size());
        if (!jing::has_valid_tool_pairing(h, nullptr)) ++bad_pairing;
        const std::string dump = h.dump();
        for (int o = 0; o < nthreads; ++o) {
            if (o == t) continue;
            if (dump.find(nonces[o]) != std::string::npos) ++cross_nonce;
        }
    }
    check(cross_nonce == 0, "multi-agent ZERO cross-session leakage across " + std::to_string(nthreads) + " sessions (violations=" + std::to_string(cross_nonce) + ")");
    check(bad_pairing == 0, "multi-agent all session histories satisfy tool pairing invariant");
    std::printf("multi-agent done: turns_ok=%llu turns_fail=%llu compacts=%llu tool_turns=%llu msgs=%lld cross_nonce=%lld bad_pairing=%lld\n",
                (unsigned long long)turns_ok.load(), (unsigned long long)turns_fail.load(),
                (unsigned long long)compacts.load(), (unsigned long long)tool_turns.load(),
                (long long)total_msgs, (long long)cross_nonce, (long long)bad_pairing);
    return g_failures.load() == 0 ? 0 : 1;
}

static int run_child_writer(const std::string &root, const std::string &tag) {
    auto s = jing::SessionStore::open(root);
    if (!s.has_value()) return 2;
    s->create_new();
    const std::string sid = s->current_id();
    std::printf("READY %s\n", sid.c_str());
    std::fflush(stdout);
    nlohmann::json hist = nlohmann::json::array();
    for (int i = 0; i < 2000000; ++i) {
        hist.push_back({{"role", "user"}, {"content", tag + " " + std::to_string(i)}});
        hist.push_back({{"role", "assistant"}, {"content", tag + " ans " + std::to_string(i)}});
        s->save_history_snapshot_for(sid, hist, nullptr);
        s->append_to(sid, jing::Entry::Channel::conversation, jing::Entry::Kind::assistant,
                     "t", tag + " ev " + std::to_string(i), 0);
        if (hist.size() > 2000) {
            nlohmann::json nh = nlohmann::json::array();
            nh.push_back({{"role", "system"}, {"content", "barrier " + tag}});
            for (std::size_t k = hist.size() - 100; k < hist.size(); ++k) nh.push_back(hist[k]);
            hist = nh;
        }
    }
    return 0;
}

static int run_verify_crash(const std::string &root) {
    auto s = jing::SessionStore::open(root);
    if (!s.has_value()) { std::printf("{\"ok\":false,\"error\":\"open failed\"}\n"); return 1; }
    const auto rec = s->reconcile_storage_integrity();
    bool pairing_ok = true;
    std::int64_t checked_sessions = 0;
    for (const auto &ss : s->sessions()) {
        ++checked_sessions;
        const auto h = s->stored_history_for(ss.id);
        if (!h.empty() && !jing::has_valid_tool_pairing(h, nullptr)) pairing_ok = false;
    }
    const bool ok = rec.value("ok", false) && pairing_ok;
    std::printf("{\"ok\":%s,\"pairing_ok\":%s,\"checked_sessions\":%lld,\"reconcile_ok\":%s}\n",
                ok ? "true" : "false", pairing_ok ? "true" : "false",
                (long long)checked_sessions, rec.value("ok", false) ? "true" : "false");
    return ok ? 0 : 1;
}

static int run_fuzz(std::uint64_t seed, int iterations) {
    std::mt19937_64 rng(seed);
    int bad_after_repair = 0;
    for (int it = 0; it < iterations; ++it) {
        nlohmann::json h = nlohmann::json::array();
        const int n = static_cast<int>(rng() % 40) + 1;
        std::vector<std::string> live_ids;
        for (int i = 0; i < n; ++i) {
            const int kind = static_cast<int>(rng() % 6);
            if (kind == 0) {
                h.push_back({{"role", "user"}, {"content", "用户消息 " + std::to_string(i) + " \xF0\x9F\x98\x80"}});
            } else if (kind == 1 || kind == 2) {
                nlohmann::json msg = {{"role", "assistant"}, {"content", "调用工具"}};
                nlohmann::json tcs = nlohmann::json::array();
                const int ntc = static_cast<int>(rng() % 4) + 1;
                for (int j = 0; j < ntc; ++j) {
                    // 50% 概率复用已有 id（跨 assistant 复用测试），50% 新 id
                    std::string id;
                    if (!live_ids.empty() && rng() % 2 == 0) {
                        id = live_ids[rng() % live_ids.size()];
                    } else {
                        id = "call_" + std::to_string(it) + "_" + std::to_string(i) + "_" + std::to_string(j);
                    }
                    live_ids.push_back(id);
                    tcs.push_back({{"id", id}, {"type", "function"}, {"function", {{"name", "shell"}, {"arguments", "{\"command\":\"ls\"}"}}}});
                }
                msg["tool_calls"] = tcs;
                h.push_back(msg);
            } else {
                // 随机孤儿 tool 或配对 tool
                std::string id = (!live_ids.empty() && rng() % 2 == 0)
                                     ? live_ids[rng() % live_ids.size()]
                                     : ("orphan_" + std::to_string(i));
                h.push_back({{"role", "tool"}, {"tool_call_id", id}, {"name", "shell"}, {"content", "result"}});
            }
        }
        (void)jing::repair_tool_pairing(h);
        std::string reason;
        if (!jing::has_valid_tool_pairing(h, &reason)) {
            ++bad_after_repair;
            if (bad_after_repair <= 3) {
                std::fprintf(stderr, "fuzz iter %d failed pairing after repair: %s\n", it, reason.c_str());
            }
        }
        // 再 repair 一次应幂等（二次修复不改变已合法消息条数）
        const std::size_t before_n = h.size();
        (void)jing::repair_tool_pairing(h);
        if (h.size() != before_n || !jing::has_valid_tool_pairing(h, nullptr)) ++bad_after_repair;
    }
    std::printf("fuzz done: seed=%llu iterations=%d bad_after_repair=%d\n",
                (unsigned long long)seed, iterations, bad_after_repair);
    return bad_after_repair == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
    libliui::log::min_level.store(libliui::log::Level::info);
    if (argc < 2) return 2;
    const std::string mode = argv[1];
    if (mode == "concurrent-store" && argc >= 5) {
        return run_concurrent_store(argv[2], std::atof(argv[3]), std::atoi(argv[4]));
    }
    if (mode == "multi-agent" && argc >= 6) {
        return run_multi_agent(argv[2], argv[3], std::atof(argv[4]), std::atoi(argv[5]));
    }
    if (mode == "child-writer" && argc >= 4) {
        return run_child_writer(argv[2], argv[3]);
    }
    if (mode == "verify-crash" && argc >= 3) {
        return run_verify_crash(argv[2]);
    }
    if (mode == "fuzz" && argc >= 4) {
        return run_fuzz(std::strtoull(argv[2], nullptr, 10), std::atoi(argv[3]));
    }
    std::fprintf(stderr, "unknown mode %s\n", mode.c_str());
    return 2;
}
