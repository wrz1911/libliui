#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/core/input.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/event.hpp"
#include "libliui/ui/text_edit.h"

namespace libliui::ui {

enum class TextEditKeyAction : std::uint32_t {
    ignored = LIBLIUI_UI_TEXT_EDIT_KEY_IGNORED,
    handled = LIBLIUI_UI_TEXT_EDIT_KEY_HANDLED,
    copy = LIBLIUI_UI_TEXT_EDIT_KEY_COPY,
    cut = LIBLIUI_UI_TEXT_EDIT_KEY_CUT,
    paste = LIBLIUI_UI_TEXT_EDIT_KEY_PASTE,
    submit = LIBLIUI_UI_TEXT_EDIT_KEY_SUBMIT,
    cancel = LIBLIUI_UI_TEXT_EDIT_KEY_CANCEL
};

struct TextEditKeyResult {
    TextEditKeyAction action = TextEditKeyAction::ignored;
    bool changed = false;
};

class TextEdit {
public:
    TextEdit(const TextEdit &) = delete;
    TextEdit &operator=(const TextEdit &) = delete;

    TextEdit(TextEdit &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

    TextEdit &operator=(TextEdit &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_ui_text_edit_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    ~TextEdit() {
        if (handle_ != nullptr) {
            libliui_ui_text_edit_destroy(handle_);
        }
    }

    // Non-owning handle for interoperating with the C API (for example
    // ui::TextLayout). Do not destroy or outlive the TextEdit.
    [[nodiscard]] libliui_ui_text_edit *native_handle() const noexcept {
        return handle_;
    }

    [[nodiscard]] std::expected<EventTarget, Error>
    event_target() const {
        EventTarget target{};
        const libliui_result result =
            libliui_ui_text_edit_event_target(handle_, &target);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return target;
    }

    /*
     * Caller-driven key mapping. The keyboard owner decides which keys reach
     * this method; it does not take focus, capture the keyboard, or handle
     * global shortcuts. COPY/CUT leave the selection in place, and PASTE only
     * asks the caller to supply clipboard text through insert_text().
     */
    [[nodiscard]] std::expected<TextEditKeyResult, Error>
    handle_key(const core::KeyEvent &event) {
        if (!fits(event.text.size())) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_core_key_event native{};
        native.struct_size = sizeof(native);
        native.keysym = event.keysym;
        native.mods = event.mods;
        native.serial = event.serial;
        native.pressed = event.pressed;
        native.repeat = event.repeat;
        native.text =
            event.text.empty() ? nullptr : event.text.data();
        native.text_length =
            static_cast<std::uint32_t>(event.text.size());
        std::uint32_t action = 0;
        bool changed = false;
        const libliui_result result = libliui_ui_text_edit_key(
            handle_, &native, &action, &changed);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return TextEditKeyResult{
            static_cast<TextEditKeyAction>(action), changed};
    }

    static std::expected<TextEdit, Error>
    create(bool multiline = true, std::uint32_t max_undo = 0) {
        libliui_ui_text_edit_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.flags = multiline ? LIBLIUI_UI_TEXT_EDIT_MULTILINE
                               : LIBLIUI_UI_TEXT_EDIT_NONE;
        desc.max_undo = max_undo;
        libliui_ui_text_edit *handle = nullptr;
        const libliui_result result =
            libliui_ui_text_edit_create(&desc, &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return TextEdit(handle);
    }

    [[nodiscard]] std::string_view text() const {
        const char *data = nullptr;
        std::uint32_t length = 0;
        if (libliui_ui_text_edit_get_text(handle_, &data, &length) !=
            LIBLIUI_RESULT_OK) {
            return {};
        }
        return data == nullptr ? std::string_view{}
                               : std::string_view(data, length);
    }

    [[nodiscard]] std::string_view preedit() const {
        const char *data = nullptr;
        std::uint32_t length = 0;
        std::int32_t cursor = -1;
        if (libliui_ui_text_edit_get_preedit(handle_, &data, &length,
                                             &cursor) !=
            LIBLIUI_RESULT_OK) {
            return {};
        }
        return data == nullptr ? std::string_view{}
                               : std::string_view(data, length);
    }

    [[nodiscard]] std::int32_t preedit_cursor() const {
        const char *data = nullptr;
        std::uint32_t length = 0;
        std::int32_t cursor = -1;
        (void)libliui_ui_text_edit_get_preedit(
            handle_, &data, &length, &cursor);
        return cursor;
    }

    [[nodiscard]] std::int32_t preedit_cursor_end() const {
        std::int32_t cursor_end = -1;
        (void)libliui_ui_text_edit_get_preedit_range(handle_,
                                                     &cursor_end);
        return cursor_end;
    }

    [[nodiscard]] std::span<
        const libliui_core_text_input_preedit_hint>
    preedit_hints() const {
        const libliui_core_text_input_preedit_hint *hints = nullptr;
        std::uint32_t count = 0;
        if (libliui_ui_text_edit_get_preedit_hints(
                handle_, &hints, &count) != LIBLIUI_RESULT_OK) {
            return {};
        }
        return hints == nullptr
                   ? std::span<
                         const libliui_core_text_input_preedit_hint>{}
                   : std::span<
                         const libliui_core_text_input_preedit_hint>(
                         hints, count);
    }

    [[nodiscard]] std::size_t anchor() const {
        std::uint32_t anchor = 0;
        std::uint32_t cursor = 0;
        (void)libliui_ui_text_edit_get_selection(handle_, &anchor,
                                                 &cursor);
        return anchor;
    }

    [[nodiscard]] std::size_t cursor() const {
        std::uint32_t anchor = 0;
        std::uint32_t cursor = 0;
        (void)libliui_ui_text_edit_get_selection(handle_, &anchor,
                                                 &cursor);
        return cursor;
    }

    [[nodiscard]] bool has_selection() const {
        return anchor() != cursor();
    }

    [[nodiscard]] std::string_view selection() const {
        const std::size_t first = anchor();
        const std::size_t second = cursor();
        const std::size_t begin = std::min(first, second);
        const std::size_t end = std::max(first, second);
        const std::string_view value = text();
        if (begin > value.size() || end > value.size()) {
            return {};
        }
        return value.substr(begin, end - begin);
    }

    [[nodiscard]] bool can_undo() const {
        bool value = false;
        (void)libliui_ui_text_edit_can_undo(handle_, &value);
        return value;
    }

    [[nodiscard]] bool can_redo() const {
        bool value = false;
        (void)libliui_ui_text_edit_can_redo(handle_, &value);
        return value;
    }

    std::expected<void, Error> set_text(std::string_view value) {
        return text_call(libliui_ui_text_edit_set_text, value);
    }

    std::expected<void, Error> set_selection(std::size_t anchor,
                                             std::size_t cursor) {
        if (!fits(anchor) || !fits(cursor)) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_ui_text_edit_set_selection(
            handle_, static_cast<std::uint32_t>(anchor),
            static_cast<std::uint32_t>(cursor)));
    }

    std::expected<void, Error> select_all() {
        return to_expected(libliui_ui_text_edit_select_all(handle_));
    }

    std::expected<void, Error> select_word(std::size_t byte_offset) {
        if (!fits(byte_offset)) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_ui_text_edit_select_word(
            handle_, static_cast<std::uint32_t>(byte_offset)));
    }

    std::expected<void, Error> select_paragraph(std::size_t byte_offset) {
        if (!fits(byte_offset)) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_ui_text_edit_select_paragraph(
            handle_, static_cast<std::uint32_t>(byte_offset)));
    }

