#pragma once
// M2：审批/提问按 request_id 分槽内核（替代进程级单槽）。
// - 所有挂起项统一存放在 map<request_id, shared_ptr<Slot>>，审批与提问互不覆盖；
// - 每个等待方只等待自己 request_id 对应 Slot 的 decided 标志；
// - 全部带 TTL：超时按拒绝完成并标记 timed_out（由调用方落 approval_timeout 事件/账本）；
// - 强制记录应答者 answered_by_client_id（允许协作代答，但绝不伪装成人点的）；
// - 非 owner 或存在多条 pending 时不允许无 request_id 猜测应答。

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace jing::app {

struct PendingModal {
    std::string request_id;
    std::string session_id;
    std::string turn_id;
    std::string kind; // "approval" | "question"
    nlohmann::json payload = nlohmann::json::object();
    bool decided = false;
    bool allow = false;
    std::string answer;
    std::string answered_by_client_id;
    // 附加信息：
    std::string owner_client_id;
    bool skipped = false;
    bool timed_out = false;
    std::string selected;
    std::string text;
    std::uint64_t serial = 0;
};

struct ModalSlot {
    PendingModal data;
    std::string cancel_actor;
    bool cancelled_by_system = false;
};

class RpcModalRegistry {
public:
    using Slot = ModalSlot;

    RpcModalRegistry() = default;
    RpcModalRegistry(const RpcModalRegistry &) = delete;
    RpcModalRegistry &operator=(const RpcModalRegistry &) = delete;

    std::shared_ptr<Slot> create(std::string kind, std::string session_id,
                                 std::string turn_id, nlohmann::json payload,
                                 std::string owner_client_id) {
        auto slot = std::make_shared<Slot>();
        {
            std::lock_guard<std::mutex> lock(mu_);
            const std::uint64_t n = next_serial_.fetch_add(1);
            slot->data.serial = n;
            slot->data.kind = std::move(kind);
            slot->data.session_id = std::move(session_id);
            slot->data.turn_id = std::move(turn_id);
            slot->data.payload = std::move(payload);
            slot->data.owner_client_id = std::move(owner_client_id);
            slot->data.request_id =
                "mreq-" + std::to_string(n) + "-" +
                std::to_string(reinterpret_cast<std::uintptr_t>(slot.get()) & 0xffffffULL);
            items_[slot->data.request_id] = slot;
        }
        return slot;
    }

    // 阻塞等待自己 slot 的应答或 TTL 超时；返回 nullopt 表示被系统取消（abort/stop/join 清理）。
    // TTL 超时时返回的 PendingModal 带 timed_out=true、allow=false。
    std::optional<PendingModal> wait_for(
        const std::shared_ptr<Slot> &slot, std::chrono::milliseconds ttl,
        const std::function<bool()> &cancelled = {}) {
        if (!slot) return std::nullopt;
        const auto bounded_ttl =
            ttl.count() > 0 ? ttl : std::chrono::milliseconds(120000);
        const auto deadline = std::chrono::steady_clock::now() + bounded_ttl;
        {
            std::unique_lock<std::mutex> lock(mu_);
            cv_.wait_until(lock, deadline, [&] {
                if (slot->data.decided || slot->cancelled_by_system) return true;
                return cancelled && cancelled();
            });
            if (slot->cancelled_by_system) {
                items_.erase(slot->data.request_id);
                return std::nullopt;
            }
            if (!slot->data.decided) {
                // Either TTL expired or cancelled predicate fired without decision.
                if (cancelled && cancelled()) {
                    items_.erase(slot->data.request_id);
                    return std::nullopt;
                }
                slot->data.decided = true;
                slot->data.allow = false;
                slot->data.skipped = true;
                slot->data.timed_out = true;
                slot->data.answered_by_client_id = "system:timeout";
                items_.erase(slot->data.request_id);
                return slot->data;
            }
            items_.erase(slot->data.request_id);
            return slot->data;
        }
    }

    struct ResolveResult {
        bool ok = false;
        std::string error;
        PendingModal item;
    };

    ResolveResult resolve(const std::string &request_id, bool allow, bool skipped,
                          const std::string &selected, const std::string &text,
                          const std::string &answered_by_client_id,
                          const std::string &expected_kind = {}) {
        PendingModal copy;
        bool ok = false;
        std::string err;
        {
            std::lock_guard<std::mutex> lock(mu_);
            auto it = items_.find(request_id);
            if (request_id.empty() || it == items_.end() ||
                !it->second || it->second->data.decided) {
                err = "request_id 不存在或已被处理";
            } else if (!expected_kind.empty() &&
                       it->second->data.kind != expected_kind) {
                err = "request_id 对应的请求类型不匹配（期望 " + expected_kind + "）";
            } else {
                fill_decision(it->second, allow, skipped, selected, text,
                              answered_by_client_id);
                copy = it->second->data;
                items_.erase(it);
                ok = true;
            }
        }
        if (ok) cv_.notify_all();
        return ResolveResult{ok, err, copy};
    }

    // 无 request_id 的兼容应答：只允许「当前该类型全局仅 1 条 pending 且请求方就是 owner」。
    // 非 owner 或多条 pending 一律拒绝。
    ResolveResult resolve_unique_for_owner(
        const std::string &requester_client_id, const std::string &expected_kind,
        bool allow, bool skipped, const std::string &selected,
        const std::string &text, const std::string &answered_by_client_id) {
        std::string target_id;
        std::string err;
        {
            std::lock_guard<std::mutex> lock(mu_);
            std::size_t count = 0;
            for (const auto &kv : items_) {
                if (kv.second && !kv.second->data.decided &&
                    (expected_kind.empty() ||
                     kv.second->data.kind == expected_kind)) {
                    ++count;
                    target_id = kv.first;
                    if (kv.second->data.owner_client_id != requester_client_id) {
                        err = "非本回合 owner 的应答必须提供真实存在的 request_id";
                    }
                }
            }
            if (err.empty() && count != 1) {
                err = count == 0
                          ? (expected_kind == "question" ? "没有待处理的询问"
                                                         : "没有待处理的审批")
                          : "存在多个待处理项，应答必须显式携带 request_id";
            }
        }
        if (!err.empty()) {
            return ResolveResult{false, err, {}};
        }
        return resolve(target_id, allow, skipped, selected, text,
                       answered_by_client_id, expected_kind);
    }

    [[nodiscard]] bool has_active(const std::string &request_id,
                                  const std::string &expected_kind = {}) const {
        if (request_id.empty()) return false;
        std::lock_guard<std::mutex> lock(mu_);
        auto it = items_.find(request_id);
        if (it == items_.end() || !it->second || it->second->data.decided) {
            return false;
        }
        return expected_kind.empty() ||
               it->second->data.kind == expected_kind;
    }

    [[nodiscard]] std::size_t active_count(const std::string &kind = {}) const {
        std::lock_guard<std::mutex> lock(mu_);
        if (kind.empty()) return items_.size();
        std::size_t n = 0;
        for (const auto &kv : items_) {
            if (kv.second && kv.second->data.kind == kind) ++n;
        }
        return n;
    }

    [[nodiscard]] std::vector<PendingModal> active_items(
        const std::string &kind = {}) const {
        std::vector<PendingModal> out;
        std::lock_guard<std::mutex> lock(mu_);
        for (const auto &kv : items_) {
            if (kv.second && !kv.second->data.decided &&
                (kind.empty() || kv.second->data.kind == kind)) {
                out.push_back(kv.second->data);
            }
        }
        std::sort(out.begin(), out.end(),
                  [](const PendingModal &a, const PendingModal &b) {
                      return a.serial < b.serial;
                  });
        return out;
    }

    // 精确取消匹配的未决项（abort / stop_worker / join 前清理），唤醒对应等待方。
    std::size_t cancel_matching(
        const std::function<bool(const PendingModal &)> &pred,
        const std::string &reason_actor = "system:cancel") {
        std::size_t n = 0;
        {
            std::lock_guard<std::mutex> lock(mu_);
            for (auto it = items_.begin(); it != items_.end();) {
                if (!pred || pred(it->second->data)) {
                    it->second->cancelled_by_system = true;
                    it->second->data.decided = true;
                    it->second->data.allow = false;
                    it->second->data.skipped = true;
                    it->second->data.answered_by_client_id = reason_actor;
                    it = items_.erase(it);
                    ++n;
                } else {
                    ++it;
                }
            }
        }
        if (n > 0) cv_.notify_all();
        return n;
    }

    std::size_t cancel_all(const std::string &reason_actor = "system:cancel") {
        return cancel_matching({}, reason_actor);
    }

private:
    static void fill_decision(const std::shared_ptr<Slot> &slot, bool allow,
                              bool skipped, const std::string &selected,
                              const std::string &text,
                              const std::string &answered_by_client_id) {
        slot->data.decided = true;
        slot->data.allow = allow && !skipped;
        slot->data.skipped = skipped;
        slot->data.selected = selected;
        slot->data.text = text;
        slot->data.answer = !selected.empty() ? selected : text;
        slot->data.answered_by_client_id = answered_by_client_id;
        slot->data.timed_out = false;
    }

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::map<std::string, std::shared_ptr<Slot>> items_;
    std::atomic<std::uint64_t> next_serial_{1};
};

} // namespace jing::app
