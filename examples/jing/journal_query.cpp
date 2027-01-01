#include "journal_query.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>
#include <systemd/sd-id128.h>
#include <systemd/sd-journal.h>

namespace jing {
namespace {

std::uint64_t now_usec() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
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

std::expected<std::uint64_t, std::string>
parse_journal_time(std::string_view input, bool end_of_range) {
    const std::string_view value = trim_view(input);
    if (value.empty()) {
        return std::unexpected("时间不能为空");
    }
    if (value == "now") {
        return now_usec();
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
        return static_cast<std::uint64_t>(seconds) * 1000000ULL;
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
            value.data() + digit_begin,
            value.data() + digit_end, amount);
        if (error != std::errc() ||
            end != value.data() + digit_end) {
            return std::unexpected("无效的相对时间");
        }
        unsigned long long multiplier = 1;
        if (digit_end < value.size()) {
            switch (value.back()) {
                case 'm':
                    multiplier = 60;
                    break;
                case 'h':
                    multiplier = 3600;
                    break;
                case 'd':
                    multiplier = 86400;
                    break;
                case 'w':
                    multiplier = 604800;
                    break;
                default:
                    break;
            }
        }
        const std::uint64_t delta =
            amount * multiplier * 1000000ULL;
        const std::uint64_t now = now_usec();
        if (plus) {
            return now + delta;
        }
        return now > delta ? now - delta : 0;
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
        if (value.size() >= 12) {
            return static_cast<std::uint64_t>(number) * 1000ULL;
        }
        return static_cast<std::uint64_t>(number) * 1000000ULL;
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
    char *parsed_end =
        ::strptime(text.c_str(), format, &timestamp);
    if (parsed_end == nullptr) {
        return std::unexpected("无效的时间；支持 -15m、now、Unix 秒/毫秒或 YYYY-MM-DD HH:MM:SS");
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
    return static_cast<std::uint64_t>(seconds) * 1000000ULL;
}

std::optional<std::string> normalize_boot_id(std::string_view input) {
    std::string result;
    result.reserve(32);
    for (const char character : input) {
        if (character == '-') {
            continue;
        }
        if (!std::isxdigit(
                static_cast<unsigned char>(character))) {
            return std::nullopt;
        }
        result.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(character))));
    }
    if (result.size() != 32) {
        return std::nullopt;
    }
    return result;
}

std::string current_boot_id() {
    sd_id128_t boot{};
    if (::sd_id128_get_boot(&boot) < 0) {
        return {};
    }
    char buffer[SD_ID128_STRING_MAX];
    if (::sd_id128_to_string(boot, buffer) == nullptr) {
        return {};
    }
    return buffer;
}

std::string read_field(sd_journal *journal, const char *name) {
    const void *data = nullptr;
    std::size_t length = 0;
    if (::sd_journal_get_data(journal, name, &data, &length) < 0 ||
        data == nullptr) {
        return {};
    }
    std::string_view value(static_cast<const char *>(data), length);
    const std::string prefix = std::string(name) + "=";
    if (value.starts_with(prefix)) {
        value.remove_prefix(prefix.size());
    }
    return std::string(value);
}

std::int32_t parse_int(std::string_view value,
                       std::int32_t fallback = 0) {
    value = trim_view(value);
    if (value.empty()) {
        return fallback;
    }
    std::int32_t result = 0;
    const auto [end, error] = std::from_chars(
        value.data(), value.data() + value.size(), result);
    if (error != std::errc() ||
        end != value.data() + value.size()) {
        return fallback;
    }
    return result;
}

std::string format_timestamp(std::uint64_t usec) {
    const std::time_t seconds =
        static_cast<std::time_t>(usec / 1000000ULL);
    std::tm local{};
    if (::localtime_r(&seconds, &local) == nullptr) {
        return {};
    }
    char buffer[32];
    if (std::strftime(buffer, sizeof(buffer),
                      "%Y-%m-%d %H:%M:%S", &local) == 0) {
        return {};
    }
    return buffer;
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

bool contains_case_insensitive(std::string_view haystack,
                               std::string_view needle) {
    if (needle.empty()) {
        return true;
    }
    if (needle.size() > haystack.size()) {
        return false;
    }
    auto lower = [](unsigned char character) {
        return static_cast<unsigned char>(
            std::tolower(character));
    };
    for (std::size_t offset = 0;
         offset + needle.size() <= haystack.size(); ++offset) {
        bool matches = true;
        for (std::size_t index = 0; index < needle.size();
             ++index) {
            if (lower(static_cast<unsigned char>(
                    haystack[offset + index])) !=
                lower(static_cast<unsigned char>(needle[index]))) {
                matches = false;
                break;
            }
        }
        if (matches) {
            return true;
        }
    }
    return false;
}

} // namespace

