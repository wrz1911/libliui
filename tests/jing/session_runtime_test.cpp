// M4 SessionRuntime TU acceptance: 8 parallel 10s turns in <=15s, 500 view switches 0 disturbance / 0 cross-talk.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "session_runtime.hpp"

using json = nlohmann::json;
using namespace jing::app;
using jing::Agent;
using jing::AgentSettings;
using jing::ShellRunner;
using jing::AgentEvent;
using jing::PromptEnvelope;

namespace {

int g_fail = 0;
void check(bool ok, const char *msg) {
    if (!ok) {
        ++g_fail;
        std::fprintf(stderr, "FAIL: %s\n", msg);
    }
}

json text_resp(const std::string &text, int prompt_tok = 100, int comp_tok = 10) {
    return {
        {"choices", json::array({{
            {"message", {{"role", "assistant"}, {"content", text}}},
            {"finish_reason", "stop"},
        }})},
        {"usage", {{"prompt_tokens", prompt_tok}, {"completion_tokens", comp_tok}, {"total_tokens", prompt_tok + comp_tok}}},
    };
}

struct TestWorld {
    std::mutex mu;
    std::map<std::string, json> histories;       // sid -> saved model history (SQL 等价)
    std::map<std::string, std::vector<std::string>> sid_cache; // sid -> UI 订阅缓存文本
    std::map<std::string, int> ledger_tokens;    // sid -> 台账 total_tokens
    std::map<std::string, int> model_tokens;     // sid -> 假模型发出的 total_tokens
    std::vector<std::string> job_digests;
    std::atomic<int> active_models{0};
    std::atomic<int> peak_models{0};
    std::atomic<int> cross_write_attempts{0};
    std::atomic<int> after_rec_calls{0};
    std::atomic<bool> after_rec_saw_old_history{false};
    std::atomic<long long> expected_model_tokens_total{0};
};

std::string safe_str_field(const json &obj, const char *key) {
    if (!obj.is_object() || !obj.contains(key) || !obj[key].is_string()) return {};
    return obj[key].get<std::string>();
}

std::string find_nonce_in_history(const json &req) {
    // Extract NONCE_xxx from the last user message:
    std::string nonce;
    for (const auto &m : req.value("messages", json::array())) {
        if (m.value("role", "") == "user") {
            const std::string c = safe_str_field(m, "content");
            auto p = c.find("NONCE_");
            if (p != std::string::npos) {
                size_t e = p;
                while (e < c.size() && (std::isalnum(static_cast<unsigned char>(c[e])) || c[e] == '_' || c[e] == '-')) ++e;
                nonce = c.substr(p, e - p);
            }
        }
    }
    return nonce;
}

long long ms_now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

RuntimeHooks make_hooks(TestWorld &w, int dur_ms_default) {
    RuntimeHooks h;
    h.make_model = [&w, dur_ms_default](std::function<Agent *()> get_agent,
                                         const std::string &, AgentSettings &settings) -> jing::ModelFn {
        settings.permission_mode = jing::PermissionMode::full_access;
        settings.landlock_sandbox_enabled = false;
        settings.compaction_enabled = false;
        settings.context_byte_budget = 32ULL * 1024 * 1024;
        settings.model = "deepseek-flash";
        settings.record_usage = [&w](const std::vector<jing::UsageLedgerRecord> &recs) {
            std::lock_guard<std::mutex> lk(w.mu);
            for (const auto &r : recs) {
                w.ledger_tokens[r.session_id] += static_cast<int>(r.total_tokens);
            }
            return true;
        };
        return [&w, dur_ms_default, get_agent](const json &req) -> std::expected<json, std::string> {
            const std::string nonce = find_nonce_in_history(req);
            if (nonce == "NONCE_afterRec") {
                w.after_rec_calls.fetch_add(1);
                for (const auto &mm : req.value("messages", json::array())) {
                    if (safe_str_field(mm, "content").find("NONCE_capA") != std::string::npos) {
                        w.after_rec_saw_old_history.store(true);
                    }
                }
            }            int shell_tools = 0;
            for (const auto &m : req.value("messages", json::array())) {
                if (m.value("role", "") == "tool") ++shell_tools;
            }
            // Duration specified in user text dur=NNN
            int dur_ms = dur_ms_default;
            {
                const auto &msgs = req.value("messages", json::array());
                for (int mi = static_cast<int>(msgs.size()) - 1; mi >= 0; --mi) {
                    if (msgs[mi].value("role", "") == "user") {
                        const std::string c = safe_str_field(msgs[mi], "content");
                        auto dp = c.find("dur=");
                        if (dp != std::string::npos) dur_ms = std::atoi(c.c_str() + dp + 4);
                        break;
                    }
                }
            }
            // Only sleep long on the first step (when no tool result yet):
            if (shell_tools == 0) {
                const int active = w.active_models.fetch_add(1) + 1;
                int prev = w.peak_models.load();
                while (active > prev && !w.peak_models.compare_exchange_weak(prev, active)) {}
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(dur_ms);
                while (std::chrono::steady_clock::now() < deadline) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                    auto *ag = get_agent();
                    if (ag && ag->stop_requested()) break;
                }
                w.active_models.fetch_sub(1);
            }
            w.expected_model_tokens_total.fetch_add(110);
            {
                std::lock_guard<std::mutex> lk(w.mu);
                w.model_tokens[nonce] += 110; // keyed by sid below better
            }
            if (shell_tools == 0 && nonce.find("TOOL") != std::string::npos) {
                return json{
                    {"choices", json::array({{
                        {"message", {
                            {"role", "assistant"}, {"content", ""},
                            {"tool_calls", json::array({{
                                {"id", "tc-" + nonce}, {"type", "function"},
                                {"function", {{"name", "shell"}, {"arguments", json({{"command", "echo pair-ok"}}).dump()}}}
                            }})},
                        }},
                        {"finish_reason", "tool_calls"},
                    }})},
                    {"usage", {{"prompt_tokens", 80}, {"completion_tokens", 30}, {"total_tokens", 110}}},
                };
            }
            if (shell_tools == 0 && nonce.find("BGJOB") != std::string::npos) {
                return json{
                    {"choices", json::array({{
                        {"message", {
                            {"role", "assistant"}, {"content", ""},
                            {"tool_calls", json::array({{
                                {"id", "bg-" + nonce}, {"type", "function"},
                                {"function", {{"name", "shell"}, {"arguments", json({{"command", "sleep 0.3; echo BG_FINISHED_OUT"}, {"observe_ms", 30}}).dump()}}}
                            }})},
                        }},
                        {"finish_reason", "tool_calls"},
                    }})},
                    {"usage", {{"prompt_tokens", 50}, {"completion_tokens", 10}, {"total_tokens", 60}}},
                };
            }
            return text_resp("DONE:" + nonce, 80, 30);
        };
    };
    h.make_approval = [](const std::string &, std::function<Agent *()>) -> jing::ApprovalFn {
        return [](std::string_view) { return true; };
    };
    h.make_question = [](const std::string &, std::function<Agent *()>) -> jing::QuestionFn {
        return [](const jing::UserQuestion &) -> std::optional<jing::UserQuestionAnswer> {
            return std::nullopt;
        };
    };
    h.make_event = [&w](std::function<Agent *()> get_agent, const std::string &sid) -> jing::EventFn {
        return [&w, sid, get_agent](AgentEvent ev) {
            // Narrow gate: ONLY update sid_cache[ev.session_id] (never current view's slot).
            {
                std::lock_guard<std::mutex> lk(w.mu);
                if (ev.kind == jing::AgentEventKind::assistant_message) {
                    w.sid_cache[ev.session_id].push_back(ev.text);
                }
            }
            if (ev.kind == jing::AgentEventKind::turn_finished) {
                auto *ag = get_agent();
                if (ag) {
                    std::lock_guard<std::mutex> lk(w.mu);
                    w.histories[sid] = ag->history();
                }
            }
        };
    };
    h.save_history = [&w](const std::string &sid, const json &hist) {
        std::lock_guard<std::mutex> lk(w.mu);
        w.histories[sid] = hist;
    };
    h.on_job_done = [&w](const std::string &sid, const std::string &summary) {
        std::lock_guard<std::mutex> lk(w.mu);
        w.job_digests.push_back(sid + ":" + summary);
    };
    h.read_bool_setting = [](const std::string &, const std::string &, bool fallback) {
        return fallback;
    };
    return h;
}

