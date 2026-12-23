#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

#include "session_store.hpp"

namespace jing {

/* Parses a time bound for session recall into Unix epoch milliseconds.
 * Accepts "now", relative offsets ("-30m", "2h", "-1d", "-1w"), "@<unix
 * seconds>", plain Unix seconds or milliseconds, "YYYY-MM-DD" and
 * "YYYY-MM-DD HH:MM[:SS]" (local time; a date-only bound given as `until`
 * covers the whole day). */
[[nodiscard]] std::expected<std::int64_t, std::string>
parse_session_time(std::string_view input, bool end_of_range = false);

/* JSON response helpers shared by Agent tools and World commands.
 * since_ms/until_ms (Unix epoch ms, 0 = open end) restrict the search to a
 * time window; with an empty query they list the events in the window. */
[[nodiscard]] std::string
session_search_json(const SessionStore &store, std::string_view query,
                    std::optional<std::string_view> session_id,
                    std::size_t limit, std::int64_t since_ms = 0,
                    std::int64_t until_ms = 0,
                    std::string_view channel = {},
                    std::string_view kind = {});

[[nodiscard]] std::string
session_read_json(const SessionStore &store, std::string_view session_id,
                  std::uint64_t after_seq, std::size_t limit);

[[nodiscard]] std::string
session_compare_json(const SessionStore &store,
                     std::string_view session_a,
                     std::string_view session_b,
                     std::size_t limit = 50);

[[nodiscard]] std::string
session_merge_json(SessionStore &store,
                   std::string_view source_id,
                   std::string_view target_id,
                   std::optional<std::int64_t> from_seq,
                   std::optional<std::int64_t> to_seq,
                   std::size_t limit = 200);

[[nodiscard]] std::string
artifact_read_json(const SessionStore &store,
                   std::string_view artifact_id, std::uint64_t offset,
                   std::uint64_t max_bytes);

[[nodiscard]] std::string
operation_search_json(const SessionStore &store,
                      std::string_view query,
                      std::string_view workspace,
                      std::int64_t since_ms, std::int64_t until_ms,
                      std::size_t limit);

} // namespace jing
