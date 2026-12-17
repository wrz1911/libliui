#include "text/selection.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "text/bidi.hpp"
#include "text/grapheme.hpp"

namespace libliui::text::selection {

namespace {

struct Layout {
    struct Range {
        std::size_t first = 0;
        std::size_t last = 0;
        bool present = false;
    };

    Layout(const Shaped &shaped, std::string_view text)
    : shaped(shaped), text(text) {
        const auto analyzed = bidi::analyze_line(text);
        if (analyzed && (!analyzed->runs.empty() || text.empty())) {
            line = *analyzed;
        } else if (!text.empty()) {
            line.runs.push_back(bidi::Run{0, text.size(), 0});
            line.visual_order.push_back(0);
        }
        ranges_.resize(line.runs.size());
        for (std::size_t i = 0; i < shaped.glyphs.size(); ++i) {
            const std::uint32_t cluster = shaped.glyphs[i].cluster;
            for (std::size_t run = 0; run < line.runs.size(); ++run) {
                if (cluster >= line.runs[run].begin &&
                    cluster < line.runs[run].end) {
                    if (!ranges_[run].present) {
                        ranges_[run].first = i;
                        ranges_[run].present = true;
                    }
                    ranges_[run].last = i + 1;
                    break;
                }
            }
        }
    }

    const Shaped &shaped;
    std::string_view text;
    bidi::VisualLine line;
    std::vector<Range> ranges_;

    std::pair<float, float> run_bounds(std::size_t run) const {
        const Range &range = ranges_[run];
        if (range.present) {
            const float start = shaped.glyphs[range.first].x;
            const float end = range.last < shaped.glyphs.size()
                                  ? shaped.glyphs[range.last].x
                                  : shaped.width;
            return {start, end};
        }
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
            if (ranges_[next].present) {
                const float x = shaped.glyphs[ranges_[next].first].x;
                return {x, x};
            }
        }
        for (std::size_t i = visual; i > 0; --i) {
            const std::size_t previous = line.visual_order[i - 1];
            if (ranges_[previous].present) {
                const Range &range_previous = ranges_[previous];
                const float x = range_previous.last < shaped.glyphs.size()
                                    ? shaped.glyphs[range_previous.last].x
                                    : shaped.width;
                return {x, x};
            }
        }
        return {0.0f, 0.0f};
    }

    float x_in_run(std::size_t run, std::size_t byte) const {
        const bidi::Run &info = line.runs[run];
        const Range &range = ranges_[run];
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
        std::size_t previous_group = 0;
        bool have_previous = false;
        for (std::size_t i = range.first; i < range.last;) {
            std::size_t next = i + 1;
            while (next < range.last &&
                   glyphs[next].cluster == glyphs[i].cluster) {
                ++next;
            }
            const std::uint32_t cluster = glyphs[i].cluster;
            const std::uint32_t cluster_end =
                rtl
                    ? (have_previous ? glyphs[previous_group].cluster : info.end)
                    : (next < range.last ? glyphs[next].cluster : info.end);
            const float left = glyphs[i].x;
            const float right = next < range.last ? glyphs[next].x : end;
            if (byte >= cluster && byte < cluster_end) {
                const float fraction =
                    static_cast<float>(byte - cluster) /
                    static_cast<float>(cluster_end - cluster);
                return rtl ? right - fraction * (right - left)
                           : left + fraction * (right - left);
            }
            have_previous = true;
            previous_group = i;
            i = next;
        }
        return rtl ? start : end;
    }

    std::size_t target_run(std::size_t byte, bool previous) const {
        if (line.runs.empty()) {
            return 0;
        }
        if (previous && byte > 0) {
            const std::size_t before = byte - 1;
            for (std::size_t i = 0; i < line.runs.size(); ++i) {
                if (before < line.runs[i].end) {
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

    float boundary_x(std::size_t byte, bool previous) const {
        if (line.runs.empty()) {
            return 0.0f;
        }
        return x_in_run(target_run(byte, previous), byte);
    }
};

} // namespace

std::size_t offset_at(const Shaped &shaped, std::string_view text, float x) {
    if (text.empty()) {
        return 0;
    }
    const Layout layout(shaped, text);
    std::size_t best = 0;
    float best_distance = std::numeric_limits<float>::infinity();
    auto consider = [&](std::size_t byte, bool previous) {
        const float distance = std::abs(layout.boundary_x(byte, previous) - x);
        if (distance < best_distance) {
            best = byte;
            best_distance = distance;
        }
    };
    for (std::size_t byte = 0;;) {
        consider(byte, false);
        if (byte > 0) {
            consider(byte, true);
        }
        if (byte >= text.size()) {
            break;
        }
        const std::size_t next = grapheme::next(text, byte);
        if (next <= byte) {
            break;
        }
        byte = next;
    }
    return best;
}

std::vector<std::pair<float, float>> ranges(const Shaped &shaped,
                                            std::string_view text,
                                            std::size_t from,
                                            std::size_t to) {
    std::vector<std::pair<float, float>> result;
    if (from >= to || text.empty()) {
        return result;
    }
    const Layout layout(shaped, text);
    for (std::size_t run = 0; run < layout.line.runs.size(); ++run) {
        const bidi::Run &info = layout.line.runs[run];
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
            result.emplace_back(start, finish);
        }
    }
    std::sort(result.begin(), result.end());
    std::vector<std::pair<float, float>> merged;
    for (const auto &range : result) {
        if (!merged.empty() &&
            range.first <= merged.back().second + 0.001f) {
            merged.back().second =
                std::max(merged.back().second, range.second);
        } else {
            merged.push_back(range);
        }
    }
    return merged;
}

} // namespace libliui::text::selection