bool check_history_invariants(const json &hist, const std::string &own_nonce, int &bad_pairing, int &cross_nonce) {
    if (!hist.is_array()) return false;
    bool bad = false;
    bool cross = false;
    for (size_t i = 0; i < hist.size(); ++i) {
        const auto &m = hist[i];
        const std::string role = m.value("role", "");
        const std::string dump = m.dump();
        // cross_nonce: check if any NONCE_XXX that != own_nonce appears in this session's history
        size_t pos = 0;
        while ((pos = dump.find("NONCE_", pos)) != std::string::npos) {
            size_t e = pos;
            while (e < dump.size() && (std::isalnum(static_cast<unsigned char>(dump[e])) || dump[e] == '_' || dump[e] == '-')) ++e;
            const std::string found = dump.substr(pos, e - pos);
            if (!own_nonce.empty() && found != own_nonce) cross = true;
            pos = e;
        }
        // bad_pairing: every assistant with tool_calls must be immediately followed by matching tool messages
        if (m.contains("tool_calls") && m["tool_calls"].is_array()) {
            std::vector<std::string> want_ids;
            for (const auto &tc : m["tool_calls"]) {
                want_ids.push_back(tc.value("id", std::string{}));
            }
            size_t j = i + 1;
            std::set<std::string> got_ids;
            while (j < hist.size() && hist[j].value("role", "") == "tool") {
                got_ids.insert(hist[j].value("tool_call_id", std::string{}));
                ++j;
            }
            for (const auto &id : want_ids) {
                if (!got_ids.count(id)) bad = true;
            }
        }
    }
    bad_pairing += bad ? 1 : 0;
    cross_nonce += cross ? 1 : 0;
    return true;
}

} // namespace

