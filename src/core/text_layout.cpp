#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <harfbuzz/hb-ot.h>
#include <linebreak.h>

#include "core/utf8.hpp"
#include "libliui/core/text_layout.h"
#include "path_internal.hpp"
#include "text_outline_internal.hpp"
#include "text/bidi.hpp"
#include "text/fonts.hpp"
#include "text/grapheme.hpp"
#include "text/selection.hpp"
#include "text/public_style.hpp"
#include "text/synthetic.hpp"
#include "ui/painter.hpp"

namespace {

using libliui::text::Glyph;
using libliui::text::Shaped;
using libliui::ui::Color;
using libliui::ui::TextStyle;

struct RunStyle {
    TextStyle style;
    bool underline = false;
    bool strikethrough = false;
    bool overline = false;
    std::uint32_t tag = 0;
};

struct Span {
    std::size_t begin = 0;
    std::size_t end = 0;
    RunStyle style;
};

struct SubSpan {
    std::size_t begin = 0;
    std::size_t end = 0;
    RunStyle style;
};

struct Group {
    std::size_t begin = 0;
    std::size_t end = 0;
    float x = 0.0f;
    float width = 0.0f;
    bool rtl = false;
    TextStyle shape_style;
    std::vector<SubSpan> spans;
    Shaped shaped;
};

struct Line {
    std::size_t begin = 0;
    std::size_t end = 0;
    float top = 0.0f;
    float ascent = 0.0f;
    float descent = 0.0f;
    float height = 0.0f;
    float width = 0.0f;
    std::vector<Group> groups;
};

struct BuiltLayout {
    std::vector<Line> lines;
    float width = 0.0f;
    float height = 0.0f;
};

bool valid_style(const libliui_text_style &style) noexcept {
    return libliui::text::public_style::valid(style);
}

RunStyle make_style(const libliui_core_text_run &run) {
    RunStyle result;
    result.style.size = run.style.size;
    result.style.color = Color{run.style.color.r, run.style.color.g,
                               run.style.color.b, run.style.color.a};
    result.style.features =
        libliui::text::public_style::features(run.style);
    result.style.family =
        libliui::text::public_style::family(run.style);
    result.style.face = libliui::text::no_face;
    result.style.line_height =
        libliui::text::public_style::line_height(run.style);
    result.style.letter_spacing =
        libliui::text::public_style::letter_spacing(run.style);
    {
        const libliui_color color =
            libliui::text::public_style::decoration_color(run.style);
        result.style.decoration_color =
            Color{color.r, color.g, color.b, color.a};
        result.style.decoration_thickness =
            libliui::text::public_style::decoration_thickness(run.style);
        result.style.underline_style =
            static_cast<libliui::ui::TextUnderlineStyle>(
                libliui::text::public_style::underline_style(run.style));
    }
    result.underline = (run.style.flags & LIBLIUI_TEXT_STYLE_UNDERLINE) != 0;
    result.strikethrough =
        (run.style.flags & LIBLIUI_TEXT_STYLE_STRIKETHROUGH) != 0;
    result.overline = (run.style.flags & LIBLIUI_TEXT_STYLE_OVERLINE) != 0;
    result.tag = run.tag;
    return result;
}

const Span *span_at(const std::vector<Span> &spans, std::size_t byte) {
    for (const Span &span : spans) {
        if (byte < span.begin) {
            break;
        }
        if (byte < span.end) {
            return &span;
        }
    }
    return nullptr;
}

RunStyle style_at(const std::vector<Span> &spans, std::size_t byte,
                  const RunStyle &fallback) {
    if (const Span *span = span_at(spans, byte)) {
        return span->style;
    }
    return fallback;
}

std::vector<char> line_breaks(std::string_view text) {
    std::vector<char> result(text.size(), LINEBREAK_NOBREAK);
    if (!text.empty()) {
        static const bool initialized = [] {
            init_linebreak();
            return true;
        }();
        (void)initialized;
        set_linebreaks_utf8(reinterpret_cast<const utf8_t *>(text.data()),
                            text.size(), "en", result.data());
    }
    return result;
}

bool allowed_break_after(const std::vector<char> &breaks,
                         std::size_t next_byte) {
    return next_byte > 0 && next_byte < breaks.size() &&
           (breaks[next_byte - 1] == LINEBREAK_ALLOWBREAK ||
            breaks[next_byte - 1] == LINEBREAK_MUSTBREAK);
}

bool quick_single_style_wrap(
    libliui::ui::Painter &painter, std::string_view text,
    const std::vector<Span> &spans, const std::vector<char> &breaks,
    std::size_t begin, std::size_t end, float max_width,
    std::vector<std::size_t> &out_ends) {
    // Estimate line boundaries from one full-paragraph shaping. The caller
    // builds and checks every resulting line before accepting the estimate,
    // so this is an optimization for large single-style paragraphs rather
    // than an alternative layout contract. RTL/visual-order clusters fall
    // back to the exact search below.
    if (spans.size() != 1 || spans[0].begin > begin ||
        spans[0].end < end) {
        return false;
    }
    const RunStyle &run_style = spans[0].style;
    const float size = run_style.style.size;
    const std::string_view paragraph =
        text.substr(begin, end - begin);
    const libliui::text::Shaped &shaped =
        painter.shape(paragraph, run_style.style);
    if (shaped.glyphs.empty()) {
        return false;
    }
    for (std::size_t i = 1; i < shaped.glyphs.size(); ++i) {
        if (shaped.glyphs[i].cluster <
            shaped.glyphs[i - 1].cluster) {
            return false;
        }
    }

    out_ends.clear();
    if (shaped.width * size <= max_width + 1e-4f) {
        out_ends.push_back(end);
        return true;
    }

    const auto &glyphs = shaped.glyphs;
    std::size_t start = 0;
    std::size_t candidate = 0;
    std::uint32_t previous_cluster = glyphs[0].cluster;
    for (std::size_t i = 1; i < glyphs.size(); ++i) {
        const std::uint32_t cluster = glyphs[i].cluster;
        if (cluster != previous_cluster) {
            if (allowed_break_after(breaks, begin + cluster)) {
                candidate = i;
            }
            previous_cluster = cluster;
        }
        const float line_width =
            ((i + 1 < glyphs.size() ? glyphs[i + 1].x : shaped.width) -
             glyphs[start].x) *
            size;
        if (line_width > max_width + 1e-4f && candidate > start) {
            out_ends.push_back(begin + glyphs[candidate].cluster);
            start = candidate;
        }
    }
    out_ends.push_back(end);
    return true;
}

bool same_shaping(const TextStyle &a, const TextStyle &b) noexcept {
    return a.size == b.size && a.features == b.features &&
           a.face == b.face && a.family == b.family &&
           a.line_height == b.line_height &&
           a.letter_spacing == b.letter_spacing;
}

Line build_line(libliui::ui::Painter &painter,
                std::string_view text, const std::vector<Span> &spans,
                std::size_t begin, std::size_t end,
                const RunStyle &fallback) {
    Line line;
    line.begin = begin;
    line.end = end;
    if (begin == end) {
        const RunStyle style = style_at(spans, begin, fallback);
        const float ascent = painter.ascent(style.style);
        const float descent = painter.descent(style.style);
        const float height =
            std::max(ascent + descent, style.style.line_height);
        line.ascent = ascent + (height - ascent - descent) * 0.5f;
        line.descent = height - line.ascent;
        line.height = height;
        return line;
    }

    const std::string_view paragraph = text.substr(begin, end - begin);
    float pen = 0.0f;
    const auto layout_run = [&](std::size_t run_begin,
                                std::size_t run_end, bool rtl,
                                bool plain_ltr) {
        std::vector<Group> logical;
        for (const Span &span : spans) {
            const std::size_t a = std::max(run_begin, span.begin);
            const std::size_t b = std::min(run_end, span.end);
            if (a >= b) {
                continue;
            }
            if (logical.empty() ||
                !same_shaping(logical.back().shape_style, span.style.style)) {
                Group group;
                group.begin = a;
                group.end = b;
                group.rtl = rtl;
                group.shape_style = span.style.style;
                logical.push_back(std::move(group));
            } else {
                logical.back().end = b;
            }
            logical.back().spans.push_back(SubSpan{a, b, span.style});
        }
        if (rtl) {
            std::reverse(logical.begin(), logical.end());
        }
        for (Group &group : logical) {
            const std::string_view piece =
                paragraph.substr(group.begin - begin,
                                 group.end - group.begin);
            // Plain left-to-right text uses the shaper's string cache
            // instead of re-running HarfBuzz for every line and size.
            group.shaped =
                plain_ltr && !rtl
                    ? painter.shape(piece, group.shape_style)
                    : painter.shape_directed(piece, group.shape_style,
                                             rtl);
            group.width = group.shaped.width * group.shape_style.size;
            group.x = pen;
            pen += group.width;
            line.groups.push_back(std::move(group));
        }
    };
    if (!libliui::text::bidi::has_bidi_content(paragraph)) {
        // Plain left-to-right text: one run, no FriBidi analysis and no
        // per-line VisualLine vectors (this is the common UI text case).
        layout_run(begin, end, false, true);
    } else {
        libliui::text::bidi::VisualLine bidi;
        if (auto analyzed = libliui::text::bidi::analyze_line(paragraph)) {
            bidi = std::move(*analyzed);
        } else {
            bidi.runs.push_back({0, paragraph.size(), 0});
            bidi.visual_order.push_back(0);
        }
        for (const std::size_t run_index : bidi.visual_order) {
            if (run_index >= bidi.runs.size()) {
                continue;
            }
            const auto &run = bidi.runs[run_index];
            layout_run(begin + run.begin, begin + run.end,
                       (run.level & 1) != 0, false);
        }
    }

    line.width = pen;
    float ascent = 0.0f;
    float descent = 0.0f;
    float specified_height = 0.0f;
    bool have_style = false;
    for (const Group &group : line.groups) {
        ascent = std::max(ascent, painter.ascent(group.shape_style));
        descent = std::max(descent, painter.descent(group.shape_style));
        specified_height =
            std::max(specified_height, group.shape_style.line_height);
        have_style = true;
    }
    if (!have_style) {
        const RunStyle style = style_at(spans, begin, fallback);
        ascent = painter.ascent(style.style);
        descent = painter.descent(style.style);
        specified_height = style.style.line_height;
    }
    const float height = std::max(ascent + descent, specified_height);
    line.ascent = ascent + (height - ascent - descent) * 0.5f;
    line.descent = height - line.ascent;
    line.height = height;
    return line;
}

std::vector<Line> wrap_paragraph(libliui::ui::Painter &painter,
                                 std::string_view text,
                                 const std::vector<Span> &spans,
                                 const std::vector<char> &breaks,
                                 std::size_t begin, std::size_t end,
                                 float max_width,
                                 const RunStyle &fallback) {
    std::vector<Line> lines;
    if (begin == end) {
        lines.push_back(build_line(painter, text, spans, begin, end, fallback));
        return lines;
    }
    std::vector<std::size_t> candidates;
    // Every allowed break (plus the paragraph end) is a candidate line end.
    // Searching this list with an exponential probe followed by binary
    // search avoids the old O(line length) prefix shaping at every line.
    candidates.reserve(end - begin);
    for (std::size_t candidate = begin + 1; candidate <= end;
         ++candidate) {
        if (candidate < end &&
            !allowed_break_after(breaks, candidate)) {
            continue;
        }
        candidates.push_back(candidate);
    }

    if (end - begin > 512) {
        // One full-paragraph shaping is cheaper than probing many long
        // prefixes. Short lines already benefit from the fit fast path below.
        std::vector<std::size_t> quick_ends;
        if (quick_single_style_wrap(painter, text, spans, breaks, begin,
                                    end, max_width, quick_ends)) {
            std::vector<Line> quick_lines;
            quick_lines.reserve(quick_ends.size());
            std::size_t line_start = begin;
            bool valid = !quick_ends.empty();
            for (const std::size_t line_end : quick_ends) {
                if (line_end <= line_start || line_end > end ||
                    !std::binary_search(candidates.begin(),
                                        candidates.end(), line_end)) {
                    valid = false;
                    break;
                }
                Line line = build_line(painter, text, spans, line_start,
                                       line_end, fallback);
                if (line.width > max_width + 1e-4f) {
                    valid = false;
                    break;
                }
                if (line_end < end) {
                    const auto next = std::upper_bound(
                        candidates.begin(), candidates.end(), line_end);
                    if (next != candidates.end()) {
                        const Line next_line =
                            build_line(painter, text, spans, line_start,
                                       *next, fallback);
                        if (next_line.width <= max_width + 1e-4f) {
                            valid = false;
                            break;
                        }
                    }
                }
                quick_lines.push_back(std::move(line));
                line_start = line_end;
            }
            if (valid && line_start == end) {
                return quick_lines;
            }
        }
    }

    std::size_t start = begin;
    while (start < end) {
        // Most document blocks are short source lines; try them whole before
        // searching individual break candidates.
        if (end - start <= 512) {
            Line whole =
                build_line(painter, text, spans, start, end, fallback);
            if (whole.width <= max_width + 1e-4f) {
                lines.push_back(std::move(whole));
                break;
            }
        }

        const auto first = std::lower_bound(
            candidates.begin(), candidates.end(), start + 1);
        if (first == candidates.end()) {
            break;
        }
        const std::size_t first_index =
            static_cast<std::size_t>(first - candidates.begin());

        Line first_line = build_line(
            painter, text, spans, start, candidates[first_index], fallback);
        if (first_line.width > max_width + 1e-4f) {
            // UAX #14 has no break opportunity inside a long word (URLs,
            // identifiers, pasted tokens). An editor still has to keep such
            // a run inside max_width: fall back to the last grapheme
            // boundary that fits, or one grapheme when even that does not
            // fit, so layout always makes progress without splitting UTF-8.
            const std::size_t limit = candidates[first_index];
            std::size_t fit = start;
            for (std::size_t at =
                     libliui::text::grapheme::next(text, start);
                 at > start && at <= limit;
                 at = libliui::text::grapheme::next(text, at)) {
                Line candidate = build_line(
                    painter, text, spans, start, at, fallback);
                if (candidate.width <= max_width + 1e-4f) {
                    fit = at;
                    if (at == limit) {
                        break;
                    }
                    continue;
                }
                if (fit == start) {
                    fit = at;
                }
                break;
            }
            if (fit == start) {
                fit = std::min(
                    end, libliui::text::grapheme::next(text, start));
                if (fit <= start) {
                    fit = std::min(end, start + 1);
                }
            }
            lines.push_back(
                build_line(painter, text, spans, start, fit, fallback));
            start = fit;
            continue;
        }

        Line best_line = std::move(first_line);
        std::size_t lower = first_index;
        std::size_t upper = candidates.size();
        std::size_t step = 1;
        while (lower + step < candidates.size()) {
            const std::size_t probe = lower + step;
            Line candidate = build_line(
                painter, text, spans, start, candidates[probe], fallback);
            if (candidate.width <= max_width + 1e-4f) {
                lower = probe;
                best_line = std::move(candidate);
                step *= 2;
            } else {
                upper = probe;
                break;
            }
        }
        while (lower + 1 < upper) {
            const std::size_t middle = lower + (upper - lower) / 2;
            Line candidate = build_line(
                painter, text, spans, start, candidates[middle], fallback);
            if (candidate.width <= max_width + 1e-4f) {
                lower = middle;
                best_line = std::move(candidate);
            } else {
                upper = middle;
            }
        }
        lines.push_back(std::move(best_line));
        start = candidates[lower];
    }
    return lines;
}

BuiltLayout build_layout(libliui::ui::Painter &painter,
                         std::string_view text,
                         const std::vector<Span> &spans,
                         float max_width, const RunStyle &fallback) {
    BuiltLayout result;
    const std::vector<char> breaks = line_breaks(text);
    std::size_t paragraph_begin = 0;
    while (true) {
        const std::size_t newline = text.find('\n', paragraph_begin);
        const std::size_t paragraph_end =
            newline == std::string_view::npos ? text.size() : newline;
        std::vector<Line> paragraph_lines = wrap_paragraph(
            painter, text, spans, breaks, paragraph_begin, paragraph_end,
            max_width, fallback);
        for (Line &line : paragraph_lines) {
            line.top = result.height;
            result.height += line.height;
            result.width = std::max(result.width, line.width);
            result.lines.push_back(std::move(line));
        }
        if (newline == std::string_view::npos) {
            break;
        }
        paragraph_begin = newline + 1;
    }
    return result;
}

std::uint64_t mix_layout_bytes(std::uint64_t hash, const void *data,
                               std::size_t size) {
    const auto *bytes = static_cast<const unsigned char *>(data);
    for (std::size_t index = 0; index < size; ++index) {
        hash ^= bytes[index];
        hash *= 1099511628211ull;
    }
    return hash;
}

template <typename T>
std::uint64_t mix_layout_value(std::uint64_t hash, const T &value) {
    return mix_layout_bytes(hash, &value, sizeof(value));
}

std::uint64_t mix_layout_style(std::uint64_t hash, const TextStyle &style) {
    hash = mix_layout_value(hash, style.size);
    hash = mix_layout_value(hash, style.color.r);
    hash = mix_layout_value(hash, style.color.g);
    hash = mix_layout_value(hash, style.color.b);
    hash = mix_layout_value(hash, style.color.a);
    hash = mix_layout_value(hash, style.features);
    hash = mix_layout_value(hash, style.silhouette);
    hash = mix_layout_value(hash, style.face);
    hash = mix_layout_value(hash, style.line_height);
    hash = mix_layout_value(hash, style.letter_spacing);
    hash = mix_layout_value(hash, style.decoration_color.r);
    hash = mix_layout_value(hash, style.decoration_color.g);
    hash = mix_layout_value(hash, style.decoration_color.b);
    hash = mix_layout_value(hash, style.decoration_color.a);
    hash = mix_layout_value(hash, style.decoration_thickness);
    const std::uint64_t family_size = style.family.size();
    hash = mix_layout_value(hash, family_size);
    if (!style.family.empty()) {
        hash = mix_layout_bytes(hash, style.family.data(),
                                style.family.size());
    }
    hash = mix_layout_value(hash, style.shadow_color.r);
    hash = mix_layout_value(hash, style.shadow_color.g);
    hash = mix_layout_value(hash, style.shadow_color.b);
    hash = mix_layout_value(hash, style.shadow_color.a);
    hash = mix_layout_value(hash, style.shadow_offset_x);
    hash = mix_layout_value(hash, style.shadow_offset_y);
    hash = mix_layout_value(hash, style.shadow_blur);
    return hash;
}

std::uint64_t mix_layout_run_style(std::uint64_t hash, const RunStyle &style) {
    hash = mix_layout_style(hash, style.style);
    hash = mix_layout_value(hash, style.underline);
    hash = mix_layout_value(hash, style.strikethrough);
    hash = mix_layout_value(hash, style.overline);
    hash = mix_layout_value(hash, style.tag);
    return hash;
}

bool same_layout_style(const TextStyle &a, const TextStyle &b) {
    return a.size == b.size && a.color == b.color &&
           a.features == b.features && a.silhouette == b.silhouette &&
           a.face == b.face && a.family == b.family &&
           a.line_height == b.line_height &&
           a.letter_spacing == b.letter_spacing &&
           a.decoration_color == b.decoration_color &&
           a.decoration_thickness == b.decoration_thickness &&
           a.shadow_color == b.shadow_color &&
           a.shadow_offset_x == b.shadow_offset_x &&
           a.shadow_offset_y == b.shadow_offset_y &&
           a.shadow_blur == b.shadow_blur;
}

bool same_layout_run_style(const RunStyle &a, const RunStyle &b) {
    return same_layout_style(a.style, b.style) &&
           a.underline == b.underline &&
           a.strikethrough == b.strikethrough &&
           a.overline == b.overline && a.tag == b.tag;
}

std::uint64_t layout_cache_hash(libliui::ui::Painter &painter,
                                std::string_view text,
                                const std::vector<Span> &spans,
                                float max_width, const RunStyle &fallback) {
    // Bump when layout semantics or the hashed field set change.
    const std::uint32_t version = 3;
    std::uint64_t hash = 1469598103934665603ull;
    hash = mix_layout_value(hash, version);
    hash = mix_layout_value(hash, painter.fonts().instance_id());
    hash = mix_layout_value(hash, max_width);
    const std::uint64_t text_size = text.size();
    hash = mix_layout_value(hash, text_size);
    if (!text.empty()) {
        hash = mix_layout_bytes(hash, text.data(), text.size());
    }
    hash = mix_layout_run_style(hash, fallback);
    const std::uint64_t span_count = spans.size();
    hash = mix_layout_value(hash, span_count);
    for (const Span &span : spans) {
        hash = mix_layout_value(hash, static_cast<std::uint64_t>(span.begin));
        hash = mix_layout_value(hash, static_cast<std::uint64_t>(span.end));
        hash = mix_layout_run_style(hash, span.style);
    }
    return hash;
}

struct LayoutCacheEntry {
    // The full key is kept alongside the hash bucket for collision-safe
    // comparison; lookups never copy the text into a key string.
    std::string text;
    std::vector<Span> spans;
    RunStyle fallback;
    float max_width = 0.0f;
    std::uint32_t fonts_id = 0;
    std::uint64_t stamp = 0;
    std::unique_ptr<BuiltLayout> layout;

