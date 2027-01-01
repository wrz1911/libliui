#include "session_store.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#if __has_include(<xxhash.h>)
#define XXH_INLINE_ALL
#include <xxhash.h>
#define LIBLIUI_SESSION_STORE_HAVE_XXH3 1
#endif
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <unistd.h>
#include <sys/stat.h>

#include <sqlite3.h>
#include <zlib.h>
#include <zstd.h>

namespace jing {
namespace {

std::atomic<std::uint64_t> session_counter{0};
constexpr std::size_t inline_text_limit = 16u * 1024u;
constexpr std::size_t artifact_preview_bytes = 2048u;
constexpr std::uint64_t default_database_limit_bytes =
    1024ull * 1024ull * 1024ull;
constexpr std::uint64_t default_artifact_limit_bytes =
    512ull * 1024ull * 1024ull;
constexpr int session_schema_version = 1;
constexpr std::size_t max_job_result_bytes = 8u * 1024u * 1024u;
constexpr const char *sqlite_cache_pragma =
    "PRAGMA cache_size=-65536;";
constexpr const char *sqlite_mmap_pragma =
    "PRAGMA mmap_size=268435456;";

std::string format_hash128(std::uint64_t high, std::uint64_t low) {
    char output[33] = {};
    std::snprintf(output, sizeof(output), "%016llx%016llx",
                  static_cast<unsigned long long>(high),
                  static_cast<unsigned long long>(low));
    return output;
}

std::string artifact_fnv1a_128_hex(std::string_view data) {
    std::uint64_t first = 14695981039346656037ULL;
    std::uint64_t second = 0x9e3779b97f4a7c15ULL;
    for (const unsigned char byte : data) {
        first ^= byte;
        first *= 1099511628211ULL;
        second ^= byte;
        second *= 0xc2b2ae3d27d4eb4fULL;
    }
    return format_hash128(first, second);
}

#if defined(LIBLIUI_SESSION_STORE_HAVE_XXH3)
std::string artifact_xxh3_128_hex(std::string_view data) {
    const XXH128_hash_t digest =
        XXH3_128bits(data.data(), data.size());
    return format_hash128(digest.high64, digest.low64);
}
#endif

std::string artifact_text_hash(std::string_view data) {
#if defined(LIBLIUI_SESSION_STORE_HAVE_XXH3)
    return "xxh3:" + artifact_xxh3_128_hex(data);
#else
    return artifact_fnv1a_128_hex(data);
#endif
}

std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string redact_sensitive(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    std::string lower(text);
    for (char &character : lower) {
        character = static_cast<char>(
            std::tolower(static_cast<unsigned char>(character)));
    }
    static constexpr std::string_view keys[] = {
        "password", "passwd", "token", "secret", "api_key",
        "apikey", "api-key", "access_key", "private_key",
        "authorization", "bearer", "credential",
    };
    struct Span {
        std::size_t begin = 0;
        std::size_t end = 0;
    };
    std::vector<Span> spans;
    for (const std::string_view key : keys) {
        std::size_t search = 0;
        while (true) {
            const std::size_t found = lower.find(key, search);
            if (found == std::string::npos) {
                break;
            }
            search = found + key.size();
            if (found > 0 &&
                std::isalnum(static_cast<unsigned char>(
                    lower[found - 1])) != 0) {
                continue;
            }
            if (search < lower.size() &&
                (std::isalnum(static_cast<unsigned char>(
                     lower[search])) != 0 ||
                 lower[search] == '_')) {
                continue;
            }
            std::size_t value = search;
            if (value < text.size() &&
                (text[value] == '"' || text[value] == '\'')) {
                std::size_t probe = value + 1;
                while (probe < text.size() &&
                       (text[probe] == ' ' || text[probe] == '\t')) {
                    ++probe;
                }
                if (probe < text.size() &&
                    (text[probe] == ':' || text[probe] == '=')) {
                    value = probe;
                }
            }
            while (value < text.size() &&
                   (text[value] == ' ' || text[value] == '\t')) {
                ++value;
            }
            if (value < text.size() &&
                (text[value] == '=' || text[value] == ':')) {
                ++value;
                while (value < text.size() &&
                       (text[value] == ' ' || text[value] == '\t')) {
                    ++value;
                }
            } else if (value == search) {
                continue;
            }
            if (value >= text.size()) {
                continue;
            }
            if (text[value] == '"' || text[value] == '\'') {
                const char quote = text[value];
                ++value;
                const std::size_t end = text.find(quote, value);
                if (end != std::string_view::npos &&
                    end > value) {
                    spans.push_back({value, end});
                }
                continue;
            }
            const std::size_t begin = value;
            while (value < text.size()) {
                const char character = text[value];
                if (std::isspace(
                        static_cast<unsigned char>(character)) != 0 ||
                    character == ',' || character == ';' ||
                    character == '&' || character == ')' ||
                    character == ']' || character == '}') {
                    break;
                }
                ++value;
            }
            if (value > begin) {
                spans.push_back({begin, value});
            }
        }
    }
    if (spans.empty()) {
        return std::string(text);
    }
    std::string result(text);
    for (const auto &span : spans) {
        for (std::size_t index = span.begin;
             index < span.end && index < result.size();
             ++index) {
            result[index] = '*';
        }
    }
    return result;
}

std::string read_boot_id() {
    std::ifstream input("/proc/sys/kernel/random/boot_id");
    std::string value;
    if (!std::getline(input, value)) {
        return {};
    }
    while (!value.empty() &&
           (value.back() == '\n' || value.back() == '\r' ||
            value.back() == ' ')) {
        value.pop_back();
    }
    std::string normalized;
    normalized.reserve(value.size());
    for (const char character : value) {
        if (character != '-') {
            normalized.push_back(
                static_cast<char>(std::tolower(
                    static_cast<unsigned char>(character))));
        }
    }
    return normalized;
}


std::optional<std::uint64_t> process_start_ticks(pid_t pid) {
    if (pid <= 0) {
        return std::nullopt;
    }
    std::ifstream input("/proc/" + std::to_string(pid) + "/stat");
    std::string line;
    if (!std::getline(input, line)) {
        return std::nullopt;
    }
    const auto close = line.rfind(')');
    if (close == std::string::npos) {
        return std::nullopt;
    }
    std::istringstream fields(line.substr(close + 1));
    std::string token;
    for (int index = 1; index <= 20; ++index) {
        if (!(fields >> token)) {
            return std::nullopt;
        }
    }
    try {
        return std::stoull(token);
    } catch (...) {
        return std::nullopt;
    }
}

std::string new_session_id() {
    return std::to_string(now_ms()) + "-" +
           std::to_string(static_cast<long long>(::getpid())) + "-" +
           std::to_string(++session_counter);
}

std::string view_string(const nlohmann::json &value, const char *key) {
    if (!value.is_object() || !value.contains(key) ||
        !value[key].is_string()) {
        return {};
    }
    return value[key].get<std::string>();
}

// 去除字符串末尾不完整的 UTF-8 序列字节（合法 UTF-8 原样返回；仅用于纯文本标题列，绝不触碰压缩 BLOB）。
std::string trim_incomplete_utf8_tail(std::string s) {
    for (int pass = 0; pass < 3 && !s.empty(); ++pass) {
        const auto *b = reinterpret_cast<const unsigned char *>(s.data());
        const std::size_t n = s.size();
        // i 指向下一段半开区间末尾：循环结束后首字节位于 b[i - 1]，后面跟了 cont 个 continuation 字节。
        std::size_t i = n;
        std::size_t cont = 0;
        while (i > 0 && cont < 3 &&
               (b[i - 1] & 0xC0u) == 0x80u) {
            --i;
            ++cont;
        }
        if (i == 0) {
            break;
        }
        const unsigned char lead = b[i - 1];
        if (lead < 0x80u) {
            if (cont == 0) {
                return s; // ASCII 末尾且后面无孤儿字节
            }
            s.erase(i); // 去掉 ASCII 后面的孤儿 continuation 字节
            continue;
        }
        std::size_t need = 0;
        if (lead >= 0xC2u && lead <= 0xDFu) need = 2;
        else if (lead >= 0xE0u && lead <= 0xEFu) need = 3;
        else if (lead >= 0xF0u && lead <= 0xF4u) need = 4;
        if (need == 0) {
            s.erase(i - 1); // 非法首字节
            continue;
        }
        if (cont + 1 == need) {
            return s; // 完整多字节序列（如「第一个愿望」末尾「望」）
        }
        s.erase(i - 1); // 截掉残缺首字节及不完整字节（如第 70 字节的 0xE6）
    }
    return s;
}

std::string session_title_from(std::string_view text) {
    while (!text.empty() &&
           (static_cast<unsigned char>(text.front()) == ' ' ||
            static_cast<unsigned char>(text.front()) == '\t' ||
            static_cast<unsigned char>(text.front()) == '\n')) {
        text.remove_prefix(1);
    }
    std::string title;
    std::size_t count = 0;
    for (const char character : text) {
        if (character == '\n' || character == '\r') {
            break;
        }
        const bool is_cont =
            (static_cast<unsigned char>(character) & 0xC0u) == 0x80u;
        if (!is_cont) {
            if (count >= 24) {
                break; // 在写入第 25 个字符的首字节之前停止，绝不留下半个汉字
            }
            ++count;
        }
        title.push_back(character);
    }
    while (!title.empty() && title.back() == ' ') {
        title.pop_back();
    }
    title = trim_incomplete_utf8_tail(std::move(title));
    return title.empty() ? "新对话" : title;
}

std::string channel_name(Entry::Channel channel) {
    return channel == Entry::Channel::system ? "system" : "conversation";
}

std::string kind_name(Entry::Kind kind) {
    switch (kind) {
        case Entry::Kind::user:
            return "user";
        case Entry::Kind::assistant:
            return "assistant";
        case Entry::Kind::process:
            return "process";
        case Entry::Kind::tool:
            return "tool";
        case Entry::Kind::error:
            return "error";
        case Entry::Kind::meta:
            return "meta";
    }
    return "assistant";
}

Entry::Channel parse_channel(std::string_view value) {
    return value == "system" ? Entry::Channel::system
                             : Entry::Channel::conversation;
}

Entry::Kind parse_kind(std::string_view value) {
    if (value == "user") {
        return Entry::Kind::user;
    }
    if (value == "process") {
        return Entry::Kind::process;
    }
    if (value == "tool") {
        return Entry::Kind::tool;
    }
    if (value == "meta") {
        return Entry::Kind::meta;
    }
    if (value == "error") {
        return Entry::Kind::error;
    }
    return Entry::Kind::assistant;
}

std::string read_file(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return {};
    }
    return std::string((std::istreambuf_iterator<char>(file)),
                       std::istreambuf_iterator<char>());
}

bool exec_sql(sqlite3 *db, const char *sql, std::string *error = nullptr) {
    if (db == nullptr) {
        if (error != nullptr) {
            *error = "database is not open";
        }
        return false;
    }
    char *message = nullptr;
    const int result =
        sqlite3_exec(db, sql, nullptr, nullptr, &message);
    if (result != SQLITE_OK) {
        if (error != nullptr) {
            *error = message != nullptr ? message
                                        : sqlite3_errmsg(db);
        }
        sqlite3_free(message);
        return false;
    }
    return true;
}

class Statement {
public:
    Statement(sqlite3 *db, const char *sql)
        : db_(db) {
        if (db_ != nullptr &&
            sqlite3_prepare_v2(db_, sql, -1, &statement_, nullptr) !=
                SQLITE_OK) {
            statement_ = nullptr;
        }
    }
    Statement(const Statement &) = delete;
    Statement &operator=(const Statement &) = delete;
    ~Statement() {
        if (statement_ != nullptr) {
            sqlite3_finalize(statement_);
        }
    }

    [[nodiscard]] sqlite3_stmt *get() const noexcept {
        return statement_;
    }
    explicit operator bool() const noexcept {
        return statement_ != nullptr;
    }

    void bind_text(int index, std::string_view value) {
        sqlite3_bind_text(statement_, index,
                          value.empty() ? "" : value.data(),
                          static_cast<int>(value.size()),
                          SQLITE_TRANSIENT);
    }
    void bind_int64(int index, std::int64_t value) {
        sqlite3_bind_int64(statement_, index, value);
    }
    void bind_blob(int index, std::string_view value) {
        sqlite3_bind_blob(statement_, index,
                          value.empty() ? "" : value.data(),
                          static_cast<int>(value.size()), SQLITE_TRANSIENT);
    }

    bool step_done() {
        return sqlite3_step(statement_) == SQLITE_DONE;
    }
    bool step_row() {
        return sqlite3_step(statement_) == SQLITE_ROW;
    }

private:
    sqlite3 *db_ = nullptr;
    sqlite3_stmt *statement_ = nullptr;
};

std::string column_text(sqlite3_stmt *statement, int column) {
    const unsigned char *text =
        sqlite3_column_text(statement, column);
    if (text == nullptr) {
        return {};
    }
    return std::string(
        reinterpret_cast<const char *>(text),
        static_cast<std::size_t>(
            sqlite3_column_bytes(statement, column)));
}

// History JSON (Agent history, per-user-message checkpoints) is mostly long
// Chinese text and grows quadratically as a session runs: a single checkpoint
// reached 2.1 MB and 29 checkpoints made up 26 MB of a 95 MB state database.
// Values are stored zlib-compressed with a three-byte magic prefix; rows
// written by older builds (plain JSON text starting with '[') still decode.
std::string history_blob(sqlite3_stmt *statement, int column) {
    const void *data = sqlite3_column_blob(statement, column);
    const int size = sqlite3_column_bytes(statement, column);
    if (data == nullptr || size <= 0) {
        return {};
    }
    return std::string(static_cast<const char *>(data),
                       static_cast<std::size_t>(size));
}

// JZ1: zlib (older builds). JZ2: zstd, ~20x faster to write at a similar
// ratio (a 688 KB history JSON: zlib default 38 ms, zstd level 3 ~2 ms), and
// the history is compressed on every user message (checkpoint) and every
// turn end.
constexpr std::string_view history_magic_zlib = "JZ1";
constexpr std::string_view history_magic_zstd = "JZ2";
constexpr std::size_t history_uncompressed_limit =
    64u * 1024u * 1024u;
// One checkpoint (compressed full Agent history) is stored per user
// message; keep the newest ones so a long session does not grow
// quadratically. fork_from_entry() on a pruned message fails cleanly.
constexpr std::size_t max_user_checkpoints = 64;

std::string compress_history(std::string_view json) {
    if (json.empty() || json.size() > history_uncompressed_limit) {
        return {};
    }
    const std::size_t bound = ZSTD_compressBound(json.size());
    std::string out(history_magic_zstd.size() + bound, '\0');
    out.replace(0, history_magic_zstd.size(), history_magic_zstd);
    const std::size_t written = ZSTD_compress(
        out.data() + history_magic_zstd.size(), bound, json.data(),
        json.size(), 3);
    if (ZSTD_isError(written)) {
        return {};
    }
    out.resize(history_magic_zstd.size() + written);
    return out;
}

std::optional<std::string> decompress_zlib_history(std::string_view body) {
    z_stream stream{};
    stream.next_in = reinterpret_cast<Bytef *>(
        const_cast<char *>(body.data()));
    stream.avail_in = static_cast<uInt>(body.size());
    if (inflateInit(&stream) != Z_OK) {
        return std::nullopt;
    }
    std::string out;
    char chunk[65536];
    int result = Z_OK;
    while (result != Z_STREAM_END) {
        stream.next_out = reinterpret_cast<Bytef *>(chunk);
        stream.avail_out = sizeof(chunk);
        result = inflate(&stream, Z_NO_FLUSH);
        if (result != Z_OK && result != Z_STREAM_END) {
            inflateEnd(&stream);
            return std::nullopt;
        }
        out.append(chunk, sizeof(chunk) - stream.avail_out);
        if (out.size() > history_uncompressed_limit) {
            inflateEnd(&stream);
            return std::nullopt;
        }
    }
    inflateEnd(&stream);
    return out;
}

std::optional<std::string> decompress_history(std::string_view stored) {
    if (stored.size() >= history_magic_zstd.size() &&
        stored.substr(0, history_magic_zstd.size()) ==
            history_magic_zstd) {
        const char *source =
            stored.data() + history_magic_zstd.size();
        const std::size_t source_size =
            stored.size() - history_magic_zstd.size();
        const unsigned long long size =
            ZSTD_getFrameContentSize(source, source_size);
        if (size == ZSTD_CONTENTSIZE_ERROR ||
            size == ZSTD_CONTENTSIZE_UNKNOWN ||
            size > history_uncompressed_limit) {
            return std::nullopt;
        }
        std::string out(static_cast<std::size_t>(size), '\0');
        const std::size_t got = ZSTD_decompress(
            out.data(), out.size(), source, source_size);
        if (ZSTD_isError(got)) {
            return std::nullopt;
        }
        out.resize(got);
        return out;
    }
    if (stored.size() >= history_magic_zlib.size() &&
        stored.substr(0, history_magic_zlib.size()) ==
            history_magic_zlib) {
        return decompress_zlib_history(
            stored.substr(history_magic_zlib.size()));
    }
    // Legacy plain JSON text.
    return std::string(stored);
}

std::string escape_like(std::string_view input) {
    std::string escaped;
    escaped.reserve(input.size());
    for (const char character : input) {
        if (character == '\\' || character == '%' ||
            character == '_') {
            escaped.push_back('\\');
        }
        escaped.push_back(character);
    }
    return escaped;
}

std::string escape_fts(std::string_view input) {
    std::string escaped;
    escaped.reserve(input.size());
    for (const char character : input) {
        if (character == '"') {
            escaped.push_back('"');
        }
        escaped.push_back(character);
    }
    return escaped;
}

std::size_t utf8_codepoints(std::string_view text) {
    std::size_t count = 0;
    for (const char character : text) {
        if ((static_cast<unsigned char>(character) & 0xC0u) != 0x80u) {
            ++count;
        }
    }
    return count;
}

std::string trim_copy(std::string_view text) {
    while (!text.empty() &&
           (static_cast<unsigned char>(text.front()) == ' ' ||
            static_cast<unsigned char>(text.front()) == '\t' ||
            static_cast<unsigned char>(text.front()) == '\n' ||
            static_cast<unsigned char>(text.front()) == '\r')) {
        text.remove_prefix(1);
    }
    while (!text.empty() &&
           (static_cast<unsigned char>(text.back()) == ' ' ||
            static_cast<unsigned char>(text.back()) == '\t' ||
            static_cast<unsigned char>(text.back()) == '\n' ||
            static_cast<unsigned char>(text.back()) == '\r')) {
        text.remove_suffix(1);
    }
    return std::string(text);
}

std::string artifact_preview(std::string_view text,
                             std::string_view id) {
    const std::size_t limit =
        std::min(text.size(), artifact_preview_bytes);
    std::size_t used = 0;
    while (used < limit) {
        const unsigned char first =
            static_cast<unsigned char>(text[used]);
        std::size_t length = 1;
        if ((first & 0xE0u) == 0xC0u) {
            length = 2;
        } else if ((first & 0xF0u) == 0xE0u) {
            length = 3;
        } else if ((first & 0xF8u) == 0xF0u) {
            length = 4;
        }
        if (used + length > limit) {
            break;
        }
        used += length;
    }
    std::string preview(text.substr(0, used));
    preview += "\n…[artifact ";
    preview += id;
    preview += "]";
    return preview;
}

std::string artifact_omitted_preview(std::string_view text,
                                     std::string_view reason) {
    const std::size_t limit =
        std::min(text.size(), artifact_preview_bytes);
    std::size_t used = 0;
    while (used < limit) {
        const unsigned char first =
            static_cast<unsigned char>(text[used]);
        std::size_t length = 1;
        if ((first & 0xE0u) == 0xC0u) {
            length = 2;
        } else if ((first & 0xF0u) == 0xE0u) {
            length = 3;
        } else if ((first & 0xF8u) == 0xF0u) {
            length = 4;
        }
        if (used + length > limit) {
            break;
        }
        used += length;
    }
    std::string preview(text.substr(0, used));
    preview += "\n…[存储降级：完整内容未保存";
    if (!reason.empty()) {
        preview += "（";
        preview += reason.substr(
            0, std::min<std::size_t>(reason.size(), 120));
        preview += "）";
    }
    preview += "]";
    return preview;
}

std::string escape_html(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (const char character : text) {
        switch (character) {
            case '&':
                result += "&amp;";
                break;
            case '<':
                result += "&lt;";
                break;
            case '>':
                result += "&gt;";
                break;
            case '"':
                result += "&quot;";
                break;
            case '\'':
                result += "&#39;";
                break;
            default:
                result.push_back(character);
                break;
        }
    }
    return result;
}

} // namespace

std::string local_machine_id() {
    const char *paths[] = {"/etc/machine-id", "/var/lib/dbus/machine-id"};
    for (const char *path : paths) {
        std::ifstream input(path);
        std::string value;
        if (!std::getline(input, value)) {
            continue;
        }
        std::string normalized;
        normalized.reserve(value.size());
        for (const char character : value) {
            if (character == '-' || character == ' ' ||
                character == '\t') {
                continue;
            }
            normalized.push_back(static_cast<char>(std::tolower(
                static_cast<unsigned char>(character))));
        }
        if (!normalized.empty()) {
            return normalized;
        }
    }
    // Containers/sandboxes may have no /etc/machine-id at all (the Arch CI
    // container does not). Fall back to the normalized hostname, matching
    // unixd read_host_identity()'s machine-id -> hostname fallback, so
    // operation attribution still records a non-empty local host id.
    std::string hostname = local_hostname();
    std::string normalized;
    normalized.reserve(hostname.size());
    for (const char character : hostname) {
        if (character == '-' || character == ' ' || character == '\t') {
            continue;
        }
        normalized.push_back(static_cast<char>(std::tolower(
            static_cast<unsigned char>(character))));
    }
    return normalized;
}

std::string local_boot_id() {
    return read_boot_id();
}

std::string local_hostname() {
    char name[256] = {};
    if (::gethostname(name, sizeof(name) - 1) == 0) {
        return name;
    }
    return {};
}

std::expected<SessionStore, std::string>
SessionStore::open(std::string_view root) {
    SessionStore store;
    std::error_code error;
    store.root_ =
        std::filesystem::absolute(std::filesystem::path(std::string(root)),
                                  error);
    if (error) {
        return std::unexpected("不能解析会话目录: " + error.message());
    }
    store.sessions_dir_ = store.root_ / "sessions";
    std::filesystem::create_directories(store.root_, error);
    if (error) {
        return std::unexpected("不能创建会话目录: " + error.message());
    }
    const std::string database_path =
        (store.root_ / "jing.sqlite3").string();
    const bool database_existed =
        std::filesystem::exists(database_path, error) && !error;
    const int opened = sqlite3_open_v2(
        database_path.c_str(), &store.db_,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE |
            SQLITE_OPEN_FULLMUTEX,
        nullptr);
    if (opened != SQLITE_OK) {
        const std::string message =
            store.db_ != nullptr ? sqlite3_errmsg(store.db_)
                                 : "sqlite open failed";
        return std::unexpected("不能打开会话数据库: " + message);
    }
    sqlite3_busy_timeout(store.db_, 5000);
    std::string sql_error;
    int schema_version = 0;
    {
        sqlite3_stmt *statement = nullptr;
        if (sqlite3_prepare_v2(store.db_, "PRAGMA user_version;", -1,
                               &statement, nullptr) == SQLITE_OK &&
            sqlite3_step(statement) == SQLITE_ROW) {
            schema_version = sqlite3_column_int(statement, 0);
        }
        sqlite3_finalize(statement);
    }
    bool corrupt_database = false;
    if (database_existed &&
        schema_version == session_schema_version) {
        sqlite3_stmt *check = nullptr;
        if (sqlite3_prepare_v2(store.db_, "PRAGMA quick_check;", -1,
                               &check, nullptr) != SQLITE_OK) {
            corrupt_database = true;
        } else {
            bool first = true;
            bool ok = true;
            for (;;) {
                const int step = sqlite3_step(check);
                if (step == SQLITE_ROW) {
                    const unsigned char *text =
                        sqlite3_column_text(check, 0);
                    if (!first ||
                        text == nullptr ||
                        std::string_view(
                            reinterpret_cast<const char *>(text)) !=
                            "ok") {
                        ok = false;
                        break;
                    }
                    first = false;
                    continue;
                }
                if (step == SQLITE_DONE && !first) {
                    break;
                }
                ok = false;
                break;
            }
            corrupt_database = !ok;
        }
        sqlite3_finalize(check);
    }
    if (database_existed &&
        (schema_version != session_schema_version ||
         corrupt_database)) {
        // Experimental storage: stale schemas are discarded rather than
        // migrated. A failed quick_check quarantines the file for inspection
        // before rebuilding an empty database.
        sqlite3_close(store.db_);
        store.db_ = nullptr;
        if (corrupt_database) {
            const std::string quarantine =
                database_path + ".corrupt-" +
                std::to_string(static_cast<long long>(now_ms()));
            std::error_code rename_error;
            std::filesystem::rename(database_path, quarantine,
                                    rename_error);
            if (rename_error) {
                return std::unexpected(
                    "不能隔离损坏的会话数据库: " +
                    rename_error.message());
            }
        }
        for (const char *suffix : {"-wal", "-shm", "-journal"}) {
            std::error_code remove_error;
            std::filesystem::remove(database_path + suffix,
                                    remove_error);
            if (remove_error) {
                return std::unexpected(
                    "不能丢弃旧会话数据库: " +
                    remove_error.message());
            }
        }
        if (!corrupt_database) {
            std::error_code remove_error;
            std::filesystem::remove(database_path, remove_error);
            if (remove_error) {
                return std::unexpected(
                    "不能丢弃旧会话数据库: " +
                    remove_error.message());
            }
        }
        if (sqlite3_open_v2(
                database_path.c_str(), &store.db_,
                SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE |
                    SQLITE_OPEN_FULLMUTEX,
                nullptr) != SQLITE_OK) {
            const std::string message =
                store.db_ != nullptr ? sqlite3_errmsg(store.db_)
                                     : "sqlite open failed";
            return std::unexpected(
                "不能重新创建会话数据库: " + message);
        }
        sqlite3_busy_timeout(store.db_, 5000);
        if (!exec_sql(store.db_, "PRAGMA journal_mode=WAL;", &sql_error) ||
            !exec_sql(store.db_, "PRAGMA synchronous=FULL;", &sql_error) ||
            !exec_sql(store.db_, "PRAGMA foreign_keys=ON;", &sql_error)) {
            return std::unexpected("会话数据库重置失败: " + sql_error);
        }
    }
    if (!exec_sql(store.db_, "PRAGMA journal_mode=WAL;", &sql_error) ||
        !exec_sql(store.db_, "PRAGMA synchronous=FULL;", &sql_error) ||
        !exec_sql(store.db_, "PRAGMA foreign_keys=ON;", &sql_error) ||
        !exec_sql(store.db_, sqlite_cache_pragma, &sql_error) ||
        !exec_sql(store.db_, sqlite_mmap_pragma, &sql_error) ||
        !store.ensure_schema() || !store.ensure_archive() ||
        !store.migrate_legacy() || !store.compress_legacy_histories() ||
        !store.maybe_optimize_search_index() ||
        !exec_sql(store.db_, "PRAGMA user_version = 1;", &sql_error)) {
        return std::unexpected("会话数据库初始化失败: " +
                               (sql_error.empty() ? "schema/migration error"
                                                  : sql_error));
    }
    store.reload_sessions();
    return store;
}

SessionStore::SessionStore(SessionStore &&other) noexcept
    : root_(std::move(other.root_)),
      sessions_dir_(std::move(other.sessions_dir_)),
      mutex_(std::move(other.mutex_)),
      db_(std::exchange(other.db_, nullptr)),
      summaries_(std::move(other.summaries_)),
      entries_(std::move(other.entries_)),
      summaries_snapshot_(
          std::move(other.summaries_snapshot_)),
      entries_snapshot_(std::move(other.entries_snapshot_)),
      history_(std::move(other.history_)),
      current_id_(std::move(other.current_id_)),
      current_title_(std::move(other.current_title_)),
      current_parent_id_(std::move(other.current_parent_id_)),
      current_archived_(other.current_archived_),
      created_at_(other.created_at_),
      updated_at_(other.updated_at_),
      next_entry_id_(other.next_entry_id_),
      current_entry_count_(other.current_entry_count_),
      model_(std::move(other.model_)),
      reasoning_effort_(std::move(other.reasoning_effort_)),
      permission_mode_(std::move(other.permission_mode_)),
      goal_(std::move(other.goal_)),
      goal_mutex_(std::move(other.goal_mutex_)),
      archive_in_progress_(other.archive_in_progress_),
      snapshot_supported_cache_(other.snapshot_supported_cache_) {}

