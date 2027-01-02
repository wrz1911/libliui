#pragma once
// M5 薄 git worktree 可选原语（独立 TU，纯显式 session_id 接口）：
// - 默认 shared 不变；显式 workspace_mode="worktree" 时为会话创建/复用独立 git worktree 与分支，
//   并把会话 workspace_root:<sid> 指向该 worktree（shell cwd / within_workspace / Landlock 根随之隔离）；
// - 交付只提供状态与 patch/diff 清单（不做自动合并器，不替上层解冲突）；
// - worktree 不随槽位空闲回收自动删除；清理走显式入口并保护未提交/未合并工作。
// 全部状态存 app_settings KV（<key>:<sid>），不改表结构（schema 保持 5），不改公共 C ABI。

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace jing {

class SessionStore;

namespace app {

struct WorkspaceOpResult {
    bool ok = false;
    std::string error;
    nlohmann::json data = nlohmann::json::object();
};

WorkspaceOpResult session_workspace_info(SessionStore &store,
                                         std::string_view session_id,
                                         bool export_patch = false);

WorkspaceOpResult session_workspace_enable_worktree(
    SessionStore &store, std::string_view session_id,
    std::optional<std::string> source_repo = std::nullopt,
    std::optional<std::string> base_ref = std::nullopt,
    bool include_uncommitted = false,
    const std::vector<std::string> &env_links = {});

WorkspaceOpResult session_workspace_set_shared(
    SessionStore &store, std::string_view session_id,
    std::optional<std::string> workspace_root = std::nullopt);

WorkspaceOpResult session_workspace_cleanup(SessionStore &store,
                                            std::string_view session_id,
                                            bool force = false);

} // namespace app
} // namespace jing
