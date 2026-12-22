// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui: namespace cleanup, generic theme integration, application i18n removed.
// See NOTICE.md, docs/PROVENANCE.md and src/ui/detail/LYREN-EXTRACT.md.

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "core/utf8.hpp"
#include "libliui/core/input.h"
#include "text/grapheme.hpp"
#include "ui/text_caret.hpp"
#include "ui/ui.hpp"

namespace libliui::ui {

    constexpr double blink_half = 0.53, blink_for = 10;

    struct TextHit {
        size_t byte = 0;
        CaretAffinity affinity = CaretAffinity::next;
    };

    // Populates text_input.surrounding with a UTF-8 aligned window under Wayland's 4000-byte limit.
    static void fill_surrounding(wl::TextInputState &dst, std::string_view text, size_t cursor, size_t anchor) {
        constexpr size_t max_bytes = 3800;
        if (text.size() <= max_bytes) {
            dst.surrounding.assign(text);
            dst.cursor = static_cast<int>(cursor);
            dst.anchor = static_cast<int>(anchor);
            return;
        }
        size_t start = cursor > max_bytes / 2 ? cursor - max_bytes / 2 : 0;
        if (start + max_bytes > text.size()) {
            start = text.size() - max_bytes;
        }
        while (start < text.size() && (static_cast<unsigned char>(text[start]) & 0xc0u) == 0x80u) {
            ++start;
        }
        size_t end = std::min(text.size(), start + max_bytes);
        while (end > start && end < text.size() && (static_cast<unsigned char>(text[end]) & 0xc0u) == 0x80u) {
            --end;
        }
        dst.surrounding.assign(text.substr(start, end - start));
        dst.cursor = static_cast<int>(std::clamp(cursor, start, end) - start);
        dst.anchor = static_cast<int>(std::clamp(anchor, start, end) - start);
    }

    namespace {
        struct ComposedView {
            std::string composed;
            std::string_view shown;
            size_t caret = 0, pre_begin = 0, pre_end = 0;
            bool show_caret = false;
        };

        ComposedView compose_preedit(const std::string &text, size_t cursor, const std::string &preedit, int preedit_cursor, bool focused) {
            ComposedView out{.shown = text, .caret = cursor, .show_caret = focused};
            if (focused && !preedit.empty()) {
                out.composed = text.substr(0, cursor) + preedit + text.substr(cursor);
                out.shown = out.composed;
                out.pre_begin = cursor;
                out.pre_end = cursor + preedit.size();
                out.show_caret = preedit_cursor >= 0;
                out.caret = out.pre_begin + std::min(static_cast<size_t>(std::max(preedit_cursor, 0)), preedit.size());
            }
            return out;
        }

        // Maps each code point of the rendered (preedit-spliced) text to its
        // node-text code point, or npos for preedit-only code points.
        std::vector<std::size_t> rendered_to_node_codepoints(
            std::string_view node_text, std::string_view rendered,
            std::size_t preedit_begin, std::size_t preedit_end) {
            constexpr std::size_t npos = static_cast<std::size_t>(-1);
            if (preedit_end <= preedit_begin ||
                preedit_end > rendered.size()) {
                return {};
            }
            auto boundaries = [](std::string_view text) {
                std::vector<std::size_t> result;
                for (std::size_t at = 0;;) {
                    result.push_back(at);
                    if (at >= text.size()) {
                        break;
                    }
                    const std::size_t next = utf8::next(text, at);
                    if (next <= at) {
                        break;
                    }
                    at = next;
                }
                return result;
            };
            const std::vector<std::size_t> node_boundaries =
                boundaries(node_text);
            const std::vector<std::size_t> rendered_boundaries =
                boundaries(rendered);
            std::vector<std::size_t> mapping(
                rendered_boundaries.size() > 0
                    ? rendered_boundaries.size() - 1
                    : 0,
                npos);
            for (std::size_t i = 0; i < mapping.size(); ++i) {
                const std::size_t byte = rendered_boundaries[i];
                if (byte >= preedit_begin && byte < preedit_end) {
                    continue;
                }
                const std::size_t node_byte =
                    byte < preedit_begin
                        ? byte
                        : byte - (preedit_end - preedit_begin);
                const auto it = std::lower_bound(node_boundaries.begin(),
                                                 node_boundaries.end(),
                                                 node_byte);
                if (it != node_boundaries.end() && *it == node_byte) {
                    mapping[i] = static_cast<std::size_t>(
                        it - node_boundaries.begin());
                }
            }
            return mapping;
        }
    } // namespace

    void Ui::invalidate_text_layout() {
        for (auto [id, box] : edits_) {
            box.cached_size = -1;
        }
    }

