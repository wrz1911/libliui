#include "text/bidi.hpp"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <numeric>
#include <vector>

#include <fribidi.h>

#include "core/utf8.hpp"

namespace libliui::text::bidi {

namespace {

Direction empty_direction(BaseDirection base) {
    return base == BaseDirection::rtl ? Direction::rtl : Direction::ltr;
}

} // namespace

bool has_bidi_content(std::string_view text) {
    for (std::size_t i = 0; i < text.size();) {
        const char32_t cp = utf8::decode(text, i);
        if (cp < 0x0590) {
            continue;
        }
        if ((cp >= 0x0590 && cp <= 0x08FF) ||      // Hebrew..Arabic, Syriac, Thaana, NKo, ALM
            (cp >= 0x200E && cp <= 0x200F) ||      // LRM / RLM
            (cp >= 0x202A && cp <= 0x202E) ||      // embeddings / overrides
            (cp >= 0x2066 && cp <= 0x2069) ||      // isolates
            (cp >= 0xFB1D && cp <= 0xFDFF) ||      // Hebrew/Arabic presentation forms-A
            (cp >= 0xFE70 && cp <= 0xFEFF) ||      // Arabic presentation forms-B
            (cp >= 0x10800 && cp <= 0x10FFF) ||    // ancient RTL scripts
            (cp >= 0x1E800 && cp <= 0x1EFFF)) {    // Mende Kikakui, Adlam, ...
            return true;
        }
    }
    return false;
}

std::optional<VisualLine> analyze_line(std::string_view text, BaseDirection base) {
    if (text.size() > static_cast<std::size_t>(INT_MAX)) {
        return std::nullopt;
    }
    if (text.empty()) {
        VisualLine empty;
        empty.base = empty_direction(base);
        return empty;
    }

    std::vector<FriBidiChar> chars;
    std::vector<std::size_t> offsets;
    chars.reserve(text.size());
    offsets.reserve(text.size() + 1);
    for (std::size_t i = 0; i < text.size();) {
        offsets.push_back(i);
        chars.push_back(static_cast<FriBidiChar>(utf8::decode(text, i)));
    }
    offsets.push_back(text.size());
    const FriBidiStrIndex length = static_cast<FriBidiStrIndex>(chars.size());

    std::vector<FriBidiCharType> types(static_cast<std::size_t>(length));
    std::vector<FriBidiBracketType> brackets(static_cast<std::size_t>(length));
    std::vector<FriBidiLevel> levels(static_cast<std::size_t>(length));
    fribidi_get_bidi_types(chars.data(), length, types.data());
    fribidi_get_bracket_types(chars.data(), length, types.data(), brackets.data());

    FriBidiParType paragraph = FRIBIDI_PAR_ON;
    if (base == BaseDirection::ltr) {
        paragraph = FRIBIDI_PAR_LTR;
    } else if (base == BaseDirection::rtl) {
        paragraph = FRIBIDI_PAR_RTL;
    }
    if (fribidi_get_par_embedding_levels_ex(types.data(), brackets.data(), length, &paragraph,
                                            levels.data()) == 0) {
        return std::nullopt;
    }
    const bool rtl = paragraph == FRIBIDI_PAR_RTL || paragraph == FRIBIDI_PAR_WRTL;
    const FriBidiParType resolved = rtl ? FRIBIDI_PAR_RTL : FRIBIDI_PAR_LTR;

    std::vector<FriBidiChar> visual = chars;
    std::vector<FriBidiStrIndex> visual_to_logical(static_cast<std::size_t>(length));
    std::iota(visual_to_logical.begin(), visual_to_logical.end(), 0);
    if (fribidi_reorder_line(FRIBIDI_FLAGS_DEFAULT, types.data(), length, 0, resolved,
                             levels.data(), visual.data(), visual_to_logical.data()) == 0) {
        return std::nullopt;
    }

    VisualLine result;
    result.base = rtl ? Direction::rtl : Direction::ltr;
    std::size_t run_start = 0;
    for (std::size_t i = 1; i < chars.size(); ++i) {
        if (levels[i] != levels[i - 1]) {
            result.runs.push_back(Run{offsets[run_start], offsets[i],
                                      static_cast<std::uint8_t>(levels[run_start])});
            run_start = i;
        }
    }
    result.runs.push_back(Run{offsets[run_start], offsets.back(),
                              static_cast<std::uint8_t>(levels[run_start])});

    std::vector<std::size_t> run_of(chars.size());
    for (std::size_t run = 0; run < result.runs.size(); ++run) {
        const auto first = static_cast<std::size_t>(
            std::lower_bound(offsets.begin(), offsets.end(), result.runs[run].begin) -
            offsets.begin());
        const auto last = static_cast<std::size_t>(
            std::lower_bound(offsets.begin(), offsets.end(), result.runs[run].end) -
            offsets.begin());
        for (std::size_t i = first; i < last; ++i) {
            run_of[i] = run;
        }
    }
    std::vector<bool> seen(result.runs.size(), false);
    for (const FriBidiStrIndex logical : visual_to_logical) {
        const std::size_t run = run_of[static_cast<std::size_t>(logical)];
        if (!seen[run]) {
            seen[run] = true;
            result.visual_order.push_back(run);
        }
    }
    return result;
}

} // namespace libliui::text::bidi
