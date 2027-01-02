#include "journal_impl.hpp"
#include <libliui/unix/journal.h>
#include <libliui/unix/unix.h>
#include <cstdlib>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>
#include <systemd/sd-daemon.h>
#include <systemd/sd-id128.h>
#include <systemd/sd-journal.h>
#include <sys/stat.h>
#include <unistd.h>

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
namespace {

bool stderr_is_journal_transport() {
    const char *force = std::getenv("LIBLIUI_LOG_JOURNAL");
    if (force != nullptr && std::string_view(force) == "1") {
        return true;
    }
    const char *js = std::getenv("JOURNAL_STREAM");
    if (js == nullptr || *js == '\0' || ::sd_booted() <= 0) {
        return false;
    }
    struct stat st {};
    return ::fstat(STDERR_FILENO, &st) == 0 && S_ISSOCK(st.st_mode);
}

std::optional<std::string> locate_stderr_log_file() {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (const char *explicit_file = std::getenv("JING_LOG_FILE");
        explicit_file != nullptr && *explicit_file != '\0') {
        const fs::path p(explicit_file);
        if (fs::is_regular_file(p, ec)) {
            return p.string();
        }
    }
    std::error_code link_ec;
    fs::path link = fs::read_symlink("/proc/self/fd/2", link_ec);
    if (!link_ec && !link.empty()) {
        std::string text = link.string();
        static constexpr std::string_view deleted_suffix = " (deleted)";
        if (text.size() > deleted_suffix.size() &&
            std::string_view(text).substr(
                text.size() - deleted_suffix.size()) == deleted_suffix) {
            text.resize(text.size() - deleted_suffix.size());
            link = fs::path(text);
        }
        ec.clear();
        if (fs::is_regular_file(link, ec)) {
            return link.string();
        }
    }
    if (const char *sd = std::getenv("JING_STATE_DIR");
        sd != nullptr && *sd != '\0') {
        const fs::path candidate = fs::path(sd) / "stderr.log";
        ec.clear();
        if (fs::is_regular_file(candidate, ec)) {
            return candidate.string();
        }
    }
    return std::nullopt;
}

std::optional<std::string> take_kv_token(std::string_view &rest,
                                         std::string_view key) {
    if (rest.size() < key.size() + 1 ||
        rest.substr(0, key.size()) != key || rest[key.size()] != '=') {
        return std::nullopt;
    }
    const std::size_t space = rest.find(' ', key.size() + 1);
    std::string value;
    if (space == std::string_view::npos) {
        value = std::string(rest.substr(key.size() + 1));
        rest = std::string_view{};
    } else {
        value = std::string(rest.substr(key.size() + 1, space - key.size() - 1));
        rest.remove_prefix(space + 1);
    }
    while (!rest.empty() && rest.front() == ' ') {
        rest.remove_prefix(1);
    }
    return value;
}

std::expected<JournalResult, std::string>
query_stderr_file(const JournalQuery &query,
                  std::optional<std::uint64_t> since_usec,
                  std::optional<std::uint64_t> until_usec,
                  const std::string &path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        return std::unexpected("无法打开 stderr 日志文件: " + path);
    }
    const std::streamoff end_off = in.tellg();
    constexpr std::streamoff max_read_bytes = 8LL * 1024LL * 1024LL;
    std::streamoff start_off = 0;
    if (end_off > max_read_bytes) {
        start_off = end_off - max_read_bytes;
    }
    in.seekg(start_off, std::ios::beg);

    JournalResult result;
    result.current_boot_id = current_boot_id();
    result.source = "stderr_file";
    result.log_file = path;
    result.current_boot_id = current_boot_id();

