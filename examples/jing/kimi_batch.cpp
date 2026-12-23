#include "kimi_batch.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "libliui/net/http.hpp"

namespace jing {
namespace {

std::string_view trim(std::string_view text) {
    while (!text.empty() &&
           std::isspace(static_cast<unsigned char>(text.front()))) {
        text.remove_prefix(1);
    }
    while (!text.empty() &&
           std::isspace(static_cast<unsigned char>(text.back()))) {
        text.remove_suffix(1);
    }
    return text;
}

bool valid_header_value(std::string_view value) {
    for (const char character : value) {
        if (character == '\r' || character == '\n' ||
            static_cast<unsigned char>(character) < 0x20) {
            return false;
        }
    }
    return true;
}

std::string api_url(const KimiBatchConfig &config, std::string_view path) {
    std::string base = std::string(trim(config.base_url));
    while (!base.empty() && base.back() == '/') {
        base.pop_back();
    }
    constexpr std::string_view chat_suffix = "/chat/completions";
    if (base.size() >= chat_suffix.size() &&
        base.compare(base.size() - chat_suffix.size(), chat_suffix.size(),
                     chat_suffix) == 0) {
        base.resize(base.size() - chat_suffix.size());
    }
    if (path.empty()) {
        return base;
    }
    if (path.front() != '/') {
        base.push_back('/');
    }
    base.append(path);
    return base;
}

std::string http_auth_headers(const KimiBatchConfig &config,
                              std::string content_type) {
    std::string headers = "Authorization: Bearer ";
    headers += config.api_key;
    headers += "\r\nContent-Type: ";
    headers += std::move(content_type);
    headers += "\r\nAccept: application/json\r\n";
    headers += "User-Agent: libliui-jing\r\n";
    return headers;
}

std::expected<libliui::net::Response, std::string>
perform_request(const KimiBatchConfig &config, std::string_view method,
                std::string_view path, std::string body = {},
                std::string content_type = "application/json") {
    if (config.api_key.empty()) {
        return std::unexpected(std::string(
            "未配置 Kimi API key：请在设置中填写 Kimi API key"));
    }
    if (!valid_header_value(config.api_key)) {
        return std::unexpected(
            std::string("Kimi API key 包含非法请求头字符"));
    }
    libliui::net::Request request;
    request.method = std::string(method);
    request.url = api_url(config, path);
    request.headers =
        http_auth_headers(config, std::move(content_type));
    request.body = std::move(body);
    request.timeout_ms =
        config.timeout_ms == 0 ? 60000 : config.timeout_ms;
    request.follow_redirects = false;
    auto response = libliui::net::perform(request);
    if (!response) {
        return std::unexpected(
            std::string("Kimi Batch 请求失败: ") +
            std::string(response.error().message));
    }
    return std::move(*response);
}

std::expected<nlohmann::json, std::string>
parse_json_response(const libliui::net::Response &response,
                    std::string_view what) {
    if (response.status_code < 200 || response.status_code >= 300) {
        std::string detail = response.body;
        if (detail.size() > 2000) {
            detail.resize(2000);
        }
        return std::unexpected(
            std::string(what) + " HTTP " +
            std::to_string(response.status_code) + ": " + detail);
    }
    try {
        auto parsed = nlohmann::json::parse(response.body);
        if (!parsed.is_object()) {
            return std::unexpected(std::string(what) +
                                   " 返回的不是 JSON 对象");
        }
        return parsed;
    } catch (const std::exception &error) {
        return std::unexpected(std::string(what) +
                              " 返回了无效 JSON: " + error.what());
    }
}

std::expected<nlohmann::json, std::string>
perform_json(const KimiBatchConfig &config, std::string_view method,
             std::string_view path, const nlohmann::json *body,
             std::string_view what) {
    std::string serialized;
    if (body != nullptr) {
        try {
            serialized = body->dump();
        } catch (const std::exception &error) {
            return std::unexpected(std::string("序列化 ") + std::string(what) +
                                   " 请求失败: " + error.what());
        }
    }
    auto response = perform_request(config, method, path,
                                    std::move(serialized));
    if (!response) {
        return std::unexpected(response.error());
    }
    return parse_json_response(*response, what);
}

std::string multipart_boundary() {
    return "----libliui-jing-kimi-batch-7MA4YWxkTrZu0gW";
}

std::expected<std::string, std::string>
upload_file(const KimiBatchConfig &config, std::string_view jsonl) {
    const std::string boundary = multipart_boundary();
    std::string body;
    body += "--" + boundary +
            "\r\nContent-Disposition: form-data; name=\"purpose\"\r\n\r\n"
            "batch\r\n";
    body += "--" + boundary +
            "\r\nContent-Disposition: form-data; name=\"file\"; "
            "filename=\"batch.jsonl\"\r\n"
            "Content-Type: application/jsonl\r\n\r\n";
    body.append(jsonl);
    body += "\r\n--" + boundary + "--\r\n";
    auto response = perform_request(
        config, "POST", "/files", std::move(body),
        "multipart/form-data; boundary=" + boundary);
    if (!response) {
        return std::unexpected(response.error());
    }
    auto parsed = parse_json_response(*response, "Kimi 文件上传");
    if (!parsed) {
        return std::unexpected(parsed.error());
    }
    if (!parsed->contains("id") || !(*parsed)["id"].is_string() ||
        (*parsed)["id"].get<std::string>().empty()) {
        return std::unexpected(
            std::string("Kimi 文件上传响应缺少 id"));
    }
    return (*parsed)["id"].get<std::string>();
}

std::expected<std::string, std::string>
file_content(const KimiBatchConfig &config, std::string_view file_id) {
    if (file_id.empty()) {
        return {};
    }
    auto response = perform_request(
        config, "GET",
        "/files/" + std::string(file_id) + "/content", {},
        "application/json");
    if (!response) {
        return std::unexpected(response.error());
    }
    if (response->status_code < 200 || response->status_code >= 300) {
        std::string detail = response->body;
        if (detail.size() > 2000) {
            detail.resize(2000);
        }
        return std::unexpected(
            std::string("Kimi 文件下载 HTTP ") +
            std::to_string(response->status_code) + ": " + detail);
    }
    return response->body;
}

std::int64_t integer_field(const nlohmann::json &value,
                           std::string_view key) {
    if (!value.is_object() || !value.contains(key) ||
        !value[key].is_number_integer()) {
        return 0;
    }
    return std::max<std::int64_t>(0, value[key].get<std::int64_t>());
}

void add_usage(nlohmann::json &usage, const nlohmann::json &source) {
    usage["prompt_tokens"] =
        usage.value("prompt_tokens", std::int64_t{0}) +
        integer_field(source, "prompt_tokens");
    usage["completion_tokens"] =
        usage.value("completion_tokens", std::int64_t{0}) +
        integer_field(source, "completion_tokens");
    usage["total_tokens"] =
        usage.value("total_tokens", std::int64_t{0}) +
        integer_field(source, "total_tokens");
    if (source.contains("prompt_tokens_details") &&
        source["prompt_tokens_details"].is_object()) {
        const auto &details = source["prompt_tokens_details"];
        usage["cached_prompt_tokens"] =
            usage.value("cached_prompt_tokens", std::int64_t{0}) +
            integer_field(details, "cached_tokens");
        usage["cache_write_prompt_tokens"] =
            usage.value("cache_write_prompt_tokens", std::int64_t{0}) +
            integer_field(details, "cache_write_tokens");
    } else {
        usage["cached_prompt_tokens"] =
            usage.value("cached_prompt_tokens", std::int64_t{0}) +
            integer_field(source, "prompt_cache_hit_tokens");
    }
    if (source.contains("completion_tokens_details") &&
        source["completion_tokens_details"].is_object()) {
        usage["reasoning_tokens"] =
            usage.value("reasoning_tokens", std::int64_t{0}) +
            integer_field(source["completion_tokens_details"],
                          "reasoning_tokens");
    }
}

} // namespace

std::expected<std::string, std::string>
build_kimi_batch_jsonl(const nlohmann::json &requests,
                       std::string_view default_model) {
    if (!requests.is_array() || requests.empty()) {
        return std::unexpected(std::string("requests 必须是非空数组"));
    }
    std::string output;
    std::size_t number = 0;
    for (const auto &item : requests) {
        if (!item.is_object()) {
            return std::unexpected(
                std::string("requests 的每一项必须是对象"));
        }
        ++number;
        nlohmann::json line;
        if (item.contains("body") && item["body"].is_object()) {
            line = item;
            line["body"] = item["body"];
        } else {
            line["body"] = item;
        }
        if (!line.contains("custom_id") ||
            !line["custom_id"].is_string() ||
            line["custom_id"].get<std::string>().empty()) {
            line["custom_id"] = "jing-" + std::to_string(number);
        }
        if (!line.contains("method") || !line["method"].is_string()) {
            line["method"] = "POST";
        }
        if (!line.contains("url") || !line["url"].is_string()) {
            line["url"] = "/v1/chat/completions";
        }
        auto &body = line["body"];
        if (body.contains("stream")) {
            body.erase("stream");
        }
        if (body.contains("stream_options")) {
            body.erase("stream_options");
        }
        if ((!body.contains("model") || !body["model"].is_string() ||
             body["model"].get<std::string>().empty()) &&
            !default_model.empty()) {
            body["model"] = std::string(default_model);
        }
        if (!body.contains("model") || !body["model"].is_string() ||
            body["model"].get<std::string>().empty()) {
            return std::unexpected(
                std::string("requests[") + std::to_string(number - 1) +
                "] 缺少 body.model");
        }
        output += line.dump();
        output.push_back('\n');
    }
    return output;
}

nlohmann::json summarize_kimi_batch_output(std::string_view output) {
    nlohmann::json summary = {
        {"batch", true},
        {"billing_multiplier", 0.6},
        {"total", 0},
        {"succeeded", 0},
        {"failed", 0},
        {"usage",
         {{"prompt_tokens", 0},
          {"completion_tokens", 0},
          {"total_tokens", 0},
          {"cached_prompt_tokens", 0},
          {"cache_write_prompt_tokens", 0}}},
    };
    std::string_view remaining = output;
    while (!remaining.empty()) {
        const std::size_t newline = remaining.find('\n');
        const std::string_view line =
            newline == std::string_view::npos
                ? remaining
                : remaining.substr(0, newline);
        remaining =
            newline == std::string_view::npos
                ? std::string_view{}
                : remaining.substr(newline + 1);
        if (trim(line).empty()) {
            continue;
        }
        nlohmann::json parsed;
        try {
            parsed = nlohmann::json::parse(line.begin(), line.end());
        } catch (...) {
            summary["total"] = summary["total"].get<std::int64_t>() + 1;
            summary["failed"] = summary["failed"].get<std::int64_t>() + 1;
            continue;
        }
        if (!parsed.is_object()) {
            continue;
        }
        summary["total"] = summary["total"].get<std::int64_t>() + 1;
        bool ok = true;
        if (parsed.contains("error") && !parsed["error"].is_null()) {
            ok = false;
        }
        if (parsed.contains("response") && parsed["response"].is_object()) {
            const auto &response = parsed["response"];
            const std::int64_t status =
                integer_field(response, "status_code");
            if (status != 0 && (status < 200 || status >= 300)) {
                ok = false;
            }
            if (response.contains("body") &&
                response["body"].is_object() &&
                response["body"].contains("usage") &&
                response["body"]["usage"].is_object()) {
                add_usage(summary["usage"], response["body"]["usage"]);
            }
        } else if (parsed.contains("body") &&
                   parsed["body"].is_object() &&
                   parsed["body"].contains("usage") &&
                   parsed["body"]["usage"].is_object()) {
            add_usage(summary["usage"], parsed["body"]["usage"]);
        }
        summary[ok ? "succeeded" : "failed"] =
            summary[ok ? "succeeded" : "failed"].get<std::int64_t>() + 1;
    }
    return summary;
}

std::expected<nlohmann::json, std::string>
kimi_batch_submit(const KimiBatchConfig &config, std::string_view jsonl,
                  std::string_view completion_window) {
    if (trim(jsonl).empty()) {
        return std::unexpected(std::string("Batch 输入 JSONL 为空"));
    }
    auto file = upload_file(config, jsonl);
    if (!file) {
        return std::unexpected(file.error());
    }
    const std::string window =
        completion_window.empty() ? "24h"
                                  : std::string(completion_window);
    nlohmann::json request = {
        {"input_file_id", *file},
        {"endpoint", "/v1/chat/completions"},
        {"completion_window", window},
    };
    auto result = perform_json(config, "POST", "/batches", &request,
                               "Kimi Batch 创建");
    if (!result) {
        return std::unexpected(result.error());
    }
    if (!result->contains("id") || !(*result)["id"].is_string()) {
        return std::unexpected(
            std::string("Kimi Batch 创建响应缺少 id"));
    }
    return result;
}

std::expected<nlohmann::json, std::string>
kimi_batch_status(const KimiBatchConfig &config,
                  std::string_view batch_id) {
    if (trim(batch_id).empty()) {
        return std::unexpected(std::string("batch_id 不能为空"));
    }
    return perform_json(config, "GET",
                        "/batches/" + std::string(trim(batch_id)),
                        nullptr, "Kimi Batch 查询");
}

std::expected<nlohmann::json, std::string>
kimi_batch_results(const KimiBatchConfig &config,
                   std::string_view batch_id) {
    auto batch = kimi_batch_status(config, batch_id);
    if (!batch) {
        return std::unexpected(batch.error());
    }
    if (!batch->contains("status") || !(*batch)["status"].is_string()) {
        return std::unexpected(
            std::string("Kimi Batch 响应缺少 status"));
    }
    const std::string status = (*batch)["status"].get<std::string>();
    std::string output_file_id;
    std::string error_file_id;
    if (batch->contains("output_file_id") &&
        (*batch)["output_file_id"].is_string()) {
        output_file_id =
            (*batch)["output_file_id"].get<std::string>();
    }
    if (batch->contains("error_file_id") &&
        (*batch)["error_file_id"].is_string()) {
        error_file_id =
            (*batch)["error_file_id"].get<std::string>();
    }
    if (output_file_id.empty()) {
        return std::unexpected(
            "Kimi Batch 尚未产出结果（status=" + status + "）");
    }
    auto output_result = file_content(config, output_file_id);
    if (!output_result) {
        return std::unexpected(output_result.error());
    }
    std::string error_output;
    if (!error_file_id.empty()) {
        auto error_result = file_content(config, error_file_id);
        if (!error_result) {
            return std::unexpected(error_result.error());
        }
        error_output = std::move(*error_result);
    }
    nlohmann::json result =
        summarize_kimi_batch_output(*output_result);
    result["batch_id"] = (*batch)["id"];
    result["status"] = status;
    result["output"] = *output_result;
    if (!error_output.empty()) {
        result["error_output"] = error_output;
    }
    return result;
}

} // namespace jing
