from pathlib import Path


def patch(path, edits):
    p = Path(path)
    s = p.read_text()
    for old, new in edits:
        assert old in s, f"{path} missing: " + old[:120]
        assert s.count(old) == 1, f"{path} ambiguous(" + str(s.count(old)) + "): " + old[:120]
        s = s.replace(old, new, 1)
    p.write_text(s)
    print(path, "patched")


patch(
    "examples/jing/agent.hpp",
    [
        (
            "    std::uint32_t shell_poll_wait_ms = 500;\n",
            "    std::uint32_t shell_poll_wait_ms = 5000;\n",
        ),
        (
            "    [[nodiscard]] bool compact_context(std::size_t budget);",
            "    [[nodiscard]] bool compact_context(\n"
            "        std::size_t budget, const std::string &model = {});",
        ),
    ],
)

patch(
    "examples/jing/agent.cpp",
    [
        # ---- defaults ----------------------------------------------------
        (
            '           {"description", "Max bytes (default 65536, max 1M)."}}}},',
            '           {"description", "Max bytes (default 16384, max 1M)."}}}},',
        ),
        (
            '           {"description", "Max entries (default 512, max 4096)."}}}},',
            '           {"description", "Max entries (default 128, max 4096)."}}}},',
        ),
        (
            '           {"description", "Maximum processes (default 200)."}}}},',
            '           {"description", "Maximum processes (default 50)."}}}},',
        ),
        (
            '            "Maximum bytes to read (default 65536, max 4194304)."}}}},' ,
            '            "Maximum bytes to read (default 8192, max 4194304)."}}}},' ,
        ),
        (
            '        "data or base64 with offset/bytes. Defaults to 4096 bytes per call: "',
            '        "data or base64 with offset/bytes. Defaults to 8192 bytes per call: "',
        ),
        (
            '             "Maximum time to wait for exit or output (default 500 ms, "',
            '             "Maximum time to wait for exit or output (default 5000 ms, "',
        ),
        (
            "    std::uint32_t length = 65536;\n",
            "    std::uint32_t length = 16384;\n",
        ),
        (
            "    std::uint32_t limit = 512;\n",
            "    std::uint32_t limit = 128;\n",
        ),
        (
            "    std::size_t limit = 200;\n    if (parsed.contains(\"limit\")) {",
            "    std::size_t limit = 50;\n    if (parsed.contains(\"limit\")) {",
        ),
        (
            "    std::size_t max_bytes = 65536;\n",
            "    std::size_t max_bytes = 8192;\n",
        ),
        (
            "    std::uint64_t max_bytes = 4096;\n",
            "    std::uint64_t max_bytes = 8192;\n",
        ),
        # ---- compact_context uses the active (possibly fallback) model ---
        (
            "bool Agent::compact_context(std::size_t budget) {",
            "bool Agent::compact_context(std::size_t budget,\n"
            "                            const std::string &model) {",
        ),
        (
            """    nlohmann::json request = {
        {"model", settings_.model},
        {"messages",
         nlohmann::json::array(
             {{{"role", "system"},
               {"content",
                "你正在压缩一段正在进行的 Agent 对话。""",
            """    nlohmann::json request = {
        {"model", model.empty() ? settings_.model : model},
        {"messages",
         nlohmann::json::array(
             {{{"role", "system"},
               {"content",
                "你正在压缩一段正在进行的 Agent 对话。""",
        ),
        (
            """            if (compact_context(history_budget)) {
                last_prompt_tokens_ = 0;
            }""",
            """            if (compact_context(history_budget, active_model)) {
                last_prompt_tokens_ = 0;
            }""",
        ),
        (
            """                if (compact_context(effective_budget)) {
                    context = context_history(context_truncated,
                                              effective_budget);
                }""",
            """                if (compact_context(effective_budget, active_model)) {
                    context = context_history(context_truncated,
                                              effective_budget);
                }""",
        ),
        (
            """                    const bool compacted =
                        compact_context(effective_budget);""",
            """                    const bool compacted =
                        compact_context(effective_budget, active_model);""",
        ),
        # ---- weekday in the dynamic time line ----------------------------
        (
            """                    state = "当前时间：";
                    state += buffer;
                    char zone[16] = {};
                    if (std::strftime(zone, sizeof(zone), "%z",
                                      &local) > 0) {
                        state += " (UTC";
                        state += zone;
                        state += ")";
                    }
                    state += "。";""",
            """                    static constexpr const char *weekdays[] = {
                        "周日", "周一", "周二", "周三",
                        "周四", "周五", "周六"};
                    state = "当前时间：";
                    state += buffer;
                    char zone[16] = {};
                    if (std::strftime(zone, sizeof(zone), "%z",
                                      &local) > 0) {
                        state += " (UTC";
                        state += zone;
                        state += ")";
                    }
                    if (local.tm_wday >= 0 && local.tm_wday < 7) {
                        state += " ";
                        state += weekdays[local.tm_wday];
                    }
                    state += "。";""",
        ),
    ],
)

