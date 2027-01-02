#include "session_store.hpp"
#include "core/log.hpp"
#include <unordered_map>
#include <unordered_set>
#include "message_invariants.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <future>
#include <thread>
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
#include <set>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <unistd.h>
#include <sys/stat.h>

#include <sqlite3.h>
#include "core/log.hpp"
#include <sys/random.h>
#include <zlib.h>
#include <zstd.h>

namespace jing {
namespace {

std::atomic<std::uint64_t> session_counter{0};
constexpr std::size_t inline_text_limit = 32u * 1024u;
constexpr std::size_t artifact_preview_bytes = 2048u;
constexpr std::uint64_t default_database_limit_bytes =
    1024ull * 1024ull * 1024ull;
constexpr std::uint64_t default_artifact_limit_bytes =
    512ull * 1024ull * 1024ull;
constexpr int session_schema_version = 5;
constexpr int archive_schema_version = 4;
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

struct StmtCache {
    std::unordered_map<std::string, std::vector<sqlite3_stmt *>> free_by_sql;
    std::size_t total_free = 0;
};

constexpr char kStmtCacheClientDataKey[] = "jing_stmt_cache_v1";
constexpr std::size_t kMaxCachedStatements = 512;

void clear_stmt_cache(sqlite3 *db, StmtCache *cache) {
    if (cache == nullptr) {
        return;
    }
    for (auto &entry : cache->free_by_sql) {
        for (sqlite3_stmt *stmt : entry.second) {
            if (stmt != nullptr) {
                sqlite3_finalize(stmt);
            }
        }
    }
    cache->free_by_sql.clear();
    cache->total_free = 0;
    if (db != nullptr) {
        sqlite3_set_clientdata(db, kStmtCacheClientDataKey, nullptr, nullptr);
    }
}

void close_session_db(sqlite3 *&db) {
    if (db == nullptr) {
        return;
    }
    auto *cache = static_cast<StmtCache *>(
        sqlite3_get_clientdata(db, kStmtCacheClientDataKey));
    clear_stmt_cache(db, cache);
    sqlite3_close(db);
    db = nullptr;
}

void attach_stmt_cache(sqlite3 *db, const std::shared_ptr<void> &holder) {
    if (db != nullptr && holder) {
        sqlite3_set_clientdata(db, kStmtCacheClientDataKey, holder.get(),
                              nullptr);
    }
}

class Statement {
public:
    Statement(sqlite3 *db, const char *sql)
        : db_(db), sql_(sql != nullptr ? sql : "") {
        if (db_ == nullptr || sql == nullptr) {
            return;
        }
        cache_ = static_cast<StmtCache *>(
            sqlite3_get_clientdata(db_, kStmtCacheClientDataKey));
        if (cache_ != nullptr) {
            auto it = cache_->free_by_sql.find(sql_);
            if (it != cache_->free_by_sql.end() && !it->second.empty()) {
                statement_ = it->second.back();
                it->second.pop_back();
                cache_->total_free--;
                (void)sqlite3_reset(statement_);
                return;
            }
        }
        if (sqlite3_prepare_v2(db_, sql, -1, &statement_, nullptr) !=
            SQLITE_OK) {
            statement_ = nullptr;
        }
    }
    Statement(const Statement &) = delete;
    Statement &operator=(const Statement &) = delete;
    ~Statement() {
        if (statement_ != nullptr) {
            if (cache_ != nullptr && cache_->total_free < kMaxCachedStatements &&
                sqlite3_stmt_busy(statement_) == 0) {
                (void)sqlite3_reset(statement_);
                (void)sqlite3_clear_bindings(statement_);
                cache_->free_by_sql[sql_].push_back(statement_);
                cache_->total_free++;
            } else {
                // sqlite3_reset also releases any partially stepped cursor
                // before finalize so no read lock leaks into a COMMIT.
                (void)sqlite3_reset(statement_);
                sqlite3_finalize(statement_);
            }
            statement_ = nullptr;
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
    StmtCache *cache_ = nullptr;
    std::string sql_;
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

bool read_history_version_only(sqlite3 *db, const std::string &session_id,
                               std::int64_t &out_version);
bool read_session_state_row(sqlite3 *db, const std::string &session_id,
                            nlohmann::json &out_history,
                            std::int64_t &out_version);


std::string compress_history(std::string_view json) {
    if (json.empty() || json.size() > history_uncompressed_limit) {
        return {};
    }
    // DB-05：thread_local 复用 ZSTD_CCtx，避免每次大历史压缩重复分配上下文与工作区。
    // R12 LSan 修复：必须 RAII 包装，否则线程退出时 thread_local 裸指针销毁但不调 ZSTD_freeCCtx，
    // 短生命周期回合 worker 每压缩一次历史就泄漏一套 zstd 上下文（LSan 实测 + 1h soak RSS 持续上涨根因）。
    struct CctxHolder {
        ZSTD_CCtx *p = ZSTD_createCCtx();
        ~CctxHolder() { if (p) ZSTD_freeCCtx(p); }
    };
    static thread_local CctxHolder cctx_holder;
    ZSTD_CCtx *cctx = cctx_holder.p;
    if (cctx == nullptr) {
        return {};
    }
    ZSTD_CCtx_reset(cctx, ZSTD_reset_session_only);
    // R5 吞吐优先：历史快照 level 1 相比 level 3 压缩更快且体积差异极小
    ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, 1);
    const std::size_t bound = ZSTD_compressBound(json.size());
    std::string out(history_magic_zstd.size() + bound, '\0');
    out.replace(0, history_magic_zstd.size(), history_magic_zstd);
    const std::size_t written = ZSTD_compress2(
        cctx, out.data() + history_magic_zstd.size(), bound, json.data(),
        json.size());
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
        struct DctxHolder {
            ZSTD_DCtx *p = ZSTD_createDCtx();
            ~DctxHolder() { if (p) ZSTD_freeDCtx(p); }
        };
        static thread_local DctxHolder dctx_holder;
        ZSTD_DCtx *dctx = dctx_holder.p;
        if (dctx == nullptr) {
            return std::nullopt;
        }
        ZSTD_DCtx_reset(dctx, ZSTD_reset_session_only);
        std::string out(static_cast<std::size_t>(size), '\0');
        const std::size_t got = ZSTD_decompressDCtx(
            dctx, out.data(), out.size(), source, source_size);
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

std::string make_msg_uuid32() {
    std::array<unsigned char, 16> b{};
    std::size_t off = 0;
    while (off < b.size()) {
        const ssize_t n = ::getrandom(b.data() + off, b.size() - off, 0);
        if (n > 0) { off += static_cast<std::size_t>(n); continue; }
        if (n < 0 && errno == EINTR) continue;
        break;
    }
    static constexpr char d[] = "0123456789abcdef";
    std::string out;
    out.reserve(32);
    for (unsigned char c : b) { out.push_back(d[c >> 4]); out.push_back(d[c & 15]); }
    return out;
}

std::uint64_t hash_single_message(const nlohmann::json &m) {
    const std::string s = m.dump();
    std::uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    return h;
}

std::vector<std::uint64_t> hash_history_messages(const nlohmann::json &arr) {
    std::vector<std::uint64_t> out;
    if (arr.is_array()) {
        out.reserve(arr.size());
        for (const auto &m : arr) out.push_back(hash_single_message(m));
    }
    return out;
}

bool read_history_from_messages(sqlite3 *db, const std::string &sid,
                                const char *state_tbl, const char *msg_tbl, const char *snap_tbl,
                                nlohmann::json &out, std::int64_t &out_ver, bool do_repair) {
    out = nlohmann::json::array();
    out_ver = 0;
    std::string base_snap;
    {
        Statement st(db, ("SELECT history_version, base_snapshot_id FROM " + std::string(state_tbl) + " WHERE session_id = ?").c_str());
        if (!st) return false;
        st.bind_text(1, sid);
        if (st.step_row()) {
            out_ver = sqlite3_column_int64(st.get(), 0);
            base_snap = column_text(st.get(), 1);
        }
    }
    std::int64_t after_seq = 0;
    if (!base_snap.empty()) {
        Statement sn(db, ("SELECT msg_seq, base_history FROM " + std::string(snap_tbl) + " WHERE snapshot_id = ? AND session_id = ?").c_str());
        if (!sn) return false;
        sn.bind_text(1, base_snap);
        sn.bind_text(2, sid);
        if (sn.step_row()) {
            after_seq = sqlite3_column_int64(sn.get(), 0);
            const auto txt = decompress_history(history_blob(sn.get(), 1));
            if (txt) {
                try {
                    auto parsed = nlohmann::json::parse(*txt);
                    if (parsed.is_array()) out = std::move(parsed);
                } catch (...) {}
            }
        }
    }
    {
        Statement q(db, ("SELECT content_json FROM " + std::string(msg_tbl) + " WHERE session_id = ? AND msg_seq > ? AND is_barrier = 0 ORDER BY msg_seq ASC").c_str());
        if (!q) return false;
        q.bind_text(1, sid);
        q.bind_int64(2, after_seq);
        while (q.step_row()) {
            try {
                nlohmann::json m = nlohmann::json::parse(column_text(q.get(), 0));
                if (m.is_object()) out.push_back(std::move(m));
            } catch (...) {}
        }
    }
    if (do_repair && out.is_array()) repair_tool_pairing(out);
    return true;
}

void collect_artifact_ids_walk(const nlohmann::json &node, std::vector<std::string> &out, int depth) {
    if (depth > 4) return;
    if (node.is_object()) {
        for (auto it = node.begin(); it != node.end(); ++it) {
            if (it.key() == "artifact_id" && it.value().is_string()) {
                out.push_back(it.value().get<std::string>());
            } else if (it.key() == "artifact" && it.value().is_object()) {
                if (it.value().contains("id") && it.value()["id"].is_string()) {
                    out.push_back(it.value()["id"].get<std::string>());
                }
            }
            collect_artifact_ids_walk(it.value(), out, depth + 1);
        }
    } else if (node.is_array()) {
        for (const auto &v : node) collect_artifact_ids_walk(v, out, depth + 1);
    } else if (node.is_string()) {
        const std::string s = node.get<std::string>();
        if (s.size() > 2 && s.size() <= 262144 && s.find("artifact_id") != std::string::npos) {
            const std::size_t fs = s.find_first_not_of(" \t\r\n");
            if (fs != std::string::npos && (s[fs] == '{' || s[fs] == '[')) {
                try { collect_artifact_ids_walk(nlohmann::json::parse(s), out, depth + 1); } catch (...) {}
            }
        }
        std::size_t pos = 0;
        while ((pos = s.find("artifact_id:", pos)) != std::string::npos) {
            std::size_t p = pos + 12;
            while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) ++p;
            if (p + 32 <= s.size()) {
                const std::string cand = s.substr(p, 32);
                if (cand.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos) out.push_back(cand);
            }
            pos += 12;
        }
    }
}

void register_artifact_refs_tx(sqlite3 *db, const std::string &sid, const char *ref_kind,
                               const std::string &item_key, const nlohmann::json &node) {
    std::vector<std::string> ids;
    collect_artifact_ids_walk(node, ids, 0);
    if (ids.empty()) return;
    std::vector<std::string> uniq;
    for (const auto &id : ids) {
        if (id.empty() || id.size() > 128) continue;
        if (std::find(uniq.begin(), uniq.end(), id) == uniq.end()) uniq.push_back(id);
    }
    for (const auto &id : uniq) {
        {
            Statement ex(db, "SELECT 1 FROM artifacts WHERE id = ? LIMIT 1");
            if (!ex) continue;
            ex.bind_text(1, id);
            if (!ex.step_row()) continue;
        }
        Statement ins(db, "INSERT OR IGNORE INTO artifact_refs(artifact_id, ref_kind, session_id, item_key, created_at) VALUES(?,?,?,?,?)");
        if (!ins) continue;
        ins.bind_text(1, id); ins.bind_text(2, ref_kind); ins.bind_text(3, sid);
        ins.bind_text(4, item_key); ins.bind_int64(5, now_ms());
        (void)ins.step_done();
    }
}

bool read_session_state_row(sqlite3 *db, const std::string &session_id,
                            nlohmann::json &out_history,
                            std::int64_t &out_version) {
    return read_history_from_messages(db, session_id, "session_state", "session_messages",
                                      "history_snapshots", out_history, out_version, true);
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
    std::filesystem::create_directories(store.root_, error);
    if (error) {
        return std::unexpected("不能创建会话目录: " + error.message());
    }
    const std::string database_path =
        (store.root_ / "jing.sqlite3").string();
    // R9 ⑥ 跨进程单写者硬约束：在任何 sqlite3_open_v2 / 版本删库重建之前先拿固定写者锁。
    {
        bool flock_ok = false;
        auto fl = std::make_shared<jing::detail::FlockGuard>(
            store.root_ / "jing-writer.lock", 0, &flock_ok);
        if (!flock_ok || !*fl) {
            return std::unexpected(
                "single writer lock held: state directory is already opened by another writer process: " +
                store.root_.string());
        }
        store.writer_flock_ = std::move(fl);
    }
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
    store.stmt_cache_ = std::make_shared<StmtCache>();
    attach_stmt_cache(store.db_, store.stmt_cache_);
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
        close_session_db(store.db_);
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
        std::error_code blob_clean_ec;
        std::filesystem::remove_all(store.root_ / "blobs", blob_clean_ec);
        std::filesystem::remove_all(store.root_ / "archive" / "blobs", blob_clean_ec);
        // 主库丢弃重建时同步清理归档库文件，避免主库 archived_sessions 清空后
        // 旧归档库残留行/旧主键成为孤儿并导致后续归档撞 UNIQUE 永久失败。
        {
            const std::string archive_db =
                (store.root_ / "archive" / "jing-archive.sqlite3").string();
            for (const char *suffix : {"", "-wal", "-shm", "-journal"}) {
                std::error_code archive_rm_error;
                std::filesystem::remove(archive_db + suffix, archive_rm_error);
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
        attach_stmt_cache(store.db_, store.stmt_cache_);
        sqlite3_busy_timeout(store.db_, 5000);
        if (!exec_sql(store.db_, "PRAGMA journal_mode=WAL;", &sql_error) ||
            !exec_sql(store.db_, "PRAGMA synchronous=NORMAL;", &sql_error) ||
            !exec_sql(store.db_, "PRAGMA foreign_keys=ON;", &sql_error)) {
            return std::unexpected("会话数据库重置失败: " + sql_error);
        }
    }
    if (!exec_sql(store.db_, "PRAGMA auto_vacuum = INCREMENTAL;", &sql_error) ||
        !exec_sql(store.db_, "PRAGMA journal_mode=WAL;", &sql_error) ||
        !exec_sql(store.db_, "PRAGMA synchronous=NORMAL;", &sql_error) ||
        !exec_sql(store.db_, "PRAGMA foreign_keys=ON;", &sql_error) ||
        !exec_sql(store.db_, "PRAGMA wal_autocheckpoint = 1000;", &sql_error) ||
        !exec_sql(store.db_, sqlite_cache_pragma, &sql_error) ||
        !exec_sql(store.db_, sqlite_mmap_pragma, &sql_error) ||
        !store.ensure_schema() || !store.ensure_archive() ||
        !store.reconcile_archive_state() ||
        !store.maybe_optimize_search_index() ||
        !exec_sql(store.db_,
                  (std::string("PRAGMA user_version = ") +
                   std::to_string(session_schema_version) + ";").c_str(),
                  &sql_error)) {
        return std::unexpected("会话数据库初始化失败: " +
                               (sql_error.empty() ? "schema/migration error"
                                                  : sql_error));
    }
    store.reload_sessions();
    return store;
}

SessionStore::SessionStore(SessionStore &&other) noexcept
    : root_(std::move(other.root_)),
      mutex_(std::move(other.mutex_)),
      db_(std::exchange(other.db_, nullptr)),
      stmt_cache_(std::move(other.stmt_cache_)),
      summaries_(std::move(other.summaries_)),
      entries_(std::move(other.entries_)),
      summaries_snapshot_(
          std::move(other.summaries_snapshot_)),
      entries_snapshot_(std::move(other.entries_snapshot_)),
      history_(std::move(other.history_)),
      history_versions_(std::move(other.history_versions_)),
      writer_flock_(std::move(other.writer_flock_)),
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
        close_session_db(db_);
        writer_flock_.reset();
        root_ = std::move(other.root_);
        mutex_ = std::move(other.mutex_);
        db_ = std::exchange(other.db_, nullptr);
        stmt_cache_ = std::move(other.stmt_cache_);
        summaries_ = std::move(other.summaries_);
        entries_ = std::move(other.entries_);
        summaries_snapshot_ =
            std::move(other.summaries_snapshot_);
        entries_snapshot_ =
            std::move(other.entries_snapshot_);
        history_ = std::move(other.history_);
        history_versions_ = std::move(other.history_versions_);
        writer_flock_ = std::move(other.writer_flock_);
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
    close_session_db(db_);
    writer_flock_.reset();
}

bool SessionStore::export_consistent_databases(
    const std::filesystem::path &main_dst,
    const std::filesystem::path &archive_dst, std::string &error,
    const std::function<bool(std::string &)> &clone_blobs_in_lock) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr) { error = "数据库未打开"; return false; }
    std::lock_guard<std::mutex> move_lock(jing::detail::blob_move_mutex());
    auto backup_one = [&](const char *src_schema, const std::filesystem::path &dst) -> bool {
        std::error_code ec;
        std::filesystem::remove(dst, ec);
        sqlite3 *out_db = nullptr;
        if (sqlite3_open_v2(dst.string().c_str(), &out_db,
                            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX,
                            nullptr) != SQLITE_OK) {
            error = out_db != nullptr ? sqlite3_errmsg(out_db) : "open backup dest failed";
            if (out_db) sqlite3_close(out_db);
            return false;
        }
        sqlite3_backup *bk = sqlite3_backup_init(out_db, "main", db_, src_schema);
        bool ok = bk != nullptr;
        while (ok) {
            const int step = sqlite3_backup_step(bk, -1);
            if (step == SQLITE_DONE) break;
            if (step == SQLITE_BUSY || step == SQLITE_LOCKED) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                continue;
            }
            ok = false; break;
        }
        if (bk) sqlite3_backup_finish(bk);
        sqlite3_close(out_db);
        if (!ok) error = std::string("sqlite backup failed for ") + src_schema;
        return ok;
    };
    if (!backup_one("main", main_dst)) return false;
    {
        Statement chk(db_, "PRAGMA database_list;");
        bool has_archive = false;
        while (chk && chk.step_row()) {
            if (column_text(chk.get(), 1) == "archive") { has_archive = true; break; }
        }
        if (has_archive && std::filesystem::exists(root_ / "archive" / "jing-archive.sqlite3")) {
            if (!backup_one("archive", archive_dst)) return false;
        }
    }
    if (clone_blobs_in_lock && !clone_blobs_in_lock(error)) return false;
    return true;
}

namespace {

struct StorageWorkItem {
    std::string key;
    std::function<void()> fn;
};

} // namespace

struct StorageActor::Impl {
    std::mutex m;
    std::condition_variable cv;
    std::thread worker;
    bool started = false;
    bool stopping = false;
    std::deque<StorageWorkItem> queue;
    std::unordered_set<std::string> pending_keys;

