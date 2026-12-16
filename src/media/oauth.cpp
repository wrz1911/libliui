#include "libliui/media/oauth.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <sys/random.h>
#include <sys/types.h>

#include "libliui/net/http.h"

namespace {

constexpr std::uint32_t max_uint32 =
    std::numeric_limits<std::uint32_t>::max();

bool has_nul(const char *value, std::uint32_t length) noexcept {
    return value != nullptr &&
           std::memchr(value, '\0', length) != nullptr;
}

std::string_view text_view(const char *value,
                           std::uint32_t length) noexcept {
    return value != nullptr ? std::string_view(value, length)
                            : std::string_view{};
}

bool valid_text(const char *value, std::uint32_t length) noexcept {
    return value != nullptr || length == 0;
}

bool is_unreserved(unsigned char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '.' ||
           c == '_' || c == '~';
}

std::uint32_t rotr(std::uint32_t value, unsigned bits) noexcept {
    return (value >> bits) | (value << (32u - bits));
}

std::array<std::uint8_t, 32> sha256(std::string_view data) {
    static constexpr std::array<std::uint32_t, 64> constants{
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
        0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
        0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };
    std::array<std::uint32_t, 8> state{
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
    };
    std::vector<std::uint8_t> message(data.begin(), data.end());
    const std::uint64_t bit_count =
        static_cast<std::uint64_t>(data.size()) * 8u;
    message.push_back(0x80u);
    while (message.size() % 64u != 56u) {
        message.push_back(0u);
    }
    for (int i = 7; i >= 0; --i) {
        message.push_back(
            static_cast<std::uint8_t>(bit_count >> (i * 8)));
    }
    for (std::size_t offset = 0; offset < message.size(); offset += 64) {
        std::array<std::uint32_t, 64> w{};
        for (std::size_t i = 0; i < 16; ++i) {
            const std::size_t p = offset + i * 4;
            w[i] = (static_cast<std::uint32_t>(message[p]) << 24) |
                   (static_cast<std::uint32_t>(message[p + 1]) << 16) |
                   (static_cast<std::uint32_t>(message[p + 2]) << 8) |
                   static_cast<std::uint32_t>(message[p + 3]);
        }
        for (std::size_t i = 16; i < 64; ++i) {
            const std::uint32_t s0 =
                rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^
                (w[i - 15] >> 3);
            const std::uint32_t s1 =
                rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^
                (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = state[0];
        std::uint32_t b = state[1];
        std::uint32_t c = state[2];
        std::uint32_t d = state[3];
        std::uint32_t e = state[4];
        std::uint32_t f = state[5];
        std::uint32_t g = state[6];
        std::uint32_t h = state[7];
        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint32_t big1 =
                rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t choose =
                (e & f) ^ (~e & g);
            const std::uint32_t temp1 =
                h + big1 + choose + constants[i] + w[i];
            const std::uint32_t big0 =
                rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t majority =
                (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = big0 + majority;
            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
        state[5] += f;
        state[6] += g;
        state[7] += h;
    }
    std::array<std::uint8_t, 32> digest{};
    for (std::size_t i = 0; i < state.size(); ++i) {
        digest[i * 4] =
            static_cast<std::uint8_t>(state[i] >> 24);
        digest[i * 4 + 1] =
            static_cast<std::uint8_t>(state[i] >> 16);
        digest[i * 4 + 2] =
            static_cast<std::uint8_t>(state[i] >> 8);
        digest[i * 4 + 3] = static_cast<std::uint8_t>(state[i]);
    }
    return digest;
}

std::string base64url(const std::uint8_t *data, std::size_t length) {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve((length * 4 + 2) / 3);
    for (std::size_t i = 0; i < length; i += 3) {
        const std::uint32_t a = data[i];
        const std::uint32_t b =
            i + 1 < length ? data[i + 1] : 0;
        const std::uint32_t c =
            i + 2 < length ? data[i + 2] : 0;
        out.push_back(alphabet[(a >> 2) & 0x3f]);
        out.push_back(alphabet[((a & 0x03) << 4) | ((b >> 4) & 0x0f)]);
        if (i + 1 < length) {
            out.push_back(
                alphabet[((b & 0x0f) << 2) | ((c >> 6) & 0x03)]);
        }
        if (i + 2 < length) {
            out.push_back(alphabet[c & 0x3f]);
        }
    }
    return out;
}

bool random_bytes(std::uint8_t *out, std::size_t length) noexcept {
    std::size_t offset = 0;
    while (offset < length) {
        const ssize_t got =
            ::getrandom(out + offset, length - offset, 0);
        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        offset += static_cast<std::size_t>(got);
    }
    return true;
}

bool valid_verifier(std::string_view verifier) noexcept {
    if (verifier.size() < 43u || verifier.size() > 128u) {
        return false;
    }
    return std::ranges::all_of(verifier, [](char ch) {
        return is_unreserved(static_cast<unsigned char>(ch));
    });
}

void append_query(std::string &out, std::string_view key,
                  std::string_view value) {
    out += key;
    out.push_back('=');
    for (const unsigned char ch : value) {
        if (is_unreserved(ch)) {
            out.push_back(static_cast<char>(ch));
        } else {
            static constexpr char hex[] = "0123456789ABCDEF";
            out.push_back('%');
            out.push_back(hex[ch >> 4]);
            out.push_back(hex[ch & 0x0f]);
        }
    }
}

std::string_view strip_extra_prefix(std::string_view extra) noexcept {
    while (!extra.empty() &&
           (extra.front() == '&' || extra.front() == '?')) {
        extra.remove_prefix(1);
    }
    return extra;
}

bool valid_http_url(std::string_view url) noexcept {
    return url.starts_with("http://") || url.starts_with("https://");
}

bool valid_string(std::string_view text) noexcept {
    return !text.empty() && !has_nul(text.data(),
                                     static_cast<std::uint32_t>(text.size()));
}

struct TokenFields {
    std::string access_token;
    std::string token_type;
    std::string refresh_token;
    std::string scope;
    std::string id_token;
    std::uint32_t expires_in = 0;
    bool has_expires_in = false;
};

void append_utf8(std::string &out, std::uint32_t code) {
    if (code <= 0x7Fu) {
        out.push_back(static_cast<char>(code));
    } else if (code <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (code >> 6)));
        out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
    } else if (code <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (code >> 12)));
        out.push_back(static_cast<char>(
            0x80u | ((code >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (code >> 18)));
        out.push_back(static_cast<char>(
            0x80u | ((code >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(
            0x80u | ((code >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
    }
}

bool parse_hex4(std::string_view text, std::size_t pos,
                std::uint32_t &out) noexcept {
    if (pos + 4 > text.size()) {
        return false;
    }
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const char ch = text[pos + i];
        value <<= 4;
        if (ch >= '0' && ch <= '9') {
            value |= static_cast<std::uint32_t>(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
            value |= static_cast<std::uint32_t>(ch - 'a' + 10);
        } else if (ch >= 'A' && ch <= 'F') {
            value |= static_cast<std::uint32_t>(ch - 'A' + 10);
        } else {
            return false;
        }
    }
    out = value;
    return true;
}

class Json {
public:
    explicit Json(std::string_view input) : input_(input) {}

    bool parse_token(TokenFields &out) {
        skip_ws();
        if (!take('{')) {
            return false;
        }
        skip_ws();
        if (take('}')) {
            return false;
        }
        while (true) {
            std::string key;
            if (!parse_string(key)) {
                return false;
            }
            skip_ws();
            if (!take(':')) {
                return false;
            }
            skip_ws();
            if (key == "access_token") {
                if (!parse_string(out.access_token)) {
                    return false;
                }
            } else if (key == "token_type") {
                if (!parse_string(out.token_type)) {
                    return false;
                }
            } else if (key == "refresh_token") {
                if (!parse_string(out.refresh_token)) {
                    return false;
                }
            } else if (key == "scope") {
                if (!parse_string(out.scope)) {
                    return false;
                }
            } else if (key == "id_token") {
                if (!parse_string(out.id_token)) {
                    return false;
                }
            } else if (key == "expires_in") {
                if (!parse_expires(out.expires_in)) {
                    return false;
                }
                out.has_expires_in = true;
            } else if (!skip_value(0)) {
                return false;
            }
            skip_ws();
            if (take('}')) {
                break;
            }
            if (!take(',')) {
                return false;
            }
            skip_ws();
        }
        skip_ws();
        return pos_ == input_.size() && !out.access_token.empty();
    }

private:
    void skip_ws() noexcept {
        while (pos_ < input_.size() &&
               (input_[pos_] == ' ' || input_[pos_] == '\n' ||
                input_[pos_] == '\r' || input_[pos_] == '\t')) {
            ++pos_;
        }
    }

    bool take(char ch) noexcept {
        if (pos_ < input_.size() && input_[pos_] == ch) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool parse_string(std::string &out) {
        if (!take('"')) {
            return false;
        }
        out.clear();
        while (pos_ < input_.size()) {
            const unsigned char ch =
                static_cast<unsigned char>(input_[pos_++]);
            if (ch == '"') {
                return true;
            }
            if (ch < 0x20u) {
                return false;
            }
            if (ch != '\\') {
                out.push_back(static_cast<char>(ch));
                continue;
            }
            if (pos_ >= input_.size()) {
                return false;
            }
            const char escape = input_[pos_++];
            switch (escape) {
                case '"':
                    out.push_back('"');
                    break;
                case '\\':
                    out.push_back('\\');
                    break;
                case '/':
                    out.push_back('/');
                    break;
                case 'b':
                    out.push_back('\b');
                    break;
                case 'f':
                    out.push_back('\f');
                    break;
                case 'n':
                    out.push_back('\n');
                    break;
                case 'r':
                    out.push_back('\r');
                    break;
                case 't':
                    out.push_back('\t');
                    break;
                case 'u': {
                    std::uint32_t code = 0;
                    if (!parse_hex4(input_, pos_, code)) {
                        return false;
                    }
                    pos_ += 4;
                    if (code >= 0xD800u && code <= 0xDBFFu) {
                        if (pos_ + 2 <= input_.size() &&
                            input_[pos_] == '\\' &&
                            input_[pos_ + 1] == 'u') {
                            std::uint32_t low = 0;
                            if (!parse_hex4(input_, pos_ + 2, low)) {
                                return false;
                            }
                            pos_ += 6;
                            if (low >= 0xDC00u && low <= 0xDFFFu) {
                                code = 0x10000u +
                                       ((code - 0xD800u) << 10) +
                                       (low - 0xDC00u);
                            } else {
                                code = 0xFFFDu;
                            }
                        } else {
                            code = 0xFFFDu;
                        }
                    } else if (code >= 0xDC00u && code <= 0xDFFFu) {
                        code = 0xFFFDu;
                    }
                    append_utf8(out, code);
                    break;
                }
                default:
                    return false;
            }
        }
        return false;
    }

    bool parse_expires(std::uint32_t &out) {
        if (pos_ < input_.size() && input_[pos_] == '"') {
            std::string text;
            if (!parse_string(text)) {
                return false;
            }
            std::uint64_t value = 0;
            const auto result = std::from_chars(
                text.data(), text.data() + text.size(), value);
            if (result.ec != std::errc{} ||
                result.ptr != text.data() + text.size() ||
                value > max_uint32) {
                return false;
            }
            out = static_cast<std::uint32_t>(value);
            return true;
        }
        std::uint64_t value = 0;
        const char *start = input_.data() + pos_;
        const char *end = input_.data() + input_.size();
        const auto result = std::from_chars(start, end, value);
        if (result.ec != std::errc{} || result.ptr == start ||
            value > max_uint32) {
            return false;
        }
        pos_ = static_cast<std::size_t>(result.ptr - input_.data());
        out = static_cast<std::uint32_t>(value);
        return true;
    }

    bool skip_value(int depth) {
        if (depth > 32) {
            return false;
        }
        skip_ws();
        if (pos_ >= input_.size()) {
            return false;
        }
        const char ch = input_[pos_];
        if (ch == '"') {
            std::string ignored;
            return parse_string(ignored);
        }
        if (ch == '{') {
            ++pos_;
            skip_ws();
            if (take('}')) {
                return true;
            }
            while (true) {
                std::string key;
                if (!parse_string(key)) {
                    return false;
                }
                skip_ws();
                if (!take(':') || !skip_value(depth + 1)) {
                    return false;
                }
                skip_ws();
                if (take('}')) {
                    return true;
                }
                if (!take(',')) {
                    return false;
                }
                skip_ws();
            }
        }
        if (ch == '[') {
            ++pos_;
            skip_ws();
            if (take(']')) {
                return true;
            }
            while (true) {
                if (!skip_value(depth + 1)) {
                    return false;
                }
                skip_ws();
                if (take(']')) {
                    return true;
                }
                if (!take(',')) {
                    return false;
                }
                skip_ws();
            }
        }
        if (ch == 't') {
            if (input_.substr(pos_, 4) != "true") {
                return false;
            }
            pos_ += 4;
            return true;
        }
        if (ch == 'f') {
            if (input_.substr(pos_, 5) != "false") {
                return false;
            }
            pos_ += 5;
            return true;
        }
        if (ch == 'n') {
            if (input_.substr(pos_, 4) != "null") {
                return false;
            }
            pos_ += 4;
            return true;
        }
        while (pos_ < input_.size()) {
            const char c = input_[pos_];
            if ((c >= '0' && c <= '9') || c == '-' || c == '+' ||
                c == '.' || c == 'e' || c == 'E') {
                ++pos_;
            } else {
                break;
            }
        }
        return true;
    }

    std::string_view input_;
    std::size_t pos_ = 0;
};

char *duplicate(const std::string &value) {
    if (value.empty()) {
        return nullptr;
    }
    auto *out = static_cast<char *>(std::malloc(value.size() + 1));
    if (out == nullptr) {
        return nullptr;
    }
    std::memcpy(out, value.data(), value.size());
    out[value.size()] = '\0';
    return out;
}

void clear_token(libliui_media_oauth_token &token) noexcept {
    std::free(token.access_token);
    std::free(token.token_type);
    std::free(token.refresh_token);
    std::free(token.scope);
    std::free(token.id_token);
    token = libliui_media_oauth_token{};
    token.struct_size = sizeof(token);
}

libliui_result fill_token(const TokenFields &fields,
                          libliui_media_oauth_token *out_token) {
    libliui_media_oauth_token token{};
    token.struct_size = sizeof(token);
    token.access_token = duplicate(fields.access_token);
    token.access_token_length =
        static_cast<std::uint32_t>(fields.access_token.size());
    token.token_type = duplicate(fields.token_type);
    token.token_type_length =
        static_cast<std::uint32_t>(fields.token_type.size());
    token.refresh_token = duplicate(fields.refresh_token);
    token.refresh_token_length =
        static_cast<std::uint32_t>(fields.refresh_token.size());
    token.scope = duplicate(fields.scope);
    token.scope_length =
        static_cast<std::uint32_t>(fields.scope.size());
    token.id_token = duplicate(fields.id_token);
    token.id_token_length =
        static_cast<std::uint32_t>(fields.id_token.size());
    token.expires_in = fields.expires_in;
    token.has_expires_in = fields.has_expires_in;
    if ((!fields.access_token.empty() && token.access_token == nullptr) ||
        (!fields.token_type.empty() && token.token_type == nullptr) ||
        (!fields.refresh_token.empty() && token.refresh_token == nullptr) ||
        (!fields.scope.empty() && token.scope == nullptr) ||
        (!fields.id_token.empty() && token.id_token == nullptr)) {
        clear_token(token);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    *out_token = token;
    return LIBLIUI_RESULT_OK;
}

libliui_result perform_token_request(std::string endpoint,
                                     std::string body,
                                     std::uint32_t timeout_ms,
                                     libliui_media_oauth_token *out_token) {
    libliui_net_request request{};
    request.struct_size = sizeof(request);
    request.method = "POST";
    request.method_length = 4;
    request.url = endpoint.c_str();
    request.url_length = static_cast<std::uint32_t>(endpoint.size());
    request.headers =
        "Content-Type: application/x-www-form-urlencoded\r\n"
        "Accept: application/json";
    request.headers_length =
        static_cast<std::uint32_t>(std::strlen(request.headers));
    request.body = body.data();
    request.body_length = static_cast<std::uint32_t>(body.size());
    request.timeout_ms = timeout_ms;
    request.follow_redirects = false;
    libliui_net_response response{};
    response.struct_size = sizeof(response);
    libliui_result result =
        libliui_net_http_perform(&request, &response);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_net_response_destroy(&response);
        return result;
    }
    if (response.status_code < 200 || response.status_code >= 300) {
        libliui_net_response_destroy(&response);
        return LIBLIUI_RESULT_PLATFORM;
    }
    const std::string_view response_body =
        response.body != nullptr
            ? std::string_view(static_cast<const char *>(response.body),
                               response.body_length)
            : std::string_view{};
    TokenFields fields;
    if (!Json(response_body).parse_token(fields)) {
        libliui_net_response_destroy(&response);
        return LIBLIUI_RESULT_PLATFORM;
    }
    result = fill_token(fields, out_token);
    libliui_net_response_destroy(&response);
    return result;
}

} // namespace

extern "C" libliui_result
libliui_media_oauth_pkce_challenge(const char *verifier,
                                   std::uint32_t verifier_length,
                                   char out_challenge[64]) {
    if (verifier == nullptr || verifier_length == 0 ||
        verifier_length > max_uint32 || out_challenge == nullptr ||
        !valid_verifier(std::string_view(verifier, verifier_length))) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::string_view text(verifier, verifier_length);
    const auto digest = sha256(text);
    const std::string challenge = base64url(digest.data(), digest.size());
    if (challenge.size() + 1 > 64) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    std::memcpy(out_challenge, challenge.data(), challenge.size());
    out_challenge[challenge.size()] = '\0';
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_oauth_pkce_generate(libliui_media_oauth_pkce *out_pkce) {
    if (out_pkce == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (out_pkce->struct_size < sizeof(*out_pkce)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::array<std::uint8_t, 32> random{};
    if (!random_bytes(random.data(), random.size())) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    const std::string verifier = base64url(random.data(), random.size());
    const auto digest = sha256(verifier);
    const std::string challenge =
        base64url(digest.data(), digest.size());
    if (verifier.size() >= sizeof(out_pkce->verifier) ||
        challenge.size() >= sizeof(out_pkce->challenge)) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    *out_pkce = libliui_media_oauth_pkce{};
    out_pkce->struct_size = sizeof(*out_pkce);
    std::memcpy(out_pkce->verifier, verifier.data(), verifier.size());
    out_pkce->verifier[verifier.size()] = '\0';
    std::memcpy(out_pkce->challenge, challenge.data(), challenge.size());
    out_pkce->challenge[challenge.size()] = '\0';
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_oauth_authorize_url(
    const libliui_media_oauth_authorize_request *request,
    char **out_url, std::uint32_t *out_length) {
    if (request == nullptr || out_url == nullptr ||
        out_length == nullptr ||
        request->struct_size < sizeof(*request)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_url = nullptr;
    *out_length = 0;
    const std::string_view endpoint = text_view(
        request->authorization_endpoint,
        request->authorization_endpoint_length);
    const std::string_view client_id = text_view(
        request->client_id, request->client_id_length);
    const std::string_view redirect_uri = text_view(
        request->redirect_uri, request->redirect_uri_length);
    const std::string_view scope = text_view(
        request->scope, request->scope_length);
    const std::string_view state = text_view(
        request->state, request->state_length);
    const std::string_view code_challenge = text_view(
        request->code_challenge, request->code_challenge_length);
    const std::string_view extra(
        strip_extra_prefix(text_view(
            request->extra_parameters,
            request->extra_parameters_length)));
    if (!valid_http_url(endpoint) || !valid_string(client_id) ||
        !valid_string(redirect_uri) ||
        !valid_string(code_challenge) ||
        !valid_text(request->scope, request->scope_length) ||
        !valid_text(request->state, request->state_length) ||
        !valid_text(request->extra_parameters,
                    request->extra_parameters_length) ||
        has_nul(request->authorization_endpoint,
                request->authorization_endpoint_length) ||
        has_nul(request->client_id, request->client_id_length) ||
        has_nul(request->redirect_uri, request->redirect_uri_length) ||
        has_nul(request->code_challenge,
                request->code_challenge_length) ||
        has_nul(request->scope, request->scope_length) ||
        has_nul(request->state, request->state_length) ||
        has_nul(request->extra_parameters,
                request->extra_parameters_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        std::string url(endpoint);
        char separator = url.find('?') == std::string::npos
                             ? '?'
                             : (url.back() == '?' || url.back() == '&'
                                    ? '\0'
                                    : '&');
        if (separator != '\0') {
            url.push_back(separator);
        }
        append_query(url, "response_type", "code");
        url.push_back('&');
        append_query(url, "client_id", client_id);
        url.push_back('&');
        append_query(url, "redirect_uri", redirect_uri);
        url.push_back('&');
        append_query(url, "code_challenge", code_challenge);
        url += "&code_challenge_method=S256";
        if (!scope.empty()) {
            url.push_back('&');
            append_query(url, "scope", scope);
        }
        if (!state.empty()) {
            url.push_back('&');
            append_query(url, "state", state);
        }
        if (!extra.empty()) {
            url.push_back('&');
            url += extra;
        }
        if (url.size() > max_uint32) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        auto *buffer = static_cast<char *>(std::malloc(url.size() + 1));
        if (buffer == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::memcpy(buffer, url.data(), url.size());
        buffer[url.size()] = '\0';
        *out_url = buffer;
        *out_length = static_cast<std::uint32_t>(url.size());
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_media_oauth_url_destroy(char *url) {
    std::free(url);
}

extern "C" libliui_result
libliui_media_oauth_exchange_code(
    const libliui_media_oauth_code_request *request,
    libliui_media_oauth_token *out_token) {
    if (request == nullptr || out_token == nullptr ||
        request->struct_size < sizeof(*request) ||
        out_token->struct_size < sizeof(*out_token)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    clear_token(*out_token);
    const std::string_view endpoint = text_view(
        request->token_endpoint, request->token_endpoint_length);
    const std::string_view client_id = text_view(
        request->client_id, request->client_id_length);
    const std::string_view redirect_uri = text_view(
        request->redirect_uri, request->redirect_uri_length);
    const std::string_view code =
        text_view(request->code, request->code_length);
    const std::string_view verifier = text_view(
        request->code_verifier, request->code_verifier_length);
    const std::string_view client_secret = text_view(
        request->client_secret, request->client_secret_length);
    const std::string_view scope =
        text_view(request->scope, request->scope_length);
    const std::string_view extra(
        strip_extra_prefix(text_view(
            request->extra_parameters,
            request->extra_parameters_length)));
    if (!valid_http_url(endpoint) || !valid_string(client_id) ||
        !valid_string(redirect_uri) || !valid_string(code) ||
        !valid_string(verifier) ||
        !valid_text(request->client_secret,
                    request->client_secret_length) ||
        !valid_text(request->scope, request->scope_length) ||
        !valid_text(request->extra_parameters,
                    request->extra_parameters_length) ||
        has_nul(request->token_endpoint, request->token_endpoint_length) ||
        has_nul(request->client_id, request->client_id_length) ||
        has_nul(request->redirect_uri, request->redirect_uri_length) ||
        has_nul(request->code, request->code_length) ||
        has_nul(request->code_verifier, request->code_verifier_length) ||
        has_nul(request->client_secret, request->client_secret_length) ||
        has_nul(request->scope, request->scope_length) ||
        has_nul(request->extra_parameters,
                request->extra_parameters_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        std::string body;
        append_query(body, "grant_type", "authorization_code");
        body.push_back('&');
        append_query(body, "code", code);
        body.push_back('&');
        append_query(body, "redirect_uri", redirect_uri);
        body.push_back('&');
        append_query(body, "client_id", client_id);
        body.push_back('&');
        append_query(body, "code_verifier", verifier);
        if (!client_secret.empty()) {
            body.push_back('&');
            append_query(body, "client_secret", client_secret);
        }
        if (!scope.empty()) {
            body.push_back('&');
            append_query(body, "scope", scope);
        }
        if (!extra.empty()) {
            body.push_back('&');
            body += extra;
        }
        return perform_token_request(std::string(endpoint), std::move(body),
                                     request->timeout_ms, out_token);
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_media_oauth_refresh(
    const libliui_media_oauth_refresh_request *request,
    libliui_media_oauth_token *out_token) {
    if (request == nullptr || out_token == nullptr ||
        request->struct_size < sizeof(*request) ||
        out_token->struct_size < sizeof(*out_token)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    clear_token(*out_token);
    const std::string_view endpoint = text_view(
        request->token_endpoint, request->token_endpoint_length);
    const std::string_view client_id = text_view(
        request->client_id, request->client_id_length);
    const std::string_view refresh_token = text_view(
        request->refresh_token, request->refresh_token_length);
    const std::string_view client_secret = text_view(
        request->client_secret, request->client_secret_length);
    const std::string_view scope =
        text_view(request->scope, request->scope_length);
    const std::string_view extra(
        strip_extra_prefix(text_view(
            request->extra_parameters,
            request->extra_parameters_length)));
    if (!valid_http_url(endpoint) || !valid_string(client_id) ||
        !valid_string(refresh_token) ||
        !valid_text(request->client_secret,
                    request->client_secret_length) ||
        !valid_text(request->scope, request->scope_length) ||
        !valid_text(request->extra_parameters,
                    request->extra_parameters_length) ||
        has_nul(request->token_endpoint, request->token_endpoint_length) ||
        has_nul(request->client_id, request->client_id_length) ||
        has_nul(request->refresh_token, request->refresh_token_length) ||
        has_nul(request->client_secret, request->client_secret_length) ||
        has_nul(request->scope, request->scope_length) ||
        has_nul(request->extra_parameters,
                request->extra_parameters_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        std::string body;
        append_query(body, "grant_type", "refresh_token");
        body.push_back('&');
        append_query(body, "refresh_token", refresh_token);
        body.push_back('&');
        append_query(body, "client_id", client_id);
        if (!client_secret.empty()) {
            body.push_back('&');
            append_query(body, "client_secret", client_secret);
        }
        if (!scope.empty()) {
            body.push_back('&');
            append_query(body, "scope", scope);
        }
        if (!extra.empty()) {
            body.push_back('&');
            body += extra;
        }
        return perform_token_request(std::string(endpoint), std::move(body),
                                     request->timeout_ms, out_token);
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_media_oauth_token_destroy(libliui_media_oauth_token *token) {
    if (token == nullptr) {
        return;
    }
    clear_token(*token);
}