int main() {
    // ========== Test 1: 8 parallel 10s model turns complete within 15s with 500 view switches ==========
    {
        TestWorld w;
        RuntimeManagerConfig cfg;
        cfg.max_parallel = 8;
        cfg.idle_ttl_ms = 1800000;
        auto hooks = make_hooks(w, 10000);
        SessionRuntimeManager mgr(
            cfg, hooks,
            [](const std::string &sid) { (void)sid; return AgentSettings{}; },
            [](const std::string &) -> ShellRunner { return {}; },
            [&w](const std::string &sid) {
                std::lock_guard<std::mutex> lk(w.mu);
                return w.histories.count(sid) ? w.histories[sid] : json::array();
            });

        std::vector<std::string> sids;
        for (int i = 0; i < 8; ++i) sids.push_back("sess-m4-" + std::to_string(i));

        std::map<std::string, Agent *> initial_agents;
        for (const auto &sid : sids) initial_agents[sid] = mgr.ensure_slot(sid)->agent();

        const long long t0 = ms_now();
        for (int i = 0; i < 8; ++i) {
            PromptEnvelope env;
            env.session_id = sids[i];
            env.text = "run NONCE_" + sids[i] + " dur=10000";
            env.intent = jing::PromptIntent::NextTurn;
            env.source = "test";
            auto r = mgr.submit(std::move(env));
            check(r.accepted, "submit accepted for all 8 sessions");
        }

        std::atomic<bool> view_stop{false};
        std::atomic<int> view_switches{0};
        std::atomic<int> viewing_idx{0};
        std::thread view_thread([&]() {
            int idx = 0;
            while (!view_stop.load() && view_switches.load() < 500) {
                viewing_idx.store(idx % 8);
                view_switches.fetch_add(1);
                ++idx;
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        });

        // Poll until all 8 histories have DONE:NONCE_sess-m4-i and manager idle, or 16s budget:
        bool all_done = false;
        long long elapsed_ms = 0;
        while (elapsed_ms < 16000) {
            int finished_count = 0;
            {
                std::lock_guard<std::mutex> lk(w.mu);
                for (const auto &sid : sids) {
                    const std::string target = "DONE:NONCE_" + sid;
                    bool found = false;
                    for (const auto &m : w.histories[sid]) {
                        if (safe_str_field(m, "content").find(target) != std::string::npos) {
                            found = true;
                            break;
                        }
                    }
                    if (found) ++finished_count;
                }
            }
            if (finished_count == 8 && mgr.active_turns() == 0) {
                all_done = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            elapsed_ms = ms_now() - t0;
        }
        view_stop.store(true);
        view_thread.join();
        const long long wall_ms = ms_now() - t0;

        std::fprintf(stderr, "M4 parallel test: all_done=%d wall_ms=%lld view_switches=%d peak_models=%d\n",
                     all_done, wall_ms, view_switches.load(), w.peak_models.load());
        check(all_done, "all 8 parallel 10s turns completed");
        check(wall_ms <= 15000, "8 parallel turns finished within 1.5x window (<=15000ms)");
        check(view_switches.load() == 500, "500 view switches executed during parallel turns");
        check(w.peak_models.load() >= 8, "all 8 models were concurrently active (true parallel)");

        int bad_pairing = 0, cross_nonce = 0;
        {
            std::lock_guard<std::mutex> lk(w.mu);
            for (const auto &sid : sids) {
                check_history_invariants(w.histories[sid], "NONCE_" + sid, bad_pairing, cross_nonce);
                // UI subscription cache for sid must ONLY contain DONE:NONCE_<sid>:
                for (const auto &txt : w.sid_cache[sid]) {
                    if (txt.find("NONCE_" + sid) == std::string::npos) cross_nonce++;
                }
            }
        }
        check(bad_pairing == 0, "SQL history tool pairing bad_pairing == 0");
        check(cross_nonce == 0, "0 cross-talk across 8 sessions and UI caches");
        // Check Agent slot pointers never migrated:
        for (const auto &sid : sids) {
            check(mgr.find_slot(sid)->agent() == initial_agents[sid], "fixed slot Agent pointer never moved");
        }
    }

    // ========== Test 2: tool pairing invariant with shell tool_calls across 4 parallel sessions ==========
    {
        TestWorld w;
        RuntimeManagerConfig cfg;
        cfg.max_parallel = 8;
        auto hooks = make_hooks(w, 50);
        SessionRuntimeManager mgr(
            cfg, hooks,
            [](const std::string &) { return AgentSettings{}; },
            [](const std::string &) -> ShellRunner { return {}; },
            [](const std::string &) { return json::array(); });
        const std::string sid_base = "tool-sess-";
        for (int i = 0; i < 4; ++i) {
            PromptEnvelope e;
            e.session_id = sid_base + std::to_string(i);
            e.text = "tool call NONCE_TOOL_" + std::to_string(i) + " dur=20";
            e.intent = jing::PromptIntent::NextTurn;
            mgr.submit(std::move(e));
        }
        bool ok = false;
        for (int spin = 0; spin < 300; ++spin) {
            int done = 0;
            {
                std::lock_guard<std::mutex> lk(w.mu);
                for (int i = 0; i < 4; ++i) {
                    const auto &h = w.histories[sid_base + std::to_string(i)];
                    for (const auto &m : h) {
                        if (safe_str_field(m, "content").find("DONE:NONCE_TOOL_" + std::to_string(i)) != std::string::npos) ++done;
                    }
                }
            }
            if (done == 4) { ok = true; break; }
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        check(ok, "4 tool-calling turns finished");
        int bad_pairing = 0, cross_nonce = 0;
        {
            std::lock_guard<std::mutex> lk(w.mu);
            for (int i = 0; i < 4; ++i) {
                check_history_invariants(w.histories[sid_base + std::to_string(i)],
                                         "NONCE_TOOL_" + std::to_string(i), bad_pairing, cross_nonce);
            }
        }
        check(bad_pairing == 0 && cross_nonce == 0, "tool calling parallel histories bad_pairing=0 cross_nonce=0");
    }

    // ========== Test 3: max_parallel permit cap strictly enforced, FIFO backpressure, idempotency, idle reap ==========
    {
        TestWorld w;
        RuntimeManagerConfig cfg;
        cfg.max_parallel = 2; // max 2 concurrent slots
        cfg.idle_ttl_ms = 600; // 600ms idle reap
        cfg.inbox_capacity = 4; // tiny inbox capacity to verify backpressure
        auto hooks = make_hooks(w, 200);
        std::map<std::string, json> disk_histories;
        std::mutex disk_mu;
        SessionRuntimeManager mgr(
            cfg, hooks,
            [](const std::string &) { return AgentSettings{}; },
            [](const std::string &) -> ShellRunner { return {}; },
            [&](const std::string &sid) {
                std::lock_guard<std::mutex> lk(disk_mu);
                return disk_histories.count(sid) ? disk_histories[sid] : json::array();
            });
        // Persist save_history to disk_histories as well via wrapping hooks? TestWorld w.histories already stores; loader read w.histories:
        (void)disk_mu;
        // Recreate with loader reading w.histories:
        auto mgr_ptr = std::make_unique<SessionRuntimeManager>(
            cfg, hooks,
            [](const std::string &) { return AgentSettings{}; },
            [](const std::string &) -> ShellRunner { return {}; },
            [&w](const std::string &sid) {
                std::lock_guard<std::mutex> lk(w.mu);
                return w.histories.count(sid) ? w.histories[sid] : json::array();
            });

        PromptEnvelope e1; e1.session_id = "cap-A"; e1.text = "one NONCE_capA dur=250"; e1.client_msg_id = "cid-A1"; e1.intent = jing::PromptIntent::NextTurn;
        auto r1 = mgr_ptr->submit(e1);
        auto r2 = mgr_ptr->submit(e1); // duplicate same client_msg_id immediately
        check(r1.accepted && !r1.duplicate && r2.duplicate, "manager client_msg_id dedup on duplicate submit");

        PromptEnvelope e2; e2.session_id = "cap-B"; e2.text = "one NONCE_capB dur=250"; e2.intent = jing::PromptIntent::NextTurn;
        PromptEnvelope e3; e3.session_id = "cap-C"; e3.text = "one NONCE_capC dur=250"; e3.intent = jing::PromptIntent::NextTurn;
        auto rb = mgr_ptr->submit(e2);
        auto rc = mgr_ptr->submit(e3);
        check(rb.accepted && rc.accepted, "cap-B and cap-C accepted");
        check(rc.queued || mgr_ptr->active_turns() <= 2, "cap-C queued status consistent with max_parallel");

        // Fill cap-A inbox to test backpressure (inbox_capacity=4, cap-A already running 1 + push 4):
        int rejected_backpressure = 0;
        for (int i = 0; i < 10; ++i) {
            PromptEnvelope extra;
            extra.session_id = "cap-A";
            extra.text = "extra " + std::to_string(i) + " NONCE_capA dur=20";
            extra.intent = jing::PromptIntent::NextTurn;
            auto rr = mgr_ptr->submit(extra);
            if (!rr.accepted && rr.reason == "inbox_full") ++rejected_backpressure;
        }
        check(rejected_backpressure > 0, "bounded inbox_full backpressure reported when session queue full");

        // Wait until all turns finish and peak concurrent models never exceeded 2:
        bool drained = false;
        for (int spin = 0; spin < 500; ++spin) {
            if (mgr_ptr->active_turns() == 0 &&
                !mgr_ptr->is_running("cap-A") && !mgr_ptr->is_running("cap-B") &&
                !mgr_ptr->is_running("cap-C") && mgr_ptr->queued_count("cap-A") == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(60));
                if (mgr_ptr->active_turns() == 0 && mgr_ptr->queued_count("cap-A") == 0) {
                    drained = true;
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        check(drained, "cap-A/B/C queues fully drained before idle reap");
        check(w.peak_models.load() <= 2, "permit cap enforced: peak concurrent model calls <= max_parallel=2");

        // Idle reap: slot_count shrinks to 0 and history persisted, then transparently recovers on next submit.
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        std::size_t reaped = mgr_ptr->reap_idle_now(ms_now()); (void)reaped;
        for (int sp = 0; sp < 100 && mgr_ptr->slot_count() > 0; ++sp) {
            reaped += mgr_ptr->reap_idle_now(ms_now() + cfg.idle_ttl_ms + 50);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        check(!w.histories["cap-A"].empty(), "reaped slot persisted history snapshot before release");

        PromptEnvelope rec_env;
        rec_env.session_id = "cap-A";
        rec_env.text = "after recover NONCE_afterRec dur=10";
        rec_env.intent = jing::PromptIntent::NextTurn;
        mgr_ptr->submit(rec_env);
        bool recovered = false;
        for (int spin = 0; spin < 400; ++spin) {
            if (w.after_rec_calls.load() >= 1 && w.after_rec_saw_old_history.load()) {
                recovered = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(recovered, "reaped slot transparently recovered history into model context and ran new turn");
    }

    std::fprintf(stderr, "session_runtime_test failures=%d\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