    void loop() {
        for (;;) {
            std::vector<StorageWorkItem> batch;
            {
                std::unique_lock<std::mutex> lock(m);
                cv.wait(lock, [&] { return stopping || !queue.empty(); });
                if (queue.empty() && stopping) {
                    return;
                }
                // 每次批量领取至多 16 个任务在锁外执行
                const std::size_t n =
                    std::min<std::size_t>(queue.size(), 16);
                batch.reserve(n);
                for (std::size_t i = 0; i < n; ++i) {
                    batch.push_back(std::move(queue.front()));
                    queue.pop_front();
                }
                for (const auto &item : batch) {
                    pending_keys.erase(item.key);
                }
            }
            for (auto &item : batch) {
                try {
                    if (item.fn) {
                        item.fn();
                    }
                } catch (...) {
                    // 后台维护任务异常不外抛，保护存储后台线程存活
                }
            }
        }
    }
};

StorageActor::StorageActor() : impl_(std::make_unique<Impl>()) {}

StorageActor::~StorageActor() {
    stop();
}

void StorageActor::start() {
    std::lock_guard<std::mutex> lock(impl_->m);
    if (impl_->started) {
        return;
    }
    impl_->stopping = false;
    impl_->started = true;
    impl_->worker = std::thread([impl = impl_.get()] { impl->loop(); });
}

void StorageActor::stop() {
    if (!impl_) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(impl_->m);
        impl_->stopping = true;
        impl_->cv.notify_all();
    }
    if (impl_->worker.joinable()) {
        impl_->worker.join();
    }
    std::lock_guard<std::mutex> lock(impl_->m);
    impl_->started = false;
    impl_->queue.clear();
    impl_->pending_keys.clear();
}

bool StorageActor::running() const noexcept {
    std::lock_guard<std::mutex> lock(impl_->m);
    return impl_->started && !impl_->stopping;
}

bool StorageActor::post(std::string dedupe_key,
                        std::function<void()> fn) {
    if (!fn) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(impl_->m);
        if (!impl_->started || impl_->stopping) {
            return false;
        }
        if (!dedupe_key.empty() &&
            impl_->pending_keys.count(dedupe_key) > 0) {
            return false;
        }
        if (!dedupe_key.empty()) {
            impl_->pending_keys.insert(dedupe_key);
        }
        impl_->queue.push_back(StorageWorkItem{std::move(dedupe_key), std::move(fn)});
    }
    impl_->cv.notify_one();
    return true;
}

void StorageActor::run_barrier(std::function<void()> fn) {
    auto promise = std::make_shared<std::promise<void>>();
    auto fut = promise->get_future();
    const bool posted = post("", [fn = std::move(fn), promise]() mutable {
        try {
            if (fn) fn();
        } catch (...) {
        }
        promise->set_value();
    });
    if (posted) {
        fut.wait();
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
            preview TEXT NOT NULL DEFAULT '',
            artifact_id TEXT,
            UNIQUE(session_id, seq)
        );
        CREATE INDEX IF NOT EXISTS events_session_seq
            ON events(session_id, seq);
        CREATE INDEX IF NOT EXISTS events_ts ON events(ts DESC, id DESC);
        CREATE INDEX IF NOT EXISTS events_artifact_id
            ON events(artifact_id)
            WHERE artifact_id IS NOT NULL AND artifact_id != '';
        CREATE INDEX IF NOT EXISTS events_kind ON events(kind);
        CREATE TABLE IF NOT EXISTS session_state(
            session_id TEXT PRIMARY KEY REFERENCES sessions(id) ON DELETE CASCADE,
            history TEXT NOT NULL DEFAULT '[]',
            history_version INTEGER NOT NULL DEFAULT 0,
            base_snapshot_id TEXT NOT NULL DEFAULT '',
            head_msg_seq INTEGER NOT NULL DEFAULT 0
        );
        CREATE TABLE IF NOT EXISTS session_messages(
            session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
            msg_seq INTEGER NOT NULL,
            msg_id TEXT NOT NULL,
            role TEXT NOT NULL,
            content_json TEXT NOT NULL,
            is_barrier INTEGER NOT NULL DEFAULT 0,
            barrier_kind TEXT NOT NULL DEFAULT '',
            created_at INTEGER NOT NULL,
            PRIMARY KEY(session_id, msg_seq)
        );
        CREATE INDEX IF NOT EXISTS session_messages_msgid ON session_messages(session_id, msg_id);
        CREATE TABLE IF NOT EXISTS history_snapshots(
            snapshot_id TEXT PRIMARY KEY,
            session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
            msg_seq INTEGER NOT NULL,
            kind TEXT NOT NULL,
            base_history BLOB NOT NULL,
            history_version INTEGER NOT NULL,
            created_at INTEGER NOT NULL
        );
        CREATE INDEX IF NOT EXISTS history_snapshots_sid ON history_snapshots(session_id, msg_seq);
        CREATE TABLE IF NOT EXISTS artifact_refs(
            artifact_id TEXT NOT NULL,
            ref_kind TEXT NOT NULL,
            session_id TEXT NOT NULL DEFAULT '',
            item_key TEXT NOT NULL,
            created_at INTEGER NOT NULL,
            PRIMARY KEY(artifact_id, ref_kind, item_key)
        );
        CREATE INDEX IF NOT EXISTS artifact_refs_aid ON artifact_refs(artifact_id);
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
            content='events',
            content_rowid='id',
            tokenize='trigram'
        );
        CREATE TRIGGER IF NOT EXISTS events_fts_insert
        AFTER INSERT ON events BEGIN
            INSERT INTO events_fts(rowid, title, text)
            VALUES (new.id, new.title, new.text);
        END;
        CREATE TRIGGER IF NOT EXISTS events_fts_delete
        AFTER DELETE ON events BEGIN
            INSERT INTO events_fts(events_fts, rowid, title, text)
            VALUES('delete', old.id, old.title, old.text);
        END;
        CREATE TRIGGER IF NOT EXISTS events_fts_update
        AFTER UPDATE OF title, text ON events
        WHEN old.title IS NOT new.title OR old.text IS NOT new.text BEGIN
            INSERT INTO events_fts(events_fts, rowid, title, text)
            VALUES('delete', old.id, old.title, old.text);
            INSERT INTO events_fts(rowid, title, text)
            VALUES (new.id, new.title, new.text);
        END;
        CREATE VIRTUAL TABLE IF NOT EXISTS operations_fts USING fts5(
            tool,
            command,
            args,
            workspace_root,
            cwd,
            call_id,
            content='operations',
            content_rowid='id',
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
            INSERT INTO operations_fts(
                operations_fts, rowid, tool, command, args,
                workspace_root, cwd, call_id
            ) VALUES (
                'delete', old.id, old.tool, old.command, old.args,
                old.workspace_root, old.cwd, old.call_id
            );
        END;
        CREATE TRIGGER IF NOT EXISTS operations_fts_update
        AFTER UPDATE OF tool, command, args, workspace_root, cwd, call_id
        ON operations
        WHEN old.tool IS NOT new.tool
           OR old.command IS NOT new.command
           OR old.args IS NOT new.args
           OR old.workspace_root IS NOT new.workspace_root
           OR old.cwd IS NOT new.cwd
           OR old.call_id IS NOT new.call_id BEGIN
            INSERT INTO operations_fts(
                operations_fts, rowid, tool, command, args,
                workspace_root, cwd, call_id
            ) VALUES (
                'delete', old.id, old.tool, old.command, old.args,
                old.workspace_root, old.cwd, old.call_id
            );
            INSERT INTO operations_fts(
                rowid, tool, command, args, workspace_root, cwd, call_id
            ) VALUES (
                new.id, new.tool, new.command, new.args,
                new.workspace_root, new.cwd, new.call_id
            );
        END;
        CREATE TABLE IF NOT EXISTS usage_ledger(
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            session_id TEXT NOT NULL,
            created_at INTEGER NOT NULL,
            kind TEXT NOT NULL,
            provider TEXT NOT NULL,
            model TEXT NOT NULL,
            prompt_tokens INTEGER NOT NULL DEFAULT 0,
            completion_tokens INTEGER NOT NULL DEFAULT 0,
            cached_tokens INTEGER NOT NULL DEFAULT 0,
            total_tokens INTEGER NOT NULL DEFAULT 0,
            elapsed_ms INTEGER NOT NULL DEFAULT 0,
            http_status INTEGER NOT NULL DEFAULT 0,
            ok INTEGER NOT NULL DEFAULT 0,
            request_id TEXT NOT NULL DEFAULT '',
            dns_us INTEGER NOT NULL DEFAULT 0,
            tcp_us INTEGER NOT NULL DEFAULT 0,
            tls_us INTEGER NOT NULL DEFAULT 0,
            ttfb_us INTEGER NOT NULL DEFAULT 0,
            total_us INTEGER NOT NULL DEFAULT 0,
            new_connects INTEGER NOT NULL DEFAULT 0
        );
        CREATE INDEX IF NOT EXISTS idx_usage_ledger_session
            ON usage_ledger(session_id, id);
    )SQL";
    if (!exec_sql(db_, schema, &error)) {
        return false;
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
            "INSERT INTO operations_fts(operations_fts) "
            "VALUES('rebuild');",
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
    std::filesystem::create_directories(archive_directory / "blobs",
                                        error);
    const std::filesystem::path archive_file =
        archive_directory / "jing-archive.sqlite3";
    const std::string archive_path = archive_file.string();

    auto remove_archive_files = [&]() {
        for (const char *suffix : {"", "-wal", "-shm", "-journal"}) {
            std::error_code rm_error;
            std::filesystem::remove(archive_path + suffix, rm_error);
        }
    };

    // 归档库独立 user_version 版本管理：版本不符直接删归档库文件重建（零迁移铁律）。
    // 主库删库重建不会自动带动归档库，因此这里独立把关，彻底杜绝旧归档库缺列/残留行。
    if (std::filesystem::exists(archive_file)) {
        sqlite3 *probe = nullptr;
        int uv = -1;
        if (sqlite3_open_v2(archive_path.c_str(), &probe,
                            SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX,
                            nullptr) == SQLITE_OK) {
            sqlite3_stmt *st = nullptr;
            if (sqlite3_prepare_v2(probe, "PRAGMA user_version;", -1, &st,
                                   nullptr) == SQLITE_OK &&
                sqlite3_step(st) == SQLITE_ROW) {
                uv = sqlite3_column_int(st, 0);
            }
            sqlite3_finalize(st);
        }
        if (probe != nullptr) {
            sqlite3_close(probe);
        }
        if (uv != archive_schema_version) {
            { std::error_code b_ec; std::filesystem::remove_all(root_ / "archive" / "blobs", b_ec); }
            remove_archive_files();
        }
    }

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
    (void)exec_sql(raw, "PRAGMA journal_mode=WAL;", nullptr);
    (void)exec_sql(raw, "PRAGMA synchronous=NORMAL;", nullptr);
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
            preview TEXT NOT NULL DEFAULT '',
            artifact_id TEXT,
            UNIQUE(session_id, seq)
        );
        CREATE INDEX IF NOT EXISTS archived_events_session_seq
            ON archived_events(session_id, seq);
        CREATE INDEX IF NOT EXISTS archived_events_ts
            ON archived_events(ts DESC, id DESC);
        CREATE INDEX IF NOT EXISTS archived_events_artifact_id
            ON archived_events(artifact_id)
            WHERE artifact_id IS NOT NULL AND artifact_id != '';
        CREATE VIRTUAL TABLE IF NOT EXISTS archived_events_fts USING fts5(
            title,
            text,
            content='archived_events',
            content_rowid='id',
            tokenize='trigram'
        );
        CREATE TRIGGER IF NOT EXISTS archived_events_fts_insert
        AFTER INSERT ON archived_events BEGIN
            INSERT INTO archived_events_fts(rowid, title, text)
            VALUES (new.id, new.title, new.text);
        END;
        CREATE TRIGGER IF NOT EXISTS archived_events_fts_delete
        AFTER DELETE ON archived_events BEGIN
            INSERT INTO archived_events_fts(archived_events_fts, rowid, title, text)
            VALUES('delete', old.id, old.title, old.text);
        END;
        CREATE TRIGGER IF NOT EXISTS archived_events_fts_update
        AFTER UPDATE OF title, text ON archived_events
        WHEN old.title IS NOT new.title OR old.text IS NOT new.text BEGIN
            INSERT INTO archived_events_fts(archived_events_fts, rowid, title, text)
            VALUES('delete', old.id, old.title, old.text);
            INSERT INTO archived_events_fts(rowid, title, text)
            VALUES (new.id, new.title, new.text);
        END;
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
            content='archived_operations',
            content_rowid='id',
            tokenize='trigram'
        );
        CREATE TRIGGER IF NOT EXISTS archived_operations_fts_insert
        AFTER INSERT ON archived_operations BEGIN
            INSERT INTO archived_operations_fts(
                rowid, tool, command, args, workspace_root, cwd, call_id
            ) VALUES (
                new.id, new.tool, new.command, new.args,
                new.workspace_root, new.cwd, new.call_id
            );
        END;
        CREATE TRIGGER IF NOT EXISTS archived_operations_fts_delete
        AFTER DELETE ON archived_operations BEGIN
            INSERT INTO archived_operations_fts(
                archived_operations_fts, rowid, tool, command, args,
                workspace_root, cwd, call_id
            ) VALUES (
                'delete', old.id, old.tool, old.command, old.args,
                old.workspace_root, old.cwd, old.call_id
            );
        END;
        CREATE TRIGGER IF NOT EXISTS archived_operations_fts_update
        AFTER UPDATE OF tool, command, args, workspace_root, cwd, call_id
        ON archived_operations
        WHEN old.tool IS NOT new.tool
           OR old.command IS NOT new.command
           OR old.args IS NOT new.args
           OR old.workspace_root IS NOT new.workspace_root
           OR old.cwd IS NOT new.cwd
           OR old.call_id IS NOT new.call_id BEGIN
            INSERT INTO archived_operations_fts(
                archived_operations_fts, rowid, tool, command, args,
                workspace_root, cwd, call_id
            ) VALUES (
                'delete', old.id, old.tool, old.command, old.args,
                old.workspace_root, old.cwd, old.call_id
            );
            INSERT INTO archived_operations_fts(
                rowid, tool, command, args, workspace_root, cwd, call_id
            ) VALUES (
                new.id, new.tool, new.command, new.args,
                new.workspace_root, new.cwd, new.call_id
            );
        END;
        CREATE TABLE IF NOT EXISTS archived_session_state(
            session_id TEXT PRIMARY KEY,
            history TEXT NOT NULL DEFAULT '[]',
            history_version INTEGER NOT NULL DEFAULT 1,
            base_snapshot_id TEXT NOT NULL DEFAULT '',
            head_msg_seq INTEGER NOT NULL DEFAULT 0
        );
        CREATE TABLE IF NOT EXISTS archived_session_messages(
            session_id TEXT NOT NULL,
            msg_seq INTEGER NOT NULL,
            msg_id TEXT NOT NULL,
            role TEXT NOT NULL,
            content_json TEXT NOT NULL,
            is_barrier INTEGER NOT NULL DEFAULT 0,
            barrier_kind TEXT NOT NULL DEFAULT '',
            created_at INTEGER NOT NULL,
            PRIMARY KEY(session_id, msg_seq)
        );
        CREATE TABLE IF NOT EXISTS archived_history_snapshots(
            snapshot_id TEXT PRIMARY KEY,
            session_id TEXT NOT NULL,
            msg_seq INTEGER NOT NULL,
            kind TEXT NOT NULL,
            base_history BLOB NOT NULL,
            history_version INTEGER NOT NULL,
            created_at INTEGER NOT NULL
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
    const std::string set_uv =
        "PRAGMA user_version = " +
        std::to_string(archive_schema_version) + ";";
    if (!exec_sql(raw, schema, &sql_error) ||
        !exec_sql(raw, set_uv.c_str(), &sql_error)) {
        sqlite3_close(raw);
        return false;
    }
    sqlite3_close(raw);

    std::string escaped;
    for (const char character : archive_path) {
        if (character == '\'') {
            escaped += "''";
        } else {
            escaped.push_back(character);
        }
    }
    const std::string attach =
        "ATTACH DATABASE '" + escaped + "' AS archive;";
    return exec_sql(db_, attach.c_str(), &sql_error) &&
           exec_sql(db_, "PRAGMA archive.journal_mode = WAL;", &sql_error);
}

bool SessionStore::reload_sessions() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    summaries_.clear();
    summaries_snapshot_.reset();
    Statement statement(
        db_,
        "SELECT s.id, s.title, s.created_at, s.updated_at, s.entry_count, "
        "s.parent_id, "
        "MAX(s.archived, EXISTS(SELECT 1 FROM main.archived_sessions a "
        "WHERE a.session_id = s.id)) "
        "FROM main.sessions s ORDER BY s.updated_at DESC, s.id DESC");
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
    summaries_data_version_ = read_data_version_unlocked();
    return true;
}