    bool matches(std::string_view other_text,
                 const std::vector<Span> &other_spans, float other_width,
                 const RunStyle &other_fallback,
                 std::uint32_t other_fonts) const {
        if (fonts_id != other_fonts || max_width != other_width ||
            text != other_text || spans.size() != other_spans.size() ||
            !same_layout_run_style(fallback, other_fallback)) {
            return false;
        }
        for (std::size_t index = 0; index < spans.size(); ++index) {
            const Span &left = spans[index];
            const Span &right = other_spans[index];
            if (left.begin != right.begin || left.end != right.end ||
                !same_layout_run_style(left.style, right.style)) {
                return false;
            }
        }
        return true;
    }
};

// The returned reference is valid for the current API call; no text layout
// function performs a nested lookup that could evict it. The cache is
// thread-local and hash-keyed (no per-call key-string copy). One view's
// blocks easily exceed the old 16-entry cap, which made every frame re-run
// line breaking and shaping on all visible text.
const BuiltLayout &cached_layout(libliui::ui::Painter &painter,
                                 std::string_view text,
                                 const std::vector<Span> &spans,
                                 float max_width,
                                 const RunStyle &fallback) {
    constexpr std::size_t kLayoutCacheLimit = 1024;
    thread_local std::unordered_map<std::uint64_t,
                                    std::vector<LayoutCacheEntry>>
        cache;
    thread_local std::size_t entry_count = 0;
    thread_local std::uint64_t stamp_clock = 0;
    const std::uint32_t fonts_id = painter.fonts().instance_id();
    const std::uint64_t hash =
        layout_cache_hash(painter, text, spans, max_width, fallback);
    auto found = cache.find(hash);
    if (found != cache.end()) {
        for (LayoutCacheEntry &entry : found->second) {
            if (!entry.matches(text, spans, max_width, fallback,
                               fonts_id)) {
                continue;
            }
            entry.stamp = ++stamp_clock;
            return *entry.layout;
        }
    }
    auto layout = std::make_unique<BuiltLayout>(
        build_layout(painter, text, spans, max_width, fallback));
    const BuiltLayout *result = layout.get();
    if (entry_count >= kLayoutCacheLimit) {
        // Evict the least recently used entry across all hash buckets.
        std::uint64_t oldest_stamp =
            std::numeric_limits<std::uint64_t>::max();
        std::uint64_t oldest_hash = 0;
        std::size_t oldest_index = 0;
        for (const auto &[bucket_hash, bucket] : cache) {
            for (std::size_t index = 0; index < bucket.size(); ++index) {
                if (bucket[index].stamp < oldest_stamp) {
                    oldest_stamp = bucket[index].stamp;
                    oldest_hash = bucket_hash;
                    oldest_index = index;
                }
            }
        }
        auto bucket = cache.find(oldest_hash);
        if (bucket != cache.end() &&
            oldest_index < bucket->second.size()) {
            bucket->second.erase(
                bucket->second.begin() +
                static_cast<std::ptrdiff_t>(oldest_index));
            --entry_count;
            if (bucket->second.empty()) {
                cache.erase(bucket);
            }
        }
    }
    LayoutCacheEntry entry;
    entry.text.assign(text.data(), text.size());
    entry.spans = spans;
    entry.fallback = fallback;
    entry.max_width = max_width;
    entry.fonts_id = fonts_id;
    entry.stamp = ++stamp_clock;
    entry.layout = std::move(layout);
    cache[hash].push_back(std::move(entry));
    ++entry_count;
    return *result;
}

std::vector<std::size_t> group_grapheme_boundaries(
    std::string_view text, std::size_t begin, std::size_t end) {
    std::vector<std::size_t> boundaries;
    if (begin >= end || end > text.size()) {
        return boundaries;
    }
    for (std::size_t at = libliui::text::grapheme::next(text, begin);
         at > begin && at < end;
         at = libliui::text::grapheme::next(text, at)) {
        boundaries.push_back(at);
    }
    return boundaries;
}

std::optional<float> group_font_caret_x(
    const Group &group, std::string_view piece, std::size_t glyph_first,
    std::size_t glyph_next, std::uint32_t cluster,
    std::uint32_t cluster_end, float left, float right, std::size_t byte,
    libliui::text::Fonts *fonts) {
    if (fonts == nullptr || glyph_next != glyph_first + 1 ||
        byte <= cluster || byte >= cluster_end) {
        return std::nullopt;
    }
    const auto boundaries =
        group_grapheme_boundaries(piece, cluster, cluster_end);
    if (boundaries.empty()) {
        return std::nullopt;
    }
    const libliui::text::Glyph &glyph = group.shaped.glyphs[glyph_first];
    libliui::text::Face &face = fonts->face(glyph.face);
    if (face.hb == nullptr) {
        return std::nullopt;
    }
    const hb_direction_t direction =
        group.rtl ? HB_DIRECTION_RTL : HB_DIRECTION_LTR;
    unsigned capacity = 0;
    const unsigned total = hb_ot_layout_get_ligature_carets(
        face.hb, direction, glyph.gid, 0, &capacity, nullptr);
    if (total == 0) {
        return std::nullopt;
    }
    std::vector<hb_position_t> raw(total);
    capacity = total;
    hb_ot_layout_get_ligature_carets(face.hb, direction, glyph.gid, 0,
                                     &capacity, raw.data());
    const float scale =
        1.0f / (face.upem > 0.0f ? face.upem : 1000.0f);
    const float width = right - left;
    float previous = 0.0f;
    for (const hb_position_t position : raw) {
        const float caret = static_cast<float>(position) * scale;
        if (width <= 0.0f || caret < previous || caret > width + 0.001f) {
            return std::nullopt;
        }
        previous = caret;
    }
    if (raw.size() != boundaries.size()) {
        return std::nullopt;
    }
    const auto it = std::ranges::find(boundaries, byte);
    if (it == boundaries.end()) {
        return std::nullopt;
    }
    const std::size_t index =
        static_cast<std::size_t>(it - boundaries.begin());
    const std::size_t caret_index =
        group.rtl ? boundaries.size() - 1 - index : index;
    return left + static_cast<float>(raw[caret_index]) *
                      scale;
}

float group_caret_x(const Group &group, std::string_view line_text,
                    std::size_t byte, libliui::text::Fonts *fonts) {
    if (byte <= group.begin) {
        return group.rtl ? group.x + group.width : group.x;
    }
    if (byte >= group.end) {
        return group.rtl ? group.x : group.x + group.width;
    }
    const std::string_view piece =
        line_text.substr(group.begin, group.end - group.begin);
    const std::size_t local = byte - group.begin;
    const auto &glyphs = group.shaped.glyphs;
    const float size = group.shape_style.size;
    const float end_em = group.shaped.width;
    if (glyphs.empty()) {
        return group.x;
    }
    if (!group.rtl) {
        for (std::size_t i = 0; i < glyphs.size();) {
            std::size_t next = i + 1;
            while (next < glyphs.size() &&
                   glyphs[next].cluster == glyphs[i].cluster) {
                ++next;
            }
            const std::uint32_t cluster = glyphs[i].cluster;
            const std::uint32_t cluster_end =
                next < glyphs.size() ? glyphs[next].cluster
                                     : static_cast<std::uint32_t>(piece.size());
            const float left = glyphs[i].x;
            const float right =
                next < glyphs.size() ? glyphs[next].x : end_em;
            if (local >= cluster && local < cluster_end) {
                if (const auto caret = group_font_caret_x(
                        group, piece, i, next, cluster, cluster_end, left,
                        right, local, fonts)) {
                    return group.x + *caret * size;
                }
                const float fraction =
                    static_cast<float>(local - cluster) /
                    static_cast<float>(cluster_end - cluster);
                return group.x + (left + fraction * (right - left)) * size;
            }
            i = next;
        }
        return group.x + end_em * size;
    }
    std::size_t previous_group = 0;
    bool have_previous = false;
    for (std::size_t i = 0; i < glyphs.size();) {
        std::size_t next = i + 1;
        while (next < glyphs.size() &&
               glyphs[next].cluster == glyphs[i].cluster) {
            ++next;
        }
        const std::uint32_t cluster = glyphs[i].cluster;
        const std::uint32_t cluster_end =
            have_previous
                ? glyphs[previous_group].cluster
                : static_cast<std::uint32_t>(piece.size());
        const float left = glyphs[i].x;
        const float right = next < glyphs.size() ? glyphs[next].x : end_em;
        if (local >= cluster && local < cluster_end) {
            if (const auto caret = group_font_caret_x(
                    group, piece, i, next, cluster, cluster_end, left,
                    right, local, fonts)) {
                return group.x + *caret * size;
            }
            const float fraction =
                static_cast<float>(local - cluster) /
                static_cast<float>(cluster_end - cluster);
            return group.x +
                   (right - fraction * (right - left)) * size;
        }
        have_previous = true;
        previous_group = i;
        i = next;
    }
    return group.x;
}

std::size_t caret_group(const Line &line, std::size_t byte, bool previous) {
    if (line.groups.empty()) {
        return line.groups.size();
    }
    std::size_t probe = byte;
    if (previous) {
        if (byte > line.begin) {
            probe = byte - 1;
        }
    } else if (byte >= line.end && line.end > line.begin) {
        probe = byte - 1;
    }
    for (std::size_t i = 0; i < line.groups.size(); ++i) {
        if (probe >= line.groups[i].begin &&
            probe < line.groups[i].end) {
            return i;
        }
    }
    if (previous) {
        return 0;
    }
    return line.groups.size() - 1;
}

std::size_t caret_line(const BuiltLayout &layout, std::size_t byte,
                       bool previous) {
    if (layout.lines.empty()) {
        return 0;
    }
    for (std::size_t i = 0; i < layout.lines.size(); ++i) {
        const Line &line = layout.lines[i];
        if (byte < line.end) {
            return i;
        }
        if (byte == line.end) {
            const bool soft = i + 1 < layout.lines.size() &&
                              layout.lines[i + 1].begin == line.end;
            if (soft && !previous) {
                return i + 1;
            }
            return i;
        }
    }
    return layout.lines.size() - 1;
}

bool valid_affinity(std::uint32_t affinity) noexcept {
    return affinity == LIBLIUI_CORE_TEXT_AFFINITY_NEXT ||
           affinity == LIBLIUI_CORE_TEXT_AFFINITY_PREVIOUS;
}

struct ParsedRuns {
    // borrows the single run's bytes (or the scratch buffer for multi-run
    // input); valid until the next parse_runs call on the same thread.
    std::string_view text;
    std::vector<Span> spans;
    RunStyle fallback;
};

// One document block is nearly always a single run. Borrowing its bytes
// directly avoids a std::string allocation + copy of the whole line for
// every measure/hit-test/draw call; multiple runs are concatenated into a
// reusable thread-local scratch buffer.
bool parse_runs(const libliui_core_text_run *runs, std::uint32_t run_count,
                ParsedRuns &parsed, std::string &scratch) {
    if (runs == nullptr || run_count == 0) {
        return false;
    }
    parsed.spans.clear();
    if (run_count == 1) {
        const libliui_core_text_run &run = runs[0];
        if (run.struct_size < sizeof(run) || !valid_style(run.style) ||
            (run.utf8_length != 0 && run.utf8 == nullptr)) {
            return false;
        }
        parsed.fallback = make_style(run);
        parsed.text = std::string_view();
        if (run.utf8_length != 0) {
            parsed.text = std::string_view(run.utf8, run.utf8_length);
            parsed.spans.push_back(
                Span{0, parsed.text.size(), make_style(run)});
        }
        return true;
    }
    scratch.clear();
    for (std::uint32_t i = 0; i < run_count; ++i) {
        const libliui_core_text_run &run = runs[i];
        if (run.struct_size < sizeof(run) || !valid_style(run.style) ||
            (run.utf8_length != 0 && run.utf8 == nullptr)) {
            return false;
        }
        if (i == 0) {
            parsed.fallback = make_style(run);
        }
        if (run.utf8_length == 0) {
            continue;
        }
        if (scratch.size() >
            std::numeric_limits<std::uint32_t>::max() - run.utf8_length) {
            return false;
        }
        const std::size_t begin = scratch.size();
        scratch.append(run.utf8, run.utf8_length);
        parsed.spans.push_back(
            Span{begin, scratch.size(), make_style(run)});
    }
    parsed.text = scratch;
    return true;
}

std::string &parse_runs_scratch() {
    thread_local std::string scratch;
    return scratch;
}

bool valid_canvas(libliui_core_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->active && canvas->painter != nullptr;
}

bool write_layout(const BuiltLayout &layout,
                  libliui_core_text_layout *out) noexcept {
    if (out == nullptr || out->struct_size < sizeof(*out)) {
        return false;
    }
    out->width = layout.width;
    out->height = layout.height;
    out->line_count = static_cast<std::uint32_t>(layout.lines.size());
    return true;
}

bool emit_lines(const BuiltLayout &layout,
                libliui_core_text_line_fn on_line, void *userdata) {
    if (on_line == nullptr) {
        return false;
    }
    for (const Line &line : layout.lines) {
        if (line.begin > std::numeric_limits<std::uint32_t>::max() ||
            line.end > std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }
        libliui_core_text_line output{};
        output.struct_size = sizeof(output);
        output.rect = libliui_rect{0.0f, line.top, line.width, line.height};
        output.baseline = line.top + line.ascent;
        output.begin_byte = static_cast<std::uint32_t>(line.begin);
        output.end_byte = static_cast<std::uint32_t>(line.end);
        on_line(userdata, &output);
    }
    return true;
}

template <typename Fn>
libliui_result guarded(Fn &&fn) {
    try {
        return fn();
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

struct GlyphOutlineContext {
    libliui::geom::Path *path = nullptr;
    double pen_x = 0.0;
    double baseline = 0.0;
    double scale = 1.0;
    bool open = false;
    bool failed = false;
};

libliui::geom::Point outline_point(const FT_Vector &vector,
                                   const GlyphOutlineContext &context) {
    return libliui::geom::Point{
        context.pen_x + static_cast<double>(vector.x) * context.scale,
        context.baseline - static_cast<double>(vector.y) * context.scale};
}

bool close_outline_contour(GlyphOutlineContext &context) {
    if (!context.open) {
        return true;
    }
    if (!context.path->close()) {
        context.failed = true;
        return false;
    }
    context.open = false;
    return true;
}

int outline_move_to(const FT_Vector *to, void *user) {
    auto &context = *static_cast<GlyphOutlineContext *>(user);
    if (!close_outline_contour(context)) {
        return 1;
    }
    const auto point = outline_point(*to, context);
    if (!context.path->move_to(point.x, point.y)) {
        context.failed = true;
        return 1;
    }
    context.open = true;
    return 0;
}

int outline_line_to(const FT_Vector *to, void *user) {
    auto &context = *static_cast<GlyphOutlineContext *>(user);
    if (!context.open) {
        return 1;
    }
    const auto point = outline_point(*to, context);
    if (!context.path->line_to(point.x, point.y)) {
        context.failed = true;
        return 1;
    }
    return 0;
}

int outline_conic_to(const FT_Vector *control, const FT_Vector *to,
                     void *user) {
    auto &context = *static_cast<GlyphOutlineContext *>(user);
    if (!context.open) {
        return 1;
    }
    const auto c = outline_point(*control, context);
    const auto point = outline_point(*to, context);
    if (!context.path->quad_to(c.x, c.y, point.x, point.y)) {
        context.failed = true;
        return 1;
    }
    return 0;
}

int outline_cubic_to(const FT_Vector *control1, const FT_Vector *control2,
                     const FT_Vector *to, void *user) {
    auto &context = *static_cast<GlyphOutlineContext *>(user);
    if (!context.open) {
        return 1;
    }
    const auto c1 = outline_point(*control1, context);
    const auto c2 = outline_point(*control2, context);
    const auto point = outline_point(*to, context);
    if (!context.path->cubic_to(c1.x, c1.y, c2.x, c2.y, point.x,
                                point.y)) {
        context.failed = true;
        return 1;
    }
    return 0;
}

bool load_outline_glyph(libliui::ui::Painter &painter, const Glyph &glyph,
                        float size, std::uint8_t features, bool &unsupported,
                        FT_GlyphSlot &slot, float &scale) {
    auto &face = painter.fonts().face(glyph.face);
    if (face.color || face.ft == nullptr || face.upem <= 0.0f ||
        FT_Load_Glyph(face.ft, glyph.gid,
                      FT_LOAD_NO_SCALE | FT_LOAD_NO_BITMAP |
                          FT_LOAD_NO_HINTING) != 0) {
        unsupported = true;
        return false;
    }
    slot = face.ft->glyph;
    if (slot == nullptr || slot->format != FT_GLYPH_FORMAT_OUTLINE) {
        unsupported = true;
        return false;
    }
    const std::uint8_t synthetic =
        painter.fonts().synthetic_style(glyph.face, features);
    libliui::text::apply_synthetic_shear(slot->outline, synthetic);
    if ((synthetic & libliui::text::synthetic_bold) != 0) {
        FT_Outline_Embolden(
            &slot->outline,
            static_cast<FT_Pos>(std::max(1.0f, face.upem / 24.0f)));
    }
    scale = size / face.upem;
    return true;
}

int outline_probe_move_to(const FT_Vector *, void *) {
    return 0;
}

int outline_probe_line_to(const FT_Vector *, void *) {
    return 0;
}

int outline_probe_conic_to(const FT_Vector *, const FT_Vector *, void *) {
    return 0;
}

int outline_probe_cubic_to(const FT_Vector *, const FT_Vector *,
                           const FT_Vector *, void *) {
    return 0;
}

bool glyph_outline_supported(libliui::ui::Painter &painter,
                             const Glyph &glyph, float size,
                             std::uint8_t features) {
    bool unsupported = false;
    FT_GlyphSlot slot = nullptr;
    float scale = 0.0f;
    if (!load_outline_glyph(painter, glyph, size, features, unsupported, slot,
                            scale)) {
        return false;
    }
    (void)scale;
    FT_Outline_Funcs functions{};
    functions.move_to = outline_probe_move_to;
    functions.line_to = outline_probe_line_to;
    functions.conic_to = outline_probe_conic_to;
    functions.cubic_to = outline_probe_cubic_to;
    return FT_Outline_Decompose(&slot->outline, &functions, nullptr) == 0;
}

bool layout_outline_supported(libliui::ui::Painter &painter,
                              const BuiltLayout &layout) {
    for (const Line &line : layout.lines) {
        for (const Group &group : line.groups) {
            const float size = group.shape_style.size;
            for (const Glyph &glyph : group.shaped.glyphs) {
                if (!glyph_outline_supported(
                        painter, glyph, size, group.shape_style.features)) {
                    return false;
                }
            }
        }
    }
    return true;
}

bool append_glyph_outline(libliui::geom::Path &path,
                          libliui::ui::Painter &painter,
                          const Glyph &glyph, double pen_x, double baseline,
                          float size, std::uint8_t features,
                          bool &unsupported) {
    FT_GlyphSlot slot = nullptr;
    float scale = 0.0f;
    if (!load_outline_glyph(painter, glyph, size, features, unsupported, slot,
                            scale)) {
        return false;
    }
    GlyphOutlineContext context;
    context.path = &path;
    context.pen_x = pen_x;
    context.baseline = baseline;
    context.scale = scale;
    FT_Outline_Funcs functions{};
    functions.move_to = outline_move_to;
    functions.line_to = outline_line_to;
    functions.conic_to = outline_conic_to;
    functions.cubic_to = outline_cubic_to;
    if (FT_Outline_Decompose(&slot->outline, &functions, &context) != 0 ||
        !close_outline_contour(context) || context.failed) {
        if (!context.failed) {
            unsupported = true;
        }
        return false;
    }
    return true;
}

bool append_layout_outline(libliui::geom::Path &path,
                           libliui::ui::Painter &painter,
                           const BuiltLayout &layout, float x, float y,
                           bool &unsupported) {
    for (const Line &line : layout.lines) {
        const float baseline = y + line.top + line.ascent;
        for (const Group &group : line.groups) {
            const float size = group.shape_style.size;
            const float group_x = x + group.x;
            for (const Glyph &glyph : group.shaped.glyphs) {
                if (!append_glyph_outline(
                        path, painter, glyph,
                        group_x + glyph.x * size, baseline, size,
                        group.shape_style.features, unsupported)) {
                    return false;
                }
            }
        }
    }
    return true;
}

} // namespace

namespace libliui::core::detail {
libliui_result outline_text_runs(libliui_core_canvas *canvas, float x, float y,
                                 const libliui_core_text_run *runs,
                                 std::uint32_t run_count, float max_width,
                                 libliui_core_path *out_path) {
    if (!valid_canvas(canvas) || out_path == nullptr ||
        !std::isfinite(x) || !std::isfinite(y) ||
        !std::isfinite(max_width) || max_width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        ParsedRuns parsed;
        if (!parse_runs(runs, run_count, parsed, parse_runs_scratch())) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const BuiltLayout &layout = cached_layout(
            *canvas->painter, parsed.text, parsed.spans, max_width,
            parsed.fallback);
        libliui::geom::Path outline;
        outline.set_fill_rule(libliui::geom::FillRule::non_zero);
        bool unsupported = false;
        if (!append_layout_outline(outline, *canvas->painter, layout, x, y,
                                   unsupported)) {
            return unsupported ? LIBLIUI_RESULT_UNSUPPORTED
                               : LIBLIUI_RESULT_INTERNAL;
        }
        out_path->path = std::move(outline);
        return LIBLIUI_RESULT_OK;
    });
}

libliui_result outline_text_runs_supported(
    libliui_core_canvas *canvas, const libliui_core_text_run *runs,
    std::uint32_t run_count, float max_width, bool *out_supported) {
    if (!valid_canvas(canvas) || out_supported == nullptr ||
        !std::isfinite(max_width) || max_width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        ParsedRuns parsed;
        if (!parse_runs(runs, run_count, parsed, parse_runs_scratch())) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const BuiltLayout &layout = cached_layout(
            *canvas->painter, parsed.text, parsed.spans, max_width,
            parsed.fallback);
        *out_supported = layout_outline_supported(*canvas->painter, layout);
        return LIBLIUI_RESULT_OK;
    });
}
} // namespace libliui::core::detail

