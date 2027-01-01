#pragma once
// NT-06/R10：模型桥接层流式 delta 合批器（throttle 模式：首条立即发、16ms 固定窗口或 4KB 满额发出）。
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include <nlohmann/json.hpp>

#include "agent.hpp"

namespace jing {

class DeltaCoalescer {
public:
    static constexpr std::int64_t kWindowMs = 16;
    static constexpr std::size_t kMaxBytes = 4096;

    explicit DeltaCoalescer(const jing::ModelDeltaFn &sink)
        : sink_(sink),
          last_flush_(std::chrono::steady_clock::now() -
                      std::chrono::milliseconds(kWindowMs)) {
        worker_ = std::thread([this] { run(); });
    }

    DeltaCoalescer(const DeltaCoalescer &) = delete;
    DeltaCoalescer &operator=(const DeltaCoalescer &) = delete;

    ~DeltaCoalescer() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            finished_ = true;
            flush_locked();
        }
        cv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    void flush_now() {
        std::lock_guard<std::mutex> lk(mu_);
        if (!finished_) flush_locked();
    }

    void push(jing::ModelDeltaKind kind, std::string_view text) {
        if (text.empty()) return;
        std::lock_guard<std::mutex> lk(mu_);
        if (finished_) {
            sink_(kind, text);
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (kind != jing::ModelDeltaKind::content &&
            kind != jing::ModelDeltaKind::reasoning &&
            kind != jing::ModelDeltaKind::tool_call) {
            flush_locked();
            sink_(kind, text);
            last_flush_ = now;
            last_kind_ = kind;
            return;
        }

        if (kind == jing::ModelDeltaKind::tool_call) {
            std::size_t index = 0;
            std::string args;
            bool valid = false;
            try {
                const auto j = nlohmann::json::parse(text);
                if (j.is_object()) {
                    index = j.value("index", std::size_t{0});
                    if (j.contains("arguments_delta") &&
                        j["arguments_delta"].is_string()) {
                        args = j["arguments_delta"].get<std::string>();
                    }
                    valid = true;
                }
            } catch (...) {
            }
            if (!valid) {
                flush_locked();
                sink_(kind, text);
                last_flush_ = now;
                last_kind_ = kind;
                return;
            }
            const bool in_window =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    now - last_flush_).count() < kWindowMs;
            if (has_pending_ && pending_kind_ == kind &&
                pending_index_ == index && in_window) {
                pending_args_.append(args);
                if (pending_bytes() >= kMaxBytes) {
                    flush_locked();
                    last_flush_ = std::chrono::steady_clock::now();
                    last_kind_ = kind;
                }
                cv_.notify_all();
                return;
            }
            if (has_pending_) flush_locked();
            // 新工具 index 或新窗口：直接发首条（不同 index 绝不跨组合并）
            sink_(kind, text);
            last_flush_ = now;
            last_kind_ = kind;
            pending_index_ = index;
            cv_.notify_all();
            return;
        }

        // content / reasoning throttle：窗口起点固定为 last_flush_，绝不随新 delta 顺延（throttle 非 debounce）。
        if (has_pending_) {
            if (pending_kind_ == kind && now - last_flush_ <
                    std::chrono::milliseconds(kWindowMs)) {
                pending_text_.append(text);
                if (pending_bytes() >= kMaxBytes) {
                    flush_locked();
                    last_flush_ = std::chrono::steady_clock::now();
                    last_kind_ = kind;
                }
                cv_.notify_all();
                return;
            }
            flush_locked();
        }
        // has_pending_ == false
        if (now - last_flush_ >= std::chrono::milliseconds(kWindowMs) ||
            last_kind_ != kind) {
            sink_(kind, text);
            last_flush_ = now;
            last_kind_ = kind;
        } else {
            pending_kind_ = kind;
            pending_text_.assign(text);
            has_pending_ = true;
            cv_.notify_all();
        }
    }

private:
    jing::ModelDeltaFn sink_;
    std::thread worker_;
    std::mutex mu_;
    std::condition_variable cv_;
    bool finished_ = false;
    bool has_pending_ = false;
    jing::ModelDeltaKind pending_kind_ = jing::ModelDeltaKind::content;
    jing::ModelDeltaKind last_kind_ = jing::ModelDeltaKind::content;
    std::size_t pending_index_ = 0;
    std::string pending_text_;
    std::string pending_args_;
    std::chrono::steady_clock::time_point last_flush_;

    std::size_t pending_bytes() const noexcept {
        return pending_kind_ == jing::ModelDeltaKind::tool_call
                   ? pending_args_.size()
                   : pending_text_.size();
    }

    void flush_locked() {
        if (has_pending_) {
            if (pending_kind_ == jing::ModelDeltaKind::tool_call) {
                nlohmann::json ev = {{"index", pending_index_}};
                if (!pending_args_.empty()) {
                    ev["arguments_delta"] = pending_args_;
                }
                sink_(pending_kind_, ev.dump());
            } else {
                sink_(pending_kind_, pending_text_);
            }
            pending_text_.clear();
            pending_args_.clear();
            has_pending_ = false;
        }
    }

    void run() {
        std::unique_lock<std::mutex> lk(mu_);
        while (!finished_) {
            cv_.wait(lk, [&] { return finished_ || has_pending_; });
            if (finished_) break;
            const auto deadline =
                last_flush_ + std::chrono::milliseconds(kWindowMs);
            if (std::chrono::steady_clock::now() < deadline) {
                cv_.wait_until(lk, deadline,
                               [&] { return finished_ || !has_pending_; });
            }
            if (finished_) break;
            if (has_pending_ &&
                std::chrono::steady_clock::now() >=
                    last_flush_ + std::chrono::milliseconds(kWindowMs)) {
                flush_locked();
                last_flush_ = std::chrono::steady_clock::now();
            }
        }
    }
};

} // namespace jing
