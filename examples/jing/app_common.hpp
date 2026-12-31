#pragma once

// 景应用层共享纯工具函数（ARCH-1 拆分：从 main.cpp 匿名 namespace 移出供多 TU 共用）。
// 所有函数均为无状态纯函数或环境变量只读读取，无外部 ABI 影响。

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace jing::app {

std::string env_or(const char *name);
bool is_kimi_model(std::string_view model);
std::string base64_encode_main(std::string_view input);
std::optional<std::string> base64_decode_main(std::string_view input);

// Null-tolerant accessors for JSON coming from the remote session server
// (session.list/session.entries use null for absent parent_id etc.).
std::string json_string_field(const nlohmann::json &object, const char *key,
                              std::string_view fallback = {});
std::int64_t json_int_field(const nlohmann::json &object, const char *key,
                            std::int64_t fallback = 0);
bool json_bool_field(const nlohmann::json &object, const char *key,
                     bool fallback = false);

} // namespace jing::app
