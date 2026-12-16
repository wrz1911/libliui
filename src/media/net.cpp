// Original libliui remote media provider module built atop libliui_net and
// libliui_media_core; no third-party JSON dependency.

#include "libliui/media/net.h"

#include <cctype>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/media/core.h"
#include "libliui/net/http.h"

namespace {

struct ParsedTrack {
    std::string uri;
    std::string title;
    std::string artist;
    std::uint32_t duration_ms = 0;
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

class JsonParser {
public:
    explicit JsonParser(std::string_view input) : input_(input) {}

    bool parse_tracks(std::vector<ParsedTrack> &out) {
        skip_ws();
        if (!take('{')) {
            return false;
        }
        skip_ws();
        if (take('}')) {
            return false;
        }
        bool seen_tracks = false;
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
            if (key == "tracks") {
                if (seen_tracks || !parse_tracks_array(out)) {
                    return false;
                }
                seen_tracks = true;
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
        return seen_tracks && pos_ == input_.size();
    }

private:
    bool parse_tracks_array(std::vector<ParsedTrack> &out) {
        if (!take('[')) {
            return false;
        }
        skip_ws();
        if (take(']')) {
            return true;
        }
        while (true) {
            ParsedTrack track;
            if (!parse_track_object(track)) {
                return false;
            }
            out.push_back(std::move(track));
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

    bool parse_track_object(ParsedTrack &track) {
        skip_ws();
        if (!take('{')) {
            return false;
        }
        skip_ws();
        if (take('}')) {
            return false;
        }
        bool has_title = false;
        bool has_uri = false;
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
            if (key == "title") {
                if (!parse_string(track.title)) {
                    return false;
                }
                has_title = true;
            } else if (key == "uri") {
                if (!parse_string(track.uri)) {
                    return false;
                }
                has_uri = true;
            } else if (key == "artist") {
                if (!parse_string(track.artist)) {
                    return false;
                }
            } else if (key == "duration_ms") {
                if (!parse_u32(track.duration_ms)) {
                    return false;
                }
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
        return has_title && !track.title.empty() && has_uri &&
               !track.uri.empty();
    }

    bool skip_value(int depth) {
        if (depth > 64) {
            return false;
        }
        skip_ws();
        if (pos_ >= input_.size()) {
            return false;
        }
        const char c = input_[pos_];
        if (c == '"') {
            std::string ignored;
            return parse_string(ignored);
        }
        if (c == '{') {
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
                if (!take(':')) {
                    return false;
                }
                if (!skip_value(depth + 1)) {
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
        if (c == '[') {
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
        if (c == 't') {
            return take_literal("true");
        }
        if (c == 'f') {
            return take_literal("false");
        }
        if (c == 'n') {
            return take_literal("null");
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return skip_number();
        }
        return false;
    }

    bool skip_number() {
        if (pos_ < input_.size() && input_[pos_] == '-') {
            ++pos_;
        }
        if (pos_ >= input_.size()) {
            return false;
        }
        if (input_[pos_] == '0') {
            ++pos_;
        } else if (input_[pos_] >= '1' && input_[pos_] <= '9') {
            while (pos_ < input_.size() &&
                   std::isdigit(static_cast<unsigned char>(
                       input_[pos_])) != 0) {
                ++pos_;
            }
        } else {
            return false;
        }
        if (pos_ < input_.size() && input_[pos_] == '.') {
            ++pos_;
            if (pos_ >= input_.size() ||
                std::isdigit(static_cast<unsigned char>(input_[pos_])) ==
                    0) {
                return false;
            }
            while (pos_ < input_.size() &&
                   std::isdigit(static_cast<unsigned char>(
                       input_[pos_])) != 0) {
                ++pos_;
            }
        }
        if (pos_ < input_.size() &&
            (input_[pos_] == 'e' || input_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < input_.size() &&
                (input_[pos_] == '+' || input_[pos_] == '-')) {
                ++pos_;
            }
            if (pos_ >= input_.size() ||
                std::isdigit(static_cast<unsigned char>(input_[pos_])) ==
                    0) {
                return false;
            }
            while (pos_ < input_.size() &&
                   std::isdigit(static_cast<unsigned char>(
                       input_[pos_])) != 0) {
                ++pos_;
            }
        }
        return true;
    }

    bool parse_u32(std::uint32_t &out) {
        if (pos_ < input_.size() && input_[pos_] == '-') {
            return false;
        }
        if (pos_ >= input_.size() ||
            std::isdigit(static_cast<unsigned char>(input_[pos_])) == 0) {
            return false;
        }
        std::uint64_t value = 0;
        while (pos_ < input_.size() &&
               std::isdigit(static_cast<unsigned char>(
                   input_[pos_])) != 0) {
            value = value * 10 +
                    static_cast<std::uint64_t>(input_[pos_] - '0');
            if (value > std::numeric_limits<std::uint32_t>::max()) {
                return false;
            }
            ++pos_;
        }
        if (pos_ < input_.size() &&
            (input_[pos_] == '.' || input_[pos_] == 'e' ||
             input_[pos_] == 'E')) {
            return false;
        }
        out = static_cast<std::uint32_t>(value);
        return true;
    }

    bool parse_string(std::string &out) {
        if (pos_ >= input_.size() || input_[pos_] != '"') {
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < input_.size()) {
            const unsigned char c =
                static_cast<unsigned char>(input_[pos_++]);
            if (c == '"') {
                return true;
            }
            if (c < 0x20u) {
                return false;
            }
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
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
                    if (!parse_hex4(code)) {
                        return false;
                    }
                    if (code >= 0xD800u && code <= 0xDBFFu) {
                        if (pos_ + 2 > input_.size() ||
                            input_[pos_] != '\\' ||
                            input_[pos_ + 1] != 'u') {
                            return false;
                        }
                        pos_ += 2;
                        std::uint32_t low = 0;
                        if (!parse_hex4(low) || low < 0xDC00u ||
                            low > 0xDFFFu) {
                            return false;
                        }
                        code = 0x10000u +
                               ((code - 0xD800u) << 10) +
                               (low - 0xDC00u);
                    } else if (code >= 0xDC00u && code <= 0xDFFFu) {
                        return false;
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

    bool parse_hex4(std::uint32_t &out) {
        if (pos_ + 4 > input_.size()) {
            return false;
        }
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = input_[pos_++];
            value <<= 4;
            if (c >= '0' && c <= '9') {
                value |= static_cast<std::uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                value |= static_cast<std::uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                value |= static_cast<std::uint32_t>(c - 'A' + 10);
            } else {
                return false;
            }
        }
        out = value;
        return true;
    }

    bool take_literal(std::string_view word) {
        if (input_.substr(pos_, word.size()) != word) {
            return false;
        }
        pos_ += word.size();
        return true;
    }

    bool take(char c) {
        if (pos_ >= input_.size() || input_[pos_] != c) {
            return false;
        }
        ++pos_;
        return true;
    }

    void skip_ws() {
        while (pos_ < input_.size() &&
               (input_[pos_] == ' ' || input_[pos_] == '\t' ||
                input_[pos_] == '\r' || input_[pos_] == '\n')) {
            ++pos_;
        }
    }

    std::string_view input_;
    std::size_t pos_ = 0;
};

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return (text != nullptr && length != 0) ||
           (text == nullptr && length == 0);
}

bool contains_nul(const char *text, std::uint32_t length) noexcept {
    return text != nullptr && length != 0 &&
           std::memchr(text, '\0', length) != nullptr;
}

bool valid_query(const libliui_media_net_query *query) noexcept {
    return query != nullptr && query->struct_size >= sizeof(*query) &&
           query->endpoint != nullptr && query->endpoint_length != 0 &&
           valid_text(query->query, query->query_length) &&
           valid_text(query->headers, query->headers_length) &&
           !contains_nul(query->endpoint, query->endpoint_length) &&
           !contains_nul(query->query, query->query_length) &&
           !contains_nul(query->headers, query->headers_length);
}

bool unreserved(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' ||
           c == '~';
}

std::string encode_query(std::string_view value) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string encoded;
    encoded.reserve(value.size());
    for (const char c : value) {
        if (unreserved(c)) {
            encoded.push_back(c);
        } else {
            const unsigned char byte = static_cast<unsigned char>(c);
            encoded.push_back('%');
            encoded.push_back(hex[byte >> 4]);
            encoded.push_back(hex[byte & 0x0Fu]);
        }
    }
    return encoded;
}

std::string request_url(std::string_view endpoint, std::string_view query) {
    if (query.empty()) {
        return std::string(endpoint);
    }
    std::string base(endpoint);
    std::string fragment;
    const std::size_t hash = base.find('#');
    if (hash != std::string::npos) {
        fragment = base.substr(hash);
        base.erase(hash);
    }
    base += base.find('?') == std::string::npos ? '?' : '&';
    base += "q=";
    base += encode_query(query);
    base += fragment;
    return base;
}

} // namespace

extern "C" const char *
libliui_media_net_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid remote provider request";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "remote provider unsupported";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "invalid remote provider state";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "remote provider request/response error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal remote provider error";
    }
    return "unknown remote provider error";
}

extern "C" libliui_result
libliui_media_net_search(const libliui_media_net_query *query,
                         libliui_media_net_track_fn callback,
                         void *userdata) {
    if (!valid_query(query) || callback == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const std::string_view endpoint(query->endpoint,
                                        query->endpoint_length);
        const std::string_view search =
            query->query_length != 0
                ? std::string_view(query->query, query->query_length)
                : std::string_view{};
        const std::string headers =
            query->headers_length != 0
                ? std::string(query->headers, query->headers_length)
                : std::string{};
        const std::string url = request_url(endpoint, search);
        libliui_net_request request{};
        request.struct_size = sizeof(request);
        request.method = "GET";
        request.method_length = 3;
        request.url = url.data();
        request.url_length = static_cast<std::uint32_t>(url.size());
        request.headers =
            headers.empty() ? nullptr : headers.data();
        request.headers_length =
            static_cast<std::uint32_t>(headers.size());
        request.timeout_ms = query->timeout_ms;
        request.follow_redirects = query->follow_redirects;
        libliui_net_response response{};
        response.struct_size = sizeof(response);
        const libliui_result network =
            libliui_net_http_perform(&request, &response);
        if (network != LIBLIUI_RESULT_OK) {
            libliui_net_response_destroy(&response);
            return network;
        }
        const bool ok_status =
            response.status_code >= 200u && response.status_code < 300u;
        std::string body;
        if (ok_status && response.body != nullptr &&
            response.body_length != 0) {
            body.assign(static_cast<const char *>(response.body),
                        response.body_length);
        }
        libliui_net_response_destroy(&response);
        if (!ok_status) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        std::vector<ParsedTrack> tracks;
        JsonParser parser{body};
        if (!parser.parse_tracks(tracks)) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        for (const ParsedTrack &parsed : tracks) {
            libliui_media_core_track track{};
            track.struct_size = sizeof(track);
            track.uri = parsed.uri.data();
            track.uri_length =
                static_cast<std::uint32_t>(parsed.uri.size());
            track.title = parsed.title.data();
            track.title_length =
                static_cast<std::uint32_t>(parsed.title.size());
            track.artist = parsed.artist.empty()
                               ? nullptr
                               : parsed.artist.data();
            track.artist_length =
                static_cast<std::uint32_t>(parsed.artist.size());
            track.duration_ms = parsed.duration_ms;
            callback(userdata, &track);
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
