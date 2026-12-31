#include "deepseek_files.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <thread>

#include <sys/stat.h>
#include <unistd.h>

#include <libliui/net/http.hpp>
#include <nlohmann/json.hpp>

namespace jing {
namespace {

constexpr std::string_view kUserAgent = "libliui-jing/0.4 (Linux; Wayland)";

inline std::uint32_t rotr32(std::uint32_t x, unsigned n) {
    return (x >> n) | (x << (32 - n));
}

std::int64_t real_now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string clean_header_token(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const unsigned char c : s) {
        if (c >= 32 && c < 127) {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

std::string sanitize_filename(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    for (const unsigned char c : name) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('_');
        }
        if (out.size() >= 200) {
            break;
        }
    }
    if (out.empty() || out == "." || out == "..") {
        out = "file.bin";
    }
    return out;
}

std::string join_files_endpoint(std::string_view base) {
    std::string b(base);
    while (!b.empty() && b.back() == '/') {
        b.pop_back();
    }
    if (b.size() >= 6 && b.compare(b.size() - 6, 6, "/files") == 0) {
        return b;
    }
    return b + "/files";
}

std::string auth_headers_for(const FileUploadConnection &conn) {
    std::string h = "Accept: application/json\r\nUser-Agent: ";
    h.append(kUserAgent);
    h += "\r\n";
    if (!conn.account_token.empty()) {
        h += "x-dsh-auth-token: " + clean_header_token(conn.account_token) +
             "\r\nx-client-platform: desktop-linux\r\nx-client-version: " +
             clean_header_token(conn.client_version) +
             "\r\nx-client-bundle-id: \r\nx-client-locale: zh_CN\r\n";
    } else if (!conn.api_key.empty()) {
        h += "Authorization: Bearer " + clean_header_token(conn.api_key) + "\r\n";
    }
    return h;
}

std::string lower_copy(std::string_view s) {
    std::string out(s);
    for (char &c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

// 查找响应头中的 Retry-After（单位秒，支持小数），返回毫秒（封顶 15000ms 防止异常头卡死）。
std::uint32_t parse_retry_after_ms(std::string_view headers) {
    std::size_t pos = 0;
    while (pos < headers.size()) {
        const std::size_t eol = headers.find("\r\n", pos);
        const std::size_t end = eol == std::string_view::npos ? headers.size() : eol;
        std::string_view line = headers.substr(pos, end - pos);
        const std::string lower = lower_copy(line);
        static constexpr std::string_view kName = "retry-after:";
        if (lower.rfind(kName, 0) == 0) {
            std::string_view val = line.substr(kName.size());
            while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) {
                val.remove_prefix(1);
            }
            try {
                double seconds = std::stod(std::string(val));
                if (seconds < 0) {
                    return 0;
                }
                const double ms = seconds * 1000.0;
                return static_cast<std::uint32_t>(ms > 15000.0 ? 15000.0 : ms);
            } catch (...) {
                return 0;
            }
        }
        if (eol == std::string_view::npos) {
            break;
        }
        pos = eol + 2;
    }
    return 0;
}

std::string error_detail_from_body(std::string_view body) {
    try {
        const auto j = nlohmann::json::parse(body);
        if (j.is_object() && j.contains("error") && j["error"].is_object()) {
            const auto &e = j["error"];
            std::string d;
            for (const char *k : {"code", "type", "message"}) {
                if (e.contains(k) && e[k].is_string()) {
                    if (!d.empty()) {
                        d += " ";
                    }
                    d += e[k].get<std::string>();
                }
            }
            if (!d.empty()) {
                return d;
            }
        }
    } catch (...) {
    }
    return std::string(body.substr(0, std::min<std::size_t>(body.size(), 600)));
}

bool valid_file_id_chars(std::string_view id) {
    if (id.empty() || id.size() > 200) {
        return false;
    }
    for (const char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

// detailNamesFileId：检查 detail 是否点名提及某个 file_id（前后非标识字符）。
bool detail_names_file_id(std::string_view detail, std::string_view file_id) {
    if (file_id.empty()) {
        return false;
    }
    std::size_t pos = detail.find(file_id);
    while (pos != std::string_view::npos) {
        const bool left_ok =
            (pos == 0 ||
             (!std::isalnum(static_cast<unsigned char>(detail[pos - 1])) &&
              detail[pos - 1] != '_' && detail[pos - 1] != '-'));
        const std::size_t after = pos + file_id.size();
        const bool right_ok =
            after >= detail.size() ||
            (!std::isalnum(static_cast<unsigned char>(detail[after])) &&
             detail[after] != '_' && detail[after] != '-');
        if (left_ok && right_ok) {
            return true;
        }
        pos = detail.find(file_id, pos + 1);
    }
    return false;
}

struct InFlightGuard {
    std::mutex m;
    std::condition_variable cv;
    bool done = false;
    EnsureFileResult result;
};

} // namespace

struct DeepSeekFileStore::InFlight {
    std::mutex m;
    std::condition_variable cv;
    bool done = false;
    EnsureFileResult result;
};

std::string sha256_hex(std::string_view data) {
    static constexpr std::uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };
    std::uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                          0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    std::string padded(data);
    const std::uint64_t bit_len = static_cast<std::uint64_t>(data.size()) * 8ULL;
    padded.push_back(static_cast<char>(0x80));
    while ((padded.size() % 64) != 56) {
        padded.push_back('\0');
    }
    for (int i = 7; i >= 0; --i) {
        padded.push_back(static_cast<char>((bit_len >> (i * 8)) & 0xFF));
    }

    for (std::size_t off = 0; off < padded.size(); off += 64) {
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            const auto *p = reinterpret_cast<const unsigned char *>(padded.data() + off + i * 4);
            w[i] = (static_cast<std::uint32_t>(p[0]) << 24) |
                   (static_cast<std::uint32_t>(p[1]) << 16) |
                   (static_cast<std::uint32_t>(p[2]) << 8) |
                   static_cast<std::uint32_t>(p[3]);
        }
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
            const std::uint32_t ch = (e & f) ^ (~e & g);
            const std::uint32_t t1 = hh + s1 + ch + K[i] + w[i];
            const std::uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = s0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    static constexpr char hex[] = "0123456789abcdef";
    std::string out(64, '0');
    for (int i = 0; i < 8; ++i) {
        for (int j = 0; j < 4; ++j) {
            const unsigned byte = (h[i] >> ((3 - j) * 8)) & 0xFF;
            out[(i * 4 + j) * 2] = hex[byte >> 4];
            out[(i * 4 + j) * 2 + 1] = hex[byte & 0xF];
        }
    }
    return out;
}

std::string files_base_url_from_chat(std::string_view chat_endpoint,
                                     std::string_view override_base) {
    if (!override_base.empty()) {
        std::string b(override_base);
        while (!b.empty() && b.back() == '/') {
            b.pop_back();
        }
        return b;
    }
    std::string url(chat_endpoint);
    static constexpr std::string_view kSuffix = "/chat/completions";
    if (const std::size_t pos = url.rfind(kSuffix); pos != std::string::npos) {
        url.resize(pos);
    }
    while (!url.empty() && url.back() == '/') {
        url.pop_back();
    }
    if (url.empty()) {
        return "https://api.deepseek.com";
    }
    return url;
}

std::string file_scope_key(std::string_view files_base_url,
                           std::string_view api_key,
                           std::string_view account_token) {
    std::string material(files_base_url);
    material += "\n";
    if (!account_token.empty()) {
        material += "acct:";
        material.append(account_token);
    } else {
        material += "key:";
        material.append(api_key);
    }
    // 只把不可逆 SHA-256 摘要作为分桶 scope，不保存明文 token。
    return "fs_" + sha256_hex(material).substr(0, 32);
}

std::string content_key_for(std::string_view bytes, std::string_view purpose) {
    return sha256_hex(bytes) + ":" + std::string(purpose);
}

std::string build_files_multipart(
    std::string_view purpose, std::string_view filename, std::string_view mime,
    std::string_view file_bytes, std::uint32_t expires_after_seconds,
    std::string &out_boundary) {
    out_boundary = "----jingBoundary" + sha256_hex(file_bytes).substr(0, 24);
    const auto append_field = [&](std::string &body, std::string_view name,
                                  std::string_view value) {
        body += "--" + out_boundary + "\r\nContent-Disposition: form-data; name=\"";
        body.append(name);
        body += "\"\r\n\r\n";
        body.append(value);
        body += "\r\n";
    };

    std::string body;
    body.reserve(file_bytes.size() + 1024);
    // 顺序严格：expires_after 字段与 purpose 全部写在 file 字段之前（官方硬约束）。
    if (expires_after_seconds > 0) {
        append_field(body, "expires_after[anchor]", "created_at");
        append_field(body, "expires_after[seconds]",
                     std::to_string(expires_after_seconds));
    }
    append_field(body, "purpose", purpose);

    body += "--" + out_boundary + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"";
    body += sanitize_filename(filename);
    body += "\"\r\nContent-Type: ";
    body += mime.empty() ? "application/octet-stream" : std::string(mime);
    body += "\r\n\r\n";
    body.append(file_bytes);
    body += "\r\n--" + out_boundary + "--\r\n";
    return body;
}

bool is_files_quota_error(int http_status, std::string_view detail) {
    (void)http_status;
    const std::string d = lower_copy(detail);
    static constexpr const char *kKeywords[] = {
        "quota", "storage", "stored files", "file count", "too many files",
    };
    for (const char *k : kKeywords) {
        if (d.find(k) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool is_stale_file_id_error(int http_status, std::string_view detail) {
    (void)http_status;
    const std::string d = lower_copy(detail);
    const bool mentions_file =
        d.find("file") != std::string::npos || detail.find("文件") != std::string::npos;
    if (!mentions_file) {
        return false;
    }
    static constexpr const char *kMissingKeys[] = {
        "expired", "not found", "not_found", "deleted", "does not exist",
        "do not exist", "not exist", "not created under this account",
        "not created under your account", "invalid file_id", "invalid file id",
        "file_id invalid", "file id invalid", "invalid file-api", "文件不存在",
        "文件已过期", "无效的文件",
    };
    for (const char *k : kMissingKeys) {
        if (d.find(k) != std::string::npos || detail.find(k) != std::string_view::npos) {
            return true;
        }
    }
    // 兼容 "file" 与 "invalid" 距离不远的写法
    const std::size_t fp = d.find("file");
    const std::size_t ip = d.find("invalid");
    if (fp != std::string::npos && ip != std::string::npos &&
        (fp > ip ? fp - ip : ip - fp) < 30) {
        return true;
    }
    return false;
}

DeepSeekFileStore::DeepSeekFileStore(std::string cache_file_path)
    : cache_file_path_(std::move(cache_file_path)) {
    load_from_disk();
}

void DeepSeekFileStore::load_from_disk() {
    if (cache_file_path_.empty()) {
        return;
    }
    std::ifstream in(cache_file_path_);
    if (!in) {
        return;
    }
    nlohmann::json root;
    try {
        in >> root;
    } catch (...) {
        return;
    }
    if (!root.is_object() || root.value("version", 0) != 1 ||
        !root.contains("records") || !root["records"].is_array()) {
        return;
    }
    std::lock_guard lock(mutex_);
    for (const auto &j : root["records"]) {
        if (!j.is_object() || !j.contains("scope") || !j.contains("content_key") ||
            !j.contains("file_id") || !j["file_id"].is_string()) {
            continue;
        }
        FileRecord r;
        r.scope = j.value("scope", "");
        r.content_key = j.value("content_key", "");
        r.file_id = j.value("file_id", "");
        if (r.scope.empty() || r.content_key.empty() || !valid_file_id_chars(r.file_id)) {
            continue;
        }
        r.filename = j.value("filename", "");
        r.bytes = j.value("bytes", static_cast<std::uint64_t>(0));
        r.created_at_epoch_ms = j.value("created_at_ms", static_cast<std::int64_t>(0));
        r.expires_at_epoch_ms = j.value("expires_at_ms", static_cast<std::int64_t>(0));
        r.purpose = j.value("purpose", "user_data");
        records_[r.scope + "\n" + r.content_key] = std::move(r);
    }
}

void DeepSeekFileStore::save_to_disk() const {
    if (cache_file_path_.empty()) {
        return;
    }
    nlohmann::json arr = nlohmann::json::array();
    {
        std::lock_guard lock(mutex_);
        for (const auto &kv : records_) {
            const FileRecord &r = kv.second;
            arr.push_back({
                {"scope", r.scope},
                {"content_key", r.content_key},
                {"file_id", r.file_id},
                {"filename", r.filename},
                {"bytes", r.bytes},
                {"created_at_ms", r.created_at_epoch_ms},
                {"expires_at_ms", r.expires_at_epoch_ms},
                {"purpose", r.purpose},
            });
        }
    }
    try {
        const std::filesystem::path path(cache_file_path_);
        if (path.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);
        }
        const std::filesystem::path tmp =
            path.string() + ".tmp." + std::to_string(::getpid());
        {
            std::ofstream out(tmp, std::ios::trunc);
            if (!out) {
                return;
            }
            out << nlohmann::json{{"version", 1}, {"records", std::move(arr)}}.dump();
        }
        std::error_code ec;
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            std::filesystem::remove(tmp, ec);
            return;
        }
        (void)::chmod(path.c_str(), 0600);
    } catch (...) {
    }
}

bool DeepSeekFileStore::lookup_valid(const std::string &scope,
                                     const std::string &content_key,
                                     std::int64_t now_ms,
                                     const FileStorePolicy &policy,
                                     FileRecord &out) const {
    std::lock_guard lock(mutex_);
    const auto it = records_.find(scope + "\n" + content_key);
    if (it == records_.end()) {
        return false;
    }
    const FileRecord &r = it->second;
    const std::int64_t margin_ms =
        static_cast<std::int64_t>(policy.refresh_margin_seconds) * 1000;
    // 本地复用窗口到期前 1 小时主动刷新重传；若返回里有远端 expires_at 也同时按更早者判断。
    std::int64_t deadline = r.expires_at_epoch_ms;
    if (deadline == 0 && r.created_at_epoch_ms > 0) {
        deadline = r.created_at_epoch_ms +
                   static_cast<std::int64_t>(policy.expires_after_seconds) * 1000;
    }
    if (deadline > 0 && now_ms + margin_ms >= deadline) {
        return false;
    }
    out = r;
    return true;
}

bool DeepSeekFileStore::should_skip_upload_by_backoff(const std::string &scope) {
    std::lock_guard lock(mutex_);
    auto it = backoffs_.find(scope);
    if (it == backoffs_.end() || it->second.remaining_skips == 0) {
        return false;
    }
    --it->second.remaining_skips;
    return true;
}

void DeepSeekFileStore::note_upload_success(const std::string &scope) {
    std::lock_guard lock(mutex_);
    backoffs_.erase(scope);
}

void DeepSeekFileStore::note_upload_timeout(const std::string &scope,
                                            const FileStorePolicy &policy) {
    std::lock_guard lock(mutex_);
    auto &b = backoffs_[scope];
    ++b.consecutive_timeouts;
    if (b.consecutive_timeouts >= policy.max_consecutive_timeouts_for_backoff) {
        b.skip_interval = b.skip_interval == 0 ? 1 : std::min<std::uint64_t>(b.skip_interval * 2, 64);
        b.remaining_skips = b.skip_interval;
    }
}

EnsureFileResult DeepSeekFileStore::ensure_uploaded(
    const FileUploadConnection &conn, std::string_view bytes,
    std::string_view mime, std::string_view filename,
    std::string_view purpose, const FileStorePolicy &policy,
    std::function<bool()> cancelled,
    std::function<std::int64_t()> now_ms_fn) {
    if (bytes.empty()) {
        return {false, false, false, {}, "文件内容为空，无法上传 Files API"};
    }
    if (purpose != "user_data" && purpose != "text_recognition" &&
        purpose != "rich_layout_recognition") {
        return {false, false, false, {}, "非法的 Files purpose: " + std::string(purpose)};
    }
    FileStorePolicy pol = policy;
    if (pol.expires_after_seconds < 3600 || pol.expires_after_seconds > 2592000) {
        pol.expires_after_seconds = 7 * 24 * 3600;
    }
    const std::string scope = file_scope_key(
        join_files_endpoint(conn.files_base_url), conn.api_key, conn.account_token);
    const std::string ckey = content_key_for(bytes, purpose);
    const auto now_fn = now_ms_fn ? now_ms_fn : std::function<std::int64_t()>(real_now_ms);
    const std::int64_t now0 = now_fn();

    FileRecord hit;
    if (lookup_valid(scope, ckey, now0, pol, hit)) {
        return {true, false, false, std::move(hit), {}};
    }

    // singleflight：合并同一 (scope, content_key) 的并发上传。
    std::shared_ptr<InFlight> inflight;
    bool is_leader = false;
    {
        std::lock_guard lock(mutex_);
        const std::string flight_key = scope + "\n" + ckey;
        auto it = inflight_.find(flight_key);
        if (it != inflight_.end()) {
            inflight = it->second;
        } else {
            inflight = std::make_shared<InFlight>();
            inflight_[flight_key] = inflight;
            is_leader = true;
        }
    }
    if (!is_leader) {
        std::unique_lock<std::mutex> lk(inflight->m);
        inflight->cv.wait(lk, [&] { return inflight->done; });
        EnsureFileResult res = inflight->result;
        res.uploaded = false;  // 本次是合并复用其它并发调用的上传结果
        return res;
    }

    EnsureFileResult result;
    try {
        // double-check：拿到 leader 身份后再次确认没有刚被前序并发调用写入的有效缓存。
        if (lookup_valid(scope, ckey, now_fn(), pol, hit)) {
            result = {true, false, false, std::move(hit), {}};
        } else {
            result = do_ensure_uploaded(conn, bytes, mime, filename, purpose,
                                        pol, scope, ckey, cancelled, now_fn);
        }
    } catch (const std::exception &e) {
        result = {false, false, false, {}, std::string("文件上传内部异常: ") + e.what()};
    } catch (...) {
        result = {false, false, false, {}, "文件上传未知异常"};
    }

    {
        std::lock_guard<std::mutex> lk(inflight->m);
        inflight->result = result;
        inflight->done = true;
    }
    inflight->cv.notify_all();
    {
        std::lock_guard lock(mutex_);
        const std::string flight_key = scope + "\n" + ckey;
        const auto it = inflight_.find(flight_key);
        if (it != inflight_.end() && it->second == inflight) {
            inflight_.erase(it);
        }
    }
    return result;
}

EnsureFileResult DeepSeekFileStore::do_ensure_uploaded(
    const FileUploadConnection &conn, std::string_view bytes,
    std::string_view mime, std::string_view filename,
    std::string_view purpose, const FileStorePolicy &policy,
    const std::string &scope, const std::string &content_key,
    std::function<bool()> cancelled,
    const std::function<std::int64_t()> &now_fn) {
    if (should_skip_upload_by_backoff(scope)) {
        return {false, false, false, {}, "Files 上传处于超时退避跳过窗口，回退内联传输"};
    }

    const std::string files_ep = join_files_endpoint(conn.files_base_url);
    const std::string headers_base = auth_headers_for(conn);
    const std::uint32_t expires_sec = policy.expires_after_seconds;
    std::string boundary;
    const std::string body = build_files_multipart(purpose, filename, mime, bytes,
                                                   expires_sec, boundary);

    const std::uint32_t max_attempts =
        std::max<std::uint32_t>(1, 1 + policy.upload_max_retries);
    bool quota_reclaimed_once = false;
    std::string last_error = "文件上传失败";

    for (std::uint32_t attempt = 0; attempt < max_attempts; ++attempt) {
        if (cancelled && cancelled()) {
            return {false, false, false, {}, "文件上传已取消"};
        }
        libliui::net::Request req;
        req.method = "POST";
        req.url = files_ep;
        req.headers = headers_base +
                      "Content-Type: multipart/form-data; boundary=" + boundary + "\r\n";
        req.body = body;
        req.timeout_ms = policy.upload_timeout_ms;
        req.follow_redirects = false;
        req.cancelled = cancelled;

        auto resp = libliui::net::perform(req);
        if (cancelled && cancelled()) {
            return {false, false, false, {}, "文件上传已取消"};
        }
        if (!resp.has_value()) {
            last_error = std::string("文件上传网络失败或超时: ") + std::string(resp.error().message);
            note_upload_timeout(scope, policy);
            continue;
        }
        const int status = static_cast<int>(resp->status_code);
        if (status >= 200 && status < 300) {
            FileRecord rec;
            if (parse_and_commit_upload(scope, content_key, bytes.size(),
                                        filename, purpose, expires_sec,
                                        resp->body, now_fn(), rec, last_error)) {
                note_upload_success(scope);
                EnsureFileResult ok_res;
                ok_res.ok = true;
                ok_res.uploaded = true;
                ok_res.record = std::move(rec);
                return ok_res;
            }
            continue;
        }

        const std::string detail = error_detail_from_body(resp->body);
        last_error = "Files 上传失败 HTTP " + std::to_string(status) + ": " +
                     detail.substr(0, std::min<std::size_t>(detail.size(), 200));

        if (is_files_quota_error(status, detail) && !quota_reclaimed_once) {
            quota_reclaimed_once = true;
            const std::size_t removed = reclaim_oldest_owned(
                conn, scope, policy.quota_cleanup_batch, cancelled);
            if (removed > 0) {
                continue;  // 已腾出配额名额，立即重试本次上传
            }
        }
        if (status == 429) {
            const std::uint32_t retry_ms =
                parse_retry_after_ms(resp->headers);
            const std::uint32_t wait_ms = std::min<std::uint32_t>(
                15000, std::max(retry_ms, policy.upload_retry_delay_ms));
            const auto deadline = std::chrono::steady_clock::now() +
                                  std::chrono::milliseconds(wait_ms);
            while (std::chrono::steady_clock::now() < deadline) {
                if (cancelled && cancelled()) {
                    return {false, false, false, {}, "文件上传已取消"};
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            continue;
        }
        if (status >= 500 || status == 408) {
            continue;  // 服务端临时错误可在剩余 attempt 预算内重试
        }
        // 其它 4xx（非配额、非 429）重试无意义，直接失败让上层回退内联。
        break;
    }
    return {false, false, false, {}, last_error};
}

void DeepSeekFileStore::invalidate_rejected_files(
    const std::string &scope,
    const std::vector<std::pair<std::string, std::string>> &candidates,
    std::string_view error_detail) {
    if (candidates.empty()) {
        return;
    }
    // 先检查错误文本是否点名了某个具体 file_id；若有，只让被点名的失效。
    std::vector<std::string> exact_named;
    for (const auto &c : candidates) {
        if (detail_names_file_id(error_detail, c.second)) {
            exact_named.push_back(c.second);
        }
    }
    bool changed = false;
    {
        std::lock_guard lock(mutex_);
        for (auto it = records_.begin(); it != records_.end();) {
            const FileRecord &rec = it->second;
            bool should_invalidate = false;
            if (rec.scope == scope) {
                for (const auto &c : candidates) {
                    if (rec.content_key == c.first && rec.file_id == c.second) {
                        if (!exact_named.empty()) {
                            should_invalidate =
                                std::find(exact_named.begin(), exact_named.end(),
                                          rec.file_id) != exact_named.end();
                        } else {
                            should_invalidate = true;
                        }
                    }
                }
            }
            if (should_invalidate) {
                it = records_.erase(it);
                changed = true;
            } else {
                ++it;
            }
        }
    }
    if (changed) {
        save_to_disk();
    }
}

std::size_t DeepSeekFileStore::reclaim_oldest_owned(
    const FileUploadConnection &conn, const std::string &scope,
    std::size_t max_count, std::function<bool()> cancelled) {
    if (max_count == 0) {
        return 0;
    }
    std::vector<FileRecord> owned;
    {
        std::lock_guard lock(mutex_);
        for (const auto &kv : records_) {
            const FileRecord &r = kv.second;
            // 双重所有权约束：必须本地索引记录过 AND 文件名带 "jing-" 前缀，绝不碰用户其它文件。
            if (r.scope == scope && r.filename.rfind("jing-", 0) == 0 &&
                valid_file_id_chars(r.file_id)) {
                owned.push_back(r);
            }
        }
    }
    std::sort(owned.begin(), owned.end(), [](const FileRecord &a, const FileRecord &b) {
        if (a.created_at_epoch_ms != b.created_at_epoch_ms) {
            return a.created_at_epoch_ms < b.created_at_epoch_ms;
        }
        return a.file_id < b.file_id;
    });
    if (owned.size() > max_count) {
        owned.resize(max_count);
    }

    std::size_t deleted_count = 0;
    const std::string files_ep = join_files_endpoint(conn.files_base_url);
    const std::string headers = auth_headers_for(conn);
    for (const FileRecord &r : owned) {
        if (cancelled && cancelled()) {
            break;
        }
        libliui::net::Request req;
        req.method = "DELETE";
        req.url = files_ep + "/" + r.file_id;
        req.headers = headers;
        req.timeout_ms = 15000;
        req.follow_redirects = false;
        req.cancelled = cancelled;
        auto resp = libliui::net::perform(req);
        const bool ok = (resp.has_value() &&
                         ((resp->status_code >= 200 && resp->status_code < 300) ||
                          resp->status_code == 404));
        if (ok) {
            std::lock_guard lock(mutex_);
            // 仅当索引里的 file_id 仍是被删的那个才移除（防并发重传后误删新记录）
            for (auto it = records_.begin(); it != records_.end();) {
                if (it->second.scope == scope && it->second.file_id == r.file_id) {
                    it = records_.erase(it);
                } else {
                    ++it;
                }
            }
            ++deleted_count;
        }
    }
    if (deleted_count > 0) {
        save_to_disk();
    }
    return deleted_count;
}

std::size_t DeepSeekFileStore::local_record_count(const std::string &scope) const {
    std::lock_guard lock(mutex_);
    std::size_t count = 0;
    for (const auto &kv : records_) {
        if (kv.second.scope == scope) {
            ++count;
        }
    }
    return count;
}

bool DeepSeekFileStore::parse_and_commit_upload(
    const std::string &scope, const std::string &content_key,
    std::uint64_t expected_bytes, std::string_view filename,
    std::string_view purpose, std::uint32_t expires_sec,
    const std::string &response_body, std::int64_t now_ms,
    FileRecord &out_rec, std::string &err) {
    try {
        const auto j = nlohmann::json::parse(response_body);
        if (!j.is_object() || !j.contains("id") || !j["id"].is_string()) {
            err = "Files 上传响应缺少 id";
            return false;
        }
        const std::string fid = j["id"].get<std::string>();
        if (!valid_file_id_chars(fid)) {
            err = "Files 上传返回非法 file_id";
            return false;
        }
        if (j.contains("bytes") && j["bytes"].is_number_integer() &&
            j["bytes"].get<std::int64_t>() != static_cast<std::int64_t>(expected_bytes)) {
            err = "Files 上传返回字节数与提交文件不一致";
            return false;
        }
        FileRecord rec;
        rec.scope = scope;
        rec.content_key = content_key;
        rec.file_id = fid;
        rec.filename = filename.empty() ? ("jing-" + fid) : sanitize_filename(filename);
        rec.bytes = expected_bytes;
        rec.purpose = std::string(purpose);
        rec.created_at_epoch_ms =
            j.value("created_at", static_cast<std::int64_t>(now_ms / 1000)) * 1000;
        const std::int64_t local_expire =
            now_ms + static_cast<std::int64_t>(expires_sec) * 1000;
        if (j.contains("expires_at") && j["expires_at"].is_number_integer() &&
            j["expires_at"].get<std::int64_t>() > 0) {
            rec.expires_at_epoch_ms =
                std::min(local_expire, j["expires_at"].get<std::int64_t>() * 1000);
        } else {
            rec.expires_at_epoch_ms = local_expire;
        }
        {
            std::lock_guard lock(mutex_);
            records_[scope + "\n" + content_key] = rec;
        }
        save_to_disk();
        out_rec = std::move(rec);
        return true;
    } catch (const std::exception &e) {
        err = std::string("解析 Files 上传 JSON 失败: ") + e.what();
        return false;
    }
}

std::vector<FileRecord> DeepSeekFileStore::list_remote_files(
    const FileUploadConnection &conn, std::string_view purpose_filter,
    int max_pages, std::function<bool()> cancelled) {
    std::vector<FileRecord> out;
    const std::string files_ep = join_files_endpoint(conn.files_base_url);
    const std::string headers = auth_headers_for(conn);
    std::string after;
    const int pages = std::clamp(max_pages, 1, 20);
    for (int page = 0; page < pages; ++page) {
        if (cancelled && cancelled()) {
            break;
        }
        std::string url = files_ep + "?limit=1000&order=desc";
        if (!purpose_filter.empty()) {
            const std::string pf(purpose_filter);
            if (pf == "user_data" || pf == "text_recognition" ||
                pf == "rich_layout_recognition") {
                url += "&purpose=" + pf;
            }
        }
        if (!after.empty()) {
            url += "&after=" + after;
        }
        libliui::net::Request req;
        req.method = "GET";
        req.url = url;
        req.headers = headers;
        req.timeout_ms = 20000;
        req.follow_redirects = false;
        req.cancelled = cancelled;
        auto resp = libliui::net::perform(req);
        if (!resp.has_value() || resp->status_code < 200 || resp->status_code >= 300) {
            break;
        }
        try {
            const auto j = nlohmann::json::parse(resp->body);
            if (!j.is_object() || !j.contains("data") || !j["data"].is_array()) {
                break;
            }
            for (const auto &item : j["data"]) {
                if (!item.is_object()) {
                    continue;
                }
                FileRecord r;
                r.file_id = item.value("id", "");
                if (!valid_file_id_chars(r.file_id)) {
                    continue;
                }
                r.filename = item.value("filename", "");
                r.bytes = item.value("bytes", static_cast<std::uint64_t>(0));
                r.created_at_epoch_ms =
                    item.value("created_at", static_cast<std::int64_t>(0)) * 1000;
                r.purpose = item.value("purpose", "");
                r.expires_at_epoch_ms =
                    item.value("expires_at", static_cast<std::int64_t>(0)) * 1000;
                out.push_back(std::move(r));
            }
            const bool has_more = j.value("has_more", false);
            const std::string last_id = j.value("last_id", std::string{});
            if (!has_more || last_id.empty() || last_id == after) {
                break;
            }
            after = last_id;
        } catch (...) {
            break;
        }
    }
    return out;
}

EnsureFileResult DeepSeekFileStore::ensure_parsed_document_uploaded(
    const FileUploadConnection &conn, std::string_view bytes,
    std::string_view mime, std::string_view filename,
    std::string_view purpose, const FileStorePolicy &policy,
    std::function<bool()> cancelled) {
    if (bytes.empty()) {
        return {false, false, false, {}, "文件内容为空"};
    }
    if (purpose != "user_data" && purpose != "text_recognition" &&
        purpose != "rich_layout_recognition") {
        return {false, false, false, {}, "非法的文档 purpose: " + std::string(purpose)};
    }
    FileStorePolicy pol = policy;
    if (pol.expires_after_seconds < 3600 || pol.expires_after_seconds > 2592000) {
        pol.expires_after_seconds = 7 * 24 * 3600;
    }
    const std::string clean_filename = owned_remote_filename(filename, sha256_hex(bytes).substr(0, 12));
    const std::string files_ep = join_files_endpoint(conn.files_base_url);
    const std::string scope = file_scope_key(files_ep, conn.api_key, conn.account_token);
    const std::string ckey = content_key_for(bytes, purpose);

    FileRecord cached;
    if (lookup_valid(scope, ckey, real_now_ms(), pol, cached)) {
        return {true, false, false, std::move(cached), {}};
    }

    const std::uint32_t expires_sec = pol.expires_after_seconds;
    std::string boundary;
    const std::string body = build_files_multipart(purpose, clean_filename, mime,
                                                   bytes, expires_sec, boundary);
    const std::string post_headers =
        auth_headers_for(conn) + "Content-Type: multipart/form-data; boundary=" + boundary + "\r\n";
    const std::uint32_t max_429_retries = std::min<std::uint32_t>(policy.upload_max_retries, 1);

    auto try_recover_from_remote = [&](const std::string &why,
                                       std::int64_t attempt_started_ms)
        -> EnsureFileResult {
        const auto dl = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (std::chrono::steady_clock::now() < dl) {
            if (cancelled && cancelled()) {
                return {false, false, false, {}, "文档处理已取消（" + why + "）"};
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        const auto remote_files = list_remote_files(conn, purpose, 3, cancelled);
        const FileRecord *best = nullptr;
        for (const auto &rf : remote_files) {
            if (rf.filename != clean_filename && sanitize_filename(rf.filename) != clean_filename) {
                continue;
            }
            if (rf.bytes != bytes.size()) {
                continue;
            }
            if (rf.created_at_epoch_ms > 0 &&
                rf.created_at_epoch_ms < attempt_started_ms - 120000) {
                continue;
            }
            if (best == nullptr || rf.created_at_epoch_ms > best->created_at_epoch_ms) {
                best = &rf;
            }
        }
        if (best == nullptr) {
            return {false, false, false, {},
                    why + "；已查询 GET /files 未找到已保存的同名同大小新文件。"
                          "为避免服务端仍在解析导致重复计费，本次未自动重新上传，请稍后确认后再试。"};
        }
        FileRecord rec = *best;
        rec.scope = scope;
        rec.content_key = ckey;
        rec.purpose = std::string(purpose);
        const std::int64_t now_ms = real_now_ms();
        if (rec.created_at_epoch_ms == 0) {
            rec.created_at_epoch_ms = now_ms;
        }
        rec.expires_at_epoch_ms = now_ms + static_cast<std::int64_t>(expires_sec) * 1000;
        {
            std::lock_guard lock(mutex_);
            records_[scope + "\n" + ckey] = rec;
        }
        save_to_disk();
        note_upload_success(scope);
        EnsureFileResult ok_res;
        ok_res.ok = true;
        ok_res.uploaded = false;
        ok_res.recovered_from_remote_list = true;
        ok_res.record = std::move(rec);
        return ok_res;
    };

    for (std::uint32_t attempt = 0; attempt <= max_429_retries; ++attempt) {
        if (cancelled && cancelled()) {
            return {false, false, false, {}, "文档上传已取消"};
        }
        const std::int64_t attempt_started = real_now_ms();
        libliui::net::Request req;
        req.method = "POST";
        req.url = files_ep;
        req.headers = post_headers;
        req.body = body;
        req.timeout_ms = pol.upload_timeout_ms;
        req.follow_redirects = false;
        req.cancelled = cancelled;

        auto resp = libliui::net::perform(req);
        if (cancelled && cancelled()) {
            return try_recover_from_remote("客户端取消/连接中断", attempt_started);
        }
        if (!resp.has_value()) {
            return try_recover_from_remote(
                "上传网络超时或连接中断: " + std::string(resp.error().message),
                attempt_started);
        }
        const int status = static_cast<int>(resp->status_code);
        if (status >= 200 && status < 300) {
            FileRecord rec;
            std::string err;
            if (parse_and_commit_upload(scope, ckey, bytes.size(), clean_filename,
                                        purpose, expires_sec, resp->body,
                                        real_now_ms(), rec, err)) {
                note_upload_success(scope);
                EnsureFileResult ok_res;
                ok_res.ok = true;
                ok_res.uploaded = true;
                ok_res.record = std::move(rec);
                return ok_res;
            }
            return {false, false, false, {}, err};
        }
        const std::string detail = error_detail_from_body(resp->body);
        if (status == 429 && attempt < max_429_retries) {
            const std::uint32_t retry_ms = parse_retry_after_ms(resp->headers);
            const std::uint32_t wait_ms = std::min<std::uint32_t>(
                15000, std::max(retry_ms, policy.upload_retry_delay_ms));
            const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds(wait_ms);
            while (std::chrono::steady_clock::now() < dl) {
                if (cancelled && cancelled()) {
                    return {false, false, false, {}, "文档上传已取消"};
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            continue;
        }
        if (status == 408 || status >= 500) {
            return try_recover_from_remote(
                "文档上传/解析返回 HTTP " + std::to_string(status) + "（服务端可能仍在后台处理）",
                attempt_started);
        }
        return {false, false, false, {},
                "文档上传/解析失败 HTTP " + std::to_string(status) + ": " +
                    detail.substr(0, std::min<std::size_t>(detail.size(), 300))};
    }
    return {false, false, false, {}, "文档上传超过重试上限"};
}

namespace {

bool has_doc_ext(std::string_view lower_name, std::initializer_list<const char *> exts) {
    for (const char *e : exts) {
        const std::string_view ev(e);
        if (lower_name.size() >= ev.size() &&
            lower_name.compare(lower_name.size() - ev.size(), ev.size(), ev) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

std::string owned_remote_filename(std::string_view filename,
                                  std::string_view fallback_key) {
    std::string base(filename);
    const std::size_t slash = base.find_last_of("/\\");
    if (slash != std::string::npos) {
        base = base.substr(slash + 1);
    }
    std::string ext;
    const std::size_t dot = base.find_last_of('.');
    if (dot != std::string::npos && base.size() - dot <= 8) {
        const std::string raw_ext = lower_copy(base.substr(dot + 1));
        std::string clean_ext;
        for (char c : raw_ext) {
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) clean_ext.push_back(c);
        }
        if (!clean_ext.empty()) {
            ext = "." + clean_ext;
        }
    }
    if (ext.empty()) {
        ext = ".bin";
    }
    const std::string key = fallback_key.empty() ? std::string("doc") : std::string(fallback_key);
    return "jing-" + key.substr(0, 16) + ext;
}

std::string infer_file_purpose(std::string_view filename,
                               std::string_view mime,
                               std::string_view requested) {
    const std::string lower = lower_copy(filename);
    const std::string req(requested);
    const bool is_pdf_office = has_doc_ext(lower, {".pdf", ".doc", ".docx", ".ppt", ".pptx"});
    const bool is_user_data_text =
        has_doc_ext(lower, {".txt", ".md", ".markdown", ".csv", ".json", ".jsonl",
                            ".xml", ".yaml", ".yml", ".toml", ".ini", ".html", ".htm",
                            ".xlsx", ".xls", ".epub", ".mobi",
                            ".c", ".h", ".cpp", ".hpp", ".cc", ".py", ".js", ".ts",
                            ".rs", ".go", ".java", ".kt", ".swift", ".rb", ".php",
                            ".sh", ".bash", ".zsh", ".fish", ".sql", ".css", ".scss",
                            ".vue", ".svelte", ".lua", ".pl", ".r", ".jl", ".ex", ".exs"}) ||
        (!mime.empty() && (mime.starts_with("text/") || mime == "application/json"));
    const bool is_image_doc =
        has_doc_ext(lower, {".png", ".jpg", ".jpeg", ".webp", ".gif", ".bmp", ".tiff", ".tif"}) ||
        mime.starts_with("image/");

    if (req == "user_data") {
        if (is_pdf_office) {
            return {};
        }
        if (is_user_data_text || is_image_doc) {
            return "user_data";
        }
        return {};
    }
    if (req == "text_recognition" || req == "rich_layout_recognition") {
        if (is_pdf_office || is_image_doc) {
            return req;
        }
        return {};
    }
    if (is_pdf_office) {
        return "text_recognition";
    }
    if (is_user_data_text) {
        return "user_data";
    }
    return {};
}

std::string document_mime_for_filename(std::string_view filename) {
    const std::string lower = lower_copy(filename);
    if (has_doc_ext(lower, {".pdf"})) return "application/pdf";
    if (has_doc_ext(lower, {".doc"})) return "application/msword";
    if (has_doc_ext(lower, {".docx"})) return "application/vnd.openxmlformats-officedocument.wordprocessingml.document";
    if (has_doc_ext(lower, {".ppt"})) return "application/vnd.ms-powerpoint";
    if (has_doc_ext(lower, {".pptx"})) return "application/vnd.openxmlformats-officedocument.presentationml.presentation";
    if (has_doc_ext(lower, {".xls"})) return "application/vnd.ms-excel";
    if (has_doc_ext(lower, {".xlsx"})) return "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet";
    if (has_doc_ext(lower, {".epub"})) return "application/epub+zip";
    if (has_doc_ext(lower, {".mobi"})) return "application/x-mobipocket-ebook";
    if (has_doc_ext(lower, {".png"})) return "image/png";
    if (has_doc_ext(lower, {".jpg", ".jpeg"})) return "image/jpeg";
    if (has_doc_ext(lower, {".webp"})) return "image/webp";
    if (has_doc_ext(lower, {".gif"})) return "image/gif";
    if (has_doc_ext(lower, {".json"})) return "application/json";
    if (has_doc_ext(lower, {".csv"})) return "text/csv";
    if (has_doc_ext(lower, {".md", ".markdown"})) return "text/markdown";
    return "text/plain";
}

std::uint64_t max_upload_bytes_for_purpose(std::string_view purpose,
                                           std::string_view filename) {
    const std::string lower = lower_copy(filename);
    if (purpose == "user_data") {
        if (has_doc_ext(lower, {".png", ".jpg", ".jpeg", ".webp", ".gif"})) {
            return 64ULL * 1024ULL * 1024ULL;
        }
        return 32ULL * 1024ULL * 1024ULL;
    }
    return 100ULL * 1024ULL * 1024ULL;
}

bool validate_document_file_input(std::string_view path,
                                  std::string_view requested_purpose,
                                  std::string &effective_purpose_out,
                                  std::uint64_t &size_out,
                                  std::string &error_out) {
    effective_purpose_out.clear();
    size_out = 0;
    if (path.empty() || path.size() > 4096 || path.find('\0') != std::string_view::npos) {
        error_out = "文档路径为空、过长或包含非法字符";
        return false;
    }
    std::ifstream in(std::string(path), std::ios::binary | std::ios::ate);
    if (!in) {
        error_out = "无法打开本地文档文件: " + std::string(path);
        return false;
    }
    const auto end = in.tellg();
    if (end <= 0) {
        error_out = "文档文件为空或无法读取大小: " + std::string(path);
        return false;
    }
    const auto sz = static_cast<std::uint64_t>(end);
    const std::string purpose = infer_file_purpose(path, "", requested_purpose);
    if (purpose.empty()) {
        error_out =
            "不支持的文档格式或 purpose 与文件类型冲突（PDF/Word/PPT 需用 text_recognition 或 rich_layout_recognition，"
            "纯文本/表格/电子书用 user_data；支持 PDF/DOC/DOCX/PPT/PPTX/TXT/MD/CSV/JSON/XLSX/XLS/EPUB/MOBI 与常见代码文本）";
        return false;
    }
    const std::uint64_t limit = max_upload_bytes_for_purpose(purpose, path);
    if (sz > limit) {
        error_out = "文档文件大小 " + std::to_string(sz) + " 字节超过官方上限 " +
                    std::to_string(limit / (1024ULL * 1024ULL)) + " MiB";
        return false;
    }
    effective_purpose_out = purpose;
    size_out = sz;
    return true;
}

} // namespace jing
