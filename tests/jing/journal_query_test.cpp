#include "backup.hpp"
#include "journal_query.hpp"

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <unistd.h>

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
    jing::JournalQuery invalid;
    invalid.scope = "invalid";
    auto invalid_result = jing::query_journal(invalid);
    check(!invalid_result.has_value(),
          "invalid scope rejected");
    invalid = jing::JournalQuery{};
    invalid.since = "definitely-not-a-time";
    invalid_result = jing::query_journal(invalid);
    check(!invalid_result.has_value(),
          "invalid time rejected");
    invalid = jing::JournalQuery{};
    invalid.boot = "not-a-boot-id";
    invalid_result = jing::query_journal(invalid);
    check(!invalid_result.has_value(),
          "invalid boot id rejected");

    const std::string token =
        "JING_JOURNAL_TEST_" +
        std::to_string(static_cast<long long>(::getpid())) + "_" +
        std::to_string(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count());
    const auto sent = jing::run_process(
        {"systemd-cat", "-t", "jing-journal-test", "--", "echo",
         token});
    if (!sent || sent->exit_code != 0) {
        std::fprintf(stderr,
                     "SKIP: systemd-cat is unavailable\n");
        return failures == 0 ? 0 : 1;
    }

    jing::JournalQuery query;
    query.scope = "user";
    query.since = "-2m";
    query.query = token;
    query.limit = 10;
    std::expected<jing::JournalResult, std::string> result =
        std::unexpected(std::string("not queried"));
    for (int attempt = 0; attempt < 40; ++attempt) {
        result = jing::query_journal(query);
        if (!result) {
            std::fprintf(
                stderr, "SKIP: cannot query user journal: %s\n",
                result.error().c_str());
            return failures == 0 ? 0 : 1;
        }
        if (!result->entries.empty()) {
            break;
        }
        std::this_thread::sleep_for(
            std::chrono::milliseconds(100));
    }
    check(result.has_value(), "query user journal");
    if (result) {
        check(result->entries.size() == 1,
              "unique journal message found once");
        if (!result->entries.empty()) {
            const auto &entry = result->entries.back();
            check(entry.message == token,
                  "journal message content");
            check(entry.priority >= 0 && entry.priority <= 7,
                  "journal priority parsed");
            check(entry.realtime_usec > 0,
                  "journal timestamp parsed");
            const std::string json =
                jing::journal_result_json(*result);
            check(json.find(token) != std::string::npos,
                  "journal JSON includes message");
            check(json.find("\"boot_id\"") != std::string::npos,
                  "journal JSON includes boot id");
            check(json.find("\"timed_out\"") != std::string::npos,
                  "journal JSON includes timeout state");
        }
    }
    return failures == 0 ? 0 : 1;
}
