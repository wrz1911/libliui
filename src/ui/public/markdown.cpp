#include "libliui/ui/markdown.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

extern "C" {
#include "entity.h"
}
#include "md4c.h"
#include "core/string_map.hpp"
#include "libliui/ui/canvas.h"
#include "libliui/ui/theme.h"

namespace {

constexpr std::uint32_t kRunBold = LIBLIUI_UI_DOCUMENT_RUN_BOLD;
constexpr std::uint32_t kRunItalic = LIBLIUI_UI_DOCUMENT_RUN_ITALIC;
constexpr std::uint32_t kRunUnderline =
    LIBLIUI_UI_DOCUMENT_RUN_UNDERLINE;
constexpr std::uint32_t kRunStrikethrough =
    LIBLIUI_UI_DOCUMENT_RUN_STRIKETHROUGH;
constexpr std::uint32_t kRunMono = LIBLIUI_UI_DOCUMENT_RUN_MONO;
constexpr std::uint32_t kBlockCode = LIBLIUI_UI_DOCUMENT_BLOCK_CODE;
constexpr std::uint32_t kBlockQuote = LIBLIUI_UI_DOCUMENT_BLOCK_QUOTE;
constexpr std::uint32_t kBlockRule = LIBLIUI_UI_DOCUMENT_BLOCK_RULE;
constexpr std::uint32_t kBodyRole = LIBLIUI_UI_TEXT_BODY;
constexpr std::uint32_t kTextColor = LIBLIUI_UI_THEME_COLOR_TEXT;
constexpr std::uint32_t kTextDim = LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
constexpr std::uint32_t kAccent = LIBLIUI_UI_THEME_COLOR_ACCENT;
constexpr std::uint32_t kCaptionRole = LIBLIUI_UI_TEXT_CAPTION;
constexpr std::uint32_t kTitleRole = LIBLIUI_UI_TEXT_TITLE;
constexpr std::uint32_t kHeadingRole = LIBLIUI_UI_TEXT_HEADING;
constexpr std::uint32_t kLeadRole = LIBLIUI_UI_TEXT_LEAD;

struct Run {
    std::string text;
    std::uint32_t role = kBodyRole;
    std::uint32_t color = kTextColor;
    std::uint32_t flags = 0;
    std::string link;
};

struct Block {
    std::vector<Run> runs;
    std::uint32_t style = 0;
    float before = 0.0f;
    float after = 0.0f;
    float indent = 0.0f;
    float pad_x = 0.0f;
    float pad_y = 0.0f;
};

struct ListFrame {
    bool ordered = false;
    unsigned start = 1;
    unsigned next = 0;
    bool tight = true;
};

struct ItemFrame {
    std::string prefix;
    bool emitted = false;
};

struct TableCell {
    std::vector<Run> runs;
    std::uint32_t align = MD_ALIGN_DEFAULT;
};

struct TableRow {
    std::vector<TableCell> cells;
    bool header = false;
};

struct TableFrame {
    std::vector<TableRow> rows;
    float indent = 0.0f;
};

struct ImageFrame {
    std::string target;
    std::string alt;
};

struct Leaf {
    bool active = false;
    bool html = false;
    std::uint32_t role = kBodyRole;
    std::uint32_t color = kTextColor;
    std::uint32_t base_flags = 0;
    std::uint32_t style = 0;
    float before = 0.0f;
    float after = 0.0f;
    float indent = 0.0f;
    float pad_x = 0.0f;
    float pad_y = 0.0f;
    std::string prefix;
    bool prefix_pending = false;
    std::vector<Run> runs;
};

constexpr std::string_view kReplacement = "\xEF\xBF\xBD";

void append_utf8(std::string &out, std::uint32_t codepoint) {
    if (codepoint == 0 || codepoint > 0x10ffff ||
        (codepoint >= 0xd800 && codepoint <= 0xdfff)) {
        out.append(kReplacement);
        return;
    }
    if (codepoint <= 0x7f) {
        out.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7ff) {
        out.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else if (codepoint <= 0xffff) {
        out.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else {
        out.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    }
}

std::string decode_entity(std::string_view raw) {
    std::string result;
    if (raw.size() > 3 && raw[1] == '#') {
        std::uint32_t codepoint = 0;
        bool valid = true;
        if (raw[2] == 'x' || raw[2] == 'X') {
            for (std::size_t i = 3; i + 1 < raw.size(); ++i) {
                const char c = raw[i];
                const int value =
                    c >= '0' && c <= '9'   ? c - '0'
                    : c >= 'a' && c <= 'f' ? c - 'a' + 10
                    : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                           : -1;
                if (value < 0 || codepoint > 0x10ffffu / 16u) {
                    valid = false;
                    break;
                }
                codepoint = codepoint * 16u +
                            static_cast<std::uint32_t>(value);
            }
        } else {
            for (std::size_t i = 2; i + 1 < raw.size(); ++i) {
                const char c = raw[i];
                if (c < '0' || c > '9') {
                    valid = false;
                    break;
                }
                const auto digit =
                    static_cast<std::uint32_t>(c - '0');
                if (codepoint > (0x10ffffu - digit) / 10u) {
                    valid = false;
                    break;
                }
                codepoint = codepoint * 10u + digit;
            }
        }
        if (valid) {
            append_utf8(result, codepoint);
            return result;
        }
    }
    if (const ENTITY *entity =
            entity_lookup(raw.data(), raw.size())) {
        append_utf8(result, entity->codepoints[0]);
        if (entity->codepoints[1] != 0) {
            append_utf8(result, entity->codepoints[1]);
        }
        return result;
    }
    result.assign(raw);
    return result;
}

std::string attribute_text(const MD_ATTRIBUTE &attribute) {
    if (attribute.text == nullptr || attribute.size == 0) {
        return {};
    }
    if (attribute.substr_offsets == nullptr ||
        attribute.substr_types == nullptr) {
        return std::string(attribute.text, attribute.size);
    }
    std::string result;
    result.reserve(attribute.size);
    for (std::size_t i = 0;
         attribute.substr_offsets[i] < attribute.size; ++i) {
        const MD_OFFSET begin = attribute.substr_offsets[i];
        const MD_OFFSET end = attribute.substr_offsets[i + 1];
        if (end < begin) {
            break;
        }
        const std::string_view piece(attribute.text + begin,
                                     end - begin);
        switch (attribute.substr_types[i]) {
        case MD_TEXT_ENTITY:
            result.append(decode_entity(piece));
            break;
        case MD_TEXT_NULLCHAR:
            result.append(kReplacement);
            break;
        default:
            result.append(piece);
            break;
        }
    }
    return result;
}

std::size_t display_width(std::string_view text) {
    std::size_t width = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if ((static_cast<unsigned char>(text[i]) & 0xc0u) != 0x80u) {
            ++width;
        }
    }
    return width;
}

std::string run_text(const std::vector<Run> &runs) {
    std::string text;
    for (const Run &run : runs) {
        text += run.text;
    }
    return text;
}

class Renderer {
public:
    Renderer(const libliui_ui_markdown_options &options,
             libliui_ui_markdown_block_fn on_block, void *userdata)
        : options_(options), on_block_(on_block), userdata_(userdata) {}

    libliui_result run(std::string_view text) {
        MD_PARSER parser{};
        parser.abi_version = 0;
        parser.flags = dialect_flags();
        parser.enter_block = [](MD_BLOCKTYPE type, void *detail,
                                void *ud) {
            return guarded(ud, [&](Renderer *renderer) {
                renderer->enter_block(type, detail);
            });
        };
        parser.leave_block = [](MD_BLOCKTYPE type, void *detail,
                                void *ud) {
            return guarded(ud, [&](Renderer *renderer) {
                renderer->leave_block(type, detail);
            });
        };
        parser.enter_span = [](MD_SPANTYPE type, void *detail, void *ud) {
            return guarded(ud, [&](Renderer *renderer) {
                renderer->enter_span(type, detail);
            });
        };
        parser.leave_span = [](MD_SPANTYPE type, void *detail, void *ud) {
            return guarded(ud, [&](Renderer *renderer) {
                renderer->leave_span(type, detail);
            });
        };
        parser.text = [](MD_TEXTTYPE type, const MD_CHAR *data,
                         MD_SIZE size, void *ud) {
            return guarded(ud, [&](Renderer *renderer) {
                renderer->text(type, data, size);
            });
        };
        const int result =
            md_parse(text.empty() ? "" : text.data(),
                     static_cast<MD_SIZE>(text.size()), &parser, this);
        if (error_ != LIBLIUI_RESULT_OK) {
            return error_;
        }
        if (result != 0) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        try {
            emit_blocks();
        } catch (const std::bad_alloc &) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        } catch (...) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        return LIBLIUI_RESULT_OK;
    }

private:
    template <typename Fn>
    static int guarded(void *userdata, Fn &&fn) {
        auto *renderer = static_cast<Renderer *>(userdata);
        try {
            fn(renderer);
            return 0;
        } catch (const std::bad_alloc &) {
            renderer->error_ = LIBLIUI_RESULT_OUT_OF_MEMORY;
            return 1;
        } catch (...) {
            renderer->error_ = LIBLIUI_RESULT_INTERNAL;
            return 1;
        }
    }

    unsigned dialect_flags() const {
        unsigned flags = MD_FLAG_NOHTML;
        if ((options_.flags & LIBLIUI_UI_MARKDOWN_COMMONMARK_ONLY) == 0) {
            flags |= MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH |
                     MD_FLAG_TASKLISTS |
                     MD_FLAG_PERMISSIVEURLAUTOLINKS |
                     MD_FLAG_PERMISSIVEEMAILAUTOLINKS |
                     MD_FLAG_PERMISSIVEWWWAUTOLINKS;
        }
        return flags;
    }

    float base_indent() const {
        float indent = options_.indent;
        if (!lists_.empty()) {
            indent += 12.0f +
                      static_cast<float>(lists_.size() - 1) * 16.0f;
        }
        if (quote_depth_ > 0) {
            indent += static_cast<float>(quote_depth_ - 1) * 12.0f;
        }
        return indent;
    }

    std::uint32_t inline_flags(std::uint32_t base) const {
        if (em_ > 0) {
            base |= kRunItalic;
        }
        if (strong_ > 0) {
            base |= kRunBold;
        }
        if (del_ > 0) {
            base |= kRunStrikethrough;
        }
        if (code_ > 0) {
            base |= kRunMono;
        }
        return base;
    }

    std::string_view active_link() const {
        return links_.empty() ? std::string_view{}
                              : std::string_view(links_.back());
    }

    void append_text_to(std::vector<Run> &runs, std::string_view text,
                        std::uint32_t role, std::uint32_t color,
                        std::uint32_t base_flags) {
        if (text.empty()) {
            return;
        }
        std::uint32_t flags = inline_flags(base_flags);
        const std::string_view link = active_link();
        if (!link.empty()) {
            flags |= kRunUnderline;
            color = kAccent;
        }
        if (!runs.empty()) {
            Run &last = runs.back();
            if (last.role == role && last.color == color &&
                last.flags == flags &&
                std::string_view(last.link) == link) {
                last.text.append(text);
                return;
            }
        }
        runs.push_back(Run{std::string(text), role, color, flags,
                           std::string(link)});
    }

    void append_to_active(std::string_view text,
                          std::uint32_t extra_flags = 0) {
        if (!images_.empty()) {
            images_.back().alt.append(text);
            return;
        }
        if (!tables_.empty() && in_table_cell_) {
            TableRow &row = tables_.back().rows.back();
            append_text_to(row.cells.back().runs, text, kBodyRole,
                           options_.body_color,
                           inline_flags(extra_flags));
            return;
        }
        if (!leaf_.active) {
            if (!in_code_ && images_.empty() &&
                (tables_.empty() || !in_table_cell_) &&
                (!items_.empty() || quote_depth_ > 0)) {
                begin_leaf(false, 0, false);
            }
        }
        if (!leaf_.active) {
            return;
        }
        if (leaf_.prefix_pending) {
            leaf_.prefix_pending = false;
            if (!leaf_.prefix.empty()) {
                leaf_.runs.push_back(Run{leaf_.prefix, kBodyRole,
                                         kTextDim, 0, {}});
            }
            if (!items_.empty()) {
                items_.back().emitted = true;
            }
        }
        append_text_to(leaf_.runs, text, leaf_.role, leaf_.color,
                       leaf_.base_flags | extra_flags);
    }

    void text(MD_TEXTTYPE type, const MD_CHAR *data, MD_SIZE size) {
        std::string_view text =
            data == nullptr ? std::string_view{}
                            : std::string_view(data, size);
        std::string decoded;
        switch (type) {
        case MD_TEXT_NULLCHAR:
            decoded.append(kReplacement);
            break;
        case MD_TEXT_ENTITY:
            decoded = decode_entity(text);
            break;
        default:
            break;
        }
        if (in_code_) {
            if (type == MD_TEXT_NULLCHAR) {
                code_text_.append(decoded);
            } else {
                code_text_.append(text);
            }
            return;
        }
        if (type == MD_TEXT_BR || type == MD_TEXT_SOFTBR) {
            append_to_active("\n");
            return;
        }
        if (!decoded.empty()) {
            append_to_active(decoded);
            return;
        }
        if (type == MD_TEXT_CODE) {
            append_to_active(text, kRunMono);
        } else {
            append_to_active(text);
        }
    }

    void begin_leaf(bool heading, unsigned level, bool html) {
        Leaf next;
        next.active = true;
        next.html = html;
        next.role = options_.body_role;
        next.color = options_.body_color;
        next.before = 2.0f;
        next.after = options_.after;
        next.indent = base_indent();
        if (heading) {
            if (level == 1) {
                next.role = kTitleRole;
            } else if (level == 2) {
                next.role = kHeadingRole;
            } else if (level == 3) {
                next.role = kLeadRole;
            } else {
                next.role = options_.body_role;
            }
            next.base_flags = kRunBold;
            next.before = level <= 2 ? 10.0f : 8.0f;
            next.after = level <= 2 ? 4.0f : 2.0f;
            next.color = kTextColor;
        }
        if (!lists_.empty() && !items_.empty()) {
            next.before = 3.0f;
            next.after = 2.0f;
        }
        if (quote_depth_ > 0) {
            next.style = kBlockQuote;
            next.color = kTextDim;
            next.before = 6.0f;
            next.after = 6.0f;
            next.pad_x = 2.0f;
            next.pad_y = 4.0f;
        }
        if (!items_.empty() && !items_.back().emitted) {
            next.prefix = items_.back().prefix;
            next.prefix_pending = true;
        }
        leaf_ = std::move(next);
    }

    void end_leaf() {
        if (!leaf_.active) {
            return;
        }
        if (!leaf_.runs.empty()) {
            Block block;
            block.runs = std::move(leaf_.runs);
            block.style = leaf_.style;
            block.before = leaf_.before;
            block.after = leaf_.after;
            block.indent = leaf_.indent;
            block.pad_x = leaf_.pad_x;
            block.pad_y = leaf_.pad_y;
            blocks_.push_back(std::move(block));
        }
        leaf_ = {};
    }

    void emit_rule() {
        Block block;
        block.style = kBlockRule;
        block.before = 10.0f;
        block.after = 10.0f;
        block.indent = base_indent();
        blocks_.push_back(std::move(block));
    }

    void end_code() {
        in_code_ = false;
        while (!code_text_.empty() && code_text_.back() == '\n') {
            code_text_.pop_back();
        }
        if (code_text_.empty()) {
            return;
        }
        const bool fenced = code_fenced_;
        std::string copy_link;
        if (fenced) {
            const std::uint32_t ordinal = code_ordinal_++;
            if (options_.code_copy_link != nullptr) {
                std::uint32_t length = 0;
                const char *link = options_.code_copy_link(
                    options_.code_copy_userdata, ordinal, &length);
                if (link != nullptr && length != 0) {
                    copy_link.assign(link, length);
                }
            }
        }
        const std::string language =
            std::string(libliui::trim(code_info_));
        if (fenced && (!language.empty() || !copy_link.empty())) {
            std::vector<Run> label;
            if (!language.empty()) {
                label.push_back(Run{language, kCaptionRole, kTextDim,
                                    0, {}});
            }
            if (!copy_link.empty()) {
                const std::string_view label_text = options_.code_copy_label
                                                        ? std::string_view(
                                                              options_.code_copy_label,
                                                              options_.code_copy_label_length)
                                                        : std::string_view{};
                std::string copy_text(label_text);
                if (!language.empty()) {
                    copy_text.insert(0, "  ");
                }
                if (!copy_text.empty()) {
                    label.push_back(Run{copy_text, kCaptionRole, kAccent,
                                         kRunUnderline, copy_link});
                }
            }
            if (!label.empty()) {
                Block block;
                block.runs = std::move(label);
                block.before = 8.0f;
                block.after = 2.0f;
                block.indent = code_indent_;
                blocks_.push_back(std::move(block));
            }
        }
        Block code;
        code.runs.push_back(Run{code_text_, kCaptionRole,
                                options_.body_color, kRunMono, {}});
        code.style = kBlockCode;
        code.before = 0.0f;
        code.after = 8.0f;
        code.indent = code_indent_;
        code.pad_x = 12.0f;
        code.pad_y = 8.0f;
        blocks_.push_back(std::move(code));
    }

    void append_row(std::vector<Run> &out, const TableRow &row,
                    bool header, const std::vector<std::size_t> &widths,
                    bool aligned) {
        for (std::size_t column = 0; column < row.cells.size(); ++column) {
            const TableCell &cell = row.cells[column];
            const std::uint32_t flag =
                kRunMono | (header ? kRunBold : 0u);
            const std::string plain = run_text(cell.runs);
            const std::size_t cell_width = display_width(plain);
            const std::size_t width =
                aligned && column < widths.size() ? widths[column]
                                                  : cell_width;
            std::size_t padding =
                width > cell_width ? width - cell_width : 0;
            std::size_t left_padding = 0;
            if (aligned && column < row.cells.size()) {
                const std::uint32_t align = cell.align;
                if (align == MD_ALIGN_CENTER) {
                    left_padding = padding / 2;
                } else if (align == MD_ALIGN_RIGHT) {
                    left_padding = padding;
                }
            }
            if (left_padding != 0) {
                out.push_back(Run{std::string(left_padding, ' '),
                                  kBodyRole, kTextColor, flag, {}});
            }
            for (const Run &source : cell.runs) {
                Run run = source;
                run.flags |= flag;
                out.push_back(std::move(run));
            }
            const std::size_t right_padding = padding - left_padding;
            if (right_padding != 0) {
                out.push_back(Run{std::string(right_padding, ' '),
                                  kBodyRole, kTextColor, flag, {}});
            }
            if (column + 1 < row.cells.size()) {
                out.push_back(Run{"  │  ", kBodyRole, kTextColor,
                                  flag, {}});
            }
        }
    }

    void end_table() {
        if (tables_.empty()) {
            return;
        }
        TableFrame table = std::move(tables_.back());
        tables_.pop_back();
        if (table.rows.empty()) {
            return;
        }
        std::vector<TableRow> headers;
        std::vector<TableRow> bodies;
        for (TableRow &row : table.rows) {
            if (row.header) {
                headers.push_back(std::move(row));
            } else {
                bodies.push_back(std::move(row));
            }
        }
        if (headers.empty()) {
            headers.push_back(std::move(bodies.front()));
            bodies.erase(bodies.begin());
        }
        std::vector<std::uint32_t> aligns;
        if (!headers.empty()) {
            for (const TableCell &cell : headers.front().cells) {
                aligns.push_back(cell.align);
            }
        }
        bool aligned = false;
        for (const std::uint32_t align : aligns) {
            if (align != MD_ALIGN_DEFAULT) {
                aligned = true;
                break;
            }
        }
        std::vector<std::size_t> widths(aligns.size(), 0);
        if (aligned) {
            const std::vector<TableRow> *groups[] = {&headers, &bodies};
            for (const std::vector<TableRow> *row : groups) {
                for (const TableRow &item : *row) {
                    for (std::size_t column = 0;
                         column < item.cells.size(); ++column) {
                        const std::size_t width = display_width(
                            run_text(item.cells[column].runs));
                        if (column < widths.size()) {
                            widths[column] = std::max(widths[column], width);
                        }
                    }
                }
            }
        }
        if (!headers.empty() && !headers.front().cells.empty()) {
            Block block;
            append_row(block.runs, headers.front(), true, widths,
                       aligned);
            block.before = 8.0f;
            block.after = 2.0f;
            block.indent = table.indent;
            blocks_.push_back(std::move(block));
        }
        if (!bodies.empty()) {
            Block block;
            for (std::size_t row = 0; row < bodies.size(); ++row) {
                if (row != 0) {
                    block.runs.push_back(
                        Run{"\n", kBodyRole, kTextColor, kRunMono, {}});
                }
                append_row(block.runs, bodies[row], false, widths,
                           aligned);
            }
            block.style = kBlockCode;
            block.before = 0.0f;
            block.after = 8.0f;
            block.indent = table.indent;
            block.pad_x = 10.0f;
            block.pad_y = 6.0f;
            blocks_.push_back(std::move(block));
        }
    }

    void enter_block(MD_BLOCKTYPE type, void *detail) {
        if (type != MD_BLOCK_DOC) {
            end_leaf();
        }
        switch (type) {
        case MD_BLOCK_QUOTE:
            ++quote_depth_;
            break;
        case MD_BLOCK_UL:
        case MD_BLOCK_OL: {
            ListFrame list;
            if (type == MD_BLOCK_OL && detail != nullptr) {
                const auto *info =
                    static_cast<const MD_BLOCK_OL_DETAIL *>(detail);
                list.ordered = true;
                list.start = info->start;
                list.tight = info->is_tight != 0;
            } else if (detail != nullptr) {
                list.tight =
                    static_cast<const MD_BLOCK_UL_DETAIL *>(detail)
                        ->is_tight != 0;
            }
            lists_.push_back(std::move(list));
            break;
        }
        case MD_BLOCK_LI: {
            ItemFrame item;
            const auto *info =
                detail == nullptr
                    ? nullptr
                    : static_cast<const MD_BLOCK_LI_DETAIL *>(detail);
            const bool task = info != nullptr && info->is_task != 0;
            if (task) {
                item.prefix =
                    (info->task_mark == 'x' || info->task_mark == 'X')
                        ? "☑ "
                        : "☐ ";
            } else if (!lists_.empty() && lists_.back().ordered) {
                item.prefix =
                    std::to_string(lists_.back().start +
                                   lists_.back().next++) +
                    ". ";
            } else {
                item.prefix = "• ";
            }
            if (!lists_.empty() && lists_.back().ordered &&
                task) {
                ++lists_.back().next;
            }
            items_.push_back(std::move(item));
            break;
        }
        case MD_BLOCK_P:
            begin_leaf(false, 0, false);
            break;
        case MD_BLOCK_H: {
            const auto *info =
                detail == nullptr
                    ? nullptr
                    : static_cast<const MD_BLOCK_H_DETAIL *>(detail);
            begin_leaf(true, info == nullptr ? 1 : info->level, false);
            break;
        }
        case MD_BLOCK_CODE: {
            const auto *info =
                detail == nullptr
                    ? nullptr
                    : static_cast<const MD_BLOCK_CODE_DETAIL *>(detail);
            in_code_ = true;
            code_text_.clear();
            code_info_ =
                info == nullptr ? std::string{}
                                : attribute_text(info->info);
            code_fenced_ = info != nullptr && info->fence_char != 0;
            code_indent_ = base_indent();
            break;
        }
        case MD_BLOCK_HR:
            emit_rule();
            break;
        case MD_BLOCK_HTML:
            begin_leaf(false, 0, true);
            break;
        case MD_BLOCK_TABLE:
            tables_.push_back(TableFrame{});
            tables_.back().indent = base_indent();
            break;
        case MD_BLOCK_TR:
            if (!tables_.empty()) {
                tables_.back().rows.push_back(TableRow{});
            }
            break;
        case MD_BLOCK_TH:
        case MD_BLOCK_TD:
            if (!tables_.empty() && !tables_.back().rows.empty()) {
                TableRow &row = tables_.back().rows.back();
                TableCell cell;
                if (detail != nullptr) {
                    cell.align =
                        static_cast<const MD_BLOCK_TD_DETAIL *>(detail)
                            ->align;
                }
                row.cells.push_back(std::move(cell));
                if (type == MD_BLOCK_TH) {
                    row.header = true;
                }
                in_table_cell_ = true;
            }
            break;
        default:
            break;
        }
    }

    void leave_block(MD_BLOCKTYPE type, void *detail) {
        (void)detail;
        if (type != MD_BLOCK_DOC) {
            end_leaf();
        }
        switch (type) {
        case MD_BLOCK_CODE:
            end_code();
            break;
        case MD_BLOCK_QUOTE:
            if (quote_depth_ > 0) {
                --quote_depth_;
            }
            break;
        case MD_BLOCK_UL:
        case MD_BLOCK_OL:
            if (!lists_.empty()) {
                lists_.pop_back();
            }
            break;
        case MD_BLOCK_LI:
            if (!items_.empty()) {
                items_.pop_back();
            }
            break;
        case MD_BLOCK_TH:
        case MD_BLOCK_TD:
            in_table_cell_ = false;
            break;
        case MD_BLOCK_TABLE:
            end_table();
            break;
        default:
            break;
        }
    }

    void enter_span(MD_SPANTYPE type, void *detail) {
        switch (type) {
        case MD_SPAN_EM:
            ++em_;
            break;
        case MD_SPAN_STRONG:
            ++strong_;
            break;
        case MD_SPAN_DEL:
            ++del_;
            break;
        case MD_SPAN_CODE:
            ++code_;
            break;
        case MD_SPAN_A: {
            const auto *info =
                detail == nullptr
                    ? nullptr
                    : static_cast<const MD_SPAN_A_DETAIL *>(detail);
            links_.push_back(
                info == nullptr ? std::string{}
                                : attribute_text(info->href));
            break;
        }
        case MD_SPAN_IMG: {
            const auto *info =
                detail == nullptr
                    ? nullptr
                    : static_cast<const MD_SPAN_IMG_DETAIL *>(detail);
            images_.push_back(ImageFrame{
                info == nullptr ? std::string{}
                                : attribute_text(info->src),
                {}});
            break;
        }
        default:
            break;
        }
    }

    void leave_span(MD_SPANTYPE type, void *detail) {
        (void)detail;
        switch (type) {
        case MD_SPAN_EM:
            if (em_ > 0) {
                --em_;
            }
            break;
        case MD_SPAN_STRONG:
            if (strong_ > 0) {
                --strong_;
            }
            break;
        case MD_SPAN_DEL:
            if (del_ > 0) {
                --del_;
            }
            break;
        case MD_SPAN_CODE:
            if (code_ > 0) {
                --code_;
            }
            break;
        case MD_SPAN_A:
            if (!links_.empty()) {
                links_.pop_back();
            }
            break;
        case MD_SPAN_IMG: {
            if (images_.empty()) {
                break;
            }
            ImageFrame image = std::move(images_.back());
            images_.pop_back();
            std::string alt = std::move(image.alt);
            if (alt.empty()) {
                alt = image.target.empty() ? "image" : image.target;
            }
            if (!leaf_.active && (tables_.empty() || !in_table_cell_)) {
                break;
            }
            std::vector<Run> *runs = nullptr;
            std::uint32_t role = leaf_.role;
            std::uint32_t color = leaf_.color;
            if (!tables_.empty() && in_table_cell_) {
                runs = &tables_.back().rows.back().cells.back().runs;
                role = kBodyRole;
                color = options_.body_color;
            } else {
                runs = &leaf_.runs;
            }
            std::uint32_t flags = inline_flags(0);
            if (!image.target.empty()) {
                flags |= kRunUnderline;
                color = kAccent;
            }
            if (!runs->empty()) {
                Run &last = runs->back();
                if (last.role == role && last.color == color &&
                    last.flags == flags &&
                    std::string_view(last.link) ==
                        std::string_view(image.target)) {
                    last.text.append(alt);
                    break;
                }
            }
            runs->push_back(Run{alt, role, color, flags,
                                image.target});
            break;
        }
        default:
            break;
        }
    }

    void emit_blocks() {
        for (const Block &block : blocks_) {
            std::vector<libliui_ui_document_run> runs;
            runs.reserve(block.runs.size());
            for (const Run &run : block.runs) {
                libliui_ui_document_run out{};
                out.struct_size = sizeof(out);
                out.utf8 =
                    run.text.empty() ? nullptr : run.text.data();
                out.utf8_length =
                    static_cast<std::uint32_t>(run.text.size());
                out.role = run.role;
                out.color = run.color;
                out.flags = run.flags;
                out.link =
                    run.link.empty() ? nullptr : run.link.data();
                out.link_length =
                    static_cast<std::uint32_t>(run.link.size());
                runs.push_back(out);
            }
            libliui_ui_document_block block_out{};
            block_out.struct_size = sizeof(block_out);
            block_out.runs = runs.empty() ? nullptr : runs.data();
            block_out.run_count =
                static_cast<std::uint32_t>(runs.size());
            block_out.spacing_before = block.before;
            block_out.spacing_after = block.after;
            block_out.indent = block.indent;
            block_out.style = block.style;
            block_out.pad_x = block.pad_x;
            block_out.pad_y = block.pad_y;
            on_block_(userdata_, &block_out);
        }
    }

    const libliui_ui_markdown_options &options_;
    libliui_ui_markdown_block_fn on_block_;
    void *userdata_;
    std::vector<Block> blocks_;
    std::vector<ListFrame> lists_;
    std::vector<ItemFrame> items_;
    std::vector<TableFrame> tables_;
    std::vector<std::string> links_;
    std::vector<ImageFrame> images_;
    Leaf leaf_;
    int quote_depth_ = 0;
    int em_ = 0;
    int strong_ = 0;
    int del_ = 0;
    int code_ = 0;
    bool in_code_ = false;
    bool in_table_cell_ = false;
    bool code_fenced_ = false;
    std::string code_text_;
    std::string code_info_;
    float code_indent_ = 0.0f;
    std::uint32_t code_ordinal_ = 0;
    libliui_result error_ = LIBLIUI_RESULT_OK;
};

bool valid_options(const libliui_ui_markdown_options *options) {
    if (options == nullptr ||
        options->struct_size < sizeof(*options) ||
        (options->flags &
         ~LIBLIUI_UI_MARKDOWN_COMMONMARK_ONLY) != 0 ||
        (options->code_copy_label == nullptr &&
         options->code_copy_label_length != 0)) {
        return false;
    }
    return true;
}

struct CodeCollector {
    libliui_ui_markdown_code_block_fn callback;
    void *userdata;
    bool in_code = false;
    bool fenced = false;
    std::string code;
};

int code_enter_block(MD_BLOCKTYPE type, void *detail, void *userdata) {
    auto *collector = static_cast<CodeCollector *>(userdata);
    if (type == MD_BLOCK_CODE) {
        const auto *info =
            detail == nullptr
                ? nullptr
                : static_cast<const MD_BLOCK_CODE_DETAIL *>(detail);
        collector->in_code = true;
        collector->fenced = info != nullptr && info->fence_char != 0;
        collector->code.clear();
    }
    return 0;
}

int code_leave_block(MD_BLOCKTYPE type, void *detail, void *userdata) {
    (void)detail;
    auto *collector = static_cast<CodeCollector *>(userdata);
    if (type != MD_BLOCK_CODE) {
        return 0;
    }
    collector->in_code = false;
    while (!collector->code.empty() &&
           collector->code.back() == '\n') {
        collector->code.pop_back();
    }
    if (collector->fenced && !collector->code.empty()) {
        collector->callback(
            collector->userdata, collector->code.data(),
            static_cast<std::uint32_t>(collector->code.size()));
    }
    collector->code.clear();
    return 0;
}

int code_text(MD_TEXTTYPE type, const MD_CHAR *data, MD_SIZE size,
              void *userdata) {
    (void)type;
    auto *collector = static_cast<CodeCollector *>(userdata);
    if (collector->in_code && data != nullptr) {
        collector->code.append(data, size);
    }
    return 0;
}

unsigned code_dialect_flags() {
    return MD_FLAG_NOHTML | MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH |
           MD_FLAG_TASKLISTS | MD_FLAG_PERMISSIVEURLAUTOLINKS |
           MD_FLAG_PERMISSIVEEMAILAUTOLINKS |
           MD_FLAG_PERMISSIVEWWWAUTOLINKS;
}

} // namespace

