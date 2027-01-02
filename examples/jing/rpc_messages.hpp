#pragma once

// 景 JSONL/RPC 协议消息单一真源（ARCH-8，应用层内部头文件，无公共 C ABI）。
//
// 三种协议角色（stdin/stdout JSONL、--serve 多客户端 rpc-server.sock、
// 窗口/--remote-session 远程或本地客户端）共用本文件中的命令名、帧类型、
// 事件名常量与关键载荷编解码辅助函数，杜绝 stringly-typed 拼写漂移。
//
// 硬约束：
// 1) 本文件中的常量值必须与线上协议字符串字节完全一致，严禁重命名已上线命令/字段；
// 2) 常量统一声明为 `inline constexpr char[]`（与字符串字面量同类型），保证
//    既能直接用于 `nlohmann::json` initializer list 构造，也能直接 `== std::string`
//    比较而不产生 initializer_list 推导歧义；
// 3) 修改本文件常量或载荷结构时，必须同步更新 `docs/JING.md` §13.1 对照表。

#include <cstdint>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace jing::rpcmsg {

// ===================== 命令名（客户端 → 服务端 type） =====================
// 景 RPC 线协议版本串（M1 起支持显式 protocol 字段强校验与 hello 握手强校验）。
inline constexpr char kRpcProtocol[] = "libliui-jing-rpc/2";
inline constexpr char kFieldProtocol[] = "protocol";
inline constexpr char kFieldSessionId[] = "session_id";
inline constexpr char kCmdHello[] = "hello";
inline constexpr char kCmdPrompt[] = "prompt";
inline constexpr char kCmdAbort[] = "abort";
inline constexpr char kCmdApproval[] = "approval";
inline constexpr char kCmdQuestion[] = "question";
inline constexpr char kCmdCompact[] = "compact";
inline constexpr char kCmdGetState[] = "get_state";
inline constexpr char kCmdSettingsSet[] = "settings.set";
inline constexpr char kCmdSessionNew[] = "session.new";
inline constexpr char kCmdSessionOpen[] = "session.open";
inline constexpr char kCmdSessionFork[] = "session.fork";
inline constexpr char kCmdSessionForkFrom[] = "session.fork_from";
inline constexpr char kCmdSessionExport[] = "session.export";
inline constexpr char kCmdSessionWorkspace[] = "session.workspace";
inline constexpr char kCmdSessionList[] = "session.list";
inline constexpr char kCmdSessionEntries[] = "session.entries";
inline constexpr char kCmdArtifactRead[] = "artifact.read";
inline constexpr char kCmdHostList[] = "host.list";
inline constexpr char kCmdHostAdd[] = "host.add";
inline constexpr char kCmdHostRemove[] = "host.remove";
inline constexpr char kCmdHostDefault[] = "host.default";
inline constexpr char kCmdHostSelect[] = "host.select";
inline constexpr char kCmdShutdown[] = "shutdown";

// ===================== 帧类型（双向信封 type） =====================
inline constexpr char kTypeResponse[] = "response";                 // S → C 响应
inline constexpr char kTypeEvent[] = "event";                        // S → C 事件流
inline constexpr char kTypeApprovalRequest[] = "approval_request";   // S → C 审批请求
inline constexpr char kTypeQuestionRequest[] = "question_request";   // S → C 询问请求
inline constexpr char kTypeState[] = "state";                        // S → C 状态推送
inline constexpr char kTypeSession[] = "session";                    // S → C 会话切换推送
inline constexpr char kTypeLinkClosed[] = "link_closed";             // 客户端本地合成断链通知

// ===================== 事件名（type == "event" 时的 event 字段） =====================
inline constexpr char kEventError[] = "error";
inline constexpr char kEventTurnFinished[] = "turn_finished";
inline constexpr char kEventTimerFired[] = "timer_fired";
inline constexpr char kEventQueuedMessage[] = "queued_message";

// ===================== 类型安全字段读取辅助 =====================
// 注意：nlohmann::json::value(key, default) 在字段存在但类型不符时会抛 type_error；
// 这里统一做类型检查，坏字段回退默认值，避免异常中断调用方帧解析。

inline std::string read_string(const nlohmann::json &obj, std::string_view key,
                               std::string_view fallback = {}) {
    if (!obj.is_object()) return std::string(fallback);
    const auto it = obj.find(std::string(key));
    if (it == obj.end() || !it->is_string()) return std::string(fallback);
    return it->get<std::string>();
}

inline bool read_bool(const nlohmann::json &obj, std::string_view key,
                      bool fallback = false) {
    if (!obj.is_object()) return fallback;
    const auto it = obj.find(std::string(key));
    if (it == obj.end() || !it->is_boolean()) return fallback;
    return it->get<bool>();
}

