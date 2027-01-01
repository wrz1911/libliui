#include "memory_service.hpp"

#include "journal_query.hpp"
#include "session_store.hpp"
#include "file_provider.hpp"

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
        case Entry::Kind::meta:
            return "meta";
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
        {"exec_host_kind", operation.exec_host_kind},
        {"exec_host_id", operation.exec_host_id},
        {"exec_hostname", operation.exec_hostname},
        {"exec_boot_id", operation.exec_boot_id},
    };
}

nlohmann::json backup_json(const BackupInfo &backup) {
    std::error_code error;
    const bool target_exists =
        !backup.target.empty() &&
        std::filesystem::exists(backup.target, error) && !error;
    return nlohmann::json{
        {"ref", "backup:" + std::to_string(backup.id)},
        {"stable_ref", "backup:" + std::to_string(backup.id)},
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

nlohmann::json operation_context_core_json(
    const SessionStore &store, const Operation &operation) {
    nlohmann::json events = nlohmann::json::array();
    if (!operation.session_id.empty()) {
        const std::uint64_t after =
            operation.event_seq > 1 ? operation.event_seq - 1 : 0;
        const std::size_t limit =
            std::clamp<std::size_t>(
                operation.result_seq > operation.event_seq
                    ? operation.result_seq - operation.event_seq + 3
                    : 8,
                1, 20);
        for (const auto &entry : store.read_entries(
                 operation.session_id, after, limit)) {
            events.push_back(nlohmann::json{
                {"ref", "event:" + operation.session_id + ":" +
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
             operation.session_id, operation.call_id)) {
        if (const auto backup = store.backup(link.backup_id)) {
            backups.push_back(nlohmann::json{
                {"role", link.role},
                {"linked_at", link.created_at},
                {"backup", backup_json(*backup)},
            });
        }
    }
    return nlohmann::json{
        {"ok", true},
        {"operation", operation_json(operation)},
        {"events", std::move(events)},
        {"backups", std::move(backups)},
    };
}

nlohmann::json operation_context_journal_json(
    const Operation &operation, std::size_t journal_limit) {
    const std::size_t capped =
        std::clamp<std::size_t>(journal_limit, 1, 100);
    // Only query the local journal when the operation ran on this host.
    // A remote unixd operation's journal lives on that machine; falling
    // back to the local journal (as older builds did via boot_id) would
    // attribute unrelated local entries to it. Rows written before
    // execution-host attribution existed are "unknown" and fail closed too.
    // A remote host whose machine-id equals ours (localhost unixd) counts
    // as local because it shares our journal.
    const std::string local_id = local_machine_id();
    const bool same_host =
        operation.exec_host_kind == "local" ||
        (!operation.exec_host_id.empty() && !local_id.empty() &&
         operation.exec_host_id == local_id);
    if (!same_host) {
        nlohmann::json unavailable = nlohmann::json::object();
        unavailable["available"] = false;
        unavailable["reason"] =
            operation.exec_host_kind == "remote"
                ? "该操作在远端主机执行，本机 journal 不包含其日志（未接入远端 journal）"
                : "该操作没有执行主机归因（旧数据），不能安全地关联本机 journal";
        unavailable["exec_host_kind"] = operation.exec_host_kind;
        unavailable["exec_host_id"] = operation.exec_host_id;
        unavailable["exec_hostname"] = operation.exec_hostname;
        unavailable["exec_boot_id"] = operation.exec_boot_id;
        return unavailable;
    }
    JournalQuery query;
    query.scope = "all";
    query.boot = operation.boot_id.empty()
                     ? "current"
                     : operation.boot_id;
    const std::int64_t started = operation.started_at;
    const std::int64_t finished =
        operation.finished_at > 0 ? operation.finished_at
                                  : now_ms();
    if (started > 0) {
        query.since = std::to_string(
            std::max<std::int64_t>(0, started - 2000));
    }
    query.until =
        std::to_string(std::max<std::int64_t>(started, finished) +
                       2000);
    query.limit = capped;
    auto queried = query_journal(query);
    if (queried) {
        try {
            nlohmann::json parsed = nlohmann::json::parse(
                journal_result_json(*queried));
            parsed["available"] = true;
            return parsed;
        } catch (const std::exception &error) {
            return nlohmann::json{{"available", false},
                                  {"error", error.what()}};
        }
    }
    return nlohmann::json{{"available", false},
                          {"error", queried.error()}};
}

} // namespace

std::string memory_search_json(const SessionStore &store,
                               std::string_view query,
                               std::size_t limit, std::int64_t since_ms,
                               std::int64_t until_ms) {
    if (query.empty() && since_ms == 0 && until_ms == 0) {
        return error_json("query 不能为空");
    }
    if (since_ms > 0 && until_ms > 0 && since_ms > until_ms) {
        return error_json("since 不能晚于 until");
    }
    const std::size_t capped =
        std::clamp<std::size_t>(limit, 1, 100);
    nlohmann::json events = nlohmann::json::array();
    for (const auto &hit : store.search(query, std::nullopt, capped,
                                        since_ms, until_ms)) {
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
    for (const auto &operation : store.search_operations(
             query, "", since_ms, until_ms, capped)) {
        operations.push_back(operation_json(operation));
    }
    nlohmann::json backups = nlohmann::json::array();
    bool backup_has_more = false;
    for (const auto &backup : store.search_backups(
             query, "", 0, capped, backup_has_more, since_ms,
             until_ms)) {
        backups.push_back(backup_json(backup));
    }
    (void)backup_has_more;
    nlohmann::json notes = nlohmann::json::array();
    if (!query.empty()) {
        for (const auto &note : store.search_memory_notes(
                 query, capped, since_ms, until_ms)) {
            notes.push_back(nlohmann::json{
                {"ref", "note:" + std::to_string(note.id)},
                {"id", note.id},
                {"text", truncate_utf8(note.text, 400)},
                {"session_id", note.session_id},
                {"created_at", note.created_at},
            });
        }
    }
    const std::size_t event_count = events.size();
    const std::size_t operation_count = operations.size();
    const std::size_t backup_hits = backups.size();
    const std::size_t note_count = notes.size();
    return dump_json(nlohmann::json{
        {"ok", true},
        {"query", query},
        {"events", std::move(events)},
        {"operations", std::move(operations)},
        {"backups", std::move(backups)},
        {"notes", std::move(notes)},
        {"counts",
         {{"events", event_count},
          {"operations", operation_count},
          {"backups", backup_hits},
          {"notes", note_count}}},
    });
}

std::string memory_note_json(SessionStore &store,
                             std::string_view arguments) {
    nlohmann::json parsed;
    try {
        parsed = arguments.empty() ? nlohmann::json::object()
                                   : nlohmann::json::parse(arguments);
    } catch (const std::exception &error) {
        return error_json(std::string("无效的 memory_note 参数: ") +
                          error.what());
    }
    if (!parsed.is_object()) {
        return error_json("memory_note 参数必须是对象");
    }
    const std::string action = parsed.value("action", std::string{});
    if (action == "add") {
        if (!parsed.contains("text") || !parsed["text"].is_string() ||
            parsed["text"].get<std::string>().empty()) {
            return error_json("action=add 需要非空字符串 text");
        }
        const std::string text = parsed["text"].get<std::string>();
        if (text.size() > 64u * 1024u) {
            return error_json("text 过长（最多 64 KiB）");
        }
        const auto id =
            store.add_memory_note(text, store.current_id());
        if (!id) {
            return error_json("不能保存记忆");
        }
        return dump_json(nlohmann::json{
            {"ok", true}, {"action", "add"}, {"id", *id}});
    }
    if (action == "list") {
        std::size_t limit = 50;
        if (parsed.contains("limit")) {
            if (!parsed["limit"].is_number_integer()) {
                return error_json("limit 必须是整数");
            }
            const auto value = parsed["limit"].get<std::int64_t>();
            if (value < 1 || value > 200) {
                return error_json("limit 必须在 1..200 之间");
            }
            limit = static_cast<std::size_t>(value);
        }
        nlohmann::json notes = nlohmann::json::array();
        for (const auto &note : store.list_memory_notes(limit)) {
            std::string text = note.text;
            if (text.size() > 4000) {
                text = truncate_utf8(std::move(text), 4000);
                text += "…[已截断]";
            }
            notes.push_back(nlohmann::json{
                {"id", note.id},
                {"text", std::move(text)},
                {"session_id", note.session_id},
                {"created_at", note.created_at},
                {"updated_at", note.updated_at}});
        }
        return dump_json(nlohmann::json{
            {"ok", true}, {"action", "list"}, {"notes", std::move(notes)}});
    }
    if (action == "delete") {
        if (!parsed.contains("id") ||
            !parsed["id"].is_number_integer()) {
            return error_json("action=delete 需要整数 id");
        }
        const auto id = parsed["id"].get<std::int64_t>();
        if (id <= 0) {
            return error_json("id 必须是正整数");
        }
        const bool deleted =
            store.delete_memory_note(static_cast<std::uint64_t>(id));
        return dump_json(nlohmann::json{{"ok", true},
                                        {"action", "delete"},
                                        {"id", id},
                                        {"deleted", deleted}});
    }
    return error_json("action 必须是 add、list 或 delete");
}

ToolResultPreview tool_result_preview(SessionStore &store,
                                      std::string_view name,
                                      std::string_view result) {
    // TL-06：统一内联预算阈值 24000（与 shell_result_text 对齐），8K~24K 工具输出不再被砍成 1200+800。
    constexpr std::size_t preview_threshold = 24000;
    constexpr std::size_t head_chars = 1200;
    constexpr std::size_t tail_chars = 800;
    ToolResultPreview out;
    // 已是标准 JSON 折叠格式（含 artifact_id 与 preview_head）直接放行，绝不二次处理。
    if (result.starts_with('{') &&
        result.find("\"artifact_id\"") != std::string_view::npos &&
        result.find("\"preview_head\"") != std::string_view::npos) {
        return out;
    }
    // 上游 shell_result_text 已一次定型并附 "artifact_id: <id>"：只提取已有 artifact id 封装为标准 JSON 引用格式，
    // 绝不重复 put_artifact（全链路仅 1 份 blob），也保持 preview_head/preview_tail 引用格式供模型/下游识别。
    if (const std::size_t ap = result.find("\nartifact_id: ");
        ap != std::string_view::npos) {
        const std::size_t line_end = result.find('\n', ap + 13);
        const std::string aid = std::string(result.substr(
            ap + 13, (line_end == std::string_view::npos ? result.size() : line_end) - (ap + 13)));
        if (!aid.empty()) {
            constexpr std::size_t hp = 4096;
            constexpr std::size_t tp = 3072;
            std::size_t hc = std::min(hp, result.size());
            while (hc > 0 && hc < result.size() &&
                   (static_cast<unsigned char>(result[hc]) & 0xC0u) == 0x80u) {
                --hc;
            }
            std::size_t ts = result.size() > tp ? result.size() - tp : 0;
            while (ts < result.size() &&
                   (static_cast<unsigned char>(result[ts]) & 0xC0u) == 0x80u) {
                ++ts;
            }
            out.folded = true;
            out.kept_chars = hc + (result.size() - ts);
            out.json = dump_json(nlohmann::json{
                {"exit_code", 0},
                {"truncated", true},
                {"tool", std::string(name)},
                {"full_chars", result.size()},
                {"artifact_id", aid},
                {"preview_head", result.substr(0, hc)},
                {"preview_tail", result.substr(ts)},
                {"note", "完整工具结果已一次定型保存为唯一 artifact；用 artifact_read(artifact_id, offset, max_bytes) 分段读取。"},
            });
            return out;
        }
    }
    // 未定型文本按统一 24K 内联预算：未超预算（含 8K~24K）原样保留不折叠。
    if (result.size() <= preview_threshold) {
        return out;
    }
    static constexpr std::string_view bounded_reads[] = {
        "artifact_read", "session_read", "fs_read", "fs_list",
        "fs_stat", "fs_open", "fs_write", "fs_edit", "fs_truncate",
        "fs_sync", "fs_close", "process_list", "process_inspect",
        "process_tree", "desktop_windows", "desktop_observe",
        "desktop_control_status", "backup_inspect", "backup_status",
        "backup_search", "recovery_preview", "memory_status",
        "memory_search", "session_search", "operation_search",
        "operation_context", "journal_query", "shell_jobs",
        "list_timers", "todo_read", "todo_write", "memory_note",
    };
    for (const std::string_view bounded : bounded_reads) {
        if (name == bounded) {
            return out;
        }
    }
    const auto artifact = store.put_artifact(result, "text/plain");
    if (!artifact) {
        return out;
    }
    std::size_t head_cut = std::min(head_chars, result.size());
    while (head_cut > 0 && head_cut < result.size() &&
           (static_cast<unsigned char>(result[head_cut]) & 0xC0u) ==
               0x80u) {
        --head_cut;
    }
    std::size_t tail_start = result.size() > tail_chars
                                 ? result.size() - tail_chars
                                 : 0;
    while (tail_start < result.size() &&
           (static_cast<unsigned char>(result[tail_start]) & 0xC0u) ==
               0x80u) {
        ++tail_start;
    }
    out.folded = true;
    out.kept_chars = head_cut + (result.size() - tail_start);
    out.json = dump_json(nlohmann::json{
        {"truncated", true},
        {"tool", std::string(name)},
        {"full_chars", result.size()},
        {"artifact_id", artifact->id},
        {"preview_head", result.substr(0, head_cut)},
        {"preview_tail", result.substr(tail_start)},
        {"note",
         "完整工具结果已保存为 artifact；需要时用 "
         "artifact_read(artifact_id, offset, max_bytes) 分段读取"
         "（默认每次 8192 字节）。"},
    });
    return out;
}

std::string memory_status_json(const SessionStore &store) {
    const StorageStats stats = store.storage_stats();
    return dump_json(nlohmann::json{
        {"ok", true},
        {"sessions", stats.session_count},
        {"events",
         {{"count", stats.event_count},
          {"text_bytes", stats.event_text_bytes}}},
        {"operations",
         {{"count", stats.operation_count},
          {"text_bytes", stats.operation_text_bytes}}},
        {"artifacts",
         {{"count", stats.artifact_count},
          {"bytes", stats.artifact_bytes},
          {"limit_bytes", stats.artifact_limit_bytes},
          {"over_limit", stats.artifacts_over_limit}}},
        {"database",
         {{"main_bytes", stats.database_bytes},
          {"wal_bytes", stats.wal_bytes},
          {"shm_bytes", stats.shm_bytes},
          {"total_bytes", stats.database_total_bytes},
          {"limit_bytes", stats.database_limit_bytes},
          {"sqlite_cache_bytes", stats.sqlite_cache_bytes},
          {"sqlite_mmap_bytes", stats.sqlite_mmap_bytes},
          {"over_limit", stats.database_over_limit}}},
        {"archive",
         {{"database_bytes", stats.archive_database_bytes},
          {"blob_bytes", stats.archive_blob_bytes},
          {"sessions", stats.archived_sessions},
          {"events", stats.archived_events},
          {"operations", stats.archived_operations}}},
        {"free_bytes", stats.free_bytes},
        {"degraded",
         stats.database_over_limit || stats.artifacts_over_limit},
    });
}

std::string operation_context_json(const SessionStore &store,
                                   std::uint64_t operation_id,
                                   std::size_t journal_limit) {
    const auto operation = store.operation_by_id(operation_id);
    if (!operation) {
        return error_json("找不到该操作");
    }
    auto result = operation_context_core_json(store, *operation);
    result["journal"] =
        operation_context_journal_json(*operation, journal_limit);
    return dump_json(result);
}

std::string operation_context_json(const SessionStore &store,
                                   std::uint64_t operation_id,
                                   std::size_t journal_limit,
                                   std::string_view journal_json) {
    const auto operation = store.operation_by_id(operation_id);
    if (!operation) {
        return error_json("找不到该操作");
    }
    auto result = operation_context_core_json(store, *operation);
    if (journal_json.empty()) {
        result["journal"] =
            operation_context_journal_json(*operation, journal_limit);
    } else {
        try {
            result["journal"] =
                nlohmann::json::parse(journal_json);
        } catch (const std::exception &error) {
            result["journal"] =
                nlohmann::json{{"error", error.what()}};
        }
    }
    return dump_json(result);
}

std::string operation_context_with_provider_json(
    const SessionStore &store, std::uint64_t operation_id,
    std::size_t journal_limit, const FileProvider *provider) {
    const auto operation = store.operation_by_id(operation_id);
    if (!operation) {
        return error_json("找不到该操作");
    }
    auto result = operation_context_core_json(store, *operation);
    if (operation->exec_host_kind == "remote" && provider != nullptr &&
        !provider->uses_local_paths()) {
        nlohmann::json arguments = nlohmann::json::object();
        arguments["scope"] = "all";
        arguments["boot"] = !operation->exec_boot_id.empty()
                                ? operation->exec_boot_id
                                : (!operation->boot_id.empty()
                                       ? operation->boot_id
                                       : "current");
        arguments["limit"] = std::clamp<std::size_t>(journal_limit, 1, 100);
        arguments["timeout_ms"] = 2000;
        const std::int64_t started = operation->started_at;
        const std::int64_t finished = operation->finished_at > 0
                                          ? operation->finished_at
                                          : now_ms();
        if (started > 0) {
            arguments["since"] = std::to_string(
                std::max<std::int64_t>(0, started - 2000));
        }
        arguments["until"] = std::to_string(
            std::max<std::int64_t>(started, finished) + 2000);
        auto queried = provider->process_request("journal.query",
                                                 arguments.dump());
        if (queried) {
            try {
                auto journal = nlohmann::json::parse(*queried);
                journal["available"] = true;
                journal["exec_host_kind"] = operation->exec_host_kind;
                journal["exec_host_id"] = operation->exec_host_id;
                journal["exec_hostname"] = operation->exec_hostname;
                journal["exec_boot_id"] = operation->exec_boot_id;
                result["journal"] = std::move(journal);
            } catch (const std::exception &error) {
                result["journal"] = nlohmann::json{
                    {"available", false},
                    {"reason", error.what()},
                };
            }
        } else {
            result["journal"] = nlohmann::json{
                {"available", false},
                {"reason", queried.error().message},
                {"exec_host_kind", operation->exec_host_kind},
                {"exec_host_id", operation->exec_host_id},
                {"exec_hostname", operation->exec_hostname},
                {"exec_boot_id", operation->exec_boot_id},
            };
        }
    } else {
        result["journal"] =
            operation_context_journal_json(*operation, journal_limit);
    }
    return dump_json(result);
}

std::string operation_journal_json(const Operation &operation,
                                   std::size_t journal_limit) {
    return dump_json(
        operation_context_journal_json(operation, journal_limit));
}

} // namespace jing