extern "C" libliui_result libliui_ui_markdown_render(
    const char *utf8, std::uint32_t utf8_length,
    const libliui_ui_markdown_options *options,
    libliui_ui_markdown_block_fn on_block, void *userdata) {
    if ((utf8 == nullptr && utf8_length != 0) || on_block == nullptr ||
        !valid_options(options)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const std::string_view text =
            utf8 == nullptr ? std::string_view{}
                            : std::string_view(utf8, utf8_length);
        Renderer renderer(*options, on_block, userdata);
        return renderer.run(text);
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result libliui_ui_markdown_code_blocks(
    const char *utf8, std::uint32_t utf8_length,
    libliui_ui_markdown_code_block_fn on_code, void *userdata) {
    if ((utf8 == nullptr && utf8_length != 0) || on_code == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        CodeCollector collector{on_code, userdata};
        MD_PARSER parser{};
        parser.abi_version = 0;
        parser.flags = code_dialect_flags();
        parser.enter_block = &code_enter_block;
        parser.leave_block = &code_leave_block;
        parser.text = &code_text;
        const std::string_view text =
            utf8 == nullptr ? std::string_view{}
                            : std::string_view(utf8, utf8_length);
        const int result =
            md_parse(text.empty() ? "" : text.data(),
                     static_cast<MD_SIZE>(text.size()), &parser,
                     &collector);
        return result == 0 ? LIBLIUI_RESULT_OK
                           : LIBLIUI_RESULT_INTERNAL;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
