#include "session_recall.hpp"

#include <nlohmann/json.hpp>

#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>

namespace jing {
namespace {

std::string base64_encode(std::string_view input) {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string output;
    output.reserve((input.size() + 2) / 3 * 4);
    std::size_t index = 0;
    while (index + 2 < input.size()) {
        const unsigned a =
            static_cast<unsigned char>(input[index++]);
        const unsigned b =
            static_cast<unsigned char>(input[index++]);
        const unsigned c =
            static_cast<unsigned char>(input[index++]);
        output.push_back(alphabet[a >> 2]);
        output.push_back(alphabet[((a & 0x03u) << 4) | (b >> 4)]);
        output.push_back(alphabet[((b & 0x0fu) << 2) | (c >> 6)]);
        output.push_back(alphabet[c & 0x3fu]);
    }
    if (index < input.size()) {
        const unsigned a =
            static_cast<unsigned char>(input[index++]);
        output.push_back(alphabet[a >> 2]);
        if (index < input.size()) {
            const unsigned b =
                static_cast<unsigned char>(input[index]);
            output.push_back(alphabet[((a & 0x03u) << 4) | (b >> 4)]);
            output.push_back(alphabet[(b & 0x0fu) << 2]);
        } else {
            output.push_back(alphabet[(a & 0x03u) << 4]);
        }
        output.push_back('=');
        output.push_back('=');
    }
    return output;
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
    }
    return "assistant";
}

} // namespace

std::string session_search_json(const SessionStore &store,
                                std::string_view query,
                                std::optional<std::string_view> session_id,
                                std::size_t limit) {
    nlohmann::json result = nlohmann::json::object();
    nlohmann::json hits = nlohmann::json::array();
    try {
        for (const SessionSearchHit &hit :
             store.search(query, session_id, limit)) {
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
    result["hits"] = std::move(hits);
    return dump_json(result);
}

std::string session_read_json(const SessionStore &store,
                              std::string_view session_id,
                              std::uint64_t after_seq,
                              std::size_t limit) {
    nlohmann::json result = nlohmann::json::object();
    nlohmann::json entries = nlohmann::json::array();
    for (const Entry &entry :
         store.read_entries(session_id, after_seq, limit)) {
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
        entries.push_back(std::move(item));
    }
    result["session_id"] = std::string(session_id);
    result["after_seq"] = after_seq;
    result["entries"] = std::move(entries);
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
    result["artifact_id"] = std::string(artifact_id);
    result["offset"] = offset;
    result["bytes"] = bytes->size();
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