std::int64_t SessionStore::read_data_version_unlocked() const {
    if (db_ == nullptr) {
        return 0;
    }
    Statement st(db_, "PRAGMA data_version;");
    if (st && st.step_row()) {
        return sqlite3_column_int64(st.get(), 0);
    }
    return 0;
}

void SessionStore::refresh_summaries_if_external_changed() const {
    if (db_ == nullptr || summaries_data_version_ < 0) {
        return;
    }
    const std::int64_t dv = read_data_version_unlocked();
    if (dv != summaries_data_version_) {
        auto *self = const_cast<SessionStore *>(this);
        (void)self->reload_sessions();
    }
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
    if (db_ == nullptr) {
        return false;
    }
    // R12 稳定性修复（ENOSPC 实测暴露）：先在局部变量构造新会话行并执行 INSERT，
    // 只有数据库写入真正成功后才替换内存中的当前会话状态；磁盘满/IO 错误失败时
    // 保留原有当前会话与历史缓存完全不变（旧实现失败时 current_id_.clear() 会导致
    // 磁盘恢复后所有后续 prompt 因空 session_id 永久无法写入）。
    const std::string new_id = new_session_id();
    const std::string new_title = "新对话";
    const std::int64_t ts = now_ms();
    Statement statement(
        db_,
        "INSERT INTO sessions(id, title, created_at, updated_at, entry_count) "
        "VALUES(?, ?, ?, ?, 0)");
    if (!statement) {
        return false;
    }
    statement.bind_text(1, new_id);
    statement.bind_text(2, new_title);
    statement.bind_int64(3, ts);
    statement.bind_int64(4, ts);
    if (!statement.step_done()) {
        return false;
    }

    current_id_ = new_id;
    current_title_ = new_title;
    current_parent_id_.clear();
    current_archived_ = false;
    created_at_ = ts;
    updated_at_ = ts;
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
    update_current_summary();
    return true;
}

bool SessionStore::fork_current() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    std::string new_id;
    std::string prefill;
    return fork_session_at(current_id_, std::nullopt, true, new_id, prefill);
}

bool SessionStore::save_user_checkpoint(
    std::uint64_t entry_seq, const nlohmann::json &history) {
    return save_user_checkpoint_for(current_id_, entry_seq, history);
}

bool SessionStore::save_user_checkpoint_for(
    std::string_view session_id, std::uint64_t entry_seq,
    const nlohmann::json &history) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || session_id.empty() || !history.is_array()) {
        return false;
    }
    Statement kind_statement(
        db_, "SELECT kind FROM events WHERE session_id = ? AND seq = ?");
    if (!kind_statement) {
        return false;
    }
    kind_statement.bind_text(1, session_id);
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
        statement.bind_text(1, session_id);
        statement.bind_int64(2, static_cast<std::int64_t>(entry_seq));
        const std::string json = history.dump();
        const std::string compressed = compress_history(json);
        if (compressed.empty()) {
            return false;
        }
        statement.bind_blob(3, compressed);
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
            prune.bind_text(1, session_id);
            prune.bind_text(2, session_id);
            prune.bind_int64(
                3, static_cast<std::int64_t>(max_user_checkpoints));
            (void)prune.step_done();
        }
        // DB-05：单会话 checkpoint 总压缩字节预算上限（64MiB，至少保留最新 8 个恢复点）。
        constexpr std::int64_t kCheckpointByteBudget = 64LL * 1024 * 1024;
        std::vector<std::int64_t> over_budget_seqs;
        std::int64_t total_bytes = 0;
        {
            Statement list_cp(
                db_,
                "SELECT entry_seq, length(history) FROM user_checkpoints "
                "WHERE session_id = ? ORDER BY entry_seq DESC");
            if (list_cp) {
                list_cp.bind_text(1, session_id);
                int kept = 0;
                while (list_cp.step_row()) {
                    const std::int64_t seq =
                        sqlite3_column_int64(list_cp.get(), 0);
                    const std::int64_t sz =
                        sqlite3_column_int64(list_cp.get(), 1);
                    total_bytes += sz;
                    if (kept >= 8 && total_bytes > kCheckpointByteBudget) {
                        over_budget_seqs.push_back(seq);
                    }
                    ++kept;
                }
            }
        }
        for (const std::int64_t seq : over_budget_seqs) {
            Statement del_cp(
                db_,
                "DELETE FROM user_checkpoints WHERE session_id = ? AND "
                "entry_seq = ?");
            if (del_cp) {
                del_cp.bind_text(1, session_id);
                del_cp.bind_int64(2, seq);
                (void)del_cp.step_done();
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

std::optional<nlohmann::json>
SessionStore::user_checkpoint(std::uint64_t entry_seq) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    return user_checkpoint_for(current_id_, entry_seq);
}

std::optional<nlohmann::json>
SessionStore::user_checkpoint_for(std::string_view session_id,
                                  std::uint64_t entry_seq) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || session_id.empty() || entry_seq == 0) {
        return std::nullopt;
    }
    Statement statement(
        db_,
        "SELECT history FROM user_checkpoints "
        "WHERE session_id = ? AND entry_seq = ?");
    if (!statement) {
        return std::nullopt;
    }
    statement.bind_text(1, std::string(session_id));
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
        auto parsed = nlohmann::json::parse(*text);
        if (!parsed.is_array()) {
            return std::nullopt;
        }
        return parsed;
    } catch (...) {
        return std::nullopt;
    }
}

bool SessionStore::create_new_for(std::string &out_new_id,
                                  std::string_view title) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    out_new_id.clear();
    if (db_ == nullptr) {
        return false;
    }
    const std::string new_id = new_session_id();
    const std::string new_title = title.empty() ? "新对话" : std::string(title);
    const std::int64_t ts = now_ms();
    Statement statement(
        db_,
        "INSERT INTO sessions(id, title, created_at, updated_at, entry_count) "
        "VALUES(?, ?, ?, ?, 0)");
    if (!statement) {
        return false;
    }
    statement.bind_text(1, new_id);
    statement.bind_text(2, new_title);
    statement.bind_int64(3, ts);
    statement.bind_int64(4, ts);
    if (!statement.step_done()) {
        return false;
    }
    out_new_id = new_id;
    (void)reload_sessions();
    return true;
}

bool SessionStore::fork_from_entry(std::uint64_t entry_seq,
                                   std::string &prefill) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    std::string new_id;
    return fork_session_at(current_id_, entry_seq, true, new_id, prefill);
}

