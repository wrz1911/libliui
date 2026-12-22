#pragma once

// Lightweight Markdown -> DocumentBuilder renderer for libliui applications.
// The supported subset is intentionally small and documented:
//
//   * ATX headings (# .. ######) -> title/heading/lead roles, bold
//   * fenced code blocks (``` / ~~~) -> CODE block with optional language label
//   * block quotes (>) -> QUOTE block
//   * bullet/numbered lists (nested by two spaces)
//   * horizontal rules (---, ***, ___) -> RULE block
//   * GFM tables -> monospace rows, header bold, separator dropped
//   * inline **bold**, *italic* / _italic_, `code`, [label](url)
//
// There is no HTML, no reference links and
// no escapes; everything else stays literal text. Code-block copy labels are
// opt-in via markdown::Options::code_copy_link; the core renderer never
// assumes an application-specific link scheme.

#include <algorithm>
#include <cstddef>
#include <functional>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/ui/document.hpp"

namespace libliui::ui::markdown {

using libliui::ui::DocumentBuilder;
using libliui::ui::DocumentRun;
using libliui::ui::TextRole;
using libliui::ui::ThemeColor;

inline constexpr float kDefaultAfter = 8.0f;

/// Rendering options; all visual values are semantic UI roles/colors.
struct Options {
    float indent = 0.0f;
    float after = kDefaultAfter;
    TextRole body_role = TextRole::body;
    ThemeColor body_color = ThemeColor::text;
    /// Optional code-block copy link; called with the fenced-block ordinal.
    /// Return an empty string to omit the copy link.
    std::function<std::string(std::size_t)> code_copy_link;
    std::string code_copy_label = "复制";
};

namespace detail {

inline bool is_blank(std::string_view line) {
    for (const char c : line) {
        if (c != ' ' && c != '\t' && c != '\r') {
            return false;
        }
    }
    return true;
}

inline std::string_view strip_cr(std::string_view line) {
    if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1);
    }
    return line;
}

inline std::string_view trim(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && (text[begin] == ' ' || text[begin] == '\t')) {
        ++begin;
    }
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t')) {
        --end;
    }
    return text.substr(begin, end - begin);
}

inline std::size_t leading_spaces(std::string_view line) {
    std::size_t count = 0;
    for (const char c : line) {
        if (c == ' ') {
            ++count;
        } else if (c == '\t') {
            count += 4;
        } else {
            break;
        }
    }
    return count;
}

// ---- block recognizers ----------------------------------------------------

inline bool is_fence(std::string_view line, std::size_t *out_indent = nullptr) {
    const std::string_view trimmed = trim(line);
    if (trimmed.size() >= 3 &&
        (trimmed.substr(0, 3) == "```" || trimmed.substr(0, 3) == "~~~")) {
        if (out_indent != nullptr) {
            *out_indent = leading_spaces(line);
        }
        return true;
    }
    return false;
}

inline bool is_rule(std::string_view line) {
    const std::string_view trimmed = trim(line);
    if (trimmed.size() < 3) {
        return false;
    }
    const char marker = trimmed.front();
    if (marker != '-' && marker != '*' && marker != '_') {
        return false;
    }
    std::size_t count = 0;
    for (const char c : trimmed) {
        if (c == marker) {
            ++count;
        } else if (c != ' ' && c != '\t') {
            return false;
        }
    }
    return count >= 3;
}

// Returns 1..6 for an ATX heading and fills `content` with the trimmed text
// (closing #'s removed); 0 when the line is not a heading.
inline int heading_level(std::string_view line, std::string_view &content) {
    std::string_view rest = line;
    std::size_t spaces = 0;
    while (!rest.empty() && rest.front() == ' ' && spaces < 4) {
        rest.remove_prefix(1);
        ++spaces;
    }
    std::size_t level = 0;
    while (level < rest.size() && rest[level] == '#') {
        ++level;
    }
    if (level == 0 || level > 6) {
        return 0;
    }
    if (level < rest.size() && rest[level] != ' ' && rest[level] != '\t') {
        return 0;
    }
    content = trim(rest.substr(level));
    while (!content.empty() && content.back() == '#') {
        content.remove_suffix(1);
    }
    content = trim(content);
    return static_cast<int>(level);
}

inline bool is_blockquote_line(std::string_view line) {
    const std::string_view trimmed = trim(line);
    return !trimmed.empty() && trimmed.front() == '>';
}

