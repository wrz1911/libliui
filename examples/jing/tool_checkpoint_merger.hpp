#pragma once
// DB-10：before_tool 自动 checkpoint 异步合并队列（回合 worker 只投递立即返回，后台单 worker 合并连续工具调用为一次 git commit）。
#include "backup_agent.hpp"
#include "app_ui_common.hpp"
#include "session_store.hpp"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <nlohmann/json.hpp>

namespace jing {

class ToolCheckpointMerger {
public:
    ToolCheckpointMerger(SessionStore &store, std::string workspace_root)
        : store_(&store), workspace_root_(std::move(workspace_root)) {
        worker_ = std::jthread([this](std::stop_token) { run(); });
    }
    ToolCheckpointMerger(const ToolCheckpointMerger &) = delete;
    ToolCheckpointMerger &operator=(const ToolCheckpointMerger &) = delete;

    ~ToolCheckpointMerger() {
        {
            std::lock_guard<std::mutex> lk(m_);
            stop_ = true;
        }
        cv_.notify_all();
        if (worker_.joinable()) worker_.join();
    }

    // 在回合 worker 中调用：仅做内存去重与标记，微秒级立即返回，绝不执行 git 子进程。
    void submit(std::string_view tool, std::string_view arguments,
                std::string_view call_id) {
        if (tool.empty() || !is_mutating_tool_for_checkpoint(tool, arguments)) {
            return;
        }
        {
            std::lock_guard<std::mutex> lk(m_);
            last_tool_ = std::string(tool);
            last_args_ = std::string(arguments);
            if (!call_id.empty() &&
                std::find(pending_cids_.begin(), pending_cids_.end(), call_id) == pending_cids_.end()) {
                pending_cids_.push_back(std::string(call_id));
            }
            has_work_ = true;
        }
        cv_.notify_one();
    }

private:
    void run() {
        for (;;) {
            std::vector<std::string> cids;
            std::string tool, args;
            {
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait(lk, [&] { return stop_ || has_work_; });
                if (!has_work_ && stop_) return;
                has_work_ = false;
                cids.swap(pending_cids_);
                tool = std::move(last_tool_);
                args = std::move(last_args_);
            }
            execute_batch(tool, args, cids);
        }
    }

    void execute_batch(const std::string &tool, const std::string &args,
                       const std::vector<std::string> &cids) {
        try {
            if (store_ == nullptr) return;
            const auto config = app::make_backup_agent_config(*store_, workspace_root_);
            if (config.git_repository.empty()) return;
            // 一批连续变更只跑一次 git add -A + commit（快照工作区最新状态），再用第一个 call_id 走原函数建备份记录与首个链接。
            const std::string first_cid = cids.empty() ? std::string() : cids.front();
            const auto out = operation_checkpoint_json(*store_, config, tool, args, first_cid);
            const auto j = nlohmann::json::parse(out);
            if (!j.value("ok", false) || !j.value("checkpointed", false) ||
                !j.contains("backup_id") || !j["backup_id"].is_number_unsigned()) {
                return;
            }
            const std::uint64_t backup_id = j["backup_id"].get<std::uint64_t>();
            for (std::size_t i = 1; i < cids.size(); ++i) {
                (void)store_->link_backup(store_->current_id(), cids[i], backup_id, "checkpoint");
            }
        } catch (...) {
        }
    }

    SessionStore *store_ = nullptr;
    std::string workspace_root_;
    std::mutex m_;
    std::condition_variable cv_;
    bool stop_ = false;
    bool has_work_ = false;
    std::string last_tool_, last_args_;
    std::vector<std::string> pending_cids_;
    std::jthread worker_;
};

} // namespace jing