std::expected<JournalResult, std::string>
query_journal(const JournalQuery &query) {
    if (query.limit == 0 || query.limit > 500) {
        return std::unexpected("limit 必须在 1..500 之间");
    }
    if (query.priority < -1 || query.priority > 7) {
        return std::unexpected("priority 必须在 0..7 之间或省略");
    }
    if (query.pid < 0) {
        return std::unexpected("pid 必须是非负整数");
    }
    int flags = SD_JOURNAL_LOCAL_ONLY;
    if (query.scope == "system") {
        flags |= SD_JOURNAL_SYSTEM;
    } else if (query.scope == "user") {
        flags |= SD_JOURNAL_CURRENT_USER;
    } else if (query.scope == "all") {
        // all local journals
    } else {
        return std::unexpected(
            "scope 必须是 system、user 或 all");
    }

    std::optional<std::uint64_t> since_usec;
    std::optional<std::uint64_t> until_usec;
    if (!query.since.empty()) {
        auto parsed = parse_journal_time(query.since, false);
        if (!parsed) {
            return std::unexpected("since: " + parsed.error());
        }
        since_usec = *parsed;
    }
    if (!query.until.empty()) {
        auto parsed = parse_journal_time(query.until, true);
        if (!parsed) {
            return std::unexpected("until: " + parsed.error());
        }
        until_usec = *parsed;
    }
    constexpr std::uint64_t default_window_usec =
        24ULL * 3600ULL * 1000000ULL;
    if (!since_usec && !until_usec) {
        const std::uint64_t now = now_usec();
        since_usec = now > default_window_usec
                         ? now - default_window_usec
                         : 0;
    } else if (!since_usec && until_usec) {
        since_usec = *until_usec > default_window_usec
                         ? *until_usec - default_window_usec
                         : 0;
    }
    if (since_usec && until_usec && *since_usec > *until_usec) {
        return std::unexpected("since 不能晚于 until");
    }

    const std::string current = current_boot_id();
    std::string boot_filter;
    if (query.boot.empty() || query.boot == "all") {
    } else if (query.boot == "current") {
        if (current.empty()) {
            return std::unexpected("不能读取当前 boot id");
        }
        boot_filter = current;
    } else {
        const auto normalized = normalize_boot_id(query.boot);
        if (!normalized) {
            return std::unexpected(
                "boot 必须是 current、all 或 32 位 boot id");
        }
        boot_filter = *normalized;
    }

    sd_journal *raw_journal = nullptr;
    const int open_result =
        ::sd_journal_open(&raw_journal, flags);
    if (open_result < 0 || raw_journal == nullptr) {
        return std::unexpected(
            std::string("不能打开 systemd journal: ") +
            std::strerror(-open_result));
    }
    std::unique_ptr<sd_journal, void (*)(sd_journal *)> journal(
        raw_journal, [](sd_journal *value) {
            if (value != nullptr) {
                ::sd_journal_close(value);
            }
        });

    auto add_match = [&](const std::string &match)
        -> std::expected<void, std::string> {
        const int result = ::sd_journal_add_match(
            journal.get(), match.data(), match.size());
        if (result < 0) {
            return std::unexpected(
                std::string("不能添加 journal 过滤条件: ") +
                std::strerror(-result));
        }
        return {};
    };
    if (!boot_filter.empty()) {
        auto added = add_match("_BOOT_ID=" + boot_filter);
        if (!added) {
            return std::unexpected(added.error());
        }
    }
    if (query.pid > 0) {
        auto added = add_match(
            "_PID=" + std::to_string(query.pid));
        if (!added) {
            return std::unexpected(added.error());
        }
    }
    if (!query.comm.empty()) {
        auto added = add_match("_COMM=" + query.comm);
        if (!added) {
            return std::unexpected(added.error());
        }
    }
    // UX-10：priority 过滤下推原生 journal add_match（同字段多个 PRIORITY= 自动组成 OR），
    // 不再把低优先级无关日志全部拉出来逐条解析后再内存丢弃。
    if (query.priority >= 0 && query.priority <= 7) {
        for (int p = 0; p <= query.priority; ++p) {
            auto added_p = add_match("PRIORITY=" + std::to_string(p));
            if (!added_p) {
                return std::unexpected(added_p.error());
            }
        }
    }

    int seek_result = 0;
    if (until_usec) {
        seek_result = ::sd_journal_seek_realtime_usec(
            journal.get(), *until_usec);
    } else {
        seek_result = ::sd_journal_seek_tail(journal.get());
    }
    if (seek_result < 0) {
        return std::unexpected(
            std::string("不能定位 journal: ") +
            std::strerror(-seek_result));
    }

    JournalResult result;
    result.current_boot_id = current;
    // UX-10：timeout_ms=0 不再表示无限查询，按默认 5000ms 上限保护防止慢查询永久占连接
    const std::int64_t effective_timeout_ms =
        query.timeout_ms > 0 ? query.timeout_ms : 5000;
    const auto deadline =
        std::chrono::steady_clock::now() +
        std::chrono::milliseconds(effective_timeout_ms);
    std::size_t scanned = 0;
    while (true) {
        if ((scanned++ & 63u) == 0 &&
            std::chrono::steady_clock::now() >= deadline) {
            result.truncated = true;
            result.timed_out = true;
            break;
        }
        const int step = ::sd_journal_previous(journal.get());
        if (step < 0) {
            return std::unexpected(
                std::string("读取 journal 失败: ") +
                std::strerror(-step));
        }
        if (step == 0) {
            break;
        }
        std::uint64_t realtime = 0;
        const int time_result = ::sd_journal_get_realtime_usec(
            journal.get(), &realtime);
        if (time_result < 0) {
            return std::unexpected(
                std::string("不能读取 journal 时间: ") +
                std::strerror(-time_result));
        }
        if (until_usec && realtime > *until_usec) {
            continue;
        }
        if (since_usec && realtime < *since_usec) {
            break;
        }
        JournalEntry entry;
        entry.realtime_usec = realtime;
        entry.timestamp = format_timestamp(realtime);
        entry.boot_id = read_field(journal.get(), "_BOOT_ID");
        entry.pid = parse_int(
            read_field(journal.get(), "_PID"));
        entry.comm = read_field(journal.get(), "_COMM");
        entry.system_unit =
            read_field(journal.get(), "_SYSTEMD_UNIT");
        entry.user_unit =
            read_field(journal.get(), "_SYSTEMD_USER_UNIT");
        entry.identifier =
            read_field(journal.get(), "SYSLOG_IDENTIFIER");
        const std::int32_t parsed_priority = parse_int(
            read_field(journal.get(), "PRIORITY"), 6);
        entry.priority =
            parsed_priority >= 0 && parsed_priority <= 7
                ? parsed_priority
                : 6;
        entry.message = read_field(journal.get(), "MESSAGE");
        if (!query.unit.empty() &&
            entry.system_unit != query.unit &&
            entry.user_unit != query.unit) {
            continue;
        }
        if (query.priority >= 0 &&
            entry.priority > query.priority) {
            continue;
        }
        if (!query.query.empty() &&
            !contains_case_insensitive(entry.message,
                                       query.query)) {
            continue;
        }
        entry.message_truncated = entry.message.size() > 2000;
        entry.message = truncate_utf8(entry.message, 2000);
        result.entries.push_back(std::move(entry));
        if (result.entries.size() >= query.limit) {
            result.truncated = true;
            break;
        }
    }
    std::reverse(result.entries.begin(), result.entries.end());
    return result;
}

std::string journal_result_json(const JournalResult &result) {
    nlohmann::json value = {
        {"current_boot_id", result.current_boot_id},
        {"truncated", result.truncated},
        {"timed_out", result.timed_out},
        {"count", result.entries.size()},
    };
    nlohmann::json entries = nlohmann::json::array();
    for (const JournalEntry &entry : result.entries) {
        nlohmann::json item = {
            {"realtime_usec", entry.realtime_usec},
            {"timestamp", entry.timestamp},
            {"boot_id", entry.boot_id},
            {"pid", entry.pid},
            {"comm", entry.comm},
            {"system_unit", entry.system_unit},
            {"user_unit", entry.user_unit},
            {"identifier", entry.identifier},
            {"priority", entry.priority},
            {"message", entry.message},
            {"message_truncated", entry.message_truncated},
        };
        entries.push_back(std::move(item));
    }
    value["entries"] = std::move(entries);
    return value.dump(
        -1, ' ', false,
        nlohmann::json::error_handler_t::replace);
}

} // namespace jing
