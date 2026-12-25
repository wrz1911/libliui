#pragma once

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <initializer_list>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "libliui/xun.hpp"

namespace libliui::xun::json {

// Optional JSON projection for the headless Xun prototype. It has no
// third-party dependency and no runtime/process of its own. The JSON schema is
// a tool-friendly representation of the same Scene/Plan/Catalog values.

struct Error {
    std::size_t offset = 0;
    std::string path;
    std::string message;
    std::string code;
    std::vector<std::string> suggestions;
    std::optional<std::size_t> operation;
};

namespace detail {

struct Value;
using Array = std::vector<Value>;
using Object = std::map<std::string, Value>;

struct Value {
    using Storage =
        std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;
    Storage data;

    Value() : data(nullptr) {}
    Value(std::nullptr_t) : data(nullptr) {}
    Value(bool value) : data(value) {}
    Value(double value) : data(value) {}
    Value(std::string value) : data(std::move(value)) {}
    Value(std::string_view value) : data(std::string(value)) {}
    Value(const char *value) : data(std::string(value)) {}
    Value(Array value) : data(std::move(value)) {}
    Value(Object value) : data(std::move(value)) {}
};

inline Value make_object(
    std::initializer_list<std::pair<std::string, Value>> items) {
    Object object;
    for (const auto &item : items) {
        object.emplace(item.first, item.second);
    }
    return Value(std::move(object));
}

inline std::string_view kind_name(Kind kind) noexcept {
    for (const KindInfo &info : kind_infos) {
        if (info.kind == kind) {
            return info.name;
        }
    }
    return "unknown";
}

inline std::string_view role_name(Role role) noexcept {
    for (const RoleInfo &info : role_infos) {
        if (info.role == role) {
            return info.name;
        }
    }
    return "unknown";
}

inline std::string_view size_mode_name(SizeMode mode) noexcept {
    for (const SizeModeInfo &info : size_mode_infos) {
        if (info.mode == mode) {
            return info.name;
        }
    }
    return "unknown";
}

inline std::string_view align_name(Align align) noexcept {
    for (const AlignInfo &info : align_infos) {
        if (info.align == align) {
            return info.name;
        }
    }
    return "start";
}

inline std::string_view overflow_name(TextOverflow overflow) noexcept {
    for (const TextOverflowInfo &info : overflow_infos) {
        if (info.overflow == overflow) {
            return info.name;
        }
    }
    return "clip";
}

inline std::string_view scroll_axis_name(ScrollAxis axis) noexcept {
    for (const ScrollAxisInfo &info : scroll_axis_infos) {
        if (info.axis == axis) {
            return info.name;
        }
    }
    return "vertical";
}

inline std::string_view state_name(State state) noexcept {
    for (const StateInfo &info : state_infos) {
        if (info.state == state) {
            return info.name;
        }
    }
    return "unknown";
}

inline std::string_view diagnostic_name(DiagnosticCode code) noexcept {
    for (const DiagnosticInfo &info : diagnostic_infos) {
        if (info.code == code) {
            return info.name;
        }
    }
    return "unknown";
}

inline std::string_view severity_name(Severity severity) noexcept {
    return severity == Severity::error ? "error" : "warning";
}

inline std::string_view space_name(SpaceToken token) noexcept {
    switch (token) {
        case SpaceToken::none:
            return "none";
        case SpaceToken::xs:
            return "xs";
        case SpaceToken::sm:
            return "sm";
        case SpaceToken::md:
            return "md";
        case SpaceToken::lg:
            return "lg";
        case SpaceToken::xl:
            return "xl";
    }
    return "none";
}

inline std::string_view theme_color_name(ui::ThemeColor color) noexcept {
    switch (color) {
        case ui::ThemeColor::bg:
            return "bg";
        case ui::ThemeColor::surface:
            return "surface";
        case ui::ThemeColor::elevated:
            return "elevated";
        case ui::ThemeColor::border:
            return "border";
        case ui::ThemeColor::text:
            return "text";
        case ui::ThemeColor::text_dim:
            return "text_dim";
        case ui::ThemeColor::accent:
            return "accent";
        case ui::ThemeColor::danger:
            return "danger";
        case ui::ThemeColor::hover:
            return "hover";
        case ui::ThemeColor::press:
            return "press";
        case ui::ThemeColor::shadow:
            return "shadow";
        case ui::ThemeColor::focus_ring:
            return "focus_ring";
        case ui::ThemeColor::on_accent:
            return "on_accent";
        case ui::ThemeColor::faint:
            return "faint";
        case ui::ThemeColor::line:
            return "line";
        case ui::ThemeColor::surface_edge:
            return "surface_edge";
        case ui::ThemeColor::fill:
            return "fill";
        case ui::ThemeColor::wood:
            return "wood";
        case ui::ThemeColor::fire:
            return "fire";
        case ui::ThemeColor::earth:
            return "earth";
        case ui::ThemeColor::metal:
            return "metal";
        case ui::ThemeColor::water:
            return "water";
    }
    return "unknown";
}

inline std::string_view text_role_name(ui::TextRole role) noexcept {
    switch (role) {
        case ui::TextRole::numeral:
            return "numeral";
        case ui::TextRole::display:
            return "display";
        case ui::TextRole::title:
            return "title";
        case ui::TextRole::heading:
            return "heading";
        case ui::TextRole::lead:
            return "lead";
        case ui::TextRole::body:
            return "body";
        case ui::TextRole::label:
            return "label";
        case ui::TextRole::caption:
            return "caption";
        case ui::TextRole::micro:
            return "micro";
    }
    return "unknown";
}

inline bool kind_from_name(std::string_view name, Kind &out) noexcept {
    for (const KindInfo &info : kind_infos) {
        if (info.name == name) {
            out = info.kind;
            return true;
        }
    }
    return false;
}

inline bool role_from_name(std::string_view name, Role &out) noexcept {
    for (const RoleInfo &info : role_infos) {
        if (info.name == name) {
            out = info.role;
            return true;
        }
    }
    return false;
}

inline bool state_from_name(std::string_view name, State &out) noexcept {
    for (const StateInfo &info : state_infos) {
        if (info.name == name) {
            out = info.state;
            return true;
        }
    }
    return false;
}

inline bool align_from_name(std::string_view name, Align &out) noexcept {
    for (const AlignInfo &info : align_infos) {
        if (info.name == name) {
            out = info.align;
            return true;
        }
    }
    return false;
}

inline bool overflow_from_name(std::string_view name,
                               TextOverflow &out) noexcept {
    for (const TextOverflowInfo &info : overflow_infos) {
        if (info.name == name) {
            out = info.overflow;
            return true;
        }
    }
    return false;
}

inline std::string_view font_family_name(FontFamily family) noexcept {
    switch (family) {
        case FontFamily::default_family:
            return "default";
        case FontFamily::alternate:
            return "alternate";
    }
    return "default";
}

inline bool font_family_from_name(std::string_view name,
                                  FontFamily &out) noexcept {
    if (name == "default") {
        out = FontFamily::default_family;
        return true;
    }
    if (name == "alternate") {
        out = FontFamily::alternate;
        return true;
    }
    return false;
}

inline bool scroll_axis_from_name(std::string_view name,
                                  ScrollAxis &out) noexcept {
    for (const ScrollAxisInfo &info : scroll_axis_infos) {
        if (info.name == name) {
            out = info.axis;
            return true;
        }
    }
    return false;
}

inline bool space_from_name(std::string_view name, SpaceToken &out) noexcept {
    if (name == "none") {
        out = SpaceToken::none;
    } else if (name == "xs") {
        out = SpaceToken::xs;
    } else if (name == "sm") {
        out = SpaceToken::sm;
    } else if (name == "md") {
        out = SpaceToken::md;
    } else if (name == "lg") {
        out = SpaceToken::lg;
    } else if (name == "xl") {
        out = SpaceToken::xl;
    } else {
        return false;
    }
    return true;
}

inline bool theme_color_from_name(std::string_view name,
                                  ui::ThemeColor &out) noexcept {
    static constexpr std::pair<ui::ThemeColor, std::string_view> colors[] = {
        {ui::ThemeColor::bg, "bg"},
        {ui::ThemeColor::surface, "surface"},
        {ui::ThemeColor::elevated, "elevated"},
        {ui::ThemeColor::border, "border"},
        {ui::ThemeColor::text, "text"},
        {ui::ThemeColor::text_dim, "text_dim"},
        {ui::ThemeColor::accent, "accent"},
        {ui::ThemeColor::danger, "danger"},
        {ui::ThemeColor::hover, "hover"},
        {ui::ThemeColor::press, "press"},
        {ui::ThemeColor::shadow, "shadow"},
        {ui::ThemeColor::focus_ring, "focus_ring"},
        {ui::ThemeColor::on_accent, "on_accent"},
        {ui::ThemeColor::faint, "faint"},
        {ui::ThemeColor::line, "line"},
        {ui::ThemeColor::surface_edge, "surface_edge"},
        {ui::ThemeColor::fill, "fill"},
        {ui::ThemeColor::wood, "wood"},
        {ui::ThemeColor::fire, "fire"},
        {ui::ThemeColor::earth, "earth"},
        {ui::ThemeColor::metal, "metal"},
        {ui::ThemeColor::water, "water"},
    };
    for (const auto &[color, color_name] : colors) {
        if (color_name == name) {
            out = color;
            return true;
        }
    }
    return false;
}

inline bool text_role_from_name(std::string_view name,
                                ui::TextRole &out) noexcept {
    static constexpr std::pair<ui::TextRole, std::string_view> roles[] = {
        {ui::TextRole::numeral, "numeral"},
        {ui::TextRole::display, "display"},
        {ui::TextRole::title, "title"},
        {ui::TextRole::heading, "heading"},
        {ui::TextRole::lead, "lead"},
        {ui::TextRole::body, "body"},
        {ui::TextRole::label, "label"},
        {ui::TextRole::caption, "caption"},
        {ui::TextRole::micro, "micro"},
    };
    for (const auto &[role, role_text] : roles) {
        if (role_text == name) {
            out = role;
            return true;
        }
    }
    return false;
}

inline bool fail(Error &error, std::string path, std::string message) {
    if (error.message.empty()) {
        error.offset = 0;
        error.path = std::move(path);
        error.message = std::move(message);
    }
    return false;
}

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    std::expected<Value, Error> parse() {
        skip();
        if (pos_ == text_.size()) {
            return std::unexpected(Error{pos_, "", "unexpected end of JSON"});
        }
        std::optional<Value> value = parse_value();
        if (!value) {
            return std::unexpected(error_.value_or(
                Error{pos_, "", "invalid JSON"}));
        }
        skip();
        if (pos_ != text_.size()) {
            return std::unexpected(
                Error{pos_, "", "trailing data after JSON value"});
        }
        return std::move(*value);
    }

private:
    std::string_view text_;
    std::size_t pos_ = 0;
    std::optional<Error> error_;

    std::optional<Value> fail(std::string message) {
        error_ = Error{pos_, "", std::move(message)};
        return std::nullopt;
    }

    void skip() noexcept {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c != ' ' && c != '\n' && c != '\r' && c != '\t') {
                break;
            }
            ++pos_;
        }
    }

    static void append_utf8(std::string &out, std::uint32_t point) {
        if (point <= 0x7f) {
            out.push_back(static_cast<char>(point));
        } else if (point <= 0x7ff) {
            out.push_back(static_cast<char>(0xc0 | (point >> 6)));
            out.push_back(static_cast<char>(0x80 | (point & 0x3f)));
        } else if (point <= 0xffff) {
            out.push_back(static_cast<char>(0xe0 | (point >> 12)));
            out.push_back(static_cast<char>(0x80 | ((point >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (point & 0x3f)));
        } else {
            out.push_back(static_cast<char>(0xf0 | (point >> 18)));
            out.push_back(static_cast<char>(0x80 | ((point >> 12) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | ((point >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (point & 0x3f)));
        }
    }

    std::optional<std::uint32_t> hex4() {
        if (pos_ + 4 > text_.size()) {
            return std::nullopt;
        }
        std::uint32_t value = 0;
        for (int index = 0; index < 4; ++index) {
            const char c = text_[pos_ + static_cast<std::size_t>(index)];
            value <<= 4;
            if (c >= '0' && c <= '9') {
                value |= static_cast<std::uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                value |= static_cast<std::uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                value |= static_cast<std::uint32_t>(c - 'A' + 10);
            } else {
                return std::nullopt;
            }
        }
        pos_ += 4;
        return value;
    }

    std::optional<std::string> parse_string() {
        if (pos_ >= text_.size() || text_[pos_] != '"') {
            return std::nullopt;
        }
        ++pos_;
        std::string out;
        while (pos_ < text_.size()) {
            const unsigned char c =
                static_cast<unsigned char>(text_[pos_++]);
            if (c == '"') {
                return out;
            }
            if (c == '\\') {
                if (pos_ >= text_.size()) {
                    return std::nullopt;
                }
                const char escape = text_[pos_++];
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
                        const auto first = hex4();
                        if (!first) {
                            return std::nullopt;
                        }
                        std::uint32_t point = *first;
                        if (point >= 0xd800 && point <= 0xdbff) {
                            if (pos_ + 2 > text_.size() ||
                                text_[pos_] != '\\' ||
                                text_[pos_ + 1] != 'u') {
                                return std::nullopt;
                            }
                            pos_ += 2;
                            const auto second = hex4();
                            if (!second || *second < 0xdc00 ||
                                *second > 0xdfff) {
                                return std::nullopt;
                            }
                            point = 0x10000 + ((point - 0xd800) << 10) +
                                    (*second - 0xdc00);
                        } else if (point >= 0xdc00 && point <= 0xdfff) {
                            return std::nullopt;
                        }
                        append_utf8(out, point);
                        break;
                    }
                    default:
                        return std::nullopt;
                }
                continue;
            }
            if (c < 0x20) {
                return std::nullopt;
            }
            out.push_back(static_cast<char>(c));
        }
        return std::nullopt;
    }

    std::optional<Value> parse_number() {
        const std::size_t start = pos_;
        if (text_[pos_] == '-') {
            ++pos_;
        }
        if (pos_ >= text_.size()) {
            return std::nullopt;
        }
        if (text_[pos_] == '0') {
            ++pos_;
        } else if (text_[pos_] >= '1' && text_[pos_] <= '9') {
            while (pos_ < text_.size() && text_[pos_] >= '0' &&
                   text_[pos_] <= '9') {
                ++pos_;
            }
        } else {
            return std::nullopt;
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            if (pos_ >= text_.size() || text_[pos_] < '0' ||
                text_[pos_] > '9') {
                return std::nullopt;
            }
            while (pos_ < text_.size() && text_[pos_] >= '0' &&
                   text_[pos_] <= '9') {
                ++pos_;
            }
        }
        if (pos_ < text_.size() &&
            (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() &&
                (text_[pos_] == '+' || text_[pos_] == '-')) {
                ++pos_;
            }
            if (pos_ >= text_.size() || text_[pos_] < '0' ||
                text_[pos_] > '9') {
                return std::nullopt;
            }
            while (pos_ < text_.size() && text_[pos_] >= '0' &&
                   text_[pos_] <= '9') {
                ++pos_;
            }
        }
        double value = 0.0;
        const char *begin = text_.data() + start;
        const char *end = text_.data() + pos_;
        const auto result =
            std::from_chars(begin, end, value, std::chars_format::general);
        if (result.ec != std::errc() || result.ptr != end ||
            !std::isfinite(value)) {
            return std::nullopt;
        }
        return Value(value);
    }

    std::optional<Value> parse_value() {
        skip();
        if (pos_ >= text_.size()) {
            return fail("unexpected end of JSON");
        }
        const char c = text_[pos_];
        if (c == '{') {
            return parse_object();
        }
        if (c == '[') {
            return parse_array();
        }
        if (c == '"') {
            std::optional<std::string> string = parse_string();
            if (!string) {
                return fail("invalid JSON string");
            }
            return Value(std::move(*string));
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            std::optional<Value> number = parse_number();
            if (!number) {
                return fail("invalid JSON number");
            }
            return number;
        }
        if (text_.substr(pos_, 4) == "true") {
            pos_ += 4;
            return Value(true);
        }
        if (text_.substr(pos_, 5) == "false") {
            pos_ += 5;
            return Value(false);
        }
        if (text_.substr(pos_, 4) == "null") {
            pos_ += 4;
            return Value(nullptr);
        }
        return fail("unexpected JSON token");
    }

    std::optional<Value> parse_array() {
        ++pos_;
        Array array;
        skip();
        if (pos_ < text_.size() && text_[pos_] == ']') {
            ++pos_;
            return Value(std::move(array));
        }
        while (true) {
            std::optional<Value> value = parse_value();
            if (!value) {
                return std::nullopt;
            }
            array.push_back(std::move(*value));
            skip();
            if (pos_ >= text_.size()) {
                return fail("unterminated JSON array");
            }
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == ']') {
                ++pos_;
                return Value(std::move(array));
            }
            return fail("expected ',' or ']' in JSON array");
        }
    }

    std::optional<Value> parse_object() {
        ++pos_;
        Object object;
        skip();
        if (pos_ < text_.size() && text_[pos_] == '}') {
            ++pos_;
            return Value(std::move(object));
        }
        while (true) {
            skip();
            std::optional<std::string> key = parse_string();
            if (!key) {
                return fail("expected JSON object key");
            }
            skip();
            if (pos_ >= text_.size() || text_[pos_] != ':') {
                return fail("expected ':' after JSON object key");
            }
            ++pos_;
            std::optional<Value> value = parse_value();
            if (!value) {
                return std::nullopt;
            }
            if (!object.emplace(std::move(*key), std::move(*value)).second) {
                return fail("duplicate JSON object key");
            }
            skip();
            if (pos_ >= text_.size()) {
                return fail("unterminated JSON object");
            }
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == '}') {
                ++pos_;
                return Value(std::move(object));
            }
            return fail("expected ',' or '}' in JSON object");
        }
    }
};