bool SessionStore::fork_session_at(std::string_view source_sid,
                                   std::optional<std::uint64_t> entry_seq,
                                   bool switch_view, std::string &out_new_id,
                                   std::string &out_prefill) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    out_new_id.clear();
    out_prefill.clear();
    if (db_ == nullptr || source_sid.empty() ||
        (entry_seq.has_value() && *entry_seq == 0)) {
        return false;
    }
    const std::string source_id(source_sid);
    std::string source_title;
    {
        Statement sq(db_, "SELECT title FROM sessions WHERE id = ?");
        if (!sq) return false;
        sq.bind_text(1, source_id);
        if (!sq.step_row()) return false;
        source_title = column_text(sq.get(), 0);
    }

    std::string source_model, source_effort, source_permission;
    std::uint64_t source_prompt_tokens = 0, source_context_prefix_start = 0;
    double source_context_bytes_per_token = 0.0;
    if (source_id == current_id_) {
        source_model = model_;
        source_effort = reasoning_effort_;
        source_permission = permission_mode_;
        source_prompt_tokens = prompt_tokens_;
        source_context_prefix_start = context_prefix_start_;
        source_context_bytes_per_token = context_bytes_per_token_;
    } else {
        Statement st(db_,
            "SELECT model, reasoning_effort, permission_mode, prompt_tokens, "
            "context_prefix_start, context_bytes_per_token "
            "FROM session_settings WHERE session_id = ?");
        if (st) {
            st.bind_text(1, source_id);
            if (st.step_row()) {
                source_model = column_text(st.get(), 0);
                source_effort = column_text(st.get(), 1);
                source_permission = column_text(st.get(), 2);
                const auto tok = sqlite3_column_int64(st.get(), 3);
                source_prompt_tokens = tok > 0 ? static_cast<std::uint64_t>(tok) : 0;
                const auto ps = sqlite3_column_int64(st.get(), 4);
                source_context_prefix_start = ps > 0 ? static_cast<std::uint64_t>(ps) : 0;
                source_context_bytes_per_token = sqlite3_column_double(st.get(), 5);
            }
        }
    }

    nlohmann::json source_history =
        source_id == current_id_ ? history_ : stored_history_for(source_id);
    std::optional<nlohmann::json> checkpoint;
    if (entry_seq.has_value()) {
        checkpoint = user_checkpoint_for(source_id, *entry_seq);
        if (!checkpoint) return false;
    }

    std::string selected_text;
    if (entry_seq.has_value()) {
        Entry selected;
        bool found_selected = false;
        for (std::uint64_t after_seq = 0;;) {
            const std::vector<Entry> batch = read_entries(source_id, after_seq, 200);
            if (batch.empty()) break;
            for (const Entry &entry : batch) {
                after_seq = entry.id;
                if (entry.id == *entry_seq) {
                    selected = entry;
                    found_selected = true;
                    break;
                }
            }
            if (found_selected || batch.size() < 200) break;
        }
        if (!found_selected || selected.kind != Entry::Kind::user) return false;
        selected_text = selected.text;
        if (!selected.artifact_id.empty()) {
            const auto full = read_artifact(selected.artifact_id, 0, 16u * 1024u * 1024u);
            if (!full) return false;
            selected_text = *full;
        }
    }

    std::map<std::uint64_t, std::string> source_checkpoints;
    {
        std::string sql = "SELECT entry_seq, history FROM user_checkpoints WHERE session_id = ?";
        if (entry_seq.has_value()) sql += " AND entry_seq < ?";
        sql += " ORDER BY entry_seq";
        Statement cp(db_, sql.c_str());
        if (!cp) return false;
        cp.bind_text(1, source_id);
        if (entry_seq.has_value()) {
            cp.bind_int64(2, static_cast<std::int64_t>(*entry_seq));
        }
        while (cp.step_row()) {
            source_checkpoints.emplace(
                static_cast<std::uint64_t>(sqlite3_column_int64(cp.get(), 0)),
                history_blob(cp.get(), 1));
        }
    }

    std::string new_id;
    if (!create_new_for(new_id)) return false;

    std::vector<std::pair<std::uint64_t, std::string>> copied_checkpoints;
    std::uint64_t after_seq = 0;
    for (;;) {
        const std::vector<Entry> entries = read_entries(source_id, after_seq, 200);
        if (entries.empty()) break;
        for (const Entry &entry : entries) {
            after_seq = std::max(after_seq, entry.id);
            if (entry_seq.has_value() && entry.id >= *entry_seq) {
                continue;
            }
            std::string text = entry.text;
            if (!entry.artifact_id.empty()) {
                const auto full = read_artifact(entry.artifact_id, 0, 16u * 1024u * 1024u);
                if (full) text = *full;
            }
            const std::uint64_t new_seq = append_to_seq(
                new_id, entry.channel, entry.kind, entry.title, std::move(text),
                entry.timestamp);
            if (new_seq == 0) return false;
            const auto cf = source_checkpoints.find(entry.id);
            if (cf != source_checkpoints.end()) {
                copied_checkpoints.emplace_back(new_seq, cf->second);
            }
        }
        if (entries.size() < 200) break;
        if (entry_seq.has_value() && after_seq >= *entry_seq) break;
    }
    for (const auto &[new_seq, stored] : copied_checkpoints) {
        const auto text = decompress_history(stored);
        if (!text) continue;
        try {
            const nlohmann::json history = nlohmann::json::parse(*text);
            if (history.is_array()) {
                (void)save_user_checkpoint_for(new_id, new_seq, history);
            }
        } catch (...) {
        }
    }
    if (!save_agent_history_for(new_id,
            entry_seq.has_value() ? *checkpoint : source_history)) {
        return false;
    }
    if (!source_model.empty() && !source_effort.empty()) {
        Statement sm(db_,
            "INSERT INTO session_settings(session_id, model, reasoning_effort) "
            "VALUES(?, ?, ?) ON CONFLICT(session_id) DO UPDATE SET "
            "model = excluded.model, reasoning_effort = excluded.reasoning_effort");
        if (!sm) return false;
        sm.bind_text(1, new_id); sm.bind_text(2, source_model); sm.bind_text(3, source_effort);
        if (!sm.step_done()) return false;
    }
    if (!source_permission.empty()) {
        const std::string m = source_model.empty() ? "deepseek-flash" : source_model;
        const std::string ef = source_effort.empty() ? "high" : source_effort;
        Statement sp(db_,
            "INSERT INTO session_settings(session_id, model, reasoning_effort, permission_mode) "
            "VALUES(?, ?, ?, ?) ON CONFLICT(session_id) DO UPDATE SET "
            "permission_mode = excluded.permission_mode");
        if (!sp) return false;
        sp.bind_text(1, new_id); sp.bind_text(2, m); sp.bind_text(3, ef);
        sp.bind_text(4, source_permission);
        if (!sp.step_done()) return false;
    }
    if (!entry_seq.has_value()) {
        if (source_prompt_tokens != 0) {
            (void)set_prompt_tokens_for(new_id, source_prompt_tokens);
        }
        if (source_context_prefix_start != 0 || source_context_bytes_per_token > 0) {
            (void)set_context_window_cursor_for(new_id, source_context_prefix_start,
                                                source_context_bytes_per_token);
        }
    }
    const std::string title =
        source_title.empty() ? "新对话 · 分支" : source_title + " · 分支";
    const std::int64_t updated = now_ms();
    {
        Statement update(db_,
            "UPDATE sessions SET parent_id = ?, title = ?, updated_at = ? WHERE id = ?");
        if (!update) return false;
        update.bind_text(1, source_id);
        update.bind_text(2, title);
        update.bind_int64(3, updated);
        update.bind_text(4, new_id);
        if (!update.step_done()) return false;
    }
    (void)reload_sessions();
    out_new_id = new_id;
    out_prefill = std::move(selected_text);
    if (switch_view) {
        return switch_to(new_id);
    }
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
        // DB-09：events_fts 为 external-content 表，由主库触发器自动同步清理。
        ok = run_delete("DELETE FROM events WHERE session_id = ?",
                        session_id) &&
             run_delete("DELETE FROM operations WHERE session_id = ?",
                        session_id) &&
             run_delete("DELETE FROM session_state WHERE session_id = ?",
                        session_id) &&
             run_delete("DELETE FROM session_messages WHERE session_id = ?",
                        session_id) &&
             run_delete("DELETE FROM history_snapshots WHERE session_id = ?",
                        session_id) &&
             run_delete("DELETE FROM artifact_refs WHERE session_id = ?",
                        session_id) &&
             run_delete(
                 "DELETE FROM user_checkpoints WHERE session_id = ?",
                 session_id) &&
             run_delete(
                 "DELETE FROM session_settings WHERE session_id = ?",
                 session_id) &&
                          run_delete("DELETE FROM session_todos WHERE session_id = ?",
                        session_id) &&
             run_delete("DELETE FROM archived_sessions WHERE session_id = ?",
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
    // 同步清理归档库副本（归档 FTS 由归档库触发器自动删除），杜绝已删会话仍被 search 命中。
    // 归档清理单独在归档库事务内执行，主库树已删后同步做完再返回。
    if (exec_sql(db_, "BEGIN IMMEDIATE;")) {
        bool archive_clean_ok = true;
        for (const std::string &session_id : tree) {
            const bool step_ok =
                run_delete("DELETE FROM archive.archived_events WHERE session_id = ?",
                           session_id) &&
                run_delete("DELETE FROM archive.archived_operations WHERE session_id = ?",
                           session_id) &&
                run_delete("DELETE FROM archive.archived_session_state WHERE session_id = ?",
                           session_id) &&
                run_delete("DELETE FROM archive.archived_session_messages WHERE session_id = ?",
                           session_id) &&
                run_delete("DELETE FROM archive.archived_history_snapshots WHERE session_id = ?",
                           session_id) &&
                run_delete("DELETE FROM archive.archived_user_checkpoints WHERE session_id = ?",
                           session_id);
            if (!step_ok) {
                archive_clean_ok = false;
                break;
            }
        }
        if (archive_clean_ok) {
            (void)exec_sql(db_, "COMMIT;");
        } else {
            (void)exec_sql(db_, "ROLLBACK;");
            return false;
        }
    }
    for (const std::string &sid : tree) {
        history_versions_.erase(sid);
    persisted_msg_hashes_.erase(sid);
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
    (void)exec_sql(db_, "PRAGMA wal_checkpoint(PASSIVE);", &sql_error);
    (void)exec_sql(db_, "PRAGMA incremental_vacuum(64);", &sql_error);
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
    if (!archived) {
        Statement has_cold(db_, "SELECT 1 FROM main.archived_sessions WHERE session_id = ?");
        if (has_cold) {
            has_cold.bind_text(1, id);
            if (has_cold.step_row()) {
                return thaw_archived_session(id);
            }
        }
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

#include <numeric>
bool SessionStore::record_usage_ledger(
    const std::vector<UsageLedgerRecord> &records) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || records.empty()) {
        return db_ != nullptr;
    }
    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
        const auto &first = records.front();
        libliui::log::ContextScope lctx(first.session_id, "", first.request_id);
        libliui::log::warn_mod("storage", "usage_ledger BEGIN IMMEDIATE failed: {}", db_ ? sqlite3_errmsg(db_) : "null-db");
        return false;
    }
    sqlite3_stmt *raw = nullptr;
    static constexpr char kSql[] =
        "INSERT INTO usage_ledger(session_id, created_at, kind, provider, model, "
        "prompt_tokens, completion_tokens, cached_tokens, total_tokens, "
        "elapsed_ms, http_status, ok, request_id, dns_us, tcp_us, tls_us, "
        "ttfb_us, total_us, new_connects) "
        "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)";
    if (sqlite3_prepare_v2(db_, kSql, -1, &raw, nullptr) != SQLITE_OK ||
        raw == nullptr) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    bool ok = true;
    std::vector<UsageLedgerRecord> valid_records;
    valid_records.reserve(records.size());
    std::size_t rejected_empty_sid = 0;
    for (const auto &r : records) {
        if (r.session_id.empty()) {
            ++rejected_empty_sid;
            continue;
        }
        valid_records.push_back(r);
    }
    if (rejected_empty_sid > 0) {
        libliui::log::warn_mod(
            "session_store",
            "usage_ledger rejected {} rows with empty session_id (no current_id_ fallback)",
            rejected_empty_sid);
    }
    if (valid_records.empty()) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    for (const auto &r : valid_records) {
        const std::string &sid = r.session_id;
        sqlite3_bind_text(raw, 1, sid.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(raw, 2, r.created_at_ms > 0 ? r.created_at_ms : now_ms());
        sqlite3_bind_text(raw, 3, r.kind.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(raw, 4, r.provider.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(raw, 5, r.model.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(raw, 6, static_cast<sqlite3_int64>(r.prompt_tokens));
        sqlite3_bind_int64(raw, 7, static_cast<sqlite3_int64>(r.completion_tokens));
        sqlite3_bind_int64(raw, 8, static_cast<sqlite3_int64>(r.cached_tokens));
        sqlite3_bind_int64(raw, 9, static_cast<sqlite3_int64>(r.total_tokens));
        sqlite3_bind_int64(raw, 10, r.elapsed_ms);
        sqlite3_bind_int64(raw, 11, r.http_status);
        sqlite3_bind_int64(raw, 12, r.ok ? 1 : 0);
        sqlite3_bind_text(raw, 13, r.request_id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(raw, 14, r.dns_us);
        sqlite3_bind_int64(raw, 15, r.tcp_us);
        sqlite3_bind_int64(raw, 16, r.tls_us);
        sqlite3_bind_int64(raw, 17, r.ttfb_us);
        sqlite3_bind_int64(raw, 18, r.total_us);
        sqlite3_bind_int64(raw, 19, r.new_connects);
        if (sqlite3_step(raw) != SQLITE_DONE) {
            ok = false;
            break;
        }
        sqlite3_reset(raw);
        sqlite3_clear_bindings(raw);
    }
    sqlite3_finalize(raw);
    if (!ok || !exec_sql(db_, "COMMIT;")) {
        const auto &first = records.front();
        libliui::log::ContextScope lctx(first.session_id.empty() ? current_id_ : first.session_id, "", first.request_id);
        libliui::log::warn_mod("storage", "usage_ledger INSERT/COMMIT failed ok={} err={}", static_cast<int>(ok), db_ ? sqlite3_errmsg(db_) : "null-db");
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    return true;
}

namespace {

struct UsageBindFilter {
    bool has_sid = false;
    std::string sid;
    bool has_kind = false;
    std::string kind;
    bool has_since = false;
    std::int64_t since_ms = 0;
    bool has_until = false;
    std::int64_t until_ms = 0;
};

UsageBindFilter parse_usage_filter(const nlohmann::json &filter) {
    UsageBindFilter f;
    if (!filter.is_object()) return f;
    if (filter.contains("session_id") && filter["session_id"].is_string()) {
        const std::string v = filter["session_id"].get<std::string>();
        if (!v.empty()) { f.has_sid = true; f.sid = v; }
    }
    if (filter.contains("kind") && filter["kind"].is_string()) {
        const std::string v = filter["kind"].get<std::string>();
        if (!v.empty()) { f.has_kind = true; f.kind = v; }
    }
    if (filter.contains("since_ms") && filter["since_ms"].is_number_integer()) {
        f.has_since = true;
        f.since_ms = filter["since_ms"].get<std::int64_t>();
    }
    if (filter.contains("until_ms") && filter["until_ms"].is_number_integer()) {
        f.has_until = true;
        f.until_ms = filter["until_ms"].get<std::int64_t>();
    }
    return f;
}

void bind_usage_filter(sqlite3_stmt *st, const UsageBindFilter &f) {
    if (f.has_sid) sqlite3_bind_text(st, 1, f.sid.data(), static_cast<int>(f.sid.size()), SQLITE_TRANSIENT);
    else sqlite3_bind_null(st, 1);
    if (f.has_kind) sqlite3_bind_text(st, 2, f.kind.data(), static_cast<int>(f.kind.size()), SQLITE_TRANSIENT);
    else sqlite3_bind_null(st, 2);
    if (f.has_since) sqlite3_bind_int64(st, 3, static_cast<sqlite3_int64>(f.since_ms));
    else sqlite3_bind_null(st, 3);
    if (f.has_until) sqlite3_bind_int64(st, 4, static_cast<sqlite3_int64>(f.until_ms));
    else sqlite3_bind_null(st, 4);
}

constexpr const char *kUsageSelectSql =
    "SELECT session_id, created_at, kind, provider, model, "
    "prompt_tokens, completion_tokens, cached_tokens, total_tokens, "
    "elapsed_ms, http_status, ok, request_id, dns_us, tcp_us, tls_us, "
    "ttfb_us, total_us, new_connects "
    "FROM usage_ledger "
    "WHERE (?1 IS NULL OR session_id = ?1) "
    "AND (?2 IS NULL OR kind = ?2) "
    "AND (?3 IS NULL OR created_at >= ?3) "
    "AND (?4 IS NULL OR created_at < ?4) "
    "ORDER BY id ASC";

std::vector<UsageLedgerRecord> usage_row_from_stmt(sqlite3_stmt *st) {
    std::vector<UsageLedgerRecord> rows;
    while (sqlite3_step(st) == SQLITE_ROW) {
        UsageLedgerRecord r;
        r.session_id = column_text(st, 0);
        r.created_at_ms = sqlite3_column_int64(st, 1);
        r.kind = column_text(st, 2);
        r.provider = column_text(st, 3);
        r.model = column_text(st, 4);
        r.prompt_tokens = static_cast<std::uint64_t>(sqlite3_column_int64(st, 5));
        r.completion_tokens = static_cast<std::uint64_t>(sqlite3_column_int64(st, 6));
        r.cached_tokens = static_cast<std::uint64_t>(sqlite3_column_int64(st, 7));
        r.total_tokens = static_cast<std::uint64_t>(sqlite3_column_int64(st, 8));
        r.elapsed_ms = sqlite3_column_int64(st, 9);
        r.http_status = sqlite3_column_int(st, 10);
        r.ok = sqlite3_column_int(st, 11) != 0;
        r.request_id = column_text(st, 12);
        r.dns_us = sqlite3_column_int64(st, 13);
        r.tcp_us = sqlite3_column_int64(st, 14);
        r.tls_us = sqlite3_column_int64(st, 15);
        r.ttfb_us = sqlite3_column_int64(st, 16);
        r.total_us = sqlite3_column_int64(st, 17);
        r.new_connects = sqlite3_column_int64(st, 18);
        rows.push_back(std::move(r));
    }
    return rows;
}

struct UsageAgg {
    std::uint64_t rows = 0;
    std::uint64_t ok_rows = 0;
    std::uint64_t error_rows = 0;
    std::uint64_t prompt_tokens = 0;
    std::uint64_t completion_tokens = 0;
    std::uint64_t cached_tokens = 0;
    std::uint64_t total_tokens = 0;
    std::int64_t new_connects = 0;
    long double total_us_sum = 0.0;
    std::vector<std::int64_t> ttfbs;

    void add(const UsageLedgerRecord &r) {
        ++rows;
        if (r.ok) ++ok_rows; else ++error_rows;
        prompt_tokens += r.prompt_tokens;
        completion_tokens += r.completion_tokens;
        cached_tokens += r.cached_tokens;
        total_tokens += r.total_tokens;
        new_connects += r.new_connects;
        total_us_sum += static_cast<long double>(r.total_us);
        if (r.ttfb_us > 0) ttfbs.push_back(r.ttfb_us);
    }

    [[nodiscard]] nlohmann::json to_json() const {
        auto avg_of = [](std::vector<std::int64_t> v, std::size_t idx_pct) -> std::int64_t {
            if (v.empty()) return 0;
            std::sort(v.begin(), v.end());
            const std::size_t i = std::min(v.size() - 1, (v.size() * idx_pct) / 100);
            return v[i];
        };
        std::int64_t p50 = avg_of(ttfbs, 50);
        std::int64_t p95 = avg_of(ttfbs, 95);
        const std::uint64_t ttfb_rows = static_cast<std::uint64_t>(ttfbs.size());
        return nlohmann::json{
            {"rows", rows}, {"ok_rows", ok_rows}, {"error_rows", error_rows},
            {"prompt_tokens", prompt_tokens}, {"completion_tokens", completion_tokens},
            {"cached_tokens", cached_tokens}, {"total_tokens", total_tokens},
            {"new_connects", new_connects},
            {"avg_ttfb_us", ttfb_rows ? static_cast<std::int64_t>(
                std::accumulate(ttfbs.begin(), ttfbs.end(), static_cast<long double>(0)) /
                static_cast<long double>(ttfb_rows)) : 0},
            {"p50_ttfb_us", p50}, {"p95_ttfb_us", p95},
            {"avg_total_us", rows ? static_cast<std::int64_t>(total_us_sum / static_cast<long double>(rows)) : 0},
        };
    }
};

std::string csv_escape_cell(const std::string &v) {
    if (v.find_first_of(",\"\r\n") == std::string::npos) return v;
    std::string out = "\"";
    for (char c : v) {
        if (c == '"') out += "\"\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

} // namespace

nlohmann::json SessionStore::usage_ledger_summary(const nlohmann::json &filter) const {
    std::vector<UsageLedgerRecord> rows;
    {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        nlohmann::json out = {{"ok", db_ != nullptr}};
        if (db_ == nullptr) {
            out["error"] = "database not open";
            return out;
        }
        const auto bf = parse_usage_filter(filter);
        Statement st(db_, kUsageSelectSql);
        if (!st) {
            out["ok"] = false;
            out["error"] = "usage_ledger prepare failed";
            return out;
        }
        bind_usage_filter(st.get(), bf);
        rows = usage_row_from_stmt(st.get());
    }
    UsageAgg total;
    std::map<std::string, UsageAgg> by_kind;
    std::map<std::pair<std::string, std::string>, UsageAgg> by_model;
    for (const auto &r : rows) {
        total.add(r);
        by_kind[r.kind].add(r);
        by_model[{r.provider, r.model}].add(r);
    }
    nlohmann::json kinds = nlohmann::json::array();
    for (const auto &[k, agg] : by_kind) {
        nlohmann::json item = agg.to_json();
        item["kind"] = k;
        kinds.push_back(std::move(item));
    }
    nlohmann::json models = nlohmann::json::array();
    for (const auto &[km, agg] : by_model) {
        nlohmann::json item = agg.to_json();
        item["provider"] = km.first;
        item["model"] = km.second;
        models.push_back(std::move(item));
    }
    return nlohmann::json{
        {"ok", true}, {"filter", filter}, {"totals", total.to_json()},
        {"by_kind", std::move(kinds)}, {"by_model", std::move(models)},
    };
}

nlohmann::json SessionStore::usage_ledger_export(
    const std::string &path, const std::string &format,
    const nlohmann::json &filter) const {
    const std::string ext = format == "csv" ? ".csv" : (format == "jsonl" ? ".jsonl" : "");
    if (path.empty() || ext.empty()) {
        return {{"ok", false}, {"error", "format must be jsonl or csv and path must be non-empty"}};
    }
    if (std::filesystem::path(path).extension() != ext) {
        return {{"ok", false}, {"error", std::string("path extension must be ") + ext}};
    }
    std::vector<UsageLedgerRecord> rows;
    {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        if (db_ == nullptr) return {{"ok", false}, {"error", "database not open"}};
        const auto bf = parse_usage_filter(filter);
        Statement st(db_, kUsageSelectSql);
        if (!st) return {{"ok", false}, {"error", "usage_ledger prepare failed"}};
        bind_usage_filter(st.get(), bf);
        rows = usage_row_from_stmt(st.get());
    }
    // 锁外写磁盘（R5 铁律：文件 IO 不持 store_lock）
    UsageAgg exp_agg;
    std::uint64_t bytes_written = 0;
    {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        if (!f) return {{"ok", false}, {"error", "cannot open export path for write"}};
        std::ostringstream buf;
        if (format == "csv") {
            buf << "session_id,created_at,kind,provider,model,prompt_tokens,completion_tokens,"
                   "cached_tokens,total_tokens,elapsed_ms,http_status,ok,request_id,"
                   "dns_us,tcp_us,tls_us,ttfb_us,total_us,new_connects\n";
        }
        for (const auto &r : rows) {
            exp_agg.add(r);
            if (format == "jsonl") {
                nlohmann::json obj = {
                    {"session_id", r.session_id}, {"created_at", r.created_at_ms},
                    {"kind", r.kind}, {"provider", r.provider}, {"model", r.model},
                    {"prompt_tokens", r.prompt_tokens}, {"completion_tokens", r.completion_tokens},
                    {"cached_tokens", r.cached_tokens}, {"total_tokens", r.total_tokens},
                    {"elapsed_ms", r.elapsed_ms}, {"http_status", r.http_status},
                    {"ok", r.ok}, {"request_id", r.request_id},
                    {"dns_us", r.dns_us}, {"tcp_us", r.tcp_us}, {"tls_us", r.tls_us},
                    {"ttfb_us", r.ttfb_us}, {"total_us", r.total_us}, {"new_connects", r.new_connects},
                };
                buf << obj.dump() << "\n";
            } else {
                std::string sid = csv_escape_cell(r.session_id);
                std::string kind = csv_escape_cell(r.kind);
                std::string provider = csv_escape_cell(r.provider);
                std::string model = csv_escape_cell(r.model);
                std::string reqid = csv_escape_cell(r.request_id);
                buf << sid << "," << r.created_at_ms << "," << kind << "," << provider << ","
                    << model << "," << r.prompt_tokens << "," << r.completion_tokens << ","
                    << r.cached_tokens << "," << r.total_tokens << "," << r.elapsed_ms << ","
                    << r.http_status << "," << (r.ok ? 1 : 0) << "," << reqid << ","
                    << r.dns_us << "," << r.tcp_us << "," << r.tls_us << "," << r.ttfb_us << ","
                    << r.total_us << "," << r.new_connects << "\n";
            }
        }
        f << buf.str();
        f.flush();
        if (!f) return {{"ok", false}, {"error", "write failed during usage export"}};
        bytes_written = static_cast<std::uint64_t>(buf.str().size());
    }
    const auto summary = usage_ledger_summary(filter);
    const auto &db_totals = summary["totals"];
    const auto exp_totals = exp_agg.to_json();
    const bool reconciled =
        exp_totals["rows"] == db_totals["rows"] &&
        exp_totals["prompt_tokens"] == db_totals["prompt_tokens"] &&
        exp_totals["completion_tokens"] == db_totals["completion_tokens"] &&
        exp_totals["total_tokens"] == db_totals["total_tokens"] &&
        exp_totals["cached_tokens"] == db_totals["cached_tokens"];
    return {
        {"ok", reconciled}, {"reconciled", reconciled},
        {"path", path}, {"format", format}, {"bytes", bytes_written},
        {"rows", rows.size()}, {"exported_totals", exp_totals}, {"db_totals", db_totals},
    };
}

nlohmann::json SessionStore::reconcile_storage_integrity() const {
    std::string main_integrity = "not_run";
    std::string archive_integrity = "not_attached";
    int user_version = 0;
    int archive_user_version = 0;
    std::int64_t sessions = -1, events = -1, messages = -1, archived_sessions = 0;
    std::int64_t orphan_messages = -1;
    std::vector<std::pair<std::string, std::int64_t>> ref_blobs;
    std::filesystem::path root_copy;
    {
        std::lock_guard<std::recursive_mutex> lock(*mutex_);
        if (db_ == nullptr) return {{"ok", false}, {"error", "database not open"}};
        root_copy = root_;
        {
            Statement st(db_, "PRAGMA main.integrity_check;");
            if (st && st.step_row()) main_integrity = column_text(st.get(), 0);
        }
        {
            Statement st(db_, "PRAGMA archive.integrity_check;");
            if (st && st.step_row()) archive_integrity = column_text(st.get(), 0);
        }
        {
            Statement st(db_, "PRAGMA main.user_version;");
            if (st && st.step_row()) user_version = sqlite3_column_int(st.get(), 0);
        }
        {
            Statement st(db_, "PRAGMA archive.user_version;");
            if (st && st.step_row()) archive_user_version = sqlite3_column_int(st.get(), 0);
        }
        auto count_of = [&](const char *sql) -> std::int64_t {
            Statement st(db_, sql);
            return (st && st.step_row()) ? sqlite3_column_int64(st.get(), 0) : -1;
        };
        sessions = count_of("SELECT COUNT(*) FROM main.sessions");
        events = count_of("SELECT COUNT(*) FROM main.events");
        messages = count_of("SELECT COUNT(*) FROM main.session_messages");
        archived_sessions = count_of("SELECT COUNT(*) FROM archive.archived_sessions");
        if (archived_sessions < 0) archived_sessions = 0;
        orphan_messages = count_of(
            "SELECT COUNT(*) FROM main.session_messages m "
            "LEFT JOIN main.sessions s ON s.id = m.session_id WHERE s.id IS NULL");
        Statement st(db_, "SELECT DISTINCT r.artifact_id, a.size FROM artifact_refs r "
                          "JOIN artifacts a ON a.id = r.artifact_id");
        if (st) {
            while (st.step_row()) {
                ref_blobs.emplace_back(column_text(st.get(), 0), sqlite3_column_int64(st.get(), 1));
            }
        }
    }
    // 锁外核对 blob 文件字节数（artifact_refs 引用的 blob 必须在热或冷目录存在且字节一致）
    std::int64_t missing_or_mismatch = 0;
    nlohmann::json bad_samples = nlohmann::json::array();
    for (const auto &[aid, size_expected] : ref_blobs) {
        std::error_code ec1, ec2;
        const auto hot = root_copy / "blobs" / aid;
        const auto cold = root_copy / "archive" / "blobs" / aid;
        std::uintmax_t sz = std::filesystem::file_size(hot, ec1);
        if (ec1) sz = std::filesystem::file_size(cold, ec2);
        if ((ec1 && ec2) || static_cast<std::int64_t>(sz) != size_expected) {
            ++missing_or_mismatch;
            if (bad_samples.size() < 10) {
                bad_samples.push_back({{"artifact_id", aid}, {"expected_size", size_expected}, {"actual_size", ec1 && ec2 ? -1 : static_cast<std::int64_t>(sz)}});
            }
        }
    }
    const bool ok = main_integrity == "ok" && archive_integrity == "ok" &&
                    user_version == session_schema_version &&
                    (archive_user_version == 0 || archive_user_version == 4) &&
                    orphan_messages == 0 && missing_or_mismatch == 0;
    return {
        {"ok", ok}, {"main_integrity", main_integrity}, {"archive_integrity", archive_integrity},
        {"user_version", user_version}, {"archive_user_version", archive_user_version},
        {"sessions", sessions}, {"events", events}, {"session_messages", messages},
        {"archived_sessions", archived_sessions}, {"orphan_session_messages", orphan_messages},
        {"checked_ref_blobs", ref_blobs.size()}, {"bad_ref_blobs", missing_or_mismatch},
        {"bad_samples", std::move(bad_samples)},
    };
}

bool SessionStore::begin_operation(std::string_view call_id,
                                   std::string_view tool,
                                   std::string_view command,
                                   std::string_view args,
                                   std::string_view workspace_root,
                                   std::string_view cwd,
                                   std::uint64_t event_seq,
                                   const ExecHostInfo &exec_host) {
    return begin_operation_for(current_id_, call_id, tool, command, args,
                               workspace_root, cwd, event_seq, exec_host);
}

bool SessionStore::begin_operation_for(std::string_view session_id,
                                       std::string_view call_id,
                                   std::string_view tool,
                                   std::string_view command,
                                   std::string_view args,
                                   std::string_view workspace_root,
                                   std::string_view cwd,
                                   std::uint64_t event_seq,
                                   const ExecHostInfo &exec_host) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || session_id.empty() || call_id.empty()) {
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
    statement.bind_text(1, session_id);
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
    return finish_operation_for(current_id_, call_id, result_seq, pid);
}

bool SessionStore::finish_operation_for(std::string_view session_id,
                                        std::string_view call_id,
                                    std::uint64_t result_seq,
                                    std::int32_t pid) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || session_id.empty() || call_id.empty()) {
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
    statement.bind_text(5, session_id);
    statement.bind_text(6, call_id);
    return statement.step_done();
}

std::optional<Operation>
SessionStore::operation(std::string_view call_id) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
        "exec_hostname, exec_boot_id FROM archive.archived_operations "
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
        "exec_hostname, exec_boot_id FROM archive.archived_operations "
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
        "exec_hostname, exec_boot_id FROM archive.archived_operations "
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
SessionStore::search_operations(
    std::string_view query, std::string_view workspace,
    std::int64_t since_ms, std::int64_t until_ms,
    std::size_t limit) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
    limit = std::min<std::size_t>(limit, 200);
    // 每个分支返回 (sql, kind_of_bind)：kind_of_bind 表示 0=无 query 条件，1=fts，2=instr
    const auto branch = [&](const std::string &table,
                            const std::string &fts_table,
                            const std::string &fts_bare,
                            const std::string &alias) {
        const std::string cols =
            alias + ".id, " + alias + ".session_id, " +
            alias + ".call_id, " + alias + ".tool, " + alias +
            ".command, " + alias + ".args, " + alias +
            ".workspace_root, " + alias + ".cwd, " + alias +
            ".started_at, " + alias + ".finished_at, " + alias +
            ".event_seq, " + alias + ".result_seq, " + alias +
            ".boot_id, " + alias + ".pid, " + alias +
            ".exec_host_kind, " + alias + ".exec_host_id, " + alias +
            ".exec_hostname, " + alias + ".exec_boot_id";
        std::string part;
        if (use_fts) {
            // 子查询隔离带 schema 前缀的 FTS 表，MATCH/bm25 裸表名由 FTS5 原生语法解析
            part = "SELECT " + cols + " FROM (" +
                   "SELECT rowid FROM " + fts_table + " WHERE " + fts_bare +
                   " MATCH ?) fts_sub JOIN " + table + " AS " + alias +
                   " ON " + alias + ".id = fts_sub.rowid";
        } else {
            part = "SELECT " + cols + " FROM " + table + " AS " + alias;
        }
        std::vector<std::string> conditions;
        if (!workspace.empty()) {
            conditions.push_back(alias + ".workspace_root = ?");
        }
        if (since_ms > 0) {
            conditions.push_back(alias + ".started_at >= ?");
        }
        if (until_ms > 0) {
            conditions.push_back(alias + ".started_at <= ?");
        }
        if (!query.empty() && !use_fts) {
            // DB-09：去掉 6 列 lower() 包裹（对中文恒等且破坏快速比较），走 instr 精确子串
            conditions.push_back(
                "(instr(" + alias + ".tool, ?) > 0 OR "
                "instr(" + alias + ".command, ?) > 0 OR "
                "instr(" + alias + ".args, ?) > 0 OR "
                "instr(" + alias + ".workspace_root, ?) > 0 OR "
                "instr(" + alias + ".cwd, ?) > 0 OR "
                "instr(" + alias + ".call_id, ?) > 0)");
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
        part += " ORDER BY " + alias + ".started_at DESC, " + alias +
                ".id DESC LIMIT ?";
        return part;
    };
    const std::string outer_cols =
        "id, session_id, call_id, tool, command, args, "
        "workspace_root, cwd, started_at, finished_at, event_seq, "
        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
        "exec_hostname, exec_boot_id";
    const std::string sql =
        "SELECT " + outer_cols + " FROM (SELECT * FROM (" +
        branch("main.operations", "main.operations_fts", "operations_fts", "o1") +
        ") UNION ALL SELECT * FROM (" +
        branch("archive.archived_operations", "archive.archived_operations_fts",
               "archived_operations_fts", "o2") +
        ")) ORDER BY started_at DESC, id DESC LIMIT ?";
    Statement statement(db_, sql.c_str());
    if (!statement) {
        return results;
    }
    int bind_index = 1;
    const auto bind_branch = [&]() {
        // 与 branch 中 ? 出现顺序一致：FTS 子查询 MATCH 在最前，随后 workspace/since/until/instr，最后分支 LIMIT
        if (use_fts) {
            statement.bind_text(bind_index++, fts_query);
        }
        if (!workspace.empty()) {
            statement.bind_text(bind_index++, workspace);
        }
        if (since_ms > 0) {
            statement.bind_int64(bind_index++, since_ms);
        }
        if (until_ms > 0) {
            statement.bind_int64(bind_index++, until_ms);
        }
        if (!query.empty() && !use_fts) {
            for (int repeat = 0; repeat < 6; ++repeat) {
                statement.bind_text(bind_index++, query);
            }
        }
        statement.bind_int64(bind_index++, static_cast<std::int64_t>(limit));
    };
    bind_branch();
    bind_branch();
    statement.bind_int64(bind_index,
                         static_cast<std::int64_t>(limit));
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
        "SELECT seq, ts, channel, kind, title, "
        "COALESCE(NULLIF(preview, ''), text) AS text, artifact_id "
        "FROM main.events "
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
    if (!read_session_state_row(db_, std::string(id), history, loaded_history_version)) {
        return false;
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
    history_versions_[current_id_] = loaded_history_version;
    persisted_msg_hashes_[current_id_] = hash_history_messages(history);
    persisted_hash_version_[current_id_] = loaded_history_version;
    history_ = std::move(history);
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
    {
        std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
        if (db_ == nullptr || session_id.empty() ||
            session_id == current_id_) {
            return false;
        }
        {
            Statement check(
                db_, "SELECT 1 FROM main.archived_sessions WHERE session_id = ?");
            if (!check) return false;
            check.bind_text(1, session_id);
            if (check.step_row()) return true;
        }

        // DB-06 两阶段可恢复：阶段 1 只写归档库并校验，COMMIT 只提交归档库单库（原子）；
        // 全部 INSERT OR IGNORE 幂等防中断重跑撞 UNIQUE。持锁仅限 SQL，不含文件 IO。
        if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
            return false;
        }
        auto exec_bind1 = [&](const char *sql) -> bool {
            Statement st(db_, sql);
            if (!st) return false;
            st.bind_text(1, session_id);
            return st.step_done();
        };
        bool phase1_ok = true;
        phase1_ok = exec_bind1(
                        "INSERT OR IGNORE INTO archive.archived_events("
                        "id, session_id, seq, ts, channel, kind, title, text, "
                        "preview, artifact_id) SELECT id, session_id, seq, ts, "
                        "channel, kind, title, text, preview, artifact_id "
                        "FROM main.events WHERE session_id = ?") &&
                    exec_bind1(
                        "INSERT OR IGNORE INTO archive.archived_operations("
                        "id, session_id, call_id, tool, command, args, "
                        "workspace_root, cwd, started_at, finished_at, event_seq, "
                        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
                        "exec_hostname, exec_boot_id) "
                        "SELECT id, session_id, call_id, tool, command, args, "
                        "workspace_root, cwd, started_at, finished_at, event_seq, "
                        "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
                        "exec_hostname, exec_boot_id FROM main.operations "
                        "WHERE session_id = ?") &&
                    exec_bind1(
                        "INSERT OR REPLACE INTO archive.archived_session_state("
                        "session_id, history, history_version, base_snapshot_id, head_msg_seq) "
                        "SELECT session_id, history, history_version, base_snapshot_id, head_msg_seq "
                        "FROM main.session_state WHERE session_id = ?") &&
                    exec_bind1(
                        "INSERT OR REPLACE INTO archive.archived_session_messages("
                        "session_id, msg_seq, msg_id, role, content_json, is_barrier, barrier_kind, created_at) "
                        "SELECT session_id, msg_seq, msg_id, role, content_json, is_barrier, barrier_kind, created_at "
                        "FROM main.session_messages WHERE session_id = ?") &&
                    exec_bind1(
                        "INSERT OR REPLACE INTO archive.archived_history_snapshots("
                        "snapshot_id, session_id, msg_seq, kind, base_history, history_version, created_at) "
                        "SELECT snapshot_id, session_id, msg_seq, kind, base_history, history_version, created_at "
                        "FROM main.history_snapshots WHERE session_id = ?") &&
                    exec_bind1(
                        "INSERT OR IGNORE INTO archive.archived_user_checkpoints("
                        "session_id, entry_seq, history, created_at) "
                        "SELECT session_id, entry_seq, history, created_at "
                        "FROM main.user_checkpoints WHERE session_id = ?");
        if (phase1_ok) {
            auto count_where = [&](const char *sql) -> std::int64_t {
                Statement st(db_, sql);
                if (!st) return -1;
                st.bind_text(1, session_id);
                if (!st.step_row()) return -1;
                return sqlite3_column_int64(st.get(), 0);
            };
            const std::int64_t hot_ev = count_where(
                "SELECT COUNT(*) FROM main.events WHERE session_id = ?");
            const std::int64_t cold_ev = count_where(
                "SELECT COUNT(*) FROM archive.archived_events WHERE session_id = ?");
            const std::int64_t hot_op = count_where(
                "SELECT COUNT(*) FROM main.operations WHERE session_id = ?");
            const std::int64_t cold_op = count_where(
                "SELECT COUNT(*) FROM archive.archived_operations WHERE session_id = ?");
            if (hot_ev < 0 || cold_ev < hot_ev || hot_op < 0 || cold_op < hot_op) {
                phase1_ok = false;
            }
        }
        if (!phase1_ok || !exec_sql(db_, "COMMIT;")) {
            (void)exec_sql(db_, "ROLLBACK;");
            return false;
        }

        // 阶段 2：主库单事务插映射 + 置 archived=1 + 删主库源（external-content 触发器自动清 FTS）
        if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
            return false;
        }
        bool phase2_ok = false;
        {
            Statement mapping(
                db_,
                "INSERT OR REPLACE INTO main.archived_sessions(session_id, archived_at) "
                "VALUES(?, ?)");
            if (mapping) {
                mapping.bind_text(1, session_id);
                mapping.bind_int64(2, now_ms());
                phase2_ok = mapping.step_done();
            }
        }
        bool clean_ok = phase2_ok;
        if (clean_ok) {
            Statement flag(
                db_, "UPDATE main.sessions SET archived = 1 WHERE id = ?");
            if (flag) {
                flag.bind_text(1, session_id);
                clean_ok = flag.step_done();
            } else {
                clean_ok = false;
            }
        }
        if (clean_ok) {
            clean_ok =
                exec_bind1("DELETE FROM main.events WHERE session_id = ?") &&
                exec_bind1("DELETE FROM main.operations WHERE session_id = ?") &&
                exec_bind1("DELETE FROM main.session_state WHERE session_id = ?") &&
                exec_bind1("DELETE FROM main.session_messages WHERE session_id = ?") &&
                exec_bind1("DELETE FROM main.history_snapshots WHERE session_id = ?") &&
                exec_bind1("DELETE FROM main.user_checkpoints WHERE session_id = ?");
        }
        if (!clean_ok || !exec_sql(db_, "COMMIT;")) {
            (void)exec_sql(db_, "ROLLBACK;");
            return false;
        }
        (void)reload_sessions();
    } // 释放 store_lock：以下 blob 文件 IO 完全不持库锁，不阻塞 UI 读写

    // Move blobs that are no longer referenced by any hot event (no store lock held).
    std::vector<std::string> artifacts;
    {
        std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
        Statement statement(
            db_,
            "SELECT DISTINCT artifact_id FROM archive.archived_events "
            "WHERE session_id = ? AND artifact_id IS NOT NULL "
            "AND artifact_id != ''");
        if (statement) {
            statement.bind_text(1, session_id);
            while (statement.step_row()) {
                artifacts.push_back(column_text(statement.get(), 0));
            }
        }
    }
    for (const auto &artifact : artifacts) {
        {
            std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
            Statement hot_refs(
                db_, "SELECT 1 FROM main.events WHERE artifact_id = ? "
                     "UNION ALL SELECT 1 FROM artifact_refs WHERE artifact_id = ? AND session_id != ? LIMIT 1");
            if (!hot_refs) continue;
            hot_refs.bind_text(1, artifact);
            hot_refs.bind_text(2, artifact);
            hot_refs.bind_text(3, session_id);
            if (hot_refs.step_row()) continue;
        }
        std::error_code error;
        std::lock_guard<std::mutex> blob_mv_lk(jing::detail::blob_move_mutex());
        const auto hot = root_ / "blobs" / artifact;
        const auto cold = root_ / "archive" / "blobs" / artifact;
        if (!std::filesystem::exists(hot, error) || error) {
            continue;
        }
        error.clear();
        const bool cold_exists = std::filesystem::exists(cold, error);
        error.clear();
        if (cold_exists) {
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
    auto exec_bind1 = [&](const char *sql) -> bool {
        Statement st(db_, sql);
        if (!st) return false;
        st.bind_text(1, session_id);
        return st.step_done();
    };

    // 反向两阶段：先把数据完整写回主库并提交（幂等 INSERT OR IGNORE 防主键冲突死锁），
    // 再删归档库副本。中途掉电时主库已有完整数据可直接打开，绝不出现两头都没有的丢会话。
    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
        return false;
    }
    bool phase1_ok =
        exec_bind1(
            "INSERT OR IGNORE INTO main.events("
            "id, session_id, seq, ts, channel, kind, title, text, "
            "preview, artifact_id) SELECT id, session_id, seq, ts, channel, "
            "kind, title, text, preview, artifact_id FROM archive.archived_events "
            "WHERE session_id = ?") &&
        exec_bind1(
            "INSERT OR IGNORE INTO main.operations("
            "id, session_id, call_id, tool, command, args, "
            "workspace_root, cwd, started_at, finished_at, event_seq, "
            "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
            "exec_hostname, exec_boot_id) "
            "SELECT id, session_id, call_id, tool, command, args, "
            "workspace_root, cwd, started_at, finished_at, event_seq, "
            "result_seq, boot_id, pid, exec_host_kind, exec_host_id, "
            "exec_hostname, exec_boot_id FROM archive.archived_operations "
            "WHERE session_id = ?") &&
        exec_bind1(
            "INSERT OR IGNORE INTO main.session_state("
            "session_id, history, history_version, base_snapshot_id, head_msg_seq) "
            "SELECT session_id, history, history_version, base_snapshot_id, head_msg_seq "
            "FROM archive.archived_session_state WHERE session_id = ?") &&
        exec_bind1(
            "INSERT OR IGNORE INTO main.session_messages("
            "session_id, msg_seq, msg_id, role, content_json, is_barrier, barrier_kind, created_at) "
            "SELECT session_id, msg_seq, msg_id, role, content_json, is_barrier, barrier_kind, created_at "
            "FROM archive.archived_session_messages WHERE session_id = ?") &&
        exec_bind1(
            "INSERT OR IGNORE INTO main.history_snapshots("
            "snapshot_id, session_id, msg_seq, kind, base_history, history_version, created_at) "
            "SELECT snapshot_id, session_id, msg_seq, kind, base_history, history_version, created_at "
            "FROM archive.archived_history_snapshots WHERE session_id = ?") &&
        exec_bind1(
            "INSERT OR IGNORE INTO main.user_checkpoints("
            "session_id, entry_seq, history, created_at) "
            "SELECT session_id, entry_seq, history, created_at "
            "FROM archive.archived_user_checkpoints WHERE session_id = ?") &&
        exec_bind1(
            "DELETE FROM main.archived_sessions WHERE session_id = ?") &&
        exec_bind1("UPDATE main.sessions SET archived = 0 WHERE id = ?");
    if (!phase1_ok || !exec_sql(db_, "COMMIT;")) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }

    // 阶段 2：删归档库副本（归档库触发器自动清理归档 FTS）
    if (exec_sql(db_, "BEGIN IMMEDIATE;")) {
        const bool phase2_ok =
            exec_bind1(
                "DELETE FROM archive.archived_events WHERE session_id = ?") &&
            exec_bind1(
                "DELETE FROM archive.archived_operations WHERE session_id = ?") &&
            exec_bind1(
                "DELETE FROM archive.archived_session_state WHERE session_id = ?") &&
            exec_bind1(
                "DELETE FROM archive.archived_session_messages WHERE session_id = ?") &&
            exec_bind1(
                "DELETE FROM archive.archived_history_snapshots WHERE session_id = ?") &&
            exec_bind1(
                "DELETE FROM archive.archived_user_checkpoints WHERE session_id = ?");
        if (phase2_ok) {
            (void)exec_sql(db_, "COMMIT;");
        } else {
            (void)exec_sql(db_, "ROLLBACK;");
        }
    }

    std::int64_t ver = 0;
    if (read_history_version_only(db_, std::string(session_id), ver)) {
        history_versions_[std::string(session_id)] = ver;
    }
    if (session_id == current_id_) {
        current_archived_ = false;
        nlohmann::json h;
        std::int64_t v = 0;
        if (read_session_state_row(db_, std::string(session_id), h, v)) {
            history_ = std::move(h);
        }
    }
    (void)reload_sessions();
    return true;
}



bool SessionStore::reconcile_archive_state() {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr) {
        return true;
    }
    // 无损对账 1：若归档侧存在与主库热 events 同 (session_id, seq) 的副本
    //（上次两阶段归档在阶段 1 提交后、阶段 2 前中断留下），删掉归档侧重复副本，
    // 防止 search 的 events UNION ALL archived_events 把同一条事件搜出两次。
    if (!exec_sql(
            db_,
            "DELETE FROM archive.archived_events WHERE EXISTS ("
            "SELECT 1 FROM main.events me WHERE me.session_id = "
            "archive.archived_events.session_id AND me.seq = "
            "archive.archived_events.seq);",
            nullptr)) {
        return false;
    }
    // 若会话因上述清理在归档库已无事件但仍挂 archived_sessions 映射且主库无数据则不管；
    // 若主库已有该会话热数据（阶段 1 后中断），清除残留 archived_sessions 映射保证状态标记一致。
    if (!exec_sql(
            db_,
            "DELETE FROM main.archived_sessions WHERE session_id IN ("
            "SELECT a.session_id FROM main.archived_sessions a "
            "WHERE EXISTS (SELECT 1 FROM main.events me WHERE me.session_id = a.session_id));",
            nullptr)) {
        return false;
    }
    // 无损对账 2：主库 sessions 壳已不存在的孤儿 archived_sessions 映射，清理其映射与归档残留。
    {
        std::vector<std::string> orphans;
        Statement st(
            db_,
            "SELECT a.session_id FROM main.archived_sessions a "
            "WHERE NOT EXISTS (SELECT 1 FROM main.sessions s WHERE s.id = a.session_id)");
        if (st) {
            while (st.step_row()) {
                orphans.push_back(column_text(st.get(), 0));
            }
        }
        for (const std::string &sid : orphans) {
            auto del_one = [&](const char *sql) {
                Statement d(db_, sql);
                if (!d) return false;
                d.bind_text(1, sid);
                return d.step_done();
            };
            (void)del_one("DELETE FROM archive.archived_events WHERE session_id = ?");
            (void)del_one("DELETE FROM archive.archived_operations WHERE session_id = ?");
            (void)del_one("DELETE FROM archive.archived_session_state WHERE session_id = ?");
            (void)del_one("DELETE FROM archive.archived_session_messages WHERE session_id = ?");
            (void)del_one("DELETE FROM archive.archived_history_snapshots WHERE session_id = ?");
            (void)del_one("DELETE FROM archive.archived_user_checkpoints WHERE session_id = ?");
            (void)del_one("DELETE FROM main.archived_sessions WHERE session_id = ?");
        }
    }
    return true;
}

std::size_t SessionStore::archive_idle_sessions(
    std::time_t now, bool capacity_pressure) {
    // R9 DB-07 后台宽限 GC：由 StorageActor 维护调用链驱动（10 分钟节流一次，绝不在此频繁扫表）。
    {
        static std::atomic<std::int64_t> last_auto_gc_ms{0};
        const auto now_ms_v = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        std::int64_t prev = last_auto_gc_ms.load(std::memory_order_relaxed);
        if (now_ms_v - prev >= 10 * 60 * 1000 &&
            last_auto_gc_ms.compare_exchange_strong(prev, now_ms_v)) {
            std::uint64_t grace_ms = 3600000ull;
            if (const char *env_g = std::getenv("JING_ARTIFACT_GC_GRACE_MS"); env_g != nullptr && *env_g != '\0') {
                const unsigned long v = std::strtoul(env_g, nullptr, 10);
                if (v <= 86400000ul) grace_ms = static_cast<std::uint64_t>(v);
            }
            (void)gc_unreferenced_artifacts(grace_ms);
        }
    }
    std::unique_lock<std::recursive_mutex> store_lock(*mutex_);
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
    // 收集完候选后释放全局锁：每个会话在 archive_one_session 内各自短锁两阶段提交，
    // blob 文件 IO 也在锁外，避免后台归档长时间持锁卡住 UI/查询线程。
    store_lock.unlock();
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
    store_lock.lock();
    archive_in_progress_ = false;
    store_lock.unlock();
    (void)maybe_optimize_search_index();
    if (archived > 0) {
        // The WAL checkpoint is cheap; VACUUM rewrites the whole file, so
        // only run it when archiving actually left a meaningful fraction of
        // free pages (a large archived session leaves most pages free).
        std::lock_guard<std::recursive_mutex> lk(*mutex_);
        std::string sql_error;
        (void)exec_sql(db_, "PRAGMA wal_checkpoint(PASSIVE);",
                       &sql_error);
        if (vacuum_would_reclaim()) {
            (void)exec_sql(db_, "PRAGMA incremental_vacuum(64);", &sql_error);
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

            run("DELETE FROM archive.archived_events WHERE session_id = ?") &&
            run("DELETE FROM archive.archived_operations WHERE session_id = ?") &&
            run("DELETE FROM archive.archived_session_state WHERE session_id = ?") &&
            run("DELETE FROM archive.archived_session_messages WHERE session_id = ?") &&
            run("DELETE FROM archive.archived_history_snapshots WHERE session_id = ?") &&
            run("DELETE FROM archive.archived_user_checkpoints WHERE session_id = ?") &&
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
        (void)exec_sql(db_, "PRAGMA wal_checkpoint(PASSIVE);",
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

bool SessionStore::set_session_settings_for(
    std::string_view session_id, std::string model,
    std::string reasoning_effort, std::string permission_mode) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || session_id.empty() || model.empty() ||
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
        statement.bind_text(1, std::string(session_id));
        statement.bind_text(2, model);
        statement.bind_text(3, reasoning_effort);
        statement.bind_text(4, permission_mode);
        if (!statement.step_done()) {
            return false;
        }
    } catch (...) {
        return false;
    }
    if (session_id == current_id_) {
        model_ = model;
        reasoning_effort_ = reasoning_effort;
        permission_mode_ = permission_mode;
    }
    return true;
}

bool SessionStore::read_session_settings_for(
    std::string_view session_id, std::string &model,
    std::string &reasoning_effort, std::string &permission_mode) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    model.clear();
    reasoning_effort.clear();
    permission_mode.clear();
    if (db_ == nullptr || session_id.empty()) return false;
    if (session_id == current_id_) {
        model = model_;
        reasoning_effort = reasoning_effort_;
        permission_mode = permission_mode_;
        return true;
    }
    Statement statement(
        db_,
        "SELECT model, reasoning_effort, permission_mode "
        "FROM session_settings WHERE session_id = ?");
    if (!statement) return false;
    statement.bind_text(1, std::string(session_id));
    if (!statement.step_row()) return false;
    model = column_text(statement.get(), 0);
    reasoning_effort = column_text(statement.get(), 1);
    permission_mode = column_text(statement.get(), 2);
    return true;
}

bool SessionStore::set_session_settings(
    std::string model, std::string reasoning_effort,
    std::string permission_mode) {
    return set_session_settings_for(current_id_, std::move(model),
                                    std::move(reasoning_effort),
                                    std::move(permission_mode));
}
bool SessionStore::set_prompt_tokens(std::uint64_t tokens) {
    return set_prompt_tokens_for(current_id_, tokens);
}

bool SessionStore::set_prompt_tokens_for(std::string_view session_id,
                                         std::uint64_t tokens) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || session_id.empty()) {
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
        statement.bind_text(1, session_id);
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
    if (session_id == current_id_) {
        prompt_tokens_ = tokens;
    }
    return true;
}

bool SessionStore::set_context_window_cursor(std::uint64_t prefix_start,
                                             double bytes_per_token) {
    return set_context_window_cursor_for(current_id_, prefix_start,
                                         bytes_per_token);
}

bool SessionStore::set_context_window_cursor_for(
    std::string_view session_id, std::uint64_t prefix_start,
    double bytes_per_token) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || session_id.empty()) {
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
        statement.bind_text(1, session_id);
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
    if (session_id == current_id_) {
        context_prefix_start_ = prefix_start;
        context_bytes_per_token_ = bytes_per_token;
    }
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
            db_, "SELECT count(*) FROM archive.archived_events");
        if (statement && statement.step_row()) {
            stats.archived_events =
                static_cast<std::uint64_t>(
                    sqlite3_column_int64(statement.get(), 0));
        }
    }
    {
        Statement statement(
            db_, "SELECT count(*) FROM archive.archived_operations");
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr) {
        return std::unexpected("会话数据库未打开");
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
            {
        std::string quota_reason;
        if (!artifact_storage_available(data.size(), quota_reason)) {
            return std::unexpected(quota_reason);
        }
    }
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
    // TL-06：blob 落盘后 fsync 所在 blobs 目录，确保新目录项掉电持久（仅新写 blob 一次，去重命中不做）。
    {
        const int dir_fd = ::open(final_path.parent_path().c_str(),
                                  O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (dir_fd >= 0) {
            (void)::fsync(dir_fd);
            (void)::close(dir_fd);
        }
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
            "SELECT 1 FROM archive.archived_events WHERE artifact_id = ? "
            "UNION ALL "
            "SELECT 1 FROM artifact_refs WHERE artifact_id = ? "
            "UNION ALL "
            "SELECT 1 FROM jobs WHERE result LIKE '%' || ? || '%' "
            "LIMIT 1");
        if (!references) {
            return false;
        }
        references.bind_text(1, id);
        references.bind_text(2, id);
        references.bind_text(3, id);
        references.bind_text(4, id);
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

std::size_t SessionStore::gc_unreferenced_artifacts(std::uint64_t grace_ms) {
    std::vector<std::string> removed_ids;
    {
        std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
        if (db_ == nullptr) return 0;
        const std::int64_t cutoff = now_ms() - static_cast<std::int64_t>(grace_ms);
        std::vector<std::string> candidates;
        {
            Statement q(db_, "SELECT id FROM artifacts WHERE created_at < ? LIMIT 500");
            if (q) {
                q.bind_int64(1, cutoff);
                while (q.step_row()) candidates.push_back(column_text(q.get(), 0));
            }
        }
        if (candidates.empty()) return 0;
        if (!exec_sql(db_, "BEGIN IMMEDIATE;")) return 0;
        for (const auto &id : candidates) {
            bool referenced = false;
            {
                Statement r(db_,
                    "SELECT 1 FROM artifact_refs WHERE artifact_id = ? "
                    "UNION ALL SELECT 1 FROM events WHERE artifact_id = ? "
                    "UNION ALL SELECT 1 FROM archive.archived_events WHERE artifact_id = ? "
                    "UNION ALL SELECT 1 FROM jobs WHERE result LIKE '%' || ? || '%' LIMIT 1");
                if (r) {
                    r.bind_text(1, id); r.bind_text(2, id); r.bind_text(3, id); r.bind_text(4, id);
                    if (r.step_row()) referenced = true;
                }
            }
            if (referenced) continue;
            Statement del(db_, "DELETE FROM artifacts WHERE id = ?");
            if (del) {
                del.bind_text(1, id);
                if (del.step_done()) removed_ids.push_back(id);
            }
        }
        if (!exec_sql(db_, "COMMIT;")) {
            (void)exec_sql(db_, "ROLLBACK;");
            return 0;
        }
    }
    for (const auto &id : removed_ids) {
        std::error_code ec;
        std::filesystem::remove(root_ / "blobs" / id, ec);
        std::filesystem::remove(root_ / "archive" / "blobs" / id, ec);
    }
    return removed_ids.size();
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
            entry.text = artifact_omitted_preview(entry.text, artifact.error());
            // DB-07：保留 search_text 全文，不砍原文。
        }
    }
    const std::int64_t updated = now_ms();
    const bool own_tx = (write_batch_depth_ == 0);
    const bool ok = [&]() -> bool {
        if (own_tx && !exec_sql(db_, "BEGIN IMMEDIATE;")) {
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
            "text, artifact_id, preview) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)");
        if (!insert) {
            return false;
        }
        insert.bind_text(1, current_id_);
        insert.bind_int64(2, static_cast<std::int64_t>(entry.id));
        insert.bind_int64(3, entry.timestamp);
        insert.bind_text(4, channel_name(entry.channel));
        insert.bind_text(5, kind_name(entry.kind));
        insert.bind_text(6, entry.title);
        insert.bind_text(7, search_text);
        insert.bind_text(8, entry.artifact_id);
        insert.bind_text(9, entry.text);
        if (!insert.step_done()) {
        if (!entry.artifact_id.empty()) {
            Statement ar(db_, "INSERT OR IGNORE INTO artifact_refs(artifact_id, ref_kind, session_id, item_key, created_at) VALUES(?,'event',?,?,?)");
            if (ar) {
                ar.bind_text(1, entry.artifact_id); ar.bind_text(2, current_id_);
                ar.bind_text(3, (current_id_ + ":ev:" + std::to_string(entry.id)).c_str());
                ar.bind_int64(4, now_ms());
                (void)ar.step_done();
            }
        }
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
        if (own_tx) exec_sql(db_, "ROLLBACK;");
        return 0;
    }
    if (own_tx && !exec_sql(db_, "COMMIT;")) {
        if (own_tx) exec_sql(db_, "ROLLBACK;");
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

// 调用方须已持 store_lock 且已开启写事务；本函数不自行 BEGIN/COMMIT。
bool SessionStore::insert_event_in_tx(
    std::string_view session_id, Entry::Channel channel, Entry::Kind kind,
    std::string title, std::string text, std::int64_t timestamp,
    std::string *out_target_title, std::uint64_t *out_seq) {
    if (session_id.empty()) {
        return false;
    }
    std::string target_title;
    {
        Statement select(db_, "SELECT title FROM sessions WHERE id = ?");
        if (!select) {
            return false;
        }
        select.bind_text(1, session_id);
        if (!select.step_row()) {
            return false;
        }
        target_title = column_text(select.get(), 0);
    }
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
            stored_text = artifact_omitted_preview(stored_text, artifact.error());
            // DB-07：保留 search_text 全文，不砍原文。
        }
    }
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
        next_seq = sqlite3_column_int64(seq_statement.get(), 0);
        if (next_seq <= 0) {
            return false;
        }
    }
    Statement insert(
        db_,
        "INSERT INTO main.events(session_id, seq, ts, channel, kind, title, "
        "text, artifact_id, preview) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)");
    if (!insert) {
        return false;
    }
    insert.bind_text(1, session_id);
    insert.bind_int64(2, next_seq);
    insert.bind_int64(3, ts);
    insert.bind_text(4, channel_name(channel));
    insert.bind_text(5, kind_name(kind));
    insert.bind_text(6, title);
    insert.bind_text(7, search_text);
    insert.bind_text(8, artifact_id_text);
    insert.bind_text(9, stored_text);
    if (!insert.step_done()) {
        return false;
    }
    Statement update(
        db_,
        "UPDATE main.sessions SET title = ?, updated_at = ?, "
        "entry_count = entry_count + 1 WHERE id = ?");
    if (!update) {
        return false;
    }
    update.bind_text(1, target_title);
    update.bind_int64(2, ts);
    update.bind_text(3, session_id);
    if (!update.step_done()) {
        return false;
    }
    if (out_target_title != nullptr) {
        *out_target_title = std::move(target_title);
    }
    if (out_seq != nullptr) {
        *out_seq = static_cast<std::uint64_t>(next_seq);
    }
    if (!artifact_id_text.empty()) {
        Statement ar(db_, "INSERT OR IGNORE INTO artifact_refs(artifact_id, ref_kind, session_id, item_key, created_at) VALUES(?,'event',?,?,?)");
        if (ar) {
            ar.bind_text(1, artifact_id_text); ar.bind_text(2, session_id);
            ar.bind_text(3, (std::string(session_id) + ":ev:" + std::to_string(next_seq)).c_str());
            ar.bind_int64(4, now_ms());
            (void)ar.step_done();
        }
    }
    return true;
}

bool SessionStore::append_to(std::string_view session_id,
                             Entry::Channel channel, Entry::Kind kind,
                             std::string title, std::string text,
                             std::int64_t timestamp) {
    return append_to_seq(session_id, channel, kind, std::move(title),
                         std::move(text), timestamp) != 0;
}

std::uint64_t SessionStore::append_to_seq(std::string_view session_id,
                              Entry::Channel channel, Entry::Kind kind,
                              std::string title, std::string text,
                              std::int64_t timestamp) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (session_id.empty()) {
        return 0;
    }
    std::uint64_t entry_seq = 0;
    if (session_id == current_id_) {
        return append(channel, kind, std::move(title), std::move(text),
                      timestamp);
    }
    const std::int64_t ts = timestamp > 0 ? timestamp : now_ms();
    const bool own_tx = (write_batch_depth_ == 0);
    if (own_tx && !exec_sql(db_, "BEGIN IMMEDIATE;")) {
        return 0;
    }
    std::string target_title;
    if (!insert_event_in_tx(session_id, channel, kind, std::move(title),
                            std::move(text), ts, &target_title, &entry_seq)) {
        if (own_tx) exec_sql(db_, "ROLLBACK;");
        return 0;
    }
    if (own_tx && !exec_sql(db_, "COMMIT;")) {
        exec_sql(db_, "ROLLBACK;");
        return 0;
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
    return entry_seq;
}
bool SessionStore::merge_events_atomic(
    std::string_view target_id, const std::vector<Entry> &entries,
    std::string_view source_id, std::size_t *merged_out) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (merged_out != nullptr) {
        *merged_out = 0;
    }
    if (db_ == nullptr || target_id.empty() || entries.empty()) {
        return entries.empty() && db_ != nullptr;
    }
    const std::string tid(target_id);
    const std::string idem_key =
        "session_merge_done:" + tid + ":" + std::string(source_id) + ":" +
        std::to_string(entries.front().id) + ":" +
        std::to_string(entries.back().id) + ":" +
        std::to_string(entries.size());

    // 拼接给模型阅读的合并上下文（不写 events 表以免污染 UI 最后一条事件，
    // 也不直接塞 tool 角色避免孤儿 tool_call_id 触发 400）。
    std::string context_text =
        "[会话合并参考：以下来自会话 " + std::string(source_id) +
        " 的合并历史记录，供上下文参考，请结合后续用户指令自然使用]\n";
    for (const Entry &e : entries) {
        std::string line = "- [" + std::to_string(e.id) + " " +
                           channel_name(e.channel) + "/" +
                           kind_name(e.kind) + "] ";
        if (!e.title.empty() && e.title != "你" && e.title != "景") {
            line += e.title + ": ";
        }
        line += e.text;
        if (line.size() > 8192) {
            line.resize(8192);
        }
        if (context_text.size() + line.size() > 96u * 1024u) {
            context_text += "- …（其余合并内容详见界面事件流）\n";
            break;
        }
        context_text += line + "\n";
    }

    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
        return false;
    }
    bool ok = true;
    nlohmann::json next_hist;
    std::int64_t next_ver = 1;
    {
        // 幂等键已存在说明同范围此前已完整提交，重试直接返回不重复插入
        Statement dup(db_, "SELECT 1 FROM main.app_settings WHERE key = ?");
        if (!dup) {
            ok = false;
        } else {
            dup.bind_text(1, idem_key);
            if (dup.step_row()) {
                if (!exec_sql(db_, "COMMIT;")) {
                    exec_sql(db_, "ROLLBACK;");
                    return false;
                }
                if (merged_out != nullptr) {
                    *merged_out = entries.size();
                }
                return true;
            }
        }
    }

    if (ok) {
        for (const Entry &e : entries) {
            if (!insert_event_in_tx(tid, e.channel, e.kind, e.title, e.text,
                                    e.timestamp, nullptr)) {
                ok = false;
                break;
            }
        }
    }
    if (ok) {
        // 同步模型 session_state.history（同事务、版本 +1），让模型也看得到合并内容
        nlohmann::json cur_hist = nlohmann::json::array();
        std::int64_t cur_ver = 0;
        if (!read_session_state_row(db_, tid, cur_hist, cur_ver)) {
            ok = false;
        } else {
            next_hist = std::move(cur_hist);
            next_hist.push_back(nlohmann::json{
                {"role", "user"},
                {"content", context_text},
                {"merged_context", true}
            });
            repair_tool_pairing(next_hist);
            bool hist_wrote = false;
            if (!append_or_barrier_tx(tid, next_hist, cur_ver, next_ver, hist_wrote, "merge")) {
                ok = false;
            }
        }
    }
    if (ok) {
        Statement mark(
            db_,
            "INSERT INTO main.app_settings(key, value, updated_at) "
            "VALUES(?, '1', ?) ON CONFLICT(key) DO UPDATE SET "
            "value = '1', updated_at = excluded.updated_at");
        if (!mark) {
            ok = false;
        } else {
            mark.bind_text(1, idem_key);
            mark.bind_int64(2, now_ms());
            ok = mark.step_done();
        }
    }
    if (!ok || !exec_sql(db_, "COMMIT;")) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    history_versions_[tid] = next_ver;
    if (tid == current_id_) {
        history_ = std::move(next_hist);
        entries_snapshot_.reset();
        (void)load_current(tid, 0);
    }
    (void)reload_sessions();
    if (merged_out != nullptr) {
        *merged_out = entries.size();
    }
    return true;
}

