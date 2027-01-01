#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace jing {

// 轻量作用域守卫：在析构（含提前 return 与异常栈展开）时执行回调。
// 回调内部异常被吞掉，保证异常栈展开期间绝不二次抛异常触发 std::terminate。
template <typename F>
class ScopeGuard {
public:
    explicit ScopeGuard(F fn) : fn_(std::move(fn)), active_(true) {}
    ScopeGuard(const ScopeGuard &) = delete;
    ScopeGuard &operator=(const ScopeGuard &) = delete;
    ScopeGuard(ScopeGuard &&) = delete;
    ScopeGuard &operator=(ScopeGuard &&) = delete;
    ~ScopeGuard() noexcept {
        if (active_) {
            try {
                fn_();
            } catch (...) {
            }
        }
    }

private:
    F fn_;
    bool active_;
};

// 统一 tool_call id 取值：非空字符串原样返回；缺失/空 id 用下标生成确定性非空 id。
inline std::string tool_call_id_at(const nlohmann::json &call,
                                   std::size_t index_in_assistant) {
    if (call.is_object() && call.contains("id") && call["id"].is_string()) {
        const std::string id = call["id"].get<std::string>();
        if (!id.empty()) {
            return id;
        }
    }
    return "call_auto_" + std::to_string(index_in_assistant);
}

namespace detail {

inline std::string unique_tool_call_id(std::string base, std::size_t index,
                                       std::unordered_set<std::string> &seen) {
    if (base.empty()) {
        base = "call_auto_" + std::to_string(index);
    }
    if (!seen.contains(base)) {
        seen.insert(base);
        return base;
    }
    std::size_t suffix = 1;
    for (;;) {
        const std::string candidate =
            base + "_fix" + std::to_string(index) + "_" + std::to_string(suffix);
        if (!seen.insert(candidate).second) {
            ++suffix;
            continue;
        }
        return candidate;
    }
}

// 规范化单个 tool_call（id/type/function.name/function.arguments），返回本组内唯一 id。
// 注意：seen 仅限同一 assistant.tool_calls 块内作用域！OpenAI/DeepSeek 契约只要求 tool 消息
// 紧邻所属 assistant 并按 id 配对，跨不同 assistant 重复 id 是合法的，绝不能全局改名（否则会
// 使后续 tool_call_id 对不上号而被误删真实工具输出）。
inline std::string normalize_single_tool_call(nlohmann::json &call,
                                              std::size_t index,
                                              std::unordered_set<std::string> &seen,
                                              std::size_t &fixed) {
    if (!call.is_object()) {
        call = nlohmann::json::object();
        ++fixed;
    }
    const std::string raw_id =
        (call.contains("id") && call["id"].is_string())
            ? call["id"].get<std::string>() : std::string{};
    const std::string id = unique_tool_call_id(raw_id, index, seen);
    if (!call.contains("id") || !call["id"].is_string() ||
        call["id"].get<std::string>() != id) {
        call["id"] = id;
        ++fixed;
    }
    if (!call.contains("type") || !call["type"].is_string() ||
        call["type"].get<std::string>() != "function") {
        call["type"] = "function";
        ++fixed;
    }
    if (!call.contains("function") || !call["function"].is_object()) {
        call["function"] = {{"name", "unknown_tool"}, {"arguments", "{}"}};
        ++fixed;
    } else {
        auto &fn = call["function"];
        if (!fn.contains("name") || !fn["name"].is_string() ||
            fn["name"].get<std::string>().empty()) {
            fn["name"] = "unknown_tool";
            ++fixed;
        }
        if (!fn.contains("arguments")) {
            fn["arguments"] = "{}";
            ++fixed;
        } else if (!fn["arguments"].is_string()) {
            fn["arguments"] = fn["arguments"].dump();
            ++fixed;
        }
    }
    return id;
}

} // namespace detail

// 规范化一个 assistant.tool_calls 数组本身（不补 tool 消息），保证每项字段合法且 id 唯一。
inline std::size_t normalize_tool_calls(nlohmann::json &tool_calls) {
    if (!tool_calls.is_array()) {
        return 0;
    }
    std::size_t fixed = 0;
    std::unordered_set<std::string> seen;
    for (std::size_t k = 0; k < tool_calls.size(); ++k) {
        (void)detail::normalize_single_tool_call(tool_calls[k], k, seen, fixed);
    }
    return fixed;
}

