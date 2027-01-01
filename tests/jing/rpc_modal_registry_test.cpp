// M2 acceptance: RpcModalRegistry 500 cross-session out-of-order resolves, actor trace, TTL.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <numeric>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "rpc_modal_registry.hpp"

using jing::app::PendingModal;
using jing::app::RpcModalRegistry;

namespace {
int g_fail = 0;
void check(bool ok, const char *msg) {
    if (!ok) {
        ++g_fail;
        std::fprintf(stderr, "FAIL: %s\n", msg);
    }
}
} // namespace

int main() {
    // ---- 1. 500 concurrent cross-session modals, 500 out-of-order resolves, 0 mismatch ----
    {
        RpcModalRegistry reg;
        constexpr int N = 500;
        std::vector<std::shared_ptr<RpcModalRegistry::Slot>> slots(N);
        std::vector<bool> expected_allow(N);
        std::vector<std::string> expected_sel(N);
        std::vector<std::string> expected_actor(N);
        std::vector<std::string> kinds(N);

        // Create 500 pending across 8 sessions and 2 kinds interleaved.
        for (int i = 0; i < N; ++i) {
            const std::string kind = (i % 2 == 0) ? "approval" : "question";
            const std::string sid = "sess-" + std::to_string(i % 8);
            slots[i] = reg.create(kind, sid, "turn-" + std::to_string(i % 8),
                                  {{"idx", i}}, "owner-client-" + std::to_string(i % 8));
            kinds[i] = kind;
            expected_allow[i] = (i % 3) != 0;
            expected_sel[i] = "opt-" + std::to_string(i);
            expected_actor[i] = "answerer-client-" + std::to_string(i % 16);
        }
        check(reg.active_count() == N, "all 500 modals pending at once");

        std::atomic<int> ready{0};
        std::atomic<bool> go{false};
        std::vector<std::optional<PendingModal>> got(N);
        std::vector<std::thread> waiters;
        for (int t = 0; t < 20; ++t) {
            waiters.emplace_back([&, t]() {
                ready.fetch_add(1);
                while (!go.load()) std::this_thread::yield();
                for (int i = t; i < N; i += 20) {
                    got[i] = reg.wait_for(slots[i], std::chrono::milliseconds(5000));
                }
            });
        }
        while (ready.load() < 20) std::this_thread::yield();
        go.store(true);

        // Give waiters a moment to enter CV waits.
        std::this_thread::sleep_for(std::chrono::milliseconds(40));

        // Negative pre-check: wrong expected_kind must fail and NOT consume.
        bool wrong_kind_rejected = true;
        for (int i = 0; i < N; i += 25) {
            const std::string other_kind = kinds[i] == "approval" ? "question" : "approval";
            auto rr = reg.resolve(slots[i]->data.request_id, true, false, "wrong", "",
                                  "wrong-actor", other_kind);
            if (rr.ok || reg.active_count() != N) wrong_kind_rejected = false;
        }
        check(wrong_kind_rejected, "wrong-kind resolves rejected without consuming modal");

        // Shuffle request indices and resolve concurrently from 16 different client identities.
        std::vector<int> order(N);
        std::iota(order.begin(), order.end(), 0);
        std::mt19937 rng(20270102);
        std::shuffle(order.begin(), order.end(), rng);

        std::atomic<int> resolved_ok{0};
        std::vector<std::thread> resolvers;
        for (int t = 0; t < 16; ++t) {
            resolvers.emplace_back([&, t]() {
                for (int j = t; j < N; j += 16) {
                    const int i = order[j];
                    auto rr = reg.resolve(
                        slots[i]->data.request_id, expected_allow[i], false,
                        expected_sel[i], "text-" + std::to_string(i),
                        expected_actor[i], kinds[i]);
                    if (rr.ok) resolved_ok.fetch_add(1);
                }
            });
        }
        for (auto &th : resolvers) th.join();
        for (auto &th : waiters) th.join();

        check(resolved_ok.load() == N, "all 500 resolves succeeded");
        int mismatches = 0;
        for (int i = 0; i < N; ++i) {
            if (!got[i].has_value()) {
                ++mismatches;
                continue;
            }
            const auto &g = *got[i];
            if (g.request_id != slots[i]->data.request_id ||
                g.session_id != ("sess-" + std::to_string(i % 8)) ||
                g.kind != kinds[i] ||
                g.allow != expected_allow[i] ||
                g.selected != expected_sel[i] ||
                g.answered_by_client_id != expected_actor[i] ||
                g.timed_out) {
                ++mismatches;
            }
        }
        check(mismatches == 0, "500 out-of-order cross-session answers: 0 mismatches");
        check(reg.active_count() == 0, "registry empty after 500 resolves");
        std::fprintf(stderr, "modal_registry 500-way cross test: resolved=%d mismatches=%d\n",
                     resolved_ok.load(), mismatches);
    }

    // ---- 2. Non-owner without request_id rejected, owner unique allowed, multi pending need id ----
    {
        RpcModalRegistry reg;
        auto s1 = reg.create("approval", "sA", "t1", {{"cmd", "ls"}}, "client-owner");
        auto bad1 = reg.resolve_unique_for_owner("client-other", "approval", true, false, "", "", "client-other");
        check(!bad1.ok && !s1->data.decided, "non-owner without request_id rejected");
        auto bad_kind = reg.resolve_unique_for_owner("client-other", "approval", true, false, "", "", "client-other");
        check(!bad_kind.ok, "still pending after bad answer");

        // Non-owner WITH real request_id allowed, answered_by recorded accurately.
        auto good_delegate = reg.resolve(s1->data.request_id, true, false, "", "", "client-other", "approval");
        check(good_delegate.ok && good_delegate.item.allow &&
              good_delegate.item.answered_by_client_id == "client-other",
              "delegated answer with request_id allowed and answered_by=client-other");
        auto wait1 = reg.wait_for(s1, std::chrono::milliseconds(500));
        check(wait1.has_value() && wait1->allow && wait1->answered_by_client_id == "client-other",
              "owner slot woke with delegated result and correct answered_by");

        // Two pendings: no-id fails even for owner; id-specific works.
        auto s2 = reg.create("approval", "sA", "t1", {{"cmd", "a"}}, "client-owner");
        auto s3 = reg.create("approval", "sB", "t1", {{"cmd", "b"}}, "client-owner");
        auto multi_noid = reg.resolve_unique_for_owner("client-owner", "approval", true, false, "", "", "client-owner");
        check(!multi_noid.ok, "multiple pendings without request_id rejected even for owner");
        auto s2_res = reg.resolve_unique_for_owner("client-owner", "approval", true, false, "", "", "client-owner");
        (void)s2_res; // still multiple -> fails; cancel via id below:
        check(reg.active_count() == 2, "both pendings still pending after ambiguous no-id attempt");
        (void)reg.resolve(s2->data.request_id, true, false, "", "", "client-owner", "approval");
        (void)reg.resolve(s3->data.request_id, false, false, "", "", "client-owner", "approval");
        // Single remaining for question kind:
        auto q1 = reg.create("question", "sQ", "t1", {{"q", "hi"}}, "client-owner");
        auto q_own = reg.resolve_unique_for_owner("client-owner", "question", false, false, "A", "hello", "client-owner");
        check(q_own.ok && q_own.item.selected == "A" && q_own.item.text == "hello",
              "owner unique question without request_id works");
        check(reg.active_count() == 0, "registry clean after section 2");
    }

    // ---- 3. TTL precise timeout rejects, late answer fails ----
    {
        RpcModalRegistry reg;
        auto st = reg.create("approval", "sT", "tT", {{"cmd", "slow"}}, "owner");
        auto waiter = reg.wait_for(st, std::chrono::milliseconds(150));
        check(waiter.has_value() && waiter->timed_out && !waiter->allow,
              "TTL expired modal completes with timed_out=true and allow=false");
        check(waiter.has_value() && waiter->answered_by_client_id == "system:timeout",
              "timeout answered_by recorded as system:timeout");
        check(reg.active_count() == 0, "timed-out modal removed from registry");
        auto late = reg.resolve(st->data.request_id, true, false, "", "", "late-owner", "approval");
        check(!late.ok, "late answer after timeout rejected");

        // Timing measurement for punctuality:
        auto t0 = std::chrono::steady_clock::now();
        auto st2 = reg.create("question", "sT", "tT", {{"q", 1}}, "owner");
        auto w2 = reg.wait_for(st2, std::chrono::milliseconds(120));
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - t0).count();
        check(w2.has_value() && w2->timed_out && ms >= 110 && ms < 800,
              "TTL timeout punctual (~120ms)");
        std::fprintf(stderr, "TTL measured ms=%lld\n", static_cast<long long>(ms));
    }

    // ---- 4. Scoped cancel_matching only cancels target session ----
    {
        RpcModalRegistry reg;
        std::vector<std::shared_ptr<RpcModalRegistry::Slot>> ss;
        for (int i = 0; i < 5; ++i) {
            ss.push_back(reg.create("approval", i < 3 ? "sCancel" : "sKeep", "t", {}, "o"));
        }
        auto c1 = reg.cancel_matching([](const PendingModal &m) { return m.session_id == "sCancel"; });
        check(c1 == 3 && reg.active_count() == 2, "cancel_matching cancelled only target session items");
        for (int i = 0; i < 3; ++i) {
            auto w = reg.wait_for(ss[i], std::chrono::milliseconds(100));
            check(!w.has_value(), "cancelled slot returns nullopt (not timeout)");
        }
        (void)reg.resolve(ss[3]->data.request_id, true, false, "", "", "owner", "approval");
        auto wk = reg.wait_for(ss[3], std::chrono::milliseconds(100));
        check(wk.has_value() && wk->allow, "untouched session modal still resolvable");
        auto n_cancel = reg.cancel_all("shutdown");
        check(n_cancel == 1 && reg.active_count() == 0, "cancel_all cleaned remaining");
    }

    std::fprintf(stderr, "rpc_modal_registry_test failures=%d\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