    // Unlike display text, an editor keeps every space and the empty line after a trailing newline.
    const std::vector<Ui::EditLine> &Ui::edit_lines(EditBox &box, std::string_view text, float size, float width) {
        if (box.cached_size == size && box.cached_width == width && box.cached_text == text) {
            return box.lines;
        }
        box.cached_text.assign(text);
        box.cached_size = size;
        box.cached_width = width;
        box.lines.clear();
        struct Cluster {
            size_t byte;
            float width;
        };
        std::vector<Cluster> clusters;
        size_t from = 0;
        for (;;) {
            size_t end = std::min(text.find('\n', from), text.size());
            auto paragraph = text.substr(from, end - from);
            const auto &sh = p_->shape(paragraph, {.size = size});
            const auto &g = sh.glyphs;
            clusters.clear();
            for (size_t i = 0; i < g.size();) {
                size_t next = i + 1;
                while (next < g.size() && g[next].cluster == g[i].cluster) {
                    ++next;
                }
                float right = next < g.size() ? g[next].x : sh.width;
                clusters.push_back({g[i].cluster, (right - g[i].x) * size});
                i = next;
            }
            // HarfBuzz returns RTL glyphs in visual order; line boundaries still follow the source bytes.
            std::ranges::sort(clusters, {}, &Cluster::byte);
            auto char_at = [&](size_t byte) {
                size_t pos = byte;
                return utf8::decode(paragraph, pos);
            };
            auto wide = [&](size_t byte) {
                return char_at(byte) >= 0x2e80;
            };
            auto closing = [&](size_t byte) {
                return std::u32string_view(U"，。、；：？！）」』》〉】”’…").contains(char_at(byte));
            };
            size_t start = 0, word = 0;
            float used = 0;
            for (size_t i = 0; i < clusters.size(); ++i) {
                if (i > 0) {
                    const size_t cb = clusters[i].byte, pb = clusters[i - 1].byte;
                    if (cb > 0 && (paragraph[cb - 1] == ' ' || paragraph[cb - 1] == '\t' || wide(cb) || wide(pb)) && !closing(cb)) {
                        word = i;
                    }
                }
                used += clusters[i].width;
                while (i > start && used > width) {
                    size_t cut = word > start ? word : i;
                    box.lines.push_back({from + (start == 0 ? 0 : clusters[start].byte), from + clusters[cut].byte});
                    while (start < cut) {
                        used -= clusters[start++].width;
                    }
                }
            }
            box.lines.push_back({from + (start == 0 || clusters.empty() ? 0 : clusters[start].byte), end});
            if (end == text.size()) {
                return box.lines;
            }
            from = end + 1;
        }
    }

    template <class Line>
    static size_t edit_row(const std::vector<Line> &lines, size_t byte, bool line_end) {
        auto it = std::ranges::upper_bound(lines, byte, {}, &Line::from);
        size_t row = it == lines.begin() ? 0 : static_cast<size_t>(it - lines.begin() - 1);
        return line_end && row > 0 && lines[row - 1].to == byte ? row - 1 : row;
    }

    namespace {
        size_t count_codepoints(std::string_view s) {
            size_t n = 0;
            for (unsigned char c : s) {
                n += (c & 0xc0) != 0x80;
            }
            return n;
        }

        size_t byte_at_codepoint(std::string_view s, size_t target_cp) {
            size_t cp = 0;
            for (size_t i = 0; i < s.size(); ++i) {
                if ((static_cast<unsigned char>(s[i]) & 0xc0) != 0x80) {
                    if (cp == target_cp) {
                        return i;
                    }
                    ++cp;
                }
            }
            return s.size();
        }

        struct MaskedView {
            std::array<char, 384> stack{};
            std::string heap;
            std::string_view view;

            explicit MaskedView(std::string_view s) {
                const size_t n = count_codepoints(s);
                if (n * 3 <= stack.size()) {
                    char *p = stack.data();
                    for (size_t i = 0; i < n; ++i) {
                        p[0] = '\xe2', p[1] = '\x80', p[2] = '\xa2';
                        p += 3;
                    }
                    view = {stack.data(), n * 3};
                } else {
                    heap.reserve(n * 3);
                    for (size_t i = 0; i < n; ++i) {
                        heap.append("\xe2\x80\xa2");
                    }
                    view = heap;
                }
            }
        };
    } // namespace

