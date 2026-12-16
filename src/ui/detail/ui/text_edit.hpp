// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui: namespace cleanup, generic theme integration, application i18n removed.
// See NOTICE.md, docs/PROVENANCE.md and src/ui/detail/LYREN-EXTRACT.md.

#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <string_view>

#include "wl/input.hpp"
#include "ui/caret_affinity.hpp"

namespace libliui::ui {

    // Byte offsets of the next / previous word boundary (spaces, ASCII punctuation, CJK and other letters are
    // separate classes).
    size_t word_left(std::string_view s, size_t i);
    size_t word_right(std::string_view s, size_t i);
    // i clamped to s and moved back to the start of its code point.
    size_t char_boundary(std::string_view s, size_t i);

    // Cursor and selection, as byte offsets on code point boundaries.
    struct TextEdit {
        size_t cursor = 0, anchor = 0;
        CaretAffinity cursor_affinity = CaretAffinity::next;
        CaretAffinity anchor_affinity = CaretAffinity::next;

        size_t lo() const {
            return cursor < anchor ? cursor : anchor;
        }
        size_t hi() const {
            return cursor < anchor ? anchor : cursor;
        }
        bool has_selection() const {
            return cursor != anchor;
        }
        std::string_view selection(std::string_view text) const {
            return text.substr(lo(), hi() - lo());
        }

        // Keeps both ends inside text after it changed underneath.
        void clamp(std::string_view text);
        void move(size_t to, bool extend, CaretAffinity affinity = CaretAffinity::next) {
            cursor = to;
            cursor_affinity = affinity;
            if (!extend) {
                anchor = to;
                anchor_affinity = affinity;
            }
        }
        void select_all(std::string_view text) {
            anchor = 0, cursor = text.size();
            anchor_affinity = CaretAffinity::next;
            cursor_affinity = CaretAffinity::previous;
        }
        void select_word(std::string_view text, size_t at);
        // Selects the logical paragraph containing at (between '\n' boundaries),
        // excluding the trailing newline.
        void select_paragraph(std::string_view text, size_t at);
        // Replaces the selection with s; single-line fields turn newlines into spaces.
        void insert(std::string &text, std::string_view s, bool multiline = false);
        void erase(std::string &text, size_t from, size_t to);

        enum class Key : uint8_t {
            ignored,
            edited,
            moved,
            submit,
            cancel,
            copy,
            paste
        };
        // Applies one key press. Copy and cut put the selection into copied and return copy.
        Key apply(std::string &text, const wl::KeyEvent &k, std::string &copied, bool multiline = false);
    };

} // namespace libliui::ui
