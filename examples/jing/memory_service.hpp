#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace jing {

class SessionStore;

/*
 * Unified read-only recall over session events, structured operations and
 * backup references. Returns compact hits with stable refs; detailed
 * content is available through session_read, operation_context and
 * backup_inspect.
 */
[[nodiscard]] std::string
memory_search_json(const SessionStore &store, std::string_view query,
                   std::size_t limit = 20);

/*
 * Assemble one operation, its nearby session events, linked backups and
 * the systemd journal window around its execution. Journal text is
 * external, untrusted data.
 */
[[nodiscard]] std::string
operation_context_json(const SessionStore &store,
                       std::uint64_t operation_id,
                       std::size_t journal_limit = 20);

} // namespace jing