    void Ui::edit_input(Id id, EditBox &box, std::string &text, bool &submitted, float multiline_width, bool secret) {
        FrameInput &in = *in_;
        TextEdit &e = box.edit;
        bool multiline = multiline_width > 0;
        bool touched = false;
        // Input method, in the protocol's order: delete around the cursor, insert the commit, then the new preedit.
        if (in.delete_before || in.delete_after) {
            size_t a = char_boundary(text, e.lo() - std::min<size_t>(e.lo(), in.delete_before));
            size_t b = char_boundary(text, e.hi() + in.delete_after);
            e.erase(text, a, b);
            touched = true;
        }
        if (!in.commit.empty()) {
            e.insert(text, in.commit, multiline), touched = true;
        }
        if (in.preedit) {
            box.preedit = *in.preedit;
            box.preedit_cursor = in.preedit_cursor;
            box.preedit_cursor_end = in.preedit_cursor_end;
            box.preedit_hints = in.preedit_hints;
            touched = true;
        }
        if (in.text_input_action == 1 && !multiline) {
            submitted = true;
        }
        if (in.paste) {
            e.insert(text, *in.paste, multiline), touched = true;
        }
        if (touched) {
            box.preferred_x = -1;
            box.line_end = false;
        }
        in.delete_before = in.delete_after = 0;
        in.commit.clear();
        in.preedit.reset();
        in.preedit_cursor_end = -1;
        in.preedit_hints.clear();
        in.text_input_action = 0;
        in.paste.reset();

        for (auto k = in.keys.begin(); k != in.keys.end() && focus == id;) {
            std::string copied;
            TextEdit::Key r;
            bool up = k->keysym == XKB_KEY_Up || k->keysym == XKB_KEY_KP_Up;
            bool down = k->keysym == XKB_KEY_Down || k->keysym == XKB_KEY_KP_Down;
            bool home = k->keysym == XKB_KEY_Home || k->keysym == XKB_KEY_KP_Home;
            bool end = k->keysym == XKB_KEY_End || k->keysym == XKB_KEY_KP_End;
            bool left = k->keysym == XKB_KEY_Left || k->keysym == XKB_KEY_KP_Left;
            bool right = k->keysym == XKB_KEY_Right || k->keysym == XKB_KEY_KP_Right;
            bool shift = (k->mods & wl::mod_shift) != 0;
            bool visual = false;
            if ((left || right) && !secret && box.preedit.empty() &&
                (k->mods & (wl::mod_ctrl | wl::mod_alt | wl::mod_super)) == 0 &&
                (!e.has_selection() || shift)) {
                std::string_view line = text;
                size_t base = 0;
                bool wrapped = false;
                const std::vector<Ui::EditLine> *lines_ptr = nullptr;
                size_t row = 0;
                if (multiline) {
                    const float size = theme_->fs(type::body);
                    const auto &lines = edit_lines(box, text, size, multiline_width);
                    lines_ptr = &lines;
                    row = edit_row(lines, e.cursor, box.line_end);
                    line = std::string_view(text).substr(lines[row].from,
                                                         lines[row].to - lines[row].from);
                    base = lines[row].from;
                    wrapped = true;
                }
                const auto step = text_caret::step_visual(
                    line, e.cursor - base, e.cursor_affinity,
                    left ? CaretMove::left : CaretMove::right);
                if (step) {
                    e.move(base + step->byte, shift, step->affinity);
                    box.preferred_x = -1;
                    box.line_end = step->byte == line.size();
                    r = TextEdit::Key::moved;
                    visual = true;
                } else if (!wrapped) {
                    r = TextEdit::Key::moved;
                    visual = true;
                } else {
                    const auto &lines = *lines_ptr;
                    if (left && row > 0) {
                        const size_t target_row = row - 1;
                        const auto target_line = std::string_view(text).substr(
                            lines[target_row].from,
                            lines[target_row].to - lines[target_row].from);
                        const auto edge =
                            text_caret::visual_edge(target_line, CaretMove::right);
                        e.move(lines[target_row].from + edge.byte, shift, edge.affinity);
                        box.preferred_x = -1;
                        box.line_end = edge.byte == target_line.size();
                        r = TextEdit::Key::moved;
                        visual = true;
                    } else if (right && row + 1 < lines.size()) {
                        const size_t target_row = row + 1;
                        const auto target_line = std::string_view(text).substr(
                            lines[target_row].from,
                            lines[target_row].to - lines[target_row].from);
                        const auto edge =
                            text_caret::visual_edge(target_line, CaretMove::left);
                        e.move(lines[target_row].from + edge.byte, shift, edge.affinity);
                        box.preferred_x = -1;
                        box.line_end = edge.byte == target_line.size();
                        r = TextEdit::Key::moved;
                        visual = true;
                    } else {
                        r = TextEdit::Key::moved;
                        visual = true;
                    }
                }
            }
            if (!visual && multiline &&
                (up || down || ((home || end) && !(k->mods & wl::mod_ctrl)))) {
                float size = theme_->fs(type::body);
                const auto &lines = edit_lines(box, text, size, multiline_width);
                size_t row = edit_row(lines, e.cursor, box.line_end);
                size_t at;
                CaretAffinity affinity = CaretAffinity::next;
                if (up || down) {
                    auto line = std::string_view(text).substr(lines[row].from, lines[row].to - lines[row].from);
                    if (box.preferred_x < 0) {
                        box.preferred_x = text_caret::x_at(p_->shape(line, {}), line,
                                                           e.cursor - lines[row].from,
                                                           e.cursor_affinity,
                                                           &p_->fonts());
                    }
                    row = up ? (row ? row - 1 : 0) : std::min(row + 1, lines.size() - 1);
                    line = std::string_view(text).substr(lines[row].from, lines[row].to - lines[row].from);
                    at = lines[row].from + text_caret::offset_at(
                                               p_->shape(line, {}), line, box.preferred_x,
                                               &affinity, &p_->fonts());
                } else {
                    at = home ? lines[row].from : lines[row].to;
                    box.preferred_x = -1;
                }
                e.move(at, k->mods & wl::mod_shift, affinity);
                box.line_end = at == lines[row].to;
                r = TextEdit::Key::moved;
            } else if (!visual) {
                auto before = e;
                r = e.apply(text, *k, copied, multiline);
                if (r == TextEdit::Key::edited || e.cursor != before.cursor || e.anchor != before.anchor) {
                    box.preferred_x = -1;
                    box.line_end = left;
                }
            }
            if (r == TextEdit::Key::ignored) {
                ++k;
                continue;
            }
            k = in.keys.erase(k);
            touched = true;
            if (r == TextEdit::Key::submit) {
                submitted = true;
            } else if (r == TextEdit::Key::cancel) {
                focus = 0;
            } else if (r == TextEdit::Key::copy) {
                if (!secret) {
                    copy = std::move(copied);
                }
            } else if (r == TextEdit::Key::paste) {
                want_paste = true;
            }
        }
        if (touched) {
            consumed_ = true, box.blink = now;
        }
    }

