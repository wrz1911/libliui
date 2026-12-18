#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <vector>

namespace jing {

struct JournalQuery {
    std::string scope = "system";
    std::string boot;
    std::string since;
    std::string until;
    std::string unit;
    std::string comm;
    std::int32_t pid = 0;
    /*
     * Highest syslog priority to include: 0 (emerg) through 7 (debug);
     * -1 disables the filter.
     */
    std::int32_t priority = -1;
    std::string query;
    std::size_t limit = 50;
};

struct JournalEntry {
    std::uint64_t realtime_usec = 0;
    std::string timestamp;
    std::string boot_id;
    std::int32_t pid = 0;
    std::string comm;
    std::string system_unit;
    std::string user_unit;
    std::string identifier;
    std::int32_t priority = 6;
    std::string message;
    bool message_truncated = false;
};

struct JournalResult {
    std::vector<JournalEntry> entries;
    bool truncated = false;
    std::string current_boot_id;
};

[[nodiscard]] std::expected<JournalResult, std::string>
query_journal(const JournalQuery &query);

[[nodiscard]] std::string
journal_result_json(const JournalResult &result);

} // namespace jing