    std::string line;
    bool first_partial = start_off > 0;
    const auto deadline = std::chrono::steady_clock::now() +
        std::chrono::milliseconds(query.timeout_ms > 0 ? query.timeout_ms : 2000);
    std::size_t scanned = 0;
    const std::size_t cap = query.limit == 0 ? 50 : query.limit;
    while (std::getline(in, line)) {
        if (first_partial) {
            first_partial = false;
            continue;
        }
        if ((++scanned & 255u) == 0 &&
            std::chrono::steady_clock::now() >= deadline) {
            result.truncated = true;
            result.timed_out = true;
            break;
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        // Expected stderr prefix: "YYYY-MM-DD HH:MM:SS.mmm LEVEL [module] rest"
        if (line.size() < 30 || line[4] != '-' || line[7] != '-' ||
            line[10] != ' ' || line[13] != ':' || line[16] != ':' ||
            line[19] != '.') {
            continue;
        }
        int year = 0, mon = 0, day = 0, hh = 0, mm = 0, ss = 0, ms = 0;
        if (std::sscanf(line.c_str(), "%d-%d-%d %d:%d:%d.%d",
                        &year, &mon, &day, &hh, &mm, &ss, &ms) != 7) {
            continue;
        }
        std::tm tm_value {};
        tm_value.tm_year = year - 1900;
        tm_value.tm_mon = mon - 1;
        tm_value.tm_mday = day;
        tm_value.tm_hour = hh;
        tm_value.tm_min = mm;
        tm_value.tm_sec = ss;
        const std::time_t epoch_sec = ::timegm(&tm_value);
        if (epoch_sec <= 0) {
            continue;
        }
        const std::uint64_t realtime =
            static_cast<std::uint64_t>(epoch_sec) * 1000000ULL +
            static_cast<std::uint64_t>(ms) * 1000ULL;
        if (until_usec && realtime > *until_usec) {
            continue;
        }
        if (since_usec && realtime < *since_usec) {
            continue;
        }

        std::string_view rest(line.data() + 23, line.size() - 23);
        while (!rest.empty() && rest.front() == ' ') {
            rest.remove_prefix(1);
        }
        // LEVEL token
        const std::size_t level_end = rest.find(' ');
        if (level_end == std::string_view::npos) {
            continue;
        }
        const std::string_view level = rest.substr(0, level_end);
        rest.remove_prefix(level_end + 1);
        std::int32_t priority = 6;
        if (level == "ERROR") {
            priority = 3;
        } else if (level == "WARN" || level == "WARNING") {
            priority = 4;
        } else if (level == "INFO") {
            priority = 6;
        } else if (level == "DEBUG") {
            priority = 7;
        }
        std::string module_name;
        if (rest.size() > 3 && rest.front() == '[') {
            const std::size_t close = rest.find("] ");
            if (close != std::string_view::npos) {
                module_name = std::string(rest.substr(1, close - 1));
                rest.remove_prefix(close + 2);
            }
        }

        if (query.priority >= 0 && priority > query.priority) {
            continue;
        }
        std::string_view body_view = rest;
        JournalEntry entry;
        entry.realtime_usec = realtime;
        entry.timestamp = format_timestamp(realtime);
        entry.pid = static_cast<std::int32_t>(::getpid());
        entry.comm = "stderr";
        entry.identifier = module_name;
        entry.module = module_name;
        entry.priority = priority;
        // Pull leading sid=/turn=/req= tokens into structured fields while
        // keeping full tagged text in message for substring queries.
        std::string_view kv_rest = body_view;
        bool advanced = true;
        while (advanced && !kv_rest.empty()) {
            advanced = false;
            if (auto v = take_kv_token(kv_rest, "sid")) {
                entry.session_id = *v;
                advanced = true;
            } else if (auto v = take_kv_token(kv_rest, "turn")) {
                entry.turn_id = *v;
                advanced = true;
            } else if (auto v = take_kv_token(kv_rest, "req")) {
                entry.request_id = *v;
                advanced = true;
            }
        }
        entry.message = std::string(rest);
        if (!query.query.empty() &&
            !contains_case_insensitive(entry.message, query.query)) {
            continue;
        }
        entry.message_truncated = entry.message.size() > 2000;
        entry.message = truncate_utf8(entry.message, 2000);
        if (result.entries.size() >= cap) {
            result.entries.erase(result.entries.begin());
            result.truncated = true;
        }
        result.entries.push_back(std::move(entry));
    }
    return result;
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

    const char *log_source_env = std::getenv("JING_LOG_SOURCE");
    const bool force_stderr =
        log_source_env != nullptr && std::string_view(log_source_env) == "stderr";
    if (force_stderr || !stderr_is_journal_transport()) {
        if (auto file_path = locate_stderr_log_file()) {
            return query_stderr_file(query, since_usec, until_usec, *file_path);
        }
        if (force_stderr) {
            return std::unexpected("未找到可回落读取的 stderr 日志文件");
        }
    }

    sd_journal *raw_journal = nullptr;
    const int open_result =
        ::sd_journal_open(&raw_journal, flags);
    if (open_result < 0 || raw_journal == nullptr) {
        if (auto file_path = locate_stderr_log_file()) {
            return query_stderr_file(query, since_usec, until_usec, *file_path);
        }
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
        entry.session_id = read_field(journal.get(), "SESSION_ID");
        entry.turn_id = read_field(journal.get(), "TURN_ID");
        entry.request_id = read_field(journal.get(), "REQUEST_ID");
        entry.module = read_field(journal.get(), "JING_MODULE");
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
        {"source", result.source},
        {"log_file", result.log_file},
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
            {"session_id", entry.session_id},
            {"turn_id", entry.turn_id},
            {"request_id", entry.request_id},
            {"module", entry.module},
        };
        entries.push_back(std::move(item));
    }
    value["entries"] = std::move(entries);
    return value.dump(
        -1, ' ', false,
        nlohmann::json::error_handler_t::replace);
}

} // namespace jing

namespace {

char *dup_jstr(const std::string &s) {
    char *p = static_cast<char *>(std::malloc(s.size() + 1u));
    if (p != nullptr) {
        std::memcpy(p, s.data(), s.size());
        p[s.size()] = '\0';
    }
    return p;
}

std::string jstr(const char *s) { return s != nullptr ? std::string(s) : std::string(); }

} // namespace