SessionStore &SessionStore::operator=(SessionStore &&other) noexcept {
    if (this != &other) {
        if (db_ != nullptr) {
            sqlite3_close(db_);
        }
        root_ = std::move(other.root_);
        sessions_dir_ = std::move(other.sessions_dir_);
        mutex_ = std::move(other.mutex_);
        db_ = std::exchange(other.db_, nullptr);
        summaries_ = std::move(other.summaries_);
        entries_ = std::move(other.entries_);
        summaries_snapshot_ =
            std::move(other.summaries_snapshot_);
        entries_snapshot_ =
            std::move(other.entries_snapshot_);
        history_ = std::move(other.history_);
        history_versions_ = std::move(other.history_versions_);
      current_id_ = std::move(other.current_id_);
      current_title_ = std::move(other.current_title_);
      current_parent_id_ = std::move(other.current_parent_id_);
      current_archived_ = other.current_archived_;
        created_at_ = other.created_at_;
        updated_at_ = other.updated_at_;
        next_entry_id_ = other.next_entry_id_;
        current_entry_count_ = other.current_entry_count_;
        model_ = std::move(other.model_);
        reasoning_effort_ = std::move(other.reasoning_effort_);
        permission_mode_ = std::move(other.permission_mode_);
        goal_ = std::move(other.goal_);
        goal_mutex_ = std::move(other.goal_mutex_);
        archive_in_progress_ = other.archive_in_progress_;
        snapshot_supported_cache_ = other.snapshot_supported_cache_;
    }
    return *this;
}

SessionStore::~SessionStore() {
    if (db_ != nullptr) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

bool SessionStore::ensure_schema() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    std::string error;
    const char *schema = R"SQL(
        CREATE TABLE IF NOT EXISTS sessions(
            id TEXT PRIMARY KEY,
            title TEXT NOT NULL,
            created_at INTEGER NOT NULL,
            updated_at INTEGER NOT NULL,
            entry_count INTEGER NOT NULL DEFAULT 0,
            parent_id TEXT,
            archived INTEGER NOT NULL DEFAULT 0
        );
        CREATE TABLE IF NOT EXISTS events(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
            seq INTEGER NOT NULL,
            ts INTEGER NOT NULL,
            channel TEXT NOT NULL,
            kind TEXT NOT NULL,
            title TEXT NOT NULL,
            text TEXT NOT NULL,
            artifact_id TEXT,
            UNIQUE(session_id, seq)
        );
        CREATE INDEX IF NOT EXISTS events_session_seq
            ON events(session_id, seq);
        CREATE INDEX IF NOT EXISTS events_ts ON events(ts);
        CREATE TABLE IF NOT EXISTS session_state(
            session_id TEXT PRIMARY KEY REFERENCES sessions(id) ON DELETE CASCADE,
            history TEXT NOT NULL,
            history_version INTEGER NOT NULL DEFAULT 0
        );
        CREATE TABLE IF NOT EXISTS user_checkpoints(
            session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
            entry_seq INTEGER NOT NULL,
            history TEXT NOT NULL,
            created_at INTEGER NOT NULL,
            PRIMARY KEY(session_id, entry_seq)
        );
        CREATE TABLE IF NOT EXISTS session_settings(
            session_id TEXT PRIMARY KEY REFERENCES sessions(id) ON DELETE CASCADE,
            model TEXT NOT NULL,
            reasoning_effort TEXT NOT NULL,
            permission_mode TEXT NOT NULL DEFAULT 'workspace_write',
            goal TEXT NOT NULL DEFAULT '',
            prompt_tokens INTEGER NOT NULL DEFAULT 0,
            context_prefix_start INTEGER NOT NULL DEFAULT 0,
            context_bytes_per_token REAL NOT NULL DEFAULT 0
        );
        CREATE TABLE IF NOT EXISTS archived_sessions(
            session_id TEXT PRIMARY KEY,
            archived_at INTEGER NOT NULL
        );
        CREATE TABLE IF NOT EXISTS artifacts(
            id TEXT PRIMARY KEY,
            size INTEGER NOT NULL,
            media_type TEXT NOT NULL,
            created_at INTEGER NOT NULL,
            content_hash TEXT
        );
        CREATE INDEX IF NOT EXISTS artifacts_content_hash
            ON artifacts(content_hash);
        CREATE TABLE IF NOT EXISTS app_settings(
            key TEXT PRIMARY KEY,
            value TEXT NOT NULL,
            updated_at INTEGER NOT NULL
        );
        CREATE TABLE IF NOT EXISTS operations(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
            call_id TEXT NOT NULL,
            tool TEXT NOT NULL,
            command TEXT NOT NULL DEFAULT '',
            args TEXT NOT NULL DEFAULT '',
            workspace_root TEXT NOT NULL DEFAULT '',
            cwd TEXT NOT NULL DEFAULT '',
            started_at INTEGER NOT NULL,
            finished_at INTEGER,
            event_seq INTEGER NOT NULL DEFAULT 0,
            result_seq INTEGER,
            boot_id TEXT NOT NULL DEFAULT '',
            pid INTEGER,
            exec_host_kind TEXT NOT NULL DEFAULT 'unknown',
            exec_host_id TEXT NOT NULL DEFAULT '',
            exec_hostname TEXT NOT NULL DEFAULT '',
            exec_boot_id TEXT NOT NULL DEFAULT '',
            UNIQUE(session_id, call_id)
        );
        CREATE INDEX IF NOT EXISTS operations_session_time
            ON operations(session_id, started_at);
        CREATE INDEX IF NOT EXISTS operations_workspace_time
            ON operations(workspace_root, started_at);
        CREATE TABLE IF NOT EXISTS backups(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            kind TEXT NOT NULL,
            source TEXT NOT NULL DEFAULT '',
            target TEXT NOT NULL,
            ref TEXT NOT NULL,
            message TEXT NOT NULL DEFAULT '',
            session_id TEXT,
            created_at INTEGER NOT NULL,
            origin TEXT NOT NULL DEFAULT 'manual',
            turn_anchor_seq INTEGER NOT NULL DEFAULT 0,
            verified_at INTEGER NOT NULL DEFAULT 0,
            verification TEXT NOT NULL DEFAULT '',
            deleted_at INTEGER NOT NULL DEFAULT 0,
            deletion_note TEXT NOT NULL DEFAULT ''
        );
        CREATE INDEX IF NOT EXISTS backups_kind_time
            ON backups(kind, created_at);
        CREATE TABLE IF NOT EXISTS backup_links(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            session_id TEXT NOT NULL DEFAULT '',
            call_id TEXT NOT NULL,
            backup_id INTEGER NOT NULL REFERENCES backups(id) ON DELETE CASCADE,
            role TEXT NOT NULL,
            created_at INTEGER NOT NULL,
            UNIQUE(session_id, call_id, backup_id, role)
        );
        CREATE INDEX IF NOT EXISTS backup_links_call
            ON backup_links(session_id, call_id);
        CREATE INDEX IF NOT EXISTS backup_links_backup
            ON backup_links(backup_id);
        CREATE TABLE IF NOT EXISTS jobs(
            id TEXT PRIMARY KEY,
            kind TEXT NOT NULL,
            status TEXT NOT NULL,
            request TEXT NOT NULL DEFAULT '',
            result TEXT NOT NULL DEFAULT '',
            error TEXT NOT NULL DEFAULT '',
            session_id TEXT NOT NULL DEFAULT '',
            call_id TEXT NOT NULL DEFAULT '',
            created_at INTEGER NOT NULL,
            started_at INTEGER NOT NULL DEFAULT 0,
            finished_at INTEGER NOT NULL DEFAULT 0,
            owner_boot_id TEXT NOT NULL DEFAULT '',
            owner_pid INTEGER NOT NULL DEFAULT 0,
            owner_started_at INTEGER NOT NULL DEFAULT 0,
            progress TEXT NOT NULL DEFAULT '',
            cancel_requested INTEGER NOT NULL DEFAULT 0,
            lease_expires_at INTEGER NOT NULL DEFAULT 0
        );
        CREATE INDEX IF NOT EXISTS jobs_status_time
            ON jobs(status, created_at);
        CREATE TABLE IF NOT EXISTS memory_notes(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            text TEXT NOT NULL,
            session_id TEXT NOT NULL DEFAULT '',
            created_at INTEGER NOT NULL,
            updated_at INTEGER NOT NULL
        );
        CREATE TABLE IF NOT EXISTS session_todos(
            session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
            position INTEGER NOT NULL,
            content TEXT NOT NULL,
            status TEXT NOT NULL DEFAULT 'pending',
            updated_at INTEGER NOT NULL,
            PRIMARY KEY(session_id, position)
        );
        CREATE VIRTUAL TABLE IF NOT EXISTS events_fts USING fts5(
            title,
            text,
            tokenize='trigram'
        );
        CREATE VIRTUAL TABLE IF NOT EXISTS operations_fts USING fts5(
            tool,
            command,
            args,
            workspace_root,
            cwd,
            call_id,
            tokenize='trigram'
        );
        CREATE TRIGGER IF NOT EXISTS operations_fts_insert
        AFTER INSERT ON operations BEGIN
            INSERT INTO operations_fts(
                rowid, tool, command, args, workspace_root, cwd, call_id
            ) VALUES (
                new.id, new.tool, new.command, new.args,
                new.workspace_root, new.cwd, new.call_id
            );
        END;
        CREATE TRIGGER IF NOT EXISTS operations_fts_delete
        AFTER DELETE ON operations BEGIN
            DELETE FROM operations_fts WHERE rowid = old.id;
        END;
        CREATE TRIGGER IF NOT EXISTS operations_fts_update
        AFTER UPDATE ON operations BEGIN
            DELETE FROM operations_fts WHERE rowid = old.id;
            INSERT INTO operations_fts(
                rowid, tool, command, args, workspace_root, cwd, call_id
            ) VALUES (
                new.id, new.tool, new.command, new.args,
                new.workspace_root, new.cwd, new.call_id
            );
        END;
    )SQL";
    if (!exec_sql(db_, schema, &error)) {
        return false;
    }
    Statement columns(db_, "PRAGMA table_info(events)");
    if (!columns) {
        return false;
    }
    bool has_artifact = false;
    while (columns.step_row()) {
        if (column_text(columns.get(), 1) == "artifact_id") {
            has_artifact = true;
            break;
        }
    }
    if (!has_artifact) {
        if (!exec_sql(db_,
                      "ALTER TABLE events ADD COLUMN artifact_id TEXT;",
                      &error)) {
            return false;
        }
    }
    Statement artifact_columns(db_, "PRAGMA table_info(artifacts)");
    if (!artifact_columns) {
        return false;
    }
    bool has_content_hash = false;
    while (artifact_columns.step_row()) {
        if (column_text(artifact_columns.get(), 1) == "content_hash") {
            has_content_hash = true;
            break;
        }
    }
    if (!has_content_hash) {
        if (!exec_sql(
                db_,
                "ALTER TABLE artifacts ADD COLUMN content_hash TEXT;",
                &error) ||
            !exec_sql(
                db_,
                "CREATE INDEX IF NOT EXISTS artifacts_content_hash "
                "ON artifacts(content_hash);",
                &error)) {
            return false;
        }
    }
    Statement session_columns(db_, "PRAGMA table_info(sessions)");
    if (!session_columns) {
        return false;
    }
    bool has_parent_id = false;
    while (session_columns.step_row()) {
        if (column_text(session_columns.get(), 1) == "parent_id") {
            has_parent_id = true;
            break;
        }
    }
    if (!has_parent_id) {
        if (!exec_sql(db_,
                      "ALTER TABLE sessions ADD COLUMN parent_id TEXT;",
                      &error)) {
            return false;
        }
    }
    Statement archived_columns(db_, "PRAGMA table_info(sessions)");
    if (!archived_columns) {
        return false;
    }
    bool has_archived = false;
    while (archived_columns.step_row()) {
        if (column_text(archived_columns.get(), 1) == "archived") {
            has_archived = true;
            break;
        }
    }
    if (!has_archived) {
        if (!exec_sql(db_,
                      "ALTER TABLE sessions ADD COLUMN archived "
                      "INTEGER NOT NULL DEFAULT 0;",
                      &error)) {
            return false;
        }
    }
    {
        // ARCH-6：同版本向后兼容补列 session_state.history_version（不提升 user_version，不重建库）。
        bool has_history_version = false;
        Statement state_cols(db_, "PRAGMA table_info(session_state)");
        if (state_cols) {
            while (state_cols.step_row()) {
                if (column_text(state_cols.get(), 1) == "history_version") {
                    has_history_version = true;
                    break;
                }
            }
        }
        if (!has_history_version) {
            if (!exec_sql(db_,
                          "ALTER TABLE session_state ADD COLUMN "
                          "history_version INTEGER NOT NULL DEFAULT 0;")) {
                return false;
            }
        }
    }
    Statement settings_columns(db_, "PRAGMA table_info(session_settings)");
    if (!settings_columns) {
        return false;
    }
    bool has_permission_mode = false;
    while (settings_columns.step_row()) {
        if (column_text(settings_columns.get(), 1) == "permission_mode") {
            has_permission_mode = true;
            break;
        }
    }
    if (!has_permission_mode) {
        if (!exec_sql(
                db_,
                "ALTER TABLE session_settings ADD COLUMN permission_mode "
                "TEXT NOT NULL DEFAULT 'workspace_write';",
                &error)) {
            return false;
        }
    }
    Statement goal_columns(db_, "PRAGMA table_info(session_settings)");
    if (!goal_columns) {
        return false;
    }
    bool has_goal = false;
    while (goal_columns.step_row()) {
        if (column_text(goal_columns.get(), 1) == "goal") {
            has_goal = true;
            break;
        }
    }
    if (!has_goal) {
        if (!exec_sql(
                db_,
                "ALTER TABLE session_settings ADD COLUMN goal "
                "TEXT NOT NULL DEFAULT '';",
                &error)) {
            return false;
        }
    }
    Statement prompt_columns(db_, "PRAGMA table_info(session_settings)");
    if (!prompt_columns) {
        return false;
    }
    bool has_prompt_tokens = false;
    while (prompt_columns.step_row()) {
        if (column_text(prompt_columns.get(), 1) == "prompt_tokens") {
            has_prompt_tokens = true;
            break;
        }
    }
    if (!has_prompt_tokens) {
        if (!exec_sql(
                db_,
                "ALTER TABLE session_settings ADD COLUMN prompt_tokens "
                "INTEGER NOT NULL DEFAULT 0;",
                &error)) {
            return false;
        }
    }
    {
        Statement cursor_columns(db_, "PRAGMA table_info(session_settings)");
        if (!cursor_columns) {
            return false;
        }
        bool has_context_prefix_start = false;
        bool has_context_bytes_per_token = false;
        while (cursor_columns.step_row()) {
            const std::string name =
                column_text(cursor_columns.get(), 1);
            if (name == "context_prefix_start") {
                has_context_prefix_start = true;
            } else if (name == "context_bytes_per_token") {
                has_context_bytes_per_token = true;
            }
        }
        if (!has_context_prefix_start &&
            !exec_sql(
                db_,
                "ALTER TABLE session_settings ADD COLUMN "
                "context_prefix_start INTEGER NOT NULL DEFAULT 0;",
                &error)) {
            return false;
        }
        if (!has_context_bytes_per_token &&
            !exec_sql(
                db_,
                "ALTER TABLE session_settings ADD COLUMN "
                "context_bytes_per_token REAL NOT NULL DEFAULT 0;",
                &error)) {
            return false;
        }
    }
    Statement operation_columns(
        db_, "PRAGMA table_info(operations)");
    if (!operation_columns) {
        return false;
    }
    bool has_boot_id = false;
    bool has_pid = false;
    while (operation_columns.step_row()) {
        const std::string name =
            column_text(operation_columns.get(), 1);
        if (name == "boot_id") {
            has_boot_id = true;
        } else if (name == "pid") {
            has_pid = true;
        }
    }
    if (!has_boot_id) {
        if (!exec_sql(
                db_,
                "ALTER TABLE operations ADD COLUMN boot_id "
                "TEXT NOT NULL DEFAULT '';",
                &error)) {
            return false;
        }
    }
    if (!has_pid) {
        if (!exec_sql(
                db_,
                "ALTER TABLE operations ADD COLUMN pid INTEGER;",
                &error)) {
            return false;
        }
    }
    Statement backup_columns(db_, "PRAGMA table_info(backups)");
    if (!backup_columns) {
        return false;
    }
    bool has_turn_anchor = false;
    bool has_verified_at = false;
    bool has_verification = false;
    bool has_origin = false;
    bool has_deleted_at = false;
    bool has_deletion_note = false;
    while (backup_columns.step_row()) {
        const std::string name =
            column_text(backup_columns.get(), 1);
        if (name == "turn_anchor_seq") {
            has_turn_anchor = true;
        } else if (name == "origin") {
            has_origin = true;
        } else if (name == "verified_at") {
            has_verified_at = true;
        } else if (name == "verification") {
            has_verification = true;
        } else if (name == "deleted_at") {
            has_deleted_at = true;
        } else if (name == "deletion_note") {
            has_deletion_note = true;
        }
    }
    if (!has_origin) {
        if (!exec_sql(
                db_,
                "ALTER TABLE backups ADD COLUMN origin "
                "TEXT NOT NULL DEFAULT 'manual';",
                &error)) {
            return false;
        }
    }
    if (!has_turn_anchor) {
        if (!exec_sql(
                db_,
                "ALTER TABLE backups ADD COLUMN turn_anchor_seq "
                "INTEGER NOT NULL DEFAULT 0;",
                &error)) {
            return false;
        }
    }
    if (!has_verified_at) {
        if (!exec_sql(
                db_,
                "ALTER TABLE backups ADD COLUMN verified_at "
                "INTEGER NOT NULL DEFAULT 0;",
                &error)) {
            return false;
        }
    }
    if (!has_verification) {
        if (!exec_sql(
                db_,
                "ALTER TABLE backups ADD COLUMN verification "
                "TEXT NOT NULL DEFAULT '';",
                &error)) {
            return false;
        }
    }
    if (!has_deleted_at) {
        if (!exec_sql(
                db_,
                "ALTER TABLE backups ADD COLUMN deleted_at "
                "INTEGER NOT NULL DEFAULT 0;",
                &error)) {
            return false;
        }
    }
    if (!has_deletion_note) {
        if (!exec_sql(
                db_,
                "ALTER TABLE backups ADD COLUMN deletion_note "
                "TEXT NOT NULL DEFAULT '';",
                &error)) {
            return false;
        }
    }
    Statement job_columns(db_, "PRAGMA table_info(jobs)");
    if (!job_columns) {
        return false;
    }
    bool has_owner_boot_id = false;
    bool has_owner_pid = false;
    bool has_owner_started_at = false;
    bool has_progress = false;
    bool has_cancel_requested = false;
    bool has_lease_expires_at = false;
    while (job_columns.step_row()) {
        const std::string name =
            column_text(job_columns.get(), 1);
        if (name == "owner_boot_id") {
            has_owner_boot_id = true;
        } else if (name == "owner_pid") {
            has_owner_pid = true;
        } else if (name == "owner_started_at") {
            has_owner_started_at = true;
        } else if (name == "progress") {
            has_progress = true;
        } else if (name == "cancel_requested") {
            has_cancel_requested = true;
        } else if (name == "lease_expires_at") {
            has_lease_expires_at = true;
        }
    }
    if (!has_owner_boot_id) {
        if (!exec_sql(
                db_,
                "ALTER TABLE jobs ADD COLUMN owner_boot_id "
                "TEXT NOT NULL DEFAULT '';",
                &error)) {
            return false;
        }
    }
    if (!has_owner_pid) {
        if (!exec_sql(
                db_,
                "ALTER TABLE jobs ADD COLUMN owner_pid "
                "INTEGER NOT NULL DEFAULT 0;",
                &error)) {
            return false;
        }
    }
    if (!has_owner_started_at) {
        if (!exec_sql(
                db_,
                "ALTER TABLE jobs ADD COLUMN owner_started_at "
                "INTEGER NOT NULL DEFAULT 0;",
                &error)) {
            return false;
        }
    }
    if (!has_progress) {
        if (!exec_sql(
                db_,
                "ALTER TABLE jobs ADD COLUMN progress "
                "TEXT NOT NULL DEFAULT '';",
                &error)) {
            return false;
        }
    }
    if (!has_cancel_requested) {
        if (!exec_sql(
                db_,
                "ALTER TABLE jobs ADD COLUMN cancel_requested "
                "INTEGER NOT NULL DEFAULT 0;",
                &error)) {
            return false;
        }
    }
    if (!has_lease_expires_at) {
        if (!exec_sql(
                db_,
                "ALTER TABLE jobs ADD COLUMN lease_expires_at "
                "INTEGER NOT NULL DEFAULT 0;",
                &error)) {
            return false;
        }
    }
    {
        Statement operation_columns(db_, "PRAGMA table_info(operations)");
        if (!operation_columns) {
            return false;
        }
        bool has_kind = false;
        bool has_id = false;
        bool has_hostname = false;
        bool has_boot = false;
        while (operation_columns.step_row()) {
            const std::string name =
                column_text(operation_columns.get(), 1);
            if (name == "exec_host_kind") {
                has_kind = true;
            } else if (name == "exec_host_id") {
                has_id = true;
            } else if (name == "exec_hostname") {
                has_hostname = true;
            } else if (name == "exec_boot_id") {
                has_boot = true;
            }
        }
        if (!has_kind &&
            !exec_sql(db_,
                      "ALTER TABLE operations ADD COLUMN exec_host_kind "
                      "TEXT NOT NULL DEFAULT 'unknown';",
                      &error)) {
            return false;
        }
        if (!has_id &&
            !exec_sql(db_,
                      "ALTER TABLE operations ADD COLUMN exec_host_id "
                      "TEXT NOT NULL DEFAULT '';",
                      &error)) {
            return false;
        }
        if (!has_hostname &&
            !exec_sql(db_,
                      "ALTER TABLE operations ADD COLUMN exec_hostname "
                      "TEXT NOT NULL DEFAULT '';",
                      &error)) {
            return false;
        }
        if (!has_boot &&
            !exec_sql(db_,
                      "ALTER TABLE operations ADD COLUMN exec_boot_id "
                      "TEXT NOT NULL DEFAULT '';",
                      &error)) {
            return false;
        }
    }
    std::int64_t operations = 0;
    std::int64_t indexed = 0;
    {
        Statement operation_count(
            db_, "SELECT COUNT(*) FROM operations");
        if (!operation_count || !operation_count.step_row()) {
            return false;
        }
        operations =
            sqlite3_column_int64(operation_count.get(), 0);
    }
    {
        Statement fts_count(
            db_, "SELECT COUNT(*) FROM operations_fts");
        if (!fts_count || !fts_count.step_row()) {
            return false;
        }
        indexed = sqlite3_column_int64(fts_count.get(), 0);
    }
    if (operations != indexed &&
        !exec_sql(
            db_,
            "DELETE FROM operations_fts; "
            "INSERT INTO operations_fts(rowid, tool, command, args, "
            "workspace_root, cwd, call_id) "
            "SELECT id, tool, command, args, workspace_root, cwd, "
            "call_id FROM operations;",
            &error)) {
        return false;
    }
    if (!exec_sql(
            db_,
            "CREATE INDEX IF NOT EXISTS sessions_parent "
            "ON sessions(parent_id);",
            &error)) {
        return false;
    }
    return true;
}

bool SessionStore::ensure_archive() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    std::error_code error;
    const std::filesystem::path archive_directory =
        root_ / "archive";
    std::filesystem::create_directories(archive_directory, error);
    if (error) {
        return false;
    }
    std::filesystem::create_directories(
        archive_directory / "blobs", error);
    if (error) {
        return false;
    }
    const std::filesystem::path archive_path =
        archive_directory / "jing-archive.sqlite3";
    sqlite3 *raw = nullptr;
    const int opened = sqlite3_open_v2(
        archive_path.c_str(), &raw,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE |
            SQLITE_OPEN_FULLMUTEX,
        nullptr);
    if (opened != SQLITE_OK) {
        if (raw != nullptr) {
            sqlite3_close(raw);
        }
        return false;
    }
    sqlite3_busy_timeout(raw, 5000);
    const char *schema = R"SQL(
        CREATE TABLE IF NOT EXISTS archived_events(
            id INTEGER PRIMARY KEY,
            session_id TEXT NOT NULL,
            seq INTEGER NOT NULL,
            ts INTEGER NOT NULL,
            channel TEXT NOT NULL,
            kind TEXT NOT NULL,
            title TEXT NOT NULL,
            text TEXT NOT NULL,
            artifact_id TEXT,
            UNIQUE(session_id, seq)
        );
        CREATE INDEX IF NOT EXISTS archived_events_session_seq
            ON archived_events(session_id, seq);
        CREATE INDEX IF NOT EXISTS archived_events_ts
            ON archived_events(ts);
        CREATE VIRTUAL TABLE IF NOT EXISTS archived_events_fts USING fts5(
            title,
            text,
            tokenize='trigram'
        );
        CREATE TABLE IF NOT EXISTS archived_operations(
            id INTEGER PRIMARY KEY,
            session_id TEXT NOT NULL,
            call_id TEXT NOT NULL,
            tool TEXT NOT NULL,
            command TEXT NOT NULL DEFAULT '',
            args TEXT NOT NULL DEFAULT '',
            workspace_root TEXT NOT NULL DEFAULT '',
            cwd TEXT NOT NULL DEFAULT '',
            started_at INTEGER NOT NULL,
            finished_at INTEGER,
            event_seq INTEGER NOT NULL DEFAULT 0,
            result_seq INTEGER,
            boot_id TEXT NOT NULL DEFAULT '',
            pid INTEGER,
            exec_host_kind TEXT NOT NULL DEFAULT 'unknown',
            exec_host_id TEXT NOT NULL DEFAULT '',
            exec_hostname TEXT NOT NULL DEFAULT '',
            exec_boot_id TEXT NOT NULL DEFAULT ''
        );
        CREATE INDEX IF NOT EXISTS archived_operations_session_time
            ON archived_operations(session_id, started_at);
        CREATE VIRTUAL TABLE IF NOT EXISTS archived_operations_fts USING fts5(
            tool,
            command,
            args,
            workspace_root,
            cwd,
            call_id,
            tokenize='trigram'
        );
        CREATE TABLE IF NOT EXISTS archived_session_state(
            session_id TEXT PRIMARY KEY,
            history TEXT NOT NULL
        );
        CREATE TABLE IF NOT EXISTS archived_user_checkpoints(
            session_id TEXT NOT NULL,
            entry_seq INTEGER NOT NULL,
            history TEXT NOT NULL,
            created_at INTEGER NOT NULL,
            PRIMARY KEY(session_id, entry_seq)
        );
        )SQL";
    std::string sql_error;
    if (!exec_sql(raw, schema, &sql_error)) {
        sqlite3_close(raw);
        return false;
    }
    // Upgrade archive databases created before execution-host attribution:
    // CREATE TABLE IF NOT EXISTS does not add missing columns.
    {
        bool has_kind = false;
        sqlite3_stmt *columns = nullptr;
        if (sqlite3_prepare_v2(raw, "PRAGMA table_info(archived_operations)",
                               -1, &columns, nullptr) == SQLITE_OK) {
            while (sqlite3_step(columns) == SQLITE_ROW) {
                const unsigned char *name =
                    sqlite3_column_text(columns, 1);
                if (name != nullptr &&
                    std::strcmp(reinterpret_cast<const char *>(name),
                                "exec_host_kind") == 0) {
                    has_kind = true;
                }
            }
            sqlite3_finalize(columns);
        }
        if (!has_kind) {
            (void)exec_sql(raw,
                           "ALTER TABLE archived_operations ADD COLUMN "
                           "exec_host_kind TEXT NOT NULL DEFAULT 'unknown';"
                           "ALTER TABLE archived_operations ADD COLUMN "
                           "exec_host_id TEXT NOT NULL DEFAULT '';"
                           "ALTER TABLE archived_operations ADD COLUMN "
                           "exec_hostname TEXT NOT NULL DEFAULT '';"
                           "ALTER TABLE archived_operations ADD COLUMN "
                           "exec_boot_id TEXT NOT NULL DEFAULT '';",
                           &sql_error);
        }
    }
    sqlite3_close(raw);
    std::string escaped;
    const std::string archive_text = archive_path.string();
    for (const char character : archive_text) {
        if (character == '\'') {
            escaped += "''";
        } else {
            escaped.push_back(character);
        }
    }
    const std::string attach =
        "ATTACH DATABASE '" + escaped + "' AS archive;";
    return exec_sql(db_, attach.c_str(), &sql_error);
}