inline void append_quoted(std::string &out, std::string_view value) {
    static constexpr char hex[] = "0123456789abcdef";
    out.push_back('"');
    for (const unsigned char c : value) {
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out.push_back(hex[c >> 4]);
                    out.push_back(hex[c & 0x0f]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

inline void write_value(const Value &value, std::string &out) {
    std::visit(
        [&](const auto &item) {
            using T = std::decay_t<decltype(item)>;
            if constexpr (std::is_same_v<T, std::nullptr_t>) {
                out += "null";
            } else if constexpr (std::is_same_v<T, bool>) {
                out += item ? "true" : "false";
            } else if constexpr (std::is_same_v<T, double>) {
                char buffer[64];
                const auto result = std::to_chars(
                    buffer, buffer + sizeof(buffer), item,
                    std::chars_format::general);
                if (result.ec == std::errc()) {
                    out.append(buffer, result.ptr);
                } else {
                    out += "null";
                }
            } else if constexpr (std::is_same_v<T, std::string>) {
                append_quoted(out, item);
            } else if constexpr (std::is_same_v<T, Array>) {
                out.push_back('[');
                for (std::size_t index = 0; index < item.size(); ++index) {
                    if (index != 0) {
                        out.push_back(',');
                    }
                    write_value(item[index], out);
                }
                out.push_back(']');
            } else if constexpr (std::is_same_v<T, Object>) {
                out.push_back('{');
                bool first = true;
                for (const auto &[key, child] : item) {
                    if (!first) {
                        out.push_back(',');
                    }
                    first = false;
                    append_quoted(out, key);
                    out.push_back(':');
                    write_value(child, out);
                }
                out.push_back('}');
            }
        },
        value.data);
}

inline bool as_object(const Value &value, std::string_view path,
                      const Object *&out, Error &error) {
    if (const auto *object = std::get_if<Object>(&value.data)) {
        out = object;
        return true;
    }
    return fail(error, std::string(path), "expected a JSON object");
}

inline bool as_array(const Value &value, std::string_view path,
                     const Array *&out, Error &error) {
    if (const auto *array = std::get_if<Array>(&value.data)) {
        out = array;
        return true;
    }
    return fail(error, std::string(path), "expected a JSON array");
}

inline bool as_string(const Value &value, std::string_view path,
                      std::string &out, Error &error) {
    if (const auto *string = std::get_if<std::string>(&value.data)) {
        out = *string;
        return true;
    }
    return fail(error, std::string(path), "expected a JSON string");
}

inline bool as_number(const Value &value, std::string_view path, double &out,
                      Error &error) {
    if (const auto *number = std::get_if<double>(&value.data)) {
        out = *number;
        return true;
    }
    return fail(error, std::string(path), "expected a JSON number");
}

inline bool as_bool(const Value &value, std::string_view path, bool &out,
                    Error &error) {
    if (const auto *boolean = std::get_if<bool>(&value.data)) {
        out = *boolean;
        return true;
    }
    return fail(error, std::string(path), "expected a JSON boolean");
}

inline bool reject_unknown(const Object &object,
                           std::initializer_list<std::string_view> allowed,
                           std::string_view path, Error &error) {
    for (const auto &[key, value] : object) {
        (void)value;
        bool known = false;
        for (std::string_view name : allowed) {
            if (name == key) {
                known = true;
                break;
            }
        }
        if (!known) {
            return fail(error, std::string(path) + "." + key,
                        "unknown JSON field");
        }
    }
    return true;
}

inline std::string field_path(std::string_view path, std::string_view key) {
    std::string result(path);
    result.push_back('.');
    result.append(key);
    return result;
}

inline const Value *member(const Object &object, std::string_view key) {
    const auto found = object.find(std::string(key));
    return found == object.end() ? nullptr : &found->second;
}

inline bool parse_length(const Value &value, std::string_view path,
                         Length &out, Error &error) {
    if (const auto *number = std::get_if<double>(&value.data)) {
        if (!std::isfinite(*number)) {
            return fail(error, std::string(path), "length must be finite");
        }
        out = Length::px(static_cast<float>(*number));
        return true;
    }
    const Object *object = nullptr;
    if (!as_object(value, path, object, error)) {
        return false;
    }
    if (!reject_unknown(*object, {"token", "px"}, path, error)) {
        return false;
    }
    const Value *token = member(*object, "token");
    const Value *pixels = member(*object, "px");
    if ((token == nullptr) == (pixels == nullptr)) {
        return fail(error, std::string(path),
                    "length needs exactly one of token or px");
    }
    if (token != nullptr) {
        std::string name;
        if (!as_string(*token, field_path(path, "token"), name, error)) {
            return false;
        }
        SpaceToken parsed;
        if (!space_from_name(name, parsed)) {
            return fail(error, field_path(path, "token"),
                        "unknown space token");
        }
        out = Length::space(parsed);
        return true;
    }
    double number = 0.0;
    if (!as_number(*pixels, field_path(path, "px"), number, error)) {
        return false;
    }
    if (!std::isfinite(number)) {
        return fail(error, field_path(path, "px"),
                    "length must be finite");
    }
    out = Length::px(static_cast<float>(number));
    return true;
}

inline bool parse_padding(const Value &value, std::string_view path,
                          Insets &out, Error &error) {
    if (const auto *object = std::get_if<Object>(&value.data)) {
        bool per_side = object->contains("left") ||
                        object->contains("top") ||
                        object->contains("right") ||
                        object->contains("bottom");
        if (per_side) {
            if (!reject_unknown(*object, {"left", "top", "right", "bottom"},
                                path, error)) {
                return false;
            }
            Insets insets;
            const std::pair<std::string_view, Length *> sides[] = {
                {"left", &insets.left},
                {"top", &insets.top},
                {"right", &insets.right},
                {"bottom", &insets.bottom},
            };
            for (const auto &[name, target] : sides) {
                if (const Value *side = member(*object, name)) {
                    if (!parse_length(*side, field_path(path, name), *target,
                                      error)) {
                        return false;
                    }
                }
            }
            out = insets;
            return true;
        }
    }
    Length length;
    if (!parse_length(value, path, length, error)) {
        return false;
    }
    out = Insets::all(length);
    return true;
}

inline bool parse_size_spec(const Value &value, std::string_view path,
                            SizeSpec &out, Error &error) {
    const Object *object = nullptr;
    if (!as_object(value, path, object, error)) {
        return false;
    }
    const Value *mode_value = member(*object, "mode");
    if (mode_value == nullptr) {
        return fail(error, std::string(path), "size spec needs mode");
    }
    std::string mode;
    if (!as_string(*mode_value, field_path(path, "mode"), mode, error)) {
        return false;
    }
    if (mode == "hug") {
        if (!reject_unknown(*object, {"mode"}, path, error)) {
            return false;
        }
        out = SizeSpec::hug();
        return true;
    }
    if (mode == "fill") {
        if (!reject_unknown(*object, {"mode", "weight"}, path, error)) {
            return false;
        }
        double weight = 1.0;
        if (const Value *value = member(*object, "weight")) {
            if (!as_number(*value, field_path(path, "weight"), weight,
                           error)) {
                return false;
            }
        }
        if (!std::isfinite(weight)) {
            return fail(error, field_path(path, "weight"),
                        "weight must be finite");
        }
        out = SizeSpec::fill(static_cast<float>(weight));
        return true;
    }
    if (mode == "fixed") {
        if (!reject_unknown(*object, {"mode", "value", "token"}, path,
                            error)) {
            return false;
        }
        const Value *value = member(*object, "value");
        const Value *token = member(*object, "token");
        if ((value == nullptr) == (token == nullptr)) {
            return fail(error, std::string(path),
                        "fixed size needs exactly one of value or token");
        }
        Length length;
        if (value != nullptr) {
            if (!parse_length(*value, field_path(path, "value"), length,
                              error)) {
                return false;
            }
        } else {
            std::string name;
            if (!as_string(*token, field_path(path, "token"), name, error)) {
                return false;
            }
            SpaceToken parsed;
            if (!space_from_name(name, parsed)) {
                return fail(error, field_path(path, "token"),
                            "unknown space token");
            }
            length = Length::space(parsed);
        }
        out = SizeSpec::fixed(length);
        return true;
    }
    return fail(error, std::string(path), "unknown size mode");
}

inline bool parse_color_mix(const Value &value, std::string_view path,
                            ColorMix &out, Error &error) {
    const Object *object = nullptr;
    if (!as_object(value, path, object, error)) {
        return false;
    }
    if (!reject_unknown(*object, {"from", "to", "amount", "amount_channel"},
                       path, error)) {
        return false;
    }
    const auto read_endpoint = [&](std::string_view key, ui::ThemeColor &target) {
        const Value *field = member(*object, key);
        if (field == nullptr) {
            return fail(error, field_path(path, key),
                        "color mix needs from and to");
        }
        std::string name;
        if (!as_string(*field, field_path(path, key), name, error)) {
            return false;
        }
        if (!theme_color_from_name(name, target)) {
            return fail(error, field_path(path, key),
                        "unknown color mix token");
        }
        return true;
    };
    if (!read_endpoint("from", out.from) ||
        !read_endpoint("to", out.to)) {
        return false;
    }
    const Value *amount = member(*object, "amount");
    const Value *channel = member(*object, "amount_channel");
    if (channel != nullptr) {
        std::string name;
        if (!as_string(*channel, field_path(path, "amount_channel"), name,
                       error)) {
            return false;
        }
        if (name.empty()) {
            return fail(error, field_path(path, "amount_channel"),
                        "amount channel name must be non-empty");
        }
        out.amount_channel = std::move(name);
    }
    if (amount == nullptr && channel == nullptr) {
        return fail(error, field_path(path, "amount"),
                    "color mix needs amount");
    }
    if (amount != nullptr) {
        double number = 0.0;
        if (!as_number(*amount, field_path(path, "amount"), number, error)) {
            return false;
        }
        if (!std::isfinite(number)) {
            return fail(error, field_path(path, "amount"),
                        "color mix amount must be finite");
        }
        out.amount = static_cast<float>(number);
    }
    return true;
}

inline bool parse_text_style_override(const Value &value,
                                      std::string_view path,
                                      TextStyleOverride &out, Error &error) {
    const Object *object = nullptr;
    if (!as_object(value, path, object, error) ||
        !reject_unknown(*object,
                        {"weight", "italic", "line_height", "letter_spacing",
                         "decoration_color", "decoration_thickness",
                         "underline", "strikethrough"},
                        path, error)) {
        return false;
    }
    const auto read_bool = [&](std::string_view key, auto &target) {
        const Value *field = member(*object, key);
        if (field == nullptr) return true;
        bool parsed = false;
        if (!as_bool(*field, field_path(path, key), parsed, error)) {
            return false;
        }
        target = parsed;
        return true;
    };
    const auto read_float = [&](std::string_view key, auto &target,
                                bool nonnegative) {
        const Value *field = member(*object, key);
        if (field == nullptr) return true;
        double parsed = 0.0;
        if (!as_number(*field, field_path(path, key), parsed, error)) {
            return false;
        }
        if (!std::isfinite(parsed) || (nonnegative && parsed < 0.0)) {
            return fail(error, field_path(path, key),
                        "text style number must be finite and in range");
        }
        target = static_cast<float>(parsed);
        return true;
    };
    if (const Value *weight = member(*object, "weight")) {
        double parsed = 0.0;
        if (!as_number(*weight, field_path(path, "weight"), parsed, error)) {
            return false;
        }
        if (!std::isfinite(parsed) || parsed < 0.0 || parsed > 1000.0 ||
            std::trunc(parsed) != parsed) {
            return fail(error, field_path(path, "weight"),
                        "text weight must be an integer in 0..1000");
        }
        out.weight = static_cast<std::uint32_t>(parsed);
    }
    if (const Value *color = member(*object, "decoration_color")) {
        std::string name;
        ui::ThemeColor parsed = ui::ThemeColor::text;
        if (!as_string(*color, field_path(path, "decoration_color"), name,
                       error) ||
            !theme_color_from_name(name, parsed)) {
            return fail(error, field_path(path, "decoration_color"),
                        "unknown text decoration color");
        }
        out.decoration_color = parsed;
    }
    return read_float("line_height", out.line_height, true) &&
           read_float("letter_spacing", out.letter_spacing, false) &&
           read_float("decoration_thickness", out.decoration_thickness,
                      true) &&
           read_bool("italic", out.italic) &&
           read_bool("underline", out.underline) &&
           read_bool("strikethrough", out.strikethrough);
}

inline bool parse_style(const Value &value, std::string_view path,
                        Style &out, Error &error) {
    const Object *object = nullptr;
    if (!as_object(value, path, object, error)) {
        return false;
    }
    if (!reject_unknown(*object,
                        {"text_role", "text_color", "text_align", "text_scale",
                         "fill", "border",
                         "border_width", "opacity", "radius",
                         "scale",
                         "text_mix", "fill_mix", "border_mix",
                         "font_family", "custom_text_color", "custom_fill",
                         "custom_border", "opacity_channel", "scale_channel",
                         "text_style"},
                        path, error)) {
        return false;
    }
    auto read_named = [&](std::string_view key, auto &target,
                          auto parser) -> bool {
        const Value *field = member(*object, key);
        if (field == nullptr) {
            return true;
        }
        std::string name;
        if (!as_string(*field, field_path(path, key), name, error)) {
            return false;
        }
        typename std::decay_t<decltype(target)>::value_type parsed;
        if (!parser(name, parsed)) {
            return fail(error, field_path(path, key),
                        "unknown name in style");
        }
        target = parsed;
        return true;
    };
    if (!read_named("text_role", out.text_role, text_role_from_name) ||
        !read_named("text_color", out.text_color, theme_color_from_name) ||
        !read_named("text_align", out.text_align, align_from_name) ||
        !read_named("font_family", out.font_family, font_family_from_name) ||
        !read_named("fill", out.fill, theme_color_from_name) ||
        !read_named("border", out.border, theme_color_from_name)) {
        return false;
    }
    const auto read_mix = [&](std::string_view key,
                              std::optional<ColorMix> &target) -> bool {
        const Value *field = member(*object, key);
        if (field == nullptr) {
            return true;
        }
        ColorMix mix;
        if (!parse_color_mix(*field, field_path(path, key), mix, error)) {
            return false;
        }
        target = mix;
        return true;
    };
    if (!read_mix("text_mix", out.text_mix) ||
        !read_mix("fill_mix", out.fill_mix) ||
        !read_mix("border_mix", out.border_mix)) {
        return false;
    }
    const auto read_custom = [&](std::string_view key,
                                 std::optional<std::string> &target) -> bool {
        const Value *field = member(*object, key);
        if (field == nullptr) {
            return true;
        }
        std::string name;
        if (!as_string(*field, field_path(path, key), name, error)) {
            return false;
        }
        if (name.empty()) {
            return fail(error, field_path(path, key),
                        "custom color name must be non-empty");
        }
        target = std::move(name);
        return true;
    };
    if (!read_custom("custom_text_color", out.custom_text_color) ||
        !read_custom("custom_fill", out.custom_fill) ||
        !read_custom("custom_border", out.custom_border) ||
        !read_custom("opacity_channel", out.opacity_channel) ||
        !read_custom("scale_channel", out.scale_channel)) {
        return false;
    }
    auto read_number = [&](std::string_view key,
                           std::optional<float> &target) -> bool {
        const Value *field = member(*object, key);
        if (field == nullptr) {
            return true;
        }
        double number = 0.0;
        if (!as_number(*field, field_path(path, key), number, error)) {
            return false;
        }
        if (!std::isfinite(number)) {
            return fail(error, field_path(path, key),
                        "style number must be finite");
        }
        target = static_cast<float>(number);
        return true;
    };
    if (!(read_number("border_width", out.border_width) &&
          read_number("opacity", out.opacity) &&
          read_number("scale", out.scale) &&
          read_number("radius", out.radius) &&
          read_number("text_scale", out.text_scale))) {
        return false;
    }
    if (const Value *text_style = member(*object, "text_style")) {
        return parse_text_style_override(
            *text_style, field_path(path, "text_style"), out.text_style,
            error);
    }
    return true;
}

inline bool parse_state_style(const Value &value, std::string_view path,
                              StateStyle &out, Error &error) {
    const Object *object = nullptr;
    if (!as_object(value, path, object, error)) {
        return false;
    }
    for (const auto &[key, child] : *object) {
        State state = State::none;
        if (!state_from_name(key, state) || state == State::none) {
            return fail(error, field_path(path, key),
                        "unknown state name");
        }
        Style style;
        if (!parse_style(child, field_path(path, key), style, error)) {
            return false;
        }
        switch (state) {
            case State::hover:
                out.hover = style;
                break;
            case State::pressed:
                out.pressed = style;
                break;
            case State::focused:
                out.focused = style;
                break;
            case State::selected:
                out.selected = style;
                break;
            case State::disabled:
                out.disabled = style;
                break;
            case State::loading:
                out.loading = style;
                break;
            case State::invalid:
                out.invalid = style;
                break;
            case State::none:
                break;
        }
    }
    return true;
}

inline bool parse_layout(const Value &value, std::string_view path,
                         Layout &out, Error &error) {
    const Object *object = nullptr;
    if (!as_object(value, path, object, error)) {
        return false;
    }
    if (!reject_unknown(
            *object,
            {"width", "height", "min_width", "max_width", "min_height",
             "max_height", "aspect", "shrink_text", "min_text_scale",
             "padding", "gap", "wrap", "columns", "row_span", "column_span",
             "grid_row", "grid_column", "virtual_item_extent", "virtual_overscan",
             "clip",
             "align_x", "align_y", "max_lines", "overflow",
             "scroll_axis", "scroll_x", "scroll_y",
             "scroll_x_channel", "scroll_y_channel"},
            path, error)) {
        return false;
    }
    if (const Value *width = member(*object, "width")) {
        if (!parse_size_spec(*width, field_path(path, "width"),
                             out.width, error)) {
            return false;
        }
    }
    if (const Value *height = member(*object, "height")) {
        if (!parse_size_spec(*height, field_path(path, "height"),
                             out.height, error)) {
            return false;
        }
    }
    const auto read_constraint = [&](std::string_view key,
                                     std::optional<Length> &target) {
        const Value *field = member(*object, key);
        if (field == nullptr) return true;
        Length parsed;
        if (!parse_length(*field, field_path(path, key), parsed, error)) {
            return false;
        }
        target = parsed;
        return true;
    };
    if (!read_constraint("min_width", out.min_width) ||
        !read_constraint("max_width", out.max_width) ||
        !read_constraint("min_height", out.min_height) ||
        !read_constraint("max_height", out.max_height)) {
        return false;
    }
    if (const Value *aspect = member(*object, "aspect")) {
        double number = 0.0;
        if (!as_number(*aspect, field_path(path, "aspect"), number,
                       error)) {
            return false;
        }
        if (!std::isfinite(number)) {
            return fail(error, field_path(path, "aspect"),
                        "aspect must be finite");
        }
        out.aspect = static_cast<float>(number);
    }
    if (const Value *shrink_text = member(*object, "shrink_text")) {
        if (!as_bool(*shrink_text, field_path(path, "shrink_text"),
                     out.shrink_text, error)) {
            return false;
        }
    }
    if (const Value *min_scale = member(*object, "min_text_scale")) {
        double number = 0.0;
        if (!as_number(*min_scale, field_path(path, "min_text_scale"),
                       number, error)) {
            return false;
        }
        if (!std::isfinite(number)) {
            return fail(error, field_path(path, "min_text_scale"),
                        "min_text_scale must be finite");
        }
        out.min_text_scale = static_cast<float>(number);
    }
    if (const Value *padding = member(*object, "padding")) {
        if (!parse_padding(*padding, field_path(path, "padding"),
                           out.padding, error)) {
            return false;
        }
    }
    if (const Value *gap = member(*object, "gap")) {
        if (!parse_length(*gap, field_path(path, "gap"), out.gap, error)) {
            return false;
        }
    }
    if (const Value *wrap = member(*object, "wrap")) {
        if (!as_bool(*wrap, field_path(path, "wrap"), out.wrap, error)) {
            return false;
        }
    }
    if (const Value *columns = member(*object, "columns")) {
        double number = 0.0;
        if (!as_number(*columns, field_path(path, "columns"), number,
                       error)) {
            return false;
        }
        if (!std::isfinite(number) || number < 0.0 ||
            std::floor(number) != number ||
            number > static_cast<double>(
                         std::numeric_limits<std::size_t>::max())) {
            return fail(error, field_path(path, "columns"),
                        "columns must be a non-negative integer");
        }
        out.columns = static_cast<std::size_t>(number);
    }
    const auto read_grid_index = [&](std::string_view key, auto &target) {
        const Value *field = member(*object, key);
        if (field == nullptr) return true;
        double number = 0.0;
        if (!as_number(*field, field_path(path, key), number, error)) {
            return false;
        }
        if (!std::isfinite(number) || number < 0.0 ||
            std::floor(number) != number ||
            number > static_cast<double>(
                         std::numeric_limits<std::size_t>::max())) {
            return fail(error, field_path(path, key),
                        "grid index must be a non-negative integer");
        }
        target = static_cast<std::size_t>(number);
        return true;
    };
    if (!read_grid_index("row_span", out.row_span) ||
        !read_grid_index("column_span", out.column_span) ||
        !read_grid_index("grid_row", out.grid_row) ||
        !read_grid_index("grid_column", out.grid_column) ||
        !read_grid_index("virtual_overscan", out.virtual_overscan)) {
        return false;
    }
    if (out.row_span > 1024) {
        fail(error, field_path(path, "row_span"),
             "row_span must be at most 1024");
        error.code = "grid_span_invalid";
        error.suggestions = {
            "use row_span in the range 1..1024 or split the grid into nested sections"};
        return false;
    }
    if (const Value *extent = member(*object, "virtual_item_extent")) {
        Length parsed;
        if (!parse_length(*extent, field_path(path, "virtual_item_extent"),
                          parsed, error)) {
            return false;
        }
        out.virtual_item_extent = parsed;
    }
    if (const Value *clip = member(*object, "clip")) {
        if (!as_bool(*clip, field_path(path, "clip"), out.clip, error)) {
            return false;
        }
    }
    auto read_align = [&](std::string_view key, Align &target) -> bool {
        const Value *field = member(*object, key);
        if (field == nullptr) {
            return true;
        }
        std::string name;
        if (!as_string(*field, field_path(path, key), name, error)) {
            return false;
        }
        if (!align_from_name(name, target)) {
            return fail(error, field_path(path, key),
                        "unknown alignment");
        }
        return true;
    };
    if (!read_align("align_x", out.align_x) ||
        !read_align("align_y", out.align_y)) {
        return false;
    }
    if (const Value *max_lines = member(*object, "max_lines")) {
        double number = 0.0;
        if (!as_number(*max_lines, field_path(path, "max_lines"), number,
                       error)) {
            return false;
        }
        if (!std::isfinite(number) || number < 0.0 ||
            std::floor(number) != number ||
            number > static_cast<double>(
                         std::numeric_limits<std::size_t>::max())) {
            return fail(error, field_path(path, "max_lines"),
                        "max_lines must be a non-negative integer");
        }
        out.max_lines = static_cast<std::size_t>(number);
    }
    if (const Value *overflow = member(*object, "overflow")) {
        std::string name;
        if (!as_string(*overflow, field_path(path, "overflow"), name,
                       error)) {
            return false;
        }
        if (!overflow_from_name(name, out.overflow)) {
            return fail(error, field_path(path, "overflow"),
                        "unknown text overflow");
        }
    }
    if (const Value *axis = member(*object, "scroll_axis")) {
        std::string name;
        if (!as_string(*axis, field_path(path, "scroll_axis"), name,
                       error)) {
            return false;
        }
        if (!scroll_axis_from_name(name, out.scroll_axis)) {
            return fail(error, field_path(path, "scroll_axis"),
                        "unknown scroll axis");
        }
    }
    auto read_scroll = [&](std::string_view key, float &target) -> bool {
        const Value *field = member(*object, key);
        if (field == nullptr) {
            return true;
        }
        double number = 0.0;
        if (!as_number(*field, field_path(path, key), number, error)) {
            return false;
        }
        if (!std::isfinite(number)) {
            return fail(error, field_path(path, key),
                        "scroll offset must be finite");
        }
        target = static_cast<float>(number);
        return true;
    };
    if (!read_scroll("scroll_x", out.scroll_x) ||
        !read_scroll("scroll_y", out.scroll_y)) {
        return false;
    }
    auto read_channel = [&](std::string_view key,
                            std::optional<std::string> &target) -> bool {
        const Value *field = member(*object, key);
        if (field == nullptr) {
            return true;
        }
        std::string name;
        if (!as_string(*field, field_path(path, key), name, error)) {
            return false;
        }
        if (name.empty()) {
            return fail(error, field_path(path, key),
                        "scroll channel name must be non-empty");
        }
        target = std::move(name);
        return true;
    };
    if (!read_channel("scroll_x_channel", out.scroll_x_channel) ||
        !read_channel("scroll_y_channel", out.scroll_y_channel)) {
        return false;
    }
    return true;
}

inline std::string_view interaction_kind_name(ui::BehaviorKind kind) {
    switch (kind) {
        case ui::BehaviorKind::button: return "button";
        case ui::BehaviorKind::toggle: return "toggle";
        case ui::BehaviorKind::slider: return "slider";
        case ui::BehaviorKind::select: return "select";
        case ui::BehaviorKind::tabs: return "tabs";
        case ui::BehaviorKind::segmented: return "segmented";
    }
    return "button";
}

inline bool interaction_kind_from_name(std::string_view name,
                                       ui::BehaviorKind &kind) {
    if (name == "button") kind = ui::BehaviorKind::button;
    else if (name == "toggle") kind = ui::BehaviorKind::toggle;
    else if (name == "slider") kind = ui::BehaviorKind::slider;
    else if (name == "select") kind = ui::BehaviorKind::select;
    else if (name == "tabs") kind = ui::BehaviorKind::tabs;
    else if (name == "segmented") kind = ui::BehaviorKind::segmented;
    else return false;
    return true;
}

inline Value interaction_value(const InteractionBinding &binding) {
    Object object;
    object.emplace("kind", Value(interaction_kind_name(binding.kind)));
    object.emplace("event", Value(binding.event));
    object.emplace("item_count", Value(static_cast<double>(binding.item_count)));
    object.emplace("step", Value(binding.step));
    return Value(std::move(object));
}

inline bool parse_interaction_binding(const Value &value,
                                      std::string_view path,
                                      InteractionBinding &out, Error &error) {
    const Object *object = nullptr;
    if (!as_object(value, path, object, error) ||
        !reject_unknown(*object, {"kind", "event", "item_count", "step"},
                        path, error)) {
        return false;
    }
    if (const Value *kind = member(*object, "kind")) {
        std::string name;
        if (!as_string(*kind, field_path(path, "kind"), name, error) ||
            !interaction_kind_from_name(name, out.kind)) {
            return fail(error, field_path(path, "kind"),
                        "unknown interaction kind");
        }
    }
    if (const Value *event = member(*object, "event")) {
        if (!as_string(*event, field_path(path, "event"), out.event, error) ||
            out.event.empty()) {
            return fail(error, field_path(path, "event"),
                        "interaction event must be non-empty");
        }
    }
    const auto number = [&](std::string_view key, double &target) {
        const Value *field = member(*object, key);
        if (field == nullptr) return true;
        return as_number(*field, field_path(path, key), target, error);
    };
    double count = static_cast<double>(out.item_count);
    double step = static_cast<double>(out.step);
    if (!number("item_count", count) || !number("step", step) ||
        !std::isfinite(count) || count < 0.0 || std::trunc(count) != count ||
        count > std::numeric_limits<std::uint32_t>::max() ||
        !std::isfinite(step) || step < 0.0) {
        return fail(error, std::string(path), "invalid interaction numbers");
    }
    out.item_count = static_cast<std::uint32_t>(count);
    out.step = static_cast<float>(step);
    return true;
}

inline bool parse_node(const Value &value, std::string_view path, Node &out,
                       Error &error) {
    const Object *object = nullptr;
    if (!as_object(value, path, object, error)) {
        return false;
    }
    if (!reject_unknown(*object,
                        {"id", "kind", "role", "state", "leaf", "image", "ui",
                         "hit_transparent", "layout_exempt", "text",
                         "spans", "layout", "style", "interaction",
                         "state_style", "children"},
                        path, error)) {
        return false;
    }
    const Value *id = member(*object, "id");
    const Value *kind = member(*object, "kind");
    if (id == nullptr || kind == nullptr) {
        return fail(error, std::string(path),
                    "node needs id and kind");
    }
    if (!as_string(*id, field_path(path, "id"), out.id, error)) {
        return false;
    }
    std::string kind_text;
    if (!as_string(*kind, field_path(path, "kind"), kind_text, error)) {
        return false;
    }
    if (!kind_from_name(kind_text, out.kind)) {
        return fail(error, field_path(path, "kind"), "unknown kind");
    }
    if (const Value *role = member(*object, "role")) {
        std::string role_text;
        if (!as_string(*role, field_path(path, "role"), role_text, error)) {
            return false;
        }
        if (!role_from_name(role_text, out.role)) {
            out.role_name = role_text;
            out.role = Role::plain;
        }
    }
    if (const Value *state = member(*object, "state")) {
        std::string state_text;
        if (!as_string(*state, field_path(path, "state"), state_text,
                       error)) {
            return false;
        }
        if (!state_from_name(state_text, out.state)) {
            return fail(error, field_path(path, "state"),
                        "unknown state");
        }
    }
    if (const Value *leaf = member(*object, "leaf")) {
        if (!as_string(*leaf, field_path(path, "leaf"), out.leaf, error)) {
            return false;
        }
    }
    if (const Value *image = member(*object, "image")) {
        if (!as_string(*image, field_path(path, "image"), out.image,
                       error)) {
            return false;
        }
    }
    if (const Value *ui = member(*object, "ui")) {
        if (!as_string(*ui, field_path(path, "ui"), out.ui, error)) {
            return false;
        }
    }
    if (const Value *hit_transparent =
            member(*object, "hit_transparent")) {
        if (!as_bool(*hit_transparent,
                     field_path(path, "hit_transparent"),
                     out.hit_transparent, error)) {
            return false;
        }
    }
    if (const Value *layout_exempt =
            member(*object, "layout_exempt")) {
        if (!as_bool(*layout_exempt,
                     field_path(path, "layout_exempt"),
                     out.layout_exempt, error)) {
            return false;
        }
    }
    if (const Value *text = member(*object, "text")) {
        if (!as_string(*text, field_path(path, "text"), out.text, error)) {
            return false;
        }
    }
    if (const Value *spans = member(*object, "spans")) {
        const Array *array = nullptr;
        if (!as_array(*spans, field_path(path, "spans"), array, error)) {
            return false;
        }
        out.spans.clear();
        for (std::size_t index = 0; index < array->size(); ++index) {
            const std::string item_path =
                field_path(path, "spans") + "." +
                std::to_string(index);
            const Object *span_object = nullptr;
            if (!as_object((*array)[index], item_path, span_object,
                           error)) {
                return false;
            }
            if (!reject_unknown(*span_object, {"text", "text_color",
                                               "text_role", "text_style"},
                                item_path, error)) {
                return false;
            }
            TextSpan span;
            const Value *span_text = member(*span_object, "text");
            if (span_text == nullptr) {
                return fail(error, item_path, "span needs text");
            }
            if (!as_string(*span_text, field_path(item_path, "text"),
                           span.text, error)) {
                return false;
            }
            if (const Value *color = member(*span_object, "text_color")) {
                std::string color_name;
                if (!as_string(*color, field_path(item_path, "text_color"),
                               color_name, error)) {
                    return false;
                }
                ui::ThemeColor color_value{};
                if (!theme_color_from_name(color_name, color_value)) {
                    return fail(error,
                                field_path(item_path, "text_color"),
                                "unknown text color");
                }
                span.text_color = color_value;
            }
            if (const Value *role = member(*span_object, "text_role")) {
                std::string role_name;
                if (!as_string(*role, field_path(item_path, "text_role"),
                               role_name, error)) {
                    return false;
                }
                ui::TextRole role_value{};
                if (!text_role_from_name(role_name, role_value)) {
                    return fail(error, field_path(item_path, "text_role"),
                                "unknown text role");
                }
                span.text_role = role_value;
            }
            if (const Value *text_style = member(*span_object, "text_style")) {
                if (!parse_text_style_override(
                        *text_style, field_path(item_path, "text_style"),
                        span.text_style, error)) {
                    return false;
                }
            }
            out.spans.push_back(std::move(span));
        }
    }
    if (const Value *layout = member(*object, "layout")) {
        if (!parse_layout(*layout, field_path(path, "layout"),
                          out.layout, error)) {
            return false;
        }
    }
    if (const Value *style = member(*object, "style")) {
        if (!parse_style(*style, field_path(path, "style"), out.style,
                         error)) {
            return false;
        }
    }
    if (const Value *states = member(*object, "state_style")) {
        if (!parse_state_style(*states, field_path(path, "state_style"),
                               out.state_style, error)) {
            return false;
        }
    }
    if (const Value *interaction = member(*object, "interaction")) {
        InteractionBinding binding;
        if (!parse_interaction_binding(
                *interaction, field_path(path, "interaction"), binding,
                error)) {
            return false;
        }
        out.interaction = std::move(binding);
    }
    if (const Value *children = member(*object, "children")) {
        const Array *array = nullptr;
        if (!as_array(*children, field_path(path, "children"), array,
                      error)) {
            return false;
        }
        for (std::size_t index = 0; index < array->size(); ++index) {
            Node child;
            const std::string child_path =
                field_path(path, "children") + "." +
                std::to_string(index);
            if (!parse_node((*array)[index], child_path, child, error)) {
                return false;
            }
            out.children.push_back(std::move(child));
        }
    }
    if (const auto issue = interaction_validation_error(out)) {
        fail(error, field_path(path, "interaction"), std::string(*issue));
        error.code = "interaction_invalid";
        error.suggestions = {
            "use item_count=0 for auto or the exact direct child count; itemized controls cannot contain layout_exempt children"};
        return false;
    }
    return true;
}

inline bool parse_role_recipe(const Value &value, std::string_view path,
                              RoleRecipe &out, Error &error) {
    const Object *object = nullptr;
    if (!as_object(value, path, object, error)) {
        return false;
    }
    if (!reject_unknown(*object, {"name", "style", "state_style"}, path,
                        error)) {
        return false;
    }
    const Value *name = member(*object, "name");
    if (name == nullptr) {
        return fail(error, std::string(path), "role recipe needs name");
    }
    if (!as_string(*name, field_path(path, "name"), out.name, error)) {
        return false;
    }
    if (const Value *style = member(*object, "style")) {
        if (!parse_style(*style, field_path(path, "style"), out.style,
                         error)) {
            return false;
        }
    }
    if (const Value *styles = member(*object, "state_style")) {
        if (!parse_state_style(*styles, field_path(path, "state_style"),
                               out.state_style, error)) {
            return false;
        }
    }
    return true;
}

inline bool parse_scene(const Value &value, Scene &out, Error &error) {
    const Object *object = nullptr;
    if (!as_object(value, "scene", object, error)) {
        return false;
    }
    if (!reject_unknown(*object, {"revision", "root", "roles"}, "scene",
                        error)) {
        return false;
    }
    if (const Value *revision = member(*object, "revision")) {
        double number = 0.0;
        if (!as_number(*revision, "scene.revision", number, error)) {
            return false;
        }
        if (!std::isfinite(number) || number < 0.0 ||
            std::floor(number) != number ||
            number > static_cast<double>(
                         std::numeric_limits<std::uint64_t>::max())) {
            return fail(error, "scene.revision",
                        "revision must be a non-negative integer");
        }
        out.revision = static_cast<std::uint64_t>(number);
    }
    if (const Value *roles = member(*object, "roles")) {
        const Array *array = nullptr;
        if (!as_array(*roles, "scene.roles", array, error)) {
            return false;
        }
        for (std::size_t index = 0; index < array->size(); ++index) {
            RoleRecipe recipe;
            if (!parse_role_recipe(
                    (*array)[index],
                    "scene.roles." + std::to_string(index), recipe,
                    error)) {
                return false;
            }
            out.roles.push_back(std::move(recipe));
        }
    }
    const Value *root = member(*object, "root");
    if (root == nullptr) {
        return fail(error, "scene", "scene needs root");
    }
    return parse_node(*root, "scene.root", out.root, error);
}

inline Value rgba_value(const core::Color &color) {
    return Value(Array{Value(color.r), Value(color.g), Value(color.b),
                       Value(color.a)});
}

inline Value box_value(const Box &box) {
    return make_object({{"x", Value(box.x)},
                        {"y", Value(box.y)},
                        {"width", Value(box.width)},
                        {"height", Value(box.height)}});
}

inline Value length_value(const Length &length) {
    if (length.kind == Length::Kind::literal) {
        return Value(length.value);
    }
    return make_object({{"token", Value(space_name(length.token))}});
}

inline Value padding_value(const Insets &padding) {
    return make_object({{"left", length_value(padding.left)},
                        {"top", length_value(padding.top)},
                        {"right", length_value(padding.right)},
                        {"bottom", length_value(padding.bottom)}});
}

inline Value size_spec_value(const SizeSpec &spec) {
    switch (spec.mode) {
        case SizeMode::hug:
            return make_object({{"mode", Value("hug")}});
        case SizeMode::fixed:
            return make_object(
                {{"mode", Value("fixed")}, {"value", length_value(spec.value)}});
        case SizeMode::fill:
            return make_object(
                {{"mode", Value("fill")}, {"weight", Value(spec.weight)}});
    }
    return make_object({{"mode", Value("hug")}});
}

inline Value color_mix_value(const ColorMix &mix) {
    Object object{{"from", Value(theme_color_name(mix.from))},
                  {"to", Value(theme_color_name(mix.to))},
                  {"amount", Value(mix.amount)}};
    if (mix.amount_channel) {
        object.emplace("amount_channel", Value(*mix.amount_channel));
    }
    return Value(std::move(object));
}

inline bool text_style_override_has_fields(
    const TextStyleOverride &style) noexcept {
    return style.weight || style.italic || style.line_height ||
           style.letter_spacing || style.decoration_color ||
           style.decoration_thickness || style.underline ||
           style.strikethrough;
}

inline Value text_style_override_value(const TextStyleOverride &style) {
    Object object;
    if (style.weight) object.emplace("weight", Value(static_cast<double>(*style.weight)));
    if (style.italic) object.emplace("italic", Value(*style.italic));
    if (style.line_height) object.emplace("line_height", Value(*style.line_height));
    if (style.letter_spacing) object.emplace("letter_spacing", Value(*style.letter_spacing));
    if (style.decoration_color) {
        object.emplace("decoration_color",
                       Value(theme_color_name(*style.decoration_color)));
    }
    if (style.decoration_thickness) {
        object.emplace("decoration_thickness", Value(*style.decoration_thickness));
    }
    if (style.underline) object.emplace("underline", Value(*style.underline));
    if (style.strikethrough) object.emplace("strikethrough", Value(*style.strikethrough));
    return Value(std::move(object));
}

inline Value style_value(const Style &style) {
    Object object;
    if (text_style_override_has_fields(style.text_style)) {
        object.emplace("text_style",
                       text_style_override_value(style.text_style));
    }
    if (style.text_role) {
        object.emplace("text_role",
                       Value(text_role_name(*style.text_role)));
    }
    if (style.text_color) {
        object.emplace("text_color",
                       Value(theme_color_name(*style.text_color)));
    }
    if (style.text_align) {
        object.emplace("text_align",
                       Value(align_name(*style.text_align)));
    }
    if (style.text_scale) {
        object.emplace("text_scale", Value(*style.text_scale));
    }
    if (style.fill) {
        object.emplace("fill", Value(theme_color_name(*style.fill)));
    }
    if (style.border) {
        object.emplace("border", Value(theme_color_name(*style.border)));
    }
    if (style.border_width) {
        object.emplace("border_width", Value(*style.border_width));
    }
    if (style.opacity) {
        object.emplace("opacity", Value(*style.opacity));
    }
    if (style.scale) {
        object.emplace("scale", Value(*style.scale));
    }
    if (style.radius) {
        object.emplace("radius", Value(*style.radius));
    }
    if (style.font_family) {
        object.emplace("font_family",
                       Value(font_family_name(*style.font_family)));
    }
    if (style.custom_text_color) {
        object.emplace("custom_text_color", Value(*style.custom_text_color));
    }
    if (style.custom_fill) {
        object.emplace("custom_fill", Value(*style.custom_fill));
    }
    if (style.custom_border) {
        object.emplace("custom_border", Value(*style.custom_border));
    }
    if (style.opacity_channel) {
        object.emplace("opacity_channel", Value(*style.opacity_channel));
    }
    if (style.scale_channel) {
        object.emplace("scale_channel", Value(*style.scale_channel));
    }
    if (style.text_mix) {
        object.emplace("text_mix", color_mix_value(*style.text_mix));
    }
    if (style.fill_mix) {
        object.emplace("fill_mix", color_mix_value(*style.fill_mix));
    }
    if (style.border_mix) {
        object.emplace("border_mix", color_mix_value(*style.border_mix));
    }
    return Value(std::move(object));
}

inline bool style_has_fields(const Style &style) noexcept {
    return text_style_override_has_fields(style.text_style) ||
           style.text_role.has_value() || style.text_color.has_value() ||
           style.text_align.has_value() || style.text_scale.has_value() ||
           style.fill.has_value() ||
           style.border.has_value() ||
           style.border_width.has_value() || style.opacity.has_value() ||
           style.scale.has_value() ||
           style.radius.has_value() || style.text_mix.has_value() ||
           style.fill_mix.has_value() || style.border_mix.has_value() ||
           style.font_family.has_value() ||
           style.custom_text_color.has_value() ||
           style.custom_fill.has_value() ||
           style.custom_border.has_value() ||
           style.opacity_channel.has_value() ||
           style.scale_channel.has_value();
}

inline Value state_style_value(const StateStyle &styles) {
    Object object;
    if (styles.hover) {
        object.emplace("hover", style_value(*styles.hover));
    }
    if (styles.pressed) {
        object.emplace("pressed", style_value(*styles.pressed));
    }
    if (styles.focused) {
        object.emplace("focused", style_value(*styles.focused));
    }
    if (styles.selected) {
        object.emplace("selected", style_value(*styles.selected));
    }
    if (styles.disabled) {
        object.emplace("disabled", style_value(*styles.disabled));
    }
    if (styles.loading) {
        object.emplace("loading", style_value(*styles.loading));
    }
    if (styles.invalid) {
        object.emplace("invalid", style_value(*styles.invalid));
    }
    return Value(std::move(object));
}

inline bool state_style_has_fields(const StateStyle &styles) noexcept {
    return styles.hover.has_value() || styles.pressed.has_value() ||
           styles.focused.has_value() || styles.selected.has_value() ||
           styles.disabled.has_value() || styles.loading.has_value() ||
           styles.invalid.has_value();
}

inline Value layout_value(const Layout &layout) {
    Object object;
    object.emplace("width", size_spec_value(layout.width));
    object.emplace("height", size_spec_value(layout.height));
    if (layout.min_width) object.emplace("min_width", length_value(*layout.min_width));
    if (layout.max_width) object.emplace("max_width", length_value(*layout.max_width));
    if (layout.min_height) object.emplace("min_height", length_value(*layout.min_height));
    if (layout.max_height) object.emplace("max_height", length_value(*layout.max_height));
    if (layout.aspect) {
        object.emplace("aspect", Value(*layout.aspect));
    }
    object.emplace("shrink_text", Value(layout.shrink_text));
    if (layout.min_text_scale) {
        object.emplace("min_text_scale", Value(*layout.min_text_scale));
    }
    object.emplace("padding", padding_value(layout.padding));
    object.emplace("gap", length_value(layout.gap));
    object.emplace("wrap", Value(layout.wrap));
    object.emplace("columns",
                   Value(static_cast<double>(layout.columns)));
    object.emplace("row_span", Value(static_cast<double>(layout.row_span)));
    object.emplace("column_span", Value(static_cast<double>(layout.column_span)));
    if (layout.grid_row) object.emplace("grid_row", Value(static_cast<double>(*layout.grid_row)));
    if (layout.grid_column) object.emplace("grid_column", Value(static_cast<double>(*layout.grid_column)));
    if (layout.virtual_item_extent) {
        object.emplace("virtual_item_extent", length_value(*layout.virtual_item_extent));
    }
    object.emplace("virtual_overscan", Value(static_cast<double>(layout.virtual_overscan)));
    object.emplace("clip", Value(layout.clip));
    object.emplace("align_x", Value(align_name(layout.align_x)));
    object.emplace("align_y", Value(align_name(layout.align_y)));
    object.emplace("max_lines",
                   Value(static_cast<double>(layout.max_lines)));
    object.emplace("overflow", Value(overflow_name(layout.overflow)));
    object.emplace("scroll_axis",
                   Value(scroll_axis_name(layout.scroll_axis)));
    object.emplace("scroll_x", Value(layout.scroll_x));
    object.emplace("scroll_y", Value(layout.scroll_y));
    if (layout.scroll_x_channel) {
        object.emplace("scroll_x_channel", Value(*layout.scroll_x_channel));
    }
    if (layout.scroll_y_channel) {
        object.emplace("scroll_y_channel", Value(*layout.scroll_y_channel));
    }
    return Value(std::move(object));
}

inline Value node_value(const Node &node) {
    Object object;
    object.emplace("id", Value(node.id));
    object.emplace("kind", Value(kind_name(node.kind)));
    object.emplace("role", Value(node.role_name.empty()
                                    ? std::string(role_name(node.role))
                                    : node.role_name));
    object.emplace("state", Value(state_name(node.state)));
    if (!node.leaf.empty()) {
        object.emplace("leaf", Value(node.leaf));
    }
    if (!node.image.empty()) {
        object.emplace("image", Value(node.image));
    }
    if (!node.ui.empty()) {
        object.emplace("ui", Value(node.ui));
    }
    if (node.hit_transparent) {
        object.emplace("hit_transparent", Value(true));
    }
    if (node.layout_exempt) {
        object.emplace("layout_exempt", Value(true));
    }
    if (!node.text.empty()) {
        object.emplace("text", Value(node.text));
    }
    if (!node.spans.empty()) {
        Array spans;
        spans.reserve(node.spans.size());
        for (const TextSpan &span : node.spans) {
            Object span_object;
            span_object.emplace("text", Value(span.text));
            if (span.text_color) {
                span_object.emplace(
                    "text_color",
                    Value(theme_color_name(*span.text_color)));
            }
            if (span.text_role) {
                span_object.emplace("text_role",
                                    Value(text_role_name(*span.text_role)));
            }
            if (text_style_override_has_fields(span.text_style)) {
                span_object.emplace(
                    "text_style", text_style_override_value(span.text_style));
            }
            spans.push_back(Value(std::move(span_object)));
        }
        object.emplace("spans", Value(std::move(spans)));
    }
    object.emplace("layout", layout_value(node.layout));
    if (node.interaction) {
        object.emplace("interaction", interaction_value(*node.interaction));
    }
    if (style_has_fields(node.style)) {
        object.emplace("style", style_value(node.style));
    }
    if (state_style_has_fields(node.state_style)) {
        object.emplace("state_style", state_style_value(node.state_style));
    }
    if (!node.children.empty()) {
        Array children;
        children.reserve(node.children.size());
        for (const Node &child : node.children) {
            children.push_back(node_value(child));
        }
        object.emplace("children", Value(std::move(children)));
    }
    return Value(std::move(object));
}

inline Value role_recipe_value(const RoleRecipe &recipe) {
    Object object;
    object.emplace("name", Value(recipe.name));
    object.emplace("style", style_value(recipe.style));
    if (state_style_has_fields(recipe.state_style)) {
        object.emplace("state_style",
                       state_style_value(recipe.state_style));
    }
    return Value(std::move(object));
}

inline Value scene_value(const Scene &scene) {
    Object object;
    object.emplace("revision", Value(static_cast<double>(scene.revision)));
    object.emplace("root", node_value(scene.root));
    if (!scene.roles.empty()) {
        Array roles;
        roles.reserve(scene.roles.size());
        for (const RoleRecipe &recipe : scene.roles) {
            roles.push_back(role_recipe_value(recipe));
        }
        object.emplace("roles", Value(std::move(roles)));
    }
    return Value(std::move(object));
}

inline Value text_style_value(const core::TextStyle &style) {
    return make_object(
        {{"size", Value(style.size)},
         {"color", rgba_value(style.color)},
         {"bold", Value(style.bold)},
         {"underline", Value(style.underline)},
         {"strikethrough", Value(style.strikethrough)},
         {"overline", Value(style.overline)},
         {"alternate", Value(style.alternate)},
         {"shadow",
          make_object({{"color", rgba_value(style.shadow.color)},
                       {"offset_x", Value(style.shadow.offset_x)},
                       {"offset_y", Value(style.shadow.offset_y)},
                       {"blur", Value(style.shadow.blur)}})}});
}

inline Value resolved_style_value(const ResolvedStyle &style) {
    Object object;
    if (style.text_role) {
        object.emplace("text_role",
                       Value(text_role_name(*style.text_role)));
    }
    if (style.text_color) {
        object.emplace("text_color",
                       Value(theme_color_name(*style.text_color)));
    }
    if (style.font_family) {
        object.emplace("font_family",
                       Value(font_family_name(*style.font_family)));
    }
    if (style.text) {
        object.emplace("text", text_style_value(*style.text));
    }
    object.emplace("text_align", Value(align_name(style.text_align)));
    if (style.fill) {
        object.emplace("fill", rgba_value(*style.fill));
    }
    if (style.border) {
        object.emplace("border", rgba_value(*style.border));
    }
    object.emplace("border_width", Value(style.border_width));
    object.emplace("opacity", Value(style.opacity));
    object.emplace("scale", Value(style.scale));
    object.emplace("radius", Value(style.radius));
    return Value(std::move(object));
}

inline Value text_line_value(const TextLineBox &line) {
    return make_object({{"x", Value(line.x)},
                        {"y", Value(line.y)},
                        {"width", Value(line.width)},
                        {"height", Value(line.height)},
                        {"baseline", Value(line.baseline)},
                        {"begin_byte", Value(static_cast<double>(line.begin_byte))},
                        {"end_byte", Value(static_cast<double>(line.end_byte))}});
}

inline Value text_block_value(const TextBlock &block) {
    Array lines;
    lines.reserve(block.lines.size());
    for (const TextLineBox &line : block.lines) {
        lines.push_back(text_line_value(line));
    }
    return make_object(
        {{"width", Value(block.width)},
         {"height", Value(block.height)},
         {"line_count", Value(static_cast<double>(block.line_count))},
         {"wrap_width", Value(block.wrap_width)},
         {"lines", Value(std::move(lines))},
         {"truncated", Value(block.truncated)}});
}

inline Value diagnostic_value(const Diagnostic &diagnostic) {
    Object object{
        {"severity", Value(severity_name(diagnostic.severity))},
        {"code", Value(diagnostic_name(diagnostic.code))},
        {"node", Value(diagnostic.node)},
        {"message", Value(diagnostic.message)},
        {"required", Value(diagnostic.required)},
        {"available", Value(diagnostic.available)},
    };
    if (!diagnostic.suggestions.empty()) {
        Array suggestions;
        suggestions.reserve(diagnostic.suggestions.size());
        for (const std::string &suggestion : diagnostic.suggestions) {
            suggestions.push_back(Value(suggestion));
        }
        object.emplace("suggestions", Value(std::move(suggestions)));
    }
    return Value(std::move(object));
}

inline Value diagnostics_value(const std::vector<Diagnostic> &diagnostics) {
    Array array;
    array.reserve(diagnostics.size());
    for (const Diagnostic &diagnostic : diagnostics) {
        array.push_back(diagnostic_value(diagnostic));
    }
    return Value(std::move(array));
}

inline Value solved_node_value(const SolvedNode &node) {
    Object object;
    object.emplace("source_index",
                   Value(static_cast<double>(node.source_index)));
    object.emplace("source_child_count",
                   Value(static_cast<double>(node.source_child_count)));
    if (node.interaction) {
        object.emplace("interaction", interaction_value(*node.interaction));
    }
    object.emplace("id", Value(node.id));
    object.emplace("kind", Value(kind_name(node.kind)));
    if (!node.leaf.empty()) {
        object.emplace("leaf", Value(node.leaf));
    }
    if (!node.image.empty()) {
        object.emplace("image", Value(node.image));
    }
    if (!node.ui.empty()) {
        object.emplace("ui", Value(node.ui));
    }
    if (node.hit_transparent) {
        object.emplace("hit_transparent", Value(true));
    }
    if (node.layout_exempt) {
        object.emplace("layout_exempt", Value(true));
    }
    object.emplace("box", box_value(node.box));
    object.emplace("content", box_value(node.content));
    object.emplace("clip", Value(node.clip));
    object.emplace("scroll_x", Value(node.scroll_x));
    object.emplace("scroll_y", Value(node.scroll_y));
    object.emplace("scroll_extent_width",
                   Value(node.scroll_extent_width));
    object.emplace("scroll_extent_height",
                   Value(node.scroll_extent_height));
    object.emplace("style", resolved_style_value(node.style));
    if (node.text) {
        object.emplace("text", text_block_value(*node.text));
    }
    if (!node.text_content.empty()) {
        object.emplace("text_content", Value(node.text_content));
    }
    if (!node.text_display.empty()) {
        object.emplace("text_display", Value(node.text_display));
    }
    if (!node.text_spans.empty()) {
        Array spans;
        spans.reserve(node.text_spans.size());
        for (const SolvedTextSpan &span : node.text_spans) {
            Object span_object;
            span_object.emplace("text", Value(span.text));
            span_object.emplace("color", rgba_value(span.color));
            if (span.text_role) {
                span_object.emplace("text_role",
                                    Value(text_role_name(*span.text_role)));
            }
            span_object.emplace("style", text_style_value(span.style));
            spans.push_back(Value(std::move(span_object)));
        }
        object.emplace("text_spans", Value(std::move(spans)));
    }
    if (!node.text_display_spans.empty()) {
        Array spans;
        spans.reserve(node.text_display_spans.size());
        for (const SolvedTextSpan &span : node.text_display_spans) {
            Object span_object;
            span_object.emplace("text", Value(span.text));
            span_object.emplace("color", rgba_value(span.color));
            if (span.text_role) {
                span_object.emplace("text_role",
                                    Value(text_role_name(*span.text_role)));
            }
            span_object.emplace("style", text_style_value(span.style));
            spans.push_back(Value(std::move(span_object)));
        }
        object.emplace("text_display_spans", Value(std::move(spans)));
    }
    if (!node.children.empty()) {
        Array children;
        children.reserve(node.children.size());
        for (const SolvedNode &child : node.children) {
            children.push_back(solved_node_value(child));
        }
        object.emplace("children", Value(std::move(children)));
    }
    return Value(std::move(object));
}

inline Value plan_value(const Plan &plan) {
    return make_object(
        {{"revision", Value(static_cast<double>(plan.revision))},
         {"root", solved_node_value(plan.root)},
         {"diagnostics", diagnostics_value(plan.diagnostics)}});
}

inline Value validation_value(const Validation &validation) {
    return make_object(
        {{"ok", Value(validation.ok())},
         {"diagnostics", diagnostics_value(validation.diagnostics)}});
}

inline Value tool_catalog_value() {
    auto list = [](std::initializer_list<std::string_view> names) {
        Array array;
        for (std::string_view name : names) {
            array.push_back(Value(name));
        }
        return Value(std::move(array));
    };
    auto type_map = [](std::initializer_list<
                       std::pair<std::string_view, std::string_view>>
                           entries) {
        Object object;
        for (const auto &[field, type] : entries) {
            object.emplace(std::string(field), Value(type));
        }
        return Value(std::move(object));
    };
    Array tools;
    auto push = [&](std::string_view name, std::string_view summary,
                    std::string_view returns,
                    std::initializer_list<std::string_view> required,
                    std::initializer_list<std::string_view> optional,
                    std::initializer_list<
                        std::pair<std::string_view, std::string_view>>
                        types) {
        Array fields;
        for (std::string_view field : required) {
            fields.push_back(Value(field));
        }
        for (std::string_view field : optional) {
            fields.push_back(Value(field));
        }
        Object object;
        object.emplace("tool", Value(name));
        object.emplace("summary", Value(summary));
        object.emplace("returns", Value(returns));
        object.emplace("fields", Value(std::move(fields)));
        object.emplace("required", list(required));
        object.emplace("optional", list(optional));
        object.emplace("types", type_map(types));
        tools.push_back(Value(std::move(object)));
    };
    push("xun.catalog",
         "catalog, token names/values, features and tools",
         "catalog",
         {"tool"}, {}, {{"tool", "string"}});
    push("xun.solve", "solve a Scene into a Plan",
         "Plan",
         {"tool", "scene", "viewport"}, {},
         {{"tool", "string"}, {"scene", "object"},
          {"viewport", "object"}});
    push("xun.inspect", "inspect one solved node by stable id",
         "NodeInspection",
         {"tool", "scene", "viewport", "id"}, {},
         {{"tool", "string"}, {"scene", "object"},
          {"viewport", "object"}, {"id", "string"}});
    push("xun.validate", "validate layout diagnostics and text contrast",
         "Validation",
         {"tool", "scene", "viewport"}, {"min_contrast"},
         {{"tool", "string"}, {"scene", "object"},
          {"viewport", "object"}, {"min_contrast", "number"}});
    push("xun.patch", "apply atomic patch ops to a Scene",
         "Scene",
         {"tool", "scene", "ops"}, {"expected_revision"},
         {{"tool", "string"}, {"scene", "object"},
          {"expected_revision", "integer"}, {"ops", "array"}});
    push("xun.diff", "solve before/after and diff the Plans",
         "PlanDiff",
         {"tool", "before", "after", "viewport"}, {},
         {{"tool", "string"}, {"before", "object"}, {"after", "object"},
          {"viewport", "object"}});
    push("xun.measure", "measure one Node",
         "Measurement",
         {"tool", "node", "viewport"}, {},
         {{"tool", "string"}, {"node", "object"},
          {"viewport", "object"}});
    push("xun.why", "explain node ancestry, clipping, overlap and diagnostics",
         "WhyReport",
         {"tool", "scene", "viewport", "id"}, {},
         {{"tool", "string"}, {"scene", "object"},
          {"viewport", "object"}, {"id", "string"}});
    push("xun.where", "reverse-map a rectangle to visible solved nodes",
         "WhereReport",
         {"tool", "scene", "viewport", "x", "y", "width", "height"}, {},
         {{"tool", "string"}, {"scene", "object"},
          {"viewport", "object"}, {"x", "number"}, {"y", "number"},
          {"width", "number"}, {"height", "number"}});
    push("xun.hit", "hit-test a point against a solved Scene",
         "HitResult",
         {"tool", "scene", "viewport", "x", "y"}, {},
         {{"tool", "string"}, {"scene", "object"},
          {"viewport", "object"}, {"x", "number"}, {"y", "number"}});
    push("xun.caret", "text caret geometry by byte offset",
         "CaretGeometry or null",
         {"tool", "scene", "viewport", "id", "byte_offset"},
         {"affinity"},
         {{"tool", "string"}, {"scene", "object"},
          {"viewport", "object"}, {"id", "string"},
          {"byte_offset", "integer"}, {"affinity", "string"}});
    push("xun.selection", "text selection rectangles by byte range",
         "Box array or null",
         {"tool", "scene", "viewport", "id", "start_byte", "end_byte"},
         {},
         {{"tool", "string"}, {"scene", "object"},
          {"viewport", "object"}, {"id", "string"},
          {"start_byte", "integer"}, {"end_byte", "integer"}});
    return Value(std::move(tools));
}

inline Value patch_ops_value() {
    Array ops;
    for (std::string_view op :
         {"set_text", "set_role", "set_role_name", "set_size",
          "set_padding", "set_gap", "set_style", "set_layout",
          "set_interaction", "set_state_style", "set_leaf", "set_state", "insert_child",
          "remove_node", "set_roles"}) {
        ops.push_back(Value(op));
    }
    return Value(std::move(ops));
}

inline Value patch_op_schema_value() {
    auto list = [](std::initializer_list<std::string_view> names) {
        Array array;
        for (std::string_view name : names) {
            array.push_back(Value(name));
        }
        return Value(std::move(array));
    };
    auto type_map = [](std::initializer_list<
                       std::pair<std::string_view, std::string_view>>
                           entries) {
        Object object;
        for (const auto &[field, type] : entries) {
            object.emplace(std::string(field), Value(type));
        }
        return Value(std::move(object));
    };
    Object schema;
    auto add = [&](std::string_view op,
                   std::initializer_list<std::string_view> required,
                   std::initializer_list<
                       std::pair<std::string_view, std::string_view>>
                       types) {
        Object entry;
        entry.emplace("required", list(required));
        entry.emplace("types", type_map(types));
        schema.emplace(std::string(op), Value(std::move(entry)));
    };
    add("set_text", {"op", "id", "text"},
        {{"op", "string"}, {"id", "string"}, {"text", "string"}});
    add("set_role", {"op", "id", "role"},
        {{"op", "string"}, {"id", "string"}, {"role", "string"}});
    add("set_role_name", {"op", "id", "role_name"},
        {{"op", "string"}, {"id", "string"},
         {"role_name", "string"}});
    add("set_size", {"op", "id", "width", "height"},
        {{"op", "string"}, {"id", "string"}, {"width", "object"},
         {"height", "object"}});
    add("set_padding", {"op", "id", "padding"},
        {{"op", "string"}, {"id", "string"},
         {"padding", "object|number"}});
    add("set_gap", {"op", "id", "gap"},
        {{"op", "string"}, {"id", "string"},
         {"gap", "number|object"}});
    add("set_style", {"op", "id", "style"},
        {{"op", "string"}, {"id", "string"}, {"style", "object"}});
    add("set_layout", {"op", "id", "layout"},
        {{"op", "string"}, {"id", "string"}, {"layout", "object"}});
    add("set_interaction", {"op", "id", "interaction"},
        {{"op", "string"}, {"id", "string"},
         {"interaction", "object|null"}});
    add("set_state_style", {"op", "id", "state_style"},
        {{"op", "string"}, {"id", "string"},
         {"state_style", "object"}});
    add("set_leaf", {"op", "id", "leaf"},
        {{"op", "string"}, {"id", "string"}, {"leaf", "string"}});
    add("set_state", {"op", "id", "state"},
        {{"op", "string"}, {"id", "string"}, {"state", "string"}});
    add("insert_child", {"op", "parent", "index", "node"},
        {{"op", "string"}, {"parent", "string"}, {"index", "integer"},
         {"node", "object"}});
    add("remove_node", {"op", "id"},
        {{"op", "string"}, {"id", "string"}});
    add("set_roles", {"op", "roles"},
        {{"op", "string"}, {"roles", "array"}});
    return Value(std::move(schema));
}

inline Value scene_schema_value() {
    auto list = [](std::initializer_list<std::string_view> names) {
        Array array;
        for (std::string_view name : names) {
            array.push_back(Value(name));
        }
        return Value(std::move(array));
    };
    auto object_schema =
        [&](std::initializer_list<std::string_view> required,
            std::initializer_list<std::string_view> optional,
            std::initializer_list<
                std::pair<std::string_view, std::string_view>>
                fields) {
            Object entry;
            entry.emplace("required", list(required));
            entry.emplace("optional", list(optional));
            Object type_map;
            for (const auto &[field, type] : fields) {
                type_map.emplace(std::string(field), Value(type));
            }
            entry.emplace("fields", Value(std::move(type_map)));
            return Value(std::move(entry));
        };
    Object schema;
    schema.emplace(
        "Scene",
        object_schema({"root"}, {"revision", "roles"},
                      {{"revision", "integer"}, {"root", "Node"},
                       {"roles", "RoleRecipe[]"}}));
    schema.emplace(
        "RoleRecipe",
        object_schema({"name"}, {"style", "state_style"},
                      {{"name", "string"}, {"style", "Style"},
                       {"state_style", "StateStyle"}}));
    schema.emplace(
        "Node",
        object_schema(
            {"id", "kind"},
            {"role", "state", "leaf", "image", "ui", "text", "layout", "style",
             "interaction",
             "state_style", "hit_transparent", "layout_exempt",
             "spans", "children"},
            {{"id", "string"}, {"kind", "Kind"}, {"role", "string"},
             {"state", "State"}, {"leaf", "string"},
             {"image", "string"}, {"ui", "string"}, {"text", "string"},
             {"layout", "Layout"}, {"style", "Style"},
             {"interaction", "NodeInteraction"},
             {"state_style", "StateStyle"},
             {"hit_transparent", "boolean"},
             {"layout_exempt", "boolean"}, {"spans", "TextSpan[]"},
             {"children", "Node[]"}}));
    schema.emplace(
        "NodeInteraction",
        object_schema({}, {"kind", "event", "item_count", "step"},
                      {{"kind", "string"}, {"event", "string"},
                       {"item_count", "integer"}, {"step", "number"}}));
    schema.emplace(
        "Layout",
        object_schema(
            {}, {"width", "height", "min_width", "max_width", "min_height",
                 "max_height", "aspect", "shrink_text",
                 "min_text_scale", "padding", "gap", "wrap", "columns",
                 "row_span", "column_span", "grid_row", "grid_column",
                 "virtual_item_extent", "virtual_overscan", "clip",
                 "align_x", "align_y", "max_lines", "overflow",
                 "scroll_axis", "scroll_x", "scroll_y",
                 "scroll_x_channel", "scroll_y_channel"},
            {{"width", "SizeSpec"}, {"height", "SizeSpec"},
             {"min_width", "Length"}, {"max_width", "Length"},
             {"min_height", "Length"}, {"max_height", "Length"},
             {"aspect", "number"}, {"shrink_text", "boolean"},
             {"min_text_scale", "number"},
             {"padding", "Length or Insets"}, {"gap", "Length"},
             {"wrap", "boolean"},
             {"columns", "integer"}, {"row_span", "integer"},
             {"column_span", "integer"}, {"grid_row", "integer"},
             {"grid_column", "integer"}, {"virtual_item_extent", "Length"},
             {"virtual_overscan", "integer"}, {"clip", "boolean"},
             {"align_x", "Align"}, {"align_y", "Align"},
             {"max_lines", "integer"}, {"overflow", "Overflow"},
             {"scroll_axis", "ScrollAxis"},
             {"scroll_x", "number"}, {"scroll_y", "number"},
             {"scroll_x_channel", "string"},
             {"scroll_y_channel", "string"}}));
    schema.emplace("Style",
                   object_schema(
                       {},
                       {"text_role", "text_color", "text_align", "text_scale",
                        "fill", "border",
                        "border_width", "opacity", "scale", "radius",
                        "text_mix", "fill_mix", "border_mix",
                        "font_family", "custom_text_color", "custom_fill",
                        "custom_border", "opacity_channel", "scale_channel",
                        "text_style"},
                       {{"text_role", "string"},
                        {"text_color", "string"},
                        {"text_align", "Align"}, {"fill", "string"},
                        {"text_scale", "number"},
                        {"border", "string"},
                        {"border_width", "number"},
                        {"opacity", "number"}, {"scale", "number"},
                        {"radius", "number"},
                        {"text_mix", "ColorMix"},
                        {"fill_mix", "ColorMix"},
                        {"border_mix", "ColorMix"},
                        {"font_family", "FontFamily"},
                        {"custom_text_color", "string"},
                        {"custom_fill", "string"},
                        {"custom_border", "string"},
                        {"opacity_channel", "string"},
                        {"scale_channel", "string"},
                        {"text_style", "TextStyleOverride"}}));
    schema.emplace(
        "FontFamily",
        make_object(
            {{"description",
              Value("\"default\" (built-in family) or \"alternate\"")}}));
    schema.emplace(
        "ColorMix",
        object_schema(
            {"from", "to"}, {"amount", "amount_channel"},
            {{"from", "string"}, {"to", "string"},
             {"amount", "number"}, {"amount_channel", "string"}}));
    schema.emplace(
        "StateStyle",
        object_schema({}, {"hover", "pressed", "focused", "selected",
                           "disabled", "loading", "invalid"},
                      {{"hover", "Style"}, {"pressed", "Style"},
                       {"focused", "Style"}, {"selected", "Style"},
                       {"disabled", "Style"}, {"loading", "Style"},
                       {"invalid", "Style"}}));
    schema.emplace(
        "SizeSpec",
        object_schema({"mode"}, {"value", "weight"},
                      {{"mode", "SizeMode"}, {"value", "Length"},
                       {"weight", "number"}}));
    schema.emplace("Length",
                   make_object(
                       {{"description",
                         Value("number or {token: SpaceToken} or {px: number}")}}));
    schema.emplace("Insets",
                   make_object(
                       {{"description",
                         Value("Length, number, or {left,top,right,bottom}")}}));
    schema.emplace(
        "TextStyleOverride",
        object_schema({}, {"weight", "italic", "line_height", "letter_spacing",
                           "decoration_color", "decoration_thickness",
                           "underline", "strikethrough"},
                      {{"weight", "integer"}, {"italic", "boolean"},
                       {"line_height", "number"}, {"letter_spacing", "number"},
                       {"decoration_color", "string"},
                       {"decoration_thickness", "number"},
                       {"underline", "boolean"}, {"strikethrough", "boolean"}}));
    schema.emplace(
        "TextSpan",
        object_schema({"text"}, {"text_color", "text_role", "text_style"},
                      {{"text", "string"}, {"text_color", "string"},
                       {"text_role", "string"},
                       {"text_style", "TextStyleOverride"}}));
    return Value(std::move(schema));
}

inline Value result_schemas_value() {
    auto list = [](std::initializer_list<std::string_view> names) {
        Array array;
        for (std::string_view name : names) {
            array.push_back(Value(name));
        }
        return Value(std::move(array));
    };
    auto object_schema =
        [&](std::initializer_list<std::string_view> required,
            std::initializer_list<std::string_view> optional,
            std::initializer_list<
                std::pair<std::string_view, std::string_view>>
                fields) {
            Object entry;
            entry.emplace("required", list(required));
            entry.emplace("optional", list(optional));
            Object type_map;
            for (const auto &[field, type] : fields) {
                type_map.emplace(std::string(field), Value(type));
            }
            entry.emplace("fields", Value(std::move(type_map)));
            return Value(std::move(entry));
        };
    Object schema;
    schema.emplace(
        "Plan",
        object_schema({"revision", "root", "diagnostics"}, {},
                      {{"revision", "integer"}, {"root", "SolvedNode"},
                       {"diagnostics", "Diagnostic[]"}}));
    schema.emplace(
        "SolvedNode",
        object_schema(
            {"id", "kind", "box", "content", "clip", "scroll_x",
             "scroll_y", "scroll_extent_width", "scroll_extent_height",
             "source_index", "source_child_count", "style"},
            {"leaf", "image", "ui", "hit_transparent", "text", "text_content",
             "text_display", "text_display_spans", "text_spans",
             "layout_exempt", "children", "interaction"},
            {{"id", "string"}, {"kind", "Kind"}, {"leaf", "string"},
             {"image", "string"}, {"ui", "string"},
             {"hit_transparent", "boolean"},
             {"layout_exempt", "boolean"},
             {"text_spans", "SolvedTextSpan[]"},
             {"text_display_spans", "SolvedTextSpan[]"},
             {"box", "Box"}, {"content", "Box"}, {"clip", "boolean"},
             {"scroll_x", "number"}, {"scroll_y", "number"},
             {"scroll_extent_width", "number"},
             {"scroll_extent_height", "number"},
             {"source_index", "integer"}, {"source_child_count", "integer"},
             {"interaction", "NodeInteraction"},
             {"style", "ResolvedStyle"}, {"text", "TextBlock"},
             {"text_content", "string"}, {"text_display", "string"},
             {"children", "SolvedNode[]"}}));
    schema.emplace(
        "Box",
        object_schema({"x", "y", "width", "height"}, {},
                      {{"x", "number"}, {"y", "number"},
                       {"width", "number"}, {"height", "number"}}));
    schema.emplace(
        "TextBlock",
        object_schema(
            {"width", "height", "line_count", "wrap_width", "lines",
             "truncated"},
            {},
            {{"width", "number"}, {"height", "number"},
             {"line_count", "integer"}, {"wrap_width", "number"},
             {"lines", "TextLineBox[]"}, {"truncated", "boolean"}}));
    schema.emplace(
        "TextLineBox",
        object_schema(
            {"x", "y", "width", "height", "baseline", "begin_byte",
             "end_byte"},
            {},
            {{"x", "number"}, {"y", "number"}, {"width", "number"},
             {"height", "number"}, {"baseline", "number"},
             {"begin_byte", "integer"}, {"end_byte", "integer"}}));
    schema.emplace(
        "ResolvedStyle",
        object_schema(
            {"text_align", "border_width", "opacity", "scale", "radius"},
            {"text_role", "text_color", "font_family", "text", "fill", "border"},
            {{"text_role", "string"}, {"text_color", "string"},
             {"font_family", "FontFamily"},
             {"text", "TextStyle"}, {"fill", "Rgba"},
             {"text_align", "Align"},
             {"border", "Rgba"}, {"border_width", "number"},
             {"opacity", "number"}, {"scale", "number"},
             {"radius", "number"}}));
    schema.emplace(
        "TextStyle",
        object_schema(
            {"size", "color", "bold", "underline", "strikethrough",
             "overline", "alternate", "shadow"},
            {},
            {{"size", "number"}, {"color", "Rgba"},
             {"bold", "boolean"}, {"underline", "boolean"},
             {"strikethrough", "boolean"}, {"overline", "boolean"},
             {"alternate", "boolean"},
             {"shadow", "TextShadow"}}));
    schema.emplace(
        "TextShadow",
        object_schema(
            {"color", "offset_x", "offset_y", "blur"}, {},
            {{"color", "Rgba"}, {"offset_x", "number"},
             {"offset_y", "number"}, {"blur", "number"}}));
    schema.emplace(
        "SolvedTextSpan",
        object_schema({"text", "color"}, {"text_role", "style"},
                      {{"text", "string"}, {"color", "Rgba"},
                       {"text_role", "string"}, {"style", "TextStyle"}}));
    schema.emplace("Rgba",
                   make_object(
                       {{"description",
                         Value("array [r,g,b,a] of numbers in 0..1")}}));
    schema.emplace(
        "Diagnostic",
        object_schema(
            {"severity", "code", "node", "message", "required",
             "available"},
            {"suggestions"},
            {{"severity", "string"}, {"code", "string"},
             {"node", "string"}, {"message", "string"},
             {"required", "number"}, {"available", "number"},
             {"suggestions", "string[]"}}));
    schema.emplace(
        "Validation",
        object_schema({"ok", "diagnostics"}, {},
                      {{"ok", "boolean"},
                       {"diagnostics", "Diagnostic[]"}}));
    schema.emplace(
        "NodeInspection",
        object_schema({"revision", "node", "diagnostics"}, {},
                      {{"revision", "integer"},
                       {"node", "SolvedNode"},
                       {"diagnostics", "Diagnostic[]"}}));
    schema.emplace(
        "PlanDiff",
        object_schema(
            {"before_revision", "after_revision", "nodes",
             "added_diagnostics", "removed_diagnostics"},
            {},
            {{"before_revision", "integer"},
             {"after_revision", "integer"},
             {"nodes", "NodeDelta[]"},
             {"added_diagnostics", "Diagnostic[]"},
             {"removed_diagnostics", "Diagnostic[]"}}));
    schema.emplace(
        "NodeDelta",
        object_schema(
            {"id"},
            {"added", "removed", "kind_changed", "box_changed",
             "style_changed", "text_changed", "interaction_changed",
             "before_box", "after_box"},
            {{"id", "string"}, {"added", "boolean"},
             {"removed", "boolean"}, {"kind_changed", "boolean"},
             {"box_changed", "boolean"}, {"style_changed", "boolean"},
             {"text_changed", "boolean"},
             {"interaction_changed", "boolean"}, {"before_box", "Box"},
             {"after_box", "Box"}}));
    schema.emplace(
        "Measurement",
        object_schema(
            {"box", "scroll_x", "scroll_y", "scroll_extent_width",
             "scroll_extent_height", "diagnostics"},
            {"text", "text_display", "text_display_spans"},
            {{"box", "Box"}, {"text", "TextBlock"},
             {"text_display", "string"},
             {"text_display_spans", "SolvedTextSpan[]"},
             {"scroll_x", "number"},
             {"scroll_y", "number"},
             {"scroll_extent_width", "number"},
             {"scroll_extent_height", "number"},
             {"diagnostics", "Diagnostic[]"}}));
    schema.emplace(
        "HitResult",
        object_schema(
            {"hit", "node"},
            {"chain", "line", "begin_byte", "end_byte", "byte_offset"},
            {{"hit", "boolean"}, {"node", "string"},
             {"chain", "string[]"},
             {"line", "integer"}, {"begin_byte", "integer"},
             {"end_byte", "integer"}, {"byte_offset", "integer"}}));
    schema.emplace(
        "CaretGeometry",
        object_schema({"rect", "line"}, {},
                      {{"rect", "Box"}, {"line", "integer"}}));
    return Value(std::move(schema));
}

inline Value tool_envelopes_value(const Catalog &catalog) {
    auto list = [](std::initializer_list<std::string_view> names) {
        Array array;
        for (std::string_view name : names) {
            array.push_back(Value(name));
        }
        return Value(std::move(array));
    };
    auto type_map = [](std::initializer_list<
                       std::pair<std::string_view, std::string_view>>
                           entries) {
        Object object;
        for (const auto &[field, type] : entries) {
            object.emplace(std::string(field), Value(type));
        }
        return Value(std::move(object));
    };
    Object envelopes;
    envelopes.emplace(
        "success",
        make_object(
            {{"required", list({"ok", "result"})},
             {"optional", list({})},
             {"fields",
              type_map({{"ok", "boolean"}, {"result", "any"}})}}));
    envelopes.emplace(
        "error",
        make_object(
            {{"required", list({"ok", "error"})},
             {"optional", list({})},
             {"fields",
              type_map({{"ok", "boolean"}, {"error", "ToolError"}})}}));
    Array code_values;
    code_values.push_back(Value("missing_tool"));
    code_values.push_back(Value("unknown_tool"));
    for (const DiagnosticInfo &info : catalog.diagnostics) {
        code_values.push_back(Value(info.name));
    }
    Object tool_error;
    tool_error.emplace("required", list({"offset", "path", "message"}));
    tool_error.emplace("optional",
                       list({"code", "suggestions", "operation"}));
    tool_error.emplace(
        "fields",
        type_map({{"offset", "integer"}, {"path", "string"},
                  {"message", "string"}, {"code", "string"},
                  {"suggestions", "string[]"},
                  {"operation", "integer"}}));
    tool_error.emplace("code_values", Value(std::move(code_values)));
    envelopes.emplace("ToolError", Value(std::move(tool_error)));
    return Value(std::move(envelopes));
}

inline Value catalog_value(const Catalog &catalog,
                           const Tokens *tokens = nullptr) {
    auto names = [](const auto &infos) {
        Array array;
        for (const auto &info : infos) {
            array.push_back(Value(info.name));
        }
        return Value(std::move(array));
    };
    auto strings = [](std::span<const std::string_view> values) {
        Array array;
        for (std::string_view value : values) {
            array.push_back(Value(value));
        }
        return Value(std::move(array));
    };
    Array diagnostics;
    for (const DiagnosticInfo &info : catalog.diagnostics) {
        Object diagnostic;
        diagnostic.emplace("code", Value(info.name));
        diagnostic.emplace(
            "default_severity",
            Value(severity_name(info.default_severity)));
        const auto suggestions =
            libliui::xun::detail::diagnostic_suggestions(info.code);
        if (!suggestions.empty()) {
            Array suggestion_values;
            for (const std::string &suggestion : suggestions) {
                suggestion_values.push_back(Value(suggestion));
            }
            diagnostic.emplace("suggestions",
                               Value(std::move(suggestion_values)));
        }
        diagnostics.push_back(Value(std::move(diagnostic)));
    }
    Array features;
    for (std::string_view feature : catalog.features) {
        features.push_back(Value(feature));
    }
    Array limitations;
    for (std::string_view limitation : catalog.limitations) {
        limitations.push_back(Value(limitation));
    }
    Object object{
        {"schema_version", Value(catalog.schema_version)},
         {"solver_version", Value(catalog.solver_version)},
         {"kinds", names(catalog.kinds)},
         {"roles", names(catalog.roles)},
         {"size_modes", names(catalog.size_modes)},
         {"alignments", names(catalog.alignments)},
         {"overflows", names(catalog.overflows)},
         {"scroll_axes", names(catalog.scroll_axes)},
         {"states", names(catalog.states)},
         {"colors", strings(catalog.colors)},
         {"text_roles", strings(catalog.text_roles)},
         {"space_tokens", strings(catalog.space_tokens)},
         {"diagnostics", Value(std::move(diagnostics))},
         {"features", Value(std::move(features))},
         {"limitations", Value(std::move(limitations))},
         {"tools", tool_catalog_value()},
         {"patch_ops", patch_ops_value()},
         {"patch_op_schema", patch_op_schema_value()},
         {"scene_schema", scene_schema_value()},
         {"result_schemas", result_schemas_value()},
         {"tool_envelopes", tool_envelopes_value(catalog)}};
    if (tokens != nullptr) {
        object.emplace(
            "space_values",
            make_object({
                {"none", Value(0.0)},
                {"xs", Value(tokens->space_xs)},
                {"sm", Value(tokens->space_sm)},
                {"md", Value(tokens->space_md)},
                {"lg", Value(tokens->space_lg)},
                {"xl", Value(tokens->space_xl)},
            }));
    }
    return Value(std::move(object));
}

inline Value inspection_value(const NodeInspection &inspection) {
    return make_object(
        {{"revision", Value(static_cast<double>(inspection.revision))},
         {"node", solved_node_value(inspection.node)},
         {"diagnostics", diagnostics_value(inspection.diagnostics)}});
}

inline Value node_delta_value(const NodeDelta &delta) {
    Object object;
    object.emplace("id", Value(delta.id));
    if (delta.added) {
        object.emplace("added", Value(true));
    }
    if (delta.removed) {
        object.emplace("removed", Value(true));
    }
    if (delta.kind_changed) {
        object.emplace("kind_changed", Value(true));
    }
    if (delta.box_changed) {
        object.emplace("box_changed", Value(true));
    }
    if (delta.style_changed) {
        object.emplace("style_changed", Value(true));
    }
    if (delta.text_changed) {
        object.emplace("text_changed", Value(true));
    }
    if (delta.interaction_changed) {
        object.emplace("interaction_changed", Value(true));
    }
    if (delta.before_box) {
        object.emplace("before_box", box_value(*delta.before_box));
    }
    if (delta.after_box) {
        object.emplace("after_box", box_value(*delta.after_box));
    }
    return Value(std::move(object));
}

inline Value plan_diff_value(const PlanDiff &diff) {
    Array nodes;
    nodes.reserve(diff.nodes.size());
    for (const NodeDelta &delta : diff.nodes) {
        nodes.push_back(node_delta_value(delta));
    }
    return make_object(
        {{"before_revision", Value(static_cast<double>(diff.before_revision))},
         {"after_revision", Value(static_cast<double>(diff.after_revision))},
         {"nodes", Value(std::move(nodes))},
         {"added_diagnostics", diagnostics_value(diff.added_diagnostics)},
         {"removed_diagnostics", diagnostics_value(diff.removed_diagnostics)}});
}

inline bool parse_patch_ops(const Value &value, std::string_view path,
                            std::vector<PatchOp> &out, Error &error) {
    const Array *array = nullptr;
    if (!as_array(value, path, array, error)) {
        return false;
    }
    for (std::size_t index = 0; index < array->size(); ++index) {
        const std::string item_path =
            std::string(path) + "." + std::to_string(index);
        const Object *object = nullptr;
        if (!as_object((*array)[index], item_path, object, error)) {
            return false;
        }
        const Value *op_value = member(*object, "op");
        if (op_value == nullptr) {
            return fail(error, item_path, "patch operation needs op");
        }
        std::string op;
        if (!as_string(*op_value, field_path(item_path, "op"), op, error)) {
            return false;
        }
        auto require_string = [&](std::string_view key,
                                  std::string &out) -> bool {
            const Value *field = member(*object, key);
            if (field == nullptr) {
                return fail(error, field_path(item_path, key),
                            "missing required field");
            }
            return as_string(*field, field_path(item_path, key), out,
                             error);
        };
        if (op == "set_text") {
            if (!reject_unknown(*object, {"op", "id", "text"}, item_path,
                                error)) {
                return false;
            }
            std::string id;
            std::string text;
            if (!require_string("id", id) ||
                !require_string("text", text)) {
                return false;
            }
            out.emplace_back(SetText{std::move(id), std::move(text)});
        } else if (op == "set_role") {
            if (!reject_unknown(*object, {"op", "id", "role"}, item_path,
                                error)) {
                return false;
            }
            std::string id;
            std::string role_text;
            if (!require_string("id", id) ||
                !require_string("role", role_text)) {
                return false;
            }
            Role role = Role::plain;
            if (!role_from_name(role_text, role)) {
                return fail(error, field_path(item_path, "role"),
                            "unknown role");
            }
            out.emplace_back(SetRole{std::move(id), role});
        } else if (op == "set_role_name") {
            if (!reject_unknown(*object, {"op", "id", "role_name"},
                                item_path, error)) {
                return false;
            }
            std::string id;
            std::string role_name;
            if (!require_string("id", id) ||
                !require_string("role_name", role_name)) {
                return false;
            }
            out.emplace_back(
                SetRoleName{std::move(id), std::move(role_name)});
        } else if (op == "set_size") {
            if (!reject_unknown(*object, {"op", "id", "width", "height"},
                                item_path, error)) {
                return false;
            }
            std::string id;
            if (!require_string("id", id)) {
                return false;
            }
            const Value *width_value = member(*object, "width");
            const Value *height_value = member(*object, "height");
            if (width_value == nullptr || height_value == nullptr) {
                return fail(error, item_path,
                            "set_size needs width and height");
            }
            SizeSpec width;
            SizeSpec height;
            if (!parse_size_spec(*width_value,
                                 field_path(item_path, "width"), width,
                                 error) ||
                !parse_size_spec(*height_value,
                                 field_path(item_path, "height"), height,
                                 error)) {
                return false;
            }
            out.emplace_back(SetSize{std::move(id), width, height});
        } else if (op == "set_padding") {
            if (!reject_unknown(*object, {"op", "id", "padding"},
                                item_path, error)) {
                return false;
            }
            std::string id;
            Insets padding;
            const Value *padding_value = member(*object, "padding");
            if (!require_string("id", id) || padding_value == nullptr) {
                return fail(error, item_path,
                            "set_padding needs padding");
            }
            if (!parse_padding(*padding_value,
                               field_path(item_path, "padding"), padding,
                               error)) {
                return false;
            }
            out.emplace_back(SetPadding{std::move(id), padding});
        } else if (op == "set_gap") {
            if (!reject_unknown(*object, {"op", "id", "gap"}, item_path,
                                error)) {
                return false;
            }
            std::string id;
            Length gap;
            const Value *gap_value = member(*object, "gap");
            if (!require_string("id", id) || gap_value == nullptr) {
                return fail(error, item_path, "set_gap needs gap");
            }
            if (!parse_length(*gap_value,
                              field_path(item_path, "gap"), gap, error)) {
                return false;
            }
            out.emplace_back(SetGap{std::move(id), gap});
        } else if (op == "set_style") {
            if (!reject_unknown(*object, {"op", "id", "style"}, item_path,
                                error)) {
                return false;
            }
            std::string id;
            Style style;
            const Value *style_value = member(*object, "style");
            if (!require_string("id", id) || style_value == nullptr) {
                return fail(error, item_path, "set_style needs style");
            }
            if (!parse_style(*style_value,
                             field_path(item_path, "style"), style, error)) {
                return false;
            }
            out.emplace_back(SetStyle{std::move(id), style});
        } else if (op == "set_layout") {
            if (!reject_unknown(*object, {"op", "id", "layout"}, item_path,
                                error)) {
                return false;
            }
            std::string id;
            Layout layout;
            const Value *layout_value = member(*object, "layout");
            if (!require_string("id", id) || layout_value == nullptr) {
                return fail(error, item_path, "set_layout needs layout");
            }
            if (!parse_layout(*layout_value,
                              field_path(item_path, "layout"), layout,
                              error)) {
                return false;
            }
            out.emplace_back(SetLayout{std::move(id), layout});
        } else if (op == "set_interaction") {
            if (!reject_unknown(*object, {"op", "id", "interaction"},
                                item_path, error)) {
                return false;
            }
            std::string id;
            const Value *interaction = member(*object, "interaction");
            if (!require_string("id", id) || interaction == nullptr) {
                fail(error, item_path, "set_interaction needs interaction or null");
                error.suggestions = {
                    "provide a stable id and an interaction object, or null to clear it"};
                return false;
            }
            std::optional<InteractionBinding> binding;
            if (!std::holds_alternative<std::nullptr_t>(interaction->data)) {
                InteractionBinding parsed;
                if (!parse_interaction_binding(
                        *interaction, field_path(item_path, "interaction"),
                        parsed, error)) {
                    if (error.suggestions.empty()) {
                        error.suggestions = {
                            "use kind, event, item_count and step from NodeInteraction"};
                    }
                    return false;
                }
                binding = std::move(parsed);
            }
            out.emplace_back(SetInteraction{std::move(id), std::move(binding)});
        } else if (op == "set_state_style") {
            if (!reject_unknown(*object, {"op", "id", "state_style"},
                                item_path, error)) {
                return false;
            }
            std::string id;
            StateStyle state_style;
            const Value *styles_value = member(*object, "state_style");
            if (!require_string("id", id) || styles_value == nullptr) {
                return fail(error, item_path,
                            "set_state_style needs state_style");
            }
            if (!parse_state_style(*styles_value,
                                   field_path(item_path, "state_style"),
                                   state_style, error)) {
                return false;
            }
            out.emplace_back(
                SetStateStyle{std::move(id), state_style});
        } else if (op == "set_leaf") {
            if (!reject_unknown(*object, {"op", "id", "leaf"}, item_path,
                                error)) {
                return false;
            }
            std::string id;
            std::string leaf;
            if (!require_string("id", id) || !require_string("leaf", leaf)) {
                return false;
            }
            out.emplace_back(SetLeaf{std::move(id), std::move(leaf)});
        } else if (op == "set_roles") {
            if (!reject_unknown(*object, {"op", "roles"}, item_path,
                                error)) {
                return false;
            }
            const Value *roles_value = member(*object, "roles");
            if (roles_value == nullptr) {
                return fail(error, item_path, "set_roles needs roles");
            }
            const Array *roles_array = nullptr;
            if (!as_array(*roles_value, field_path(item_path, "roles"),
                          roles_array, error)) {
                return false;
            }
            std::vector<RoleRecipe> roles;
            for (std::size_t index = 0; index < roles_array->size();
                 ++index) {
                RoleRecipe recipe;
                if (!parse_role_recipe(
                        (*roles_array)[index],
                        field_path(item_path, "roles") + "." +
                            std::to_string(index),
                        recipe, error)) {
                    return false;
                }
                roles.push_back(std::move(recipe));
            }
            out.emplace_back(SetRoles{std::move(roles)});
        } else if (op == "set_state") {
            if (!reject_unknown(*object, {"op", "id", "state"}, item_path,
                                error)) {
                return false;
            }
            std::string id;
            std::string state_text;
            if (!require_string("id", id) ||
                !require_string("state", state_text)) {
                return false;
            }
            State state = State::none;
            if (!state_from_name(state_text, state)) {
                return fail(error, field_path(item_path, "state"),
                            "unknown state");
            }
            out.emplace_back(SetState{std::move(id), state});
        } else if (op == "insert_child") {
            if (!reject_unknown(
                    *object, {"op", "parent", "index", "node"}, item_path,
                    error)) {
                return false;
            }
            std::string parent;
            if (!require_string("parent", parent)) {
                return false;
            }
            double number = 0.0;
            const Value *index_value = member(*object, "index");
            const Value *node_value = member(*object, "node");
            if (index_value == nullptr || node_value == nullptr) {
                return fail(error, item_path,
                            "insert_child needs index and node");
            }
            if (!as_number(*index_value,
                           field_path(item_path, "index"), number, error)) {
                return false;
            }
            if (!std::isfinite(number) || number < 0.0 ||
                std::floor(number) != number ||
                number > static_cast<double>(
                             std::numeric_limits<std::size_t>::max())) {
                return fail(error, field_path(item_path, "index"),
                            "index must be a non-negative integer");
            }
            Node node;
            const std::string node_path = field_path(item_path, "node");
            if (!parse_node(*node_value, node_path, node,
                            error)) {
                return false;
            }
            out.emplace_back(InsertChild{
                std::move(parent),
                static_cast<std::size_t>(number),
                std::move(node),
            });
        } else if (op == "remove_node") {
            if (!reject_unknown(*object, {"op", "id"}, item_path,
                                error)) {
                return false;
            }
            std::string id;
            if (!require_string("id", id)) {
                return false;
            }
            out.emplace_back(RemoveNode{std::move(id)});
        } else {
            return fail(error, field_path(item_path, "op"),
                        "unknown patch operation");
        }
    }
    return true;
}

inline bool parse_viewport(const Value &value, std::string_view path,
                           Viewport &out, Error &error) {
    const Object *object = nullptr;
    if (!as_object(value, path, object, error)) {
        return false;
    }
    if (!reject_unknown(*object, {"width", "height"}, path, error)) {
        return false;
    }
    const Value *width = member(*object, "width");
    const Value *height = member(*object, "height");
    if (width == nullptr || height == nullptr) {
        return fail(error, std::string(path),
                    "viewport needs width and height");
    }
    double width_number = 0.0;
    double height_number = 0.0;
    if (!as_number(*width, field_path(path, "width"), width_number, error) ||
        !as_number(*height, field_path(path, "height"), height_number,
                   error)) {
        return false;
    }
    if (!std::isfinite(width_number) || !std::isfinite(height_number) ||
        width_number <= 0.0 || height_number <= 0.0) {
        return fail(error, std::string(path),
                    "viewport dimensions must be finite and positive");
    }
    out.width = static_cast<float>(width_number);
    out.height = static_cast<float>(height_number);
    return true;
}

inline bool parse_optional_revision(const Object &object,
                                    std::string_view path,
                                    std::optional<std::uint64_t> &out,
                                    Error &error) {
    const Value *field = member(object, "expected_revision");
    if (field == nullptr) {
        return true;
    }
    double number = 0.0;
    if (!as_number(*field, field_path(path, "expected_revision"), number,
                   error)) {
        return false;
    }
    if (!std::isfinite(number) || number < 0.0 ||
        std::floor(number) != number ||
        number > static_cast<double>(
                     std::numeric_limits<std::uint64_t>::max())) {
        return fail(error, field_path(path, "expected_revision"),
                    "expected_revision must be a non-negative integer");
    }
    out = static_cast<std::uint64_t>(number);
    return true;
}

inline Value measurement_value(const Measurement &measurement) {
    Object object;
    object.emplace("box", box_value(measurement.box));
    if (measurement.text) {
        object.emplace("text", text_block_value(*measurement.text));
    }
    if (!measurement.text_display.empty()) {
        object.emplace("text_display", Value(measurement.text_display));
    }
    if (!measurement.text_display_spans.empty()) {
        Array spans;
        spans.reserve(measurement.text_display_spans.size());
        for (const SolvedTextSpan &span : measurement.text_display_spans) {
            Object span_object;
            span_object.emplace("text", Value(span.text));
            span_object.emplace("color", rgba_value(span.color));
            if (span.text_role) {
                span_object.emplace("text_role",
                                    Value(text_role_name(*span.text_role)));
            }
            span_object.emplace("style", text_style_value(span.style));
            spans.push_back(Value(std::move(span_object)));
        }
        object.emplace("text_display_spans", Value(std::move(spans)));
    }
    object.emplace("scroll_x", Value(measurement.scroll_x));
    object.emplace("scroll_y", Value(measurement.scroll_y));
    object.emplace("scroll_extent_width",
                   Value(measurement.scroll_extent_width));
    object.emplace("scroll_extent_height",
                   Value(measurement.scroll_extent_height));
    object.emplace("diagnostics",
                   diagnostics_value(measurement.diagnostics));
    return Value(std::move(object));
}

inline Value string_list_value(const std::vector<std::string> &values) {
    Array array;
    array.reserve(values.size());
    for (const std::string &value : values) array.push_back(Value(value));
    return Value(std::move(array));
}

inline Value why_value(const WhyReport &report) {
    return make_object({
        {"inspection", inspection_value(report.inspection)},
        {"chain", string_list_value(report.chain)},
        {"clipped_by", string_list_value(report.clipped_by)},
        {"overlaps", string_list_value(report.overlaps)},
        {"diagnostics", diagnostics_value(report.diagnostics)},
    });
}

inline Value where_value(const WhereReport &report) {
    Array matches;
    matches.reserve(report.matches.size());
    for (const WhereMatch &match : report.matches) {
        matches.push_back(make_object({
            {"id", Value(match.id)},
            {"box", box_value(match.box)},
            {"visible_box", box_value(match.visible_box)},
            {"chain", string_list_value(match.chain)},
            {"clipped_by", string_list_value(match.clipped_by)},
            {"depth", Value(static_cast<double>(match.depth))},
        }));
    }
    return make_object({{"rect", box_value(report.rect)},
                        {"matches", Value(std::move(matches))}});
}

inline Value hit_value(const HitResult &hit) {
    Object object;
    object.emplace("hit", Value(hit.hit));
    object.emplace("node", Value(hit.node));
    if (!hit.chain.empty()) {
        Array chain;
        chain.reserve(hit.chain.size());
        for (const std::string &id : hit.chain) {
            chain.push_back(Value(id));
        }
        object.emplace("chain", Value(std::move(chain)));
    }
    if (hit.line) {
        object.emplace("line", Value(static_cast<double>(*hit.line)));
        object.emplace("begin_byte",
                       Value(static_cast<double>(hit.begin_byte)));
        object.emplace("end_byte",
                       Value(static_cast<double>(hit.end_byte)));
    }
    if (hit.byte_offset) {
        object.emplace("byte_offset",
                       Value(static_cast<double>(*hit.byte_offset)));
    }
    return Value(std::move(object));
}

inline Value caret_value(const CaretGeometry &caret) {
    return make_object(
        {{"rect", box_value(caret.rect)},
         {"line", Value(static_cast<double>(caret.line))}});
}

inline Value selection_value(const std::vector<Box> &rects) {
    Array array;
    array.reserve(rects.size());
    for (const Box &rect : rects) {
        array.push_back(box_value(rect));
    }
    return Value(std::move(array));
}

inline std::expected<Value, Error>
execute_tool(const Engine &engine, const ui::Theme &theme,
             const Value &request_value) {
    Error error;
    const Object *request = nullptr;
    if (!as_object(request_value, "request", request, error)) {
        return std::unexpected(error);
    }
    const Value *tool_value = member(*request, "tool");
    if (tool_value == nullptr) {
        Error failure{0, "request.tool", "request needs tool"};
        failure.code = "missing_tool";
        failure.suggestions = {"call xun.catalog to list supported tools"};
        return std::unexpected(std::move(failure));
    }
    std::string tool;
    if (!as_string(*tool_value, "request.tool", tool, error)) {
        return std::unexpected(error);
    }
    if (tool == "xun.catalog") {
        if (!reject_unknown(*request, {"tool"}, "request", error)) {
            return std::unexpected(error);
        }
        return catalog_value(catalog(), &engine.tokens());
    }
    if (tool == "xun.measure") {
        if (!reject_unknown(*request, {"tool", "node", "viewport"},
                            "request", error)) {
            return std::unexpected(error);
        }
        const Value *node_value = member(*request, "node");
        const Value *viewport_value = member(*request, "viewport");
        if (node_value == nullptr || viewport_value == nullptr) {
            return std::unexpected(
                Error{0, "request", "measure needs node and viewport"});
        }
        Node node;
        Viewport viewport;
        if (!parse_node(*node_value, "request.node", node, error) ||
            !parse_viewport(*viewport_value, "request.viewport", viewport,
                            error)) {
            return std::unexpected(error);
        }
        const auto measurement = engine.measure(theme, node, viewport);
        if (!measurement) {
            return std::unexpected(Error{
                0, "engine", std::string(measurement.error().message)});
        }
        return measurement_value(*measurement);
    }
    if (tool == "xun.hit") {
        if (!reject_unknown(
                *request, {"tool", "scene", "viewport", "x", "y"},
                "request", error)) {
            return std::unexpected(error);
        }
        const Value *scene_field = member(*request, "scene");
        const Value *viewport_value = member(*request, "viewport");
        const Value *x_value = member(*request, "x");
        const Value *y_value = member(*request, "y");
        if (scene_field == nullptr || viewport_value == nullptr ||
            x_value == nullptr || y_value == nullptr) {
            return std::unexpected(
                Error{0, "request", "hit needs scene, viewport, x and y"});
        }
        Scene scene;
        Viewport viewport;
        double x = 0.0;
        double y = 0.0;
        if (!parse_scene(*scene_field, scene, error) ||
            !parse_viewport(*viewport_value, "request.viewport", viewport,
                            error) ||
            !as_number(*x_value, "request.x", x, error) ||
            !as_number(*y_value, "request.y", y, error)) {
            return std::unexpected(error);
        }
        if (!std::isfinite(x) || !std::isfinite(y)) {
            return std::unexpected(
                Error{0, "request", "hit coordinates must be finite"});
        }
        const auto plan = engine.solve(theme, scene, viewport);
        if (!plan) {
            return std::unexpected(Error{
                0, "engine", std::string(plan.error().message)});
        }
        return hit_value(engine.hit_test(
            *plan, static_cast<float>(x), static_cast<float>(y)));
    }
    if (tool == "xun.caret") {
        if (!reject_unknown(
                *request,
                {"tool", "scene", "viewport", "id", "byte_offset",
                 "affinity"},
                "request", error)) {
            return std::unexpected(error);
        }
        const Value *scene_field = member(*request, "scene");
        const Value *viewport_value = member(*request, "viewport");
        const Value *id_value = member(*request, "id");
        const Value *offset_value = member(*request, "byte_offset");
        if (scene_field == nullptr || viewport_value == nullptr ||
            id_value == nullptr || offset_value == nullptr) {
            return std::unexpected(
                Error{0, "request",
                      "caret needs scene, viewport, id and byte_offset"});
        }
        Scene scene;
        Viewport viewport;
        std::string id;
        double offset = 0.0;
        if (!parse_scene(*scene_field, scene, error) ||
            !parse_viewport(*viewport_value, "request.viewport", viewport,
                            error) ||
            !as_string(*id_value, "request.id", id, error) ||
            !as_number(*offset_value, "request.byte_offset", offset,
                       error)) {
            return std::unexpected(error);
        }
        if (!std::isfinite(offset) || offset < 0.0 ||
            std::floor(offset) != offset ||
            offset > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                Error{0, "request", "byte_offset must be a non-negative integer"});
        }
        bool affinity_next = true;
        if (const Value *affinity = member(*request, "affinity")) {
            std::string name;
            if (!as_string(*affinity, "request.affinity", name, error)) {
                return std::unexpected(error);
            }
            if (name == "previous") {
                affinity_next = false;
            } else if (name != "next") {
                return std::unexpected(
                    Error{0, "request", "affinity must be next or previous"});
            }
        }
        const auto plan = engine.solve(theme, scene, viewport);
        if (!plan) {
            return std::unexpected(Error{
                0, "engine", std::string(plan.error().message)});
        }
        const auto caret = engine.text_caret(
            *plan, id, static_cast<std::uint32_t>(offset), affinity_next);
        return make_object(
            {{"caret", caret ? caret_value(*caret) : Value(nullptr)}});
    }
    if (tool == "xun.selection") {
        if (!reject_unknown(
                *request,
                {"tool", "scene", "viewport", "id", "start_byte",
                 "end_byte"},
                "request", error)) {
            return std::unexpected(error);
        }
        const Value *scene_field = member(*request, "scene");
        const Value *viewport_value = member(*request, "viewport");
        const Value *id_value = member(*request, "id");
        const Value *start_value = member(*request, "start_byte");
        const Value *end_value = member(*request, "end_byte");
        if (scene_field == nullptr || viewport_value == nullptr ||
            id_value == nullptr || start_value == nullptr ||
            end_value == nullptr) {
            return std::unexpected(
                Error{0, "request",
                      "selection needs scene, viewport, id, start_byte and end_byte"});
        }
        Scene scene;
        Viewport viewport;
        std::string id;
        double start = 0.0;
        double end = 0.0;
        if (!parse_scene(*scene_field, scene, error) ||
            !parse_viewport(*viewport_value, "request.viewport", viewport,
                            error) ||
            !as_string(*id_value, "request.id", id, error) ||
            !as_number(*start_value, "request.start_byte", start, error) ||
            !as_number(*end_value, "request.end_byte", end, error)) {
            return std::unexpected(error);
        }
        if (!std::isfinite(start) || start < 0.0 ||
            std::floor(start) != start || !std::isfinite(end) ||
            end < 0.0 || std::floor(end) != end ||
            start > std::numeric_limits<std::uint32_t>::max() ||
            end > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                Error{0, "request",
                      "selection byte offsets must be non-negative integers"});
        }
        const auto plan = engine.solve(theme, scene, viewport);
        if (!plan) {
            return std::unexpected(Error{
                0, "engine", std::string(plan.error().message)});
        }
        const auto rects = engine.text_selection(
            *plan, id, static_cast<std::uint32_t>(start),
            static_cast<std::uint32_t>(end));
        return make_object(
            {{"rects", rects ? selection_value(*rects) : Value(nullptr)}});
    }
    if (tool == "xun.why" || tool == "xun.where") {
        const auto allowed = tool == "xun.why"
            ? std::initializer_list<std::string_view>{
                  "tool", "scene", "viewport", "id"}
            : std::initializer_list<std::string_view>{
                  "tool", "scene", "viewport", "x", "y", "width", "height"};
        if (!reject_unknown(*request, allowed, "request", error)) {
            return std::unexpected(error);
        }
        const Value *scene_field = member(*request, "scene");
        const Value *viewport_value = member(*request, "viewport");
        if (scene_field == nullptr || viewport_value == nullptr) {
            return std::unexpected(
                Error{0, "request", "request needs scene and viewport"});
        }
        Scene scene;
        Viewport viewport;
        if (!parse_scene(*scene_field, scene, error) ||
            !parse_viewport(*viewport_value, "request.viewport", viewport,
                            error)) {
            return std::unexpected(error);
        }
        const auto plan = engine.solve(theme, scene, viewport);
        if (!plan) {
            return std::unexpected(Error{
                0, "engine", std::string(plan.error().message)});
        }
        if (tool == "xun.why") {
            const Value *id_value = member(*request, "id");
            std::string id;
            if (id_value == nullptr ||
                !as_string(*id_value, "request.id", id, error)) {
                return std::unexpected(error);
            }
            const auto report = libliui::xun::why(*plan, id);
            if (!report) {
                Error failure{0, "request.id", "node id not found"};
                failure.code = "node_not_found";
                return std::unexpected(std::move(failure));
            }
            return why_value(*report);
        }
        const char *names[] = {"x", "y", "width", "height"};
        double values[4] = {};
        for (std::size_t index = 0; index < 4; ++index) {
            const Value *field = member(*request, names[index]);
            const std::string path = std::string("request.") + names[index];
            if (field == nullptr ||
                !as_number(*field, path, values[index], error)) {
                return std::unexpected(error);
            }
            if (!std::isfinite(values[index]) ||
                (index >= 2 && values[index] < 0.0)) {
                return std::unexpected(
                    Error{0, path, "where geometry must be finite and non-negative"});
            }
        }
        return where_value(libliui::xun::where(
            *plan, Box{static_cast<float>(values[0]),
                       static_cast<float>(values[1]),
                       static_cast<float>(values[2]),
                       static_cast<float>(values[3])}));
    }
    if (tool == "xun.solve" || tool == "xun.inspect" ||
        tool == "xun.validate") {
        std::initializer_list<std::string_view> allowed =
            tool == "xun.solve"
                ? std::initializer_list<std::string_view>{"tool", "scene",
                                                          "viewport"}
                : tool == "xun.inspect"
                      ? std::initializer_list<std::string_view>{
                            "tool", "scene", "viewport", "id"}
                      : std::initializer_list<std::string_view>{
                            "tool", "scene", "viewport", "min_contrast"};
        if (!reject_unknown(*request, allowed, "request", error)) {
            return std::unexpected(error);
        }
        const Value *scene_field = member(*request, "scene");
        const Value *viewport_value = member(*request, "viewport");
        if (scene_field == nullptr || viewport_value == nullptr) {
            return std::unexpected(
                Error{0, "request", "request needs scene and viewport"});
        }
        Scene scene;
        Viewport viewport;
        if (!parse_scene(*scene_field, scene, error) ||
            !parse_viewport(*viewport_value, "request.viewport", viewport,
                            error)) {
            return std::unexpected(error);
        }
        const auto plan = engine.solve(theme, scene, viewport);
        if (!plan) {
            return std::unexpected(Error{
                0, "engine", std::string(plan.error().message)});
        }
        if (tool == "xun.solve") {
            return plan_value(*plan);
        }
        if (tool == "xun.inspect") {
            const Value *id_value = member(*request, "id");
            if (id_value == nullptr) {
                return std::unexpected(
                    Error{0, "request.id", "inspect needs id"});
            }
            std::string id;
            if (!as_string(*id_value, "request.id", id, error)) {
                return std::unexpected(error);
            }
            const auto inspection = inspect(*plan, id);
            if (!inspection) {
                Error failure{0, "request.id", "node id not found"};
                failure.code = "node_not_found";
                failure.suggestions =
                    libliui::xun::detail::diagnostic_suggestions(
                        DiagnosticCode::node_not_found);
                return std::unexpected(std::move(failure));
            }
            return inspection_value(*inspection);
        }
        double min_contrast = 4.5;
        if (const Value *field = member(*request, "min_contrast")) {
            if (!as_number(*field, "request.min_contrast", min_contrast,
                           error)) {
                return std::unexpected(error);
            }
        }
        if (!std::isfinite(min_contrast) || min_contrast < 0.0) {
            return std::unexpected(
                Error{0, "request.min_contrast",
                      "min_contrast must be finite and non-negative"});
        }
        return validation_value(
            validate(*plan, static_cast<float>(min_contrast)));
    }
    if (tool == "xun.patch") {
        if (!reject_unknown(*request,
                            {"tool", "scene", "expected_revision", "ops"},
                            "request", error)) {
            return std::unexpected(error);
        }
        const Value *scene_field = member(*request, "scene");
        const Value *ops_value = member(*request, "ops");
        if (scene_field == nullptr || ops_value == nullptr) {
            return std::unexpected(
                Error{0, "request", "patch needs scene and ops"});
        }
        Scene scene;
        if (!parse_scene(*scene_field, scene, error)) {
            return std::unexpected(error);
        }
        std::vector<PatchOp> operations;
        if (!parse_patch_ops(*ops_value, "request.ops", operations,
                             error)) {
            return std::unexpected(error);
        }
        std::optional<std::uint64_t> expected_revision;
        if (!parse_optional_revision(*request, "request",
                                     expected_revision, error)) {
            return std::unexpected(error);
        }
        const auto patched = patch(scene, operations, expected_revision);
        if (!patched) {
            Error failure;
            failure.offset = 0;
            failure.path = patched.error().node.empty()
                               ? "patch"
                               : "patch." + patched.error().node;
            failure.operation = patched.error().operation_index;
            if (failure.operation) {
                failure.path = "patch.ops[" +
                               std::to_string(*failure.operation) + "]" +
                               (patched.error().node.empty()
                                    ? std::string{}
                                    : "." + patched.error().node);
            }
            failure.message = patched.error().message;
            failure.code =
                std::string(diagnostic_name(patched.error().code));
            failure.suggestions = patched.error().suggestions;
            return std::unexpected(std::move(failure));
        }
        return scene_value(*patched);
    }
    if (tool == "xun.diff") {
        if (!reject_unknown(
                *request, {"tool", "before", "after", "viewport"},
                "request", error)) {
            return std::unexpected(error);
        }
        const Value *before_value = member(*request, "before");
        const Value *after_value = member(*request, "after");
        const Value *viewport_value = member(*request, "viewport");
        if (before_value == nullptr || after_value == nullptr ||
            viewport_value == nullptr) {
            return std::unexpected(
                Error{0, "request",
                      "diff needs before, after and viewport"});
        }
        Scene before_scene;
        Scene after_scene;
        Viewport viewport;
        if (!parse_scene(*before_value, before_scene, error) ||
            !parse_scene(*after_value, after_scene, error) ||
            !parse_viewport(*viewport_value, "request.viewport", viewport,
                            error)) {
            return std::unexpected(error);
        }
        const auto before_plan =
            engine.solve(theme, before_scene, viewport);
        const auto after_plan = engine.solve(theme, after_scene, viewport);
        if (!before_plan) {
            return std::unexpected(Error{
                0, "request.before",
                std::string(before_plan.error().message)});
        }
        if (!after_plan) {
            return std::unexpected(Error{
                0, "request.after",
                std::string(after_plan.error().message)});
        }
        return plan_diff_value(diff(*before_plan, *after_plan));
    }
    Error failure{0, "request.tool", "unknown tool"};
    failure.code = "unknown_tool";
    failure.suggestions = {"call xun.catalog to list supported tools"};
    return std::unexpected(std::move(failure));
}

inline Value error_response(const Error &error) {
    Object object;
    object.emplace("offset", Value(static_cast<double>(error.offset)));
    object.emplace("path", Value(error.path));
    object.emplace("message", Value(error.message));
    if (!error.code.empty()) {
        object.emplace("code", Value(error.code));
    }
    if (!error.suggestions.empty()) {
        Array suggestions;
        for (const std::string &suggestion : error.suggestions) {
            suggestions.push_back(Value(suggestion));
        }
        object.emplace("suggestions", Value(std::move(suggestions)));
    }
    if (error.operation) {
        object.emplace("operation",
                       Value(static_cast<double>(*error.operation)));
    }
    return make_object(
        {{"ok", Value(false)}, {"error", Value(std::move(object))}});
}

inline Value ok_response(const Value &result) {
    return make_object({{"ok", Value(true)}, {"result", result}});
}

} // namespace detail