inline bool list_item(std::string_view line, std::string &prefix,
                      std::string_view &rest) {
    const std::string_view trimmed = trim(line);
    if (trimmed.size() >= 2 &&
        (trimmed[0] == '-' || trimmed[0] == '*' || trimmed[0] == '+') &&
        (trimmed[1] == ' ' || trimmed[1] == '\t')) {
        prefix = "• ";
        rest = trim(trimmed.substr(2));
        return true;
    }
    std::size_t digits = 0;
    while (digits < trimmed.size() && trimmed[digits] >= '0' &&
           trimmed[digits] <= '9') {
        ++digits;
    }
    if (digits > 0 && digits <= 3 && digits + 1 < trimmed.size() &&
        (trimmed[digits] == '.' || trimmed[digits] == ')') &&
        (trimmed[digits + 1] == ' ' || trimmed[digits + 1] == '\t')) {
        prefix.assign(trimmed.substr(0, digits));
        prefix += ". ";
        rest = trim(trimmed.substr(digits + 2));
        return true;
    }
    return false;
}

inline bool is_table_separator(std::string_view line) {
    bool has_dash = false;
    bool has_pipe = false;
    for (const char c : line) {
        if (c == '|') {
            has_pipe = true;
        } else if (c == '-') {
            has_dash = true;
        } else if (c != ':' && c != ' ' && c != '\t') {
            return false;
        }
    }
    return has_dash && has_pipe;
}

inline bool is_table_start(const std::vector<std::string_view> &lines,
                           std::size_t index) {
    return index + 1 < lines.size() &&
           lines[index].find('|') != std::string_view::npos &&
           is_table_separator(lines[index + 1]);
}

// Cells of a GFM table row, trimmed and joined with a heavy vertical bar.
inline std::string table_row_text(std::string_view line) {
    std::string_view trimmed = trim(line);
    if (!trimmed.empty() && trimmed.front() == '|') {
        trimmed.remove_prefix(1);
    }
    if (!trimmed.empty() && trimmed.back() == '|') {
        trimmed.remove_suffix(1);
    }
    std::string out;
    std::size_t start = 0;
    for (;;) {
        const std::size_t bar = trimmed.find('|', start);
        const std::string_view cell = trim(trimmed.substr(
            start, bar == std::string_view::npos ? std::string_view::npos
                                                 : bar - start));
        if (!out.empty()) {
            out += "  │  ";
        }
        out.append(cell);
        if (bar == std::string_view::npos) {
            break;
        }
        start = bar + 1;
    }
    return out;
}

// ---- inline runs ----------------------------------------------------------

inline void inline_runs(std::string_view text, TextRole role, ThemeColor color,
                        std::vector<DocumentRun> &out, bool bold = false,
                        bool italic = false) {
    std::size_t plain = 0;
    const auto flush = [&](std::size_t end) {
        if (end > plain) {
            DocumentRun run;
            run.text = text.substr(plain, end - plain);
            run.role = role;
            run.color = color;
            run.bold = bold;
            run.italic = italic;
            out.push_back(run);
        }
    };
    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (c == '`') {
            const std::size_t close = text.find('`', i + 1);
            if (close != std::string_view::npos && close > i + 1) {
                flush(i);
                DocumentRun run;
                run.text = text.substr(i + 1, close - i - 1);
                run.role = role;
                run.color = ThemeColor::text;
                run.bold = bold;
                run.italic = italic;
                run.mono = true;
                out.push_back(run);
                i = close + 1;
                plain = i;
                continue;
            }
            ++i;
            continue;
        }
        if ((c == '*' || c == '_') && i + 1 < text.size() &&
            text[i + 1] == c) {
            const std::string_view marker = text.substr(i, 2);
            const std::size_t close = text.find(marker, i + 2);
            if (close != std::string_view::npos && close > i + 2) {
                flush(i);
                inline_runs(text.substr(i + 2, close - i - 2), role, color,
                            out, true, italic);
                i = close + 2;
                plain = i;
                continue;
            }
            i += 2;
            continue;
        }
        if (c == '*' || c == '_') {
            if (c == '_' && i > 0 && i + 1 < text.size() &&
                ((text[i - 1] >= 'a' && text[i - 1] <= 'z') ||
                 (text[i - 1] >= '0' && text[i - 1] <= '9')) &&
                ((text[i + 1] >= 'a' && text[i + 1] <= 'z') ||
                 (text[i + 1] >= '0' && text[i + 1] <= '9'))) {
                ++i;
                continue;
            }
            const std::size_t close = text.find(c, i + 1);
            if (close != std::string_view::npos && close > i + 1 &&
                (close + 1 >= text.size() || text[close + 1] != c)) {
                flush(i);
                inline_runs(text.substr(i + 1, close - i - 1), role, color,
                            out, bold, true);
                i = close + 1;
                plain = i;
                continue;
            }
            ++i;
            continue;
        }
        if (c == '[') {
            const std::size_t close = text.find(']', i + 1);
            if (close != std::string_view::npos &&
                close + 1 < text.size() && text[close + 1] == '(') {
                const std::size_t end = text.find(')', close + 2);
                if (end != std::string_view::npos) {
                    const std::string_view label =
                        text.substr(i + 1, close - i - 1);
                    const std::string_view url =
                        text.substr(close + 2, end - close - 2);
                    if (!label.empty() && !url.empty()) {
                        flush(i);
                        DocumentRun run;
                        run.text = label;
                        run.role = role;
                        run.color = ThemeColor::accent;
                        run.bold = bold;
                        run.italic = italic;
                        run.underline = true;
                        run.link = url;
                        out.push_back(run);
                        i = end + 1;
                        plain = i;
                        continue;
                    }
                }
            }
            ++i;
            continue;
        }
        ++i;
    }
    flush(text.size());
}

} // namespace detail