bool SessionStore::reload_sessions() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    summaries_.clear();
    summaries_snapshot_.reset();
    Statement statement(
        db_,
        "SELECT id, title, created_at, updated_at, entry_count, parent_id, "
        "archived "
        "FROM sessions ORDER BY updated_at DESC, id DESC");
    if (!statement) {
        return false;
    }
    while (statement.step_row()) {
        SessionSummary summary;
        summary.id = column_text(statement.get(), 0);
        summary.title =
                trim_incomplete_utf8_tail(column_text(statement.get(), 1));
        summary.created_at = sqlite3_column_int64(statement.get(), 2);
        summary.updated_at = sqlite3_column_int64(statement.get(), 3);
        summary.entry_count = static_cast<std::size_t>(
            sqlite3_column_int64(statement.get(), 4));
        summary.parent_id = column_text(statement.get(), 5);
        summary.archived =
            sqlite3_column_int(statement.get(), 6) != 0;
        if (!summary.id.empty()) {
            summaries_.push_back(std::move(summary));
        }
    }
    return true;
}

void SessionStore::update_current_summary() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (current_id_.empty()) {
        return;
    }
    summaries_snapshot_.reset();
    auto found = std::find_if(
        summaries_.begin(), summaries_.end(),
        [&](const SessionSummary &summary) {
            return summary.id == current_id_;
        });
    if (found == summaries_.end()) {
        SessionSummary summary;
        summary.id = current_id_;
        summary.title = current_title_;
        summary.created_at = created_at_;
        summary.updated_at = updated_at_;
        summary.entry_count = current_entry_count_;
        summary.parent_id = current_parent_id_;
        summary.archived = current_archived_;
        summaries_.push_back(std::move(summary));
    } else {
        found->title = current_title_;
        found->updated_at = updated_at_;
        found->entry_count = current_entry_count_;
        found->parent_id = current_parent_id_;
        found->archived = current_archived_;
    }
    std::sort(summaries_.begin(), summaries_.end(),
              [](const SessionSummary &left,
                 const SessionSummary &right) {
                  return left.updated_at > right.updated_at;
              });
}

bool SessionStore::create_new() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    current_id_ = new_session_id();
    current_title_ = "新对话";
    current_parent_id_.clear();
    current_archived_ = false;
    created_at_ = now_ms();
    updated_at_ = created_at_;
    entries_.clear();
    entries_snapshot_.reset();
    history_ = nlohmann::json::array();
    history_versions_[current_id_] = 0;
    current_entry_count_ = 0;
    model_.clear();
    reasoning_effort_.clear();
    permission_mode_.clear();
    prompt_tokens_ = 0;
    context_prefix_start_ = 0;
    context_bytes_per_token_ = 0.0;
    {
        std::lock_guard lock(*goal_mutex_);
        goal_.clear();
    }
    next_entry_id_ = 1;
    Statement statement(
        db_,
        "INSERT INTO sessions(id, title, created_at, updated_at, entry_count) "
        "VALUES(?, ?, ?, ?, 0)");
    if (!statement) {
        current_id_.clear();
        return false;
    }
    statement.bind_text(1, current_id_);
    statement.bind_text(2, current_title_);
    statement.bind_int64(3, created_at_);
    statement.bind_int64(4, updated_at_);
    if (!statement.step_done()) {
        current_id_.clear();
        return false;
    }
    update_current_summary();
    return true;
}

bool SessionStore::fork_current() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty()) {
        return false;
    }
    const std::string source_id = current_id_;
    const std::string source_title = current_title_;
    const std::string source_model = model_;
    const std::string source_effort = reasoning_effort_;
    const std::string source_permission = permission_mode_;
    const std::uint64_t source_prompt_tokens = prompt_tokens_;
    const std::uint64_t source_context_prefix_start = context_prefix_start_;
    const double source_context_bytes_per_token =
        context_bytes_per_token_;
    const nlohmann::json source_history = history_;
    std::map<std::uint64_t, std::string> source_checkpoints;
    {
        Statement cp(
            db_,
            "SELECT entry_seq, history FROM user_checkpoints "
            "WHERE session_id = ? ORDER BY entry_seq");
        if (!cp) {
            return false;
        }
        cp.bind_text(1, source_id);
        while (cp.step_row()) {
            source_checkpoints.emplace(
                static_cast<std::uint64_t>(
                    sqlite3_column_int64(cp.get(), 0)),
                history_blob(cp.get(), 1));
        }
    }
    if (!create_new()) {
        return false;
    }
    std::vector<std::pair<std::uint64_t, std::string>>
        copied_checkpoints;
    std::uint64_t after_seq = 0;
    for (;;) {
        const std::vector<Entry> entries =
            read_entries(source_id, after_seq, 200);
        if (entries.empty()) {
            break;
        }
        for (const Entry &entry : entries) {
            std::string text = entry.text;
            if (!entry.artifact_id.empty()) {
                const auto full = read_artifact(
                    entry.artifact_id, 0, 16u * 1024u * 1024u);
                if (full) {
                    text = *full;
                }
            }
            if (!append(entry.channel, entry.kind, entry.title,
                        std::move(text), entry.timestamp)) {
                return false;
            }
            const auto checkpoint_found =
                source_checkpoints.find(entry.id);
            if (checkpoint_found != source_checkpoints.end()) {
                copied_checkpoints.emplace_back(
                    newest_entry_id(), checkpoint_found->second);
            }
            after_seq = std::max(after_seq, entry.id);
        }
        if (entries.size() < 200) {
            break;
        }
    }
    for (const auto &[new_seq, stored] : copied_checkpoints) {
        const auto text = decompress_history(stored);
        if (!text) {
            continue;
        }
        try {
            const nlohmann::json history =
                nlohmann::json::parse(*text);
            if (history.is_array()) {
                (void)save_user_checkpoint(new_seq, history);
            }
        } catch (...) {
        }
    }
    if (!set_agent_history(source_history) || !save_agent_history()) {
        return false;
    }
    if (!source_model.empty() && !source_effort.empty()) {
        (void)set_model_settings(source_model, source_effort);
    }
    if (!source_permission.empty()) {
        (void)set_permission_mode(source_permission);
    }
    if (source_prompt_tokens != 0) {
        (void)set_prompt_tokens(source_prompt_tokens);
    }
    if (source_context_prefix_start != 0 ||
        source_context_bytes_per_token > 0) {
        (void)set_context_window_cursor(source_context_prefix_start,
                                        source_context_bytes_per_token);
    }
    const std::string title =
        source_title.empty() ? "新对话 · 分支"
                             : source_title + " · 分支";
    const std::int64_t updated = now_ms();
    Statement update(
        db_,
        "UPDATE sessions SET parent_id = ?, title = ?, updated_at = ? "
        "WHERE id = ?");
    if (!update) {
        return false;
    }
    update.bind_text(1, source_id);
    update.bind_text(2, title);
    update.bind_int64(3, updated);
    update.bind_text(4, current_id_);
    if (!update.step_done()) {
        return false;
    }
    current_title_ = title;
    current_parent_id_ = source_id;
    updated_at_ = updated;
    update_current_summary();
    return true;
}

bool SessionStore::save_user_checkpoint(
    std::uint64_t entry_seq, const nlohmann::json &history) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty() || !history.is_array()) {
        return false;
    }
    Statement kind_statement(
        db_, "SELECT kind FROM events WHERE session_id = ? AND seq = ?");
    if (!kind_statement) {
        return false;
    }
    kind_statement.bind_text(1, current_id_);
    kind_statement.bind_int64(2, static_cast<std::int64_t>(entry_seq));
    if (!kind_statement.step_row() ||
        parse_kind(column_text(kind_statement.get(), 0)) !=
            Entry::Kind::user) {
        return false;
    }
    try {
        Statement statement(
            db_,
            "INSERT INTO user_checkpoints(session_id, entry_seq, history, "
            "created_at) VALUES(?, ?, ?, ?) "
            "ON CONFLICT(session_id, entry_seq) DO UPDATE SET "
            "history = excluded.history, created_at = excluded.created_at");
        if (!statement) {
            return false;
        }
        statement.bind_text(1, current_id_);
        statement.bind_int64(2, static_cast<std::int64_t>(entry_seq));
        const std::string json = history.dump();
        const std::string compressed = compress_history(json);
        if (!compressed.empty()) {
            statement.bind_blob(3, compressed);
        } else {
            statement.bind_text(3, json);
        }
        statement.bind_int64(4, now_ms());
        if (!statement.step_done()) {
            return false;
        }
        Statement prune(
            db_,
            "DELETE FROM user_checkpoints WHERE session_id = ? AND "
            "entry_seq NOT IN (SELECT entry_seq FROM user_checkpoints "
            "WHERE session_id = ? ORDER BY entry_seq DESC LIMIT ?)");
        if (prune) {
            prune.bind_text(1, current_id_);
            prune.bind_text(2, current_id_);
            prune.bind_int64(
                3, static_cast<std::int64_t>(max_user_checkpoints));
            (void)prune.step_done();
        }
        return true;
    } catch (...) {
        return false;
    }
}

std::optional<nlohmann::json>
SessionStore::user_checkpoint(std::uint64_t entry_seq) const {
    if (db_ == nullptr || current_id_.empty()) {
        return std::nullopt;
    }
    Statement statement(
        db_,
        "SELECT history FROM user_checkpoints "
        "WHERE session_id = ? AND entry_seq = ?");
    if (!statement) {
        return std::nullopt;
    }
    statement.bind_text(1, current_id_);
    statement.bind_int64(2, static_cast<std::int64_t>(entry_seq));
    if (!statement.step_row()) {
        return std::nullopt;
    }
    const auto text =
        decompress_history(history_blob(statement.get(), 0));
    if (!text) {
        return std::nullopt;
    }
    try {
        nlohmann::json history = nlohmann::json::parse(*text);
        if (!history.is_array()) {
            return std::nullopt;
        }
        return history;
    } catch (...) {
        return std::nullopt;
    }
}

bool SessionStore::fork_from_entry(std::uint64_t entry_seq,
                                   std::string &prefill) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty() || entry_seq == 0) {
        return false;
    }
    const std::string source_id = current_id_;
    const std::string source_title = current_title_;
    const std::string source_model = model_;
    const std::string source_effort = reasoning_effort_;
    const std::string source_permission = permission_mode_;
    const std::optional<nlohmann::json> checkpoint =
        user_checkpoint(entry_seq);
    if (!checkpoint) {
        return false;
    }

    Entry selected;
    bool found_selected = false;
    for (std::uint64_t after_seq = 0;;) {
        const std::vector<Entry> batch =
            read_entries(source_id, after_seq, 200);
        if (batch.empty()) {
            break;
        }
        for (const Entry &entry : batch) {
            after_seq = entry.id;
            if (entry.id < entry_seq) {
                continue;
            }
            if (entry.id == entry_seq) {
                selected = entry;
                found_selected = true;
                break;
            }
        }
        if (found_selected || batch.size() < 200) {
            break;
        }
    }
    if (!found_selected || selected.kind != Entry::Kind::user) {
        return false;
    }
    std::string selected_text = selected.text;
    if (!selected.artifact_id.empty()) {
        const auto full = read_artifact(selected.artifact_id, 0,
                                        16u * 1024u * 1024u);
        if (!full) {
            return false;
        }
        selected_text = *full;
    }

    std::map<std::uint64_t, std::string> source_checkpoints;
    {
        Statement cp(
            db_,
            "SELECT entry_seq, history FROM user_checkpoints "
            "WHERE session_id = ? AND entry_seq < ? ORDER BY entry_seq");
        if (!cp) {
            return false;
        }
        cp.bind_text(1, source_id);
        cp.bind_int64(2, static_cast<std::int64_t>(entry_seq));
        while (cp.step_row()) {
            source_checkpoints.emplace(
                static_cast<std::uint64_t>(
                    sqlite3_column_int64(cp.get(), 0)),
                history_blob(cp.get(), 1));
        }
    }

    if (!create_new()) {
        return false;
    }
    std::vector<std::pair<std::uint64_t, std::string>>
        copied_checkpoints;
    std::uint64_t after_seq = 0;
    for (;;) {
        const std::vector<Entry> batch =
            read_entries(source_id, after_seq, 200);
        if (batch.empty()) {
            break;
        }
        bool reached_selected = false;
        for (const Entry &entry : batch) {
            after_seq = entry.id;
            if (entry.id >= entry_seq) {
                reached_selected = true;
                break;
            }
            std::string text = entry.text;
            if (!entry.artifact_id.empty()) {
                const auto full = read_artifact(
                    entry.artifact_id, 0, 16u * 1024u * 1024u);
                if (full) {
                    text = *full;
                }
            }
            if (!append(entry.channel, entry.kind, entry.title,
                        std::move(text), entry.timestamp)) {
                return false;
            }
            const auto checkpoint_found =
                source_checkpoints.find(entry.id);
            if (checkpoint_found != source_checkpoints.end()) {
                copied_checkpoints.emplace_back(
                    newest_entry_id(), checkpoint_found->second);
            }
        }
        if (reached_selected || batch.size() < 200) {
            break;
        }
    }
    for (const auto &[new_seq, stored] : copied_checkpoints) {
        const auto text = decompress_history(stored);
        if (!text) {
            continue;
        }
        try {
            const nlohmann::json history =
                nlohmann::json::parse(*text);
            if (history.is_array()) {
                (void)save_user_checkpoint(new_seq, history);
            }
        } catch (...) {
        }
    }
    if (!set_agent_history(*checkpoint) || !save_agent_history()) {
        return false;
    }
    if (!source_model.empty() && !source_effort.empty()) {
        (void)set_model_settings(source_model, source_effort);
    }
    if (!source_permission.empty()) {
        (void)set_permission_mode(source_permission);
    }
    const std::string title =
        source_title.empty() ? "新对话 · 分支"
                             : source_title + " · 分支";
    const std::int64_t updated = now_ms();
    Statement update(
        db_,
        "UPDATE sessions SET parent_id = ?, title = ?, updated_at = ? "
        "WHERE id = ?");
    if (!update) {
        return false;
    }
    update.bind_text(1, source_id);
    update.bind_text(2, title);
    update.bind_int64(3, updated);
    update.bind_text(4, current_id_);
    if (!update.step_done()) {
        return false;
    }
    current_title_ = title;
    current_parent_id_ = source_id;
    updated_at_ = updated;
    update_current_summary();
    prefill = std::move(selected_text);
    return true;
}

bool SessionStore::rename_session(std::string_view id,
                                  std::string_view title) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty()) {
        return false;
    }
    std::string trimmed = trim_copy(title);
    if (trimmed.empty()) {
        return false;
    }
    // Keep titles single-line and bounded (80 bytes at a UTF-8 boundary).
    trimmed.erase(
        std::remove_if(trimmed.begin(), trimmed.end(),
                       [](char c) { return c == '\n' || c == '\r'; }),
        trimmed.end());
    if (trimmed.size() > 80) {
        std::size_t cut = 80;
        while (cut > 0 &&
               (static_cast<unsigned char>(trimmed[cut]) & 0xC0u) ==
                   0x80u) {
            --cut;
        }
        trimmed.resize(cut);
    }
    Statement update(db_, "UPDATE sessions SET title = ? WHERE id = ?");
    if (!update) {
        return false;
    }
    update.bind_text(1, trimmed);
    update.bind_text(2, id);
    if (!update.step_done()) {
        return false;
    }
    if (id == current_id_) {
        current_title_ = trimmed;
    }
    for (SessionSummary &summary : summaries_) {
        if (summary.id == id) {
            summary.title = trimmed;
            break;
        }
    }
    summaries_snapshot_.reset();
    return true;
}

bool SessionStore::truncate_from_entry(std::uint64_t entry_seq,
                                       std::string &prefill) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty() || entry_seq == 0) {
        return false;
    }
    Entry selected;
    bool found = false;
    for (const Entry &entry : entries_) {
        if (entry.id == entry_seq) {
            selected = entry;
            found = true;
            break;
        }
    }
    if (!found || selected.kind != Entry::Kind::user) {
        return false;
    }
    const std::optional<nlohmann::json> checkpoint =
        user_checkpoint(entry_seq);
    if (!checkpoint) {
        return false;
    }
    std::string selected_text = selected.text;
    if (!selected.artifact_id.empty()) {
        const auto full = read_artifact(selected.artifact_id, 0,
                                        16u * 1024u * 1024u);
        if (!full) {
            return false;
        }
        selected_text = *full;
    }
    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
        return false;
    }
    bool ok = true;
    {
        Statement fts(
            db_,
            "DELETE FROM events_fts WHERE rowid IN ("
            "SELECT id FROM events WHERE session_id = ? AND seq >= ?)");
        ok = static_cast<bool>(fts);
        if (ok) {
            fts.bind_text(1, current_id_);
            fts.bind_int64(2, static_cast<std::int64_t>(entry_seq));
            ok = fts.step_done();
        }
    }
    if (ok) {
        Statement del(
            db_,
            "DELETE FROM events WHERE session_id = ? AND seq >= ?");
        ok = static_cast<bool>(del);
        if (ok) {
            del.bind_text(1, current_id_);
            del.bind_int64(2, static_cast<std::int64_t>(entry_seq));
            ok = del.step_done();
        }
    }
    if (ok) {
        Statement del_ops(
            db_,
            "DELETE FROM operations WHERE session_id = ? AND "
            "event_seq >= ?");
        ok = static_cast<bool>(del_ops);
        if (ok) {
            del_ops.bind_text(1, current_id_);
            del_ops.bind_int64(2, static_cast<std::int64_t>(entry_seq));
            ok = del_ops.step_done();
        }
    }
    if (ok) {
        Statement del_checkpoints(
            db_,
            "DELETE FROM user_checkpoints WHERE session_id = ? AND "
            "entry_seq >= ?");
        ok = static_cast<bool>(del_checkpoints);
        if (ok) {
            del_checkpoints.bind_text(1, current_id_);
            del_checkpoints.bind_int64(
                2, static_cast<std::int64_t>(entry_seq));
            ok = del_checkpoints.step_done();
        }
    }
    const std::int64_t updated = now_ms();
    if (ok) {
        Statement update(
            db_,
            "UPDATE sessions SET entry_count = (SELECT COUNT(*) FROM "
            "events WHERE session_id = ?), updated_at = ? WHERE id = ?");
        ok = static_cast<bool>(update);
        if (ok) {
            update.bind_text(1, current_id_);
            update.bind_int64(2, updated);
            update.bind_text(3, current_id_);
            ok = update.step_done();
        }
    }
    if (ok) {
        ok = exec_sql(db_, "COMMIT;");
    }
    if (!ok) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    entries_.erase(
        std::remove_if(entries_.begin(), entries_.end(),
                       [&](const Entry &entry) {
                           return entry.id >= entry_seq;
                       }),
        entries_.end());
    entries_snapshot_.reset();
    current_entry_count_ = entries_.size();
    next_entry_id_ = entry_seq;
    updated_at_ = updated;
    (void)set_agent_history(*checkpoint);
    (void)save_agent_history();
    if (entries_.empty() && current_title_ != "新对话") {
        current_title_ = "新对话";
        Statement title_update(db_,
                               "UPDATE sessions SET title = ? WHERE id = ?");
        if (title_update) {
            title_update.bind_text(1, current_title_);
            title_update.bind_text(2, current_id_);
            (void)title_update.step_done();
        }
    }
    update_current_summary();
    prefill = std::move(selected_text);
    return true;
}

std::vector<std::string>
SessionStore::session_tree_ids(std::string_view id) const {
    std::vector<std::string> result;
    if (db_ == nullptr || id.empty()) {
        return result;
    }
    std::vector<std::pair<std::string, std::string>> rows;
    {
        Statement statement(
            db_,
            "SELECT id, COALESCE(parent_id, '') FROM sessions");
        if (!statement) {
            return result;
        }
        while (statement.step_row()) {
            rows.emplace_back(column_text(statement.get(), 0),
                              column_text(statement.get(), 1));
        }
    }
    std::vector<std::string> pending{std::string(id)};
    std::vector<bool> seen(rows.size(), false);
    while (!pending.empty()) {
        std::string current = std::move(pending.back());
        pending.pop_back();
        if (std::find(result.begin(), result.end(), current) !=
            result.end()) {
            continue;
        }
        result.push_back(current);
        for (std::size_t index = 0; index < rows.size(); ++index) {
            if (seen[index] || rows[index].second != current) {
                continue;
            }
            seen[index] = true;
            pending.push_back(rows[index].first);
        }
    }
    return result;
}

bool SessionStore::delete_session_tree(std::string_view id,
                                       std::size_t *deleted_sessions) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty()) {
        return false;
    }
    const std::vector<std::string> tree = session_tree_ids(id);
    if (tree.empty()) {
        return false;
    }
    if (!current_id_.empty() &&
        std::find(tree.begin(), tree.end(), current_id_) != tree.end()) {
        // Callers must switch to another session first.
        return false;
    }
    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
        return false;
    }
    const auto run_delete = [&](const char *sql,
                                const std::string &session_id) -> bool {
        Statement statement(db_, sql);
        if (!statement) {
            return false;
        }
        statement.bind_text(1, session_id);
        return statement.step_done();
    };
    bool ok = true;
    for (const std::string &session_id : tree) {
        // FTS shadow tables are not driven by foreign keys/triggers.
        ok = run_delete(
                 "DELETE FROM events_fts WHERE rowid IN ("
                 "SELECT id FROM events WHERE session_id = ?)",
                 session_id) &&
             run_delete("DELETE FROM events WHERE session_id = ?",
                        session_id) &&
             run_delete("DELETE FROM operations WHERE session_id = ?",
                        session_id) &&
             run_delete("DELETE FROM session_state WHERE session_id = ?",
                        session_id) &&
             run_delete(
                 "DELETE FROM user_checkpoints WHERE session_id = ?",
                 session_id) &&
             run_delete(
                 "DELETE FROM session_settings WHERE session_id = ?",
                 session_id) &&
             run_delete(
                 "DELETE FROM session_todos WHERE session_id = ?",
                 session_id) &&
             run_delete("DELETE FROM sessions WHERE id = ?", session_id);
        if (!ok) {
            break;
        }
    }
    if (!ok) {
        exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (!exec_sql(db_, "COMMIT;")) {
        exec_sql(db_, "ROLLBACK;");
        return false;
    }
    (void)reload_sessions();
    if (deleted_sessions != nullptr) {
        *deleted_sessions = tree.size();
    }
    return true;
}

bool SessionStore::maybe_optimize_search_index() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr) {
        return false;
    }
    constexpr std::int64_t optimize_event_delta = 2000;
    std::int64_t count = 0;
    {
        Statement statement(db_, "SELECT COUNT(*) FROM events");
        if (!statement || !statement.step_row()) {
            return false;
        }
        count = sqlite3_column_int64(statement.get(), 0);
    }
    std::int64_t last = -1;
    if (const auto marker = app_setting("fts_optimize_events")) {
        try {
            last = std::stoll(*marker);
        } catch (...) {
            last = -1;
        }
    }
    if (last >= 0 && count - last < optimize_event_delta) {
        return true;
    }
    if (last < 0 && count < optimize_event_delta) {
        // Small database: nothing worth merging yet.
        (void)set_app_setting("fts_optimize_events", std::to_string(count));
        return true;
    }
    std::string sql_error;
    if (!exec_sql(db_,
                  "INSERT INTO events_fts(events_fts) VALUES('optimize');",
                  &sql_error)) {
        return false;
    }
    (void)exec_sql(db_,
                   "INSERT INTO operations_fts(operations_fts) "
                   "VALUES('optimize');",
                   &sql_error);
    (void)set_app_setting("fts_optimize_events", std::to_string(count));
    (void)exec_sql(db_, "PRAGMA wal_checkpoint(TRUNCATE);", &sql_error);
    (void)exec_sql(db_, "VACUUM;", &sql_error);
    return true;
}

bool SessionStore::vacuum_would_reclaim() const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr) {
        return false;
    }
    long long pages = 0;
    long long free_pages = 0;
    {
        Statement statement(db_, "PRAGMA page_count");
        if (!statement || !statement.step_row()) {
            return true;
        }
        pages = sqlite3_column_int64(statement.get(), 0);
    }
    {
        Statement statement(db_, "PRAGMA freelist_count");
        if (!statement || !statement.step_row()) {
            return true;
        }
        free_pages = sqlite3_column_int64(statement.get(), 0);
    }
    if (pages <= 0) {
        return false;
    }
    // Reclaim when at least 25% of the file is free pages or when more than
    // 4 MB is free (page size is fixed at 4096 by the schema pragmas).
    return free_pages * 4 >= pages || free_pages * 4096 >= 4 * 1024 * 1024;
}

bool SessionStore::compress_legacy_histories() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr) {
        return false;
    }
    if (const auto marker = app_setting("history_compression");
        marker && *marker == "1") {
        return true;
    }
    struct Pending {
        std::string session_id;
        std::int64_t key = 0;  // entry_seq for checkpoints
        std::string compressed;
    };
    std::vector<Pending> checkpoint_updates;
    std::vector<Pending> state_updates;
    {
        Statement select(
            db_,
            "SELECT session_id, entry_seq, history FROM user_checkpoints "
            "WHERE typeof(history) = 'text' AND length(history) > 4096");
        if (!select) {
            return false;
        }
        while (select.step_row()) {
            const std::string text = column_text(select.get(), 2);
            const std::string compressed = compress_history(text);
            if (compressed.empty()) {
                continue;
            }
            Pending pending;
            pending.session_id = column_text(select.get(), 0);
            pending.key = sqlite3_column_int64(select.get(), 1);
            pending.compressed = compressed;
            checkpoint_updates.push_back(std::move(pending));
        }
    }
    {
        Statement select(
            db_,
            "SELECT session_id, history FROM session_state "
            "WHERE typeof(history) = 'text' AND length(history) > 4096");
        if (!select) {
            return false;
        }
        while (select.step_row()) {
            const std::string text = column_text(select.get(), 1);
            const std::string compressed = compress_history(text);
            if (compressed.empty()) {
                continue;
            }
            Pending pending;
            pending.session_id = column_text(select.get(), 0);
            pending.compressed = compressed;
            state_updates.push_back(std::move(pending));
        }
    }
    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
        return false;
    }
    bool ok = true;
    for (const Pending &pending : checkpoint_updates) {
        Statement update(
            db_,
            "UPDATE user_checkpoints SET history = ? "
            "WHERE session_id = ? AND entry_seq = ?");
        if (!update) {
            ok = false;
            break;
        }
        update.bind_blob(1, pending.compressed);
        update.bind_text(2, pending.session_id);
        update.bind_int64(3, pending.key);
        if (!update.step_done()) {
            ok = false;
            break;
        }
    }
    for (const Pending &pending : state_updates) {
        if (!ok) {
            break;
        }
        Statement update(
            db_, "UPDATE session_state SET history = ? WHERE session_id = ?");
        if (!update) {
            ok = false;
            break;
        }
        update.bind_blob(1, pending.compressed);
        update.bind_text(2, pending.session_id);
        if (!update.step_done()) {
            ok = false;
            break;
        }
    }
    if (!ok) {
        exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (!exec_sql(db_, "COMMIT;")) {
        exec_sql(db_, "ROLLBACK;");
        return false;
    }
    (void)set_app_setting("history_compression", "1");
    if (!checkpoint_updates.empty() || !state_updates.empty()) {
        // Rewrite the file once so freed pages return to the filesystem.
        std::string sql_error;
        (void)exec_sql(db_, "PRAGMA wal_checkpoint(TRUNCATE);",
                       &sql_error);
        (void)exec_sql(db_, "VACUUM;", &sql_error);
    }
    return true;
}