inline std::uint64_t read_u64(const nlohmann::json &obj, std::string_view key,
                              std::uint64_t fallback = 0) {
    if (!obj.is_object()) return fallback;
    const auto it = obj.find(std::string(key));
    if (it == obj.end()) return fallback;
    if (it->is_number_unsigned()) return it->get<std::uint64_t>();
    if (it->is_number_integer()) {
        const std::int64_t v = it->get<std::int64_t>();
        return v >= 0 ? static_cast<std::uint64_t>(v) : fallback;
    }
    return fallback;
}

// ===================== 通用信封与事件编解码 =====================

inline nlohmann::json make_command(std::string_view type) {
    return nlohmann::json{{"type", std::string(type)},
                          {kFieldProtocol, std::string(kRpcProtocol)}};
}

// RPC 命令 protocol 字段强校验：显式携带 protocol 时必须为字符串且严格等于
// kRpcProtocol；hello 命令额外强制必须携带 protocol。不匹配时返回 false 并
// 填充 expected_protocol 与错误说明，供调用方立即回绝且绝不执行命令。
inline bool validate_command_protocol(const nlohmann::json &command,
                                      std::string &error_out) {
    if (!command.is_object()) {
        error_out = "命令必须是 JSON object";
        return false;
    }
    const std::string type = read_string(command, "type");
    if (!command.contains(kFieldProtocol)) {
        if (type == kCmdHello) {
            error_out = "hello 必须携带 protocol 字段，期望 " +
                        std::string(kRpcProtocol);
            return false;
        }
        return true;
    }
    const auto &p = command.at(kFieldProtocol);
    if (!p.is_string() || p.get<std::string>() != kRpcProtocol) {
        error_out = "不支持的景 RPC 协议版本（期望 " +
                    std::string(kRpcProtocol) + "）";
        return false;
    }
    return true;
}

inline nlohmann::json encode_link_closed() {
    return make_command(kTypeLinkClosed);
}

// 与 run_rpc_mode 的 respond_to/respond 响应信封完全等价：
// 成功时为 {"type":"response","id":...,"ok":true,"data":...}，
// 失败时为 {"type":"response","id":...,"ok":false,"error":"..."}。
inline nlohmann::json encode_response(const nlohmann::json &id, bool ok,
                                      nlohmann::json data,
                                      std::string error) {
    nlohmann::json value = {
        {"type", kTypeResponse},
        {"id", id},
        {"ok", ok},
    };
    if (ok) {
        value["data"] = std::move(data);
    } else {
        value["error"] = std::move(error);
    }
    return value;
}

inline nlohmann::json encode_event(std::string_view event_name,
                                   std::string_view title,
                                   std::string_view text) {
    return nlohmann::json{
        {"type", kTypeEvent},
        {"event", std::string(event_name)},
        {"title", std::string(title)},
        {"text", std::string(text)},
    };
}

// ===================== 关键命令载荷编解码（server/client 共用） =====================

// prompt：text（必填 string）、client_msg_id（可选 string，非空才写入）、图片附件由宿主另行挂载。
inline nlohmann::json encode_prompt(std::string_view text,
                                    std::string_view client_msg_id = {},
                                    std::string_view session_id = {}) {
    nlohmann::json value = {{"type", kCmdPrompt},
                            {kFieldProtocol, std::string(kRpcProtocol)},
                            {"text", std::string(text)}};
    if (!client_msg_id.empty()) {
        value["client_msg_id"] = std::string(client_msg_id);
    }
    if (!session_id.empty()) {
        value[kFieldSessionId] = std::string(session_id);
    }
    return value;
}

inline bool decode_prompt(const nlohmann::json &cmd, std::string &text_out,
                          std::string &client_msg_id_out,
                          std::string *session_id_out = nullptr) {
    if (!cmd.is_object() || !cmd.contains("text") ||
        !cmd["text"].is_string()) {
        return false;
    }
    text_out = cmd["text"].get<std::string>();
    client_msg_id_out = read_string(cmd, "client_msg_id");
    if (session_id_out != nullptr) {
        *session_id_out = read_string(cmd, kFieldSessionId);
    }
    return true;
}

// approval：allow（默认 false）
inline nlohmann::json encode_approval(bool allow,
                                      std::string_view request_id = {},
                                      std::string_view session_id = {}) {
    nlohmann::json v = {{"type", kCmdApproval}, {"allow", allow},
                        {kFieldProtocol, std::string(kRpcProtocol)}};
    if (!request_id.empty()) v["request_id"] = std::string(request_id);
    if (!session_id.empty()) v[kFieldSessionId] = std::string(session_id);
    return v;
}

inline bool decode_approval_allow(const nlohmann::json &cmd) {
    return read_bool(cmd, "allow", false);
}