    std::expected<void, Error> insert_text(std::string_view value) {
        return text_call(libliui_ui_text_edit_insert_text, value);
    }

    std::expected<void, Error> insert_key_text(std::string_view value) {
        return text_call(libliui_ui_text_edit_insert_key_text, value);
    }

    std::expected<void, Error> discard_key_fallback(
        std::string_view value) {
        return text_call(
            libliui_ui_text_edit_discard_key_fallback, value);
    }

    std::expected<bool, Error> erase_selection() {
        bool changed = false;
        const libliui_result result =
            libliui_ui_text_edit_erase_selection(handle_, &changed);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return changed;
    }

    std::expected<void, Error> delete_backward(bool word = false) {
        return to_expected(
            libliui_ui_text_edit_delete_backward(handle_, word));
    }

    std::expected<void, Error> delete_forward(bool word = false) {
        return to_expected(
            libliui_ui_text_edit_delete_forward(handle_, word));
    }

    std::expected<bool, Error> undo() {
        bool changed = false;
        const libliui_result result =
            libliui_ui_text_edit_undo(handle_, &changed);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return changed;
    }

    std::expected<bool, Error> redo() {
        bool changed = false;
        const libliui_result result =
            libliui_ui_text_edit_redo(handle_, &changed);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return changed;
    }