bool SessionStore::import_session(std::string_view id,
                                  std::string_view title,
                                  std::string_view parent_id,
                                  bool archived, std::int64_t created_at,
                                  std::int64_t updated_at) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty()) {
        return false;
    }
    Statement statement(
        db_,
        "INSERT INTO sessions(id, title, created_at, updated_at, "
        "entry_count, parent_id, archived) VALUES(?, ?, ?, ?, 0, ?, ?) "
        "ON CONFLICT(id) DO UPDATE SET title = excluded.title, "
        "updated_at = excluded.updated_at, archived = excluded.archived");
    if (!statement) {
        return false;
    }
    statement.bind_text(1, id);
    statement.bind_text(2, title.empty() ? std::string_view("新对话")
                                         : title);
    statement.bind_int64(3, created_at);
    statement.bind_int64(4, updated_at);
    statement.bind_text(5, parent_id);
    statement.bind_int64(6, archived ? 1 : 0);
    if (!statement.step_done()) {
        return false;
    }
    reload_sessions();
    return true;
}

bool SessionStore::set_archived(std::string_view id, bool archived) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty()) {
        return false;
    }
    Statement update(db_, "UPDATE sessions SET archived = ? WHERE id = ?");
    if (!update) {
        return false;
    }
    update.bind_int64(1, archived ? 1 : 0);
    update.bind_text(2, id);
    if (!update.step_done()) {
        return false;
    }
    if (id == current_id_) {
        current_archived_ = archived;
        update_current_summary();
    }
    for (SessionSummary &summary : summaries_) {
        if (summary.id == id) {
            summary.archived = archived;
        }
    }
    summaries_snapshot_.reset();
    return true;
}

std::optional<std::string>
SessionStore::app_setting(std::string_view key) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || key.empty()) {
        return std::nullopt;
    }
    Statement statement(db_,
                        "SELECT value FROM app_settings WHERE key = ?");
    if (!statement) {
        return std::nullopt;
    }
    statement.bind_text(1, key);
    if (!statement.step_row()) {
        return std::nullopt;
    }
    return column_text(statement.get(), 0);
}

bool SessionStore::set_app_setting(std::string_view key,
                                   std::string_view value) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || key.empty()) {
        return false;
    }
    Statement statement(
        db_,
        "INSERT INTO app_settings(key, value, updated_at) "
        "VALUES(?, ?, ?) "
        "ON CONFLICT(key) DO UPDATE SET "
        "value = excluded.value, updated_at = excluded.updated_at");
    if (!statement) {
        return false;
    }
    statement.bind_text(1, key);
    statement.bind_text(2, value);
    statement.bind_int64(3, now_ms());
    return statement.step_done();
}

bool SessionStore::begin_operation(std::string_view call_id,
                                   std::string_view tool,
                                   std::string_view command,
                                   std::string_view args,
                                   std::string_view workspace_root,
                                   std::string_view cwd,
                                   std::uint64_t event_seq,
                                   const ExecHostInfo &exec_host) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty() || call_id.empty()) {
        return false;
    }
    const std::string kind =
        exec_host.kind.empty() ? "local" : exec_host.kind;
    const std::string boot =
        exec_host.boot_id.empty() ? read_boot_id() : exec_host.boot_id;
    // Default (local) callers may leave id/hostname empty; fill them from
    // this machine so every ledger row carries a host identity.
    std::string host_id = exec_host.id;
    std::string host_name = exec_host.hostname;
    if (kind == "local") {
        if (host_id.empty()) {
            host_id = local_machine_id();
        }
        if (host_name.empty()) {
            host_name = local_hostname();
        }
    }
    Statement statement(
        db_,
        "INSERT INTO operations(session_id, call_id, tool, command, "
        "args, workspace_root, cwd, started_at, event_seq, boot_id, "
        "pid, exec_host_kind, exec_host_id, exec_hostname, "
        "exec_boot_id) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, NULL, "
        "?, ?, ?, ?) "
        "ON CONFLICT(session_id, call_id) DO UPDATE SET "
        "tool = excluded.tool, command = excluded.command, "
        "args = excluded.args, workspace_root = excluded.workspace_root, "
        "cwd = excluded.cwd, started_at = excluded.started_at, "
        "finished_at = NULL, result_seq = NULL, "
        "event_seq = excluded.event_seq, "
        "boot_id = excluded.boot_id, pid = NULL, "
        "exec_host_kind = excluded.exec_host_kind, "
        "exec_host_id = excluded.exec_host_id, "
        "exec_hostname = excluded.exec_hostname, "
        "exec_boot_id = excluded.exec_boot_id");
    if (!statement) {
        return false;
    }
    statement.bind_text(1, current_id_);
    statement.bind_text(2, call_id);
    statement.bind_text(3, tool);
    statement.bind_text(4, redact_sensitive(command));
    statement.bind_text(5, redact_sensitive(args));
    statement.bind_text(6, workspace_root);
    statement.bind_text(7, cwd);
    statement.bind_int64(8, now_ms());
    statement.bind_int64(9, static_cast<std::int64_t>(event_seq));
    statement.bind_text(10, boot);
    statement.bind_text(11, kind);
    statement.bind_text(12, host_id);
    statement.bind_text(13, host_name);
    statement.bind_text(14, boot);
    return statement.step_done();
}

bool SessionStore::finish_operation(std::string_view call_id,
                                    std::uint64_t result_seq,
                                    std::int32_t pid) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty() || call_id.empty()) {
        return false;
    }
    Statement statement(
        db_,
        "UPDATE operations SET finished_at = ?, result_seq = ?, "
        "pid = CASE WHEN ? > 0 THEN ? ELSE pid END "
        "WHERE session_id = ? AND call_id = ?");
    if (!statement) {
        return false;
    }
    statement.bind_int64(1, now_ms());
    statement.bind_int64(2, static_cast<std::int64_t>(result_seq));
    statement.bind_int64(3, pid);
    statement.bind_int64(4, pid);
    statement.bind_text(5, current_id_);
    statement.bind_text(6, call_id);
    return statement.step_done();
}

std::optional<Operation>
SessionStore::operation(std::string_view call_id) const {
    if (db_ == nullptr || current_id_.empty() || call_id.empty()) {
        return std::nullopt;
    }
    Statement statement(
        db_,
        "SELECT id, session_id, call_id, tool, command, args, "
        "workspace_root, cwd, started_at, finished_at, event_seq, "
        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id "
        "FROM ("
        "SELECT id, session_id, call_id, tool, command, args, "
        "workspace_root, cwd, started_at, finished_at, event_seq, "
        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id FROM operations "
        "WHERE session_id = ? AND call_id = ? "
        "UNION ALL "
        "SELECT id, session_id, call_id, tool, command, args, "
        "workspace_root, cwd, started_at, finished_at, event_seq, "
        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id FROM archived_operations "
        "WHERE session_id = ? AND call_id = ?"
        ") LIMIT 1");
    if (!statement) {
        return std::nullopt;
    }
    statement.bind_text(1, current_id_);
    statement.bind_text(2, call_id);
    statement.bind_text(3, current_id_);
    statement.bind_text(4, call_id);
    if (!statement.step_row()) {
        return std::nullopt;
    }
    Operation result;
    result.id = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement.get(), 0));
    result.session_id = column_text(statement.get(), 1);
    result.call_id = column_text(statement.get(), 2);
    result.tool = column_text(statement.get(), 3);
    result.command = column_text(statement.get(), 4);
    result.args = column_text(statement.get(), 5);
    result.workspace_root = column_text(statement.get(), 6);
    result.cwd = column_text(statement.get(), 7);
    result.started_at = sqlite3_column_int64(statement.get(), 8);
    result.finished_at = sqlite3_column_int64(statement.get(), 9);
    result.event_seq = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement.get(), 10));
    result.result_seq = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement.get(), 11));
    result.boot_id = column_text(statement.get(), 12);
    result.pid = static_cast<std::int32_t>(
        sqlite3_column_int64(statement.get(), 13));
    result.exec_host_kind = column_text(statement.get(), 14);
    result.exec_host_id = column_text(statement.get(), 15);
    result.exec_hostname = column_text(statement.get(), 16);
    result.exec_boot_id = column_text(statement.get(), 17);
    return result;
}

std::optional<Operation>
SessionStore::operation_by_id(std::uint64_t id) const {
    if (db_ == nullptr || id == 0) {
        return std::nullopt;
    }
    Statement statement(
        db_,
        "SELECT id, session_id, call_id, tool, command, args, "
        "workspace_root, cwd, started_at, finished_at, event_seq, "
        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id FROM ("
        "SELECT id, session_id, call_id, tool, command, args, "
        "workspace_root, cwd, started_at, finished_at, event_seq, "
        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id FROM operations WHERE id = ? "
        "UNION ALL "
        "SELECT id, session_id, call_id, tool, command, args, "
        "workspace_root, cwd, started_at, finished_at, event_seq, "
        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id FROM archived_operations "
        "WHERE id = ?"
        ") LIMIT 1");
    if (!statement) {
        return std::nullopt;
    }
    statement.bind_int64(1, static_cast<std::int64_t>(id));
    statement.bind_int64(2, static_cast<std::int64_t>(id));
    if (!statement.step_row()) {
        return std::nullopt;
    }
    Operation result;
    result.id = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement.get(), 0));
    result.session_id = column_text(statement.get(), 1);
    result.call_id = column_text(statement.get(), 2);
    result.tool = column_text(statement.get(), 3);
    result.command = column_text(statement.get(), 4);
    result.args = column_text(statement.get(), 5);
    result.workspace_root = column_text(statement.get(), 6);
    result.cwd = column_text(statement.get(), 7);
    result.started_at = sqlite3_column_int64(statement.get(), 8);
    result.finished_at = sqlite3_column_int64(statement.get(), 9);
    result.event_seq = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement.get(), 10));
    result.result_seq = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement.get(), 11));
    result.boot_id = column_text(statement.get(), 12);
    result.pid = static_cast<std::int32_t>(
        sqlite3_column_int64(statement.get(), 13));
    result.exec_host_kind = column_text(statement.get(), 14);
    result.exec_host_id = column_text(statement.get(), 15);
    result.exec_hostname = column_text(statement.get(), 16);
    result.exec_boot_id = column_text(statement.get(), 17);
    return result;
}

std::optional<Operation>
SessionStore::latest_operation(std::string_view session_id,
                               std::uint64_t max_event_seq) const {
    if (db_ == nullptr || session_id.empty()) {
        return std::nullopt;
    }
    Statement statement(
        db_,
        "SELECT id, session_id, call_id, tool, command, args, "
        "workspace_root, cwd, started_at, finished_at, event_seq, "
        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id FROM ("
        "SELECT id, session_id, call_id, tool, command, args, "
        "workspace_root, cwd, started_at, finished_at, event_seq, "
        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id FROM operations "
        "WHERE session_id = ? AND (? = 0 OR event_seq <= ?) "
        "UNION ALL "
        "SELECT id, session_id, call_id, tool, command, args, "
        "workspace_root, cwd, started_at, finished_at, event_seq, "
        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id FROM archived_operations "
        "WHERE session_id = ? AND (? = 0 OR event_seq <= ?)"
        ") "
        "ORDER BY event_seq DESC, id DESC LIMIT 1");
    if (!statement) {
        return std::nullopt;
    }
    statement.bind_text(1, session_id);
    statement.bind_int64(2, static_cast<std::int64_t>(max_event_seq));
    statement.bind_int64(3, static_cast<std::int64_t>(max_event_seq));
    statement.bind_text(4, session_id);
    statement.bind_int64(5, static_cast<std::int64_t>(max_event_seq));
    statement.bind_int64(6, static_cast<std::int64_t>(max_event_seq));
    if (!statement.step_row()) {
        return std::nullopt;
    }
    Operation result;
    result.id = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement.get(), 0));
    result.session_id = column_text(statement.get(), 1);
    result.call_id = column_text(statement.get(), 2);
    result.tool = column_text(statement.get(), 3);
    result.command = column_text(statement.get(), 4);
    result.args = column_text(statement.get(), 5);
    result.workspace_root = column_text(statement.get(), 6);
    result.cwd = column_text(statement.get(), 7);
    result.started_at = sqlite3_column_int64(statement.get(), 8);
    result.finished_at = sqlite3_column_int64(statement.get(), 9);
    result.event_seq = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement.get(), 10));
    result.result_seq = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement.get(), 11));
    result.boot_id = column_text(statement.get(), 12);
    result.pid = static_cast<std::int32_t>(
        sqlite3_column_int64(statement.get(), 13));
    result.exec_host_kind = column_text(statement.get(), 14);
    result.exec_host_id = column_text(statement.get(), 15);
    result.exec_hostname = column_text(statement.get(), 16);
    result.exec_boot_id = column_text(statement.get(), 17);
    return result;
}

std::vector<Operation>
SessionStore::operations_in_current_turn(
    std::string_view session_id,
    std::uint64_t turn_anchor_seq,
    std::uint64_t turn_start_seq) const {
    std::vector<Operation> results;
    if (db_ == nullptr || session_id.empty() ||
        turn_anchor_seq == 0) {
        return results;
    }
    std::uint64_t lower_bound = turn_start_seq;
    if (lower_bound == 0) {
        Statement user(
            db_,
            "SELECT COALESCE(MAX(seq), 0) FROM events "
            "WHERE session_id = ? AND kind = 'user' AND seq <= ?");
        if (!user) {
            return results;
        }
        user.bind_text(1, session_id);
        user.bind_int64(
            2, static_cast<std::int64_t>(turn_anchor_seq));
        if (!user.step_row()) {
            return results;
        }
        lower_bound = static_cast<std::uint64_t>(
            sqlite3_column_int64(user.get(), 0));
    }
    if (lower_bound == 0 || lower_bound > turn_anchor_seq) {
        return results;
    }
    Statement statement(
        db_,
        "SELECT id, session_id, call_id, tool, command, args, "
        "workspace_root, cwd, started_at, finished_at, event_seq, "
        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id FROM operations "
        "WHERE session_id = ? AND event_seq > ? AND event_seq <= ? "
        "ORDER BY event_seq ASC, id ASC");
    if (!statement) {
        return results;
    }
    statement.bind_text(1, session_id);
    statement.bind_int64(
        2, static_cast<std::int64_t>(lower_bound));
    statement.bind_int64(
        3, static_cast<std::int64_t>(turn_anchor_seq));
    while (statement.step_row()) {
        Operation operation;
        operation.id = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 0));
        operation.session_id = column_text(statement.get(), 1);
        operation.call_id = column_text(statement.get(), 2);
        operation.tool = column_text(statement.get(), 3);
        operation.command = column_text(statement.get(), 4);
        operation.args = column_text(statement.get(), 5);
        operation.workspace_root = column_text(statement.get(), 6);
        operation.cwd = column_text(statement.get(), 7);
        operation.started_at =
            sqlite3_column_int64(statement.get(), 8);
        operation.finished_at =
            sqlite3_column_int64(statement.get(), 9);
        operation.event_seq = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 10));
        operation.result_seq = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 11));
        operation.boot_id = column_text(statement.get(), 12);
        operation.pid = static_cast<std::int32_t>(
            sqlite3_column_int64(statement.get(), 13));
        operation.exec_host_kind = column_text(statement.get(), 14);
        operation.exec_host_id = column_text(statement.get(), 15);
        operation.exec_hostname = column_text(statement.get(), 16);
        operation.exec_boot_id = column_text(statement.get(), 17);
        results.push_back(std::move(operation));
    }
    return results;
}

std::vector<Operation>
SessionStore::search_operations(std::string_view query,
                                std::string_view workspace,
                                std::int64_t since_ms,
                                std::int64_t until_ms,
                                std::size_t limit) const {
    std::vector<Operation> results;
    if (db_ == nullptr || limit == 0) {
        return results;
    }
    std::string fts_query;
    std::size_t query_codepoints = 0;
    for (const unsigned char byte : query) {
        if ((byte & 0xC0u) != 0x80u) {
            ++query_codepoints;
        }
    }
    const bool use_fts =
        !query.empty() && query_codepoints >= 3 &&
        query.find('\0') == std::string_view::npos;
    if (use_fts) {
        fts_query = "\"";
        for (const char character : query) {
            if (character == '"') {
                fts_query += "\"\"";
            } else {
                fts_query.push_back(character);
            }
        }
        fts_query.push_back('"');
    }
    const auto branch = [&](const std::string &table,
                            const std::string &fts) {
        std::string part =
            "SELECT " + table + ".id, " + table + ".session_id, " +
            table + ".call_id, " + table + ".tool, " + table +
            ".command, " + table + ".args, " + table +
            ".workspace_root, " + table + ".cwd, " + table +
            ".started_at, " + table + ".finished_at, " + table +
            ".event_seq, " + table + ".result_seq, " + table +
            ".boot_id, " + table + ".pid, " + table +
            ".exec_host_kind, " + table + ".exec_host_id, " + table +
            ".exec_hostname, " + table + ".exec_boot_id FROM " + table;
        if (use_fts) {
            part += " JOIN " + fts + " ON " + fts +
                    ".rowid = " + table + ".id";
        }
        std::vector<std::string> conditions;
        if (!workspace.empty()) {
            conditions.push_back(table + ".workspace_root = ?");
        }
        if (since_ms > 0) {
            conditions.push_back(table + ".started_at >= ?");
        }
        if (until_ms > 0) {
            conditions.push_back(table + ".started_at <= ?");
        }
        if (!query.empty()) {
            if (use_fts) {
                conditions.push_back(fts + " MATCH ?");
            } else {
                conditions.push_back(
                    "(instr(lower(" + table + ".tool), lower(?)) > 0 OR "
                    "instr(lower(" + table + ".command), lower(?)) > 0 OR "
                    "instr(lower(" + table + ".args), lower(?)) > 0 OR "
                    "instr(lower(" + table + ".workspace_root), lower(?)) > 0 OR "
                    "instr(lower(" + table + ".cwd), lower(?)) > 0 OR "
                    "instr(lower(" + table + ".call_id), lower(?)) > 0)");
            }
        }
        if (!conditions.empty()) {
            part += " WHERE ";
            for (std::size_t index = 0; index < conditions.size();
                 ++index) {
                if (index > 0) {
                    part += " AND ";
                }
                part += conditions[index];
            }
        }
        return part;
    };
    std::string sql =
        "SELECT id, session_id, call_id, tool, command, args, "
        "workspace_root, cwd, started_at, finished_at, event_seq, "
        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id FROM (" +
        branch("operations", "operations_fts") + " UNION ALL " +
        branch("archived_operations", "archived_operations_fts") +
        ") ORDER BY started_at DESC, id DESC LIMIT ?";
    Statement statement(db_, sql.c_str());
    if (!statement) {
        return results;
    }
    int bind_index = 1;
    const auto bind_branch = [&]() {
        if (!workspace.empty()) {
            statement.bind_text(bind_index++, workspace);
        }
        if (since_ms > 0) {
            statement.bind_int64(bind_index++, since_ms);
        }
        if (until_ms > 0) {
            statement.bind_int64(bind_index++, until_ms);
        }
        if (!query.empty() && use_fts) {
            statement.bind_text(bind_index++, fts_query);
        } else if (!query.empty()) {
            for (int repeat = 0; repeat < 6; ++repeat) {
                statement.bind_text(bind_index++, query);
            }
        }
    };
    bind_branch();
    bind_branch();
    statement.bind_int64(
        bind_index,
        static_cast<std::int64_t>(
            std::min<std::size_t>(limit, 200)));
    while (statement.step_row()) {
        Operation operation;
        operation.id = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 0));
        operation.session_id = column_text(statement.get(), 1);
        operation.call_id = column_text(statement.get(), 2);
        operation.tool = column_text(statement.get(), 3);
        operation.command = column_text(statement.get(), 4);
        operation.args = column_text(statement.get(), 5);
        operation.workspace_root = column_text(statement.get(), 6);
        operation.cwd = column_text(statement.get(), 7);
        operation.started_at =
            sqlite3_column_int64(statement.get(), 8);
        operation.finished_at =
            sqlite3_column_int64(statement.get(), 9);
        operation.event_seq = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 10));
        operation.result_seq = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 11));
        operation.boot_id = column_text(statement.get(), 12);
        operation.pid = static_cast<std::int32_t>(
            sqlite3_column_int64(statement.get(), 13));
        operation.exec_host_kind = column_text(statement.get(), 14);
        operation.exec_host_id = column_text(statement.get(), 15);
        operation.exec_hostname = column_text(statement.get(), 16);
        operation.exec_boot_id = column_text(statement.get(), 17);
        results.push_back(std::move(operation));
    }
    return results;
}

bool SessionStore::add_backup(std::string_view kind,
                              std::string_view target,
                              std::string_view source,
                              std::string_view ref,
                              std::string_view message,
                              std::string_view session_id) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    return add_backup_record(kind, target, source, ref, message,
                             session_id)
        .has_value();
}

std::optional<std::uint64_t>
SessionStore::add_backup_record(std::string_view kind,
                                std::string_view target,
                                std::string_view source,
                                std::string_view ref,
                                std::string_view message,
                                std::string_view session_id,
                                std::uint64_t turn_anchor_seq,
                                std::string_view origin) {
    if (db_ == nullptr || kind.empty() || target.empty() ||
        ref.empty()) {
        return std::nullopt;
    }
    Statement statement(
        db_,
        "INSERT INTO backups(kind, source, target, ref, message, "
        "session_id, created_at, origin, turn_anchor_seq) "
        "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)");
    if (!statement) {
        return std::nullopt;
    }
    statement.bind_text(1, kind);
    statement.bind_text(2, source);
    statement.bind_text(3, target);
    statement.bind_text(4, ref);
    statement.bind_text(5, message);
    statement.bind_text(6, session_id);
    statement.bind_int64(7, now_ms());
    statement.bind_text(8, origin.empty() ? "manual" : origin);
    statement.bind_int64(
        9, static_cast<std::int64_t>(turn_anchor_seq));
    if (!statement.step_done()) {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(
        sqlite3_last_insert_rowid(db_));
}

bool SessionStore::link_backup(std::string_view session_id,
                               std::string_view call_id,
                               std::uint64_t backup_id,
                               std::string_view role) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || call_id.empty() || backup_id == 0 ||
        role.empty()) {
        return false;
    }
    Statement statement(
        db_,
        "INSERT OR IGNORE INTO backup_links(session_id, call_id, "
        "backup_id, role, created_at) VALUES(?, ?, ?, ?, ?)");
    if (!statement) {
        return false;
    }
    statement.bind_text(1, session_id);
    statement.bind_text(2, call_id);
    statement.bind_int64(3,
                         static_cast<std::int64_t>(backup_id));
    statement.bind_text(4, role);
    statement.bind_int64(5, now_ms());
    return statement.step_done();
}

std::vector<BackupLink>
SessionStore::backup_links(std::string_view session_id,
                           std::string_view call_id) const {
    std::vector<BackupLink> links;
    if (db_ == nullptr || call_id.empty()) {
        return links;
    }
    Statement statement(
        db_,
        "SELECT backup_id, role, created_at FROM backup_links "
        "WHERE session_id = ? AND call_id = ? ORDER BY id");
    if (!statement) {
        return links;
    }
    statement.bind_text(1, session_id);
    statement.bind_text(2, call_id);
    while (statement.step_row()) {
        BackupLink link;
        link.backup_id = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 0));
        link.role = column_text(statement.get(), 1);
        link.created_at =
            sqlite3_column_int64(statement.get(), 2);
        links.push_back(std::move(link));
    }
    return links;
}

bool SessionStore::mark_backup_verified(
    std::uint64_t backup_id, bool ok,
    std::string_view detail) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || backup_id == 0) {
        return false;
    }
    Statement statement(
        db_,
        "UPDATE backups SET verified_at = ?, verification = ? "
        "WHERE id = ?");
    if (!statement) {
        return false;
    }
    statement.bind_int64(1, now_ms());
    statement.bind_text(2, ok ? "ok" : detail);
    statement.bind_int64(3,
                         static_cast<std::int64_t>(backup_id));
    if (!statement.step_done()) {
        return false;
    }
    return sqlite3_changes(db_) > 0;
}

bool SessionStore::mark_backup_deleted(
    std::uint64_t backup_id, std::string_view note) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || backup_id == 0) {
        return false;
    }
    Statement statement(
        db_,
        "UPDATE backups SET deleted_at = ?, deletion_note = ? "
        "WHERE id = ? AND deleted_at = 0");
    if (!statement) {
        return false;
    }
    statement.bind_int64(1, now_ms());
    statement.bind_text(2, note);
    statement.bind_int64(3,
                         static_cast<std::int64_t>(backup_id));
    if (!statement.step_done()) {
        return false;
    }
    return sqlite3_changes(db_) > 0;
}

std::string SessionStore::create_job(
    std::string_view kind, std::string_view request,
    std::string_view session_id, std::string_view call_id) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || kind.empty()) {
        return {};
    }
    Statement id_statement(
        db_, "SELECT lower(hex(randomblob(12)))");
    if (!id_statement || !id_statement.step_row()) {
        return {};
    }
    const std::string id =
        "job-" + column_text(id_statement.get(), 0);
    Statement statement(
        db_,
        "INSERT INTO jobs(id, kind, status, request, session_id, "
        "call_id, created_at, owner_boot_id, owner_pid, "
        "owner_started_at) "
        "VALUES(?, ?, 'queued', ?, ?, ?, ?, ?, ?, ?)");
    if (!statement) {
        return {};
    }
    statement.bind_text(1, id);
    statement.bind_text(2, kind);
    statement.bind_text(3, request);
    statement.bind_text(4, session_id);
    statement.bind_text(5, call_id);
    statement.bind_int64(6, now_ms());
    statement.bind_text(7, read_boot_id());
    statement.bind_int64(8, static_cast<std::int64_t>(::getpid()));
    const auto started = process_start_ticks(::getpid());
    statement.bind_int64(
        9,
        started
            ? static_cast<std::int64_t>(*started)
            : 0);
    if (!statement.step_done()) {
        return {};
    }
    return id;
}

bool SessionStore::start_job(std::string_view id) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty()) {
        return false;
    }
    const auto started = process_start_ticks(::getpid());
    Statement statement(
        db_,
        "UPDATE jobs SET status = 'running', started_at = ?, "
        "finished_at = 0, result = '', error = '' "
        "WHERE id = ? AND status = 'queued' "
        "AND owner_boot_id = ? AND owner_pid = ? "
        "AND owner_started_at = ?");
    if (!statement) {
        return false;
    }
    statement.bind_int64(1, now_ms());
    statement.bind_text(2, id);
    statement.bind_text(3, read_boot_id());
    statement.bind_int64(4, static_cast<std::int64_t>(::getpid()));
    statement.bind_int64(
        5, started ? static_cast<std::int64_t>(*started) : 0);
    if (!statement.step_done()) {
        return false;
    }
    return sqlite3_changes(db_) > 0;
}

bool SessionStore::claim_job(std::string_view id,
                             std::int64_t lease_ms) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty()) {
        return false;
    }
    lease_ms = std::clamp<std::int64_t>(lease_ms, 1000, 24 * 60 * 60 * 1000);
    const auto started = process_start_ticks(::getpid());
    Statement statement(
        db_,
        "UPDATE jobs SET status = 'running', started_at = ?, "
        "finished_at = 0, result = '', error = '', "
        "owner_boot_id = ?, owner_pid = ?, owner_started_at = ?, "
        "lease_expires_at = ? "
        "WHERE id = ? AND status = 'queued'");
    if (!statement) {
        return false;
    }
    const std::int64_t now = now_ms();
    statement.bind_int64(1, now);
    statement.bind_text(2, read_boot_id());
    statement.bind_int64(3, static_cast<std::int64_t>(::getpid()));
    statement.bind_int64(
        4, started ? static_cast<std::int64_t>(*started) : 0);
    statement.bind_int64(5, now + lease_ms);
    statement.bind_text(6, id);
    return statement.step_done() && sqlite3_changes(db_) > 0;
}

