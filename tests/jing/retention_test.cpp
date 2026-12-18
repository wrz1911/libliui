#include "retention.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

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
    std::tm base{};
    base.tm_year = 127; // 2027
    base.tm_mon = 0;
    base.tm_mday = 15;
    base.tm_hour = 12;
    base.tm_min = 30;
    base.tm_sec = 0;
    base.tm_isdst = -1;
    const std::time_t now = std::mktime(&base);
    check(now > 0, "build local test time");
    std::vector<jing::SnapshotRetentionEntry> entries = {
        {"jing-auto-new", now - 60},
        {"jing-auto-same-hour", now - 600},
        {"jing-auto-previous-hour", now - 3600},
        {"jing-auto-two-days", now - 2 * 86400},
        {"jing-auto-thirty-days", now - 30 * 86400},
        {"jing-auto-old", now - 200 * 86400},
        {"jing-manual-keep", now - 200 * 86400},
        {"jing-ai-keep", now - 200 * 86400},
        {"jing-pre-restore-newest", now - 2 * 86400},
        {"jing-pre-restore-same-day", now - 2 * 86400 - 3600},
        {"jing-pre-restore-old", now - 8 * 86400},
    };
    const auto candidates =
        jing::snapshot_retention_candidates(entries, now);
    const std::vector<std::string> expected = {
        "jing-auto-same-hour",
        "jing-pre-restore-same-day",
        "jing-pre-restore-old",
        "jing-auto-old",
    };
    check(candidates == expected,
          "retention keeps buckets and only prunes auto/pre-restore");
    if (candidates != expected) {
        for (const auto &name : candidates) {
            std::fprintf(stderr, "candidate: %s\n", name.c_str());
        }
    }

    std::vector<jing::StateBackupRetentionEntry> state_backups = {
        {10, now, "manual"},
        {9, now - 600, "agent"},
        {8, now - 3600, "manual"},
        {7, now - 2 * 86400, "manual"},
        {6, now - 30 * 86400, "agent"},
        {5, now - 200 * 86400, "manual"},
        {4, now - 2 * 86400 - 3600, "agent"},
    };
    const auto state_candidates =
        jing::state_backup_retention_candidates(
            state_backups, now);
    const std::vector<std::uint64_t> expected_state = {9, 4, 5};
    check(state_candidates == expected_state,
          "state retention protects newest and time buckets");
    if (state_candidates != expected_state) {
        for (const auto id : state_candidates) {
            std::fprintf(stderr, "state candidate: %llu\n",
                         static_cast<unsigned long long>(id));
        }
    }
    return failures == 0 ? 0 : 1;
}
