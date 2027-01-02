#pragma once
// M3：每会话唯一收件箱（SessionInbox）与统一信封 PromptEnvelope。
// 替代旧 RPC queued_prompts 与 Agent::queued_messages_ 两套独立队列存储：
// - PromptEnvelope 显式携带 {msg_id, session_id, text, media, intent, source, reply_target}；
// - 仲裁意图：NextTurn（本回合结束后排队消费）/ SteerNextStep（下一 step 前注入当前回合）；
// - 有界队列 + 背压拒绝（inbox_full 不静默丢）；
// - 幂等去重：client_msg_id（或 idempotency_key / msg_id）LRU + TTL 原子查重，重发返回首次受理回执不重复入队；
// - 所有查重 + 容量检查 + 入队 + 写幂等表在同一互斥锁内原子完成（多路并发 0 丢失 0 重复）。

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_media.hpp"

namespace jing {

enum class PromptIntent {
    NextTurn = 0,
    SteerNextStep = 1,
};

inline const char *prompt_intent_name(PromptIntent intent) {
    return intent == PromptIntent::SteerNextStep ? "steer" : "next_turn";
}

inline PromptIntent parse_prompt_intent(const std::string &s, PromptIntent fallback) {
    if (s == "steer" || s == "SteerNextStep" || s == "steer_next_step") {
        return PromptIntent::SteerNextStep;
    }
    if (s == "next_turn" || s == "NextTurn" || s == "turn") {
        return PromptIntent::NextTurn;
    }
    return fallback;
}

struct PromptEnvelope {
    std::string msg_id;
    std::string session_id;
    std::string text;
    std::vector<AgentMediaDescriptor> media;
    PromptIntent intent = PromptIntent::NextTurn;
    std::string source;
    std::string reply_target;

    std::string client_msg_id;
    std::string idempotency_key;
    std::string file_path;
    std::string file_purpose = "auto";
    std::string owner_label;
    std::uint64_t client_generation = 0;
    bool background_only = false;
    bool already_logged = false;
    std::uint64_t serial = 0;
};

struct InboxPushReceipt {
    bool accepted = false;
    bool duplicate = false;
    std::size_t position = 0;
    std::string msg_id;
    std::string reason;
    nlohmann::json first_response = nlohmann::json::object();
};

class SessionInbox {
public:
    explicit SessionInbox(std::string session_id,
                          std::size_t capacity = 32,
                          std::chrono::milliseconds idem_ttl = std::chrono::seconds(300),
                          std::size_t idem_capacity = 2048)
        : session_id_(std::move(session_id)),
          capacity_(capacity == 0 ? 32 : capacity),
          idem_ttl_(idem_ttl.count() > 0 ? idem_ttl : std::chrono::milliseconds(1)),
          idem_capacity_(idem_capacity == 0 ? 1 : idem_capacity) {}

    [[nodiscard]] const std::string &session_id() const { return session_id_; }