// Returns the fenced code blocks of `text` in the same order render() emits
// them; callers can use the ordinal to resolve their own copy links.
inline std::vector<std::string> code_blocks(std::string_view text) {
    using detail::trim;
    std::vector<std::string_view> lines;
    {
        std::size_t start = 0;
        for (;;) {
            const std::size_t end = text.find('\n', start);
            const std::string_view line =
                end == std::string_view::npos
                    ? text.substr(start)
                    : text.substr(start, end - start);
            lines.push_back(detail::strip_cr(line));
            if (end == std::string_view::npos) {
                break;
            }
            start = end + 1;
        }
    }
    std::vector<std::string> blocks;
    std::size_t i = 0;
    std::string list_prefix;
    std::string_view list_rest;
    std::string_view heading_content;
    while (i < lines.size()) {
        const std::string_view line = lines[i];
        if (detail::is_blank(line)) {
            ++i;
            continue;
        }
        std::size_t fence_indent = 0;
        if (detail::is_fence(line, &fence_indent)) {
            const std::string_view head = trim(line);
            const char marker = head[0];
            ++i;
            std::string code;
            while (i < lines.size()) {
                const std::string_view current = lines[i];
                const std::string_view trimmed = trim(current);
                if (trimmed.size() >= 3 && trimmed[0] == marker &&
                    trimmed[1] == marker && trimmed[2] == marker &&
                    trim(trimmed.substr(3)).empty()) {
                    ++i;
                    break;
                }
                if (!code.empty()) {
                    code.push_back('\n');
                }
                code.append(current);
                ++i;
            }
            while (!code.empty() && code.back() == '\n') {
                code.pop_back();
            }
            if (code.empty()) {
                continue;
            }
            blocks.push_back(std::move(code));
            continue;
        }
        if (detail::is_rule(line)) {
            ++i;
            continue;
        }
        if (detail::heading_level(line, heading_content) > 0) {
            ++i;
            continue;
        }
        if (detail::is_blockquote_line(line)) {
            while (i < lines.size()) {
                std::string_view trimmed = trim(lines[i]);
                if (trimmed.empty() || trimmed.front() != '>') {
                    break;
                }
                ++i;
            }
            continue;
        }
        if (detail::is_table_start(lines, i)) {
            i += 2;
            while (i < lines.size() && !detail::is_blank(lines[i]) &&
                   lines[i].find('|') != std::string_view::npos) {
                ++i;
            }
            continue;
        }
        if (detail::list_item(line, list_prefix, list_rest)) {
            ++i;
            continue;
        }
        ++i;
        while (i < lines.size()) {
            const std::string_view current = lines[i];
            if (detail::is_blank(current)) {
                break;
            }
            if (detail::is_fence(current) || detail::is_rule(current) ||
                detail::heading_level(current, heading_content) > 0 ||
                detail::is_blockquote_line(current) ||
                detail::list_item(current, list_prefix, list_rest) ||
                detail::is_table_start(lines, i)) {
                break;
            }
            ++i;
        }
    }
    return blocks;
}

