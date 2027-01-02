#include "session_recall.hpp"
#include <libliui/core/base64.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <string>
#include <string_view>

namespace jing {
namespace {

std::string base64_encode(std::string_view input) {
    return libliui::base64::encode(input);
}

bool valid_utf8(std::string_view text) {
    std::size_t index = 0;
    while (index < text.size()) {
        const unsigned char first =
            static_cast<unsigned char>(text[index]);
        if (first < 0x80) {
            ++index;
            continue;
        }
        std::size_t extra = 0;
        if ((first & 0xE0u) == 0xC0u) {
            extra = 1;
        } else if ((first & 0xF0u) == 0xE0u) {
            extra = 2;
        } else if ((first & 0xF8u) == 0xF0u) {
            extra = 3;
        } else {
            return false;
        }
        if (index + extra >= text.size()) {
            return false;
        }
        for (std::size_t offset = 1; offset <= extra; ++offset) {
            if ((static_cast<unsigned char>(
                     text[index + offset]) &
                 0xC0u) != 0x80u) {
                return false;
            }
        }
        index += extra + 1;
    }
    return true;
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
    value += "…";
    return value;
}

std::string dump_json(const nlohmann::json &value) {
    try {
        return value.dump(2, ' ', false,
                          nlohmann::json::error_handler_t::replace);
    } catch (...) {
        return R"({"error":"json serialization failed"})";
    }
}

std::string channel_name(Entry::Channel channel) {
    return channel == Entry::Channel::system ? "system"
                                             : "conversation";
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

nlohmann::json entry_json(const Entry &entry) {
    nlohmann::json item = nlohmann::json::object();
    item["seq"] = entry.id;
    item["timestamp"] = entry.timestamp;
    item["channel"] = channel_name(entry.channel);
    item["kind"] = kind_name(entry.kind);
    item["title"] = entry.title;
    item["text"] = entry.text;
    if (!entry.artifact_id.empty()) {
        item["artifact_id"] = entry.artifact_id;
    }
    return item;
}

bool entries_equal(const Entry &left, const Entry &right) {
    return left.id == right.id &&
           left.timestamp == right.timestamp &&
           left.channel == right.channel &&
           left.kind == right.kind &&
           left.title == right.title &&
           left.text == right.text &&
           left.artifact_id == right.artifact_id;
}

std::string_view trim_view(std::string_view value) {
    while (!value.empty() &&
           std::isspace(static_cast<unsigned char>(value.front()))) {
        value.remove_prefix(1);
    }
    while (!value.empty() &&
           std::isspace(static_cast<unsigned char>(value.back()))) {
        value.remove_suffix(1);
    }
    return value;
}

std::int64_t now_unix_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

} // namespace

std::expected<std::int64_t, std::string>
parse_session_time(std::string_view input, bool end_of_range) {
    const std::string_view value = trim_view(input);
    if (value.empty()) {
        return std::unexpected("时间不能为空");
    }
    if (value == "now") {
        return now_unix_ms();
    }
    if (value.front() == '@') {
        unsigned long long seconds = 0;
        const std::string_view digits = value.substr(1);
        const auto [end, error] = std::from_chars(
            digits.data(), digits.data() + digits.size(), seconds);
        if (error != std::errc() ||
            end != digits.data() + digits.size()) {
            return std::unexpected("无效的 Unix 秒时间");
        }
        return static_cast<std::int64_t>(seconds) * 1000;
    }
    bool relative = false;
    bool plus = false;
    std::size_t digit_begin = 0;
    if (value.front() == '-' || value.front() == '+') {
        plus = value.front() == '+';
        digit_begin = 1;
    }
    std::size_t digit_end = digit_begin;
    while (digit_end < value.size() &&
           std::isdigit(
               static_cast<unsigned char>(value[digit_end]))) {
        ++digit_end;
    }
    if (digit_end > digit_begin) {
        if (digit_end == value.size()) {
            relative = digit_begin > 0;
        } else if (digit_end + 1 == value.size() &&
                   (value.back() == 's' || value.back() == 'm' ||
                    value.back() == 'h' || value.back() == 'd' ||
                    value.back() == 'w')) {
            relative = true;
        }
    }
    if (relative) {
        unsigned long long amount = 0;
        const auto [end, error] = std::from_chars(
            value.data() + digit_begin, value.data() + digit_end,
            amount);
        if (error != std::errc() ||
            end != value.data() + digit_end) {
            return std::unexpected("无效的相对时间");
        }
        unsigned long long multiplier = 1000;
        if (digit_end < value.size()) {
            switch (value.back()) {
                case 's':
                    multiplier = 1000;
                    break;
                case 'm':
                    multiplier = 60 * 1000;
                    break;
                case 'h':
                    multiplier = 3600 * 1000;
                    break;
                case 'd':
                    multiplier = 86400 * 1000;
                    break;
                case 'w':
                    multiplier = 604800 * 1000;
                    break;
                default:
                    break;
            }
        }
        const std::int64_t delta =
            static_cast<std::int64_t>(amount * multiplier);
        const std::int64_t now = now_unix_ms();
        return plus ? now + delta : now - delta;
    }
    bool all_digits = !value.empty();
    for (const char character : value) {
        if (!std::isdigit(
                static_cast<unsigned char>(character))) {
            all_digits = false;
            break;
        }
    }
    if (all_digits) {
        unsigned long long number = 0;
        const auto [end, error] = std::from_chars(
            value.data(), value.data() + value.size(), number);
        if (error != std::errc() ||
            end != value.data() + value.size()) {
            return std::unexpected("无效的 Unix 时间");
        }
        // 12+ digits are milliseconds; shorter values are Unix seconds.
        if (value.size() >= 12) {
            return static_cast<std::int64_t>(number);
        }
        return static_cast<std::int64_t>(number) * 1000;
    }
    std::string text(value);
    std::replace(text.begin(), text.end(), 'T', ' ');
    const bool has_time = text.find(':') != std::string::npos;
    const bool has_seconds =
        std::count(text.begin(), text.end(), ':') >= 2;
    std::tm timestamp{};
    const char *format = has_time
                             ? (has_seconds ? "%Y-%m-%d %H:%M:%S"
                                            : "%Y-%m-%d %H:%M")
                             : "%Y-%m-%d";
    char *parsed_end = ::strptime(text.c_str(), format, &timestamp);
    if (parsed_end == nullptr) {
        return std::unexpected(
            "无效的时间；支持 -15m、now、Unix 秒/毫秒或 YYYY-MM-DD HH:MM:SS");
    }
    while (*parsed_end != '\0' &&
           std::isspace(static_cast<unsigned char>(*parsed_end))) {
        ++parsed_end;
    }
    if (*parsed_end != '\0') {
        return std::unexpected("时间尾部有多余内容");
    }
    if (!has_time && end_of_range) {
        timestamp.tm_hour = 23;
        timestamp.tm_min = 59;
        timestamp.tm_sec = 59;
    }
    timestamp.tm_isdst = -1;
    const std::time_t seconds = ::mktime(&timestamp);
    if (seconds == static_cast<std::time_t>(-1)) {
        return std::unexpected("不能转换时间");
    }
    return static_cast<std::int64_t>(seconds) * 1000;
}

std::string session_search_json(const SessionStore &store,
                                std::string_view query,
                                std::optional<std::string_view> session_id,
                                std::size_t limit, std::int64_t since_ms,
                                std::int64_t until_ms,
                                std::string_view channel,
                                std::string_view kind) {
    nlohmann::json result = nlohmann::json::object();
    nlohmann::json hits = nlohmann::json::array();
    try {
        for (const SessionSearchHit &hit :
             store.search(query, session_id, limit, since_ms, until_ms,
                          channel, kind)) {
            nlohmann::json item = nlohmann::json::object();
            item["session_id"] = hit.session_id;
            item["seq"] = hit.seq;
            item["timestamp"] = hit.timestamp;
            item["channel"] = hit.channel;
            item["kind"] = hit.kind;
            item["title"] = hit.title;
            item["snippet"] = hit.snippet;
            item["score"] = hit.score;
            hits.push_back(std::move(item));
        }
    } catch (...) {
        result["error"] = "session search failed";
        return dump_json(result);
    }
    result["query"] = std::string(query);
    if (session_id && !session_id->empty()) {
        result["session_id"] = std::string(*session_id);
    }
    if (since_ms > 0) {
        result["since_ms"] = since_ms;
    }
    if (until_ms > 0) {
        result["until_ms"] = until_ms;
    }
    result["hits"] = std::move(hits);
    return dump_json(result);
}

std::string session_read_json(const SessionStore &store,
                              std::string_view session_id,
                              std::uint64_t after_seq,
                              std::size_t limit) {
    nlohmann::json result = nlohmann::json::object();
    nlohmann::json entries = nlohmann::json::array();
    std::uint64_t next_after_seq = after_seq;
    const std::vector<Entry> batch =
        store.read_entries(session_id, after_seq, limit);
    for (const Entry &entry : batch) {
        nlohmann::json item = nlohmann::json::object();
        item["seq"] = entry.id;
        item["timestamp"] = entry.timestamp;
        item["channel"] = channel_name(entry.channel);
        item["kind"] = kind_name(entry.kind);
        item["title"] = entry.title;
        item["text"] = entry.text;
        if (!entry.artifact_id.empty()) {
            item["artifact_id"] = entry.artifact_id;
        }
        next_after_seq = entry.id;
        entries.push_back(std::move(item));
    }
    // One extra indexed probe tells the caller whether another page
    // follows (remote-session mirrors page until has_more is false).
    const bool has_more =
        !batch.empty() &&
        !store.read_entries(session_id, next_after_seq, 1).empty();
    result["session_id"] = std::string(session_id);
    result["after_seq"] = after_seq;
    result["has_more"] = has_more;
    result["next_after_seq"] = next_after_seq;
    result["entries"] = std::move(entries);
    return dump_json(result);
}

std::string session_compare_json(const SessionStore &store,
                                 std::string_view session_a,
                                 std::string_view session_b,
                                 std::size_t limit) {
    nlohmann::json result = nlohmann::json::object();
    result["ok"] = true;
    result["session_a"] = std::string(session_a);
    result["session_b"] = std::string(session_b);
    if (session_a.empty() || session_b.empty()) {
        result["ok"] = false;
        result["error"] = "session_a 和 session_b 不能为空";
        return dump_json(result);
    }
    limit = std::clamp<std::size_t>(limit == 0 ? 50 : limit, 1, 200);
    constexpr std::size_t event_limit = 10000;
    const auto left = store.read_entries(session_a, 0, event_limit);
    const auto right = store.read_entries(session_b, 0, event_limit);
    std::size_t common = 0;
    while (common < left.size() && common < right.size() &&
           entries_equal(left[common], right[common])) {
        ++common;
    }
    nlohmann::json only_a = nlohmann::json::array();
    nlohmann::json only_b = nlohmann::json::array();
    for (std::size_t index = common;
         index < left.size() && only_a.size() < limit; ++index) {
        only_a.push_back(entry_json(left[index]));
    }
    for (std::size_t index = common;
         index < right.size() && only_b.size() < limit; ++index) {
        only_b.push_back(entry_json(right[index]));
    }
    result["common_prefix"] = common;
    result["events_a"] = left.size();
    result["events_b"] = right.size();
    result["diverged"] =
        common < std::min(left.size(), right.size());
    result["only_a"] = std::move(only_a);
    result["only_b"] = std::move(only_b);
    result["truncated"] =
        left.size() > common + limit || right.size() > common + limit;
    return dump_json(result);
}

std::string session_merge_json(SessionStore &store,
                               std::string_view source_id,
                               std::string_view target_id,
                               std::optional<std::int64_t> from_seq,
                               std::optional<std::int64_t> to_seq,
                               std::size_t limit) {
    nlohmann::json result = nlohmann::json::object();
    result["source_id"] = std::string(source_id);
    result["target_id"] = std::string(target_id);
    if (source_id.empty() || target_id.empty()) {
        result["error"] = "source_id 和 target_id 不能为空";
        return dump_json(result);
    }
    if (source_id == target_id) {
        result["error"] = "source_id 和 target_id 不能相同";
        return dump_json(result);
    }
    limit = std::clamp<std::size_t>(limit == 0 ? 200 : limit, 1, 1000);
    constexpr std::size_t event_limit = 10000;
    const auto source = store.read_entries(source_id, 0, event_limit);
    const auto target = store.read_entries(target_id, 0, event_limit);
    std::size_t begin = 0;
    if (from_seq) {
        const auto lower = std::lower_bound(
            source.begin(), source.end(), *from_seq,
            [](const Entry &entry, std::int64_t seq) {
                return entry.id < static_cast<std::uint64_t>(seq);
            });
        begin = static_cast<std::size_t>(lower - source.begin());
    } else {
        while (begin < source.size() && begin < target.size() &&
               entries_equal(source[begin], target[begin])) {
            ++begin;
        }
    }
    std::size_t end = source.size();
    if (to_seq) {
        const auto upper = std::upper_bound(
            source.begin(), source.end(), *to_seq,
            [](std::int64_t seq, const Entry &entry) {
                return seq < static_cast<std::int64_t>(entry.id);
            });
        end = static_cast<std::size_t>(upper - source.begin());
    }
    if (begin > end) {
        result["error"] = "from_seq 不能晚于 to_seq";
        return dump_json(result);
    }
    std::vector<Entry> to_merge;
    for (std::size_t index = begin;
         index < end && to_merge.size() < limit; ++index) {
        Entry item = source[index];
        // read_entries 对大文本返回 preview，合并时按 artifact_id 补回全文，避免只合并预览
        if (!item.artifact_id.empty()) {
            auto full = store.read_artifact(item.artifact_id, 0, 64u * 1024u * 1024u);
            if (full.has_value() && !full->empty()) {
                item.text = std::move(*full);
            }
        }
        to_merge.push_back(std::move(item));
    }
    std::size_t merged = 0;
    if (!to_merge.empty() &&
        !store.merge_events_atomic(target_id, to_merge, source_id, &merged)) {
        // 单事务整体回滚，绝不留半截合并结果
        result["error"] = "合并事件失败（已整体回滚，无部分写入）";
        result["merged"] = 0;
        return dump_json(result);
    }
    result["ok"] = true;
    result["merged"] = merged;
    result["history_synced"] = true;
    result["source_events"] = source.size();
    result["target_events"] = target.size();
    result["start_seq"] = begin < source.size()
                              ? source[begin].id
                              : static_cast<std::uint64_t>(0);
    result["truncated"] = begin + merged < end;
    return dump_json(result);
}

std::string artifact_read_json(const SessionStore &store,
                               std::string_view artifact_id,
                               std::uint64_t offset,
                               std::uint64_t max_bytes) {
    nlohmann::json result = nlohmann::json::object();
    const auto bytes =
        store.read_artifact(artifact_id, offset, max_bytes);
    if (!bytes) {
        result["error"] = bytes.error();
        return dump_json(result);
    }
    const auto info = store.artifact_info(artifact_id);
    const std::uint64_t total = info ? info->size : offset + bytes->size();
    result["artifact_id"] = std::string(artifact_id);
    result["offset"] = offset;
    result["bytes"] = bytes->size();
    result["total_bytes"] = total;
    result["media_type"] = info ? info->media_type
                                : std::string("application/octet-stream");
    result["eof"] = offset + bytes->size() >= total;
    if (valid_utf8(*bytes)) {
        result["encoding"] = "utf8";
        result["data"] = *bytes;
    } else {
        result["encoding"] = "base64";
        result["data_base64"] = base64_encode(*bytes);
    }
    return dump_json(result);
}

std::string operation_search_json(const SessionStore &store,
                                  std::string_view query,
                                  std::string_view workspace,
                                  std::int64_t since_ms,
                                  std::int64_t until_ms,
                                  std::size_t limit) {
    nlohmann::json result = nlohmann::json::object();
    const auto operations = store.search_operations(
        query, workspace, since_ms, until_ms, limit);
    nlohmann::json items = nlohmann::json::array();
    for (const jing::Operation &operation : operations) {
        const bool args_truncated = operation.args.size() > 2048;
        nlohmann::json item = {
            {"id", operation.id},
            {"session_id", operation.session_id},
            {"call_id", operation.call_id},
            {"tool", operation.tool},
            {"command", operation.command},
            {"args", truncate_utf8(operation.args, 2048)},
            {"args_truncated", args_truncated},
            {"workspace_root", operation.workspace_root},
            {"cwd", operation.cwd},
            {"started_at", operation.started_at},
            {"finished_at",
             operation.finished_at > 0
                 ? nlohmann::json(operation.finished_at)
                 : nlohmann::json(nullptr)},
            {"event_seq", operation.event_seq},
            {"result_seq", operation.result_seq},
            {"boot_id", operation.boot_id},
            {"pid", operation.pid},
        };
        items.push_back(std::move(item));
    }
    result["operations"] = std::move(items);
    result["count"] = operations.size();
    return dump_json(result);
}

} // namespace jing