    InboxPushReceipt try_push(PromptEnvelope env,
                              nlohmann::json first_response = nlohmann::json::object(),
                              std::chrono::steady_clock::time_point now =
                                  std::chrono::steady_clock::now()) {
        std::lock_guard<std::mutex> lock(mu_);
        prune_expired_locked(now);
        std::string idem_key = !env.client_msg_id.empty()
                                   ? "c:" + env.client_msg_id
                                   : (!env.idempotency_key.empty() ? "k:" + env.idempotency_key : "");
        if (idem_key.empty() && !env.msg_id.empty()) {
            idem_key = "m:" + env.msg_id;
        }
        if (!idem_key.empty()) {
            auto it = idem_index_.find(idem_key);
            if (it != idem_index_.end()) {
                touch_lru_locked(idem_key, it->second);
                InboxPushReceipt dup;
                dup.accepted = true;
                dup.duplicate = true;
                dup.position = it->second.position;
                dup.msg_id = it->second.msg_id;
                dup.first_response = it->second.first_response;
                return dup;
            }
        }
        if (queue_.size() >= capacity_) {
            InboxPushReceipt full;
            full.accepted = false;
            full.reason = "inbox_full";
            return full;
        }
        if (env.session_id.empty()) env.session_id = session_id_;
        if (env.msg_id.empty()) {
            env.msg_id = "inmsg-" + std::to_string(next_msg_seq_.fetch_add(1));
        }
        env.serial = next_msg_seq_.fetch_add(1);
        const std::size_t pos = queue_.size() + 1;
        queue_.push_back(std::move(env));
        const std::string stored_msg_id = queue_.back().msg_id;

        InboxPushReceipt r;
        r.accepted = true;
        r.position = pos;
        r.msg_id = stored_msg_id;
        r.first_response = std::move(first_response);
        if (r.first_response.is_object()) {
            r.first_response["position"] = pos;
            r.first_response["msg_id"] = stored_msg_id;
        }

        if (!idem_key.empty()) {
            IdemRecord rec;
            rec.msg_id = stored_msg_id;
            rec.position = pos;
            rec.expires_at = now + idem_ttl_;
            rec.first_response = r.first_response;
            idem_lru_.push_back(idem_key);
            rec.lru_it = std::prev(idem_lru_.end());
            idem_index_[idem_key] = std::move(rec);
            while (idem_index_.size() > idem_capacity_ && !idem_lru_.empty()) {
                const std::string oldest = idem_lru_.front();
                idem_lru_.pop_front();
                idem_index_.erase(oldest);
            }
        }
        return r;
    }

    std::optional<PromptEnvelope> pop_next_turn() {
        std::lock_guard<std::mutex> lock(mu_);
        if (queue_.empty()) return std::nullopt;
        auto it = std::find_if(queue_.begin(), queue_.end(), [](const PromptEnvelope &e) {
            return e.intent == PromptIntent::NextTurn;
        });
        if (it == queue_.end()) it = queue_.begin();
        PromptEnvelope out = std::move(*it);
        queue_.erase(it);
        return out;
    }

    std::vector<PromptEnvelope> drain_steer() {
        std::vector<PromptEnvelope> out;
        std::lock_guard<std::mutex> lock(mu_);
        auto it = queue_.begin();
        while (it != queue_.end()) {
            if (it->intent == PromptIntent::SteerNextStep) {
                out.push_back(std::move(*it));
                it = queue_.erase(it);
            } else {
                ++it;
            }
        }
        return out;
    }

    std::vector<std::string> drain_steer_texts() {
        std::vector<std::string> texts;
        for (auto &env : drain_steer()) {
            texts.push_back(std::move(env.text));
        }
        return texts;
    }

    std::vector<PromptEnvelope> drain_all() {
        std::lock_guard<std::mutex> lock(mu_);
        std::vector<PromptEnvelope> out;
        out.reserve(queue_.size());
        for (auto &e : queue_) out.push_back(std::move(e));
        queue_.clear();
        return out;
    }

    bool erase_by_serial(std::uint64_t serial) {
        std::lock_guard<std::mutex> lock(mu_);
        for (auto it = queue_.begin(); it != queue_.end(); ++it) {
            if (it->serial == serial) {
                queue_.erase(it);
                return true;
            }
        }
        return false;
    }

    std::vector<PromptEnvelope> snapshot() const {
        std::lock_guard<std::mutex> lock(mu_);
        return std::vector<PromptEnvelope>(queue_.begin(), queue_.end());
    }

    std::size_t remove_where(const std::function<bool(const PromptEnvelope &)> &pred) {
        std::lock_guard<std::mutex> lock(mu_);
        const std::size_t before = queue_.size();
        std::erase_if(queue_, [&](const PromptEnvelope &e) { return pred(e); });
        return before - queue_.size();
    }

    [[nodiscard]] std::size_t size() const {
        std::lock_guard<std::mutex> lock(mu_);
        return queue_.size();
    }

    [[nodiscard]] bool empty() const { return size() == 0; }

    [[nodiscard]] std::size_t count_intent(PromptIntent intent) const {
        std::lock_guard<std::mutex> lock(mu_);
        std::size_t n = 0;
        for (const auto &e : queue_) {
            if (e.intent == intent) ++n;
        }
        return n;
    }

