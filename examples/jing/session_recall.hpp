#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "session_store.hpp"

namespace jing {

/* JSON response helpers shared by Agent tools and World commands. */
[[nodiscard]] std::string
session_search_json(const SessionStore &store, std::string_view query,
                    std::optional<std::string_view> session_id,
                    std::size_t limit);

[[nodiscard]] std::string
session_read_json(const SessionStore &store, std::string_view session_id,
                  std::uint64_t after_seq, std::size_t limit);

[[nodiscard]] std::string
artifact_read_json(const SessionStore &store,
                   std::string_view artifact_id, std::uint64_t offset,
                   std::uint64_t max_bytes);

} // namespace jing
