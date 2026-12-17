#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace jing {

struct Entry {
    enum class Kind {
        user,
        assistant,
        tool,
        error,
    };

    enum class Channel {
        conversation,
        system,
    };

    Kind kind = Kind::assistant;
    Channel channel = Channel::conversation;
    std::uint64_t id = 0;
    std::string title;
    std::string text;
};

struct SessionSummary {
    std::string id;
    std::string title;
    std::int64_t created_at = 0;
    std::int64_t updated_at = 0;
    std::size_t entry_count = 0;
};

/*
 * Append-only, per-session transcript store.
 *
 * The active session keeps its entries and Agent history in memory. Session
 * switching reads one small JSONL file and the current Agent history file;
 * metadata is kept per session so the sidebar does not need to load every
 * transcript. This is the callback path for session recall.
 */
class SessionStore {
public:
    static std::expected<SessionStore, std::string>
    open(std::string_view root);

    SessionStore(SessionStore &&) noexcept = default;
    SessionStore &operator=(SessionStore &&) noexcept = default;
    SessionStore(const SessionStore &) = delete;
    SessionStore &operator=(const SessionStore &) = delete;

    [[nodiscard]] const std::vector<SessionSummary> &
    sessions() const noexcept {
        return summaries_;
    }
    [[nodiscard]] const std::vector<Entry> &entries() const noexcept {
        return entries_;
    }
    [[nodiscard]] const std::filesystem::path &root() const noexcept {
        return root_;
    }
    [[nodiscard]] const std::string &current_id() const noexcept {
        return current_id_;
    }
    [[nodiscard]] const std::string &current_title() const noexcept {
        return current_title_;
    }
    [[nodiscard]] const nlohmann::json &agent_history() const noexcept {
        return history_;
    }
    [[nodiscard]] std::int64_t created_at() const noexcept {
        return created_at_;
    }
    [[nodiscard]] std::int64_t updated_at() const noexcept {
        return updated_at_;
    }
    [[nodiscard]] bool has_current() const noexcept {
        return !current_id_.empty();
    }

    bool create_new();
    bool switch_to(std::string_view id);
    bool append(Entry::Channel channel, Entry::Kind kind,
                std::string title, std::string text);
    bool set_agent_history(nlohmann::json history);
    bool save_agent_history();

private:
    SessionStore() = default;

    void reload_sessions();
    void update_current_summary();
    bool write_meta();
    bool write_history();
    bool load_current(std::string_view id);

    std::filesystem::path root_;
    std::filesystem::path sessions_dir_;
    std::vector<SessionSummary> summaries_;
    std::vector<Entry> entries_;
    nlohmann::json history_ = nlohmann::json::array();
    std::string current_id_;
    std::string current_title_ = "新对话";
    std::int64_t created_at_ = 0;
    std::int64_t updated_at_ = 0;
    std::uint64_t next_entry_id_ = 1;
};

} // namespace jing