    bool Ui::text_box(Id id, Rect r, std::string &text, std::string_view placeholder, std::string_view icon, std::string_view shortcut, bool secret) {
        const Theme &t = *theme_;
        EditBox &box = edits_[id];
        box.seen = frame_;
        std::optional<TextScroll> scroll_request;
        if (!disabled) {
            apply_text_set_request(id, text, box.edit, false);
            box.edit.clamp(text);
            apply_text_selection_request(id, text, box.edit);
            scroll_request = take_text_scroll(id);
        } else {
            box.edit.clamp(text);
        }
        TextStyle st = t.style(type::label, t.text);
        const float pad = t.field_pad_x;
        bool has_clear = !text.empty();
        Rect clear_r{r.right() - r.h, r.y, r.h, r.h};
        const TextStyle key_st = t.style(type::micro, t.faint(), text::medium);
        const float key_w = !shortcut.empty() && text.empty() && focus != id ? std::max(18.f, std::ceil(p_->measure(shortcut, key_st)) + 10) : 0;
        Rect inner{r.x + pad + (icon.empty() ? 0 : 24), r.y, 0, r.h};
        inner.w = (has_clear ? clear_r.x : r.right() - (key_w > 0 ? key_w + pad : pad)) - inner.x;

        // The clear button sits inside the field, so it asks for presses first.
        Interaction clear = has_clear ? interact(sub_id(id, 0xc1), clear_r) : Interaction{};
        Interaction it = interact(id, r, true, false, false);
        if (clear.hovered) {
            cursor = wl::Cursor::pointer;
        } else if (it.hovered) {
            cursor = wl::Cursor::text;
        }
        if (clear.clicked) {
            text.clear();
            box.edit = {};
            focus = id;
        }
        auto hit = [&](float px) {
            if (secret) {
                const MaskedView mv(text);
                const size_t mb = text_caret::offset_at(p_->shape(mv.view, st), mv.view,
                                                        (px - inner.x + box.scroll_x) / st.size,
                                                        nullptr, &p_->fonts());
                return TextHit{byte_at_codepoint(text, mb / 3), CaretAffinity::next};
            }
            const float x = (px - inner.x + box.scroll_x) / st.size;
            const auto &sh = p_->shape(text, st);
            CaretAffinity affinity = CaretAffinity::next;
            const size_t at =
                text_caret::offset_at(sh, text, x, &affinity, &p_->fonts());
            return TextHit{at, affinity};
        };
        if (it.pressed) {
            focus = id;
            box.blink = now;
            const TextHit at = hit(it.px);
            if (it.click_count >= 3) {
                box.edit.select_all(text);
            } else if (it.click_count >= 2 || it.double_clicked) {
                if (secret) {
                    box.edit.select_all(text);
                } else {
                    box.edit.select_word(text, at.byte);
                }
            } else {
                box.edit.move(at.byte, in_->mods & wl::mod_shift, at.affinity);
            }
        } else if (it.held && focus == id) {
            const TextHit at = hit(in_->x);
            box.edit.move(at.byte, true, at.affinity);
        }

        bool focused = focus == id, submitted = false;
        if (focused) {
            edit_input(id, box, text, submitted, 0, secret);
        } else {
            box.preedit.clear();
            box.preedit_cursor_end = -1;
            box.preedit_hints.clear();
        }
        focused = focus == id;
        box.edit.clamp(text);

        float hot = anim_zero(id, it.hovered ? 1 : 0, pace::quick), f = anim_zero(sub_id(id, 0xf0), focused ? 1 : 0, pace::quick);
        Color fill = t.fill(1 + 0.5f * hot * (1 - f));
        if (f > 0.01f) {
            p_->rect(r, fill, t.round(r.h), t.accent.with_alpha(0.75f * f), 1);
        } else {
            p_->rect(r, fill, t.round(r.h));
        }
        if (!icon.empty()) {
            p_->icon(icon, {r.x + pad, r.y + (r.h - 16) / 2, 16, 16}, t.text_dim.mix(t.text, f));
        }

        // What is shown: the text with the preedit spliced in at the cursor.
        const TextEdit &e = box.edit;
        const auto cv = compose_preedit(text, e.cursor, box.preedit, box.preedit_cursor, focused);
        const std::string_view raw_shown = cv.shown;
        std::optional<MaskedView> masked;
        if (secret && !raw_shown.empty()) {
            masked.emplace(raw_shown);
        }
        const std::string_view shown = masked ? masked->view : raw_shown;
        auto to_shown = [&](size_t raw_b) {
            return secret ? count_codepoints(raw_shown.substr(0, std::min(raw_b, raw_shown.size()))) * 3 : raw_b;
        };
        const size_t caret = to_shown(cv.caret), pre_begin = to_shown(cv.pre_begin), pre_end = to_shown(cv.pre_end);
        const bool show_caret = cv.show_caret;
        const auto &sh = p_->shape(shown, st);
        const CaretAffinity caret_affinity =
            (secret || cv.pre_begin != cv.pre_end) ? CaretAffinity::next : e.cursor_affinity;
        auto x_of = [&](size_t b, CaretAffinity affinity) {
            return text_caret::x_at(sh, shown, b, affinity, &p_->fonts()) * st.size;
        };
        auto rendered_start = [&](std::size_t raw) {
            raw = std::min(raw, text.size());
            if (secret) {
                return to_shown(raw);
            }
            if (cv.pre_end > cv.pre_begin && raw >= cv.pre_begin) {
                raw += cv.pre_end - cv.pre_begin;
            }
            return raw;
        };
        auto rendered_end = [&](std::size_t raw) {
            raw = std::min(raw, text.size());
            if (secret) {
                return to_shown(raw);
            }
            if (cv.pre_end > cv.pre_begin && raw > cv.pre_begin) {
                raw += cv.pre_end - cv.pre_begin;
            }
            return raw;
        };
        float scroll_left = 0.0f, scroll_right = 0.0f;
        if (scroll_request) {
            const std::size_t first = rendered_start(scroll_request->start);
            const std::size_t last = rendered_end(scroll_request->end);
            const auto ranges = text_caret::selection_ranges(sh, shown, first, last);
            if (!ranges.empty()) {
                scroll_left = ranges.front().first;
                scroll_right = ranges.back().second;
            } else {
                scroll_left = scroll_right = x_of(first, CaretAffinity::next);
            }
        }
        float text_w = sh.width * st.size;
        if (focused) {
            float cx = x_of(caret, caret_affinity);
            if (cx - box.scroll_x > inner.w - 2) {
                box.scroll_x = cx - inner.w + 2;
            }
            if (cx < box.scroll_x) {
                box.scroll_x = cx;
            }
        }
        if (scroll_request) {
            const float left = scroll_left * st.size;
            const float right = scroll_right * st.size;
            if (scroll_request->to_point) {
                box.scroll_x = inner.x + left - scroll_request->x;
            } else {
                switch (scroll_request->type) {
                    case TextScrollType::top_left:
                    case TextScrollType::left_edge:
                        box.scroll_x = left;
                        break;
                    case TextScrollType::bottom_right:
                    case TextScrollType::right_edge:
                        box.scroll_x = right - inner.w + 2;
                        break;
                    case TextScrollType::top_edge:
                    case TextScrollType::bottom_edge:
                    case TextScrollType::anywhere:
                        if (left < box.scroll_x) {
                            box.scroll_x = left;
                        } else if (right - box.scroll_x > inner.w - 2) {
                            box.scroll_x = right - inner.w + 2;
                        }
                        break;
                }
            }
        }
        box.scroll_x = std::clamp(box.scroll_x, 0.f, std::max(0.f, text_w - inner.w + 2));

        float ox = inner.x - box.scroll_x;
        float a = p_->ascent(st.size), d = p_->descent(st.size);
        float baseline = std::round(r.y + (r.h - a - d) / 2 + a);
        float line_h = std::round(st.size * t.field_line_ratio), line_y = r.y + (r.h - line_h) / 2;
        push_clip({inner.x - 2, r.y, inner.w + 4, r.h});
        if (shown.empty()) {
            p_->text(inner.x, baseline, placeholder, {.size = st.size, .color = t.faint()}, inner.w);
        } else {
            if (focused && e.has_selection()) {
                const size_t sel_shift = e.cursor == e.lo() ? (cv.pre_end - cv.pre_begin) : 0;
                const size_t from = to_shown(e.lo() + sel_shift);
                const size_t to = to_shown(e.hi() + sel_shift);
                for (const auto &[left, right] :
                     text_caret::selection_ranges(sh, shown, from, to)) {
                    p_->rect({ox + left * st.size, line_y, (right - left) * st.size, line_h},
                             t.accent.with_alpha(0.35f), 2);
                }
            }
            p_->text_shaped(ox, baseline, shown, sh, st);
            if (pre_end > pre_begin) {
                for (const auto &[left, right] :
                     text_caret::selection_ranges(sh, shown, pre_begin, pre_end)) {
                    p_->rect({ox + left * st.size, baseline + 3, (right - left) * st.size, 1},
                             t.text);
                }
            }
        }
        if (focused) {
            float cx = std::round(ox + x_of(show_caret ? caret : pre_begin,
                                            show_caret ? caret_affinity : CaretAffinity::next));
            double since = now - box.blink;
            if (show_caret && (since > blink_for || std::fmod(since, 2 * blink_half) < blink_half)) {
                p_->rect({cx, line_y, 1, line_h}, t.text);
            }
            if (show_caret && since <= blink_for) {
                wake(box.blink + (std::floor(since / blink_half) + 1) * blink_half);
            }
            text_input.enabled = true;
            text_input.x = static_cast<int>(cx), text_input.y = static_cast<int>(line_y);
            text_input.w = 1, text_input.h = static_cast<int>(line_h);
            text_input.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN |
                (secret ? (LIBLIUI_CORE_TEXT_INPUT_HINT_HIDDEN_TEXT |
                           LIBLIUI_CORE_TEXT_INPUT_HINT_SENSITIVE_DATA)
                        : 0u);
            text_input.content_purpose =
                secret ? LIBLIUI_CORE_TEXT_INPUT_PURPOSE_PASSWORD
                       : LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            text_input.change_cause =
                text_input_external_
                    ? LIBLIUI_CORE_TEXT_INPUT_CAUSE_OTHER
                    : LIBLIUI_CORE_TEXT_INPUT_CAUSE_INPUT_METHOD;
            text_input.field_id = id;
            if (secret) {
                text_input.surrounding.clear();
                text_input.cursor = text_input.anchor = 0;
            } else {
                fill_surrounding(text_input, text, e.cursor, e.anchor);
            }
        }
        pop_clip();

        if (const float ca = anim_zero(sub_id(id, 0xc3), has_clear ? 1.f : 0.f, pace::quick); ca > 0.01f) {
            float ch = anim_zero(sub_id(id, 0xc1), clear.hovered ? 1 : 0, 120);
            p_->icon("circle-x", center(clear_r, 16, 16), t.text_dim.mix(t.text, ch).with_alpha(ca));
        }
        if (const float ka = anim(sub_id(id, 0xc2), !shortcut.empty() && text.empty() && !focused ? 1 : 0, pace::quick); ka > 0.01f && !shortcut.empty()) {
            const float bw = std::max(18.f, std::ceil(p_->measure(shortcut, key_st)) + 10);
            const Rect cap{r.right() - 8 - bw, r.y + (r.h - 18) / 2, bw, 18};
            label(cap, shortcut, {.size = key_st.size, .color = t.faint().with_alpha(ka), .features = key_st.features}, Align::center);
        }
        accessibility_node(id, r,
                          secret ? AccessibleRole::password_text
                                 : AccessibleRole::text_field,
                          placeholder,
                          secret ? std::string_view{} : std::string_view(text));
        if (!secret) {
            accessibility_text(box.edit.cursor, box.edit.anchor);
            const bool has_preedit = cv.pre_end > cv.pre_begin;
            const std::string_view rendered =
                has_preedit ? shown : std::string_view{text};
            std::vector<std::size_t> mapping;
            if (has_preedit) {
                mapping = rendered_to_node_codepoints(
                    text, rendered, cv.pre_begin, cv.pre_end);
            }
            const std::array<TextGeometryLine, 1> geometry{
                TextGeometryLine{.text = rendered,
                                 .start = 0,
                                 .x = inner.x - box.scroll_x,
                                 .y = line_y,
                                 .height = line_h,
                                 .max_width = inner.w,
                                 .align = Align::left}};
            accessibility_text_geometry(text, st, geometry, rendered, mapping);
        }
        if (!shortcut.empty()) {
            accessibility_help_text(shortcut);
        }
        return submitted;
    }

