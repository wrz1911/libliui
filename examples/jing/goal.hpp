#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace jing {

class SessionStore;

struct Goal {
    std::string id;
    std::string objective;
    std::string status = "active";
    std::string blocked_reason;
    int round = 0;
    int max_rounds = 5;
    int revision = 1;
    std::int64_t created_at = 0;
    std::int64_t updated_at = 0;
};

[[nodiscard]] std::optional<Goal> read_goal(const SessionStore &store);
bool write_goal(SessionStore &store, const Goal &goal);
[[nodiscard]] std::int64_t goal_now_ms();
[[nodiscard]] std::string goal_to_json(const Goal &goal);
[[nodiscard]] std::string goal_tool_call(
    SessionStore &store, std::string_view name, std::string_view arguments);
[[nodiscard]] std::string goal_continuation_prompt(const Goal &goal);
// Per-session todo list tools (todo_write replaces the list, todo_read
// returns it) backed by SessionStore::session_todos.
[[nodiscard]] std::string todo_tool_call(
    SessionStore &store, std::string_view name, std::string_view arguments);

} // namespace jing
