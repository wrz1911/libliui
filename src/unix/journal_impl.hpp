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
    /*
     * Soft wall-clock limit for scanning entries. Zero disables the
     * limit; the default keeps operation_context bounded during journal
     * scans. The journal API calls themselves are not interruptible.
     */
    std::int64_t timeout_ms = 2000;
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
    std::string session_id;
    std::string turn_id;
    std::string request_id;
    std::string module;
};

struct JournalResult {
    std::vector<JournalEntry> entries;
    bool truncated = false;
    bool timed_out = false;
    std::string current_boot_id;
    std::string source = "journald";
    std::string log_file;
};

[[nodiscard]] std::expected<JournalResult, std::string>
query_journal(const JournalQuery &query);

[[nodiscard]] std::string
journal_result_json(const JournalResult &result);

} // namespace jing