patch(
    "examples/jing/memory_service.hpp",
    [
        (
            """/*
 * Long-term note tool (memory_note): action=add stores text, action=list
 * returns saved notes, action=delete removes one by id. Notes are shared
 * across sessions and also matched by memory_search.
 */""",
            """/*
 * Model-history folding for large tool results (shared by the GUI and the
 * RPC server so both modes give the model the same view): results over
 * 8 KiB are stored as a text artifact and replaced by a head+tail preview
 * plus artifact_id. Bounded, parameter-controlled reads (fs_read, fs_list,
 * artifact_read, session_read, searches, ...) are never folded.
 */
struct ToolResultPreview {
    bool folded = false;
    std::size_t kept_chars = 0;
    std::string json;
};
[[nodiscard]] ToolResultPreview
tool_result_preview(SessionStore &store, std::string_view name,
                    std::string_view result);

/*
 * Long-term note tool (memory_note): action=add stores text, action=list
 * returns saved notes, action=delete removes one by id. Notes are shared
 * across sessions and also matched by memory_search.
 */""",
        ),
    ],
)

patch(
    "examples/jing/memory_service.cpp",
    [
        (
            """        nlohmann::json notes = nlohmann::json::array();
        for (const auto &note : store.list_memory_notes(limit)) {
            notes.push_back(nlohmann::json{
                {"id", note.id},
                {"text", note.text},
                {"session_id", note.session_id},
                {"created_at", note.created_at},
                {"updated_at", note.updated_at}});
        }""",
            """        nlohmann::json notes = nlohmann::json::array();
        for (const auto &note : store.list_memory_notes(limit)) {
            std::string text = note.text;
            if (text.size() > 4000) {
                text = truncate_utf8(std::move(text), 4000);
                text += "…[已截断]";
            }
            notes.push_back(nlohmann::json{
                {"id", note.id},
                {"text", std::move(text)},
                {"session_id", note.session_id},
                {"created_at", note.created_at},
                {"updated_at", note.updated_at}});
        }""",
        ),
        (
            """std::string memory_status_json(const SessionStore &store) {""",
            """ToolResultPreview tool_result_preview(SessionStore &store,
                                      std::string_view name,
                                      std::string_view result) {
    constexpr std::size_t preview_threshold = 8192;
    constexpr std::size_t head_chars = 1200;
    constexpr std::size_t tail_chars = 800;
    ToolResultPreview out;
    if (result.size() <= preview_threshold) {
        return out;
    }
    static constexpr std::string_view bounded_reads[] = {
        "artifact_read", "session_read", "fs_read", "fs_list",
        "fs_stat", "fs_open", "fs_write", "fs_edit", "fs_truncate",
        "fs_sync", "fs_close", "process_list", "process_inspect",
        "process_tree", "desktop_windows", "desktop_observe",
        "desktop_control_status", "backup_inspect", "backup_status",
        "backup_search", "recovery_preview", "memory_status",
        "memory_search", "session_search", "operation_search",
        "operation_context", "journal_query", "shell_jobs",
        "list_timers", "todo_read", "todo_write", "memory_note",
    };
    for (const std::string_view bounded : bounded_reads) {
        if (name == bounded) {
            return out;
        }
    }
    const auto artifact = store.put_artifact(result, "text/plain");
    if (!artifact) {
        return out;
    }
    std::size_t head_cut = std::min(head_chars, result.size());
    while (head_cut > 0 && head_cut < result.size() &&
           (static_cast<unsigned char>(result[head_cut]) & 0xC0u) ==
               0x80u) {
        --head_cut;
    }
    std::size_t tail_start = result.size() > tail_chars
                                 ? result.size() - tail_chars
                                 : 0;
    while (tail_start < result.size() &&
           (static_cast<unsigned char>(result[tail_start]) & 0xC0u) ==
               0x80u) {
        ++tail_start;
    }
    out.folded = true;
    out.kept_chars = head_cut + (result.size() - tail_start);
    out.json = dump_json(nlohmann::json{
        {"truncated", true},
        {"tool", std::string(name)},
        {"full_chars", result.size()},
        {"artifact_id", artifact->id},
        {"preview_head", result.substr(0, head_cut)},
        {"preview_tail", result.substr(tail_start)},
        {"note",
         "完整工具结果已保存为 artifact；需要时用 "
         "artifact_read(artifact_id, offset, max_bytes) 分段读取"
         "（默认每次 8192 字节）。"},
    });
    return out;
}

std::string memory_status_json(const SessionStore &store) {""",
        ),
    ],
)

patch(
    "examples/jing/session_recall.cpp",
    [
        (
            """    nlohmann::json result = nlohmann::json::object();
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
    return dump_json(result);""",
            """    nlohmann::json result = nlohmann::json::object();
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
    return dump_json(result);""",
        ),
    ],
)