    [[nodiscard]] std::size_t count_for_client(std::uint64_t client_generation) const {
        std::lock_guard<std::mutex> lock(mu_);
        std::size_t n = 0;
        for (const auto &e : queue_) {
            if (e.client_generation == client_generation &&
                e.intent == PromptIntent::NextTurn) {
                ++n;
            }
        }
        return n;
    }

private:
    struct IdemRecord {
        std::string msg_id;
        std::size_t position = 0;
        std::chrono::steady_clock::time_point expires_at;
        nlohmann::json first_response = nlohmann::json::object();
        std::list<std::string>::iterator lru_it;
    };

    void touch_lru_locked(const std::string &key, IdemRecord &rec) {
        idem_lru_.erase(rec.lru_it);
        idem_lru_.push_back(key);
        rec.lru_it = std::prev(idem_lru_.end());
    }

    void prune_expired_locked(std::chrono::steady_clock::time_point now) {
        for (auto it = idem_index_.begin(); it != idem_index_.end();) {
            if (it->second.expires_at <= now) {
                idem_lru_.erase(it->second.lru_it);
                it = idem_index_.erase(it);
            } else {
                ++it;
            }
        }
    }

    std::string session_id_;
    std::size_t capacity_;
    std::chrono::milliseconds idem_ttl_;
    std::size_t idem_capacity_;
    mutable std::mutex mu_;
    std::deque<PromptEnvelope> queue_;
    std::list<std::string> idem_lru_;
    std::map<std::string, IdemRecord> idem_index_;
    inline static std::atomic<std::uint64_t> next_msg_seq_{1};
};

class SessionInboxRegistry {
public:
    std::shared_ptr<SessionInbox> inbox_for(const std::string &session_id,
                                           std::size_t capacity = 32) {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = inboxes_.find(session_id);
        if (it != inboxes_.end()) return it->second;
        auto box = std::make_shared<SessionInbox>(session_id, capacity);
        inboxes_[session_id] = box;
        return box;
    }

    [[nodiscard]] std::size_t total_pending() const {
        std::lock_guard<std::mutex> lock(mu_);
        std::size_t n = 0;
        for (const auto &kv : inboxes_) n += kv.second->size();
        return n;
    }

    [[nodiscard]] std::size_t count_for_client(std::uint64_t client_generation) const {
        std::lock_guard<std::mutex> lock(mu_);
        std::size_t n = 0;
        for (const auto &kv : inboxes_) {
            n += kv.second->count_for_client(client_generation);
        }
        return n;
    }

    std::vector<std::shared_ptr<SessionInbox>> non_empty_inboxes() const {
        std::vector<std::shared_ptr<SessionInbox>> out;
        std::lock_guard<std::mutex> lock(mu_);
        for (const auto &kv : inboxes_) {
            if (!kv.second->empty()) out.push_back(kv.second);
        }
        return out;
    }

    std::optional<PromptEnvelope> pop_next_runnable(const std::string &current_view_sid) {
        auto boxes = non_empty_inboxes();
        for (int pass = 0; pass < 2; ++pass) {
            std::optional<PromptEnvelope> best;
            std::shared_ptr<SessionInbox> best_box;
            for (const auto &box : boxes) {
                const auto snap = box->snapshot();
                for (const auto &e : snap) {
                    if (e.background_only && e.session_id != current_view_sid) {
                        continue;
                    }
                    const bool is_nt = e.intent == PromptIntent::NextTurn;
                    if (!best.has_value()) {
                        best = e;
                        best_box = box;
                        continue;
                    }
                    const bool best_nt = best->intent == PromptIntent::NextTurn;
                    if ((is_nt && !best_nt) || (is_nt == best_nt && e.serial < best->serial)) {
                        best = e;
                        best_box = box;
                    }
                }
            }
            if (!best.has_value() || !best_box) return std::nullopt;
            if (best_box->erase_by_serial(best->serial)) {
                return best;
            }
            // 并发被其它消费者取走时重试一次快照
            boxes = non_empty_inboxes();
        }
        return std::nullopt;
    }

private:
    mutable std::mutex mu_;
    std::map<std::string, std::shared_ptr<SessionInbox>> inboxes_;
};

} // namespace jing
