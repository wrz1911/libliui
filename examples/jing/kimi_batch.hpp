#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace jing {

struct KimiBatchConfig {
    std::string base_url = "https://api.moonshot.cn/v1";
    std::string api_key;
    std::uint32_t timeout_ms = 60000;
};

// Builds the JSONL input for Kimi's Batch API. Each item may be either a
// Chat Completions body or a complete {custom_id, method, url, body} line.
// Streaming is removed because Batch results are returned as a file.
[[nodiscard]] std::expected<std::string, std::string>
build_kimi_batch_jsonl(const nlohmann::json &requests,
                       std::string_view default_model = {});

// Summarizes a Batch output JSONL: request success/failure counts and the
// normalized prompt/completion/cached/cache-write usage. Batch billing is
// 60% of the standard price for the supported Kimi models.
[[nodiscard]] nlohmann::json
summarize_kimi_batch_output(std::string_view output);

// Uploads the JSONL, creates a batch with endpoint=/v1/chat/completions,
// and returns the created batch object (including its id and status).
[[nodiscard]] std::expected<nlohmann::json, std::string>
kimi_batch_submit(const KimiBatchConfig &config, std::string_view jsonl,
                  std::string_view completion_window = "24h");

[[nodiscard]] std::expected<nlohmann::json, std::string>
kimi_batch_status(const KimiBatchConfig &config,
                  std::string_view batch_id);

// Downloads the completed batch output and optional error file, returning a
// summary plus the raw output strings. Output artifacts are stored by the
// caller when its tool store is available.
[[nodiscard]] std::expected<nlohmann::json, std::string>
kimi_batch_results(const KimiBatchConfig &config,
                   std::string_view batch_id);

} // namespace jing