bool SessionStore::run_write_batch(const std::function<bool()> &fn) {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr || !fn) {
        return false;
    }
    const bool outer = (write_batch_depth_ == 0);
    if (outer) {
        if (!exec_sql(db_, "BEGIN IMMEDIATE;")) {
            return false;
        }
        write_batch_failed_ = false;
    }
    ++write_batch_depth_;
    bool ok = false;
    try {
        ok = fn();
    } catch (...) {
        ok = false;
    }
    --write_batch_depth_;
    if (!ok) {
        write_batch_failed_ = true;
    }
    if (!outer) {
        return ok && !write_batch_failed_;
    }
    if (!write_batch_failed_) {
        if (exec_sql(db_, "COMMIT;")) {
            return true;
        }
    }
    (void)exec_sql(db_, "ROLLBACK;");
    // 回滚后重新加载内存缓存，杜绝内层 append 已改内存 entries_ 但事务回滚的脏缓存
    (void)reload_sessions();
    if (!current_id_.empty()) {
        (void)load_current(current_id_, 0);
    }
    return false;
}



namespace {



// 只读 history_version 整数列：无冲突 CAS 预检不读取/解压/解析旧 history blob。
// 行不存在时 out_version=0 且返回 true；仅 SQL 准备失败返回 false。
bool read_history_version_only(sqlite3 *db, const std::string &session_id,
                               std::int64_t &out_version) {
    out_version = 0;
    Statement select(
        db, "SELECT history_version FROM session_state WHERE session_id = ?");
    if (!select) {
        return false;
    }
    select.bind_text(1, session_id);
    if (select.step_row()) {
        out_version = sqlite3_column_int64(select.get(), 0);
    }
    return true;
}



} // namespace

