#include <cstdio>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "libliui/core/text.h"
#include "libliui/core/text.hpp"
#include "libliui/ui/text_edit.hpp"

namespace {

int failures = 0;

void check(bool condition, std::string_view message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "text_edit test: %s\n",
                     std::string(message).c_str());
    }
}

template <typename T>
void expect_ok(const std::expected<T, libliui::ui::Error> &value,
               std::string_view message) {
    check(value.has_value(), message);
}

} // namespace

int main() {
    using libliui::ui::TextEdit;

    auto created = TextEdit::create(true);
    check(created.has_value(), "create multiline");
    if (!created) {
        return 1;
    }
    TextEdit edit = std::move(*created);
    check(edit.text().empty() && edit.cursor() == 0 &&
              edit.anchor() == 0,
          "empty initial state");

    expect_ok(edit.set_text("hello"), "set text");
    check(edit.text() == "hello", "set text value");
    check(edit.cursor() == 5 && edit.anchor() == 5,
          "set text caret at end");

    expect_ok(edit.set_selection(0, 5), "select all");
    check(edit.has_selection() && edit.selection() == "hello",
          "selection text");
    expect_ok(edit.insert_text("world"), "replace selection");
    check(edit.text() == "world", "replacement text");
    auto undone = edit.undo();
    check(undone && *undone && edit.text() == "hello",
          "undo replacement");
    check(edit.anchor() == 0 && edit.cursor() == 5,
          "undo restores selection");
    auto redone = edit.redo();
    check(redone && *redone && edit.text() == "world",
          "redo replacement");

    expect_ok(edit.set_text("one two"), "word setup");
    expect_ok(edit.select_word(5), "select word");
    check(edit.selection() == "two", "word selection");
    expect_ok(edit.set_text("e\u0301"), "grapheme setup");
    expect_ok(edit.delete_backward(), "delete grapheme");
    check(edit.text().empty(), "grapheme deleted as one unit");
    {
        std::uint32_t next = 0;
        const std::string combining = "e\xcc\x81";
        check(libliui_core_text_grapheme_next(
                  combining.data(),
                  static_cast<std::uint32_t>(combining.size()), 0,
                  &next) == LIBLIUI_RESULT_OK &&
                  next == combining.size(),
              "public core grapheme boundary");
        const auto wrapped =
            libliui::core::grapheme_next(combining, 0);
        check(wrapped && *wrapped == combining.size(),
              "core grapheme C++ wrapper");
    }

    auto single = TextEdit::create(false);
    check(single.has_value(), "create single line");
    if (single) {
        expect_ok(single->insert_text("a\nb\tc"), "single line insert");
        check(single->text() == "a b c", "single line normalization");
    }

    expect_ok(edit.set_text("start"), "ime setup");
    expect_ok(edit.insert_key_text("ni"), "key text fallback");
    check(edit.text() == "startni", "key text inserted");
    libliui::core::TextInputEvent preedit_event{};
    preedit_event.preedit = "ni";
    preedit_event.preedit_cursor = 1;
    auto preedit_changed = edit.apply_text_input(preedit_event);
    check(preedit_changed && *preedit_changed &&
              edit.text() == "start" && edit.preedit() == "ni" &&
              edit.preedit_cursor() == 1,
          "preedit removes key fallback");
    libliui::core::TextInputEvent commit_event{};
    commit_event.commit = "\u4f60";
    auto commit_changed = edit.apply_text_input(commit_event);
    check(commit_changed && *commit_changed &&
              edit.text() == "start\u4f60" &&
              edit.preedit().empty(),
          "ime commit");
    auto commit_undo = edit.undo();
    check(commit_undo && *commit_undo &&
              edit.text() == "start",
          "ime commit undo goes to pre-commit text");

    expect_ok(edit.set_text("ab"), "batch setup");
    libliui::core::TextInputEvent batch_event{};
    batch_event.delete_before = 1;
    batch_event.commit = "c";
    auto batch_changed = edit.apply_text_input(batch_event);
    check(batch_changed && *batch_changed &&
              edit.text() == "ac",
          "text input batch result");
    auto batch_undo = edit.undo();
    check(batch_undo && *batch_undo && edit.text() == "ab",
          "text input batch groups undo");

    expect_ok(edit.set_preedit("pre", 2), "set preedit");
    const char *preedit_data = nullptr;
    std::uint32_t preedit_length = 0;
    std::int32_t preedit_cursor = -1;
    check(libliui_ui_text_edit_get_preedit(
              nullptr, &preedit_data, &preedit_length,
              &preedit_cursor) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "reject null edit");
    check(edit.preedit() == "pre" && edit.preedit_cursor() == 2,
          "preedit round trip");
    expect_ok(edit.clear_preedit(), "clear preedit");
    check(edit.preedit().empty() && edit.preedit_cursor() == -1,
          "cleared preedit");

    auto bounded = TextEdit::create(true, 2);
    check(bounded.has_value(), "create bounded undo");
    if (bounded) {
        expect_ok(bounded->set_text(""), "bounded setup");
        expect_ok(bounded->insert_text("a"), "bounded a");
        expect_ok(bounded->insert_text("b"), "bounded b");
        expect_ok(bounded->insert_text("c"), "bounded c");
        check(bounded->text() == "abc", "bounded text");
        auto first = bounded->undo();
        auto second = bounded->undo();
        check(first && second && *first && *second &&
                  bounded->text() == "a" && !bounded->can_undo(),
              "bounded undo limit");
        auto redo_one = bounded->redo();
        auto redo_two = bounded->redo();
        check(redo_one && redo_two && *redo_one && *redo_two &&
                  bounded->text() == "abc",
              "bounded redo");
    }

    expect_ok(edit.set_text("reset"), "text reset");
    check(!edit.can_undo() && !edit.can_redo(),
          "set text clears history");

    libliui_ui_text_edit *raw = nullptr;
    libliui_ui_text_edit_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.flags = LIBLIUI_UI_TEXT_EDIT_MULTILINE;
    check(libliui_ui_text_edit_create(&desc, &raw) ==
              LIBLIUI_RESULT_OK &&
              raw != nullptr,
          "raw create");
    if (raw != nullptr) {
        const char *text = nullptr;
        std::uint32_t length = 0;
        check(libliui_ui_text_edit_set_text(raw, "raw", 3) ==
                  LIBLIUI_RESULT_OK,
              "raw set text");
        check(libliui_ui_text_edit_get_text(raw, &text, &length) ==
                  LIBLIUI_RESULT_OK &&
                  length == 3 &&
                  std::string_view(text, length) == "raw",
              "raw get text");
        libliui_ui_text_edit_destroy(raw);
    }

    return failures == 0 ? 0 : 1;
}