// Appends rendered Markdown to `builder` using semantic DocumentBuilder
// roles/colors. `options.indent` applies to every block; `options.after` is
// the trailing spacing of the final paragraph.
inline void render(DocumentBuilder &builder, std::string_view text,
                   const Options &options = {}) {
    const float indent = options.indent;
    const float after = options.after;
    const TextRole body_role = options.body_role;
    const ThemeColor body_color = options.body_color;
    using detail::trim;
    std::vector<std::string_view> lines;
    {
        std::size_t start = 0;
        for (;;) {
            const std::size_t end = text.find('\n', start);
            const std::string_view line =
                end == std::string_view::npos
                    ? text.substr(start)
                    : text.substr(start, end - start);
            lines.push_back(detail::strip_cr(line));
            if (end == std::string_view::npos) {
                break;
            }
            start = end + 1;
        }
    }
    std::size_t i = 0;
    std::size_t code_block_count = 0;
    while (i < lines.size()) {
        const std::string_view line = lines[i];
        if (detail::is_blank(line)) {
            ++i;
            continue;
        }

        std::size_t fence_indent = 0;
        if (detail::is_fence(line, &fence_indent)) {
            const std::string_view head = trim(line);
            const char marker = head[0];
            const std::string_view language = trim(head.substr(3));
            ++i;
            std::string code;
            while (i < lines.size()) {
                const std::string_view current = lines[i];
                const std::string_view trimmed = trim(current);
                if (trimmed.size() >= 3 && trimmed[0] == marker &&
                    trimmed[1] == marker && trimmed[2] == marker &&
                    trim(trimmed.substr(3)).empty()) {
                    ++i;
                    break;
                }
                if (!code.empty()) {
                    code.push_back('\n');
                }
                code.append(current);
                ++i;
            }
            while (!code.empty() && code.back() == '\n') {
                code.pop_back();
            }
            if (code.empty()) {
                continue;
            }
            const float code_indent =
                indent + (fence_indent > 0 ? 8.0f : 0.0f);
            const std::size_t block_index = code_block_count++;
            const bool has_language = !language.empty();
            const std::string copy_link =
                options.code_copy_link ? options.code_copy_link(block_index)
                                       : std::string();
            const bool has_copy = !copy_link.empty();
            if (has_language || has_copy) {
                std::vector<DocumentRun> label;
                if (has_language) {
                    DocumentRun run;
                    run.text = language;
                    run.role = TextRole::caption;
                    run.color = ThemeColor::text_dim;
                    label.push_back(run);
                }
                if (has_copy) {
                    std::string copy_text = options.code_copy_label;
                    if (has_language) {
                        copy_text.insert(0, "  ");
                    }
                    DocumentRun run;
                    run.text = copy_text;
                    run.role = TextRole::caption;
                    run.color = ThemeColor::accent;
                    run.underline = true;
                    run.link = copy_link;
                    label.push_back(run);
                }
                builder.add_owned_runs(std::move(label), 8.0f, 2.0f,
                                       code_indent);
            }
            std::vector<DocumentRun> block;
            DocumentRun run;
            run.text = code;
            run.role = TextRole::caption;
            run.color = body_color;
            run.mono = true;
            block.push_back(run);
            builder.add_owned_runs(
                std::move(block), 0.0f, 8.0f,
                code_indent, LIBLIUI_UI_DOCUMENT_BLOCK_CODE, 12.0f, 8.0f);
            continue;
        }

        if (detail::is_rule(line)) {
            builder.add_empty_block(LIBLIUI_UI_DOCUMENT_BLOCK_RULE, 10.0f,
                                    10.0f, indent);
            ++i;
            continue;
        }

        std::string_view heading_content;
        const int level = detail::heading_level(line, heading_content);
        if (level > 0) {
            TextRole role = TextRole::body;
            if (level == 1) {
                role = TextRole::title;
            } else if (level == 2) {
                role = TextRole::heading;
            } else if (level == 3) {
                role = TextRole::lead;
            }
            std::vector<DocumentRun> runs;
            detail::inline_runs(heading_content, role, ThemeColor::text,
                                runs, true);
            if (!runs.empty()) {
                builder.add_owned_runs(std::move(runs),
                                       level <= 2 ? 10.0f : 8.0f,
                                       level <= 2 ? 4.0f : 2.0f, indent);
            }
            ++i;
            continue;
        }

        if (detail::is_blockquote_line(line)) {
            std::string quote;
            while (i < lines.size()) {
                std::string_view trimmed = trim(lines[i]);
                if (trimmed.empty() || trimmed.front() != '>') {
                    break;
                }
                trimmed.remove_prefix(1);
                if (!trimmed.empty() &&
                    (trimmed.front() == ' ' || trimmed.front() == '\t')) {
                    trimmed.remove_prefix(1);
                }
                if (!quote.empty()) {
                    quote.push_back('\n');
                }
                quote.append(trimmed);
                ++i;
            }
            std::vector<DocumentRun> runs;
            detail::inline_runs(quote, body_role, ThemeColor::text_dim, runs);
            if (!runs.empty()) {
                builder.add_owned_runs(std::move(runs), 6.0f, 6.0f, indent,
                                       LIBLIUI_UI_DOCUMENT_BLOCK_QUOTE, 2.0f,
                                       4.0f);
            }
            continue;
        }

        if (detail::is_table_start(lines, i)) {
            const std::string header_text = detail::table_row_text(line);
            if (!header_text.empty()) {
                std::vector<DocumentRun> header;
                DocumentRun run;
                run.text = header_text;
                run.role = body_role;
                run.color = ThemeColor::text;
                run.mono = true;
                run.bold = true;
                header.push_back(run);
                builder.add_owned_runs(std::move(header), 8.0f, 2.0f,
                                       indent);
            }
            i += 2;
            std::string body;
            while (i < lines.size() && !detail::is_blank(lines[i]) &&
                   lines[i].find('|') != std::string_view::npos) {
                if (!body.empty()) {
                    body.push_back('\n');
                }
                body.append(detail::table_row_text(lines[i]));
                ++i;
            }
            if (!body.empty()) {
                std::vector<DocumentRun> rows;
                DocumentRun run;
                run.text = body;
                run.role = body_role;
                run.color = ThemeColor::text;
                run.mono = true;
                rows.push_back(run);
                builder.add_owned_runs(std::move(rows), 0.0f, 8.0f, indent,
                                       LIBLIUI_UI_DOCUMENT_BLOCK_CODE, 10.0f,
                                       6.0f);
            }
            continue;
        }

        std::string list_prefix;
        std::string_view list_rest;
        if (detail::list_item(line, list_prefix, list_rest)) {
            const std::size_t spaces = detail::leading_spaces(line);
            const float item_indent =
                indent + 12.0f +
                static_cast<float>(
                    std::min<std::size_t>(spaces / 2, 4) * 16);
            std::vector<DocumentRun> runs;
            DocumentRun bullet;
            bullet.text = std::string_view(list_prefix);
            bullet.role = body_role;
            bullet.color = ThemeColor::text_dim;
            runs.push_back(bullet);
            detail::inline_runs(list_rest, body_role, body_color, runs);
            builder.add_owned_runs(std::move(runs), 3.0f, 2.0f, item_indent);
            ++i;
            continue;
        }

        std::string paragraph;
        while (i < lines.size()) {
            const std::string_view current = lines[i];
            if (detail::is_blank(current)) {
                break;
            }
            if (!paragraph.empty()) {
                const bool starts_block =
                    detail::is_fence(current) || detail::is_rule(current) ||
                    detail::heading_level(current, heading_content) > 0 ||
                    detail::is_blockquote_line(current) ||
                    detail::list_item(current, list_prefix, list_rest) ||
                    detail::is_table_start(lines, i);
                if (starts_block) {
                    break;
                }
            }
            if (!paragraph.empty()) {
                paragraph.push_back('\n');
            }
            paragraph.append(current);
            ++i;
        }
        std::vector<DocumentRun> runs;
        detail::inline_runs(paragraph, body_role, body_color, runs);
        if (!runs.empty()) {
            builder.add_owned_runs(std::move(runs), 2.0f, after, indent);
        }
    }
}

// Convenience overload for callers that only need the old layout arguments.
inline void render(DocumentBuilder &builder, std::string_view text,
                   float indent, float after = kDefaultAfter,
                   TextRole body_role = TextRole::body,
                   ThemeColor body_color = ThemeColor::text) {
    Options options;
    options.indent = indent;
    options.after = after;
    options.body_role = body_role;
    options.body_color = body_color;
    render(builder, text, options);
}

} // namespace libliui::ui::markdown