    std::expected<void, Error> set_preedit(std::string_view value,
                                           std::int32_t cursor) {
        if (!fits(value.size())) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_ui_text_edit_set_preedit(
            handle_, value.empty() ? nullptr : value.data(),
            static_cast<std::uint32_t>(value.size()), cursor));
    }

    std::expected<void, Error> clear_preedit() {
        return to_expected(
            libliui_ui_text_edit_clear_preedit(handle_));
    }

    std::expected<bool, Error>
    apply_text_input(const core::TextInputEvent &event) {
        if (!fits(event.preedit.size()) || !fits(event.commit.size())) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_core_text_input_event public_event{};
        public_event.struct_size = sizeof(public_event);
        public_event.preedit_cursor = event.preedit_cursor;
        public_event.preedit_cursor_end =
            event.preedit_cursor_end;
        public_event.delete_before = event.delete_before;
        public_event.delete_after = event.delete_after;
        public_event.preedit =
            event.preedit.empty() ? nullptr : event.preedit.data();
        public_event.preedit_length =
            static_cast<std::uint32_t>(event.preedit.size());
        public_event.commit =
            event.commit.empty() ? nullptr : event.commit.data();
        public_event.commit_length =
            static_cast<std::uint32_t>(event.commit.size());
        public_event.action = event.action;
        public_event.action_serial = event.action_serial;
        std::vector<libliui_core_text_input_preedit_hint> hints;
        hints.reserve(event.preedit_hints.size());
        for (const core::TextInputPreeditHint &hint :
             event.preedit_hints) {
            libliui_core_text_input_preedit_hint public_hint{};
            public_hint.struct_size = sizeof(public_hint);
            public_hint.start = hint.start;
            public_hint.end = hint.end;
            public_hint.style = static_cast<std::uint32_t>(hint.style);
            hints.push_back(public_hint);
        }
        public_event.preedit_hints =
            hints.empty() ? nullptr : hints.data();
        public_event.preedit_hint_count =
            static_cast<std::uint32_t>(hints.size());
        bool changed = false;
        const libliui_result result =
            libliui_ui_text_edit_apply_text_input(
                handle_, &public_event, &changed);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return changed;
    }

private:
    using TextCall = libliui_result (*)(
        libliui_ui_text_edit *, const char *, std::uint32_t);

    explicit TextEdit(libliui_ui_text_edit *handle) noexcept
    : handle_(handle) {}

    static bool fits(std::size_t value) {
        return value <= std::numeric_limits<std::uint32_t>::max();
    }

    std::expected<void, Error> text_call(TextCall call,
                                         std::string_view value) {
        if (!fits(value.size())) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(call(handle_, value.empty() ? nullptr
                                                      : value.data(),
                                static_cast<std::uint32_t>(
                                    value.size())));
    }

    libliui_ui_text_edit *handle_ = nullptr;
};

} // namespace libliui::ui