bool SessionStore::renew_job_lease(std::string_view id,
                                   std::int64_t lease_ms) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty()) {
        return false;
    }
    lease_ms = std::clamp<std::int64_t>(lease_ms, 1000, 24 * 60 * 60 * 1000);
    const auto started = process_start_ticks(::getpid());
    Statement statement(
        db_,
        "UPDATE jobs SET lease_expires_at = ? "
        "WHERE id = ? AND status = 'running' "
        "AND owner_boot_id = ? AND owner_pid = ? "
        "AND owner_started_at = ?");
    if (!statement) {
        return false;
    }
    statement.bind_int64(1, now_ms() + lease_ms);
    statement.bind_text(2, id);
    statement.bind_text(3, read_boot_id());
    statement.bind_int64(4, static_cast<std::int64_t>(::getpid()));
    statement.bind_int64(
        5, started ? static_cast<std::int64_t>(*started) : 0);
    return statement.step_done() && sqlite3_changes(db_) > 0;
}

bool SessionStore::finish_job(
    std::string_view id, bool ok, std::string_view result,
    std::string_view error) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty() ||
        result.size() > max_job_result_bytes ||
        error.size() > 64u * 1024u) {
        return false;
    }
    Statement statement(
        db_,
        "UPDATE jobs SET status = ?, result = ?, error = ?, "
        "finished_at = ? WHERE id = ? AND status = 'running'");
    if (!statement) {
        return false;
    }
    statement.bind_text(1, ok ? "succeeded" : "failed");
    statement.bind_text(2, result);
    statement.bind_text(3, error);
    statement.bind_int64(4, now_ms());
    statement.bind_text(5, id);
    return statement.step_done() && sqlite3_changes(db_) > 0;
}

std::optional<JobInfo>
SessionStore::job(std::string_view id) const {
    if (db_ == nullptr || id.empty()) {
        return std::nullopt;
    }
    Statement statement(
        db_,
        "SELECT id, kind, status, request, result, error, "
        "session_id, call_id, created_at, started_at, finished_at, "
        "progress, cancel_requested, lease_expires_at "
        "FROM jobs WHERE id = ?");
    if (!statement) {
        return std::nullopt;
    }
    statement.bind_text(1, id);
    if (!statement.step_row()) {
        return std::nullopt;
    }
    JobInfo result;
    result.id = column_text(statement.get(), 0);
    result.kind = column_text(statement.get(), 1);
    result.status = column_text(statement.get(), 2);
    result.request = column_text(statement.get(), 3);
    result.result = column_text(statement.get(), 4);
    result.error = column_text(statement.get(), 5);
    result.session_id = column_text(statement.get(), 6);
    result.call_id = column_text(statement.get(), 7);
    result.created_at = sqlite3_column_int64(statement.get(), 8);
    result.started_at = sqlite3_column_int64(statement.get(), 9);
    result.finished_at = sqlite3_column_int64(statement.get(), 10);
    result.progress = column_text(statement.get(), 11);
    result.cancel_requested =
        sqlite3_column_int(statement.get(), 12) != 0;
    result.lease_expires_at =
        sqlite3_column_int64(statement.get(), 13);
    return result;
}

std::vector<JobInfo>
SessionStore::recent_jobs(std::size_t limit) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    std::vector<JobInfo> jobs;
    if (db_ == nullptr) {
        return jobs;
    }
    limit = std::clamp<std::size_t>(limit == 0 ? 50 : limit, 1, 500);
    Statement statement(
        db_,
        "SELECT id, kind, status, substr(request, 1, 1024), "
        "substr(result, 1, 256), substr(error, 1, 512), "
        "session_id, call_id, created_at, started_at, finished_at, "
        "substr(progress, 1, 512), cancel_requested, lease_expires_at "
        "FROM jobs "
        "ORDER BY (status IN ('queued', 'running')) DESC, "
        "created_at DESC, id DESC LIMIT ?");
    if (!statement) {
        return jobs;
    }
    statement.bind_int64(1, static_cast<std::int64_t>(limit));
    while (statement.step_row()) {
        JobInfo result;
        result.id = column_text(statement.get(), 0);
        result.kind = column_text(statement.get(), 1);
        result.status = column_text(statement.get(), 2);
        result.request = column_text(statement.get(), 3);
        result.result = column_text(statement.get(), 4);
        result.error = column_text(statement.get(), 5);
        result.session_id = column_text(statement.get(), 6);
        result.call_id = column_text(statement.get(), 7);
        result.created_at =
            sqlite3_column_int64(statement.get(), 8);
        result.started_at =
            sqlite3_column_int64(statement.get(), 9);
        result.finished_at =
            sqlite3_column_int64(statement.get(), 10);
        result.progress = column_text(statement.get(), 11);
        result.cancel_requested =
            sqlite3_column_int(statement.get(), 12) != 0;
        result.lease_expires_at =
            sqlite3_column_int64(statement.get(), 13);
        jobs.push_back(std::move(result));
    }
    return jobs;
}

std::vector<JobInfo>
SessionStore::queued_jobs(std::size_t limit) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    std::vector<JobInfo> jobs;
    if (db_ == nullptr) {
        return jobs;
    }
    limit = std::clamp<std::size_t>(limit == 0 ? 32 : limit, 1, 200);
    Statement statement(
        db_,
        "SELECT id, kind, status, request, result, error, "
        "session_id, call_id, created_at, started_at, finished_at, "
        "progress, cancel_requested, lease_expires_at "
        "FROM jobs WHERE status = 'queued' "
        "ORDER BY created_at ASC, id ASC LIMIT ?");
    if (!statement) {
        return jobs;
    }
    statement.bind_int64(1, static_cast<std::int64_t>(limit));
    while (statement.step_row()) {
        JobInfo job;
        job.id = column_text(statement.get(), 0);
        job.kind = column_text(statement.get(), 1);
        job.status = column_text(statement.get(), 2);
        job.request = column_text(statement.get(), 3);
        job.result = column_text(statement.get(), 4);
        job.error = column_text(statement.get(), 5);
        job.session_id = column_text(statement.get(), 6);
        job.call_id = column_text(statement.get(), 7);
        job.created_at = sqlite3_column_int64(statement.get(), 8);
        job.started_at = sqlite3_column_int64(statement.get(), 9);
        job.finished_at = sqlite3_column_int64(statement.get(), 10);
        job.progress = column_text(statement.get(), 11);
        job.cancel_requested =
            sqlite3_column_int(statement.get(), 12) != 0;
        job.lease_expires_at =
            sqlite3_column_int64(statement.get(), 13);
        jobs.push_back(std::move(job));
    }
    return jobs;
}

void SessionStore::fail_interrupted_jobs() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr) {
        return;
    }
    const std::string boot_id = read_boot_id();
    const pid_t self = ::getpid();
    std::vector<std::string> interrupted;
    {
        Statement select(
            db_,
            "SELECT id, owner_boot_id, owner_pid, owner_started_at "
            "FROM jobs WHERE status IN ('queued', 'running')");
        if (!select) {
            return;
        }
        while (select.step_row()) {
            const std::string id = column_text(select.get(), 0);
            const std::string owner_boot =
                column_text(select.get(), 1);
            const std::int64_t owner_pid =
                sqlite3_column_int64(select.get(), 2);
            const std::uint64_t owner_started =
                static_cast<std::uint64_t>(
                    sqlite3_column_int64(select.get(), 3));
            bool owner_alive = false;
            if (!owner_boot.empty() && owner_boot == boot_id &&
                owner_pid > 0) {
                if (owner_pid == static_cast<std::int64_t>(self)) {
                    owner_alive = true;
                } else {
                    const auto current_start =
                        process_start_ticks(
                            static_cast<pid_t>(owner_pid));
                    owner_alive =
                        current_start &&
                        *current_start == owner_started;
                }
            }
            if (!owner_alive) {
                interrupted.push_back(id);
            }
        }
    }
    for (const std::string &id : interrupted) {
        Statement update(
            db_,
            "UPDATE jobs SET status = 'failed', "
            "error = 'interrupted by process restart', "
            "finished_at = ? "
            "WHERE id = ? AND status IN ('queued', 'running')");
        if (!update) {
            return;
        }
        update.bind_int64(1, now_ms());
        update.bind_text(2, id);
        (void)update.step_done();
    }
}

bool SessionStore::set_job_progress(
    std::string_view id, std::string_view progress) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty()) {
        return false;
    }
    Statement statement(
        db_,
        "UPDATE jobs SET progress = ? "
        "WHERE id = ? AND status IN ('queued', 'running')");
    if (!statement) {
        return false;
    }
    statement.bind_text(1, progress);
    statement.bind_text(2, id);
    return statement.step_done() && sqlite3_changes(db_) > 0;
}

bool SessionStore::request_job_cancel(std::string_view id) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty()) {
        return false;
    }
    Statement statement(
        db_,
        "UPDATE jobs SET cancel_requested = 1 "
        "WHERE id = ? AND status IN ('queued', 'running')");
    if (!statement) {
        return false;
    }
    statement.bind_text(1, id);
    return statement.step_done() && sqlite3_changes(db_) > 0;
}

bool SessionStore::finish_job_cancelled(
    std::string_view id, std::string_view error) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty()) {
        return false;
    }
    Statement statement(
        db_,
        "UPDATE jobs SET status = 'cancelled', error = ?, "
        "finished_at = ? "
        "WHERE id = ? AND status IN ('queued', 'running')");
    if (!statement) {
        return false;
    }
    statement.bind_text(1, error);
    statement.bind_int64(2, now_ms());
    statement.bind_text(3, id);
    return statement.step_done() && sqlite3_changes(db_) > 0;
}

bool SessionStore::prune_finished_jobs(std::size_t keep) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr) {
        return false;
    }
    Statement statement(
        db_,
        "DELETE FROM jobs WHERE status IN ('succeeded', 'failed', "
        "'cancelled') "
        "AND id NOT IN (SELECT id FROM jobs "
        "WHERE status IN ('succeeded', 'failed', 'cancelled') "
        "ORDER BY created_at DESC, id DESC LIMIT ?)");
    if (!statement) {
        return false;
    }
    statement.bind_int64(
        1, static_cast<std::int64_t>(
               std::min<std::size_t>(keep, 100000)));
    return statement.step_done();
}

std::optional<BackupInfo>
SessionStore::latest_backup(std::string_view kind) const {
    if (db_ == nullptr || kind.empty()) {
        return std::nullopt;
    }
    Statement statement(
        db_,
        "SELECT id, kind, source, target, ref, message, session_id, "
        "created_at, origin, turn_anchor_seq, verified_at, verification, "
        "deleted_at, deletion_note "
        "FROM backups WHERE kind = ? "
        "ORDER BY created_at DESC, id DESC LIMIT 1");
    if (!statement) {
        return std::nullopt;
    }
    statement.bind_text(1, kind);
    if (!statement.step_row()) {
        return std::nullopt;
    }
    BackupInfo result;
    result.id = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement.get(), 0));
    result.kind = column_text(statement.get(), 1);
    result.source = column_text(statement.get(), 2);
    result.target = column_text(statement.get(), 3);
    result.ref = column_text(statement.get(), 4);
    result.message = column_text(statement.get(), 5);
    result.session_id = column_text(statement.get(), 6);
    result.created_at = sqlite3_column_int64(statement.get(), 7);
    result.origin = column_text(statement.get(), 8);
    result.turn_anchor_seq = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement.get(), 9));
    result.verified_at = sqlite3_column_int64(statement.get(), 10);
    result.verification = column_text(statement.get(), 11);
    result.deleted_at = sqlite3_column_int64(statement.get(), 12);
    result.deletion_note = column_text(statement.get(), 13);
    return result;
}

namespace {

BackupInfo backup_from_row(sqlite3_stmt *statement) {
    BackupInfo backup;
    backup.id = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement, 0));
    backup.kind = column_text(statement, 1);
    backup.source = column_text(statement, 2);
    backup.target = column_text(statement, 3);
    backup.ref = column_text(statement, 4);
    backup.message = column_text(statement, 5);
    backup.session_id = column_text(statement, 6);
    backup.created_at = sqlite3_column_int64(statement, 7);
    backup.origin = column_text(statement, 8);
    backup.turn_anchor_seq = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement, 9));
    backup.verified_at = sqlite3_column_int64(statement, 10);
    backup.verification = column_text(statement, 11);
    backup.deleted_at = sqlite3_column_int64(statement, 12);
    backup.deletion_note = column_text(statement, 13);
    return backup;
}

} // namespace

std::optional<BackupInfo>
SessionStore::latest_live_backup(std::string_view kind) const {
    if (db_ == nullptr || kind.empty()) {
        return std::nullopt;
    }
    Statement statement(
        db_,
        "SELECT id, kind, source, target, ref, message, session_id, "
        "created_at, origin, turn_anchor_seq, verified_at, verification, "
        "deleted_at, deletion_note "
        "FROM backups WHERE kind = ? AND deleted_at = 0 "
        "ORDER BY created_at DESC, id DESC LIMIT 1");
    if (!statement) {
        return std::nullopt;
    }
    statement.bind_text(1, kind);
    if (!statement.step_row()) {
        return std::nullopt;
    }
    return backup_from_row(statement.get());
}

std::vector<BackupInfo>
SessionStore::backups_for_target(std::string_view target,
                                 std::string_view kind) const {
    std::vector<BackupInfo> results;
    if (db_ == nullptr || target.empty()) {
        return results;
    }
    Statement statement(
        db_,
        "SELECT id, kind, source, target, ref, message, session_id, "
        "created_at, origin, turn_anchor_seq, verified_at, verification, "
        "deleted_at, deletion_note "
        "FROM backups WHERE target = ? AND (? = '' OR kind = ?) "
        "ORDER BY created_at DESC, id DESC");
    if (!statement) {
        return results;
    }
    statement.bind_text(1, target);
    statement.bind_text(2, kind);
    statement.bind_text(3, kind);
    while (statement.step_row()) {
        results.push_back(backup_from_row(statement.get()));
    }
    return results;
}

bool SessionStore::repoint_backups(std::string_view kind,
                                   std::string_view old_target,
                                   std::string_view new_target) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || old_target.empty() ||
        new_target.empty()) {
        return false;
    }
    Statement statement(
        db_,
        "UPDATE backups SET target = ? "
        "WHERE kind = ? AND target = ?");
    if (!statement) {
        return false;
    }
    statement.bind_text(1, new_target);
    statement.bind_text(2, kind);
    statement.bind_text(3, old_target);
    return statement.step_done();
}

std::optional<BackupInfo>
SessionStore::backup(std::uint64_t id) const {
    if (db_ == nullptr || id == 0) {
        return std::nullopt;
    }
    Statement statement(
        db_,
        "SELECT id, kind, source, target, ref, message, session_id, "
        "created_at, origin, turn_anchor_seq, verified_at, verification, "
        "deleted_at, deletion_note "
        "FROM backups WHERE id = ? LIMIT 1");
    if (!statement) {
        return std::nullopt;
    }
    statement.bind_int64(1, static_cast<std::int64_t>(id));
    if (!statement.step_row()) {
        return std::nullopt;
    }
    BackupInfo result;
    result.id = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement.get(), 0));
    result.kind = column_text(statement.get(), 1);
    result.source = column_text(statement.get(), 2);
    result.target = column_text(statement.get(), 3);
    result.ref = column_text(statement.get(), 4);
    result.message = column_text(statement.get(), 5);
    result.session_id = column_text(statement.get(), 6);
    result.created_at = sqlite3_column_int64(statement.get(), 7);
    result.origin = column_text(statement.get(), 8);
    result.turn_anchor_seq = static_cast<std::uint64_t>(
        sqlite3_column_int64(statement.get(), 9));
    result.verified_at = sqlite3_column_int64(statement.get(), 10);
    result.verification = column_text(statement.get(), 11);
    result.deleted_at = sqlite3_column_int64(statement.get(), 12);
    result.deletion_note = column_text(statement.get(), 13);
    return result;
}

std::vector<BackupInfo>
SessionStore::recent_backups(std::size_t limit) const {
    std::vector<BackupInfo> results;
    if (db_ == nullptr || limit == 0) {
        return results;
    }
    Statement statement(
        db_,
        "SELECT id, kind, source, target, ref, message, session_id, "
        "created_at, origin, turn_anchor_seq, verified_at, verification, "
        "deleted_at, deletion_note "
        "FROM backups ORDER BY created_at DESC, id DESC "
        "LIMIT ?");
    if (!statement) {
        return results;
    }
    statement.bind_int64(
        1, static_cast<std::int64_t>(
               std::min<std::size_t>(limit, 1000)));
    while (statement.step_row()) {
        BackupInfo backup;
        backup.id = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 0));
        backup.kind = column_text(statement.get(), 1);
        backup.source = column_text(statement.get(), 2);
        backup.target = column_text(statement.get(), 3);
        backup.ref = column_text(statement.get(), 4);
        backup.message = column_text(statement.get(), 5);
        backup.session_id = column_text(statement.get(), 6);
        backup.created_at = sqlite3_column_int64(statement.get(), 7);
        backup.origin = column_text(statement.get(), 8);
        backup.turn_anchor_seq = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 9));
        backup.verified_at =
            sqlite3_column_int64(statement.get(), 10);
        backup.verification = column_text(statement.get(), 11);
        backup.deleted_at =
            sqlite3_column_int64(statement.get(), 12);
        backup.deletion_note = column_text(statement.get(), 13);
        results.push_back(std::move(backup));
    }
    return results;
}

std::vector<BackupInfo>
SessionStore::search_backups(std::string_view query,
                             std::string_view kind,
                             std::uint64_t before_id,
                             std::size_t limit,
                             bool &has_more, std::int64_t since_ms,
                             std::int64_t until_ms) const {
    has_more = false;
    std::vector<BackupInfo> results;
    if (db_ == nullptr) {
        return results;
    }
    const std::size_t capped =
        std::clamp<std::size_t>(limit == 0 ? 20 : limit, 1, 1000);
    Statement statement(
        db_,
        "SELECT id, kind, source, target, ref, message, session_id, "
        "created_at, origin, turn_anchor_seq, verified_at, "
        "verification, deleted_at, deletion_note FROM backups "
        "WHERE (? = '' OR kind = ?) "
        "AND (? = 0 OR id < ?) "
        "AND (? = 0 OR created_at >= ?) "
        "AND (? = 0 OR created_at <= ?) "
        "AND (? = '' OR instr(lower(kind || char(10) || ref || "
        "char(10) || source || char(10) || target || char(10) || "
        "message || char(10) || session_id || char(10) || origin), "
        "lower(?)) > 0) "
        "ORDER BY id DESC LIMIT ?");
    if (!statement) {
        return results;
    }
    int index = 1;
    statement.bind_text(index++, kind);
    statement.bind_text(index++, kind);
    statement.bind_int64(index++,
                         static_cast<std::int64_t>(before_id));
    statement.bind_int64(index++,
                         static_cast<std::int64_t>(before_id));
    statement.bind_int64(index++, since_ms);
    statement.bind_int64(index++, since_ms);
    statement.bind_int64(index++, until_ms);
    statement.bind_int64(index++, until_ms);
    statement.bind_text(index++, query);
    statement.bind_text(index++, query);
    statement.bind_int64(
        index,
        static_cast<std::int64_t>(std::min<std::size_t>(
            capped + 1, 1001)));
    while (statement.step_row()) {
        BackupInfo backup;
        backup.id = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 0));
        backup.kind = column_text(statement.get(), 1);
        backup.source = column_text(statement.get(), 2);
        backup.target = column_text(statement.get(), 3);
        backup.ref = column_text(statement.get(), 4);
        backup.message = column_text(statement.get(), 5);
        backup.session_id = column_text(statement.get(), 6);
        backup.created_at = sqlite3_column_int64(statement.get(), 7);
        backup.origin = column_text(statement.get(), 8);
        backup.turn_anchor_seq = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 9));
        backup.verified_at =
            sqlite3_column_int64(statement.get(), 10);
        backup.verification = column_text(statement.get(), 11);
        backup.deleted_at =
            sqlite3_column_int64(statement.get(), 12);
        backup.deletion_note = column_text(statement.get(), 13);
        results.push_back(std::move(backup));
    }
    if (results.size() > capped) {
        results.resize(capped);
        has_more = true;
    }
    return results;
}

bool SessionStore::load_current(std::string_view id,
                                std::size_t entry_window) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    Statement session(db_,
        "SELECT title, created_at, updated_at, parent_id, archived "
        "FROM sessions "
        "WHERE id = ?");
    if (!session) {
        return false;
    }
    session.bind_text(1, id);
    if (!session.step_row()) {
        return false;
    }
    const std::string title = column_text(session.get(), 0);
    const std::int64_t created =
        sqlite3_column_int64(session.get(), 1);
    const std::int64_t updated =
        sqlite3_column_int64(session.get(), 2);
    const std::string parent_id = column_text(session.get(), 3);
    const bool archived =
        sqlite3_column_int(session.get(), 4) != 0;
    std::size_t total_entries = 0;
    {
        Statement count(
            db_,
            "SELECT COUNT(*) FROM events WHERE session_id = ?");
        if (count) {
            count.bind_text(1, id);
            if (count.step_row()) {
                total_entries = static_cast<std::size_t>(
                    sqlite3_column_int64(count.get(), 0));
            }
        }
    }
    std::vector<Entry> entries;
    Statement events(
        db_,
        "SELECT seq, ts, channel, kind, title, text, artifact_id "
        "FROM events "
        "WHERE session_id = ? ORDER BY seq DESC LIMIT ?");
    if (!events) {
        return false;
    }
    events.bind_text(1, id);
    events.bind_int64(
        2, entry_window == 0
               ? -1
               : static_cast<std::int64_t>(entry_window));
    std::uint64_t max_id = 0;
    while (events.step_row()) {
        Entry entry;
        entry.id = static_cast<std::uint64_t>(
            sqlite3_column_int64(events.get(), 0));
        entry.timestamp = sqlite3_column_int64(events.get(), 1);
        entry.channel =
            parse_channel(column_text(events.get(), 2));
        entry.kind = parse_kind(column_text(events.get(), 3));
        entry.title = column_text(events.get(), 4);
        entry.text = column_text(events.get(), 5);
        entry.artifact_id = column_text(events.get(), 6);
        max_id = std::max(max_id, entry.id);
        entries.push_back(std::move(entry));
    }
    std::reverse(entries.begin(), entries.end());
    nlohmann::json history = nlohmann::json::array();
    std::int64_t loaded_history_version = 0;
    Statement state(db_,
                    "SELECT history, history_version FROM session_state WHERE session_id = ?");
    if (state) {
        state.bind_text(1, id);
        if (state.step_row()) {
            loaded_history_version = sqlite3_column_int64(state.get(), 1);
            const auto text =
                decompress_history(history_blob(state.get(), 0));
            if (text) {
                try {
                    const nlohmann::json parsed =
                        nlohmann::json::parse(*text);
                    if (parsed.is_array()) {
                        history = parsed;
                    }
                } catch (...) {
                }
            }
        }
    }
    model_.clear();
    reasoning_effort_.clear();
    permission_mode_.clear();
    prompt_tokens_ = 0;
    context_prefix_start_ = 0;
    context_bytes_per_token_ = 0.0;
    {
        std::lock_guard lock(*goal_mutex_);
        goal_.clear();
    }
    {
        Statement settings(
            db_,
            "SELECT model, reasoning_effort, permission_mode, goal, "
            "prompt_tokens, context_prefix_start, context_bytes_per_token "
            "FROM session_settings "
            "WHERE session_id = ?");
        if (settings) {
            settings.bind_text(1, id);
            if (settings.step_row()) {
                model_ = column_text(settings.get(), 0);
                reasoning_effort_ = column_text(settings.get(), 1);
                permission_mode_ = column_text(settings.get(), 2);
                {
                    std::lock_guard lock(*goal_mutex_);
                    goal_ = column_text(settings.get(), 3);
                }
                const std::int64_t tokens =
                    sqlite3_column_int64(settings.get(), 4);
                prompt_tokens_ =
                    tokens > 0 ? static_cast<std::uint64_t>(tokens) : 0;
                const std::int64_t prefix_start =
                    sqlite3_column_int64(settings.get(), 5);
                context_prefix_start_ =
                    prefix_start > 0
                        ? static_cast<std::uint64_t>(prefix_start)
                        : 0;
                const double bpt =
                    sqlite3_column_double(settings.get(), 6);
                context_bytes_per_token_ =
                    (bpt >= 1.5 && bpt <= 12.0) ? bpt : 0.0;
            }
        }
    }
    current_id_ = std::string(id);
    current_title_ = trim_incomplete_utf8_tail(title);
    current_parent_id_ = parent_id;
    current_archived_ = archived;
    created_at_ = created;
    updated_at_ = updated;
    entries_ = std::move(entries);
    entries_snapshot_.reset();
    history_ = std::move(history);
    history_versions_[current_id_] = loaded_history_version;
    current_entry_count_ = total_entries;
    next_entry_id_ = max_id + 1;
    return true;
}

bool SessionStore::switch_to(std::string_view id,
                             std::size_t entry_window) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (!thaw_archived_session(id)) {
        return false;
    }
    return load_current(id, entry_window);
}

bool SessionStore::archive_one_session(std::string_view session_id) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || session_id.empty() ||
        session_id == current_id_) {
        return false;
    }
    {
        Statement check(
            db_,
            "SELECT 1 FROM archived_sessions WHERE session_id = ?");
        if (!check) {
            return false;
        }
        check.bind_text(1, session_id);
        if (check.step_row()) {
            return true;
        }
    }
    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
        return false;
    }
    bool ok = [&]() -> bool {
        Statement events(
            db_,
            "INSERT INTO archived_events("
            "id, session_id, seq, ts, channel, kind, title, text, "
            "artifact_id) SELECT id, session_id, seq, ts, channel, "
            "kind, title, text, artifact_id FROM events "
            "WHERE session_id = ?");
        if (!events) {
            return false;
        }
        events.bind_text(1, session_id);
        if (!events.step_done()) {
            return false;
        }
        Statement archived_fts(
            db_,
            "INSERT INTO archived_events_fts(rowid, title, text) "
            "SELECT f.rowid, f.title, f.text FROM events_fts f "
            "JOIN events e ON e.id = f.rowid "
            "WHERE e.session_id = ?");
        if (!archived_fts) {
            return false;
        }
        archived_fts.bind_text(1, session_id);
        if (!archived_fts.step_done()) {
            return false;
        }
        Statement remove_fts(
            db_, "DELETE FROM events_fts WHERE rowid IN "
                 "(SELECT id FROM events WHERE session_id = ?)");
        if (!remove_fts) {
            return false;
        }
        remove_fts.bind_text(1, session_id);
        if (!remove_fts.step_done()) {
            return false;
        }
        Statement remove_events(
            db_, "DELETE FROM events WHERE session_id = ?");
        if (!remove_events) {
            return false;
        }
        remove_events.bind_text(1, session_id);
        if (!remove_events.step_done()) {
            return false;
        }
        Statement operations(
            db_,
            "INSERT INTO archived_operations("
            "id, session_id, call_id, tool, command, args, "
            "workspace_root, cwd, started_at, finished_at, event_seq, "
            "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
            "exec_hostname, exec_boot_id) "
            "SELECT id, session_id, call_id, tool, command, args, "
            "workspace_root, cwd, started_at, finished_at, event_seq, "
            "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id FROM operations "
            "WHERE session_id = ?");
        if (!operations) {
            return false;
        }
        operations.bind_text(1, session_id);
        if (!operations.step_done()) {
            return false;
        }
        Statement operations_fts(
            db_,
            "INSERT INTO archived_operations_fts("
            "rowid, tool, command, args, workspace_root, cwd, "
            "call_id) SELECT id, tool, command, args, workspace_root, "
            "cwd, call_id FROM operations WHERE session_id = ?");
        if (!operations_fts) {
            return false;
        }
        operations_fts.bind_text(1, session_id);
        if (!operations_fts.step_done()) {
            return false;
        }
        Statement remove_operations(
            db_, "DELETE FROM operations WHERE session_id = ?");
        if (!remove_operations) {
            return false;
        }
        remove_operations.bind_text(1, session_id);
        if (!remove_operations.step_done()) {
            return false;
        }
        Statement state(
            db_,
            "INSERT OR REPLACE INTO archived_session_state("
            "session_id, history) SELECT session_id, history "
            "FROM session_state WHERE session_id = ?");
        if (!state) {
            return false;
        }
        state.bind_text(1, session_id);
        if (!state.step_done()) {
            return false;
        }
        Statement checkpoints(
            db_,
            "INSERT OR REPLACE INTO archived_user_checkpoints("
            "session_id, entry_seq, history, created_at) "
            "SELECT session_id, entry_seq, history, created_at "
            "FROM user_checkpoints WHERE session_id = ?");
        if (!checkpoints) {
            return false;
        }
        checkpoints.bind_text(1, session_id);
        if (!checkpoints.step_done()) {
            return false;
        }
        Statement remove_state(
            db_, "DELETE FROM session_state WHERE session_id = ?");
        if (!remove_state) {
            return false;
        }
        remove_state.bind_text(1, session_id);
        if (!remove_state.step_done()) {
            return false;
        }
        Statement remove_checkpoints(
            db_, "DELETE FROM user_checkpoints WHERE session_id = ?");
        if (!remove_checkpoints) {
            return false;
        }
        remove_checkpoints.bind_text(1, session_id);
        if (!remove_checkpoints.step_done()) {
            return false;
        }
        Statement mapping(
            db_,
            "INSERT INTO archived_sessions(session_id, archived_at) "
            "VALUES(?, ?)");
        if (!mapping) {
            return false;
        }
        mapping.bind_text(1, session_id);
        mapping.bind_int64(2, now_ms());
        return mapping.step_done();
    }();
    if (!ok) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (!exec_sql(db_, "COMMIT;")) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    // Move blobs that are no longer referenced by any hot event.
    std::vector<std::string> artifacts;
    {
        Statement statement(
            db_,
            "SELECT DISTINCT artifact_id FROM archived_events "
            "WHERE session_id = ? AND artifact_id IS NOT NULL "
            "AND artifact_id != ''");
        if (statement) {
            statement.bind_text(1, session_id);
            while (statement.step_row()) {
                artifacts.push_back(column_text(statement.get(), 0));
            }
        }
    }
    std::error_code error;
    for (const auto &artifact : artifacts) {
        Statement hot_refs(
            db_, "SELECT 1 FROM events WHERE artifact_id = ? LIMIT 1");
        if (!hot_refs) {
            continue;
        }
        hot_refs.bind_text(1, artifact);
        if (hot_refs.step_row()) {
            continue;
        }
        const auto hot = root_ / "blobs" / artifact;
        const auto cold = root_ / "archive" / "blobs" / artifact;
        error.clear();
        if (!std::filesystem::exists(hot, error) || error) {
            continue;
        }
        const bool cold_exists =
            std::filesystem::exists(cold, error);
        if (cold_exists && !error) {
            std::filesystem::remove(hot, error);
        } else {
            std::filesystem::rename(hot, cold, error);
        }
    }
    return true;
}

