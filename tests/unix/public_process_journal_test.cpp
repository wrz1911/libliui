// Public process / journal C & C++ API smoke and contract tests (libliui_unix).

#include <libliui/unix/journal.h>
#include <libliui/unix/journal.hpp>
#include <libliui/unix/process.h>
#include <libliui/unix/process.hpp>
#include <libliui/unix/unix.h>

#include <cstdio>
#include <string>
#include <unistd.h>

namespace {
int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}
} // namespace

int main() {
    const int self_pid = static_cast<int>(::getpid());

    // C ABI process_read + destroy
    libliui_unix_process_info raw{};
    raw.struct_size = sizeof(raw);
    check(libliui_unix_process_read(self_pid, &raw) == LIBLIUI_RESULT_OK,
          "C process_read(self) succeeds");
    check(raw.pid == self_pid, "C process_read pid matches");
    libliui_unix_process_info_destroy(&raw);

    // C ABI list + tree json + info json
    libliui_unix_process_info *items = nullptr;
    size_t count = 0;
    check(libliui_unix_process_list(0, &items, &count) == LIBLIUI_RESULT_OK &&
              count > 0 && items != nullptr,
          "C process_list(0) returns entries");
    bool found_self = false;
    for (size_t i = 0; i < count; ++i) {
        if (items[i].pid == self_pid) found_self = true;
    }
    check(found_self, "C process_list contains self");
    libliui_unix_process_list_destroy(items, count);

    char *tree = nullptr;
    check(libliui_unix_process_tree_json(self_pid, 32, &tree) ==
              LIBLIUI_RESULT_OK &&
              tree != nullptr && std::string(tree).find("\"nodes\"") !=
                                     std::string::npos,
          "C process_tree_json contains nodes");
    if (tree != nullptr) libliui_unix_text_destroy(tree);

    // C++ inline wrapper
    libliui::unix::ProcessInfo info;
    check(libliui::unix::process_read(self_pid, info) && info.pid == self_pid,
          "C++ process_read wrapper matches");
    const auto listed = libliui::unix::process_list(20);
    check(!listed.empty(), "C++ process_list wrapper non-empty");

    // Shell cgroup public switch round-trip
    libliui_unix_shell_set_builtin_cgroup_enabled(0);
    libliui_unix_shell_set_builtin_cgroup_enabled(1);

    // Journal query contract: invalid scope / time rejected with error message.
    libliui_unix_journal_query bad{};
    bad.scope = "definitely-invalid-scope";
    libliui_unix_journal_result bad_res{};
    char *err = nullptr;
    const libliui_result bad_rc =
        libliui_unix_journal_query_run(&bad, &bad_res, &err);
    check(bad_rc != LIBLIUI_RESULT_OK, "invalid journal scope rejected");
    if (err != nullptr) libliui_unix_text_destroy(err);
    libliui_unix_journal_result_destroy(&bad_res);

    libliui::unix::JournalQuery jq;
    jq.scope = "definitely-invalid-scope";
    auto cpp_bad = libliui::unix::query_journal(jq);
    check(!cpp_bad.has_value() && !cpp_bad.error().empty(),
          "C++ journal query invalid scope returns error string");

    jq = libliui::unix::JournalQuery{};
    jq.since = "not-a-time";
    check(!libliui::unix::query_journal(jq).has_value(),
          "C++ journal query invalid time returns error");

    if (failures != 0) {
        std::fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    std::puts("public process/journal checks passed");
    return 0;
}
