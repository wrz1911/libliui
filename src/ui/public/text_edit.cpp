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

std::size_t ceil(std::string_view text, std::size_t offset) {
    std::uint32_t result = 0;
    const libliui_result status = libliui_core_text_grapheme_ceil(
        text.empty() ? nullptr : text.data(),
        static_cast<std::uint32_t>(text.size()),
        static_cast<std::uint32_t>(
            std::min(offset, text.size())),
        &result);
    return status == LIBLIUI_RESULT_OK ? result : text.size();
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
        edit.cursor != edit.text.size() ||
        edit.text.size() < remove_length ||
        edit.text.compare(edit.text.size() - remove_length,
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
    edit.preedit.clear();
    edit.preedit_cursor = -1;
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
    edit.preedit.clear();
    edit.preedit_cursor = -1;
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
        edit->edit.preedit.clear();
        edit->edit.preedit_cursor = -1;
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
            edit->edit.text.erase(edit->edit.text.size() - remove);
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
        event->struct_size < sizeof(*event) ||
        !valid_string(event->preedit, event->preedit_length) ||
        !valid_string(event->commit, event->commit_length)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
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
            if (state.has_selection()) {
                erase_selection_raw(state);
            } else {
                for (std::uint32_t index = 0;
                     index < event->delete_before; ++index) {
                    delete_backward_raw(state, false);
                }
                for (std::uint32_t index = 0;
                     index < event->delete_after; ++index) {
                    delete_forward_raw(state, false);
                }
            }
            state.key_text_history.clear();
            state.preedit.clear();
            state.preedit_cursor = -1;
            changed = true;
        }

        if (!commit.empty()) {
            const std::string_view composition =
                previous_preedit.empty()
                    ? commit
                    : std::string_view(previous_preedit);
            const std::size_t remove =
                common_key_fallback_removal(state, composition);
            if (remove != 0) {
                state.text.erase(state.text.size() - remove);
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
                state.text.erase(state.text.size() - remove);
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