extern "C" {

libliui_result libliui_unix_journal_query_run(const libliui_unix_journal_query *query,
                                              libliui_unix_journal_result *out_result,
                                              char **out_error_message) {
    if (out_error_message != nullptr) *out_error_message = nullptr;
    if (query == nullptr || out_result == nullptr) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    std::memset(out_result, 0, sizeof(*out_result));
    jing::JournalQuery jq{};
    jq.scope = query->scope != nullptr && query->scope[0] != '\0' ? jstr(query->scope) : "system";
    jq.boot = jstr(query->boot);
    jq.since = jstr(query->since);
    jq.until = jstr(query->until);
    jq.unit = jstr(query->unit);
    jq.comm = jstr(query->comm);
    jq.query = jstr(query->query);
    jq.pid = query->pid;
    jq.priority = query->priority;
    jq.limit = query->limit;
    jq.timeout_ms = query->timeout_ms;
    auto result = jing::query_journal(jq);
    if (!result.has_value()) {
        if (out_error_message != nullptr) *out_error_message = dup_jstr(result.error());
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const auto &r = *result;
    out_result->count = r.entries.size();
    out_result->truncated = r.truncated;
    out_result->timed_out = r.timed_out;
    out_result->current_boot_id = dup_jstr(r.current_boot_id);
    out_result->source = dup_jstr(r.source);
    out_result->log_file = dup_jstr(r.log_file);
    if (!r.entries.empty()) {
        out_result->entries = static_cast<libliui_unix_journal_entry *>(
            std::calloc(r.entries.size(), sizeof(libliui_unix_journal_entry)));
        if (out_result->entries == nullptr) {
            libliui_unix_journal_result_destroy(out_result);
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        for (size_t i = 0; i < r.entries.size(); ++i) {
            const auto &e = r.entries[i];
            auto &d = out_result->entries[i];
            d.realtime_usec = e.realtime_usec;
            d.pid = e.pid;
            d.priority = e.priority;
            d.message_truncated = e.message_truncated;
            d.timestamp = dup_jstr(e.timestamp);
            d.boot_id = dup_jstr(e.boot_id);
            d.comm = dup_jstr(e.comm);
            d.system_unit = dup_jstr(e.system_unit);
            d.user_unit = dup_jstr(e.user_unit);
            d.identifier = dup_jstr(e.identifier);
            d.message = dup_jstr(e.message);
            d.session_id = dup_jstr(e.session_id);
            d.turn_id = dup_jstr(e.turn_id);
            d.request_id = dup_jstr(e.request_id);
            d.module = dup_jstr(e.module);
        }
    }
    return LIBLIUI_RESULT_OK;
}

void libliui_unix_journal_result_destroy(libliui_unix_journal_result *result) {
    if (result == nullptr) return;
    for (size_t i = 0; i < result->count; ++i) {
        auto &e = result->entries[i];
        std::free(e.timestamp); std::free(e.boot_id); std::free(e.comm);
        std::free(e.system_unit); std::free(e.user_unit); std::free(e.identifier);
        std::free(e.message); std::free(e.session_id); std::free(e.turn_id);
        std::free(e.request_id); std::free(e.module);
    }
    std::free(result->entries);
    std::free(result->current_boot_id);
    std::free(result->source);
    std::free(result->log_file);
    std::memset(result, 0, sizeof(*result));
}

libliui_result libliui_unix_journal_result_json(const libliui_unix_journal_result *result, char **out_json) {
    if (result == nullptr || out_json == nullptr) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    jing::JournalResult r{};
    r.truncated = result->truncated;
    r.timed_out = result->timed_out;
    r.current_boot_id = jstr(result->current_boot_id);
    r.source = jstr(result->source);
    r.log_file = jstr(result->log_file);
    for (size_t i = 0; i < result->count; ++i) {
        const auto &e = result->entries[i];
        jing::JournalEntry je;
        je.realtime_usec = e.realtime_usec; je.pid = e.pid; je.priority = e.priority;
        je.message_truncated = e.message_truncated;
        je.timestamp = jstr(e.timestamp); je.boot_id = jstr(e.boot_id);
        je.comm = jstr(e.comm); je.system_unit = jstr(e.system_unit);
        je.user_unit = jstr(e.user_unit); je.identifier = jstr(e.identifier);
        je.message = jstr(e.message); je.session_id = jstr(e.session_id);
        je.turn_id = jstr(e.turn_id); je.request_id = jstr(e.request_id);
        je.module = jstr(e.module);
        r.entries.push_back(std::move(je));
    }
    char *copy = dup_jstr(jing::journal_result_json(r));
    if (copy == nullptr) return LIBLIUI_RESULT_OUT_OF_MEMORY;
    *out_json = copy;
    return LIBLIUI_RESULT_OK;
}

} // extern "C"
