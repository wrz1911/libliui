#include "memory_service.hpp"

#include "journal_query.hpp"
#include "session_store.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace jing {
namespace {

std::string dump_json(const nlohmann::json &value) {
    return value.dump(
        -1, ' ', false,
        nlohmann::json::error_handler_t::replace);
}

std::string error_json(std::string_view message) {
    return dump_json(
        nlohmann::json{{"ok", false}, {"error", message}});
}

std::string truncate_utf8(std::string value, std::size_t limit) {
    if (value.size() <= limit) {
        return value;
    }
    std::size_t cut = limit;
    while (cut > 0 &&
           (static_cast<unsigned char>(value[cut]) & 0xC0u) ==
               0x80u) {
        --cut;
    }
    value.resize(cut);
    return value;
}

std::string lower_copy(std::string_view value) {
    std::string result(value);
    for (char &character : result) {
        character = static_cast<char>(
            std::tolower(static_cast<unsigned char>(character)));
    }
    return result;
}

std::string channel_name(Entry::Channel channel) {
    switch (channel) {
        case Entry::Channel::conversation:
            return "conversation";
        case Entry::Channel::system:
            return "system";
    }
    return "conversation";
}

std::string kind_name(Entry::Kind kind) {
    switch (kind) {
        case Entry::Kind::user:
            return "user";
        case Entry::Kind::assistant:
            return "assistant";
        case Entry::Kind::process:
            return "process";
        case Entry::Kind::tool:
            return "tool";
        case Entry::Kind::error:
            return "error";
    }
    return "assistant";
}

std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

nlohmann::json operation_json(const Operation &operation) {
    return nlohmann::json{
        {"ref", "operation:" + std::to_string(operation.id)},
        {"id", operation.id},
        {"session_id", operation.session_id},
        {"call_id", operation.call_id},
        {"tool", operation.tool},
        {"command", truncate_utf8(operation.command, 1000)},
        {"args", truncate_utf8(operation.args, 1000)},
        {"workspace_root", operation.workspace_root},
        {"cwd", operation.cwd},
        {"started_at", operation.started_at},
        {"finished_at",
         operation.finished_at > 0
             ? nlohmann::json(operation.finished_at)
             : nlohmann::json(nullptr)},
        {"event_seq", operation.event_seq},
        {"result_seq",
         operation.result_seq > 0
             ? nlohmann::json(operation.result_seq)
             : nlohmann::json(nullptr)},
        {"boot_id", operation.boot_id},
        {"pid", operation.pid},
    };
}

nlohmann::json backup_json(const BackupInfo &backup) {
    std::error_code error;
    const bool target_exists =
        !backup.target.empty() &&
        std::filesystem::exists(backup.target, error) && !error;
    return nlohmann::json{
        {"ref", "backup:" + std::to_string(backup.id)},
        {"id", backup.id},
        {"kind", backup.kind},
        {"ref_value", backup.ref},
        {"source", backup.source},
        {"target", backup.target},
        {"message", backup.message},
        {"session_id", backup.session_id},
        {"created_at", backup.created_at},
        {"origin", backup.origin},
        {"turn_anchor_seq", backup.turn_anchor_seq},
        {"verified_at", backup.verified_at},
        {"verification", backup.verification},
        {"deleted_at", backup.deleted_at},
        {"deletion_note", backup.deletion_note},
        {"target_exists", target_exists},
    };
}

} // namespace