bool SessionStore::append_or_barrier_tx(const std::string &sid, const nlohmann::json &hist,
                                         std::int64_t cur_version, std::int64_t &out_new_version,
                                         bool &out_wrote, const char *explicit_barrier_kind,
                                         const std::vector<std::uint64_t> *precomputed_cur_hashes,
                                         bool force_version_bump) {
    out_new_version = cur_version;
    out_wrote = false;
    if (db_ == nullptr || sid.empty() || !hist.is_array()) return false;

    std::vector<std::uint64_t> prev_hashes;
    const auto pv_it = persisted_hash_version_.find(sid);
    if (pv_it != persisted_hash_version_.end() && pv_it->second == cur_version &&
        persisted_msg_hashes_.count(sid) != 0) {
        prev_hashes = persisted_msg_hashes_[sid];
    } else {
        // 缓存版本与磁盘 cur_version 不符（被其它实例推进过）：以 DB 当前重放为 diff 基准，绝不拿过期指纹。
        nlohmann::json raw_disk = nlohmann::json::array();
        std::int64_t dver = 0;
        if (!read_history_from_messages(db_, sid, "session_state", "session_messages",
                                        "history_snapshots", raw_disk, dver, true)) return false;
        prev_hashes = hash_history_messages(raw_disk);
        persisted_msg_hashes_[sid] = prev_hashes;
        persisted_hash_version_[sid] = cur_version;
    }
    std::vector<std::uint64_t> cur_hashes = precomputed_cur_hashes != nullptr
        ? *precomputed_cur_hashes : hash_history_messages(hist);
    if (prev_hashes == cur_hashes) {
        if (!force_version_bump) return true;
        // 冲突合并保留 disk 原时间线：内容零新增行，但仍按原 CAS 契约推进 history_version。
        out_new_version = cur_version + 1;
        Statement upv(db_, "UPDATE session_state SET history_version = ? WHERE session_id = ?");
        if (!upv) return false;
        upv.bind_int64(1, out_new_version); upv.bind_text(2, sid);
        if (!upv.step_done()) return false;
        persisted_hash_version_[sid] = out_new_version;
        history_versions_[sid] = out_new_version;
        out_wrote = true;
        return true;
    }

    std::size_t common = 0;
    const std::size_t min_n = std::min(prev_hashes.size(), cur_hashes.size());
    while (common < min_n && prev_hashes[common] == cur_hashes[common]) ++common;
    const bool pure_append = (common == prev_hashes.size());

    std::string base_snap;
    std::int64_t head_seq = 0;
    {
        Statement st(db_, "SELECT base_snapshot_id, head_msg_seq FROM session_state WHERE session_id = ?");
        if (!st) return false;
        st.bind_text(1, sid);
        if (st.step_row()) {
            base_snap = column_text(st.get(), 0);
            head_seq = sqlite3_column_int64(st.get(), 1);
        } else {
            Statement ins(db_, "INSERT INTO session_state(session_id, history, history_version, base_snapshot_id, head_msg_seq) VALUES(?, '[]', 0, '', 0)");
            if (!ins) return false;
            ins.bind_text(1, sid);
            if (!ins.step_done()) return false;
        }
    }

    if (pure_append) {
        for (std::size_t i = prev_hashes.size(); i < cur_hashes.size(); ++i) {
            const std::string mid = make_msg_uuid32();
            head_seq += 1;
            const std::string cj = hist[i].dump();
            const std::string role = hist[i].value("role", std::string(""));
            Statement ins(db_, "INSERT INTO session_messages(session_id, msg_seq, msg_id, role, content_json, is_barrier, barrier_kind, created_at) VALUES(?,?,?,?,?,0,'',?)");
            if (!ins) return false;
            ins.bind_text(1, sid); ins.bind_int64(2, head_seq); ins.bind_text(3, mid);
            ins.bind_text(4, role); ins.bind_text(5, cj); ins.bind_int64(6, now_ms());
            if (!ins.step_done()) return false;
            register_artifact_refs_tx(db_, sid, "message", mid, hist[i]);
        }
    } else {
        std::string kind = explicit_barrier_kind != nullptr ? std::string(explicit_barrier_kind) : std::string();
        if (kind.empty()) {
            std::string first_c;
            if (!hist.empty() && hist[0].is_object() && hist[0].contains("content") && hist[0]["content"].is_string()) {
                first_c = hist[0]["content"].get<std::string>();
            }
            if (first_c.find("【较早对话摘要】") != std::string::npos) kind = "compact";
            else kind = "rewrite_or_truncate";
        }
        const std::string snapshot_id = make_msg_uuid32();
        const std::string mid = make_msg_uuid32();
        head_seq += 1;
        {
            Statement ins(db_, "INSERT INTO session_messages(session_id, msg_seq, msg_id, role, content_json, is_barrier, barrier_kind, created_at) VALUES(?,?,?,'barrier',?,1,?,?)");
            if (!ins) return false;
            const std::string bj = nlohmann::json{{"kind", kind}, {"snapshot_id", snapshot_id}, {"base_size", hist.size()}}.dump();
            ins.bind_text(1, sid); ins.bind_int64(2, head_seq); ins.bind_text(3, mid);
            ins.bind_text(4, bj); ins.bind_text(5, kind); ins.bind_int64(6, now_ms());
            if (!ins.step_done()) return false;
        }
        const std::string compressed = compress_history(hist.dump());
        if (compressed.empty()) return false;
        {
            Statement sps(db_, "INSERT INTO history_snapshots(snapshot_id, session_id, msg_seq, kind, base_history, history_version, created_at) VALUES(?,?,?,?,?,?,?)");
            if (!sps) return false;
            sps.bind_text(1, snapshot_id); sps.bind_text(2, sid); sps.bind_int64(3, head_seq);
            sps.bind_text(4, kind); sps.bind_blob(5, compressed);
            sps.bind_int64(6, cur_version + 1); sps.bind_int64(7, now_ms());
            if (!sps.step_done()) return false;
        }
        base_snap = snapshot_id;
        register_artifact_refs_tx(db_, sid, "snapshot", snapshot_id, hist);
    }

    out_new_version = cur_version + 1;
    Statement up(db_, "INSERT INTO session_state(session_id, history, history_version, base_snapshot_id, head_msg_seq) "
                      "VALUES(?, '[]', ?, ?, ?) ON CONFLICT(session_id) DO UPDATE SET "
                      "history = '[]', history_version = excluded.history_version, "
                      "base_snapshot_id = excluded.base_snapshot_id, head_msg_seq = excluded.head_msg_seq");
    if (!up) return false;
    up.bind_text(1, sid); up.bind_int64(2, out_new_version);
    up.bind_text(3, base_snap); up.bind_int64(4, head_seq);
    if (!up.step_done()) return false;

    persisted_msg_hashes_[sid] = std::move(cur_hashes);
    persisted_hash_version_[sid] = out_new_version;
    history_versions_[sid] = out_new_version;
    out_wrote = true;
    return true;
}

