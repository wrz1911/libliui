#include "text_caret.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

#include "text/bidi.hpp"
#include "text/grapheme.hpp"

namespace libliui::ui::text_caret {

namespace {

struct Layout {
    struct Range {
        std::size_t first = 0;
        std::size_t last = 0;
        bool present = false;
    };

    Layout(const text::Shaped &shaped, std::string_view text) : shaped(shaped) {
        const auto analyzed = text::bidi::analyze_line(text);
        if (analyzed && (!analyzed->runs.empty() || text.empty())) {
            line = *analyzed;
        } else if (!text.empty()) {
            line.runs.push_back(text::bidi::Run{0, text.size(), 0});
            line.visual_order.push_back(0);
        }
        ranges.resize(line.runs.size());
        for (std::size_t i = 0; i < shaped.glyphs.size(); ++i) {
            const std::uint32_t cluster = shaped.glyphs[i].cluster;
            for (std::size_t run = 0; run < line.runs.size(); ++run) {
                if (cluster >= line.runs[run].begin && cluster < line.runs[run].end) {
                    if (!ranges[run].present) {
                        ranges[run].first = i;
                        ranges[run].present = true;
                    }
                    ranges[run].last = i + 1;
                    break;
                }
            }
        }
    }

    const text::Shaped &shaped;
    text::bidi::VisualLine line;
    std::vector<Range> ranges;

    std::size_t target_run(std::size_t byte, CaretAffinity affinity) const {
        if (line.runs.empty()) {
            return 0;
        }
        if (affinity == CaretAffinity::previous && byte > 0) {
            const std::size_t previous = byte - 1;
            for (std::size_t i = 0; i < line.runs.size(); ++i) {
                if (previous < line.runs[i].end) {
                    return i;
                }
            }
            return line.runs.size() - 1;
        }
        if (byte >= line.runs.back().end) {
            return line.runs.size() - 1;
        }
        for (std::size_t i = 0; i < line.runs.size(); ++i) {
            if (byte < line.runs[i].end) {
                return i;
            }
        }
        return line.runs.size() - 1;
    }

    std::pair<float, float> run_bounds(std::size_t run) const {
        const Range &range = ranges[run];
        if (range.present) {
            const float start = shaped.glyphs[range.first].x;
            const float end = range.last < shaped.glyphs.size()
                                  ? shaped.glyphs[range.last].x
                                  : shaped.width;
            return {start, end};
        }
        // A run without glyphs (invisible control characters): collapse to the
        // nearest visual neighbor.
        std::size_t visual = line.visual_order.size();
        for (std::size_t i = 0; i < line.visual_order.size(); ++i) {
            if (line.visual_order[i] == run) {
                visual = i;
                break;
            }
        }
        if (visual == line.visual_order.size()) {
            return {shaped.width, shaped.width};
        }
        for (std::size_t i = visual; i < line.visual_order.size(); ++i) {
            const std::size_t next = line.visual_order[i];
            if (ranges[next].present) {
                return {shaped.glyphs[ranges[next].first].x,
                        shaped.glyphs[ranges[next].first].x};
            }
        }
        for (std::size_t i = visual; i > 0; --i) {
            const std::size_t previous = line.visual_order[i - 1];
            if (ranges[previous].present) {
                const Range &range_previous = ranges[previous];
                const float x = range_previous.last < shaped.glyphs.size()
                                    ? shaped.glyphs[range_previous.last].x
                                    : shaped.width;
                return {x, x};
            }
        }
        return {0.0f, 0.0f};
    }

    float x_in_run(std::size_t run, std::size_t byte) const {
        const text::bidi::Run &info = line.runs[run];
        const Range &range = ranges[run];
        const auto [start, end] = run_bounds(run);
        if (!range.present) {
            return start;
        }
        const auto &glyphs = shaped.glyphs;
        const bool rtl = (info.level & 1) != 0;
        if (byte <= info.begin) {
            return rtl ? end : start;
        }
        if (byte >= info.end) {
            return rtl ? start : end;
        }
        if (!rtl) {
            for (std::size_t i = range.first; i < range.last;) {
                std::size_t next = i + 1;
                while (next < range.last && glyphs[next].cluster == glyphs[i].cluster) {
                    ++next;
                }
                const std::uint32_t cluster = glyphs[i].cluster;
                const std::uint32_t cluster_end =
                    next < range.last ? glyphs[next].cluster : info.end;
                const float left = glyphs[i].x;
                const float right = next < range.last ? glyphs[next].x : end;
                if (byte >= cluster && byte < cluster_end) {
                    const float fraction =
                        static_cast<float>(byte - cluster) /
                        static_cast<float>(cluster_end - cluster);
                    return left + fraction * (right - left);
                }
                i = next;
            }
            return end;
        }
        std::size_t previous_group = 0;
        bool have_previous = false;
        for (std::size_t i = range.first; i < range.last;) {
            std::size_t next = i + 1;
            while (next < range.last && glyphs[next].cluster == glyphs[i].cluster) {
                ++next;
            }
            const std::uint32_t cluster = glyphs[i].cluster;
            const std::uint32_t cluster_end =
                have_previous ? glyphs[previous_group].cluster : info.end;
            const float left = glyphs[i].x;
            const float right = next < range.last ? glyphs[next].x : end;
            if (byte >= cluster && byte < cluster_end) {
                const float fraction =
                    static_cast<float>(byte - cluster) /
                    static_cast<float>(cluster_end - cluster);
                return right - fraction * (right - left);
            }
            have_previous = true;
            previous_group = i;
            i = next;
        }
        return start;
    }

