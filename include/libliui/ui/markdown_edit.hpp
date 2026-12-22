#pragma once

// Small, reusable Markdown editing helpers for ui::TextEdit.
// These are intentionally not a full Markdown editor: they cover the common
// emphasis shortcuts and Enter continuation for lists/quotes.

#include <algorithm>
#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

#include "libliui/ui/error.hpp"
#include "libliui/ui/text_edit.hpp"

namespace libliui::ui::markdown_edit {

enum class Emphasis : std::uint8_t {
    bold,
    italic,
    code,
    strikethrough,
};

namespace detail {
struct Marker {
    std::string_view left;
    std::string_view right;
};

inline Marker marker_for(Emphasis emphasis) noexcept {
    switch (emphasis) {
    case Emphasis::bold:
        return {"**", "**"};
    case Emphasis::italic:
        return {"*", "*"};
    case Emphasis::code:
        return {"`", "`"};
    case Emphasis::strikethrough:
        return {"~~", "~~"};
    }
    return {"*", "*"};
}

inline bool is_space_or_tab(char c) noexcept {
    return c == ' ' || c == '\t';
}

inline std::string_view trim_view(std::string_view text) noexcept {
    while (!text.empty() && is_space_or_tab(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_space_or_tab(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

struct LinePrefix {
    bool matched = false;
    std::size_t content_offset = 0; // relative to line start
    std::string continuation;
};

inline LinePrefix parse_line_prefix(std::string_view line) {
    LinePrefix result;
    std::size_t indent = 0;
    while (indent < line.size() && is_space_or_tab(line[indent])) {
        ++indent;
    }
    if (indent >= line.size()) {
        return result;
    }
    const std::string_view indent_text = line.substr(0, indent);
    const char marker = line[indent];
    if (marker == '>') {
        result.matched = true;
        result.continuation = std::string(indent_text);
        result.continuation += "> ";
        result.content_offset = indent + 1;
        if (result.content_offset < line.size() &&
            is_space_or_tab(line[result.content_offset])) {
            ++result.content_offset;
        }
        return result;
    }
    if ((marker == '-' || marker == '*' || marker == '+') &&
        indent + 1 < line.size() &&
        is_space_or_tab(line[indent + 1])) {
        result.matched = true;
        result.continuation =
            std::string(indent_text) + std::string(1, marker) + " ";
        result.content_offset = indent + 2;
        const std::string_view rest = line.substr(result.content_offset);
        if (rest.size() >= 4 && rest[0] == '[' &&
            (rest[1] == ' ' || rest[1] == 'x' || rest[1] == 'X') &&
            rest[2] == ']' && is_space_or_tab(rest[3])) {
            result.continuation += "[ ] ";
            result.content_offset += 4;
        }
        return result;
    }
    std::size_t digits = indent;
    while (digits < line.size() && line[digits] >= '0' &&
           line[digits] <= '9') {
        ++digits;
    }
    if (digits > indent && digits < line.size() &&
        (line[digits] == '.' || line[digits] == ')') &&
        digits + 1 < line.size() &&
        is_space_or_tab(line[digits + 1])) {
        unsigned number = 0;
        for (std::size_t i = indent; i < digits; ++i) {
            number = number * 10u +
                     static_cast<unsigned>(line[i] - '0');
        }
        result.matched = true;
        result.continuation = std::string(indent_text) +
                              std::to_string(number + 1u) +
                              std::string(1, line[digits]) + " ";
        result.content_offset = digits + 2;
        return result;
    }
    return result;
}
} // namespace detail

/*
 * Toggle emphasis around the selection (or insert an empty pair at the
 * cursor). The selection remains on the inner text after wrapping/unwrapping.
 */
inline std::expected<void, Error>
toggle_emphasis(TextEdit &edit, Emphasis emphasis) {
    const detail::Marker marker = detail::marker_for(emphasis);
    const std::string_view text = edit.text();
    const std::size_t anchor = edit.anchor();
    const std::size_t cursor = edit.cursor();
    const std::size_t begin = std::min(anchor, cursor);
    const std::size_t end = std::max(anchor, cursor);
    if (begin > text.size() || end > text.size()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    if (begin == end) {
        if (begin >= marker.left.size() &&
            begin + marker.right.size() <= text.size() &&
            text.substr(begin - marker.left.size(),
                        marker.left.size()) == marker.left &&
            text.substr(begin, marker.right.size()) == marker.right) {
            auto selected = edit.set_selection(
                begin - marker.left.size(),
                begin + marker.right.size());
            if (!selected) {
                return std::unexpected(selected.error());
            }
            return edit.insert_text("").and_then([]() {
                return std::expected<void, Error>{};
            });
        }
        std::string inserted(marker.left);
        inserted.append(marker.right);
        auto result = edit.insert_text(inserted);
        if (!result) {
            return std::unexpected(result.error());
        }
        auto caret = edit.set_selection(begin + marker.left.size(),
                                        begin + marker.left.size());
        if (!caret) {
            return std::unexpected(caret.error());
        }
        return {};
    }

    const std::string selected(text.substr(begin, end - begin));
    if (selected.size() >= marker.left.size() + marker.right.size() &&
        std::string_view(selected).starts_with(marker.left) &&
        std::string_view(selected).ends_with(marker.right)) {
        const std::size_t inner_size =
            selected.size() - marker.left.size() - marker.right.size();
        const std::string inner =
            selected.substr(marker.left.size(), inner_size);
        auto selection = edit.set_selection(begin, end);
        if (!selection) {
            return std::unexpected(selection.error());
        }
        auto result = edit.insert_text(inner);
        if (!result) {
            return std::unexpected(result.error());
        }
        return edit.set_selection(begin, begin + inner_size).and_then(
            []() { return std::expected<void, Error>{}; });
    }

    if (begin >= marker.left.size() &&
        end + marker.right.size() <= text.size() &&
        text.substr(begin - marker.left.size(),
                    marker.left.size()) == marker.left &&
        text.substr(end, marker.right.size()) == marker.right) {
        auto selection = edit.set_selection(
            begin - marker.left.size(),
            end + marker.right.size());
        if (!selection) {
            return std::unexpected(selection.error());
        }
        auto result = edit.insert_text(selected);
        if (!result) {
            return std::unexpected(result.error());
        }
        return edit.set_selection(begin - marker.left.size(),
                                  end - marker.left.size())
            .and_then([]() { return std::expected<void, Error>{}; });
    }

    std::string wrapped(marker.left);
    wrapped.append(selected);
    wrapped.append(marker.right);
    auto result = edit.insert_text(wrapped);
    if (!result) {
        return std::unexpected(result.error());
    }
    return edit.set_selection(begin + marker.left.size(),
                              begin + marker.left.size() +
                                  selected.size())
        .and_then([]() { return std::expected<void, Error>{}; });
}

/*
 * Implements Enter continuation for a list or block quote. Returns true when
 * it handled the newline (including removing an empty list marker); returns
 * false when the caller should insert a normal newline. A non-empty selection
 * is left to the caller.
 */
inline std::expected<bool, Error> handle_enter(TextEdit &edit) {
    if (edit.has_selection()) {
        return false;
    }
    const std::string_view text = edit.text();
    const std::size_t cursor = std::min(edit.cursor(), text.size());
    const std::size_t line_start =
        cursor == 0
            ? 0
            : text.rfind('\n', cursor - 1) ==
                      std::string_view::npos
                  ? 0
                  : text.rfind('\n', cursor - 1) + 1;
    const std::size_t line_end =
        text.find('\n', cursor) == std::string_view::npos
            ? text.size()
            : text.find('\n', cursor);
    const std::string_view line_before =
        text.substr(line_start, cursor - line_start);
    const detail::LinePrefix prefix =
        detail::parse_line_prefix(line_before);
    if (!prefix.matched) {
        return false;
    }
    const std::string_view rest_before =
        line_before.substr(prefix.content_offset);
    const std::string_view rest_after =
        text.substr(cursor, line_end - cursor);
    if (detail::trim_view(rest_before).empty() &&
        detail::trim_view(rest_after).empty()) {
        auto selection = edit.set_selection(line_start, line_end);
        if (!selection) {
            return std::unexpected(selection.error());
        }
        auto result = edit.insert_text("\n");
        if (!result) {
            return std::unexpected(result.error());
        }
        return true;
    }
    std::string inserted = "\n";
    inserted += prefix.continuation;
    auto result = edit.insert_text(inserted);
    if (!result) {
        return std::unexpected(result.error());
    }
    return true;
}

} // namespace libliui::ui::markdown_edit