// 消息序列工具配对与顺序不变式修复（幂等、均摊线性 O(N)，合法历史零改动）：
// 1) 非 object 或缺失合法 string role 的项剔除；
// 2) 规范化 assistant.tool_calls（补非空唯一 id、type="function"、非空 function.name、string arguments）；
// 3) 把宿主 assistant 之后紧邻的连续 tool 消息段整体收集，剔除孤儿/重复 tool，
//    再严格按 tool_calls 声明顺序输出对应 tool（缺失的补中文「未执行」占位）。
//    这样绝不会像「遇到孤儿就逐个就地插入」那样把并行 tool_call 批次拆成交错的 call/output，
//    也保证 tool 块紧邻宿主 assistant（Codex #67880 / #7276 教训）。
// 4) 不改动非 tool 消息内容与相对顺序，不拆开 latest_reminder → user 紧邻关系。
inline std::size_t repair_tool_pairing(nlohmann::json &messages) {
    if (!messages.is_array()) {
        return 0;
    }
    nlohmann::json out = nlohmann::json::array();
    out.get_ref<nlohmann::json::array_t &>().reserve(messages.size());
    std::size_t fixed = 0;

    const auto make_placeholder_tool = [&fixed](const std::string &id) {
        ++fixed;
        return nlohmann::json{
            {"role", "tool"},
            {"tool_call_id", id},
            {"content",
             "（系统补齐配对）此前的工具调用未返回结果（可能因中断、"
             "取消或历史截断导致结果缺失），请勿假设该命令已执行成功；"
             "如需执行或查看结果请重新发起。"}};
    };

    std::size_t i = 0;
    const std::size_t n = messages.size();
    while (i < n) {
        const auto &item = messages[i];
        if (!item.is_object() || !item.contains("role") ||
            !item["role"].is_string() || item["role"].get<std::string>().empty()) {
            ++fixed;
            ++i;
            continue;
        }
        const std::string role = item["role"].get<std::string>();
        if (role == "tool") {
            // 不与任何待应答宿主相邻的孤儿 tool（前面非 tool 项或文件头后的 tool）。
            ++fixed;
            ++i;
            continue;
        }
        if (role == "assistant" && item.contains("tool_calls") &&
            item["tool_calls"].is_array() && !item["tool_calls"].empty()) {
            nlohmann::json normalized = item;
            std::vector<std::string> call_ids;
            call_ids.reserve(item["tool_calls"].size());
            std::unordered_set<std::string> block_seen_ids;
            for (std::size_t k = 0; k < normalized["tool_calls"].size(); ++k) {
                call_ids.push_back(detail::normalize_single_tool_call(
                    normalized["tool_calls"][k], k, block_seen_ids, fixed));
            }
            out.push_back(std::move(normalized));
            ++i;

            // 收集紧随其后的连续 tool 消息段。
            std::unordered_map<std::string, nlohmann::json> by_id;
            while (i < n) {
                const auto &t = messages[i];
                if (!t.is_object() || !t.contains("role") ||
                    !t["role"].is_string() ||
                    t["role"].get<std::string>() != "tool") {
                    break;
                }
                const std::string tid =
                    (t.contains("tool_call_id") && t["tool_call_id"].is_string())
                        ? t["tool_call_id"].get<std::string>() : std::string{};
                bool wanted = false;
                for (const std::string &cid : call_ids) {
                    if (cid == tid) {
                        wanted = true;
                        break;
                    }
                }
                if (!wanted || by_id.contains(tid)) {
                    ++fixed;
                } else {
                    by_id.emplace(tid, t);
                }
                ++i;
            }
            // 严格按声明顺序输出 1:1 配对 tool 块。
            for (const std::string &cid : call_ids) {
                const auto found = by_id.find(cid);
                if (found != by_id.end()) {
                    out.push_back(std::move(found->second));
                } else {
                    out.push_back(make_placeholder_tool(cid));
                }
            }
            continue;
        }
        out.push_back(item);
        ++i;
    }
    messages = std::move(out);
    return fixed;
}

