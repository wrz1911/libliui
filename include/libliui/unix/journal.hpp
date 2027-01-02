#pragma once
// Inline C++ convenience wrapper over libliui_unix journal C ABI.

#include <cstdint>
#include <expected>
#include <string>
#include <vector>

#include "libliui/unix/journal.h"
#include "libliui/unix/unix.h"

namespace libliui::unix {

struct JournalQuery {
    std::string scope = "system";
    std::string boot;
    std::string since;
    std::string until;
    std::string unit;
    std::string comm;
    std::string query;
    std::int32_t pid = 0;
    std::int32_t priority = -1;
    std::size_t limit = 50;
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

inline std::string copy_and_destroy(char *text) {
    std::string out = text != nullptr ? text : "";
    if (text != nullptr) libliui_unix_text_destroy(text);
    return out;
}

inline std::expected<JournalResult, std::string>
query_journal(const JournalQuery &q) {
    libliui_unix_journal_query cq{};
    cq.scope = q.scope.c_str();
    cq.boot = q.boot.c_str();
    cq.since = q.since.c_str();
    cq.until = q.until.c_str();
    cq.unit = q.unit.c_str();
    cq.comm = q.comm.c_str();
    cq.query = q.query.c_str();
    cq.pid = q.pid;
    cq.priority = q.priority;
    cq.limit = q.limit;
    cq.timeout_ms = q.timeout_ms;
    libliui_unix_journal_result cr{};
    char *err = nullptr;
    const libliui_result rc = libliui_unix_journal_query_run(&cq, &cr, &err);
    if (rc != LIBLIUI_RESULT_OK) {
        return std::unexpected(copy_and_destroy(err));
    }
    JournalResult out;
    out.truncated = cr.truncated;
    out.timed_out = cr.timed_out;
    out.current_boot_id = cr.current_boot_id != nullptr ? cr.current_boot_id : "";
    out.source = cr.source != nullptr ? cr.source : "journald";
    out.log_file = cr.log_file != nullptr ? cr.log_file : "";
    out.entries.reserve(cr.count);
    for (size_t i = 0; i < cr.count; ++i) {
        const auto &e = cr.entries[i];
        JournalEntry je;
        je.realtime_usec = e.realtime_usec;
        je.timestamp = e.timestamp != nullptr ? e.timestamp : "";
        je.boot_id = e.boot_id != nullptr ? e.boot_id : "";
        je.pid = e.pid;
        je.comm = e.comm != nullptr ? e.comm : "";
        je.system_unit = e.system_unit != nullptr ? e.system_unit : "";
        je.user_unit = e.user_unit != nullptr ? e.user_unit : "";
        je.identifier = e.identifier != nullptr ? e.identifier : "";
        je.priority = e.priority;
        je.message = e.message != nullptr ? e.message : "";
        je.message_truncated = e.message_truncated;
        je.session_id = e.session_id != nullptr ? e.session_id : "";
        je.turn_id = e.turn_id != nullptr ? e.turn_id : "";
        je.request_id = e.request_id != nullptr ? e.request_id : "";
        je.module = e.module != nullptr ? e.module : "";
        out.entries.push_back(std::move(je));
    }
    libliui_unix_journal_result_destroy(&cr);
    return out;
}

inline std::string journal_result_json(const JournalResult &r) {
    libliui_unix_journal_result cr{};
    cr.count = r.entries.size();
    std::vector<libliui_unix_journal_entry> entries(r.entries.size());
    for (size_t i = 0; i < r.entries.size(); ++i) {
        const auto &s = r.entries[i];
        auto &d = entries[i];
        d.realtime_usec = s.realtime_usec;
        d.pid = s.pid;
        d.priority = s.priority;
        d.message_truncated = s.message_truncated;
        d.timestamp = const_cast<char *>(s.timestamp.c_str());
        d.boot_id = const_cast<char *>(s.boot_id.c_str());
        d.comm = const_cast<char *>(s.comm.c_str());
        d.system_unit = const_cast<char *>(s.system_unit.c_str());
        d.user_unit = const_cast<char *>(s.user_unit.c_str());
        d.identifier = const_cast<char *>(s.identifier.c_str());
        d.message = const_cast<char *>(s.message.c_str());
        d.session_id = const_cast<char *>(s.session_id.c_str());
        d.turn_id = const_cast<char *>(s.turn_id.c_str());
        d.request_id = const_cast<char *>(s.request_id.c_str());
        d.module = const_cast<char *>(s.module.c_str());
    }
    cr.entries = entries.empty() ? nullptr : entries.data();
    cr.truncated = r.truncated;
    cr.timed_out = r.timed_out;
    cr.current_boot_id = const_cast<char *>(r.current_boot_id.c_str());
    cr.source = const_cast<char *>(r.source.c_str());
    cr.log_file = const_cast<char *>(r.log_file.c_str());
    char *json = nullptr;
    if (libliui_unix_journal_result_json(&cr, &json) != LIBLIUI_RESULT_OK) {
        return "{}";
    }
    return copy_and_destroy(json);
}

} // namespace libliui::unix