bool SessionStore::save_history_cas_merge(const std::string &session_id,
                                          const nlohmann::json &incoming,
                                          bool update_current_memory) {
    if (session_id.empty() || !incoming.is_array()) return false;
    last_history_save_forked_ = false;
    std::int64_t expected = 0;
    if (const auto it = history_versions_.find(session_id);
        it != history_versions_.end()) {
        expected = it->second;
    } else if (!read_history_version_only(db_, session_id, expected)) {
        return false;
    }

    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) return false;
    std::int64_t cur_version = 0;
    if (!read_history_version_only(db_, session_id, cur_version)) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }

    nlohmann::json to_write;
    if (cur_version == expected) {
        to_write = incoming;
        const bool pairing_was_ok = has_valid_tool_pairing(to_write);
        repair_tool_pairing(to_write);
        if (!pairing_was_ok) last_history_save_forked_ = true;
    } else {
        nlohmann::json disk_hist = nlohmann::json::array();
        std::int64_t disk_ver = cur_version;
        if (!read_session_state_row(db_, session_id, disk_hist, disk_ver)) {
            (void)exec_sql(db_, "ROLLBACK;");
            return false;
        }
        auto resolution = resolve_diverged_history(disk_hist, incoming);
        to_write = std::move(resolution.chosen);
        if (resolution.had_true_fork) {
            std::fprintf(stderr, "jing: 历史版本分叉 session=%s expected=%lld cur=%lld，保留已提交 disk 时间线（%zu 条），舍弃 local（%zu 条）\n",
                         session_id.c_str(), static_cast<long long>(expected),
                         static_cast<long long>(cur_version), disk_hist.size(), incoming.size());
        }
        repair_tool_pairing(to_write);
        last_history_save_forked_ = (to_write != incoming);
    }

    std::int64_t final_version = cur_version;
    bool wrote = false;
    if (!append_or_barrier_tx(session_id, to_write, cur_version, final_version, wrote, nullptr, nullptr,
                              /*force_version_bump=*/cur_version != expected)) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (!exec_sql(db_, "COMMIT;")) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    history_versions_[session_id] = final_version;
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
    std::int64_t cur_version = 0;
    if (!read_history_version_only(db_, sid, cur_version)) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (cur_version != expected_version) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    std::int64_t next_version = cur_version + 1;
    bool wrote = false;
    nlohmann::json sanitized = history;
    repair_tool_pairing(sanitized);
    if (!append_or_barrier_tx(sid, sanitized, cur_version, next_version, wrote)) {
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
    std::int64_t version = 0;
    if (!read_history_version_only(db_, sid, version)) {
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

bool SessionStore::save_history_snapshot_for(
    std::string_view session_id, const nlohmann::json &snapshot_history,
    bool *out_needs_resync) {
    if (out_needs_resync != nullptr) *out_needs_resync = false;
    if (session_id.empty() || !snapshot_history.is_array()) return false;
    const std::string sid(session_id);

    nlohmann::json repaired_hist;
    const nlohmann::json *effective = &snapshot_history;
    bool was_repaired = false;
    if (!has_valid_tool_pairing(snapshot_history)) {
        repaired_hist = snapshot_history;
        repair_tool_pairing(repaired_hist);
        effective = &repaired_hist;
        was_repaired = true;
    }

    // 锁外预计算消息指纹序列，锁内只做 u64 向量比对与新增行 INSERT（杜绝锁内 10MB 逐条 dump 卡 UI）。
    std::vector<std::uint64_t> pre_hashes = hash_history_messages(*effective);
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr) return false;
    std::int64_t expected = 0;
    if (const auto it = history_versions_.find(sid); it != history_versions_.end()) {
        expected = it->second;
    } else if (!read_history_version_only(db_, sid, expected)) {
        return false;
    }
    if (!exec_sql(db_, "BEGIN IMMEDIATE;")) return false;
    std::int64_t cur_version = 0;
    if (!read_history_version_only(db_, sid, cur_version)) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (cur_version != expected) {
        (void)exec_sql(db_, "ROLLBACK;");
        last_history_save_forked_ = false;
        const bool ok = save_history_cas_merge(sid, *effective, false);
        if (out_needs_resync != nullptr) *out_needs_resync = ok && last_history_save_forked_;
        return ok;
    }
    std::int64_t next_version = cur_version;
    bool wrote = false;
    if (!append_or_barrier_tx(sid, *effective, cur_version, next_version, wrote, nullptr, &pre_hashes)) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    if (!exec_sql(db_, "COMMIT;")) {
        (void)exec_sql(db_, "ROLLBACK;");
        return false;
    }
    history_versions_[sid] = next_version;
    if (out_needs_resync != nullptr) *out_needs_resync = was_repaired;
    return true;
}


nlohmann::json SessionStore::stored_history_for(std::string_view session_id) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    nlohmann::json out = nlohmann::json::array();
    if (db_ == nullptr || session_id.empty()) {
        return out;
    }
    std::int64_t ver = 0;
    (void)read_session_state_row(db_, std::string(session_id), out, ver);
    return out;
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
    // PASSIVE 不阻塞并发读写连接（TRUNCATE 会等所有读者退出导致卡锁）
    return sqlite3_wal_checkpoint_v2(db_, nullptr,
                                     SQLITE_CHECKPOINT_PASSIVE, nullptr,
                                     nullptr) == SQLITE_OK;
}

