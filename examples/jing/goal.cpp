#include "goal.hpp"

#include <chrono>
#include <exception>

#include <nlohmann/json.hpp>

#include "session_store.hpp"

namespace jing {
namespace {

std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string goal_error(std::string_view message) {
    return nlohmann::json{{"ok", false},
                          {"error", std::string(message)}}
        .dump();
}

nlohmann::json goal_result(const Goal &goal) {
    return nlohmann::json{
        {"ok", true},
        {"goal", nlohmann::json::parse(goal_to_json(goal))}};
}

} // namespace

std::optional<Goal> read_goal(const SessionStore &store) {
    const std::string stored = store.goal_setting();
    if (stored.empty()) {
        return std::nullopt;
    }
    try {
        const nlohmann::json parsed = nlohmann::json::parse(stored);
        if (!parsed.is_object()) {
            return std::nullopt;
        }
        Goal goal;
        goal.id = parsed.value("id", "");
        goal.objective = parsed.value("objective", "");
        goal.status = parsed.value("status", "active");
        goal.blocked_reason =
            parsed.value("blocked_reason", "");
        goal.round = parsed.value("round", 0);
        goal.max_rounds = parsed.value("max_rounds", 5);
        goal.revision = parsed.value("revision", 1);
        goal.created_at = parsed.value("created_at", std::int64_t{0});
        goal.updated_at = parsed.value("updated_at", std::int64_t{0});
        if (goal.id.empty() || goal.objective.empty() ||
            goal.max_rounds < 1 || goal.round < 0) {
            return std::nullopt;
        }
        return goal;
    } catch (...) {
        return std::nullopt;
    }
}

std::int64_t goal_now_ms() { return now_ms(); }

std::string goal_to_json(const Goal &goal) {
    return nlohmann::json{
        {"id", goal.id},
        {"objective", goal.objective},
        {"status", goal.status},
        {"blocked_reason", goal.blocked_reason},
        {"round", goal.round},
        {"max_rounds", goal.max_rounds},
        {"revision", goal.revision},
        {"created_at", goal.created_at},
        {"updated_at", goal.updated_at},
    }
        .dump();
}

bool write_goal(SessionStore &store, const Goal &goal) {
    return store.set_goal(goal_to_json(goal));
}

std::string todo_tool_call(SessionStore &store, std::string_view name,
                          std::string_view arguments) {
    const auto error = [](std::string_view message) {
        return nlohmann::json{{"ok", false},
                              {"error", std::string(message)}}
            .dump();
    };
    if (name == "todo_read") {
        nlohmann::json todos = nlohmann::json::array();
        for (const auto &item : store.session_todos(store.current_id())) {
            todos.push_back(nlohmann::json{{"content", item.content},
                                           {"status", item.status}});
        }
        return nlohmann::json{{"ok", true}, {"todos", std::move(todos)}}
            .dump();
    }
    if (name != "todo_write") {
        return error("未知的待办工具");
    }
    nlohmann::json parsed;
    try {
        parsed = arguments.empty() ? nlohmann::json::object()
                                   : nlohmann::json::parse(arguments);
    } catch (const std::exception &exception) {
        return error(std::string("无效的 todo_write 参数: ") +
                     exception.what());
    }
    if (!parsed.is_object() || !parsed.contains("todos") ||
        !parsed["todos"].is_array()) {
        return error("todo_write 需要数组参数 todos");
    }
    if (parsed["todos"].size() > 100) {
        return error("todos 最多 100 项");
    }
    std::vector<SessionTodoItem> items;
    items.reserve(parsed["todos"].size());
    for (const auto &entry : parsed["todos"]) {
        if (!entry.is_object() || !entry.contains("content") ||
            !entry["content"].is_string()) {
            return error("每个 todo 都需要字符串 content");
        }
        SessionTodoItem item;
        item.content = entry["content"].get<std::string>();
        if (item.content.empty()) {
            return error("todo content 不能为空");
        }
        if (item.content.size() > 2000) {
            return error("todo content 过长（最多 2000 字节）");
        }
        item.status = entry.value("status", std::string("pending"));
        if (item.status != "pending" &&
            item.status != "in_progress" &&
            item.status != "completed") {
            return error(
                "status 必须是 pending、in_progress 或 completed");
        }
        items.push_back(std::move(item));
    }
    const std::string session_id = store.current_id();
    if (session_id.empty() ||
        !store.set_session_todos(session_id, items)) {
        return error("不能保存待办清单");
    }
    nlohmann::json todos = nlohmann::json::array();
    for (const auto &item : items) {
        todos.push_back(nlohmann::json{{"content", item.content},
                                       {"status", item.status}});
    }
    return nlohmann::json{{"ok", true},
                          {"count", items.size()},
                          {"todos", std::move(todos)}}
        .dump();
}

std::string goal_tool_call(
    SessionStore &store, std::string_view name,
    std::string_view arguments) {
    nlohmann::json parsed;
    try {
        parsed = arguments.empty() ? nlohmann::json::object()
                                   : nlohmann::json::parse(arguments);
    } catch (const std::exception &error) {
        return goal_error(std::string("无效的 goal 参数: ") +
                          error.what());
    }
    if (!parsed.is_object()) {
        return goal_error("goal 参数必须是对象");
    }
    if (name == "create_goal") {
        if (!parsed.contains("objective") ||
            !parsed["objective"].is_string() ||
            parsed["objective"].get<std::string>().empty()) {
            return goal_error("create_goal 需要非空字符串 objective");
        }
        int max_rounds = 5;
        if (parsed.contains("max_goal_rounds")) {
            if (!parsed["max_goal_rounds"].is_number_integer()) {
                return goal_error("max_goal_rounds 必须是整数");
            }
            max_rounds =
                parsed["max_goal_rounds"].get<int>();
            if (max_rounds < 1 || max_rounds > 50) {
                return goal_error("max_goal_rounds 必须在 1..50 之间");
            }
        }
        const auto existing = read_goal(store);
        if (existing && existing->status != "completed") {
            return goal_error("当前会话已有未清除的目标；先完成或清除它");
        }
        const std::int64_t now = now_ms();
        Goal goal;
        goal.id = "goal-" + std::to_string(now) + "-" +
                  std::to_string(store.goal_setting().size());
        goal.objective = parsed["objective"].get<std::string>();
        goal.status = "active";
        goal.round = 0;
        goal.max_rounds = max_rounds;
        goal.revision = 1;
        goal.created_at = now;
        goal.updated_at = now;
        if (!write_goal(store, goal)) {
            return goal_error("目标保存失败");
        }
        return goal_result(goal).dump();
    }
    const auto existing = read_goal(store);
    if (name == "get_goal") {
        if (!existing) {
            return nlohmann::json{{"ok", true}, {"goal", nullptr}}.dump();
        }
        return goal_result(*existing).dump();
    }
    if (name == "update_goal") {
        if (!existing) {
            return goal_error("当前会话没有目标");
        }
        if (!parsed.contains("action") ||
            !parsed["action"].is_string()) {
            return goal_error("update_goal 需要字符串 action");
        }
        Goal goal = *existing;
        const std::string action =
            parsed["action"].get<std::string>();
        if (action == "edit") {
            bool changed = false;
            if (parsed.contains("objective")) {
                if (!parsed["objective"].is_string() ||
                    parsed["objective"].get<std::string>().empty()) {
                    return goal_error("objective 必须是非空字符串");
                }
                goal.objective =
                    parsed["objective"].get<std::string>();
                changed = true;
            }
            if (parsed.contains("max_goal_rounds")) {
                if (!parsed["max_goal_rounds"].is_number_integer()) {
                    return goal_error("max_goal_rounds 必须是整数");
                }
                const int value =
                    parsed["max_goal_rounds"].get<int>();
                if (value < 1 || value > 50) {
                    return goal_error(
                        "max_goal_rounds 必须在 1..50 之间");
                }
                goal.max_rounds = value;
                changed = true;
            }
            if (!changed) {
                return goal_error("edit 至少需要 objective 或 max_goal_rounds");
            }
        } else if (action == "pause") {
            if (goal.status == "completed") {
                return goal_error("已完成的目标不能暂停");
            }
            goal.status = "paused";
        } else if (action == "resume") {
            if (goal.status == "completed") {
                return goal_error("已完成的目标不能恢复");
            }
            goal.status = "active";
            goal.blocked_reason.clear();
        } else if (action == "complete") {
            goal.status = "completed";
            goal.blocked_reason.clear();
        } else if (action == "blocked") {
            if (!parsed.contains("blocked_reason") ||
                !parsed["blocked_reason"].is_string() ||
                parsed["blocked_reason"].get<std::string>().empty()) {
                return goal_error(
                    "blocked 需要非空字符串 blocked_reason");
            }
            goal.status = "blocked";
            goal.blocked_reason =
                parsed["blocked_reason"].get<std::string>();
        } else {
            return goal_error("未知 goal action");
        }
        goal.revision += 1;
        goal.updated_at = now_ms();
        if (!write_goal(store, goal)) {
            return goal_error("目标保存失败");
        }
        return goal_result(goal).dump();
    }
    return goal_error("未知 goal 工具");
}

std::string goal_continuation_prompt(const Goal &goal) {
    std::string prompt =
        "继续推进当前目标（第 " + std::to_string(goal.round) +
        "/" + std::to_string(goal.max_rounds) + " 轮）：\n" +
        goal.objective +
        "\n\n请继续采取实际行动。完成后调用 "
        "update_goal(action=\"complete\")；如果连续无法推进，调用 "
        "update_goal(action=\"blocked\", blocked_reason=\"...\")；"
        "只有确实需要用户在明确分支中选择时才调用 ask_user_question。";
    return prompt;
}

} // namespace jing