[[nodiscard]] inline std::expected<Scene, Error>
scene_from_json(std::string_view text) {
    detail::Parser parser(text);
    auto parsed = parser.parse();
    if (!parsed) {
        return std::unexpected(parsed.error());
    }
    Scene scene;
    Error error;
    if (!detail::parse_scene(*parsed, scene, error)) {
        return std::unexpected(error);
    }
    return scene;
}

inline std::string scene_to_json(const Scene &scene) {
    std::string output;
    detail::write_value(detail::scene_value(scene), output);
    return output;
}

inline std::string catalog_to_json(const Catalog &catalog,
                                   const Tokens *tokens = nullptr) {
    std::string output;
    detail::write_value(detail::catalog_value(catalog, tokens), output);
    return output;
}

inline std::string plan_to_json(const Plan &plan) {
    std::string output;
    detail::write_value(detail::plan_value(plan), output);
    return output;
}

inline std::string validation_to_json(const Validation &validation) {
    std::string output;
    detail::write_value(detail::validation_value(validation), output);
    return output;
}

inline std::string inspection_to_json(const NodeInspection &inspection) {
    std::string output;
    detail::write_value(detail::inspection_value(inspection), output);
    return output;
}

inline std::string diff_to_json(const PlanDiff &diff) {
    std::string output;
    detail::write_value(detail::plan_diff_value(diff), output);
    return output;
}

inline std::string run_tool(const Engine &engine, const ui::Theme &theme,
                            std::string_view request_json) {
    detail::Parser parser(request_json);
    auto parsed = parser.parse();
    if (!parsed) {
        std::string output;
        detail::write_value(detail::error_response(parsed.error()), output);
        return output;
    }
    const auto result = detail::execute_tool(engine, theme, *parsed);
    std::string output;
    if (!result) {
        detail::write_value(detail::error_response(result.error()), output);
        return output;
    }
    detail::write_value(detail::ok_response(*result), output);
    return output;
}

} // namespace libliui::xun::json