bool SessionStore::thaw_archived_session(std::string_view session_id) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || session_id.empty()) {
        return false;
    }
    {
        Statement check(
            db_,
            "SELECT 1 FROM archived_sessions WHERE session_id = ?");
        if (!check) {
            return false;
        }
        check.bind_text(1, session_id);
        if (!check.step_row()) {
            return true;
        }
    }
    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
        return false;
    }
    bool ok = [&]() -> bool {
        Statement events(
            db_,
            "INSERT INTO events("
            "id, session_id, seq, ts, channel, kind, title, text, "
            "artifact_id) SELECT id, session_id, seq, ts, channel, "
            "kind, title, text, artifact_id FROM archived_events "
            "WHERE session_id = ?");
        if (!events) {
            return false;
        }
        events.bind_text(1, session_id);
        if (!events.step_done()) {
            return false;
        }
        Statement archived_fts(
            db_,
            "INSERT INTO events_fts(rowid, title, text) "
            "SELECT f.rowid, f.title, f.text FROM archived_events_fts f "
            "JOIN archived_events e ON e.id = f.rowid "
            "WHERE e.session_id = ?");
        if (!archived_fts) {
            return false;
        }
        archived_fts.bind_text(1, session_id);
        if (!archived_fts.step_done()) {
            return false;
        }
        Statement remove_events_fts(
            db_,
            "DELETE FROM archived_events_fts WHERE rowid IN "
            "(SELECT id FROM archived_events WHERE session_id = ?)");
        if (!remove_events_fts) {
            return false;
        }
        remove_events_fts.bind_text(1, session_id);
        if (!remove_events_fts.step_done()) {
            return false;
        }
        Statement remove_events(
            db_, "DELETE FROM archived_events WHERE session_id = ?");
        if (!remove_events) {
            return false;
        }
        remove_events.bind_text(1, session_id);
        if (!remove_events.step_done()) {
            return false;
        }
        Statement operations(
            db_,
            "INSERT INTO operations("
            "id, session_id, call_id, tool, command, args, "
            "workspace_root, cwd, started_at, finished_at, event_seq, "
            "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
            "exec_hostname, exec_boot_id) "
            "SELECT id, session_id, call_id, tool, command, args, "
            "workspace_root, cwd, started_at, finished_at, event_seq, "
            "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id FROM archived_operations "
            "WHERE session_id = ?");
        if (!operations) {
            return false;
        }
        operations.bind_text(1, session_id);
        if (!operations.step_done()) {
            return false;
        }
        Statement remove_operations_fts(
            db_,
            "DELETE FROM archived_operations_fts WHERE rowid IN "
            "(SELECT id FROM archived_operations WHERE session_id = ?)");
        if (!remove_operations_fts) {
            return false;
        }
        remove_operations_fts.bind_text(1, session_id);
        if (!remove_operations_fts.step_done()) {
            return false;
        }
        Statement remove_operations(
            db_, "DELETE FROM archived_operations WHERE session_id = ?");
        if (!remove_operations) {
            return false;
        }
        remove_operations.bind_text(1, session_id);
        if (!remove_operations.step_done()) {
            return false;
        }
        Statement restore_state(
            db_,
            "INSERT OR REPLACE INTO session_state("
            "session_id, history, history_version) "
            "SELECT session_id, history, 1 FROM archived_session_state "
            "WHERE session_id = ?");
        if (!restore_state) {
            return false;
        }
        restore_state.bind_text(1, session_id);
        if (!restore_state.step_done()) {
            return false;
        }
        Statement restore_checkpoints(
            db_,
            "INSERT OR REPLACE INTO user_checkpoints("
            "session_id, entry_seq, history, created_at) "
            "SELECT session_id, entry_seq, history, created_at "
            "FROM archived_user_checkpoints WHERE session_id = ?");
        if (!restore_checkpoints) {
            return false;
        }
        restore_checkpoints.bind_text(1, session_id);
        if (!restore_checkpoints.step_done()) {
            return false;
        }
        Statement remove_archived_state(
            db_,
            "DELETE FROM archived_session_state WHERE session_id = ?");
        if (!remove_archived_state) {
            return false;
        }
        remove_archived_state.bind_text(1, session_id);
        if (!remove_archived_state.step_done()) {
            return false;
        }
        Statement remove_archived_checkpoints(
            db_,
            "DELETE FROM archived_user_checkpoints WHERE session_id = ?");
        if (!remove_archived_checkpoints) {
            return false;
        }
        remove_archived_checkpoints.bind_text(1, session_id);
        if (!remove_archived_checkpoints.step_done()) {
            return false;
        }
        Statement mapping(
            db_, "DELETE FROM archived_sessions WHERE session_id = ?");
        if (!mapping) {
            return false;
        }
        mapping.bind_text(1, session_id);
        return mapping.step_done();
    }();
    if (!ok) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (!exec_sql(db_, "COMMIT;")) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    return true;
}

std::size_t SessionStore::archive_idle_sessions(
    std::time_t now, bool capacity_pressure) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || archive_in_progress_) {
        return 0;
    }
    if (app_setting("memory_archive_enabled")
            .value_or(std::string("1")) == "0") {
        return 0;
    }
    const std::time_t effective_now =
        now > 0 ? now : std::time(nullptr);
    const auto days_value =
        app_setting("memory_archive_days");
    long long days = 90;
    if (days_value && !days_value->empty()) {
        errno = 0;
        char *end = nullptr;
        const long long parsed =
            std::strtoll(days_value->c_str(), &end, 10);
        if (errno == 0 && end != days_value->c_str() &&
            *end == '\0' && parsed >= 0) {
            days = parsed;
        }
    }
    const std::uint64_t limit = limit_bytes(
        "memory_db_limit_bytes", default_database_limit_bytes);
    if (capacity_pressure &&
        (limit == 0 || database_usage_bytes() <= limit)) {
        return 0;
    }
    std::vector<std::string> candidates;
    {
        std::string sql =
            "SELECT s.id FROM sessions s "
            "WHERE s.id != ? AND s.entry_count > 0 "
            "AND NOT EXISTS (SELECT 1 FROM archived_sessions a "
            "WHERE a.session_id = s.id)";
        std::int64_t cutoff_ms = 0;
        if (!capacity_pressure) {
            if (days <= 0) {
                return 0;
            }
            cutoff_ms = static_cast<std::int64_t>(
                effective_now - days * 86400) * 1000;
            sql += " AND s.updated_at < ?";
        }
        sql += " ORDER BY s.updated_at ASC, s.id ASC";
        Statement statement(db_, sql.c_str());
        if (!statement) {
            return 0;
        }
        statement.bind_text(1, current_id_);
        if (!capacity_pressure) {
            statement.bind_int64(2, cutoff_ms);
        }
        while (statement.step_row()) {
            candidates.push_back(column_text(statement.get(), 0));
        }
    }
    archive_in_progress_ = true;
    std::size_t archived = 0;
    for (const auto &session_id : candidates) {
        if (capacity_pressure &&
            database_usage_bytes() <= limit) {
            break;
        }
        if (archive_one_session(session_id)) {
            ++archived;
        }
    }
    archive_in_progress_ = false;
    (void)maybe_optimize_search_index();
    if (archived > 0) {
        // The WAL checkpoint is cheap; VACUUM rewrites the whole file, so
        // only run it when archiving actually left a meaningful fraction of
        // free pages (a large archived session leaves most pages free).
        std::string sql_error;
        (void)exec_sql(db_, "PRAGMA wal_checkpoint(TRUNCATE);",
                       &sql_error);
        if (vacuum_would_reclaim()) {
            (void)exec_sql(db_, "VACUUM;", &sql_error);
        }
    }
    long long retention_days = 365;
    if (const auto value = app_setting("archive_retention_days")) {
        long long parsed = 0;
        try {
            parsed = std::stoll(*value);
        } catch (...) {
            parsed = retention_days;
        }
        if (parsed >= 0) {
            retention_days = parsed;
        }
    }
    if (retention_days > 0) {
        (void)prune_archived_sessions(retention_days);
    }
    return archived;
}

std::size_t
SessionStore::prune_archived_sessions(std::int64_t max_age_days) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || max_age_days <= 0) {
        return 0;
    }
    const std::int64_t cutoff =
        now_ms() - max_age_days * 24 * 60 * 60 * 1000;
    std::vector<std::string> sessions;
    {
        Statement statement(
            db_,
            "SELECT session_id FROM archived_sessions "
            "WHERE archived_at > 0 AND archived_at < ? "
            "AND session_id != ?");
        if (!statement) {
            return 0;
        }
        statement.bind_int64(1, cutoff);
        statement.bind_text(2, current_id_);
        while (statement.step_row()) {
            sessions.push_back(column_text(statement.get(), 0));
        }
    }
    std::size_t pruned = 0;
    for (const std::string &session_id : sessions) {
        if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
            break;
        }
        const auto run = [&](const char *sql) {
            Statement statement(db_, sql);
            if (!statement) {
                return false;
            }
            statement.bind_text(1, session_id);
            return statement.step_done();
        };
        bool ok =
            run("DELETE FROM archived_events_fts WHERE rowid IN "
                "(SELECT id FROM archived_events WHERE session_id = ?)") &&
            run("DELETE FROM archived_operations_fts WHERE rowid IN "
                "(SELECT id FROM archived_operations WHERE session_id = ?)") &&
            run("DELETE FROM archived_events WHERE session_id = ?") &&
            run("DELETE FROM archived_operations WHERE session_id = ?") &&
            run("DELETE FROM archived_session_state WHERE session_id = ?") &&
            run("DELETE FROM archived_user_checkpoints WHERE session_id = ?") &&
            run("DELETE FROM archived_sessions WHERE session_id = ?") &&
            run("DELETE FROM sessions WHERE id = ?");
        if (!ok || !exec_sql(db_, "COMMIT;")) {
            (void)exec_sql(db_, "ROLLBACK;");
            break;
        }
        ++pruned;
    }
    if (pruned > 0) {
        (void)reload_sessions();
        std::string sql_error;
        (void)exec_sql(db_, "PRAGMA wal_checkpoint(TRUNCATE);",
                       &sql_error);
    }
    return pruned;
}

bool SessionStore::set_model_settings(std::string model,
                                      std::string reasoning_effort) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty() ||
        model.empty() || reasoning_effort.empty()) {
        return false;
    }
    try {
        Statement statement(
            db_,
            "INSERT INTO session_settings(session_id, model, reasoning_effort) "
            "VALUES(?, ?, ?) "
            "ON CONFLICT(session_id) DO UPDATE SET "
            "model = excluded.model, "
            "reasoning_effort = excluded.reasoning_effort");
        if (!statement) {
            return false;
        }
        statement.bind_text(1, current_id_);
        statement.bind_text(2, model);
        statement.bind_text(3, reasoning_effort);
        if (!statement.step_done()) {
            return false;
        }
    } catch (...) {
        return false;
    }
    model_ = std::move(model);
    reasoning_effort_ = std::move(reasoning_effort);
    return true;
}

bool SessionStore::set_permission_mode(std::string permission_mode) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty() ||
        permission_mode.empty()) {
        return false;
    }
    const std::string model =
        model_.empty() ? "deepseek-flash" : model_;
    const std::string effort =
        reasoning_effort_.empty() ? "high" : reasoning_effort_;
    try {
        Statement statement(
            db_,
            "INSERT INTO session_settings(session_id, model, "
            "reasoning_effort, permission_mode) VALUES(?, ?, ?, ?) "
            "ON CONFLICT(session_id) DO UPDATE SET "
            "permission_mode = excluded.permission_mode");
        if (!statement) {
            return false;
        }
        statement.bind_text(1, current_id_);
        statement.bind_text(2, model);
        statement.bind_text(3, effort);
        statement.bind_text(4, permission_mode);
        if (!statement.step_done()) {
            return false;
        }
    } catch (...) {
        return false;
    }
    permission_mode_ = std::move(permission_mode);
    return true;
}

bool SessionStore::set_session_settings(std::string model,
                                        std::string reasoning_effort,
                                        std::string permission_mode) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty() || model.empty() ||
        reasoning_effort.empty() || permission_mode.empty()) {
        return false;
    }
    try {
        Statement statement(
            db_,
            "INSERT INTO session_settings(session_id, model, "
            "reasoning_effort, permission_mode) VALUES(?, ?, ?, ?) "
            "ON CONFLICT(session_id) DO UPDATE SET "
            "model = excluded.model, "
            "reasoning_effort = excluded.reasoning_effort, "
            "permission_mode = excluded.permission_mode");
        if (!statement) {
            return false;
        }
        statement.bind_text(1, current_id_);
        statement.bind_text(2, model);
        statement.bind_text(3, reasoning_effort);
        statement.bind_text(4, permission_mode);
        if (!statement.step_done()) {
            return false;
        }
    } catch (...) {
        return false;
    }
    model_ = std::move(model);
    reasoning_effort_ = std::move(reasoning_effort);
    permission_mode_ = std::move(permission_mode);
    return true;
}

bool SessionStore::set_prompt_tokens(std::uint64_t tokens) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty()) {
        return false;
    }
    const std::string model =
        model_.empty() ? "deepseek-flash" : model_;
    const std::string effort =
        reasoning_effort_.empty() ? "high" : reasoning_effort_;
    const std::string permission =
        permission_mode_.empty() ? "workspace_write"
                                 : permission_mode_;
    try {
        Statement statement(
            db_,
            "INSERT INTO session_settings(session_id, model, "
            "reasoning_effort, permission_mode, prompt_tokens) "
            "VALUES(?, ?, ?, ?, ?) "
            "ON CONFLICT(session_id) DO UPDATE SET "
            "prompt_tokens = excluded.prompt_tokens");
        if (!statement) {
            return false;
        }
        statement.bind_text(1, current_id_);
        statement.bind_text(2, model);
        statement.bind_text(3, effort);
        statement.bind_text(4, permission);
        statement.bind_int64(5,
                             static_cast<std::int64_t>(tokens));
        if (!statement.step_done()) {
            return false;
        }
    } catch (...) {
        return false;
    }
    prompt_tokens_ = tokens;
    return true;
}

bool SessionStore::set_context_window_cursor(std::uint64_t prefix_start,
                                             double bytes_per_token) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty()) {
        return false;
    }
    if (!(bytes_per_token >= 1.5 && bytes_per_token <= 12.0)) {
        bytes_per_token = 0.0;
    }
    const std::string model =
        model_.empty() ? "deepseek-flash" : model_;
    const std::string effort =
        reasoning_effort_.empty() ? "high" : reasoning_effort_;
    const std::string permission =
        permission_mode_.empty() ? "workspace_write"
                                 : permission_mode_;
    try {
        Statement statement(
            db_,
            "INSERT INTO session_settings(session_id, model, "
            "reasoning_effort, permission_mode, context_prefix_start, "
            "context_bytes_per_token) "
            "VALUES(?, ?, ?, ?, ?, ?) "
            "ON CONFLICT(session_id) DO UPDATE SET "
            "context_prefix_start = excluded.context_prefix_start, "
            "context_bytes_per_token = excluded.context_bytes_per_token");
        if (!statement) {
            return false;
        }
        statement.bind_text(1, current_id_);
        statement.bind_text(2, model);
        statement.bind_text(3, effort);
        statement.bind_text(4, permission);
        statement.bind_int64(
            5, static_cast<std::int64_t>(prefix_start));
        if (sqlite3_bind_double(statement.get(), 6, bytes_per_token) !=
            SQLITE_OK) {
            return false;
        }
        if (!statement.step_done()) {
            return false;
        }
    } catch (...) {
        return false;
    }
    context_prefix_start_ = prefix_start;
    context_bytes_per_token_ = bytes_per_token;
    return true;
}

std::string SessionStore::goal_setting() const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (!goal_mutex_) {
        return {};
    }
    std::lock_guard lock(*goal_mutex_);
    return goal_;
}

bool SessionStore::set_goal(std::string_view goal) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty()) {
        return false;
    }
    const std::string model =
        model_.empty() ? "deepseek-flash" : model_;
    const std::string effort =
        reasoning_effort_.empty() ? "high" : reasoning_effort_;
    const std::string permission =
        permission_mode_.empty() ? "workspace_write"
                                 : permission_mode_;
    try {
        Statement statement(
            db_,
            "INSERT INTO session_settings(session_id, model, "
            "reasoning_effort, permission_mode, goal) "
            "VALUES(?, ?, ?, ?, ?) "
            "ON CONFLICT(session_id) DO UPDATE SET "
            "goal = excluded.goal");
        if (!statement) {
            return false;
        }
        statement.bind_text(1, current_id_);
        statement.bind_text(2, model);
        statement.bind_text(3, effort);
        statement.bind_text(4, permission);
        statement.bind_text(5, goal);
        if (!statement.step_done()) {
            return false;
        }
    } catch (...) {
        return false;
    }
    if (goal_mutex_) {
        std::lock_guard lock(*goal_mutex_);
        goal_ = std::string(goal);
    }
    return true;
}

std::optional<std::uint64_t>
SessionStore::add_memory_note(std::string_view text,
                              std::string_view session_id) {
    if (db_ == nullptr || text.empty()) {
        return std::nullopt;
    }
    const std::int64_t now = now_ms();
    Statement statement(
        db_,
        "INSERT INTO memory_notes(text, session_id, created_at, "
        "updated_at) VALUES(?, ?, ?, ?)");
    if (!statement) {
        return std::nullopt;
    }
    statement.bind_text(1, text);
    statement.bind_text(2, session_id);
    statement.bind_int64(3, now);
    statement.bind_int64(4, now);
    if (!statement.step_done()) {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(
        sqlite3_last_insert_rowid(db_));
}

bool SessionStore::delete_memory_note(std::uint64_t id) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id == 0) {
        return false;
    }
    Statement statement(db_, "DELETE FROM memory_notes WHERE id = ?");
    if (!statement) {
        return false;
    }
    statement.bind_int64(1, static_cast<std::int64_t>(id));
    if (!statement.step_done()) {
        return false;
    }
    return sqlite3_changes(db_) > 0;
}

std::vector<MemoryNote>
SessionStore::list_memory_notes(std::size_t limit) const {
    std::vector<MemoryNote> notes;
    if (db_ == nullptr) {
        return notes;
    }
    limit = std::clamp<std::size_t>(limit == 0 ? 100 : limit, 1, 500);
    Statement statement(
        db_,
        "SELECT id, text, session_id, created_at, updated_at "
        "FROM memory_notes ORDER BY id DESC LIMIT ?");
    if (!statement) {
        return notes;
    }
    statement.bind_int64(1, static_cast<std::int64_t>(limit));
    while (statement.step_row()) {
        MemoryNote note;
        note.id = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 0));
        note.text = column_text(statement.get(), 1);
        note.session_id = column_text(statement.get(), 2);
        note.created_at = sqlite3_column_int64(statement.get(), 3);
        note.updated_at = sqlite3_column_int64(statement.get(), 4);
        notes.push_back(std::move(note));
    }
    return notes;
}

std::vector<MemoryNote> SessionStore::search_memory_notes(
    std::string_view query, std::size_t limit, std::int64_t since_ms,
    std::int64_t until_ms) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    std::vector<MemoryNote> notes;
    if (db_ == nullptr || query.empty()) {
        return notes;
    }
    limit = std::clamp<std::size_t>(limit == 0 ? 20 : limit, 1, 100);
    std::string sql =
        "SELECT id, text, session_id, created_at, updated_at "
        "FROM memory_notes WHERE instr(text, ?) > 0";
    if (since_ms > 0) {
        sql += " AND created_at >= ?";
    }
    if (until_ms > 0) {
        sql += " AND created_at <= ?";
    }
    sql += " ORDER BY id DESC LIMIT ?";
    Statement statement(db_, sql.c_str());
    if (!statement) {
        return notes;
    }
    int index = 1;
    statement.bind_text(index++, query);
    if (since_ms > 0) {
        statement.bind_int64(index++, since_ms);
    }
    if (until_ms > 0) {
        statement.bind_int64(index++, until_ms);
    }
    statement.bind_int64(index, static_cast<std::int64_t>(limit));
    while (statement.step_row()) {
        MemoryNote note;
        note.id = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 0));
        note.text = column_text(statement.get(), 1);
        note.session_id = column_text(statement.get(), 2);
        note.created_at = sqlite3_column_int64(statement.get(), 3);
        note.updated_at = sqlite3_column_int64(statement.get(), 4);
        notes.push_back(std::move(note));
    }
    return notes;
}

std::vector<SessionTodoItem> SessionStore::session_todos(
    std::string_view session_id) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    std::vector<SessionTodoItem> todos;
    if (db_ == nullptr || session_id.empty()) {
        return todos;
    }
    Statement statement(
        db_,
        "SELECT content, status FROM session_todos "
        "WHERE session_id = ? ORDER BY position");
    if (!statement) {
        return todos;
    }
    statement.bind_text(1, session_id);
    while (statement.step_row()) {
        SessionTodoItem item;
        item.content = column_text(statement.get(), 0);
        item.status = column_text(statement.get(), 1);
        todos.push_back(std::move(item));
    }
    return todos;
}

bool SessionStore::set_session_todos(
    std::string_view session_id,
    const std::vector<SessionTodoItem> &todos) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || session_id.empty()) {
        return false;
    }
    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
        return false;
    }
    bool ok = [&]() -> bool {
        Statement remove(
            db_, "DELETE FROM session_todos WHERE session_id = ?");
        if (!remove) {
            return false;
        }
        remove.bind_text(1, session_id);
        if (!remove.step_done()) {
            return false;
        }
        const std::int64_t now = now_ms();
        for (std::size_t index = 0; index < todos.size(); ++index) {
            Statement insert(
                db_,
                "INSERT INTO session_todos(session_id, position, "
                "content, status, updated_at) VALUES(?, ?, ?, ?, ?)");
            if (!insert) {
                return false;
            }
            insert.bind_text(1, session_id);
            insert.bind_int64(2, static_cast<std::int64_t>(index));
            insert.bind_text(3, todos[index].content);
            insert.bind_text(4, todos[index].status);
            insert.bind_int64(5, now);
            if (!insert.step_done()) {
                return false;
            }
        }
        return true;
    }();
    if (!ok) {
        exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (!exec_sql(db_, "COMMIT;")) {
        exec_sql(db_, "ROLLBACK;");
        return false;
    }
    return true;
}

std::uint64_t SessionStore::limit_bytes(
    std::string_view key, std::uint64_t fallback) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    const auto value = app_setting(std::string(key));
    if (!value || value->empty()) {
        return fallback;
    }
    errno = 0;
    char *end = nullptr;
    const unsigned long long parsed =
        std::strtoull(value->c_str(), &end, 10);
    if (errno != 0 || end == value->c_str() || *end != '\0') {
        return fallback;
    }
    return static_cast<std::uint64_t>(parsed);
}

std::uint64_t SessionStore::database_usage_bytes() const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    std::uint64_t total = 0;
    const std::string base = database_path().string();
    for (const char *suffix : {"", "-wal", "-shm"}) {
        std::error_code error;
        const std::uintmax_t size =
            std::filesystem::file_size(base + suffix, error);
        if (!error) {
            total += static_cast<std::uint64_t>(size);
        }
    }
    return total;
}

std::uint64_t SessionStore::artifact_usage_bytes() const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr) {
        return 0;
    }
    Statement statement(
        db_, "SELECT coalesce(sum(size), 0) FROM artifacts");
    if (!statement || !statement.step_row()) {
        return 0;
    }
    const auto value = sqlite3_column_int64(statement.get(), 0);
    return value > 0 ? static_cast<std::uint64_t>(value) : 0;
}

bool SessionStore::artifact_storage_available(
    std::size_t incoming, std::string &reason) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    const std::uint64_t database_limit = limit_bytes(
        "memory_db_limit_bytes", default_database_limit_bytes);
    const std::uint64_t artifact_limit = limit_bytes(
        "memory_blob_limit_bytes", default_artifact_limit_bytes);
    const std::uint64_t database_bytes = database_usage_bytes();
    if (database_limit > 0 && database_bytes >= database_limit) {
        reason = "热数据库已达到容量限制";
        return false;
    }
    if (artifact_limit > 0) {
        const std::uint64_t artifacts = artifact_usage_bytes();
        const std::uint64_t incoming64 =
            static_cast<std::uint64_t>(incoming);
        if (artifacts > artifact_limit ||
            incoming64 > artifact_limit - artifacts) {
            reason = "artifact/blob 存储已达到容量限制";
            return false;
        }
    }
    return true;
}

