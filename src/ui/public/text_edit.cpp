#include "libliui/ui/text_edit.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/core/text.h"

namespace {

constexpr std::size_t text_input_event_base_size =
    offsetof(libliui_core_text_input_event, preedit_cursor_end);

struct Snapshot {
    std::string text;
    std::size_t cursor = 0;
    std::size_t anchor = 0;
};

struct TextEdit {
    std::string text;
    std::size_t cursor = 0;
    std::size_t anchor = 0;
    std::string preedit;
    std::int32_t preedit_cursor = -1;
    std::int32_t preedit_cursor_end = -1;
    std::vector<libliui_core_text_input_preedit_hint> preedit_hints;
    std::string key_text_history;
    std::vector<Snapshot> undo;
    std::vector<Snapshot> redo;
    std::size_t max_undo = 200;
    bool multiline = false;

    [[nodiscard]] bool has_selection() const {
        return anchor != cursor;
    }

    [[nodiscard]] std::pair<std::size_t, std::size_t> selection() const {
        return {std::min(anchor, cursor), std::max(anchor, cursor)};
    }

    void clear_preedit_state() {
        preedit.clear();
        preedit_cursor = -1;
        preedit_cursor_end = -1;
        preedit_hints.clear();
    }
};

namespace grapheme {

std::size_t next(std::string_view text, std::size_t offset) {
    std::uint32_t result = 0;
    const libliui_result status = libliui_core_text_grapheme_next(
        text.empty() ? nullptr : text.data(),
        static_cast<std::uint32_t>(text.size()),
        static_cast<std::uint32_t>(
            std::min(offset, text.size())),
        &result);
    return status == LIBLIUI_RESULT_OK ? result : text.size();
}

std::size_t prev(std::string_view text, std::size_t offset) {
    std::uint32_t result = 0;
    const libliui_result status = libliui_core_text_grapheme_prev(
        text.empty() ? nullptr : text.data(),
        static_cast<std::uint32_t>(text.size()),
        static_cast<std::uint32_t>(
            std::min(offset, text.size())),
        &result);
    return status == LIBLIUI_RESULT_OK ? result : 0;
}

std::size_t floor(std::string_view text, std::size_t offset) {
    std::uint32_t result = 0;
    const libliui_result status = libliui_core_text_grapheme_floor(
        text.empty() ? nullptr : text.data(),
        static_cast<std::uint32_t>(text.size()),
        static_cast<std::uint32_t>(
            std::min(offset, text.size())),
        &result);
    return status == LIBLIUI_RESULT_OK ? result : 0;
}

} // namespace grapheme

char32_t decode_at(std::string_view text, std::size_t offset) {
    if (offset >= text.size()) {
        return 0;
    }
    const unsigned char first =
        static_cast<unsigned char>(text[offset]);
    if (first < 0x80) {
        return first;
    }
    const int extra = first >= 0xf0 ? 3
                      : first >= 0xe0 ? 2
                      : first >= 0xc0 ? 1
                                      : 0;
    if (extra == 0 || offset + static_cast<std::size_t>(extra) >=
                          text.size()) {
        return 0xfffd;
    }
    std::uint32_t value =
        first & (0x3fU >> extra);
    for (int index = 1; index <= extra; ++index) {
        const unsigned char next = static_cast<unsigned char>(
            text[offset + static_cast<std::size_t>(index)]);
        if ((next & 0xc0U) != 0x80U) {
            return 0xfffd;
        }
        value = (value << 6) | (next & 0x3fU);
    }
    return value;
}

int char_class(char32_t character) {
    if (character == ' ' || character == '\t' ||
        character == '\n' || character == 0x3000) {
        return 0;
    }
    if (character < 0x80) {
        return (character >= '0' && character <= '9') ||
                       (character >= 'a' && character <= 'z') ||
                       (character >= 'A' && character <= 'Z') ||
                       character == '_'
                   ? 2
                   : 1;
    }
    if (character >= 0x3000 && character <= 0x303f) {
        return 1;
    }
    if (character >= 0xff00 && character <= 0xff0f) {
        return 1;
    }
    if (character >= 0x2e80) {
        return 3;
    }
    return 2;
}

int class_at(std::string_view text, std::size_t offset) {
    return char_class(decode_at(text, offset));
}

std::size_t word_left(std::string_view text, std::size_t offset) {
    // Keep the Lyren-derived class boundaries so public and internal text
    // editing agree on word segments and CJK punctuation.
    while (offset > 0 &&
           class_at(text, grapheme::prev(text, offset)) ==
               0) {
        offset = grapheme::prev(text, offset);
    }
    if (offset == 0) {
        return 0;
    }
    const int type =
        class_at(text, grapheme::prev(text, offset));
    while (offset > 0 &&
           class_at(text, grapheme::prev(text, offset)) ==
               type) {
        offset = grapheme::prev(text, offset);
    }
    return offset;
}

std::size_t word_right(std::string_view text, std::size_t offset) {
    if (offset < text.size()) {
        const int type = class_at(text, offset);
        if (type != 0) {
            while (offset < text.size() &&
                   class_at(text, offset) == type) {
                offset = grapheme::next(text, offset);
            }
        }
    }
    while (offset < text.size() &&
           class_at(text, offset) == 0) {
        offset = grapheme::next(text, offset);
    }
    return offset;
}

std::size_t clamp_offset(std::string_view text, std::size_t offset) {
    return grapheme::floor(
        text, std::min(offset, text.size()));
}

bool normalize_insert(std::string_view input, bool multiline,
                      std::string &output) {
    output.clear();
    output.reserve(input.size());
    for (std::size_t index = 0; index < input.size(); ++index) {
        char character = input[index];
        if (character == '\r') {
            if (index + 1 < input.size() && input[index + 1] == '\n') {
                ++index;
            }
            character = '\n';
        }
        if (!multiline && (character == '\n' || character == '\t')) {
            character = ' ';
        }
        output.push_back(character);
    }
    return !output.empty();
}

std::size_t common_key_fallback_removal(const TextEdit &edit,
                                        std::string_view composition) {
    if (edit.key_text_history.empty()) {
        return 0;
    }
    std::string normalized;
    normalized.reserve(composition.size());
    for (const unsigned char character : composition) {
        if (character >= 'A' && character <= 'Z') {
            normalized.push_back(
                static_cast<char>(character - 'A' + 'a'));
        } else if ((character >= 'a' && character <= 'z') ||
                   (character >= '0' && character <= '9')) {
            normalized.push_back(static_cast<char>(character));
        }
    }
    std::size_t history_position = edit.key_text_history.size();
    std::size_t composition_position = normalized.size();
    std::size_t start = history_position;
    while (history_position > 0 && composition_position > 0) {
        const unsigned char character =
            static_cast<unsigned char>(
                edit.key_text_history[history_position - 1]);
        char lower = static_cast<char>(character);
        if (character >= 'A' && character <= 'Z') {
            lower = static_cast<char>(character - 'A' + 'a');
        }
        if ((lower >= 'a' && lower <= 'z') ||
            (lower >= '0' && lower <= '9')) {
            if (lower != normalized[composition_position - 1]) {
                start = edit.key_text_history.size();
                break;
            }
            --history_position;
            --composition_position;
            start = history_position;
        } else {
            --history_position;
        }
    }
    if (composition_position != 0) {
        return 0;
    }
    const std::size_t remove_length =
        edit.key_text_history.size() - start;
    if (remove_length == 0 ||
        edit.has_selection() ||
        edit.cursor < remove_length ||
        edit.text.size() < remove_length ||
        edit.text.compare(edit.cursor - remove_length,
                          remove_length, edit.key_text_history, start,
                          remove_length) != 0) {
        return 0;
    }
    return remove_length;
}

void erase_selection_raw(TextEdit &edit) {
    const auto [begin, end] = edit.selection();
    edit.text.erase(begin, end - begin);
    edit.cursor = begin;
    edit.anchor = begin;
}

void delete_backward_raw(TextEdit &edit, bool word) {
    if (edit.has_selection()) {
        erase_selection_raw(edit);
        return;
    }
    if (edit.cursor == 0) {
        return;
    }
    const std::size_t target =
        word ? word_left(edit.text, edit.cursor)
             : grapheme::prev(edit.text, edit.cursor);
    edit.text.erase(target, edit.cursor - target);
    edit.cursor = target;
    edit.anchor = target;
}

void delete_forward_raw(TextEdit &edit, bool word) {
    if (edit.has_selection()) {
        erase_selection_raw(edit);
        return;
    }
    if (edit.cursor >= edit.text.size()) {
        return;
    }
    const std::size_t target =
        word ? word_right(edit.text, edit.cursor)
             : grapheme::next(edit.text, edit.cursor);
    edit.text.erase(edit.cursor, target - edit.cursor);
    edit.anchor = edit.cursor;
}

void clear_composition(TextEdit &edit) {
    edit.clear_preedit_state();
    edit.key_text_history.clear();
}

void push_undo(TextEdit &edit, Snapshot before) {
    if (edit.max_undo == 0) {
        edit.redo.clear();
        return;
    }
    edit.undo.push_back(std::move(before));
    if (edit.undo.size() > edit.max_undo) {
        edit.undo.erase(edit.undo.begin(),
                        edit.undo.begin() +
                            static_cast<std::ptrdiff_t>(
                                edit.undo.size() - edit.max_undo));
    }
    edit.redo.clear();
}

void clear_edit_state(TextEdit &edit) {
    edit.clear_preedit_state();
    edit.key_text_history.clear();
    edit.undo.clear();
    edit.redo.clear();
}

void restore_snapshot(TextEdit &edit, Snapshot snapshot) {
    edit.text = std::move(snapshot.text);
    edit.cursor = std::min(snapshot.cursor, edit.text.size());
    edit.anchor = std::min(snapshot.anchor, edit.text.size());
    clear_composition(edit);
}

bool valid_string(const char *utf8, std::uint32_t length) {
    return length == 0 || utf8 != nullptr;
}

} // namespace

