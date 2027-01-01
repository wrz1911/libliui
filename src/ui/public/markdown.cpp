#include "libliui/ui/markdown.h"
#include "libliui/ui/document_table.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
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
constexpr std::uint32_t kRunInlineCode =
    LIBLIUI_UI_DOCUMENT_RUN_INLINE_CODE;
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

struct TableFrame;
struct ImageFrame;

struct Block {
    std::vector<Run> runs;
    std::unique_ptr<TableFrame> table;
    std::unique_ptr<ImageFrame> image;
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
            if ((options_.flags & LIBLIUI_UI_MARKDOWN_FOOTNOTES) != 0) {
                flags |= MD_FLAG_FOOTNOTES;
            }
            if ((options_.flags & LIBLIUI_UI_MARKDOWN_ADMONITIONS) != 0) {
                flags |= MD_FLAG_ADMONITIONS;
            }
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
            base |= kRunMono | kRunInlineCode;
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
        if (!leaf_.active && image_resume_ && tables_.empty()) {
            begin_leaf(false, 0, false);
            image_resume_ = false;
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
            // 垂直节奏：分节上方留白须明显大于普通段落间距，避免长回复像一整块文字。
            if (level <= 2) {
                next.before = 14.0f;
                next.after = 5.0f;
            } else if (level == 3) {
                next.before = 12.0f;
                next.after = 4.0f;
            } else {
                next.before = 10.0f;
                next.after = 3.0f;
            }
            next.color = kTextColor;
        }
        if (!lists_.empty() && !items_.empty()) {
            next.before = 3.0f;
            next.after = 2.0f;
        }
        if (quote_depth_ > 0 || !admonitions_.empty()) {
            next.style = kBlockQuote;
            next.color = quote_depth_ > 0 ? kTextDim : options_.body_color;
            next.before = 6.0f;
            next.after = 6.0f;
            next.pad_x = 2.0f;
            next.pad_y = 4.0f;
        }
        if (block_prefix_pending_) {
            next.prefix = block_prefix_;
            next.prefix_pending = true;
            block_prefix_pending_ = false;
            block_prefix_.clear();
        } else if (!items_.empty() && !items_.back().emitted) {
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
                    label.push_back(Run{copy_text, kCaptionRole, kTextDim,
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

    void end_table() {
        if (tables_.empty()) {
            return;
        }
        TableFrame table = std::move(tables_.back());
        tables_.pop_back();
        if (table.rows.empty()) {
            return;
        }
        Block block;
        block.table = std::make_unique<TableFrame>(std::move(table));
        block.style = LIBLIUI_UI_DOCUMENT_BLOCK_TABLE;
        block.before = 8.0f;
        block.after = 8.0f;
        block.indent = block.table->indent;
        blocks_.push_back(std::move(block));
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
        case MD_BLOCK_FOOTNOTE_DEF: {
            const auto *info =
                detail == nullptr
                    ? nullptr
                    : static_cast<const MD_BLOCK_FOOTNOTE_DEF_DETAIL *>(detail);
            if (info != nullptr) {
                block_prefix_ = "[" + std::to_string(info->id) + "] ";
                block_prefix_pending_ = true;
            }
            // md4c emits simple footnote-definition contents as direct text,
            // without an intervening MD_BLOCK_P.
            begin_leaf(false, 0, false);
            break;
        }
        case MD_BLOCK_ADMONITION: {
            const auto *info =
                detail == nullptr
                    ? nullptr
                    : static_cast<const MD_BLOCK_ADMONITION_DETAIL *>(detail);
            std::string type =
                info == nullptr ? std::string("note")
                                : attribute_text(info->type);
            if (type.empty()) {
                type = "note";
            }
            admonitions_.push_back(type);
            block_prefix_ = "[" + admonitions_.back() + "] ";
            block_prefix_pending_ = true;
            break;
        }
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
            image_resume_ = false;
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
        case MD_BLOCK_ADMONITION:
            if (!admonitions_.empty()) {
                admonitions_.pop_back();
            }
            block_prefix_pending_ = false;
            block_prefix_.clear();
            break;
        case MD_BLOCK_FOOTNOTE_DEF:
            block_prefix_pending_ = false;
            block_prefix_.clear();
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
        case MD_SPAN_FOOTNOTE_REF: {
            const auto *info =
                detail == nullptr
                    ? nullptr
                    : static_cast<const MD_SPAN_FOOTNOTE_REF_DETAIL *>(detail);
            if (info != nullptr) {
                append_to_active("[" + std::to_string(info->id) + "]");
            }
            break;
        }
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
            if ((options_.flags & LIBLIUI_UI_MARKDOWN_IMAGES) != 0 &&
                tables_.empty()) {
                image.alt = std::move(alt);
                end_leaf();
                Block block;
                block.image = std::make_unique<ImageFrame>(std::move(image));
                block.style = LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE;
                block.before = 4.0f;
                block.after = 4.0f;
                block.indent = base_indent();
                blocks_.push_back(std::move(block));
                image_resume_ = true;
                break;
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

    void emit_image(const ImageFrame &image) {
        libliui_ui_document_image descriptor{};
        descriptor.struct_size = sizeof(descriptor);
        descriptor.source = image.target.empty() ? nullptr : image.target.data();
        descriptor.source_length =
            static_cast<std::uint32_t>(image.target.size());
        descriptor.alt = image.alt.empty() ? nullptr : image.alt.data();
        descriptor.alt_length = static_cast<std::uint32_t>(image.alt.size());
        descriptor.link = image.target.empty() ? nullptr : image.target.data();
        descriptor.link_length =
            static_cast<std::uint32_t>(image.target.size());
        descriptor.resolve = options_.image_resolve;
        descriptor.userdata = options_.image_userdata;
        libliui_ui_document_block block{};
        block.struct_size = sizeof(block);
        block.style = LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE;
        block.image = &descriptor;
        block.spacing_before = 4.0f;
        block.spacing_after = 4.0f;
        block.indent = base_indent();
        on_block_(userdata_, &block);
    }

    void emit_table(const TableFrame &table) {
        std::size_t column_count = 0;
        for (const TableRow &row : table.rows) {
            column_count = std::max(column_count, row.cells.size());
        }
        if (column_count == 0 ||
            table.rows.size() > std::numeric_limits<std::uint32_t>::max() ||
            column_count > std::numeric_limits<std::uint32_t>::max()) {
            return;
        }
        struct CellView {
            std::vector<libliui_ui_document_run> runs;
            libliui_ui_document_block block{};
            libliui_ui_document_desc document{};
        };
        const std::size_t cell_count = table.rows.size() * column_count;
        std::vector<CellView> cells(cell_count);
        std::vector<float> widths(column_count, 1.0f);
        std::vector<std::uint32_t> alignments(
            cell_count, LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_DEFAULT);
        for (std::size_t r = 0; r < table.rows.size(); ++r) {
            const TableRow &row = table.rows[r];
            for (std::size_t c = 0; c < row.cells.size(); ++c) {
                const TableCell &cell = row.cells[c];
                CellView &view = cells[r * column_count + c];
                view.runs.reserve(cell.runs.size());
                for (const Run &source : cell.runs) {
                    libliui_ui_document_run out{};
                    out.struct_size = sizeof(out);
                    out.utf8 = source.text.empty() ? nullptr
                                                   : source.text.data();
                    out.utf8_length =
                        static_cast<std::uint32_t>(source.text.size());
                    out.role = source.role;
                    out.color = source.color;
                    out.flags = source.flags |
                                (row.header ? kRunBold : 0u);
                    out.link = source.link.empty() ? nullptr
                                                   : source.link.data();
                    out.link_length =
                        static_cast<std::uint32_t>(source.link.size());
                    view.runs.push_back(out);
                }
                view.block.struct_size = sizeof(view.block);
                view.block.runs = view.runs.empty() ? nullptr
                                                    : view.runs.data();
                view.block.run_count =
                    static_cast<std::uint32_t>(view.runs.size());
                view.document.struct_size = sizeof(view.document);
                view.document.blocks = &view.block;
                view.document.block_count = 1;
                std::uint32_t alignment =
                    LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_DEFAULT;
                switch (cell.align) {
                case MD_ALIGN_LEFT:
                    alignment = LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_LEFT;
                    break;
                case MD_ALIGN_CENTER:
                    alignment = LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_CENTER;
                    break;
                case MD_ALIGN_RIGHT:
                    alignment = LIBLIUI_UI_DOCUMENT_TABLE_ALIGN_RIGHT;
                    break;
                default:
                    break;
                }
                alignments[r * column_count + c] = alignment;
            }
        }
        libliui_ui_document_table_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.row_count = static_cast<std::uint32_t>(table.rows.size());
        desc.column_count = static_cast<std::uint32_t>(column_count);
        std::vector<libliui_ui_document_desc> documents(cell_count);
        for (std::size_t i = 0; i < cell_count; ++i) {
            documents[i] = cells[i].document;
        }
        desc.cells = documents.data();
        desc.column_widths = widths.data();
        desc.cell_alignments = alignments.data();
        desc.pad_x = 10.0f;
        desc.pad_y = 6.0f;
        desc.flags = LIBLIUI_UI_DOCUMENT_TABLE_STRETCH;
        desc.available_width = 640.0f; // Document replaces it per viewport.
        libliui_ui_document_block block{};
        block.struct_size = sizeof(block);
        block.style = LIBLIUI_UI_DOCUMENT_BLOCK_TABLE;
        block.table = &desc;
        block.spacing_before = 8.0f;
        block.spacing_after = 8.0f;
        block.indent = table.indent;
        on_block_(userdata_, &block);
    }

    void emit_blocks() {
        for (const Block &block : blocks_) {
            if (block.image != nullptr) {
                emit_image(*block.image);
                continue;
            }
            if (block.table != nullptr) {
                emit_table(*block.table);
                continue;
            }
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
    std::vector<std::string> admonitions_;
    std::string block_prefix_;
    bool block_prefix_pending_ = false;
    bool image_resume_ = false;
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
        options->struct_size <
            offsetof(libliui_ui_markdown_options, image_resolve) ||
        (options->flags &
         ~(LIBLIUI_UI_MARKDOWN_COMMONMARK_ONLY |
           LIBLIUI_UI_MARKDOWN_FOOTNOTES |
           LIBLIUI_UI_MARKDOWN_ADMONITIONS |
           LIBLIUI_UI_MARKDOWN_IMAGES)) != 0 ||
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
        libliui_ui_markdown_options normalized = *options;
        if (options->struct_size < sizeof(normalized)) {
            normalized.image_resolve = nullptr;
            normalized.image_userdata = nullptr;
        }
        Renderer renderer(normalized, on_block, userdata);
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