    void Ui::text_area(Id id, Rect r, std::string &text, std::string_view placeholder, bool framed, bool wrap) {
        const Theme &t = *theme_;
        EditBox &box = edits_[id];
        box.seen = frame_;
        std::optional<TextScroll> scroll_request;
        if (!disabled) {
            apply_text_set_request(id, text, box.edit, true);
            box.edit.clamp(text);
            apply_text_selection_request(id, text, box.edit);
            scroll_request = take_text_scroll(id);
        } else {
            box.edit.clamp(text);
        }
        TextStyle st = t.style(type::body, t.text);
        if (text_area_shadow_enabled_ && text_area_shadow_color_.a > 0.0f) {
            st.shadow_color = text_area_shadow_color_;
            st.shadow_offset_x = text_area_shadow_offset_x_;
            st.shadow_offset_y = text_area_shadow_offset_y_;
            st.shadow_blur = text_area_shadow_blur_;
        }
        const float line_h = std::round(st.size * t.area_line_ratio);
        Rect inner = framed ? r.inset(t.area_pad) : r;
        const float line_width = wrap ? inner.w : 1.0e9f;
        auto it = interact(id, r, true, false, false);
        if (it.hovered) {
            cursor = wl::Cursor::text;
        }
        auto hit = [&](float x, float y) {
            const auto &lines = edit_lines(box, text, st.size, line_width);
            size_t row = static_cast<size_t>(std::clamp(std::floor((y - inner.y + box.scroll_y) / line_h), 0.f, static_cast<float>(lines.size() - 1)));
            auto line = std::string_view(text).substr(lines[row].from, lines[row].to - lines[row].from);
            const float local_x = (x - inner.x) / st.size;
            const auto &sh = p_->shape(line, st);
            CaretAffinity affinity = CaretAffinity::next;
            size_t at = lines[row].from +
                        text_caret::offset_at(sh, line, local_x, &affinity,
                                              &p_->fonts());
            box.line_end = at == lines[row].to;
            return TextHit{at, affinity};
        };
        if (it.pressed) {
            focus = id;
            box.blink = now;
            box.preferred_x = -1;
            const TextHit at = hit(it.px, it.py);
            if (it.click_count >= 4) {
                box.edit.select_paragraph(text, at.byte);
                box.line_end = false;
            } else if (it.click_count >= 3) {
                const auto &lines = edit_lines(box, text, st.size, line_width);
                if (!lines.empty()) {
                    const size_t row = static_cast<size_t>(
                        std::clamp(std::floor((it.py - inner.y + box.scroll_y) / line_h), 0.f,
                                   static_cast<float>(lines.size() - 1)));
                    box.edit.anchor = lines[row].from;
                    box.edit.cursor = lines[row].to;
                    box.edit.anchor_affinity = CaretAffinity::next;
                    box.edit.cursor_affinity = CaretAffinity::previous;
                }
                box.line_end = false;
            } else if (it.click_count >= 2 || it.double_clicked) {
                box.edit.select_word(text, at.byte);
                box.line_end = false;
            } else {
                box.edit.move(at.byte, in_->mods & wl::mod_shift, at.affinity);
            }
        } else if (it.held && focus == id) {
            const TextHit at = hit(in_->x, in_->y);
            box.edit.move(at.byte, true, at.affinity);
            box.blink = now;
        }

        bool focused = focus == id && !disabled, submitted = false;
        if (focused) {
            edit_input(id, box, text, submitted, line_width);
        } else {
            box.preedit.clear();
            box.preedit_cursor_end = -1;
            box.preedit_hints.clear();
        }
        focused = focus == id && !disabled;
        box.edit.clamp(text);
        if (framed) {
            float f = anim_zero(sub_id(id, 0xf0), focused ? 1 : 0, pace::quick);
            if (f > 0.01f) {
                p_->rect(r, t.fill(0.9f), t.radius_s(), t.accent.with_alpha(0.75f * f), 1);
            } else {
                p_->rect(r, t.fill(0.9f), t.radius_s());
            }
        }

        const TextEdit &e = box.edit;
        const auto cv = compose_preedit(text, e.cursor, box.preedit, box.preedit_cursor, focused);
        const std::string_view shown = cv.shown;
        const size_t caret = cv.caret, pre_begin = cv.pre_begin, pre_end = cv.pre_end;
        const bool show_caret = cv.show_caret;
        const auto &lines = edit_lines(box, shown, st.size, line_width);
        auto rendered_start = [&](std::size_t raw) {
            raw = std::min(raw, text.size());
            if (pre_end > pre_begin && raw >= pre_begin) {
                raw += pre_end - pre_begin;
            }
            return raw;
        };
        auto rendered_end = [&](std::size_t raw) {
            raw = std::min(raw, text.size());
            if (pre_end > pre_begin && raw > pre_begin) {
                raw += pre_end - pre_begin;
            }
            return raw;
        };
        size_t caret_row = edit_row(lines, caret, box.line_end);
        float caret_top = static_cast<float>(caret_row) * line_h;
        float max_scroll = std::max(0.f, static_cast<float>(lines.size()) * line_h - inner.h);
        if (focused && box.blink == now) {
            if (caret_top < box.scroll_y) {
                box.scroll_y = caret_top;
            } else if (caret_top + line_h > box.scroll_y + inner.h) {
                box.scroll_y = caret_top + line_h - inner.h;
            }
        }
        if (it.hovered && in_->scroll_y != 0) {
            box.scroll_y += in_->scroll_y;
            in_->scroll_y = 0;
            consumed_ = true;
        }
        if (scroll_request) {
            const size_t first = rendered_start(scroll_request->start);
            const size_t last = rendered_end(scroll_request->end);
            const size_t start_row = edit_row(lines, first, false);
            const size_t end_row = edit_row(lines, last, true);
            const float top = static_cast<float>(start_row) * line_h;
            const float bottom = static_cast<float>(end_row + 1) * line_h;
            if (scroll_request->to_point) {
                box.scroll_y = top - (scroll_request->y - inner.y);
            } else {
                switch (scroll_request->type) {
                    case TextScrollType::top_left:
                    case TextScrollType::top_edge:
                        box.scroll_y = top;
                        break;
                    case TextScrollType::bottom_right:
                    case TextScrollType::bottom_edge:
                        box.scroll_y = bottom - inner.h;
                        break;
                    case TextScrollType::left_edge:
                    case TextScrollType::right_edge:
                    case TextScrollType::anywhere:
                        if (top < box.scroll_y) {
                            box.scroll_y = top;
                        } else if (bottom > box.scroll_y + inner.h) {
                            box.scroll_y = bottom - inner.h;
                        }
                        break;
                }
            }
        }
        box.scroll_y = std::clamp(box.scroll_y, 0.f, max_scroll);
        const size_t sel_shift = e.cursor == e.lo() ? (pre_end - pre_begin) : 0;
        const size_t sel_lo = e.lo() + sel_shift, sel_hi = e.hi() + sel_shift;
        float origin = inner.y - box.scroll_y;
        float baseline = (line_h - p_->ascent(st.size) - p_->descent(st.size)) / 2 + p_->ascent(st.size);
        push_clip(inner);
        for (size_t i = 0; i < lines.size(); ++i) {
            float y = origin + static_cast<float>(i) * line_h;
            if (y + line_h < inner.y || y > inner.bottom()) {
                continue;
            }
            const auto &line = lines[i];
            auto part = shown.substr(line.from, line.to - line.from);
            const auto &sh = p_->shape(part, st);
            if (focused && e.has_selection() && sel_lo <= line.to && sel_hi > line.from) {
                const size_t from = sel_lo > line.from ? sel_lo - line.from : 0;
                const size_t to = (sel_hi < line.to ? sel_hi : line.to) - line.from;
                for (const auto &[left, right] :
                     text_caret::selection_ranges(sh, part, from, to)) {
                    p_->rect({inner.x + left * st.size, y, (right - left) * st.size, line_h},
                             t.accent.with_alpha(0.35f), 2);
                }
            }
            if (pre_end > line.from && pre_begin < line.to) {
                const size_t from = pre_begin > line.from ? pre_begin - line.from : 0;
                const size_t to = (pre_end < line.to ? pre_end : line.to) - line.from;
                for (const auto &[left, right] :
                     text_caret::selection_ranges(sh, part, from, to)) {
                    p_->rect({inner.x + left * st.size, y + baseline + 3,
                              (right - left) * st.size, 1},
                             t.text);
                }
            }
            p_->text_shaped(inner.x, y + baseline, part, sh, st);
        }
        if (shown.empty()) {
            p_->text(inner.x, inner.y + baseline, placeholder, {.size = st.size, .color = t.faint()}, inner.w);
        }
        if (focused) {
            const auto &line = lines[caret_row];
            auto part = shown.substr(line.from, line.to - line.from);
            const CaretAffinity caret_affinity =
                cv.pre_begin != cv.pre_end ? CaretAffinity::next : e.cursor_affinity;
            float cx = std::round(inner.x + text_caret::x_at(p_->shape(part, st), part,
                                                             caret - line.from,
                                                             caret_affinity,
                                                             &p_->fonts()) * st.size);
            float cy = origin + caret_top;
            double since = now - box.blink;
            if (show_caret && (since > blink_for || std::fmod(since, 2 * blink_half) < blink_half)) {
                p_->rect({cx, cy, 1, line_h}, t.text);
            }
            if (show_caret && since <= blink_for) {
                wake(box.blink + (std::floor(since / blink_half) + 1) * blink_half);
            }
            text_input.enabled = true;
            text_input.x = static_cast<int>(cx);
            text_input.y = static_cast<int>(std::clamp(cy, inner.y, std::max(inner.y, inner.bottom() - line_h)));
            text_input.w = 1, text_input.h = static_cast<int>(line_h);
            text_input.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN |
                LIBLIUI_CORE_TEXT_INPUT_HINT_MULTILINE;
            text_input.content_purpose =
                LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            text_input.change_cause =
                text_input_external_
                    ? LIBLIUI_CORE_TEXT_INPUT_CAUSE_OTHER
                    : LIBLIUI_CORE_TEXT_INPUT_CAUSE_INPUT_METHOD;
            text_input.field_id = id;
            fill_surrounding(text_input, text, e.cursor, e.anchor);
        }
        pop_clip();
        accessibility_node(id, r, AccessibleRole::text_area, placeholder, text);
        accessibility_text(box.edit.cursor, box.edit.anchor);
        const bool has_preedit = cv.pre_end > cv.pre_begin;
        const std::string_view rendered =
            has_preedit ? shown : std::string_view{text};
        const auto &text_lines = edit_lines(box, rendered, st.size, line_width);
        std::vector<TextGeometryLine> geometry;
        geometry.reserve(text_lines.size());
        for (std::size_t i = 0; i < text_lines.size(); ++i) {
            const EditLine &line = text_lines[i];
            geometry.push_back(TextGeometryLine{
                .text = rendered.substr(line.from, line.to - line.from),
                .start = line.from,
                .x = inner.x,
                .y = inner.y - box.scroll_y + static_cast<float>(i) * line_h,
                .height = line_h,
                .max_width = inner.w,
                .align = Align::left,
            });
        }
        std::vector<std::size_t> mapping;
        if (has_preedit) {
            mapping = rendered_to_node_codepoints(
                text, rendered, cv.pre_begin, cv.pre_end);
        }
        accessibility_text_geometry(text, st, geometry, rendered, mapping);
    }

    Size Ui::measure_text_area(std::string_view text_value, float outer_width, bool framed) {
        const Theme &t = *theme_;
        const TextStyle st = t.style(type::body, t.text);
        const float line_h = std::round(st.size * t.area_line_ratio);
        const float pad = framed ? t.area_pad : 0.0f;
        const float inner_width = std::max(0.0f, outer_width - pad * 2.0f);
        EditBox box;
        const auto &lines = edit_lines(box, text_value, st.size, inner_width);
        return Size{std::max(0.0f, outer_width),
                    static_cast<float>(lines.size()) * line_h + pad * 2.0f};
    }

} // namespace libliui::ui