StorageStats SessionStore::storage_stats() const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    StorageStats stats;
    if (db_ == nullptr) {
        return stats;
    }
    stats.database_limit_bytes = limit_bytes(
        "memory_db_limit_bytes", default_database_limit_bytes);
    stats.artifact_limit_bytes = limit_bytes(
        "memory_blob_limit_bytes", default_artifact_limit_bytes);
    const std::string base = database_path().string();
    std::error_code error;
    const std::uintmax_t database_size =
        std::filesystem::file_size(base, error);
    if (!error) {
        stats.database_bytes =
            static_cast<std::uint64_t>(database_size);
    }
    error.clear();
    const std::uintmax_t wal_size =
        std::filesystem::file_size(base + "-wal", error);
    if (!error) {
        stats.wal_bytes = static_cast<std::uint64_t>(wal_size);
    }
    error.clear();
    const std::uintmax_t shm_size =
        std::filesystem::file_size(base + "-shm", error);
    if (!error) {
        stats.shm_bytes = static_cast<std::uint64_t>(shm_size);
    }
    stats.database_total_bytes = stats.database_bytes +
                                 stats.wal_bytes + stats.shm_bytes;
    {
        Statement statement(db_, "PRAGMA cache_size");
        if (statement && statement.step_row()) {
            const std::int64_t value =
                sqlite3_column_int64(statement.get(), 0);
            if (value < 0) {
                stats.sqlite_cache_bytes =
                    static_cast<std::uint64_t>(-value) * 1024u;
            }
        }
    }
    {
        Statement statement(db_, "PRAGMA mmap_size");
        if (statement && statement.step_row()) {
            stats.sqlite_mmap_bytes =
                static_cast<std::uint64_t>(
                    sqlite3_column_int64(statement.get(), 0));
        }
    }
    {
        Statement statement(db_, "SELECT count(*) FROM sessions");
        if (statement && statement.step_row()) {
            stats.session_count = static_cast<std::uint64_t>(
                sqlite3_column_int64(statement.get(), 0));
        }
    }
    {
        Statement statement(
            db_,
            "SELECT count(*), coalesce(sum(length(text)), 0) "
            "FROM events");
        if (statement && statement.step_row()) {
            stats.event_count = static_cast<std::uint64_t>(
                sqlite3_column_int64(statement.get(), 0));
            stats.event_text_bytes = static_cast<std::uint64_t>(
                sqlite3_column_int64(statement.get(), 1));
        }
    }
    {
        Statement statement(
            db_,
            "SELECT count(*), "
            "coalesce(sum(length(command) + length(args)), 0) "
            "FROM operations");
        if (statement && statement.step_row()) {
            stats.operation_count = static_cast<std::uint64_t>(
                sqlite3_column_int64(statement.get(), 0));
            stats.operation_text_bytes = static_cast<std::uint64_t>(
                sqlite3_column_int64(statement.get(), 1));
        }
    }
    {
        Statement statement(
            db_,
            "SELECT count(*), coalesce(sum(size), 0) "
            "FROM artifacts");
        if (statement && statement.step_row()) {
            stats.artifact_count = static_cast<std::uint64_t>(
                sqlite3_column_int64(statement.get(), 0));
            stats.artifact_bytes = static_cast<std::uint64_t>(
                sqlite3_column_int64(statement.get(), 1));
        }
    }
    error.clear();
    const auto space = std::filesystem::space(root_, error);
    if (!error) {
        stats.free_bytes =
            static_cast<std::uint64_t>(space.available);
    }
    stats.database_over_limit =
        stats.database_limit_bytes > 0 &&
        stats.database_total_bytes >
            stats.database_limit_bytes;
    stats.artifacts_over_limit =
        stats.artifact_limit_bytes > 0 &&
        stats.artifact_bytes > stats.artifact_limit_bytes;
    {
        const std::string archive_base =
            (root_ / "archive" / "jing-archive.sqlite3").string();
        for (const char *suffix : {"", "-wal", "-shm"}) {
            std::error_code archive_error;
            const std::uintmax_t size = std::filesystem::file_size(
                archive_base + suffix, archive_error);
            if (!archive_error) {
                stats.archive_database_bytes +=
                    static_cast<std::uint64_t>(size);
            }
        }
    }
    {
        std::error_code archive_error;
        const auto blob_dir = root_ / "archive" / "blobs";
        for (std::filesystem::directory_iterator iterator(
                 blob_dir, archive_error),
             end;
             !archive_error && iterator != end;
             iterator.increment(archive_error)) {
            if (!iterator->is_regular_file(archive_error) ||
                archive_error) {
                archive_error.clear();
                continue;
            }
            const std::uintmax_t size =
                iterator->file_size(archive_error);
            if (!archive_error) {
                stats.archive_blob_bytes +=
                    static_cast<std::uint64_t>(size);
            }
        }
    }
    {
        Statement statement(
            db_, "SELECT count(*) FROM archived_sessions");
        if (statement && statement.step_row()) {
            stats.archived_sessions =
                static_cast<std::uint64_t>(
                    sqlite3_column_int64(statement.get(), 0));
        }
    }
    {
        Statement statement(
            db_, "SELECT count(*) FROM archived_events");
        if (statement && statement.step_row()) {
            stats.archived_events =
                static_cast<std::uint64_t>(
                    sqlite3_column_int64(statement.get(), 0));
        }
    }
    {
        Statement statement(
            db_, "SELECT count(*) FROM archived_operations");
        if (statement && statement.step_row()) {
            stats.archived_operations =
                static_cast<std::uint64_t>(
                    sqlite3_column_int64(statement.get(), 0));
        }
    }
    return stats;
}

std::expected<ArtifactInfo, std::string>
SessionStore::put_artifact(std::string_view data,
                           std::string_view media_type) {
    if (db_ == nullptr) {
        return std::unexpected("会话数据库未打开");
    }
    std::string quota_reason;
    if (!artifact_storage_available(data.size(), quota_reason)) {
        return std::unexpected(quota_reason);
    }
    std::string content_hash;
    if (media_type.starts_with("text/")) {
        content_hash = artifact_text_hash(data);
        const auto find_existing =
            [&](std::string_view hash) -> std::optional<ArtifactInfo> {
            Statement existing(
                db_,
                "SELECT id, size, media_type, created_at FROM artifacts "
                "WHERE content_hash = ? AND media_type = ? AND size = ? "
                "ORDER BY rowid DESC LIMIT 1");
            if (!existing) {
                return std::nullopt;
            }
            existing.bind_text(1, hash);
            existing.bind_text(2, media_type);
            existing.bind_int64(3, static_cast<std::int64_t>(data.size()));
            if (!existing.step_row()) {
                return std::nullopt;
            }
            const std::string existing_id =
                column_text(existing.get(), 0);
            std::error_code lookup_error;
            if (!std::filesystem::exists(
                    root_ / "blobs" / existing_id, lookup_error)) {
                return std::nullopt;
            }
            ArtifactInfo info;
            info.id = existing_id;
            info.size = static_cast<std::uint64_t>(
                sqlite3_column_int64(existing.get(), 1));
            info.media_type = column_text(existing.get(), 2);
            info.created_at =
                sqlite3_column_int64(existing.get(), 3);
            return info;
        };
        if (const auto found = find_existing(content_hash)) {
            return *found;
        }
#if defined(LIBLIUI_SESSION_STORE_HAVE_XXH3)
        // Compatibility with rows written before the xxh3: tag and with
        // the brief untagged XXH3 format.
        if (const auto found = find_existing(
                artifact_xxh3_128_hex(data))) {
            return *found;
        }
        // Legacy content_hash rows use bare FNV-1a-128.
        if (const auto found = find_existing(
                artifact_fnv1a_128_hex(data))) {
            return *found;
        }
#endif
    }
    std::string id;
    {
        Statement id_statement(
            db_, "SELECT lower(hex(randomblob(16)))");
        if (!id_statement || !id_statement.step_row()) {
            return std::unexpected("不能生成 artifact id");
        }
        id = column_text(id_statement.get(), 0);
    }
    const std::filesystem::path blob_dir = root_ / "blobs";
    std::error_code error;
    std::filesystem::create_directories(blob_dir, error);
    if (error) {
        return std::unexpected("不能创建 blob 目录: " +
                               error.message());
    }
    const std::filesystem::path temporary =
        blob_dir / (id + ".tmp");
    const std::filesystem::path final_path = blob_dir / id;
    const int fd = ::open(temporary.c_str(),
                          O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                          0600);
    if (fd < 0) {
        return std::unexpected(
            std::string("不能创建 blob 文件: ") + std::strerror(errno));
    }
    bool written = true;
    std::size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t count =
            ::write(fd, data.data() + offset, data.size() - offset);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            written = false;
            break;
        }
        if (count == 0) {
            written = false;
            break;
        }
        offset += static_cast<std::size_t>(count);
    }
    if (written) {
        written = ::fsync(fd) == 0;
    }
    (void)::close(fd);
    if (!written || ::rename(temporary.c_str(), final_path.c_str()) !=
                       0) {
        std::filesystem::remove(temporary, error);
        std::filesystem::remove(final_path, error);
        return std::unexpected("不能写入 blob 文件");
    }
    const std::int64_t created = now_ms();
    Statement insert(
        db_,
        "INSERT INTO artifacts(id, size, media_type, created_at, "
        "content_hash) VALUES(?, ?, ?, ?, ?)");
    if (!insert) {
        std::filesystem::remove(final_path, error);
        return std::unexpected("不能记录 artifact 元数据");
    }
    insert.bind_text(1, id);
    insert.bind_int64(2, static_cast<std::int64_t>(data.size()));
    insert.bind_text(3, media_type);
    insert.bind_int64(4, created);
    insert.bind_text(5, content_hash);
    if (!insert.step_done()) {
        std::filesystem::remove(final_path, error);
        return std::unexpected("不能记录 artifact 元数据");
    }
    ArtifactInfo info;
    info.id = std::move(id);
    info.size = data.size();
    info.media_type = std::string(media_type);
    info.created_at = created;
    return info;
}

std::expected<std::string, std::string>
SessionStore::read_artifact(std::string_view id,
                            std::uint64_t offset,
                            std::uint64_t max_bytes) const {
    if (db_ == nullptr) {
        return std::unexpected("会话数据库未打开");
    }
    Statement lookup(
        db_, "SELECT size FROM artifacts WHERE id = ?");
    if (!lookup) {
        return std::unexpected("不能查询 artifact");
    }
    lookup.bind_text(1, id);
    if (!lookup.step_row()) {
        return std::unexpected("artifact 不存在");
    }
    const std::uint64_t size = static_cast<std::uint64_t>(
        sqlite3_column_int64(lookup.get(), 0));
    if (offset >= size || max_bytes == 0) {
        return std::string();
    }
    const std::uint64_t available = size - offset;
    const std::size_t wanted = static_cast<std::size_t>(
        std::min<std::uint64_t>(available, max_bytes));
    const auto hot_path = root_ / "blobs" / std::string(id);
    const auto cold_path =
        root_ / "archive" / "blobs" / std::string(id);
    std::error_code path_error;
    const auto path =
        std::filesystem::exists(hot_path, path_error) && !path_error
            ? hot_path
            : cold_path;
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return std::unexpected(
            std::string("不能读取 artifact: ") + std::strerror(errno));
    }
    std::string data(wanted, '\0');
    std::size_t received = 0;
    while (received < wanted) {
        const ssize_t count = ::pread(
            fd, data.data() + received, wanted - received,
            static_cast<off_t>(offset + received));
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            const int error = errno;
            (void)::close(fd);
            return std::unexpected(
                std::string("不能读取 artifact: ") +
                std::strerror(error));
        }
        if (count == 0) {
            break;
        }
        received += static_cast<std::size_t>(count);
    }
    (void)::close(fd);
    data.resize(received);
    return data;
}

std::optional<ArtifactInfo> SessionStore::artifact_info(
    std::string_view id) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty()) {
        return std::nullopt;
    }
    Statement lookup(
        db_,
        "SELECT id, size, media_type, created_at FROM artifacts "
        "WHERE id = ?");
    if (!lookup) {
        return std::nullopt;
    }
    lookup.bind_text(1, id);
    if (!lookup.step_row()) {
        return std::nullopt;
    }
    ArtifactInfo info;
    info.id = column_text(lookup.get(), 0);
    info.size = static_cast<std::uint64_t>(
        sqlite3_column_int64(lookup.get(), 1));
    info.media_type = column_text(lookup.get(), 2);
    info.created_at = sqlite3_column_int64(lookup.get(), 3);
    return info;
}

bool SessionStore::set_entry_artifact(std::string_view session_id,
                                      std::uint64_t seq,
                                      std::string_view artifact_id) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || session_id.empty() || seq == 0 ||
        artifact_id.empty()) {
        return false;
    }
    Statement update(
        db_,
        "UPDATE events SET artifact_id = ? "
        "WHERE session_id = ? AND seq = ?");
    if (!update) {
        return false;
    }
    update.bind_text(1, artifact_id);
    update.bind_text(2, session_id);
    update.bind_int64(3, static_cast<std::int64_t>(seq));
    if (!update.step_done()) {
        return false;
    }
    if (session_id == current_id_) {
        for (Entry &entry : entries_) {
            if (entry.id == seq) {
                entry.artifact_id = std::string(artifact_id);
                break;
            }
        }
        entries_snapshot_.reset();
    }
    return true;
}

bool SessionStore::cache_artifact(std::string_view id,
                                  std::string_view media_type,
                                  std::string_view data) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty() ||
        data.size() > 64u * 1024u * 1024u) {
        return false;
    }
    for (const char c : id) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!((u >= '0' && u <= '9') || (u >= 'a' && u <= 'z') ||
              (u >= 'A' && u <= 'Z') || c == '_' || c == '-')) {
            return false;
        }
    }
    std::error_code error;
    const std::filesystem::path blob_dir = root_ / "blobs";
    std::filesystem::create_directories(blob_dir, error);
    if (error) {
        return false;
    }
    const std::filesystem::path final_path =
        blob_dir / std::string(id);
    if (!std::filesystem::exists(final_path, error)) {
        const std::filesystem::path temporary =
            blob_dir / (std::string(id) + ".tmp");
        const int fd =
            ::open(temporary.c_str(),
                   O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd < 0) {
            return false;
        }
        bool written = true;
        std::size_t offset = 0;
        while (offset < data.size()) {
            const ssize_t count =
                ::write(fd, data.data() + offset,
                        data.size() - offset);
            if (count < 0) {
                if (errno == EINTR) {
                    continue;
                }
                written = false;
                break;
            }
            offset += static_cast<std::size_t>(count);
        }
        if (written) {
            (void)::fsync(fd);
        }
        (void)::close(fd);
        if (!written) {
            (void)::unlink(temporary.c_str());
            return false;
        }
        std::filesystem::rename(temporary, final_path, error);
        if (error) {
            (void)::unlink(temporary.c_str());
            return false;
        }
    }
    Statement insert(
        db_,
        "INSERT OR REPLACE INTO artifacts"
        "(id, size, media_type, created_at, content_hash) "
        "VALUES(?, ?, ?, ?, NULL)");
    if (!insert) {
        return false;
    }
    insert.bind_text(1, id);
    insert.bind_int64(2, static_cast<std::int64_t>(data.size()));
    insert.bind_text(3, media_type.empty()
                            ? std::string_view("application/octet-stream")
                            : media_type);
    insert.bind_int64(4, now_ms());
    return insert.step_done();
}

bool SessionStore::delete_artifact(std::string_view id) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || id.empty()) {
        return false;
    }
    {
        Statement references(
            db_,
            "SELECT 1 FROM events WHERE artifact_id = ? "
            "UNION ALL "
            "SELECT 1 FROM archived_events WHERE artifact_id = ? "
            "LIMIT 1");
        if (!references) {
            return false;
        }
        references.bind_text(1, id);
        references.bind_text(2, id);
        if (references.step_row()) {
            return false;
        }
    }
    Statement remove(db_, "DELETE FROM artifacts WHERE id = ?");
    if (!remove) {
        return false;
    }
    remove.bind_text(1, id);
    if (!remove.step_done() || sqlite3_changes(db_) == 0) {
        return false;
    }
    std::error_code error;
    std::filesystem::remove(root_ / "blobs" / std::string(id), error);
    std::filesystem::remove(root_ / "archive" / "blobs" / std::string(id),
                            error);
    return true;
}

std::size_t SessionStore::retain_artifacts(std::string_view media_type,
                                          std::size_t keep) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    return retain_artifacts(std::vector<std::string_view>{media_type},
                            keep);
}

std::size_t SessionStore::retain_artifacts(
    const std::vector<std::string_view> &media_types,
    std::size_t keep) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || media_types.empty()) {
        return 0;
    }
    std::string query =
        "SELECT id FROM artifacts WHERE media_type IN (";
    for (std::size_t index = 0; index < media_types.size(); ++index) {
        if (index != 0) {
            query += ',';
        }
        query += '?';
    }
    query += ") ORDER BY rowid DESC LIMIT -1 OFFSET ?";
    Statement old(db_, query.c_str());
    if (!old) {
        return 0;
    }
    for (std::size_t index = 0; index < media_types.size(); ++index) {
        old.bind_text(index + 1, media_types[index]);
    }
    old.bind_int64(static_cast<int>(media_types.size()) + 1,
                   static_cast<std::int64_t>(keep));
    std::vector<std::string> ids;
    while (old.step_row()) {
        ids.push_back(column_text(old.get(), 0));
    }
    std::size_t removed = 0;
    for (const std::string &id : ids) {
        if (delete_artifact(id)) {
            ++removed;
        }
    }
    return removed;
}

std::uint64_t SessionStore::append(Entry::Channel channel,
                                   Entry::Kind kind, std::string title,
                                   std::string text,
                                   std::int64_t timestamp) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (current_id_.empty()) {
        return 0;
    }
    Entry entry;
    // entry.id (the session-local seq) is allocated inside the write
    // transaction below: two processes sharing one state dir (headless RPC
    // daemon + a GUI/CLI process, or two CLI processes) each cache their own
    // next_entry_id_ in memory, so a cached value can collide with rows the
    // other writer already inserted and UNIQUE(session_id, seq) would fail.
    entry.id = 0;
    entry.channel = channel;
    entry.kind = kind;
    entry.timestamp = timestamp > 0 ? timestamp : now_ms();
    entry.title = std::move(title);
    entry.text = std::move(text);
    if (kind == Entry::Kind::tool) {
        entry.text = redact_sensitive(entry.text);
    }
    const bool had_title = current_title_ == "新对话";
    if (had_title && kind == Entry::Kind::user && !entry.text.empty()) {
        current_title_ = session_title_from(entry.text);
    }
    std::string search_text = entry.text;
    if (entry.text.size() > inline_text_limit &&
        kind != Entry::Kind::process) {
        auto artifact = put_artifact(entry.text);
        if (artifact) {
            entry.artifact_id = artifact->id;
            entry.text =
                artifact_preview(entry.text, artifact->id);
        } else {
            entry.text =
                artifact_omitted_preview(entry.text,
                                          artifact.error());
            search_text = entry.text;
        }
    }
    const std::int64_t updated = now_ms();
    const bool ok = [&]() -> bool {
        if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
            return false;
        }
        {
            Statement seq_statement(
                db_,
                "SELECT COALESCE(MAX(seq), 0) + 1 FROM events "
                "WHERE session_id = ?");
            if (!seq_statement) {
                return false;
            }
            seq_statement.bind_text(1, current_id_);
            if (!seq_statement.step_row()) {
                return false;
            }
            entry.id = static_cast<std::uint64_t>(
                sqlite3_column_int64(seq_statement.get(), 0));
            if (entry.id == 0) {
                return false;
            }
        }
        Statement insert(
            db_,
            "INSERT INTO events(session_id, seq, ts, channel, kind, title, "
            "text, artifact_id) VALUES(?, ?, ?, ?, ?, ?, ?, ?)");
        if (!insert) {
            return false;
        }
        insert.bind_text(1, current_id_);
        insert.bind_int64(2, static_cast<std::int64_t>(entry.id));
        insert.bind_int64(3, entry.timestamp);
        insert.bind_text(4, channel_name(entry.channel));
        insert.bind_text(5, kind_name(entry.kind));
        insert.bind_text(6, entry.title);
        insert.bind_text(7, entry.text);
        insert.bind_text(8, entry.artifact_id);
        if (!insert.step_done()) {
            return false;
        }
        const std::int64_t row_id = sqlite3_last_insert_rowid(db_);
        Statement fts(
            db_,
            "INSERT INTO events_fts(rowid, title, text) VALUES(?, ?, ?)");
        if (!fts) {
            return false;
        }
        fts.bind_int64(1, row_id);
        fts.bind_text(2, entry.title);
        fts.bind_text(3, search_text);
        if (!fts.step_done()) {
            return false;
        }
        Statement update(
            db_,
            "UPDATE sessions SET title = ?, updated_at = ?, "
            "entry_count = entry_count + 1 WHERE id = ?");
        if (!update) {
            return false;
        }
        update.bind_text(1, current_title_);
        update.bind_int64(2, updated);
        update.bind_text(3, current_id_);
        return update.step_done();
    }();
    if (!ok) {
        exec_sql(db_, "ROLLBACK;");
        return 0;
    }
    if (!exec_sql(db_, "COMMIT;")) {
        exec_sql(db_, "ROLLBACK;");
        return 0;
    }
    next_entry_id_ = entry.id + 1;
    const std::uint64_t new_seq = entry.id;
    entries_.push_back(std::move(entry));
    entries_snapshot_.reset();
    current_entry_count_++;
    updated_at_ = updated;
    update_current_summary();
    return new_seq;
}

bool SessionStore::append_to(std::string_view session_id,
                              Entry::Channel channel, Entry::Kind kind,
                              std::string title, std::string text,
                              std::int64_t timestamp) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (session_id.empty()) {
        return false;
    }
    if (session_id == current_id_) {
        return append(channel, kind, std::move(title), std::move(text),
                      timestamp) != 0;
    }
    // The target session must exist in the sessions table.
    std::string target_title;
    std::int64_t target_created = 0;
    {
        Statement select(
            db_, "SELECT title FROM sessions WHERE id = ?");
        if (!select) {
            return false;
        }
        select.bind_text(1, session_id);
        if (!select.step_row()) {
            return false;
        }
        target_title = column_text(select.get(), 0);
    }
    (void)target_created;
    const std::int64_t ts = timestamp > 0 ? timestamp : now_ms();
    std::string stored_text = std::move(text);
    if (kind == Entry::Kind::tool) {
        stored_text = redact_sensitive(stored_text);
    }
    if (target_title == "新对话" && kind == Entry::Kind::user &&
        !stored_text.empty()) {
        target_title = session_title_from(stored_text);
    }
    std::string search_text = stored_text;
    std::string artifact_id_text;
    if (stored_text.size() > inline_text_limit &&
        kind != Entry::Kind::process) {
        auto artifact = put_artifact(stored_text);
        if (artifact) {
            artifact_id_text = artifact->id;
            stored_text =
                artifact_preview(stored_text, artifact->id);
        } else {
            stored_text =
                artifact_omitted_preview(stored_text, artifact.error());
            search_text = stored_text;
        }
    }
    bool ok = false;
    ok = [&]() -> bool {
        if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
            return false;
        }
        // Allocate the seq inside the write transaction (same reason as in
        // append(): writers in other processes may have inserted rows since
        // this process last looked).
        std::int64_t next_seq = 1;
        {
            Statement seq_statement(
                db_,
                "SELECT COALESCE(MAX(seq), 0) + 1 FROM events "
                "WHERE session_id = ?");
            if (!seq_statement) {
                return false;
            }
            seq_statement.bind_text(1, session_id);
            if (!seq_statement.step_row()) {
                return false;
            }
            next_seq =
                sqlite3_column_int64(seq_statement.get(), 0);
            if (next_seq <= 0) {
                return false;
            }
        }
        Statement insert(
            db_,
            "INSERT INTO events(session_id, seq, ts, channel, kind, title, "
            "text, artifact_id) VALUES(?, ?, ?, ?, ?, ?, ?, ?)");
        if (!insert) {
            return false;
        }
        insert.bind_text(1, session_id);
        insert.bind_int64(2, next_seq);
        insert.bind_int64(3, ts);
        insert.bind_text(4, channel_name(channel));
        insert.bind_text(5, kind_name(kind));
        insert.bind_text(6, title);
        insert.bind_text(7, stored_text);
        insert.bind_text(8, artifact_id_text);
        if (!insert.step_done()) {
            return false;
        }
        const std::int64_t row_id = sqlite3_last_insert_rowid(db_);
        Statement fts(
            db_,
            "INSERT INTO events_fts(rowid, title, text) VALUES(?, ?, ?)");
        if (!fts) {
            return false;
        }
        fts.bind_int64(1, row_id);
        fts.bind_text(2, title);
        fts.bind_text(3, search_text);
        if (!fts.step_done()) {
            return false;
        }
        Statement update(
            db_,
            "UPDATE sessions SET title = ?, updated_at = ?, "
            "entry_count = entry_count + 1 WHERE id = ?");
        if (!update) {
            return false;
        }
        update.bind_text(1, target_title);
        update.bind_int64(2, ts);
        update.bind_text(3, session_id);
        return update.step_done();
    }();
    if (!ok) {
        exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (!exec_sql(db_, "COMMIT;")) {
        exec_sql(db_, "ROLLBACK;");
        return false;
    }
    // Patch the cached summary in place: a background turn appends one
    // event per tool call/result and a full reload_sessions() query per
    // event is O(events * sessions).
    if (auto found = std::find_if(
            summaries_.begin(), summaries_.end(),
            [&](const SessionSummary &summary) {
                return summary.id == session_id;
            });
        found != summaries_.end()) {
        found->title = target_title;
        found->updated_at = ts;
        found->entry_count += 1;
    }
    std::sort(summaries_.begin(), summaries_.end(),
              [](const SessionSummary &left,
                 const SessionSummary &right) {
                  if (left.updated_at != right.updated_at) {
                      return left.updated_at > right.updated_at;
                  }
                  return left.id > right.id;
              });
    summaries_snapshot_.reset();
    return true;
}

namespace {

// 合并因版本冲突产生的两份历史：保留公共前缀与磁盘已有尾部，再把本地未出现的新增尾部按序追加去重。
// 对 tool 结果按 tool_call_id 去重（避免同一工具调用产生重复结果导致模型 API 400）；
// 对 user/assistant 只在分叉尾部之间按内容判重（不误删历史里刻意重复的表达）。
nlohmann::json merge_diverged_histories(const nlohmann::json &disk,
                                       const nlohmann::json &local) {
    if (!disk.is_array() || disk.empty()) {
        return local.is_array() ? local : nlohmann::json::array();
    }
    if (!local.is_array() || local.empty()) {
        return disk;
    }
    std::size_t common = 0;
    const std::size_t min_size = std::min(disk.size(), local.size());
    while (common < min_size && disk[common] == local[common]) {
        ++common;
    }
    if (common == disk.size()) {
        return local;
    }
    if (common == local.size()) {
        return disk;
    }

    nlohmann::json merged = disk;
    std::vector<std::string> existing_tool_ids;
    for (const auto &m : disk) {
        if (m.is_object() && m.value("role", "") == "tool") {
            const std::string tid = m.value("tool_call_id", std::string{});
            if (!tid.empty()) {
                existing_tool_ids.push_back(tid);
            }
        }
    }
    auto msg_fingerprint = [](const nlohmann::json &m) -> std::string {
        if (!m.is_object()) {
            return {};
        }
        const std::string role = m.value("role", "");
        if (role != "user" && role != "assistant") {
            return {};
        }
        if (m.contains("tool_calls")) {
            return m.dump();
        }
        const std::string content = m.contains("content") && m["content"].is_string()
            ? m["content"].get<std::string>() : std::string{};
        return role + "\n" + content;
    };
    std::vector<std::string> disk_tail_fingerprints;
    for (std::size_t i = common; i < disk.size(); ++i) {
        const std::string fp = msg_fingerprint(disk[i]);
        if (!fp.empty()) {
            disk_tail_fingerprints.push_back(fp);
        }
    }

    for (std::size_t i = common; i < local.size(); ++i) {
        const auto &m = local[i];
        if (!m.is_object()) {
            continue;
        }
        const std::string role = m.value("role", "");
        if (role == "tool") {
            const std::string tid = m.value("tool_call_id", std::string{});
            if (!tid.empty() &&
                std::find(existing_tool_ids.begin(), existing_tool_ids.end(),
                          tid) != existing_tool_ids.end()) {
                continue;
            }
            if (!tid.empty()) {
                existing_tool_ids.push_back(tid);
            }
            merged.push_back(m);
            continue;
        }
        const std::string fp = msg_fingerprint(m);
        if (!fp.empty() &&
            std::find(disk_tail_fingerprints.begin(),
                      disk_tail_fingerprints.end(), fp) !=
                disk_tail_fingerprints.end()) {
            continue;
        }
        merged.push_back(m);
    }
    return merged;
}

bool write_session_state_row(sqlite3 *db, const std::string &session_id,
                             const nlohmann::json &history,
                             std::int64_t new_version) {
    Statement statement(
        db,
        "INSERT INTO session_state(session_id, history, history_version) "
        "VALUES(?, ?, ?) ON CONFLICT(session_id) DO UPDATE SET "
        "history = excluded.history, "
        "history_version = excluded.history_version");
    if (!statement) {
        return false;
    }
    statement.bind_text(1, session_id);
    const std::string json = history.dump();
    const std::string compressed = compress_history(json);
    if (!compressed.empty()) {
        statement.bind_blob(2, compressed);
    } else {
        statement.bind_text(2, json);
    }
    statement.bind_int64(3, new_version);
    return statement.step_done();
}

bool read_session_state_row(sqlite3 *db, const std::string &session_id,
                            nlohmann::json &out_history,
                            std::int64_t &out_version) {
    out_history = nlohmann::json::array();
    out_version = 0;
    Statement select(
        db, "SELECT history, history_version FROM session_state WHERE session_id = ?");
    if (!select) {
        return false;
    }
    select.bind_text(1, session_id);
    if (select.step_row()) {
        out_version = sqlite3_column_int64(select.get(), 1);
        const auto text = decompress_history(history_blob(select.get(), 0));
        if (text) {
            try {
                const nlohmann::json parsed = nlohmann::json::parse(*text);
                if (parsed.is_array()) {
                    out_history = parsed;
                }
            } catch (...) {
            }
        }
    }
    return true;
}

} // namespace