inline nlohmann::json encode_approval_request(
    std::string_view command_text, std::string_view request_id = {},
    std::string_view session_id = {}) {
    nlohmann::json v = {{"type", kTypeApprovalRequest},
                        {"command", std::string(command_text)}};
    if (!request_id.empty()) v["request_id"] = std::string(request_id);
    if (!session_id.empty()) v[kFieldSessionId] = std::string(session_id);
    return v;
}

// question：skipped（默认 false）、selected、text
inline nlohmann::json encode_question(bool skipped,
                                      std::string_view selected,
                                      std::string_view text,
                                      std::string_view request_id = {},
                                      std::string_view session_id = {}) {
    nlohmann::json v = {
        {"type", kCmdQuestion},
        {"skipped", skipped},
        {"selected", std::string(skipped ? std::string_view{} : selected)},
        {"text", std::string(text)},
        {kFieldProtocol, std::string(kRpcProtocol)},
    };
    if (!request_id.empty()) v["request_id"] = std::string(request_id);
    if (!session_id.empty()) v[kFieldSessionId] = std::string(session_id);
    return v;
}

inline void decode_question(const nlohmann::json &cmd, bool &skipped_out,
                            std::string &selected_out,
                            std::string &text_out) {
    skipped_out = read_bool(cmd, "skipped", false);
    selected_out = read_string(cmd, "selected");
    text_out = read_string(cmd, "text");
}

inline nlohmann::json encode_question_request(
    const nlohmann::json &question_payload, std::string_view request_id = {},
    std::string_view session_id = {}) {
    nlohmann::json v = {{"type", kTypeQuestionRequest},
                        {"question", question_payload}};
    if (!request_id.empty()) v["request_id"] = std::string(request_id);
    if (!session_id.empty()) v[kFieldSessionId] = std::string(session_id);
    return v;
}

// session.open：session_id
inline nlohmann::json encode_session_open(std::string_view session_id) {
    return nlohmann::json{{"type", kCmdSessionOpen},
                          {"session_id", std::string(session_id)}};
}

// session.entries：session_id（空则由服务端取当前会话）、after_seq（默认 0）、
// limit（0 或 >10000 统一归一化为 2000，server/client 共用同一规则）。
struct SessionEntriesQuery {
    std::string session_id;
    std::uint64_t after_seq = 0;
    std::size_t limit = 2000;
};

inline std::size_t normalize_session_entries_limit(std::size_t limit) {
    return (limit == 0 || limit > 10000) ? 2000 : limit;
}

inline nlohmann::json encode_session_entries(std::string_view session_id,
                                             std::uint64_t after_seq,
                                             std::size_t limit) {
    return nlohmann::json{
        {"type", kCmdSessionEntries},
        {"session_id", std::string(session_id)},
        {"after_seq", after_seq},
        {"limit", normalize_session_entries_limit(limit)},
    };
}

inline SessionEntriesQuery decode_session_entries(const nlohmann::json &cmd) {
    SessionEntriesQuery q;
    q.session_id = read_string(cmd, "session_id");
    q.after_seq = read_u64(cmd, "after_seq", 0);
    const std::uint64_t raw_limit = read_u64(cmd, "limit", 2000);
    q.limit = normalize_session_entries_limit(
        raw_limit > 100000 ? static_cast<std::size_t>(100000)
                           : static_cast<std::size_t>(raw_limit));
    return q;
}

// artifact.read：artifact_id（必填）、offset（默认 0）、
// max_bytes（默认 1 MiB；0 或 >16 MiB 统一钳制到 16 MiB，server/client 共用同一规则）。
struct ArtifactReadQuery {
    std::string artifact_id;
    std::uint64_t offset = 0;
    std::uint64_t max_bytes = 1048576;
};

inline constexpr std::uint64_t kArtifactMaxReadBytes =
    16ull * 1024ull * 1024ull;

inline std::uint64_t normalize_artifact_read_bytes(std::uint64_t max_bytes) {
    return (max_bytes == 0 || max_bytes > kArtifactMaxReadBytes)
               ? kArtifactMaxReadBytes
               : max_bytes;
}

inline nlohmann::json encode_artifact_read(std::string_view artifact_id,
                                           std::uint64_t offset,
                                           std::uint64_t max_bytes) {
    return nlohmann::json{
        {"type", kCmdArtifactRead},
        {"artifact_id", std::string(artifact_id)},
        {"offset", offset},
        {"max_bytes", normalize_artifact_read_bytes(max_bytes)},
    };
}

inline ArtifactReadQuery decode_artifact_read(const nlohmann::json &cmd) {
    ArtifactReadQuery q;
    q.artifact_id = read_string(cmd, "artifact_id");
    q.offset = read_u64(cmd, "offset", 0);
    q.max_bytes = normalize_artifact_read_bytes(
        read_u64(cmd, "max_bytes", 1048576));
    return q;
}

} // namespace jing::rpcmsg