std::expected<void, std::string>
SessionStore::snapshot(const std::filesystem::path &destination) {
    {
        std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
        if (!checkpoint()) {
            return std::unexpected("SQLite WAL checkpoint 失败");
        }
    }
    // create_storage_snapshot（含 syncfs 与 btrfs 子进程）在锁外后台执行，不持库锁
    return create_storage_snapshot(root_, destination);
}

std::expected<std::optional<std::filesystem::path>, std::string>
SessionStore::automatic_snapshot(std::size_t keep) {
    {
        std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
        if (snapshot_supported_cache_ && !*snapshot_supported_cache_) {
            return std::optional<std::filesystem::path>{};
        }
        if (!checkpoint()) {
            return std::unexpected("SQLite WAL checkpoint 失败");
        }
    }
    // 能力探测、syncfs、btrfs 子进程快照与旧快照清理全部在 store_lock 之外执行
    auto capabilities = detect_storage_capabilities(root_);
    if (!capabilities) {
        return std::unexpected(capabilities.error());
    }
    {
        std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
        snapshot_supported_cache_ = capabilities->snapshot_supported;
    }
    if (!capabilities->snapshot_supported) {
        return std::optional<std::filesystem::path>{};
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
    const auto bind_common_branch = [&](Statement &st, int &bind) {
        // 绑定顺序与 inner_conds 严格一致：scoped session_id, since, until, channel, kind, LIMIT
        if (scoped) {
            st.bind_text(bind++, *session_id);
        }
        if (has_since) {
            st.bind_int64(bind++, since_ms);
        }
        if (has_until) {
            st.bind_int64(bind++, until_ms);
        }
        if (has_channel) {
            st.bind_text(bind++, channel);
        }
        if (has_kind) {
            st.bind_text(bind++, kind);
        }
        st.bind_int64(bind++, static_cast<std::int64_t>(limit));
    };
    const auto common_conds = [&](const std::string &p) {
        std::string out;
        if (scoped) {
            out += " AND " + p + ".session_id = ?";
        }
        if (has_since) {
            out += " AND " + p + ".ts >= ?";
        }
        if (has_until) {
            out += " AND " + p + ".ts <= ?";
        }
        if (has_channel) {
            out += " AND " + p + ".channel = ?";
        }
        if (has_kind) {
            out += " AND " + p + ".kind = ?";
        }
        return out;
    };

    // 纯时间窗浏览：下推各分支过滤与 LIMIT 后再合并排序，不物化全窗口。
    if (text.empty()) {
        const std::int64_t low = has_since ? since_ms : 0;
        const std::int64_t high =
            has_until ? until_ms : std::numeric_limits<std::int64_t>::max();
        // 注意：纯时间窗分支单独绑定 low/high（替代通用 bind_common 的 since/until），
        // 为避免重复参数绑定歧义，这里直接用显式完整绑定。
        std::string extra;
        if (scoped) extra += " AND session_id = ?";
        if (has_channel) extra += " AND channel = ?";
        if (has_kind) extra += " AND kind = ?";
        const std::string sql =
            "SELECT session_id, seq, ts, channel, kind, title, snippet, "
            "0.0 FROM ("
            "SELECT * FROM (SELECT session_id, seq, ts, channel, kind, title, "
            "substr(COALESCE(NULLIF(preview, ''), text), 1, 240) AS snippet "
            "FROM main.events WHERE ts >= ? AND ts <= ?" + extra +
            " ORDER BY ts DESC, id DESC LIMIT ?) UNION ALL SELECT * FROM ("
            "SELECT session_id, seq, ts, channel, kind, title, "
            "substr(COALESCE(NULLIF(preview, ''), text), 1, 240) "
            "FROM archive.archived_events WHERE ts >= ? AND ts <= ?" + extra +
            " ORDER BY ts DESC, id DESC LIMIT ?)"
            ") ORDER BY ts DESC, seq DESC LIMIT ?";
        Statement statement(db_, sql.c_str());
        if (statement) {
            int bind = 1;
            for (int branch = 0; branch < 2; ++branch) {
                statement.bind_int64(bind++, low);
                statement.bind_int64(bind++, high);
                if (scoped) statement.bind_text(bind++, *session_id);
                if (has_channel) statement.bind_text(bind++, channel);
                if (has_kind) statement.bind_text(bind++, kind);
                statement.bind_int64(bind++, static_cast<std::int64_t>(limit));
            }
            statement.bind_int64(bind++, static_cast<std::int64_t>(limit));
            collect(statement);
        }
        std::reverse(hits.begin(), hits.end());
        return hits;
    }

    const bool use_fts = utf8_codepoints(text) >= 3 &&
                         text.find('\0') == std::string::npos;
    if (use_fts) {
        // external-content FTS5：子查询 FROM main.events_fts / archive.archived_events_fts
        // 带显式 schema 前缀；FTS5 语法要求 MATCH/bm25/snippet 操作数写裸表名。
        const std::string inner1 =
            "SELECT e.session_id AS session_id, e.seq AS seq, "
            "e.ts AS ts, e.channel AS channel, e.kind AS kind, "
            "e.title AS title, f.snippet AS snippet, f.score AS score "
            "FROM (SELECT rowid, "
            "snippet(events_fts, 1, '[', ']', '…', 12) AS snippet, "
            "bm25(events_fts) AS score FROM main.events_fts "
            "WHERE events_fts MATCH ?) f "
            "JOIN main.events e ON e.id = f.rowid WHERE 1=1" +
            common_conds("e") + " ORDER BY f.score, e.ts DESC, e.id DESC LIMIT ?";
        const std::string inner2 =
            "SELECT e.session_id AS session_id, e.seq AS seq, "
            "e.ts AS ts, e.channel AS channel, e.kind AS kind, "
            "e.title AS title, f.snippet AS snippet, f.score AS score "
            "FROM (SELECT rowid, "
            "snippet(archived_events_fts, 1, '[', ']', '…', 12) AS snippet, "
            "bm25(archived_events_fts) AS score "
            "FROM archive.archived_events_fts "
            "WHERE archived_events_fts MATCH ?) f "
            "JOIN archive.archived_events e ON e.id = f.rowid WHERE 1=1" +
            common_conds("e") + " ORDER BY f.score, e.ts DESC, e.id DESC LIMIT ?";
        const std::string sql =
            "SELECT session_id, seq, ts, channel, kind, title, "
            "snippet, score FROM (SELECT * FROM (" + inner1 +
            ") UNION ALL SELECT * FROM (" + inner2 +
            ")) ORDER BY score, ts DESC, seq DESC LIMIT ?";
        Statement statement(db_, sql.c_str());
        if (statement) {
            const std::string match = "\"" + escape_fts(text) + "\"";
            int bind = 1;
            for (int branch = 0; branch < 2; ++branch) {
                statement.bind_text(bind++, match);
                bind_common_branch(statement, bind);
            }
            statement.bind_int64(bind++, static_cast<std::int64_t>(limit));
            collect(statement);
        }
        // DB-09：FTS 已索引全文，≥3 字 FTS 无命中即真无精确子串，不再回落 LIKE 全表扫。
        return hits;
    }

    // 1~2 字中文等短词：走 (ts DESC, id DESC) 索引倒序扫描 + instr 全文匹配
    // （events.text 存全文，不再漏 preview 之后内文；不用 LIKE '%..%' 前导通配和 lower()），
    // 各分支过滤下推 + LIMIT 下推包裹，命中数凑够 LIMIT 即提前停止，不裸扫全库。
    const std::string short_inner1 =
        "SELECT session_id, seq, ts, channel, kind, title, "
        "substr(text, 1, 240) AS snippet FROM main.events WHERE "
        "(instr(title, ?) > 0 OR instr(text, ?) > 0)" +
        common_conds("main.events") +
        " ORDER BY ts DESC, id DESC LIMIT ?";
    const std::string short_inner2 =
        "SELECT session_id, seq, ts, channel, kind, title, "
        "substr(text, 1, 240) AS snippet FROM archive.archived_events WHERE "
        "(instr(title, ?) > 0 OR instr(text, ?) > 0)" +
        common_conds("archive.archived_events") +
        " ORDER BY ts DESC, id DESC LIMIT ?";
    const std::string sql =
        "SELECT session_id, seq, ts, channel, kind, title, snippet, 0.0 FROM (SELECT * FROM (" +
        short_inner1 + ") UNION ALL SELECT * FROM (" + short_inner2 +
        ")) ORDER BY ts DESC, seq DESC LIMIT ?";
    Statement statement(db_, sql.c_str());
    if (statement) {
        int bind = 1;
        for (int branch = 0; branch < 2; ++branch) {
            statement.bind_text(bind++, text);
            statement.bind_text(bind++, text);
            bind_common_branch(statement, bind);
        }
        statement.bind_int64(bind++, static_cast<std::int64_t>(limit));
        collect(statement);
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
        "SELECT seq, ts, channel, kind, title, "
        "COALESCE(NULLIF(preview, ''), text) AS text, artifact_id "
        "FROM main.events WHERE session_id = ? AND seq > ? "
        "UNION ALL "
        "SELECT seq, ts, channel, kind, title, "
        "COALESCE(NULLIF(preview, ''), text) AS text, artifact_id "
        "FROM archive.archived_events WHERE session_id = ? AND seq > ?"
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
SessionStore::export_open_pack(
    const std::filesystem::path &out_dir,
    std::string_view session_id_filter) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
    if (db_ == nullptr) {
        return std::unexpected("会话数据库未打开");
    }
    if (out_dir.empty()) {
        return std::unexpected("导出目录不能为空");
    }
    struct SessionRow {
        std::string id;
        std::string title;
        std::string parent_id;
        std::int64_t created_at = 0;
        std::int64_t updated_at = 0;
        bool archived = false;
    };
    std::vector<SessionRow> rows;
    {
        const char *sql =
            session_id_filter.empty()
                ? "SELECT id, title, created_at, updated_at, parent_id, archived FROM sessions ORDER BY created_at"
                : "SELECT id, title, created_at, updated_at, parent_id, archived FROM sessions WHERE id = ? ORDER BY created_at";
        Statement st(db_, sql);
        if (!st) return std::unexpected("不能查询会话列表");
        if (!session_id_filter.empty()) {
            st.bind_text(1, session_id_filter);
        }
        while (st.step_row()) {
            SessionRow r;
            r.id = column_text(st.get(), 0);
            r.title = column_text(st.get(), 1);
            r.created_at = sqlite3_column_int64(st.get(), 2);
            r.updated_at = sqlite3_column_int64(st.get(), 3);
            r.parent_id = column_text(st.get(), 4);
            r.archived = sqlite3_column_int64(st.get(), 5) != 0;
            rows.push_back(std::move(r));
        }
    }
    if (rows.empty()) {
        return std::unexpected(session_id_filter.empty()
                                   ? std::string("没有可导出的会话")
                                   : ("指定会话不存在: " + std::string(session_id_filter)));
    }

    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);
    if (ec) return std::unexpected("创建导出目录失败: " + ec.message());

    const auto dump_line = [](const nlohmann::json &v) {
        return v.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    };
    auto write_text_file = [&](const std::filesystem::path &p,
                               const std::string &content) -> bool {
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
        return f.good();
    };

    nlohmann::json manifest_sessions = nlohmann::json::array();
    std::set<std::string> exported_artifact_files;

    for (const SessionRow &r : rows) {
        const std::string rel_dir = "sessions/" + r.id;
        const std::filesystem::path sess_dir = out_dir / rel_dir;
        std::filesystem::create_directories(sess_dir, ec);
        if (ec) return std::unexpected("创建会话导出子目录失败: " + ec.message());

        // Full model messages history (one complete message JSON per line):
        const nlohmann::json hist = stored_history_for(r.id);
        std::string history_text;
        std::size_t msg_count = 0;
        if (hist.is_array()) {
            for (const auto &m : hist) {
                history_text += dump_line(m) + "\n";
                ++msg_count;
            }
        }
        if (!write_text_file(sess_dir / "history.jsonl", history_text)) {
            return std::unexpected("写入 history.jsonl 失败: " + r.id);
        }

        // Full event stream rows:
        std::string events_text;
        std::size_t event_count = 0;
        std::set<std::string> aid_set;
        {
            Statement es(db_,
                         "SELECT seq, ts, channel, kind, title, text, artifact_id "
                         "FROM events WHERE session_id = ? ORDER BY seq");
            if (!es) return std::unexpected("不能查询事件表");
            es.bind_text(1, r.id);
            while (es.step_row()) {
                const std::string aid = column_text(es.get(), 6);
                nlohmann::json ev = {
                    {"seq", sqlite3_column_int64(es.get(), 0)},
                    {"ts", sqlite3_column_int64(es.get(), 1)},
                    {"channel", column_text(es.get(), 2)},
                    {"kind", column_text(es.get(), 3)},
                    {"title", column_text(es.get(), 4)},
                    {"text", column_text(es.get(), 5)},
                };
                if (!aid.empty()) ev["artifact_id"] = aid;
                events_text += dump_line(ev) + "\n";
                ++event_count;
                if (!aid.empty()) aid_set.insert(aid);
            }
        }
        if (!write_text_file(sess_dir / "events.jsonl", events_text)) {
            return std::unexpected("写入 events.jsonl 失败: " + r.id);
        }

        // Also collect artifact references from artifact_refs:
        {
            Statement ars(db_,
                          "SELECT DISTINCT artifact_id FROM artifact_refs WHERE session_id = ?");
            if (ars) {
                ars.bind_text(1, r.id);
                while (ars.step_row()) {
                    const std::string aid = column_text(ars.get(), 0);
                    if (!aid.empty()) aid_set.insert(aid);
                }
            }
        }

        std::error_code dir_ec;
        std::filesystem::create_directories(out_dir / "artifacts", dir_ec);
        nlohmann::json art_list = nlohmann::json::array();
        for (const std::string &aid : aid_set) {
            // Safe filename from artifact id:
            std::string safe_aid;
            for (char ch : aid) {
                const bool okc = (ch >= 'a' && ch <= 'z') ||
                                 (ch >= 'A' && ch <= 'Z') ||
                                 (ch >= '0' && ch <= '9') ||
                                 ch == '-' || ch == '_';
                if (okc && safe_aid.size() < 128) safe_aid.push_back(ch);
            }
            if (safe_aid.empty()) continue;
            const std::string fname = safe_aid + ".bin";
            if (!exported_artifact_files.insert(fname).second) {
                // Already exported identical artifact blob into shared artifacts/ dir; still list ref per session.
            }
            std::string blob_bytes;
            std::uint64_t offset = 0;
            bool read_ok = true;
            for (;;) {
                auto chunk = read_artifact(aid, offset, 4u * 1024u * 1024u);
                if (!chunk) {
                    read_ok = false;
                    break;
                }
                if (chunk->empty()) break;
                blob_bytes.append(*chunk);
                offset += chunk->size();
            }
            if (!read_ok) return std::unexpected("读取 artifact 失败: " + aid);
            const std::filesystem::path blob_path = out_dir / "artifacts" / fname;
            {
                std::ofstream bf(blob_path, std::ios::binary | std::ios::trunc);
                if (!bf) return std::unexpected("写入 artifact 文件失败: " + fname);
                bf.write(blob_bytes.data(), static_cast<std::streamsize>(blob_bytes.size()));
                if (!bf.good()) return std::unexpected("写 artifact 文件不完整: " + fname);
            }
            art_list.push_back({
                {"artifact_id", aid},
                {"file", "artifacts/" + fname},
                {"bytes", static_cast<std::uint64_t>(blob_bytes.size())},
            });
        }

        manifest_sessions.push_back({
            {"id", r.id},
            {"title", r.title},
            {"parent_id", r.parent_id},
            {"archived", r.archived},
            {"created_at", r.created_at},
            {"updated_at", r.updated_at},
            {"message_count", msg_count},
            {"event_count", event_count},
            {"history_file", rel_dir + "/history.jsonl"},
            {"events_file", rel_dir + "/events.jsonl"},
            {"artifacts", std::move(art_list)},
        });
    }

    const nlohmann::json manifest = {
        {"format", "libliui-jing-open-pack"},
        {"version", 1},
        {"generator", "libliui_jing"},
        {"exported_at", now_ms()},
        {"schema_version_at_export", session_schema_version},
        {"self_contained_without_sqlite", true},
        {"session_filter", session_id_filter.empty() ? nlohmann::json(nullptr) : nlohmann::json(std::string(session_id_filter))},
        {"session_count", manifest_sessions.size()},
        {"layout", "manifest.json plus per-session history.jsonl (one complete model message per line), events.jsonl (one event per line), and artifacts/<id>.bin"},
        {"sessions", std::move(manifest_sessions)},
    };
    if (!write_text_file(out_dir / "manifest.json",
                         manifest.dump(2, ' ', false,
                                       nlohmann::json::error_handler_t::replace) + "\n")) {
        return std::unexpected("写入 manifest.json 失败");
    }
    return out_dir.string();
}

std::expected<std::string, std::string>
SessionStore::export_jsonl(std::string_view session_id) const {
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
    std::lock_guard<std::recursive_mutex> store_lock(*mutex_);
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
        "SELECT seq, ts, channel, kind, title, "
        "COALESCE(NULLIF(preview, ''), text) AS text, artifact_id "
        "FROM main.events WHERE session_id = ? AND seq < ? "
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


} // namespace jing
