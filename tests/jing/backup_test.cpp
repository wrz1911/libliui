#include <cstdio>
#include <filesystem>
#include <string>
#include <unistd.h>

#include "backup.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

} // namespace

int main() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("libliui-jing-backup-test-" +
         std::to_string(static_cast<long long>(::getpid())));
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root / "source");
    {
        std::FILE *file =
            std::fopen((root / "source" / "a.txt").c_str(), "w");
        if (file != nullptr) {
            std::fputs("one\n", file);
            std::fclose(file);
        }
    }
    const auto first = jing::create_git_backup(
        root / "source", root / "backup.git", "backup one");
    check(first.has_value(), "create first git backup");
    if (first) {
        check(first->changed, "first backup recorded changes");
        check(first->commit.size() >= 40, "first backup commit");
    }
    check(!std::filesystem::exists(root / "source" / ".git"),
          "external git dir leaves source untouched");

    {
        std::FILE *file =
            std::fopen((root / "source" / "a.txt").c_str(), "w");
        if (file != nullptr) {
            std::fputs("two\n", file);
            std::fclose(file);
        }
    }
    const auto second = jing::create_git_backup(
        root / "source", root / "backup.git", "backup two");
    check(second.has_value() && second->changed,
          "second backup recorded changes");
    if (first && second) {
        check(first->commit != second->commit,
              "second backup has a new commit");
    }
    const auto third = jing::create_git_backup(
        root / "source", root / "backup.git", "backup three");
    check(third.has_value() && !third->changed,
          "unchanged backup does not create a commit");
    if (second && third) {
        check(second->commit == third->commit,
              "unchanged backup keeps HEAD");
    }
    const auto nested = jing::create_git_backup(
        root / "source", root / "source" / "backup.git",
        "bad backup");
    check(!nested.has_value(), "reject git backup inside source");

    const auto oversized_output = jing::run_process(
        {"/bin/sh", "-c", "head -c 17000000 /dev/zero"});
    check(!oversized_output.has_value(),
          "process output limit is enforced");

    const auto timed_out = jing::run_process(
        {"/bin/sh", "-c", "sleep 5"}, std::chrono::milliseconds{100});
    check(!timed_out.has_value() &&
              timed_out.error().find("超时") != std::string::npos,
          "process timeout kills a hanging command");

    std::filesystem::remove_all(root, error);
    return failures == 0 ? 0 : 1;
}