struct libliui_ui_text_edit {
    TextEdit edit;
};

extern "C" libliui_result
libliui_ui_text_edit_create(const libliui_ui_text_edit_desc *desc,
                            libliui_ui_text_edit **out_edit) {
    if (desc == nullptr || out_edit == nullptr ||
        desc->struct_size < sizeof(*desc) ||
        (desc->flags & ~LIBLIUI_UI_TEXT_EDIT_MULTILINE) != 0 ||
        desc->reserved != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_edit = nullptr;
    try {
        auto edit = std::make_unique<libliui_ui_text_edit>();
        edit->edit.multiline =
            (desc->flags & LIBLIUI_UI_TEXT_EDIT_MULTILINE) != 0;
        edit->edit.max_undo =
            desc->max_undo == 0 ? 200 : desc->max_undo;
        *out_edit = edit.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_ui_text_edit_destroy(libliui_ui_text_edit *edit) {
    delete edit;
}

extern "C" libliui_result
libliui_ui_text_edit_get_text(const libliui_ui_text_edit *edit,
                              const char **out_utf8,
                              std::uint32_t *out_length) {
    if (edit == nullptr || out_utf8 == nullptr ||
        out_length == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_utf8 = edit->edit.text.data();
    *out_length =
        static_cast<std::uint32_t>(edit->edit.text.size());
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_get_preedit(const libliui_ui_text_edit *edit,
                                 const char **out_utf8,
                                 std::uint32_t *out_length,
                                 std::int32_t *out_cursor) {
    if (edit == nullptr || out_utf8 == nullptr ||
        out_length == nullptr || out_cursor == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_utf8 = edit->edit.preedit.data();
    *out_length =
        static_cast<std::uint32_t>(edit->edit.preedit.size());
    *out_cursor = edit->edit.preedit_cursor;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_get_preedit_range(const libliui_ui_text_edit *edit,
                                       std::int32_t *out_cursor_end) {
    if (edit == nullptr || out_cursor_end == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_cursor_end = edit->edit.preedit_cursor_end;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_get_preedit_hints(
    const libliui_ui_text_edit *edit,
    const libliui_core_text_input_preedit_hint **out_hints,
    std::uint32_t *out_count) {
    if (edit == nullptr || out_hints == nullptr || out_count == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hints = edit->edit.preedit_hints.empty()
                     ? nullptr
                     : edit->edit.preedit_hints.data();
    *out_count = static_cast<std::uint32_t>(
        edit->edit.preedit_hints.size());
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_get_selection(const libliui_ui_text_edit *edit,
                                   std::uint32_t *out_anchor,
                                   std::uint32_t *out_cursor) {
    if (edit == nullptr || out_anchor == nullptr ||
        out_cursor == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_anchor = static_cast<std::uint32_t>(edit->edit.anchor);
    *out_cursor = static_cast<std::uint32_t>(edit->edit.cursor);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_set_text(libliui_ui_text_edit *edit,
                              const char *utf8, std::uint32_t length) {
    if (edit == nullptr || !valid_string(utf8, length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        edit->edit.text.assign(utf8 == nullptr ? "" : utf8, length);
        edit->edit.cursor = edit->edit.text.size();
        edit->edit.anchor = edit->edit.cursor;
        clear_edit_state(edit->edit);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_text_edit_set_selection(libliui_ui_text_edit *edit,
                                   std::uint32_t anchor,
                                   std::uint32_t cursor) {
    if (edit == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    edit->edit.anchor =
        clamp_offset(edit->edit.text, anchor);
    edit->edit.cursor =
        clamp_offset(edit->edit.text, cursor);
    clear_composition(edit->edit);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_select_all(libliui_ui_text_edit *edit) {
    if (edit == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    edit->edit.anchor = 0;
    edit->edit.cursor = edit->edit.text.size();
    clear_composition(edit->edit);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_select_word(libliui_ui_text_edit *edit,
                                 std::uint32_t byte_offset) {
    if (edit == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::string_view text = edit->edit.text;
    if (text.empty()) {
        edit->edit.anchor = 0;
        edit->edit.cursor = 0;
        clear_composition(edit->edit);
        return LIBLIUI_RESULT_OK;
    }
    std::size_t at = grapheme::floor(
        text, std::min<std::size_t>(byte_offset, text.size()));
    if (at == text.size()) {
        at = grapheme::prev(text, at);
    }
    const int type = class_at(text, at);
    std::size_t begin = at;
    std::size_t end = grapheme::next(text, at);
    while (begin > 0 &&
           class_at(text, grapheme::prev(text, begin)) ==
               type) {
        begin = grapheme::prev(text, begin);
    }
    while (end < text.size() &&
           class_at(text, end) == type) {
        end = grapheme::next(text, end);
    }
    edit->edit.anchor = begin;
    edit->edit.cursor = end;
    clear_composition(edit->edit);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_select_paragraph(
    libliui_ui_text_edit *edit, std::uint32_t byte_offset) {
    if (edit == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::string_view text = edit->edit.text;
    std::size_t at = grapheme::floor(
        text, std::min<std::size_t>(byte_offset, text.size()));
    std::size_t begin = at;
    while (begin > 0 && text[begin - 1] != '\n') {
        --begin;
    }
    std::size_t end = at;
    while (end < text.size() && text[end] != '\n') {
        ++end;
    }
    edit->edit.anchor = begin;
    edit->edit.cursor = end;
    clear_composition(edit->edit);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_insert_text(libliui_ui_text_edit *edit,
                                 const char *utf8,
                                 std::uint32_t length) {
    if (edit == nullptr || !valid_string(utf8, length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const std::string_view input =
            utf8 == nullptr ? std::string_view{}
                            : std::string_view(utf8, length);
        std::string normalized;
        if (!normalize_insert(input, edit->edit.multiline, normalized)) {
            return LIBLIUI_RESULT_OK;
        }
        const Snapshot before{edit->edit.text, edit->edit.cursor,
                              edit->edit.anchor};
        if (edit->edit.has_selection()) {
            erase_selection_raw(edit->edit);
        }
        edit->edit.text.insert(edit->edit.cursor, normalized);
        edit->edit.cursor += normalized.size();
        edit->edit.anchor = edit->edit.cursor;
        push_undo(edit->edit, before);
        clear_composition(edit->edit);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_text_edit_insert_key_text(libliui_ui_text_edit *edit,
                                     const char *utf8,
                                     std::uint32_t length) {
    if (edit == nullptr || !valid_string(utf8, length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const std::string_view input =
            utf8 == nullptr ? std::string_view{}
                            : std::string_view(utf8, length);
        std::string normalized;
        if (!normalize_insert(input, edit->edit.multiline, normalized)) {
            return LIBLIUI_RESULT_OK;
        }
        const Snapshot before{edit->edit.text, edit->edit.cursor,
                              edit->edit.anchor};
        if (edit->edit.has_selection()) {
            erase_selection_raw(edit->edit);
            edit->edit.key_text_history.clear();
        }
        edit->edit.text.insert(edit->edit.cursor, normalized);
        edit->edit.cursor += normalized.size();
        edit->edit.anchor = edit->edit.cursor;
        edit->edit.key_text_history.append(normalized);
        edit->edit.clear_preedit_state();
        push_undo(edit->edit, before);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_text_edit_discard_key_fallback(
    libliui_ui_text_edit *edit, const char *utf8,
    std::uint32_t length) {
    if (edit == nullptr || !valid_string(utf8, length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const std::string_view composition =
            utf8 == nullptr ? std::string_view{}
                            : std::string_view(utf8, length);
        const std::size_t remove =
            common_key_fallback_removal(edit->edit, composition);
        if (remove != 0) {
            const Snapshot before{edit->edit.text, edit->edit.cursor,
                                  edit->edit.anchor};
            edit->edit.text.erase(edit->edit.cursor - remove, remove);
            edit->edit.cursor -= remove;
            edit->edit.anchor = edit->edit.cursor;
            push_undo(edit->edit, before);
        }
        edit->edit.key_text_history.clear();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_text_edit_erase_selection(libliui_ui_text_edit *edit,
                                     bool *out_changed) {
    if (edit == nullptr || out_changed == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_changed = edit->edit.has_selection();
    if (!*out_changed) {
        return LIBLIUI_RESULT_OK;
    }
    const Snapshot before{edit->edit.text, edit->edit.cursor,
                          edit->edit.anchor};
    erase_selection_raw(edit->edit);
    push_undo(edit->edit, before);
    clear_composition(edit->edit);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_delete_backward(libliui_ui_text_edit *edit,
                                     bool word) {
    if (edit == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!edit->edit.has_selection() && edit->edit.cursor == 0) {
        return LIBLIUI_RESULT_OK;
    }
    const Snapshot before{edit->edit.text, edit->edit.cursor,
                          edit->edit.anchor};
    delete_backward_raw(edit->edit, word);
    push_undo(edit->edit, before);
    clear_composition(edit->edit);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_delete_forward(libliui_ui_text_edit *edit,
                                    bool word) {
    if (edit == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!edit->edit.has_selection() &&
        edit->edit.cursor >= edit->edit.text.size()) {
        return LIBLIUI_RESULT_OK;
    }
    const Snapshot before{edit->edit.text, edit->edit.cursor,
                          edit->edit.anchor};
    delete_forward_raw(edit->edit, word);
    push_undo(edit->edit, before);
    clear_composition(edit->edit);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_undo(libliui_ui_text_edit *edit,
                          bool *out_changed) {
    if (edit == nullptr || out_changed == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_changed = !edit->edit.undo.empty();
    if (!*out_changed) {
        return LIBLIUI_RESULT_OK;
    }
    try {
        edit->edit.redo.push_back(Snapshot{
            edit->edit.text, edit->edit.cursor, edit->edit.anchor});
        Snapshot snapshot = std::move(edit->edit.undo.back());
        edit->edit.undo.pop_back();
        restore_snapshot(edit->edit, std::move(snapshot));
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_text_edit_redo(libliui_ui_text_edit *edit,
                          bool *out_changed) {
    if (edit == nullptr || out_changed == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_changed = !edit->edit.redo.empty();
    if (!*out_changed) {
        return LIBLIUI_RESULT_OK;
    }
    try {
        edit->edit.undo.push_back(Snapshot{
            edit->edit.text, edit->edit.cursor, edit->edit.anchor});
        Snapshot snapshot = std::move(edit->edit.redo.back());
        edit->edit.redo.pop_back();
        restore_snapshot(edit->edit, std::move(snapshot));
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_text_edit_can_undo(const libliui_ui_text_edit *edit,
                              bool *out_can_undo) {
    if (edit == nullptr || out_can_undo == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_can_undo = !edit->edit.undo.empty();
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_can_redo(const libliui_ui_text_edit *edit,
                              bool *out_can_redo) {
    if (edit == nullptr || out_can_redo == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_can_redo = !edit->edit.redo.empty();
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_set_preedit(libliui_ui_text_edit *edit,
                                 const char *utf8,
                                 std::uint32_t length,
                                 std::int32_t cursor) {
    if (edit == nullptr || !valid_string(utf8, length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        edit->edit.preedit.assign(
            utf8 == nullptr ? "" : utf8, length);
        edit->edit.preedit_cursor =
            cursor < 0
                ? -1
                : std::min<std::int32_t>(
                      cursor,
                      static_cast<std::int32_t>(
                          edit->edit.preedit.size()));
        edit->edit.preedit_cursor_end = edit->edit.preedit_cursor;
        edit->edit.preedit_hints.clear();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_ui_text_edit_clear_preedit(libliui_ui_text_edit *edit) {
    if (edit == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    clear_composition(edit->edit);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_text_edit_apply_text_input(
    libliui_ui_text_edit *edit,
    const libliui_core_text_input_event *event,
    bool *out_text_changed) {
    if (edit == nullptr || event == nullptr ||
        out_text_changed == nullptr ||
        event->struct_size < text_input_event_base_size ||
        !valid_string(event->preedit, event->preedit_length) ||
        !valid_string(event->commit, event->commit_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const bool has_cursor_end =
        event->struct_size >=
        offsetof(libliui_core_text_input_event, preedit_cursor_end) +
            sizeof(event->preedit_cursor_end);
    const bool has_hints_pointer =
        event->struct_size >=
        offsetof(libliui_core_text_input_event, preedit_hints) +
            sizeof(event->preedit_hints);
    const bool has_hint_count =
        event->struct_size >=
        offsetof(libliui_core_text_input_event, preedit_hint_count) +
            sizeof(event->preedit_hint_count);
    if (has_hints_pointer && has_hint_count &&
        event->preedit_hint_count != 0 &&
        event->preedit_hints == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (has_hints_pointer && has_hint_count &&
        event->preedit_hint_count != 0) {
        for (std::uint32_t index = 0;
             index < event->preedit_hint_count; ++index) {
            const libliui_core_text_input_preedit_hint &hint =
                event->preedit_hints[index];
            if (hint.struct_size < sizeof(hint) ||
                hint.start > hint.end ||
                hint.end > event->preedit_length) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
    }
    try {
        TextEdit &state = edit->edit;
        const std::string_view preedit =
            event->preedit == nullptr
                ? std::string_view{}
                : std::string_view(event->preedit,
                                   event->preedit_length);
        const std::string_view commit =
            event->commit == nullptr
                ? std::string_view{}
                : std::string_view(event->commit,
                                   event->commit_length);
        const std::string previous_preedit = state.preedit;
        const Snapshot before{state.text, state.cursor, state.anchor};
        bool changed = false;

        const bool deleted =
            event->delete_before != 0 || event->delete_after != 0;
        if (deleted) {
            // The protocol measures delete_before/delete_after in bytes
            // around the selection, with preedit treated as zero-width in the
            // document. Snap to grapheme boundaries after clamping so a stale
            // count can never split a UTF-8 sequence.
            const auto [lo, hi] = state.selection();
            const std::size_t begin = grapheme::floor(
                state.text,
                lo - std::min<std::size_t>(lo, event->delete_before));
            const std::size_t end = grapheme::floor(
                state.text,
                hi + std::min<std::size_t>(
                         state.text.size() - hi,
                         event->delete_after));
            if (begin < end) {
                state.text.erase(begin, end - begin);
                state.cursor = begin;
                state.anchor = begin;
            }
            state.key_text_history.clear();
            state.clear_preedit_state();
            changed = begin < end;
        }

        if (!commit.empty()) {
            const std::string_view composition =
                previous_preedit.empty()
                    ? commit
                    : std::string_view(previous_preedit);
            const std::size_t remove =
                common_key_fallback_removal(state, composition);
            if (remove != 0) {
                state.text.erase(state.cursor - remove, remove);
                state.cursor -= remove;
                state.anchor = state.cursor;
                changed = true;
            }
            state.key_text_history.clear();
            std::string normalized;
            if (normalize_insert(commit, state.multiline, normalized)) {
                if (state.has_selection()) {
                    erase_selection_raw(state);
                }
                state.text.insert(state.cursor, normalized);
                state.cursor += normalized.size();
                state.anchor = state.cursor;
                changed = true;
            }
        } else if (!preedit.empty()) {
            const std::size_t remove =
                common_key_fallback_removal(state, preedit);
            if (remove != 0) {
                state.text.erase(state.cursor - remove, remove);
                state.cursor -= remove;
                state.anchor = state.cursor;
                changed = true;
            }
            state.key_text_history.clear();
        }

        state.preedit.assign(preedit);
        state.preedit_cursor =
            preedit.empty()
                ? -1
                : (event->preedit_cursor < 0
                       ? -1
                       : std::min<std::int32_t>(
                             event->preedit_cursor,
                             static_cast<std::int32_t>(
                                 state.preedit.size())));
        if (preedit.empty()) {
            state.preedit_cursor_end = -1;
            state.preedit_hints.clear();
        } else {
            const std::int32_t fallback_end = state.preedit_cursor;
            const std::int32_t requested_end =
                has_cursor_end ? event->preedit_cursor_end
                               : fallback_end;
            state.preedit_cursor_end =
                requested_end < 0
                    ? -1
                    : std::min<std::int32_t>(
                          requested_end,
                          static_cast<std::int32_t>(
                              state.preedit.size()));
            state.preedit_hints.clear();
            if (has_hints_pointer && has_hint_count &&
                event->preedit_hint_count != 0) {
                if (event->preedit_hints == nullptr) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                state.preedit_hints.reserve(event->preedit_hint_count);
                for (std::uint32_t index = 0;
                     index < event->preedit_hint_count; ++index) {
                    const libliui_core_text_input_preedit_hint &hint =
                        event->preedit_hints[index];
                    state.preedit_hints.push_back(hint);
                }
            }
        }

        if (changed) {
            if (state.text != before.text) {
                push_undo(state, before);
            }
            state.key_text_history.clear();
        }
        *out_text_changed = state.text != before.text;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

namespace {

libliui_result text_edit_event_handler(
    void *userdata, const libliui_ui_event *event, bool *out_handled) {
    if (userdata == nullptr || event == nullptr ||
        out_handled == nullptr ||
        event->struct_size < sizeof(libliui_ui_event)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_handled = false;
    auto *edit = static_cast<libliui_ui_text_edit *>(userdata);
    switch (event->type) {
        case LIBLIUI_UI_EVENT_TEXT_INPUT: {
            if (event->text_input == nullptr ||
                event->text_input->struct_size <
                    sizeof(libliui_core_text_input_event)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            bool changed = false;
            const libliui_result result =
                libliui_ui_text_edit_apply_text_input(
                    edit, event->text_input, &changed);
            if (result == LIBLIUI_RESULT_OK) {
                *out_handled = true;
            }
            return result;
        }
        case LIBLIUI_UI_EVENT_KEY: {
            const libliui_core_key_event *key = event->key;
            if (key == nullptr ||
                key->struct_size < sizeof(libliui_core_key_event)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            if (!key->pressed || key->text_length == 0 ||
                key->text == nullptr ||
                (key->mods & (LIBLIUI_CORE_MODIFIER_CTRL |
                              LIBLIUI_CORE_MODIFIER_ALT |
                              LIBLIUI_CORE_MODIFIER_SUPER)) != 0) {
                return LIBLIUI_RESULT_OK;
            }
            const libliui_result result =
                libliui_ui_text_edit_insert_key_text(
                    edit, key->text, key->text_length);
            if (result == LIBLIUI_RESULT_OK) {
                *out_handled = true;
            }
            return result;
        }
        case LIBLIUI_UI_EVENT_POINTER:
            return LIBLIUI_RESULT_OK;
        default:
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

} // namespace

extern "C" libliui_result
libliui_ui_text_edit_event_target(libliui_ui_text_edit *edit,
                                  libliui_ui_event_target *out_target) {
    if (edit == nullptr || out_target == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_target->struct_size = sizeof(libliui_ui_event_target);
    out_target->handler = text_edit_event_handler;
    out_target->userdata = edit;
    return LIBLIUI_RESULT_OK;
}

namespace {

constexpr std::uint32_t key_left = 0xff51u;
constexpr std::uint32_t key_up = 0xff52u;
constexpr std::uint32_t key_right = 0xff53u;
constexpr std::uint32_t key_down = 0xff54u;
constexpr std::uint32_t key_home = 0xff50u;
constexpr std::uint32_t key_end = 0xff57u;
constexpr std::uint32_t key_backspace = 0xff08u;
constexpr std::uint32_t key_delete = 0xffffu;
constexpr std::uint32_t key_return = 0xff0du;
constexpr std::uint32_t key_kp_enter = 0xff8du;
constexpr std::uint32_t key_escape = 0xff1bu;
constexpr std::uint32_t key_tab = 0xff09u;
constexpr std::uint32_t key_iso_left_tab = 0xfe20u;
constexpr std::uint32_t key_kp_home = 0xff95u;
constexpr std::uint32_t key_kp_left = 0xff96u;
constexpr std::uint32_t key_kp_up = 0xff97u;
constexpr std::uint32_t key_kp_right = 0xff98u;
constexpr std::uint32_t key_kp_down = 0xff99u;
constexpr std::uint32_t key_kp_end = 0xff9cu;
constexpr std::uint32_t key_kp_delete = 0xff9fu;

bool key_is_letter(std::uint32_t keysym, char lower) {
    return keysym == static_cast<std::uint32_t>(lower) ||
           keysym ==
               static_cast<std::uint32_t>(lower - 'a' + 'A');
}

void key_move_caret(TextEdit &edit, std::size_t target,
                    bool extend) {
    target = grapheme::floor(
        edit.text, std::min(target, edit.text.size()));
    edit.cursor = target;
    if (!extend) {
        edit.anchor = target;
    }
    clear_composition(edit);
}

std::size_t key_line_start(std::string_view text,
                           std::size_t offset) {
    offset = std::min(offset, text.size());
    while (offset > 0 && text[offset - 1] != '\n') {
        --offset;
    }
    return offset;
}

std::size_t key_line_end(std::string_view text,
                         std::size_t line_start) {
    std::size_t end = std::min(line_start, text.size());
    while (end < text.size() && text[end] != '\n') {
        ++end;
    }
    return end;
}

std::size_t key_line_column(std::string_view text,
                            std::size_t begin, std::size_t end) {
    begin = std::min(begin, text.size());
    end = std::min(end, text.size());
    std::size_t columns = 0;
    while (begin < end) {
        const std::size_t next = grapheme::next(text, begin);
        if (next <= begin) {
            break;
        }
        ++columns;
        if (next >= end) {
            break;
        }
        begin = next;
    }
    return columns;
}

std::size_t key_line_offset(std::string_view text,
                            std::size_t begin, std::size_t end,
                            std::size_t columns) {
    begin = std::min(begin, text.size());
    end = std::min(end, text.size());
    while (columns > 0 && begin < end) {
        const std::size_t next = grapheme::next(text, begin);
        if (next <= begin || next > end) {
            break;
        }
        begin = next;
        --columns;
    }
    return begin;
}

} // namespace

extern "C" libliui_result
libliui_ui_text_edit_key(libliui_ui_text_edit *edit,
                         const libliui_core_key_event *event,
                         std::uint32_t *out_action,
                         bool *out_changed) {
    if (edit == nullptr || event == nullptr ||
        out_action == nullptr || out_changed == nullptr ||
        event->struct_size < sizeof(*event) ||
        !valid_string(event->text, event->text_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_action = LIBLIUI_UI_TEXT_EDIT_KEY_IGNORED;
    *out_changed = false;
    if (!event->pressed) {
        return LIBLIUI_RESULT_OK;
    }
    try {
        TextEdit &state = edit->edit;
        const std::uint32_t mods = event->mods;
        const bool ctrl =
            (mods & LIBLIUI_CORE_MODIFIER_CTRL) != 0;
        const bool shift =
            (mods & LIBLIUI_CORE_MODIFIER_SHIFT) != 0;
        const bool alt =
            (mods & LIBLIUI_CORE_MODIFIER_ALT) != 0;
        const bool super =
            (mods & LIBLIUI_CORE_MODIFIER_SUPER) != 0;
        const std::uint32_t sym = event->keysym;
        const auto finish = [&](std::uint32_t action,
                                bool changed) {
            *out_action = action;
            *out_changed = changed;
            return LIBLIUI_RESULT_OK;
        };
        const auto state_changed = [&](std::size_t old_cursor,
                                       std::size_t old_anchor,
                                       bool old_preedit) {
            return state.cursor != old_cursor ||
                   state.anchor != old_anchor ||
                   old_preedit != !state.preedit.empty();
        };

        if (alt || super) {
            return finish(LIBLIUI_UI_TEXT_EDIT_KEY_IGNORED, false);
        }
        if (sym == key_escape) {
            return finish(LIBLIUI_UI_TEXT_EDIT_KEY_CANCEL, false);
        }
        if (sym == key_return || sym == key_kp_enter) {
            if (!state.multiline) {
                return finish(
                    LIBLIUI_UI_TEXT_EDIT_KEY_SUBMIT, false);
            }
            const libliui_result result =
                libliui_ui_text_edit_insert_text(edit, "\n", 1);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            return finish(LIBLIUI_UI_TEXT_EDIT_KEY_HANDLED, true);
        }
        if (sym == key_tab || sym == key_iso_left_tab) {
            return finish(LIBLIUI_UI_TEXT_EDIT_KEY_IGNORED, false);
        }

        if (ctrl) {
            if (key_is_letter(sym, 'a')) {
                const std::size_t old_cursor = state.cursor;
                const std::size_t old_anchor = state.anchor;
                const bool old_preedit = !state.preedit.empty();
                const libliui_result result =
                    libliui_ui_text_edit_select_all(edit);
                if (result != LIBLIUI_RESULT_OK) {
                    return result;
                }
                return finish(
                    LIBLIUI_UI_TEXT_EDIT_KEY_HANDLED,
                    state_changed(old_cursor, old_anchor,
                                  old_preedit));
            }
            if (key_is_letter(sym, 'c') ||
                key_is_letter(sym, 'x')) {
                if (!state.has_selection()) {
                    return finish(
                        LIBLIUI_UI_TEXT_EDIT_KEY_HANDLED, false);
                }
                return finish(
                    key_is_letter(sym, 'c')
                        ? LIBLIUI_UI_TEXT_EDIT_KEY_COPY
                        : LIBLIUI_UI_TEXT_EDIT_KEY_CUT,
                    false);
            }
            if (key_is_letter(sym, 'v')) {
                return finish(LIBLIUI_UI_TEXT_EDIT_KEY_PASTE, false);
            }
            if (key_is_letter(sym, 'z') ||
                key_is_letter(sym, 'y')) {
                bool changed = false;
                const libliui_result result =
                    (key_is_letter(sym, 'y') ||
                     (key_is_letter(sym, 'z') && shift))
                        ? libliui_ui_text_edit_redo(edit, &changed)
                        : libliui_ui_text_edit_undo(edit, &changed);
                if (result != LIBLIUI_RESULT_OK) {
                    return result;
                }
                return finish(LIBLIUI_UI_TEXT_EDIT_KEY_HANDLED,
                              changed);
            }
        }

        const bool left = sym == key_left || sym == key_kp_left;
        const bool right = sym == key_right || sym == key_kp_right;
        const bool up = sym == key_up || sym == key_kp_up;
        const bool down = sym == key_down || sym == key_kp_down;
        const bool home = sym == key_home || sym == key_kp_home;
        const bool end = sym == key_end || sym == key_kp_end;

        if (left || right) {
            const std::size_t old_cursor = state.cursor;
            const std::size_t old_anchor = state.anchor;
            const bool old_preedit = !state.preedit.empty();
            std::size_t target = state.cursor;
            if (state.has_selection() && !shift) {
                target = left ? state.selection().first
                              : state.selection().second;
            } else if (ctrl) {
                target = left
                             ? word_left(state.text, state.cursor)
                             : word_right(state.text, state.cursor);
            } else {
                target = left ? grapheme::prev(state.text, state.cursor)
                              : grapheme::next(state.text, state.cursor);
            }
            key_move_caret(state, target, shift);
            return finish(LIBLIUI_UI_TEXT_EDIT_KEY_HANDLED,
                          state_changed(old_cursor, old_anchor,
                                        old_preedit));
        }

        if (up || down) {
            if (ctrl || !state.multiline) {
                return finish(LIBLIUI_UI_TEXT_EDIT_KEY_IGNORED, false);
            }
            const std::size_t old_cursor = state.cursor;
            const std::size_t old_anchor = state.anchor;
            const bool old_preedit = !state.preedit.empty();
            const std::size_t line_start =
                key_line_start(state.text, state.cursor);
            const std::size_t line_end =
                key_line_end(state.text, line_start);
            const std::size_t column =
                key_line_column(state.text, line_start,
                                state.cursor);
            std::size_t target = state.cursor;
            if (down) {
                if (line_end < state.text.size()) {
                    const std::size_t next_start = line_end + 1;
                    const std::size_t next_end =
                        key_line_end(state.text, next_start);
                    target = key_line_offset(
                        state.text, next_start, next_end, column);
                } else {
                    target = line_end;
                }
            } else if (line_start > 0) {
                const std::size_t previous_end = line_start - 1;
                const std::size_t previous_start =
                    key_line_start(state.text, previous_end);
                target = key_line_offset(
                    state.text, previous_start, previous_end,
                    column);
            } else {
                target = line_start;
            }
            key_move_caret(state, target, shift);
            return finish(LIBLIUI_UI_TEXT_EDIT_KEY_HANDLED,
                          state_changed(old_cursor, old_anchor,
                                        old_preedit));
        }

        if (home || end) {
            const std::size_t old_cursor = state.cursor;
            const std::size_t old_anchor = state.anchor;
            const bool old_preedit = !state.preedit.empty();
            std::size_t target = 0;
            if (ctrl) {
                target = end ? state.text.size() : 0;
            } else if (end) {
                target = key_line_end(
                    state.text,
                    key_line_start(state.text, state.cursor));
            } else {
                target = key_line_start(state.text, state.cursor);
            }
            key_move_caret(state, target, shift);
            return finish(LIBLIUI_UI_TEXT_EDIT_KEY_HANDLED,
                          state_changed(old_cursor, old_anchor,
                                        old_preedit));
        }

        if (sym == key_backspace) {
            const bool will_change =
                state.has_selection() || state.cursor > 0;
            const libliui_result result =
                libliui_ui_text_edit_delete_backward(edit, ctrl);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            return finish(LIBLIUI_UI_TEXT_EDIT_KEY_HANDLED,
                          will_change);
        }
        if (sym == key_delete || sym == key_kp_delete) {
            const bool will_change =
                state.has_selection() ||
                state.cursor < state.text.size();
            const libliui_result result =
                libliui_ui_text_edit_delete_forward(edit, ctrl);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            return finish(LIBLIUI_UI_TEXT_EDIT_KEY_HANDLED,
                          will_change);
        }

        if (ctrl) {
            return finish(LIBLIUI_UI_TEXT_EDIT_KEY_IGNORED, false);
        }
        if (event->text_length != 0) {
            const libliui_result result =
                libliui_ui_text_edit_insert_key_text(
                    edit, event->text, event->text_length);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            return finish(LIBLIUI_UI_TEXT_EDIT_KEY_HANDLED, true);
        }
        return finish(LIBLIUI_UI_TEXT_EDIT_KEY_IGNORED, false);
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