// 只读校验消息序列是否满足 DeepSeek/OpenAI 的 tool 配对与字段契约。
inline bool has_valid_tool_pairing(const nlohmann::json &messages,
                                   std::string *reason = nullptr) {
    const auto fail = [&](const std::string &why) {
        if (reason != nullptr) {
            *reason = why;
        }
        return false;
    };
    if (!messages.is_array()) {
        return fail("messages is not an array");
    }
    std::unordered_set<std::string> pending;
    for (std::size_t i = 0; i < messages.size(); ++i) {
        const auto &m = messages[i];
        if (!m.is_object() || !m.contains("role") || !m["role"].is_string() ||
            m["role"].get<std::string>().empty()) {
            return fail("message without valid role at index " + std::to_string(i));
        }
        const std::string role = m["role"].get<std::string>();
        if (role == "tool") {
            const std::string tid =
                (m.contains("tool_call_id") && m["tool_call_id"].is_string())
                    ? m["tool_call_id"].get<std::string>() : std::string{};
            if (tid.empty() || !pending.erase(tid)) {
                return fail("orphan or duplicate tool_call_id at index " +
                            std::to_string(i) + ": " + tid);
            }
            continue;
        }
        if (!pending.empty()) {
            return fail("non-tool message before tool results at index " +
                        std::to_string(i) + " role=" + role);
        }
        if (role == "assistant" && m.contains("tool_calls")) {
            if (!m["tool_calls"].is_array()) {
                return fail("tool_calls is not an array at index " + std::to_string(i));
            }
            for (std::size_t k = 0; k < m["tool_calls"].size(); ++k) {
                const auto &tc = m["tool_calls"][k];
                if (!tc.is_object() || !tc.contains("id") || !tc["id"].is_string() ||
                    tc["id"].get<std::string>().empty()) {
                    return fail("tool_call without non-empty id");
                }
                const std::string tid = tc["id"].get<std::string>();
                if (pending.contains(tid)) {
                    return fail("duplicate tool_call id in assistant: " + tid);
                }
                if (!tc.contains("type") || !tc["type"].is_string() ||
                    tc["type"].get<std::string>() != "function") {
                    return fail("tool_call type must be function");
                }
                if (!tc.contains("function") || !tc["function"].is_object()) {
                    return fail("tool_call without function object");
                }
                const auto &fn = tc["function"];
                if (!fn.contains("name") || !fn["name"].is_string() ||
                    fn["name"].get<std::string>().empty()) {
                    return fail("tool_call without non-empty function.name");
                }
                if (!fn.contains("arguments") || !fn["arguments"].is_string()) {
                    return fail("tool_call arguments must be string");
                }
                pending.insert(tid);
            }
        }
    }
    if (!pending.empty()) {
        return fail("unanswered tool_calls at end of history: " +
                    std::to_string(pending.size()));
    }
    return true;
}

struct DivergedHistoryResolution {
    nlohmann::json chosen;       // 最终选用的完整单时间线（已修复配对）
    bool had_true_fork = false;  // 是否发生真分叉（非纯前缀追加）
    std::string discarded_origin; // 真分叉时被舍弃方："local"（disk 优先）
};

// 替代旧的 merge_diverged_histories 指纹拼接（实验期数据可丢弃，不做跨时间线拼接）：
// - 一方为空 -> 取另一方；
// - 一方是另一方前缀（纯追加）-> 取更长的完整分支，无分叉丢弃；
// - 真正分叉 -> 保留 disk 已提交时间线（绝不抵消对端已提交的 compact/truncate、
//   不复活已删历史），舍弃 local 分叉增量，仅通过 discarded_origin 标记供日志诊断。
//   实验期策略：不落盘备份被舍弃分支文件（用户明确数据可随便删，避免垃圾文件堆积）。
inline DivergedHistoryResolution resolve_diverged_history(
    const nlohmann::json &disk, const nlohmann::json &local) {
    DivergedHistoryResolution res;
    const bool disk_arr = disk.is_array() && !disk.empty();
    const bool local_arr = local.is_array() && !local.empty();
    if (!disk_arr && !local_arr) {
        res.chosen = nlohmann::json::array();
        return res;
    }
    if (!disk_arr) {
        res.chosen = local;
        repair_tool_pairing(res.chosen);
        return res;
    }
    if (!local_arr) {
        res.chosen = disk;
        repair_tool_pairing(res.chosen);
        return res;
    }

    std::size_t common = 0;
    const std::size_t min_size = std::min(disk.size(), local.size());
    while (common < min_size && disk[common] == local[common]) {
        ++common;
    }
    if (common == disk.size()) {
        res.chosen = local; // 纯追加：local 完整包含 disk
        repair_tool_pairing(res.chosen);
        return res;
    }
    // local 是 disk 的前缀（local 更旧/更短），或两边真分叉：均保留 disk 已提交时间线。
    res.had_true_fork = (common != local.size());
    res.chosen = disk;
    if (res.had_true_fork) {
        res.discarded_origin = "local";
    }
    repair_tool_pairing(res.chosen);
    return res;
}

} // namespace jing