    float boundary_x(std::size_t byte, CaretAffinity affinity) const {
        if (line.runs.empty()) {
            return 0.0f;
        }
        return x_in_run(target_run(byte, affinity), byte);
    }
};

} // namespace

float x_at(const text::Shaped &shaped, std::string_view text, std::size_t byte,
           CaretAffinity affinity) {
    const Layout layout(shaped, text);
    return layout.boundary_x(byte, affinity);
}

std::size_t offset_at(const text::Shaped &shaped, std::string_view text, float x,
                      CaretAffinity *affinity) {
    if (text.empty()) {
        if (affinity != nullptr) {
            *affinity = CaretAffinity::next;
        }
        return 0;
    }
    const Layout layout(shaped, text);
    std::size_t best = 0;
    CaretAffinity best_affinity = CaretAffinity::next;
    float best_distance = std::numeric_limits<float>::infinity();
    auto consider = [&](std::size_t byte, CaretAffinity candidate) {
        const float boundary = layout.boundary_x(byte, candidate);
        const float distance = std::abs(boundary - x);
        if (distance < best_distance) {
            best = byte;
            best_affinity = candidate;
            best_distance = distance;
        }
    };
    for (std::size_t byte = 0;;) {
        consider(byte, CaretAffinity::next);
        if (byte > 0) {
            consider(byte, CaretAffinity::previous);
        }
        if (byte >= text.size()) {
            break;
        }
        const std::size_t next = text::grapheme::next(text, byte);
        if (next <= byte) {
            break;
        }
        byte = next;
    }
    if (affinity != nullptr) {
        *affinity = best_affinity;
    }
    return best;
}

namespace {

struct VisualGrapheme {
    std::size_t begin = 0;
    std::size_t end = 0;
    std::uint8_t level = 0;
    std::size_t run = 0;
    std::size_t visual = 0;
};

struct VisualLayout {
    std::vector<VisualGrapheme> graphemes;
    std::vector<std::size_t> visual;
};

std::optional<VisualLayout> build_visual_layout(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    const auto analyzed = text::bidi::analyze_line(text);
    text::bidi::VisualLine line;
    if (analyzed && !analyzed->runs.empty()) {
        line = *analyzed;
    } else {
        line.runs.push_back(text::bidi::Run{0, text.size(), 0});
        line.visual_order.push_back(0);
    }
    auto run_of = [&](std::size_t at) {
        for (std::size_t run = 0; run < line.runs.size(); ++run) {
            if (at < line.runs[run].end) {
                return run;
            }
        }
        return line.runs.size() - 1;
    };
    std::vector<VisualGrapheme> graphemes;
    for (std::size_t at = 0; at < text.size();) {
        std::size_t next = text::grapheme::next(text, at);
        if (next <= at) {
            next = text.size();
        }
        const std::size_t run = run_of(at);
        graphemes.push_back(
            {at, next, line.runs[run].level, run, 0});
        at = next;
    }
    std::vector<std::vector<std::size_t>> by_run(line.runs.size());
    for (std::size_t i = 0; i < graphemes.size(); ++i) {
        by_run[graphemes[i].run].push_back(i);
    }
    std::vector<std::size_t> visual;
    visual.reserve(graphemes.size());
    for (const std::size_t run : line.visual_order) {
        if (run >= by_run.size()) {
            continue;
        }
        const auto &ids = by_run[run];
        if ((line.runs[run].level & 1) != 0) {
            for (auto it = ids.rbegin(); it != ids.rend(); ++it) {
                visual.push_back(*it);
            }
        } else {
            for (const std::size_t id : ids) {
                visual.push_back(id);
            }
        }
    }
    if (visual.size() != graphemes.size()) {
        return std::nullopt;
    }
    for (std::size_t v = 0; v < visual.size(); ++v) {
        graphemes[visual[v]].visual = v;
    }
    return VisualLayout{std::move(graphemes), std::move(visual)};
}

} // namespace

std::optional<VisualStep> step_visual(std::string_view text, std::size_t byte,
                                      CaretAffinity affinity, CaretMove move) {
    const auto layout = build_visual_layout(text);
    if (!layout) {
        return std::nullopt;
    }
    const auto &graphemes = layout->graphemes;
    const auto &visual = layout->visual;
    auto find_begin = [&](std::size_t at) -> std::optional<std::size_t> {
        for (std::size_t i = 0; i < graphemes.size(); ++i) {
            if (graphemes[i].begin == at) {
                return i;
            }
        }
        return std::nullopt;
    };
    auto find_end = [&](std::size_t at) -> std::optional<std::size_t> {
        for (std::size_t i = 0; i < graphemes.size(); ++i) {
            if (graphemes[i].end == at) {
                return i;
            }
        }
        return std::nullopt;
    };
    auto next_slot = [&](std::size_t grapheme) {
        return (graphemes[grapheme].level & 1) != 0
                   ? graphemes[grapheme].visual + 1
                   : graphemes[grapheme].visual;
    };
    auto previous_slot = [&](std::size_t grapheme) {
        return (graphemes[grapheme].level & 1) != 0
                   ? graphemes[grapheme].visual
                   : graphemes[grapheme].visual + 1;
    };
    std::optional<std::size_t> slot;
    if (affinity == CaretAffinity::next) {
        if (byte < text.size()) {
            if (const auto grapheme = find_begin(byte)) {
                slot = next_slot(*grapheme);
            }
        }
        if (!slot && byte > 0) {
            if (const auto grapheme = find_end(byte)) {
                slot = previous_slot(*grapheme);
            }
        }
    } else {
        if (byte > 0) {
            if (const auto grapheme = find_end(byte)) {
                slot = previous_slot(*grapheme);
            }
        }
        if (!slot && byte < text.size()) {
            if (const auto grapheme = find_begin(byte)) {
                slot = next_slot(*grapheme);
            }
        }
    }
    if (!slot) {
        return std::nullopt;
    }
    if (move == CaretMove::right) {
        if (*slot >= visual.size()) {
            return std::nullopt;
        }
        const VisualGrapheme &grapheme = graphemes[visual[*slot]];
        if ((grapheme.level & 1) == 0) {
            return VisualStep{grapheme.end, CaretAffinity::previous};
        }
        return VisualStep{grapheme.begin, CaretAffinity::next};
    }
    if (*slot == 0) {
        return std::nullopt;
    }
    const VisualGrapheme &grapheme = graphemes[visual[*slot - 1]];
    if ((grapheme.level & 1) == 0) {
        return VisualStep{grapheme.begin, CaretAffinity::next};
    }
    return VisualStep{grapheme.end, CaretAffinity::previous};
}

VisualStep visual_edge(std::string_view text, CaretMove side) {
    const auto layout = build_visual_layout(text);
    if (!layout) {
        return VisualStep{0, CaretAffinity::next};
    }
    const auto &graphemes = layout->graphemes;
    const auto &visual = layout->visual;
    const VisualGrapheme &grapheme =
        graphemes[side == CaretMove::left ? visual.front() : visual.back()];
    if ((grapheme.level & 1) == 0) {
        return VisualStep{side == CaretMove::left ? grapheme.begin : grapheme.end,
                          side == CaretMove::left ? CaretAffinity::next
                                                  : CaretAffinity::previous};
    }
    return VisualStep{side == CaretMove::left ? grapheme.end : grapheme.begin,
                      side == CaretMove::left ? CaretAffinity::previous
                                              : CaretAffinity::next};
}

std::vector<std::pair<float, float>> selection_ranges(const text::Shaped &shaped,
                                                      std::string_view text,
                                                      std::size_t from,
                                                      std::size_t to) {
    std::vector<std::pair<float, float>> ranges;
    if (from >= to || text.empty()) {
        return ranges;
    }
    const Layout layout(shaped, text);
    for (std::size_t run = 0; run < layout.line.runs.size(); ++run) {
        const text::bidi::Run &info = layout.line.runs[run];
        const std::size_t begin = std::max(from, info.begin);
        const std::size_t end = std::min(to, info.end);
        if (begin >= end) {
            continue;
        }
        auto [start, finish] = layout.run_bounds(run);
        if (begin != info.begin || end != info.end) {
            start = layout.x_in_run(run, begin);
            finish = layout.x_in_run(run, end);
        }
        if (start > finish) {
            std::swap(start, finish);
        }
        if (finish > start) {
            ranges.emplace_back(start, finish);
        }
    }
    std::sort(ranges.begin(), ranges.end());
    std::vector<std::pair<float, float>> merged;
    for (const auto &range : ranges) {
        if (!merged.empty() && range.first <= merged.back().second + 0.001f) {
            merged.back().second = std::max(merged.back().second, range.second);
        } else {
            merged.push_back(range);
        }
    }
    return merged;
}

} // namespace libliui::ui::text_caret