extern "C" libliui_result
libliui_core_canvas_measure_text_runs(libliui_core_canvas *canvas,
                                      const libliui_core_text_run *runs,
                                      std::uint32_t run_count, float max_width,
                                      libliui_core_text_layout *out_layout) {
    if (!valid_canvas(canvas) || out_layout == nullptr ||
        out_layout->struct_size < sizeof(*out_layout) ||
        !std::isfinite(max_width) || max_width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        ParsedRuns parsed;
        if (!parse_runs(runs, run_count, parsed, parse_runs_scratch())) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const BuiltLayout &layout = cached_layout(
            *canvas->painter, parsed.text, parsed.spans, max_width,
            parsed.fallback);
        if (!write_layout(layout, out_layout)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_core_canvas_text_runs_lines(
    libliui_core_canvas *canvas, const libliui_core_text_run *runs,
    std::uint32_t run_count, float max_width,
    libliui_core_text_line_fn on_line, void *userdata) {
    if (!valid_canvas(canvas) || on_line == nullptr ||
        !std::isfinite(max_width) || max_width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        ParsedRuns parsed;
        if (!parse_runs(runs, run_count, parsed, parse_runs_scratch())) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const BuiltLayout &layout = cached_layout(
            *canvas->painter, parsed.text, parsed.spans, max_width,
            parsed.fallback);
        if (!emit_lines(layout, on_line, userdata)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_core_canvas_draw_text_runs(libliui_core_canvas *canvas, float x,
                                   float y,
                                   const libliui_core_text_run *runs,
                                   std::uint32_t run_count, float max_width,
                                   libliui_core_text_layout *out_layout) {
    if (!valid_canvas(canvas) || out_layout == nullptr ||
        out_layout->struct_size < sizeof(*out_layout) ||
        !std::isfinite(x) || !std::isfinite(y) ||
        !std::isfinite(max_width) || max_width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        ParsedRuns parsed;
        if (!parse_runs(runs, run_count, parsed, parse_runs_scratch())) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const BuiltLayout &layout = cached_layout(
            *canvas->painter, parsed.text, parsed.spans, max_width,
            parsed.fallback);
        for (const Line &line : layout.lines) {
            const float baseline = y + line.top + line.ascent;
            for (const Group &group : line.groups) {
                const float group_x = x + group.x;
                std::size_t first = 0;
                while (first < group.shaped.glyphs.size()) {
                    const Glyph &glyph = group.shaped.glyphs[first];
                    const std::size_t byte = group.begin + glyph.cluster;
                    const SubSpan *span = nullptr;
                    for (const SubSpan &sub : group.spans) {
                        if (byte >= sub.begin && byte < sub.end) {
                            span = &sub;
                            break;
                        }
                    }
                    if (span == nullptr) {
                        ++first;
                        continue;
                    }
                    std::size_t last = first + 1;
                    while (last < group.shaped.glyphs.size()) {
                        const std::size_t next_byte =
                            group.begin + group.shaped.glyphs[last].cluster;
                        const SubSpan *next_span = nullptr;
                        for (const SubSpan &sub : group.spans) {
                            if (next_byte >= sub.begin &&
                                next_byte < sub.end) {
                                next_span = &sub;
                                break;
                            }
                        }
                        if (next_span == nullptr ||
                            next_span->style.tag != span->style.tag ||
                            next_span->style.underline !=
                                span->style.underline ||
                            next_span->style.strikethrough !=
                                span->style.strikethrough ||
                            next_span->style.overline !=
                                span->style.overline ||
                            next_span->style.style.color.r !=
                                span->style.style.color.r ||
                            next_span->style.style.color.g !=
                                span->style.style.color.g ||
                            next_span->style.style.color.b !=
                                span->style.style.color.b ||
                            next_span->style.style.color.a !=
                                span->style.style.color.a ||
                            next_span->style.style.decoration_color !=
                                span->style.style.decoration_color ||
                            next_span->style.style.decoration_thickness !=
                                span->style.style.decoration_thickness ||
                            next_span->style.style.underline_style !=
                                span->style.style.underline_style) {

                            break;
                        }
                        ++last;
                    }
                    TextStyle style = span->style.style;
                    canvas->painter->glyphs_range(
                        group.shaped, first, last - first, group_x, baseline,
                        style);
                    if (span->style.underline ||
                        span->style.strikethrough ||
                        span->style.overline) {
                        const float x0 =
                            group_x + group.shaped.glyphs[first].x * style.size;
                        const float x1 =
                            group_x +
                            (last < group.shaped.glyphs.size()
                                 ? group.shaped.glyphs[last].x
                                 : group.shaped.width) *
                                style.size;
                        canvas->painter->text_decorations(
                            x0, x1, baseline, style, span->style.underline,
                            span->style.strikethrough,
                            span->style.overline,
                            group.shaped.glyphs[first].face);
                    }
                    first = last;
                }
            }
        }
        if (!write_layout(layout, out_layout)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_core_canvas_hit_test_text_runs(libliui_core_canvas *canvas,
                                       const libliui_core_text_run *runs,
                                       std::uint32_t run_count, float max_width,
                                       float x, float y, bool *out_hit,
                                       std::uint32_t *out_tag) {
    if (!valid_canvas(canvas) || out_hit == nullptr || out_tag == nullptr ||
        !std::isfinite(max_width) || max_width <= 0.0f ||
        !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        ParsedRuns parsed;
        if (!parse_runs(runs, run_count, parsed, parse_runs_scratch())) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const BuiltLayout &layout = cached_layout(
            *canvas->painter, parsed.text, parsed.spans, max_width,
            parsed.fallback);
        *out_hit = false;
        *out_tag = 0;
        for (const Line &line : layout.lines) {
            if (y < line.top || y >= line.top + line.height) {
                continue;
            }
            const float baseline = line.top + line.ascent;
            (void)baseline;
            for (const Group &group : line.groups) {
                std::size_t first = 0;
                while (first < group.shaped.glyphs.size()) {
                    const Glyph &glyph = group.shaped.glyphs[first];
                    const std::size_t byte = group.begin + glyph.cluster;
                    const SubSpan *span = nullptr;
                    for (const SubSpan &sub : group.spans) {
                        if (byte >= sub.begin && byte < sub.end) {
                            span = &sub;
                            break;
                        }
                    }
                    if (span == nullptr) {
                        ++first;
                        continue;
                    }
                    std::size_t last = first + 1;
                    while (last < group.shaped.glyphs.size()) {
                        const std::size_t next_byte =
                            group.begin + group.shaped.glyphs[last].cluster;
                        const SubSpan *next_span = nullptr;
                        for (const SubSpan &sub : group.spans) {
                            if (next_byte >= sub.begin &&
                                next_byte < sub.end) {
                                next_span = &sub;
                                break;
                            }
                        }
                        if (next_span == nullptr ||
                            next_span->style.tag != span->style.tag) {
                            break;
                        }
                        ++last;
                    }
                    const float x0 =
                        group.x + group.shaped.glyphs[first].x * span->style.style.size;
                    const float x1 =
                        group.x +
                        (last < group.shaped.glyphs.size()
                             ? group.shaped.glyphs[last].x
                             : group.shaped.width) *
                            span->style.style.size;
                    if (x >= std::min(x0, x1) && x < std::max(x0, x1)) {
                        *out_hit = true;
                        *out_tag = span->style.tag;
                        return LIBLIUI_RESULT_OK;
                    }
                    first = last;
                }
            }
        }
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_core_canvas_text_runs_position(libliui_core_canvas *canvas,
                                       const libliui_core_text_run *runs,
                                       std::uint32_t run_count, float max_width,
                                       float x, float y, bool *out_hit,
                                       std::uint32_t *out_byte_offset) {
    if (!valid_canvas(canvas) || out_hit == nullptr ||
        out_byte_offset == nullptr || !std::isfinite(max_width) ||
        max_width <= 0.0f || !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        ParsedRuns parsed;
        if (!parse_runs(runs, run_count, parsed, parse_runs_scratch())) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const BuiltLayout &layout = cached_layout(
            *canvas->painter, parsed.text, parsed.spans, max_width,
            parsed.fallback);
        *out_hit = false;
        *out_byte_offset = 0;
        for (const Line &line : layout.lines) {
            if (y < line.top || y >= line.top + line.height ||
                line.groups.empty()) {
                continue;
            }
            const Group *chosen = nullptr;
            for (const Group &group : line.groups) {
                if (x >= group.x && x < group.x + group.width) {
                    chosen = &group;
                    break;
                }
            }
            if (chosen == nullptr) {
                const Group &first = line.groups.front();
                const Group &last = line.groups.back();
                if (x < first.x) {
                    *out_byte_offset = static_cast<std::uint32_t>(first.begin);
                    *out_hit = true;
                } else if (x >= last.x + last.width) {
                    *out_byte_offset = static_cast<std::uint32_t>(last.end);
                    *out_hit = true;
                }
                continue;
            }
            const std::string_view group_text =
                std::string_view(parsed.text)
                    .substr(chosen->begin, chosen->end - chosen->begin);
            const float local_x =
                (x - chosen->x) / chosen->shape_style.size;
            const std::size_t offset =
                libliui::text::selection::offset_at(chosen->shaped,
                                                    group_text, local_x);
            *out_byte_offset =
                static_cast<std::uint32_t>(chosen->begin + offset);
            *out_hit = true;
            return LIBLIUI_RESULT_OK;
        }
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_core_canvas_text_runs_selection(
    libliui_core_canvas *canvas, const libliui_core_text_run *runs,
    std::uint32_t run_count, float max_width, std::uint32_t start_byte,
    std::uint32_t end_byte, libliui_core_text_rect_fn on_rect,
    void *userdata) {
    if (!valid_canvas(canvas) || on_rect == nullptr ||
        !std::isfinite(max_width) || max_width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        ParsedRuns parsed;
        if (!parse_runs(runs, run_count, parsed, parse_runs_scratch()) ||
            start_byte > end_byte || end_byte > parsed.text.size()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const BuiltLayout &layout = cached_layout(
            *canvas->painter, parsed.text, parsed.spans, max_width,
            parsed.fallback);
        const std::string_view text = parsed.text;
        for (const Line &line : layout.lines) {
            for (const Group &group : line.groups) {
                const std::size_t from = std::max<std::size_t>(
                    start_byte, group.begin);
                const std::size_t to =
                    std::min<std::size_t>(end_byte, group.end);
                if (from >= to) {
                    continue;
                }
                const std::string_view group_text =
                    text.substr(group.begin, group.end - group.begin);
                const auto ranges = libliui::text::selection::ranges(
                    group.shaped, group_text, from - group.begin,
                    to - group.begin);
                for (const auto &[left, right] : ranges) {
                    const float x0 =
                        group.x + left * group.shape_style.size;
                    const float x1 =
                        group.x + right * group.shape_style.size;
                    on_rect(userdata,
                            libliui_rect{std::min(x0, x1), line.top,
                                         std::abs(x1 - x0), line.height});
                }
            }
        }
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_core_canvas_text_runs_caret(
    libliui_core_canvas *canvas, const libliui_core_text_run *runs,
    std::uint32_t run_count, float max_width, std::uint32_t byte_offset,
    std::uint32_t affinity, libliui_core_text_caret_info *out_caret) {
    if (!valid_canvas(canvas) || out_caret == nullptr ||
        out_caret->struct_size < sizeof(*out_caret) ||
        !std::isfinite(max_width) || max_width <= 0.0f ||
        !valid_affinity(affinity)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        ParsedRuns parsed;
        if (!parse_runs(runs, run_count, parsed, parse_runs_scratch())) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const BuiltLayout &layout = cached_layout(
            *canvas->painter, parsed.text, parsed.spans, max_width,
            parsed.fallback);
        if (layout.lines.empty()) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        const std::size_t offset =
            std::min<std::size_t>(byte_offset, parsed.text.size());
        const bool previous =
            affinity == LIBLIUI_CORE_TEXT_AFFINITY_PREVIOUS;
        const std::size_t line_index =
            caret_line(layout, offset, previous);
        const Line &line = layout.lines[line_index];
        float x = 0.0f;
        if (!line.groups.empty()) {
            const std::size_t group_index =
                caret_group(line, offset, previous);
            if (group_index < line.groups.size()) {
                x = group_caret_x(line.groups[group_index], parsed.text,
                                  offset, &canvas->painter->fonts());
            }
        }
        out_caret->rect = libliui_rect{x, line.top, 1.0f, line.height};
        out_caret->line = static_cast<std::uint32_t>(line_index);
        return LIBLIUI_RESULT_OK;
    });
}