bool SessionStore::save_history_cas_merge(const std::string &session_id,
                                          const nlohmann::json &incoming,
                                          bool update_current_memory) {
    // 调用方须已持有 *mutex_（recursive_mutex）。合并与写入在同一 BEGIN IMMEDIATE 写事务内原子完成。
    if (session_id.empty() || !incoming.is_array()) {
        return false;
    }
    std::int64_t expected = 0;
    if (const auto it = history_versions_.find(session_id);
        it != history_versions_.end()) {
        expected = it->second;
    } else {
        nlohmann::json ignored;
        if (!read_session_state_row(db_, session_id, ignored, expected)) {
            return false;
        }
    }

    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
        return false;
    }
    nlohmann::json disk_hist;
    std::int64_t cur_version = 0;
    if (!read_session_state_row(db_, session_id, disk_hist, cur_version)) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }

    nlohmann::json to_write = incoming;
    if (cur_version != expected && !disk_hist.empty()) {
        to_write = merge_diverged_histories(disk_hist, incoming);
    }

    const std::int64_t next_version = cur_version + 1;
    if (!write_session_state_row(db_, session_id, to_write, next_version)) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (!exec_sql(db_, "COMMIT;")) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }

    history_versions_[session_id] = next_version;
    if (update_current_memory && session_id == current_id_) {
        history_ = to_write;
    }
    return true;
}

bool SessionStore::save_agent_history_for(
    std::string_view session_id, const nlohmann::json &history) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    const bool is_cur = (session_id == current_id_);
    return save_history_cas_merge(std::string(session_id), history, is_cur);
}

bool SessionStore::save_agent_history_cas(
    std::string_view session_id, const nlohmann::json &history,
    std::int64_t expected_version, std::int64_t *out_new_version) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (session_id.empty() || !history.is_array()) {
        return false;
    }
    const std::string sid(session_id);
    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
        return false;
    }
    nlohmann::json cur_hist;
    std::int64_t cur_version = 0;
    if (!read_session_state_row(db_, sid, cur_hist, cur_version)) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (cur_version != expected_version) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    const std::int64_t next_version = cur_version + 1;
    if (!write_session_state_row(db_, sid, history, next_version)) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (!exec_sql(db_, "COMMIT;")) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    history_versions_[sid] = next_version;
    if (sid == current_id_) {
        history_ = history;
    }
    if (out_new_version != nullptr) {
        *out_new_version = next_version;
    }
    return true;
}

std::int64_t SessionStore::current_history_version(
    std::string_view session_id) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    const std::string sid =
        session_id.empty() ? current_id_ : std::string(session_id);
    if (sid.empty() || db_ == nullptr) {
        return -1;
    }
    nlohmann::json ignored;
    std::int64_t version = 0;
    if (!read_session_state_row(db_, sid, ignored, version)) {
        return -1;
    }
    return version;
}

bool SessionStore::set_agent_history(nlohmann::json history) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (!history.is_array()) {
        return false;
    }
    history_ = std::move(history);
    return true;
}

bool SessionStore::save_agent_history() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (current_id_.empty()) {
        return false;
    }
    return save_history_cas_merge(current_id_, history_, true);
}

bool SessionStore::checkpoint() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr) {
        return false;
    }
    return sqlite3_wal_checkpoint_v2(db_, nullptr,
                                     SQLITE_CHECKPOINT_TRUNCATE, nullptr,
                                     nullptr) == SQLITE_OK;
}

std::expected<void, std::string>
SessionStore::snapshot(const std::filesystem::path &destination) {
    if (!checkpoint()) {
        return std::unexpected("SQLite WAL checkpoint 失败");
    }
    return create_storage_snapshot(root_, destination);
}

std::expected<std::optional<std::filesystem::path>, std::string>
SessionStore::automatic_snapshot(std::size_t keep) {
    if (snapshot_supported_cache_ && !*snapshot_supported_cache_) {
        return std::optional<std::filesystem::path>{};
    }
    auto capabilities = detect_storage_capabilities(root_);
    if (!capabilities) {
        return std::unexpected(capabilities.error());
    }
    snapshot_supported_cache_ = capabilities->snapshot_supported;
    if (!capabilities->snapshot_supported) {
        return std::optional<std::filesystem::path>{};
    }
    if (!checkpoint()) {
        return std::unexpected("SQLite WAL checkpoint 失败");
    }
    const std::filesystem::path snapshots_dir =
        root_.parent_path() /
        (root_.filename().string() + ".snapshots");
    std::error_code error;
    std::filesystem::create_directories(snapshots_dir, error);
    if (error) {
        return std::unexpected("不能创建快照目录: " + error.message());
    }
    const std::string base =
        "snapshot-" + std::to_string(now_ms());
    std::filesystem::path destination = snapshots_dir / base;
    for (std::size_t suffix = 1;
         std::filesystem::exists(destination, error); ++suffix) {
        destination =
            snapshots_dir / (base + "-" + std::to_string(suffix));
    }
    auto created = create_storage_snapshot(root_, destination);
    if (!created) {
        return std::unexpected(created.error());
    }
    if (keep > 0) {
        std::vector<std::filesystem::path> snapshots;
        for (const auto &entry :
             std::filesystem::directory_iterator(snapshots_dir, error)) {
            if (error || !entry.is_directory(error)) {
                continue;
            }
            if (entry.path().filename().string().starts_with(
                    "snapshot-")) {
                snapshots.push_back(entry.path());
            }
        }
        std::sort(snapshots.begin(), snapshots.end());
        while (snapshots.size() > keep) {
            (void)delete_storage_snapshot(snapshots.front());
            snapshots.erase(snapshots.begin());
        }
    }
    return destination;
}

std::vector<SessionSearchHit>
SessionStore::search(std::string_view query,
                     std::optional<std::string_view> session_id,
                     std::size_t limit, std::int64_t since_ms,
                     std::int64_t until_ms,
                     std::string_view channel,
                     std::string_view kind) const {
    std::vector<SessionSearchHit> hits;
    if (db_ == nullptr) {
        return hits;
    }
    const std::string text = trim_copy(query);
    const bool has_since = since_ms > 0;
    const bool has_until = until_ms > 0;
    const bool time_filtered = has_since || has_until;
    if (text.empty() && !time_filtered) {
        return hits;
    }
    if (has_since && has_until && since_ms > until_ms) {
        return hits;
    }
    const bool has_channel = !channel.empty();
    const bool has_kind = !kind.empty();
    const std::string filter_sql =
        (has_channel || has_kind)
            ? std::string(" WHERE ") +
                  (has_channel ? "channel = ?" : "") +
                  (has_channel && has_kind ? " AND " : "") +
                  (has_kind ? "kind = ?" : "")
            : std::string{};
    const auto bind_filters = [&](Statement &statement, int &index) {
        if (has_channel) {
            statement.bind_text(index++, channel);
        }
        if (has_kind) {
            statement.bind_text(index++, kind);
        }
    };
    limit = std::clamp<std::size_t>(limit == 0 ? 20 : limit, 1, 100);
    const auto collect = [&](Statement &statement) {
        while (statement.step_row()) {
            SessionSearchHit hit;
            hit.session_id = column_text(statement.get(), 0);
            hit.seq = static_cast<std::uint64_t>(
                sqlite3_column_int64(statement.get(), 1));
            hit.timestamp = sqlite3_column_int64(statement.get(), 2);
            hit.channel = column_text(statement.get(), 3);
            hit.kind = column_text(statement.get(), 4);
            hit.title = trim_incomplete_utf8_tail(column_text(statement.get(), 5));
            hit.snippet = column_text(statement.get(), 6);
            hit.score = sqlite3_column_double(statement.get(), 7);
            hits.push_back(std::move(hit));
        }
    };
    const bool scoped = session_id && !session_id->empty();
    const std::string time_clause =
        std::string(has_since ? " AND e.ts >= ?" : "") +
        (has_until ? " AND e.ts <= ?" : "");
    const auto bind_time = [&](Statement &statement, int &index) {
        if (has_since) {
            statement.bind_int64(index++, since_ms);
        }
        if (has_until) {
            statement.bind_int64(index++, until_ms);
        }
    };
    if (text.empty()) {
        // A bare time window lists the events that happened in it. Take the
        // latest `limit` entries (so "the last 10 minutes" returns the tail
        // of the window) and hand them back oldest first as a timeline.
        const std::int64_t low = has_since ? since_ms : 0;
        const std::int64_t high =
            has_until ? until_ms : std::numeric_limits<std::int64_t>::max();
        std::string sql =
            "SELECT session_id, seq, ts, channel, kind, title, snippet, "
            "0.0 FROM ("
            "SELECT session_id, seq, ts, channel, kind, title, "
            "substr(text, 1, 240) AS snippet FROM events "
            "WHERE ts >= ? AND ts <= ?";
        if (scoped) {
            sql += " AND session_id = ?";
        }
        sql += " UNION ALL SELECT session_id, seq, ts, channel, kind, "
               "title, substr(text, 1, 240) FROM archived_events "
               "WHERE ts >= ? AND ts <= ?";
        if (scoped) {
            sql += " AND session_id = ?";
        }
        sql += ")" + filter_sql +
               " ORDER BY ts DESC, seq DESC LIMIT ?";
        Statement statement(db_, sql.c_str());
        if (statement) {
            statement.bind_int64(1, low);
            statement.bind_int64(2, high);
            int bind = 3;
            if (scoped) {
                statement.bind_text(bind++, *session_id);
            }
            statement.bind_int64(bind++, low);
            statement.bind_int64(bind++, high);
            if (scoped) {
                statement.bind_text(bind++, *session_id);
            }
            bind_filters(statement, bind);
            statement.bind_int64(bind, static_cast<std::int64_t>(limit));
            collect(statement);
        }
        std::reverse(hits.begin(), hits.end());
        return hits;
    }
    const bool use_fts = utf8_codepoints(text) >= 3;
    if (use_fts) {
        std::string sql =
            "SELECT session_id, seq, ts, channel, kind, title, "
            "snippet, score FROM ("
            "SELECT e.session_id AS session_id, e.seq AS seq, "
            "e.ts AS ts, e.channel AS channel, e.kind AS kind, "
            "e.title AS title, "
            "snippet(events_fts, 1, '[', ']', '…', 12) AS snippet, "
            "bm25(events_fts) AS score "
            "FROM events_fts JOIN events e "
            "ON e.id = events_fts.rowid "
            "WHERE events_fts MATCH ?";
        if (scoped) {
            sql += " AND e.session_id = ?";
        }
        sql += time_clause;
        sql += " UNION ALL SELECT e.session_id, e.seq, e.ts, "
               "e.channel, e.kind, e.title, "
               "snippet(archived_events_fts, 1, '[', ']', '…', 12), "
               "bm25(archived_events_fts) "
               "FROM archived_events_fts JOIN archived_events e "
               "ON e.id = archived_events_fts.rowid "
               "WHERE archived_events_fts MATCH ?";
        if (scoped) {
            sql += " AND e.session_id = ?";
        }
        sql += time_clause;
        sql += ")" + filter_sql +
               " ORDER BY score, ts DESC, seq DESC LIMIT ?";
        Statement statement(db_, sql.c_str());
        if (statement) {
            const std::string match = "\"" + escape_fts(text) + "\"";
            statement.bind_text(1, match);
            int bind = 2;
            if (scoped) {
                statement.bind_text(bind++, *session_id);
            }
            bind_time(statement, bind);
            statement.bind_text(bind++, match);
            if (scoped) {
                statement.bind_text(bind++, *session_id);
            }
            bind_time(statement, bind);
            bind_filters(statement, bind);
            statement.bind_int64(bind, static_cast<std::int64_t>(limit));
            collect(statement);
        }
    }
    if (hits.empty()) {
        std::string sql =
            "SELECT session_id, seq, ts, channel, kind, title, "
            "snippet, 0.0 FROM ("
            "SELECT session_id, seq, ts, channel, kind, title, "
            "substr(text, 1, 240) AS snippet FROM events "
            "WHERE (title LIKE ? ESCAPE '\\' OR text LIKE ? ESCAPE '\\')";
        if (scoped) {
            sql += " AND session_id = ?";
        }
        if (has_since) {
            sql += " AND ts >= ?";
        }
        if (has_until) {
            sql += " AND ts <= ?";
        }
        sql += " UNION ALL SELECT session_id, seq, ts, channel, "
               "kind, title, substr(text, 1, 240) "
               "FROM archived_events "
               "WHERE (title LIKE ? ESCAPE '\\' OR "
               "text LIKE ? ESCAPE '\\')";
        if (scoped) {
            sql += " AND session_id = ?";
        }
        if (has_since) {
            sql += " AND ts >= ?";
        }
        if (has_until) {
            sql += " AND ts <= ?";
        }
        sql += ")" + filter_sql +
               " ORDER BY ts DESC, seq DESC LIMIT ?";
        Statement statement(db_, sql.c_str());
        if (statement) {
            const std::string pattern = "%" + escape_like(text) + "%";
            statement.bind_text(1, pattern);
            statement.bind_text(2, pattern);
            int bind = 3;
            if (scoped) {
                statement.bind_text(bind++, *session_id);
            }
            if (has_since) {
                statement.bind_int64(bind++, since_ms);
            }
            if (has_until) {
                statement.bind_int64(bind++, until_ms);
            }
            statement.bind_text(bind++, pattern);
            statement.bind_text(bind++, pattern);
            if (scoped) {
                statement.bind_text(bind++, *session_id);
            }
            if (has_since) {
                statement.bind_int64(bind++, since_ms);
            }
            if (has_until) {
                statement.bind_int64(bind++, until_ms);
            }
            bind_filters(statement, bind);
            statement.bind_int64(bind, static_cast<std::int64_t>(limit));
            collect(statement);
        }
    }
    return hits;
}

std::vector<Entry> SessionStore::read_entries(
    std::string_view session_id, std::uint64_t after_seq,
    std::size_t limit) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    std::vector<Entry> entries;
    if (db_ == nullptr || session_id.empty()) {
        return entries;
    }
    // Agent::session_read() enforces the 1..200 tool budget; the RPC
    // server and the remote-session mirror may request much larger
    // windows (up to 10000) in paginated chunks.
    limit = std::clamp<std::size_t>(limit == 0 ? 50 : limit, 1, 10000);
    Statement statement(
        db_,
        "SELECT seq, ts, channel, kind, title, text, artifact_id "
        "FROM ("
        "SELECT seq, ts, channel, kind, title, text, artifact_id "
        "FROM events WHERE session_id = ? AND seq > ? "
        "UNION ALL "
        "SELECT seq, ts, channel, kind, title, text, artifact_id "
        "FROM archived_events WHERE session_id = ? AND seq > ?"
        ") "
        "ORDER BY seq LIMIT ?");
    if (!statement) {
        return entries;
    }
    statement.bind_text(1, session_id);
    statement.bind_int64(2, static_cast<std::int64_t>(after_seq));
    statement.bind_text(3, session_id);
    statement.bind_int64(4, static_cast<std::int64_t>(after_seq));
    statement.bind_int64(5, static_cast<std::int64_t>(limit));
    while (statement.step_row()) {
        Entry entry;
        entry.id = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 0));
        entry.timestamp = sqlite3_column_int64(statement.get(), 1);
        entry.channel =
            parse_channel(column_text(statement.get(), 2));
        entry.kind = parse_kind(column_text(statement.get(), 3));
        entry.title = column_text(statement.get(), 4);
        entry.text = column_text(statement.get(), 5);
        entry.artifact_id = column_text(statement.get(), 6);
        entries.push_back(std::move(entry));
    }
    return entries;
}

std::expected<std::vector<Entry>, std::string>
SessionStore::read_entries_with_artifacts(
    std::string_view session_id) const {
    std::vector<Entry> all;
    std::uint64_t after_seq = 0;
    for (;;) {
        const std::vector<Entry> batch =
            read_entries(session_id, after_seq, 200);
        if (batch.empty()) {
            break;
        }
        for (const Entry &entry : batch) {
            Entry expanded = entry;
            if (!entry.artifact_id.empty()) {
                const auto full = read_artifact(
                    entry.artifact_id, 0, 16u * 1024u * 1024u);
                if (full) {
                    expanded.text = *full;
                }
            }
            all.push_back(std::move(expanded));
            after_seq = std::max(after_seq, entry.id);
        }
        if (batch.size() < 200) {
            break;
        }
    }
    return all;
}

std::expected<std::string, std::string>
SessionStore::export_jsonl(std::string_view session_id) const {
    if (db_ == nullptr || session_id.empty()) {
        return std::unexpected("会话数据库未打开或会话 id 为空");
    }
    Statement session(
        db_,
        "SELECT title, created_at, updated_at, parent_id "
        "FROM sessions WHERE id = ?");
    if (!session) {
        return std::unexpected("不能读取会话元数据");
    }
    session.bind_text(1, session_id);
    if (!session.step_row()) {
        return std::unexpected("会话不存在");
    }
    const std::string title = column_text(session.get(), 0);
    const std::int64_t created_at =
        sqlite3_column_int64(session.get(), 1);
    const std::int64_t updated_at =
        sqlite3_column_int64(session.get(), 2);
    const std::string parent_id = column_text(session.get(), 3);
    auto entries = read_entries_with_artifacts(session_id);
    if (!entries) {
        return std::unexpected(entries.error());
    }
    const auto dump = [](const nlohmann::json &value) {
        return value.dump(-1, ' ', false,
                          nlohmann::json::error_handler_t::replace);
    };
    std::string output;
    output += dump({
        {"type", "session"},
        {"format", "libliui-jing-session"},
        {"version", 1},
        {"id", std::string(session_id)},
        {"title", title},
        {"parent_id", parent_id},
        {"created_at", created_at},
        {"updated_at", updated_at},
    });
    output += '\n';
    for (const Entry &entry : *entries) {
        output += dump({
            {"type", "entry"},
            {"seq", entry.id},
            {"timestamp", entry.timestamp},
            {"channel", channel_name(entry.channel)},
            {"kind", kind_name(entry.kind)},
            {"title", entry.title},
            {"text", entry.text},
        });
        output += '\n';
    }
    return output;
}

std::expected<std::string, std::string>
SessionStore::export_html(std::string_view session_id) const {
    if (db_ == nullptr || session_id.empty()) {
        return std::unexpected("会话数据库未打开或会话 id 为空");
    }
    Statement session(
        db_,
        "SELECT title, created_at, updated_at, parent_id "
        "FROM sessions WHERE id = ?");
    if (!session) {
        return std::unexpected("不能读取会话元数据");
    }
    session.bind_text(1, session_id);
    if (!session.step_row()) {
        return std::unexpected("会话不存在");
    }
    const std::string title = column_text(session.get(), 0);
    const std::int64_t created_at =
        sqlite3_column_int64(session.get(), 1);
    const std::int64_t updated_at =
        sqlite3_column_int64(session.get(), 2);
    const std::string parent_id = column_text(session.get(), 3);
    auto entries = read_entries_with_artifacts(session_id);
    if (!entries) {
        return std::unexpected(entries.error());
    }
    std::string html;
    html.reserve(8192);
    html += "<!doctype html>\n<html lang=\"zh-CN\">\n<head>\n"
            "<meta charset=\"utf-8\">\n"
            "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
            "<title>";
    html += escape_html(title.empty() ? "景会话" : title);
    html += "</title>\n<style>"
            "body{max-width:920px;margin:40px auto;padding:0 20px;"
            "font-family:system-ui,sans-serif;line-height:1.55;color:#222}"
            "h1{font-size:1.5rem;margin-bottom:4px}"
            ".meta{color:#777;font-size:.9rem;word-break:break-all}"
            "section{border-top:1px solid #ddd;padding:14px 0}"
            "section h2{font-size:.95rem;margin:0 0 8px;color:#666}"
            "pre{white-space:pre-wrap;overflow-wrap:anywhere;"
            "font:inherit;margin:0}"
            ".system{color:#666}.error{color:#b00020}"
            "</style>\n</head>\n<body>\n<h1>";
    html += escape_html(title.empty() ? "景会话" : title);
    html += "</h1>\n<p class=\"meta\">id: ";
    html += escape_html(session_id);
    if (!parent_id.empty()) {
        html += " · parent: ";
        html += escape_html(parent_id);
    }
    html += " · created: ";
    html += std::to_string(created_at);
    html += " · updated: ";
    html += std::to_string(updated_at);
    html += "</p>\n";
    for (const Entry &entry : *entries) {
        html += "<section class=\"";
        html += channel_name(entry.channel);
        if (entry.kind == Entry::Kind::error) {
            html += " error";
        }
        html += "\">\n<h2>";
        html += escape_html(entry.title);
        html += " <small>";
        html += escape_html(kind_name(entry.kind));
        html += " · #";
        html += std::to_string(entry.id);
        html += "</small></h2>\n<pre>";
        html += escape_html(entry.text);
        html += "</pre>\n</section>\n";
    }
    html += "</body>\n</html>\n";
    return html;
}

bool SessionStore::has_older_entries() const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty() || entries_.empty()) {
        return false;
    }
    Statement statement(
        db_,
        "SELECT 1 FROM events WHERE session_id = ? AND seq < ? LIMIT 1");
    if (!statement) {
        return false;
    }
    statement.bind_text(1, current_id_);
    statement.bind_int64(
        2, static_cast<std::int64_t>(entries_.front().id));
    return statement.step_row();
}

std::size_t SessionStore::load_previous_entries(std::size_t limit) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || current_id_.empty() || entries_.empty()) {
        return 0;
    }
    limit = std::clamp<std::size_t>(limit == 0 ? 500 : limit, 1, 2000);
    const std::uint64_t before = entries_.front().id;
    std::vector<Entry> older;
    Statement statement(
        db_,
        "SELECT seq, ts, channel, kind, title, text, artifact_id "
        "FROM events WHERE session_id = ? AND seq < ? "
        "ORDER BY seq DESC LIMIT ?");
    if (!statement) {
        return 0;
    }
    statement.bind_text(1, current_id_);
    statement.bind_int64(2, static_cast<std::int64_t>(before));
    statement.bind_int64(3, static_cast<std::int64_t>(limit));
    while (statement.step_row()) {
        Entry entry;
        entry.id = static_cast<std::uint64_t>(
            sqlite3_column_int64(statement.get(), 0));
        entry.timestamp = sqlite3_column_int64(statement.get(), 1);
        entry.channel =
            parse_channel(column_text(statement.get(), 2));
        entry.kind = parse_kind(column_text(statement.get(), 3));
        entry.title = column_text(statement.get(), 4);
        entry.text = column_text(statement.get(), 5);
        entry.artifact_id = column_text(statement.get(), 6);
        older.push_back(std::move(entry));
    }
    if (older.empty()) {
        return 0;
    }
    std::reverse(older.begin(), older.end());
    entries_.insert(entries_.begin(), older.begin(), older.end());
    entries_snapshot_.reset();
    return older.size();
}

bool SessionStore::migrate_legacy() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    Statement count_statement(db_, "SELECT COUNT(*) FROM sessions");
    if (!count_statement || !count_statement.step_row()) {
        return false;
    }
    if (sqlite3_column_int64(count_statement.get(), 0) != 0) {
        return true;
    }
    std::error_code error;
    if (!std::filesystem::is_directory(sessions_dir_, error)) {
        return true;
    }
    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
        return false;
    }
    bool ok = true;
    for (const auto &entry :
         std::filesystem::directory_iterator(sessions_dir_, error)) {
        if (error || !ok) {
            break;
        }
        const std::string name = entry.path().filename().string();
        if (!name.ends_with(".meta.json")) {
            continue;
        }
        try {
            const nlohmann::json meta =
                nlohmann::json::parse(read_file(entry.path()));
            const std::string id = view_string(meta, "id");
            if (id.empty()) {
                continue;
            }
            const std::string title =
                view_string(meta, "title").empty()
                    ? "新对话"
                    : view_string(meta, "title");
            const std::int64_t created =
                meta.value("created_at", std::int64_t{0});
            const std::int64_t updated =
                meta.value("updated_at", created);
            std::vector<Entry> entries;
            std::ifstream file(
                sessions_dir_ / (id + ".jsonl"), std::ios::binary);
            std::string line;
            while (std::getline(file, line)) {
                if (line.empty()) {
                    continue;
                }
                try {
                    const nlohmann::json value =
                        nlohmann::json::parse(line);
                    Entry item;
                    item.channel =
                        parse_channel(view_string(value, "channel"));
                    item.kind =
                        parse_kind(view_string(value, "kind"));
                    item.id = value.value(
                        "id", std::uint64_t{entries.size() + 1});
                    item.timestamp = value.value(
                        "timestamp", updated);
                    item.title = view_string(value, "title");
                    item.text = view_string(value, "text");
                    entries.push_back(std::move(item));
                } catch (...) {
                    continue;
                }
            }
            Statement insert_session(
                db_,
                "INSERT INTO sessions(id, title, created_at, updated_at, "
                "entry_count) VALUES(?, ?, ?, ?, ?)");
            if (!insert_session) {
                ok = false;
                break;
            }
            insert_session.bind_text(1, id);
            insert_session.bind_text(2, title);
            insert_session.bind_int64(3, created);
            insert_session.bind_int64(4, updated);
            insert_session.bind_int64(
                5, static_cast<std::int64_t>(entries.size()));
            if (!insert_session.step_done()) {
                ok = false;
                break;
            }
            for (const Entry &item : entries) {
                Statement insert(
                    db_,
                    "INSERT INTO events(session_id, seq, ts, channel, kind, "
                    "title, text) VALUES(?, ?, ?, ?, ?, ?, ?)");
                if (!insert) {
                    ok = false;
                    break;
                }
                insert.bind_text(1, id);
                insert.bind_int64(2, static_cast<std::int64_t>(item.id));
                insert.bind_int64(3, item.timestamp);
                insert.bind_text(4, channel_name(item.channel));
                insert.bind_text(5, kind_name(item.kind));
                insert.bind_text(6, item.title);
                insert.bind_text(7, item.text);
                if (!insert.step_done()) {
                    ok = false;
                    break;
                }
                Statement fts(
                    db_,
                    "INSERT INTO events_fts(rowid, title, text) VALUES(?, ?, ?)");
                if (!fts) {
                    ok = false;
                    break;
                }
                fts.bind_int64(1, sqlite3_last_insert_rowid(db_));
                fts.bind_text(2, item.title);
                fts.bind_text(3, item.text);
                if (!fts.step_done()) {
                    ok = false;
                    break;
                }
            }
            if (!ok) {
                break;
            }
            const std::string history_text =
                read_file(sessions_dir_ / (id + ".agent.json"));
            if (!history_text.empty()) {
                try {
                    const nlohmann::json history =
                        nlohmann::json::parse(history_text);
                    if (history.is_array()) {
                        Statement insert_state(
                            db_,
                            "INSERT INTO session_state(session_id, history) "
                            "VALUES(?, ?)");
                        if (!insert_state) {
                            ok = false;
                            break;
                        }
                        insert_state.bind_text(1, id);
                        insert_state.bind_text(2, history.dump());
                        if (!insert_state.step_done()) {
                            ok = false;
                            break;
                        }
                    }
                } catch (...) {
                }
            }
        } catch (...) {
            continue;
        }
    }
    if (!ok) {
        exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (!exec_sql(db_, "COMMIT;")) {
        exec_sql(db_, "ROLLBACK;");
        return false;
    }
    return true;
}

} // namespace jing