std::string memory_search_json(const SessionStore &store,
                               std::string_view query,
                               std::size_t limit) {
    if (query.empty()) {
        return error_json("query 不能为空");
    }
    const std::size_t capped =
        std::clamp<std::size_t>(limit, 1, 100);
    nlohmann::json events = nlohmann::json::array();
    for (const auto &hit :
         store.search(query, std::nullopt, capped)) {
        events.push_back(nlohmann::json{
            {"ref", "event:" + hit.session_id + ":" +
                        std::to_string(hit.seq)},
            {"session_id", hit.session_id},
            {"seq", hit.seq},
            {"timestamp", hit.timestamp},
            {"channel", hit.channel},
            {"kind", hit.kind},
            {"title", hit.title},
            {"snippet", hit.snippet},
            {"score", hit.score},
        });
    }
    nlohmann::json operations = nlohmann::json::array();
    for (const auto &operation :
         store.search_operations(query, "", 0, 0, capped)) {
        operations.push_back(operation_json(operation));
    }
    nlohmann::json backups = nlohmann::json::array();
    const std::string needle = lower_copy(query);
    std::size_t backup_count = 0;
    for (const auto &backup : store.recent_backups(1000)) {
        const std::string haystack = lower_copy(
            backup.kind + "\n" + backup.ref + "\n" +
            backup.source + "\n" + backup.target + "\n" +
            backup.message + "\n" + backup.session_id);
        if (haystack.find(needle) == std::string::npos) {
            continue;
        }
        if (backup_count >= capped) {
            break;
        }
        backups.push_back(backup_json(backup));
        ++backup_count;
    }
    const std::size_t event_count = events.size();
    const std::size_t operation_count = operations.size();
    const std::size_t backup_hits = backups.size();
    return dump_json(nlohmann::json{
        {"ok", true},
        {"query", query},
        {"events", std::move(events)},
        {"operations", std::move(operations)},
        {"backups", std::move(backups)},
        {"counts",
         {{"events", event_count},
          {"operations", operation_count},
          {"backups", backup_hits}}},
    });
}

std::string operation_context_json(const SessionStore &store,
                                   std::uint64_t operation_id,
                                   std::size_t journal_limit) {
    const auto operation = store.operation_by_id(operation_id);
    if (!operation) {
        return error_json("找不到该操作");
    }
    nlohmann::json events = nlohmann::json::array();
    if (!operation->session_id.empty()) {
        const std::uint64_t after =
            operation->event_seq > 1
                ? operation->event_seq - 1
                : 0;
        const std::size_t limit =
            std::clamp<std::size_t>(
                operation->result_seq > operation->event_seq
                    ? operation->result_seq -
                              operation->event_seq + 3
                    : 8,
                1, 20);
        for (const auto &entry : store.read_entries(
                 operation->session_id, after, limit)) {
            events.push_back(nlohmann::json{
                {"ref", "event:" + operation->session_id + ":" +
                            std::to_string(entry.id)},
                {"seq", entry.id},
                {"timestamp", entry.timestamp},
                {"channel", channel_name(entry.channel)},
                {"kind", kind_name(entry.kind)},
                {"title", entry.title},
                {"text", truncate_utf8(entry.text, 2000)},
                {"text_truncated", entry.text.size() > 2000},
                {"artifact_id",
                 entry.artifact_id.empty()
                     ? nlohmann::json(nullptr)
                     : nlohmann::json(entry.artifact_id)},
            });
        }
    }
    nlohmann::json backups = nlohmann::json::array();
    for (const auto &link : store.backup_links(
             operation->session_id, operation->call_id)) {
        if (const auto backup = store.backup(link.backup_id)) {
            backups.push_back(nlohmann::json{
                {"role", link.role},
                {"linked_at", link.created_at},
                {"backup", backup_json(*backup)},
            });
        }
    }
    nlohmann::json journal;
    const std::size_t capped_journal =
        std::clamp<std::size_t>(journal_limit, 1, 100);
    JournalQuery query;
    query.scope = "all";
    query.boot = operation->boot_id.empty()
                     ? "current"
                     : operation->boot_id;
    const std::int64_t started = operation->started_at;
    const std::int64_t finished =
        operation->finished_at > 0 ? operation->finished_at
                                   : now_ms();
    if (started > 0) {
        query.since = std::to_string(
            std::max<std::int64_t>(0, started - 2000));
    }
    query.until =
        std::to_string(std::max<std::int64_t>(started, finished) +
                       2000);
    query.limit = capped_journal;
    auto queried = query_journal(query);
    if (queried) {
        try {
            journal = nlohmann::json::parse(
                journal_result_json(*queried));
        } catch (const std::exception &error) {
            journal = nlohmann::json{
                {"error", error.what()}};
        }
    } else {
        journal = nlohmann::json{{"error", queried.error()}};
    }
    return dump_json(nlohmann::json{
        {"ok", true},
        {"operation", operation_json(*operation)},
        {"events", std::move(events)},
        {"backups", std::move(backups)},
        {"journal", std::move(journal)},
    });
}

} // namespace jing
