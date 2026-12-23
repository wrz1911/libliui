#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace jing {

class SessionStore;
struct Operation;

/*
 * Unified read-only recall over session events, structured operations and
 * backup references. Returns compact hits with stable refs; detailed
 * content is available through session_read, operation_context and
 * backup_inspect. since_ms/until_ms (Unix epoch ms, 0 = open end) restrict
 * all three categories to the window; with an empty query and a window the
 * events/operations/backups in it are listed.
 */
[[nodiscard]] std::string
memory_search_json(const SessionStore &store, std::string_view query,
                   std::size_t limit = 20, std::int64_t since_ms = 0,
                   std::int64_t until_ms = 0);

/*
 * Read-only hot-storage accounting: database/event/operation/artifact sizes,
 * configured limits, free disk space and whether new artifact writes are
 * degraded.
 */
[[nodiscard]] std::string
memory_status_json(const SessionStore &store);

/*
 * Model-history folding for large tool results (shared by the GUI and the
 * RPC server so both modes give the model the same view): results over
 * 8 KiB are stored as a text artifact and replaced by a head+tail preview
 * plus artifact_id. Bounded, parameter-controlled reads (fs_read, fs_list,
 * artifact_read, session_read, searches, ...) are never folded.
 */
struct ToolResultPreview {
    bool folded = false;
    std::size_t kept_chars = 0;
    std::string json;
};
[[nodiscard]] ToolResultPreview
tool_result_preview(SessionStore &store, std::string_view name,
                    std::string_view result);

/*
 * Long-term note tool (memory_note): action=add stores text, action=list
 * returns saved notes, action=delete removes one by id. Notes are shared
 * across sessions and also matched by memory_search.
 */
[[nodiscard]] std::string
memory_note_json(SessionStore &store, std::string_view arguments);

/*
 * Assemble one operation, its nearby session events, linked backups and
 * the systemd journal window around its execution. Journal text is
 * external, untrusted data.
 */
[[nodiscard]] std::string
operation_context_json(const SessionStore &store,
                       std::uint64_t operation_id,
                       std::size_t journal_limit = 20);

/*
 * Same context with a journal payload computed by the caller. The four
 * argument form lets callers release the store lock before querying the
 * systemd journal.
 */
[[nodiscard]] std::string
operation_context_json(const SessionStore &store,
                       std::uint64_t operation_id,
                       std::size_t journal_limit,
                       std::string_view journal_json);

[[nodiscard]] std::string
operation_journal_json(const Operation &operation,
                       std::size_t journal_limit = 20);

class FileProvider;

/* Remote-aware context: only a remote operation with an explicit remote
 * provider queries that host through unixd; other operations retain the local
 * or fail-closed behavior. */
[[nodiscard]] std::string
operation_context_with_provider_json(const SessionStore &store,
                                     std::uint64_t operation_id,
                                     std::size_t journal_limit,
                                     const FileProvider *provider);

} // namespace jing
