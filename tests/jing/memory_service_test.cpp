#include "memory_service.hpp"
#include "session_store.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <unistd.h>

#include <nlohmann/json.hpp>

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

nlohmann::json parse(const std::string &text) {
    try {
        return nlohmann::json::parse(text);
    } catch (const std::exception &error) {
        std::fprintf(stderr, "BAD JSON: %s\n%s\n", error.what(),
                     text.c_str());
        ++failures;
        return nlohmann::json{};
    }
}

} // namespace

int main() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("libliui-jing-memory-test-" +
         std::to_string(static_cast<long long>(::getpid())));
    std::error_code error;
    std::filesystem::remove_all(root, error);
    auto opened = jing::SessionStore::open(root.string());
    check(opened.has_value(), "open state store");
    if (!opened) {
        return 1;
    }
    jing::SessionStore store = std::move(*opened);
    check(store.create_new(), "create session");
    check(store.append(jing::Entry::Channel::system,
                       jing::Entry::Kind::tool, "shell",
                       "printf hello"),
          "append tool event");
    check(store.begin_operation(
              "call-memory", "shell", "printf hello",
              R"({"command":"printf hello"})", "/tmp/work",
              "/tmp/work", 1),
          "begin operation");
    check(store.finish_operation("call-memory", 2, 1234),
          "finish operation");
    const auto operation = store.operation("call-memory");
    check(operation.has_value(), "read operation");
    const auto backup_id = store.add_backup_record(
        "git", "/tmp/backup.git", "/tmp/work", "abc123",
        "printf backup", store.current_id());
    check(backup_id.has_value(), "add backup");
    if (backup_id && operation) {
        check(store.link_backup(
                  store.current_id(), operation->call_id,
                  *backup_id, "created"),
              "link backup");
        const auto memory = parse(
            jing::memory_search_json(store, "printf", 10));
        check(memory.value("ok", false),
              "memory search returns ok");
        check(!memory["events"].empty(),
              "memory search finds event");
        check(!memory["operations"].empty(),
              "memory search finds operation");
        check(!memory["backups"].empty(),
              "memory search finds backup");
        check(memory["events"][0].value("ref", "").starts_with(
                  "event:"),
              "event has stable ref");
        check(memory["operations"][0].value("ref", "").starts_with(
                  "operation:"),
              "operation has stable ref");
        check(memory["backups"][0].value("ref", "").starts_with(
                  "backup:"),
              "backup has stable ref");
        check(memory["backups"][0].value("stable_ref", "") ==
                      memory["backups"][0].value("ref", "") &&
                  !memory["backups"][0]
                       .value("ref_value", "")
                       .empty(),
              "backup has unambiguous reference fields");

        // Time window: a window before the fixtures excludes every category;
        // a bare window (empty query) lists events, operations and backups.
        const auto future = parse(jing::memory_search_json(
            store, "printf", 10, 4102444800000LL, 0));
        check(future.value("ok", false) &&
                  future["events"].empty() &&
                  future["operations"].empty() &&
                  future["backups"].empty(),
              "memory_search time window excludes old hits");
        const auto windowed = parse(jing::memory_search_json(
            store, "", 10, 0, 4102444800000LL));
        check(windowed.value("ok", false) &&
                  !windowed["events"].empty() &&
                  !windowed["operations"].empty() &&
                  !windowed["backups"].empty(),
              "memory_search bare window lists all categories");
        const auto inverted = parse(jing::memory_search_json(
            store, "printf", 10, 4102444800000LL, 1));
        check(inverted.contains("error"),
              "memory_search rejects an inverted window");
        const auto empty = parse(
            jing::memory_search_json(store, "", 10));
        check(empty.contains("error"),
              "memory_search still requires a query without a window");

        const auto context = parse(
            jing::operation_context_json(store, operation->id, 5));
        check(context.value("ok", false),
              "operation context returns ok");
        check(context["operation"].value("exec_host_kind", "") ==
                  "local" &&
                  context["operation"].value("exec_host_id", "") ==
                      jing::local_machine_id() &&
                  context["operation"].value("exec_boot_id", "") ==
                      jing::local_boot_id(),
              "operation records local execution host attribution");
        check(context["journal"].value("available", false),
              "local operation journal is available");
        {
            // A remote operation must not fall back to the local journal:
            // its journal lives on the host that executed it.
            jing::Operation remote = *operation;
            remote.exec_host_kind = "remote";
            remote.exec_host_id = "deadbeefdeadbeefdeadbeefdeadbeef";
            remote.exec_hostname = "remote-host";
            remote.exec_boot_id = "0123456789abcdef0123456789abcdef";
            const auto remote_journal =
                parse(jing::operation_journal_json(remote, 5));
            check(remote_journal.contains("available") &&
                      !remote_journal["available"].get<bool>() &&
                      remote_journal.contains("reason") &&
                      remote_journal.value("exec_hostname", "") ==
                          "remote-host",
                  "remote operation journal fails closed");
            jing::Operation unknown = *operation;
            unknown.exec_host_kind = "unknown";
            unknown.exec_host_id.clear();
            unknown.exec_hostname.clear();
            unknown.exec_boot_id.clear();
            const auto unknown_journal =
                parse(jing::operation_journal_json(unknown, 5));
            check(unknown_journal.contains("available") &&
                      !unknown_journal["available"].get<bool>(),
                  "unattributed operation journal fails closed");
        }
        check(context["operation"].value("call_id", "") ==
                  "call-memory",
              "operation context includes operation");
        check(!context["events"].empty(),
              "operation context includes events");
        check(context["backups"].size() == 1 &&
                  context["backups"][0].value("role", "") ==
                      "created",
              "operation context includes linked backup");
        check(context.contains("journal"),
              "operation context includes journal");
        const std::string journal =
            jing::operation_journal_json(*operation, 5);
        const auto precomputed = parse(
            jing::operation_context_json(
                store, operation->id, 5, journal));
        check(precomputed.value("ok", false) &&
                  precomputed.contains("journal") &&
                  precomputed["backups"].size() == 1 &&
                  precomputed["operation"].value("call_id", "") ==
                      "call-memory",
              "operation context accepts precomputed journal");
    }
    {
        // Long-term memory notes: add / list / search / delete.
        const auto added = parse(jing::memory_note_json(
            store, R"({"action":"add","text":"用户偏好中文回答"})"));
        check(added.value("ok", false) && added.contains("id"),
              "memory_note add stores a note");
        const auto listed = parse(
            jing::memory_note_json(store, R"({"action":"list"})"));
        check(listed.value("ok", false) &&
                  listed["notes"].size() == 1 &&
                  listed["notes"][0].value("text", "") ==
                      "用户偏好中文回答",
              "memory_note list returns saved notes");
        const auto searched = parse(jing::memory_search_json(
            store, "中文回答", 10));
        check(searched.value("ok", false) &&
                  searched["notes"].size() == 1 &&
                  searched["counts"].value("notes", 0) == 1 &&
                  searched["notes"][0].value("ref", "") ==
                      "note:" +
                          std::to_string(
                              added["id"].get<std::int64_t>()),
              "memory_search includes matching notes");
        const std::string delete_args =
            std::string(R"({"action":"delete","id":)") +
            std::to_string(added["id"].get<std::int64_t>()) + "}";
        const auto deleted =
            parse(jing::memory_note_json(store, delete_args));
        check(deleted.value("ok", false) &&
                  deleted.value("deleted", false),
              "memory_note delete removes the note");
        const auto empty_list = parse(
            jing::memory_note_json(store, R"({"action":"list"})"));
        check(empty_list.value("ok", false) &&
                  empty_list["notes"].empty(),
              "deleted note disappears from list");
        const auto bad_action = parse(jing::memory_note_json(
            store, R"({"action":"explode"})"));
        check(!bad_action.value("ok", true) &&
                  bad_action.contains("error"),
              "memory_note rejects unknown actions");
    }
    const auto missing = parse(
        jing::operation_context_json(store, 999999, 5));
    check(!missing.value("ok", true),
          "unknown operation is rejected");
    {
        // Tool result preview: bounded parameter-controlled reads are never
        // folded; large shell/tool outputs fold to head+tail + artifact.
        std::string large(12000, 'x');
        large.replace(0, 5, "HEAD-");
        large.replace(large.size() - 5, 5, "-TAIL");
        const auto small = jing::tool_result_preview(
            store, "shell", "short output");
        check(!small.folded && small.json.empty(),
              "small tool results are not folded");
        for (const char *tool :
             {"fs_read", "fs_list", "artifact_read", "session_read",
              "process_list", "memory_search", "backup_inspect",
              "desktop_observe"}) {
            const auto bounded =
                jing::tool_result_preview(store, tool, large);
            check(!bounded.folded,
                  "bounded read tool results are never folded");
        }
        // R6 TL-06：统一 24000 字节预算后，12000 字节（8K~24K 区间）的 shell 输出不再被二次折叠
        const auto no_longer_folded =
            jing::tool_result_preview(store, "shell", large);
        check(!no_longer_folded.folded,
              "8K-24K shell output is NOT folded under unified 24K budget");
        // 超 24K 的 shell 输出仍一次折叠为头尾 + artifact 引用
        std::string huge(40000, 'x');
        huge.replace(0, 5, "HEAD-");
        huge.replace(huge.size() - 5, 5, "-TAIL");
        const auto folded =
            jing::tool_result_preview(store, "shell", huge);
        check(folded.folded &&
                  folded.kept_chars == 1200 + 800,
              "large tool result folds to head+tail");
        const auto parsed_folded = parse(folded.json);
        check(parsed_folded.value("truncated", false) &&
                  parsed_folded["preview_head"].get<std::string>().starts_with(
                      "HEAD-") &&
                  parsed_folded["preview_tail"].get<std::string>().ends_with(
                      "-TAIL") &&
                  parsed_folded.value("full_chars", 0) ==
                      static_cast<int>(huge.size()),
              "folded preview keeps head and tail with full size");
        const std::string artifact_id =
            parsed_folded.value("artifact_id", "");
        check(!artifact_id.empty(),
              "folded preview references an artifact");
        const auto already = jing::tool_result_preview(
            store, "shell", folded.json);
        check(!already.folded,
              "already-folded preview JSON is never folded a second time");
        const auto read_back =
            store.read_artifact(artifact_id, 0, 64u * 1024u);
        check(read_back.has_value() && *read_back == huge,
              "folded artifact holds the complete result");
    }
    {
        // memory_note list truncates long note text instead of dumping
        // 64 KiB notes into the model context.
        const std::string long_note(5000, 'n');
        const std::string add_args =
            nlohmann::json{{"action", "add"}, {"text", long_note}}.dump();
        const auto added = parse(
            jing::memory_note_json(store, add_args));
        check(added.value("ok", false), "long memory note saved");
        const auto listed = parse(
            jing::memory_note_json(store, R"({"action":"list"})"));
        const std::string listed_text =
            listed["notes"][0].value("text", "");
        check(listed_text.size() < long_note.size() &&
                  listed_text.contains("已截断"),
              "memory_note list truncates long note text");
        const std::string delete_args =
            std::string(R"({"action":"delete","id":)") +
            std::to_string(added["id"].get<std::int64_t>()) + "}";
        (void)parse(jing::memory_note_json(store, delete_args));
    }
    const auto status = parse(jing::memory_status_json(store));
    check(status.value("ok", false) &&
              status.value("sessions", 0) > 0 &&
              status["events"].value("count", 0) > 0 &&
              status["events"].value("text_bytes", 0) > 0 &&
              status["database"].value("total_bytes", 0) > 0 &&
              status.contains("degraded") &&
              status.contains("free_bytes"),
          "memory status reports hot storage accounting");
    std::filesystem::remove_all(root, error);
    return failures == 0 ? 0 : 1;
}
