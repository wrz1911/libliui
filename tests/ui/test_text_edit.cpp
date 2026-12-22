#include <cstdio>
#include <cstddef>
#include <cstdint>
#include <array>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

#include "libliui/core/text.h"
#include "libliui/core/text.hpp"
#include "libliui/ui/text_edit.hpp"
#include "libliui/ui/text_layout.hpp"
#include "libliui/ui/theme.hpp"
#include "libliui/ui/markdown_edit.hpp"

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
    const std::array<libliui::core::TextInputPreeditHint, 1>
        preedit_hints{{
            {1, 2, libliui::core::TextInputPreeditStyle::selection},
        }};
    preedit_event.preedit_cursor_end = 2;
    preedit_event.preedit_hints = preedit_hints;
    auto range_changed = edit.apply_text_input(preedit_event);
    check(range_changed &&
              edit.preedit_cursor_end() == 2 &&
              edit.preedit_hints().size() == 1 &&
              edit.preedit_hints()[0].start == 1 &&
              edit.preedit_hints()[0].end == 2 &&
              edit.preedit_hints()[0].style ==
                  static_cast<std::uint32_t>(
                      libliui::core::TextInputPreeditStyle::selection),
          "preedit range and hints are retained");
    libliui_core_text_input_event legacy_preedit{};
    legacy_preedit.struct_size =
        static_cast<std::uint32_t>(
            offsetof(libliui_core_text_input_event,
                     preedit_cursor_end));
    legacy_preedit.preedit = "old";
    legacy_preedit.preedit_length = 3;
    legacy_preedit.preedit_cursor = 1;
    bool legacy_changed = false;
    check(libliui_ui_text_edit_apply_text_input(
              edit.native_handle(), &legacy_preedit,
              &legacy_changed) == LIBLIUI_RESULT_OK &&
              edit.preedit() == "old" &&
              edit.preedit_cursor() == 1 &&
              edit.preedit_cursor_end() == 1 &&
              edit.preedit_hints().empty(),
          "legacy preedit event is accepted without hints");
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

    // input-method delete lengths are bytes, not grapheme counts.
    expect_ok(edit.set_text("a\u4f60b"), "ime byte delete setup");
    expect_ok(edit.set_selection(4, 4), "ime byte delete cursor");
    {
        libliui::core::TextInputEvent event{};
        event.delete_before = 3;
        auto changed = edit.apply_text_input(event);
        check(changed && *changed && edit.text() == "ab",
              "delete_before counts UTF-8 bytes");
    }
    expect_ok(edit.set_text("a\u4f60b"), "ime byte delete after setup");
    expect_ok(edit.set_selection(1, 1), "ime byte delete after cursor");
    {
        libliui::core::TextInputEvent event{};
        event.delete_after = 3;
        auto changed = edit.apply_text_input(event);
        check(changed && *changed && edit.text() == "ab",
              "delete_after counts UTF-8 bytes");
    }
    expect_ok(edit.set_text("abcdef"), "ime selection delete setup");
    expect_ok(edit.set_selection(2, 4), "ime selection delete range");
    {
        libliui::core::TextInputEvent event{};
        event.delete_before = 1;
        event.delete_after = 1;
        event.commit = "X";
        auto changed = edit.apply_text_input(event);
        check(changed && *changed && edit.text() == "aXf",
              "delete range covers selection and surrounding bytes");
        auto undone = edit.undo();
        check(undone && *undone && edit.text() == "abcdef",
              "ime selection batch undo");
    }

    // Key-text fallback must be removed at the caret, not only at the end
    // of the document.
    expect_ok(edit.set_text("ab"), "mid-document fallback setup");
    expect_ok(edit.set_selection(1, 1), "mid-document fallback cursor");
    expect_ok(edit.insert_key_text("ni"), "mid-document key fallback");
    check(edit.text() == "anib", "mid-document key fallback inserted");
    {
        libliui::core::TextInputEvent event{};
        event.preedit = "ni";
        event.preedit_cursor = 2;
        auto changed = edit.apply_text_input(event);
        check(changed && *changed && edit.text() == "ab" &&
                  edit.cursor() == 1 && edit.preedit() == "ni",
              "preedit removes key fallback at the caret");
    }
    {
        libliui::core::TextInputEvent event{};
        event.commit = "\u4f60";
        auto changed = edit.apply_text_input(event);
        check(changed && *changed && edit.text() == "a\u4f60b" &&
                  edit.cursor() == 4 && edit.preedit().empty(),
              "commit lands at the caret after preedit");
    }

    using libliui::ui::TextEditKeyAction;
    constexpr std::uint32_t kLeft = 0xff51u;
    constexpr std::uint32_t kUp = 0xff52u;
    constexpr std::uint32_t kRight = 0xff53u;
    constexpr std::uint32_t kDown = 0xff54u;
    constexpr std::uint32_t kHome = 0xff50u;
    constexpr std::uint32_t kEnd = 0xff57u;
    constexpr std::uint32_t kBackspace = 0xff08u;
    constexpr std::uint32_t kDelete = 0xffffu;
    constexpr std::uint32_t kReturn = 0xff0du;
    constexpr std::uint32_t kEscape = 0xff1bu;
    constexpr std::uint32_t kTab = 0xff09u;
    const std::uint32_t kShift = LIBLIUI_CORE_MODIFIER_SHIFT;
    const std::uint32_t kCtrl = LIBLIUI_CORE_MODIFIER_CTRL;
    const auto key = [](std::uint32_t keysym, std::uint32_t mods = 0,
                        std::string_view text = {}) {
        libliui::core::KeyEvent event;
        event.keysym = keysym;
        event.mods = mods;
        event.pressed = true;
        event.text = text;
        return event;
    };
    const auto expect_key =
        [&](TextEdit &target, const libliui::core::KeyEvent &event,
            TextEditKeyAction action, bool changed,
            std::string_view message) {
            auto result = target.handle_key(event);
            check(result && result->action == action &&
                      result->changed == changed,
                  message);
        };
    {
        libliui_core_key_event raw{};
        std::uint32_t action = 0;
        bool changed = false;
        check(libliui_ui_text_edit_key(nullptr, &raw, &action,
                                       &changed) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "key helper rejects a null edit");
        raw.struct_size = sizeof(raw);
        raw.pressed = true;
        check(libliui_ui_text_edit_key(edit.native_handle(), &raw,
                                       &action, &changed) ==
                      LIBLIUI_RESULT_OK &&
                  action == LIBLIUI_UI_TEXT_EDIT_KEY_IGNORED &&
                  !changed,
              "key helper ignores a key without text");
        raw.struct_size = 0;
        check(libliui_ui_text_edit_key(edit.native_handle(), &raw,
                                       &action, &changed) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "key helper rejects an undersized event");
        raw.struct_size = sizeof(raw);
        raw.text_length = 1;
        raw.text = nullptr;
        check(libliui_ui_text_edit_key(edit.native_handle(), &raw,
                                       &action, &changed) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "key helper rejects text without a pointer");
    }

    expect_ok(edit.set_text("hello world"), "keymap setup");
    expect_ok(edit.set_selection(11, 11), "keymap cursor");
    expect_key(edit, key(kLeft), TextEditKeyAction::handled, true,
               "Left moves the caret");
    check(edit.cursor() == 10 && edit.anchor() == 10,
          "Left caret result");
    expect_key(edit, key(kLeft, kShift), TextEditKeyAction::handled,
               true, "Shift+Left extends selection");
    check(edit.cursor() == 9 && edit.anchor() == 10 &&
              edit.selection() == "l",
          "Shift+Left selection result");
    expect_key(edit, key(kLeft), TextEditKeyAction::handled, true,
               "Left collapses selection");
    check(edit.cursor() == 9 && edit.anchor() == 9,
          "collapsed selection result");
    expect_key(edit, key(kRight, kCtrl), TextEditKeyAction::handled,
               true, "Ctrl+Right moves by word");
    check(edit.cursor() == 11, "word movement result");

    expect_ok(edit.set_text("one\ntwo"), "keymap lines setup");
    expect_ok(edit.set_selection(7, 7), "keymap lines cursor");
    expect_key(edit, key(kHome), TextEditKeyAction::handled, true,
               "Home moves to logical line start");
    check(edit.cursor() == 4 && edit.anchor() == 4,
          "Home line start result");
    expect_key(edit, key(kEnd, kShift), TextEditKeyAction::handled,
               true, "Shift+End selects to line end");
    check(edit.cursor() == 7 && edit.anchor() == 4 &&
              edit.selection() == "two",
          "Shift+End line selection result");
    expect_key(edit, key(kHome, kCtrl), TextEditKeyAction::handled,
               true, "Ctrl+Home moves to document start");
    check(edit.cursor() == 0 && edit.anchor() == 0,
          "Ctrl+Home result");
    expect_key(edit, key(kEnd, kCtrl), TextEditKeyAction::handled,
               true, "Ctrl+End moves to document end");
    check(edit.cursor() == 7 && edit.anchor() == 7,
          "Ctrl+End result");

    expect_ok(edit.set_text("abc\ndefgh"), "keymap vertical setup");
    expect_ok(edit.set_selection(2, 2), "keymap vertical cursor");
    expect_key(edit, key(kDown), TextEditKeyAction::handled, true,
               "Down moves to the next logical line");
    check(edit.cursor() == 6, "Down keeps the grapheme column");
    expect_key(edit, key(kUp), TextEditKeyAction::handled, true,
               "Up moves to the previous logical line");
    check(edit.cursor() == 2, "Up keeps the grapheme column");
    expect_key(edit, key(kUp), TextEditKeyAction::handled, true,
               "Up on the first line clamps to its start");
    check(edit.cursor() == 0, "first-line Up result");

    expect_ok(edit.set_text("one two"), "keymap word delete setup");
    expect_ok(edit.set_selection(7, 7), "keymap word delete cursor");
    expect_key(edit, key(kBackspace, kCtrl),
               TextEditKeyAction::handled, true,
               "Ctrl+Backspace deletes a word");
    check(edit.text() == "one " && edit.cursor() == 4,
          "Ctrl+Backspace result");
    expect_ok(edit.set_text("abc"), "keymap delete setup");
    expect_ok(edit.set_selection(2, 2), "keymap delete cursor");
    expect_key(edit, key(kBackspace), TextEditKeyAction::handled, true,
               "Backspace deletes one grapheme");
    check(edit.text() == "ac" && edit.cursor() == 1,
          "Backspace result");
    expect_key(edit, key(kDelete), TextEditKeyAction::handled, true,
               "Delete removes forward");
    check(edit.text() == "a", "Delete result");

    expect_ok(edit.set_text("base"), "keymap undo setup");
    expect_ok(edit.insert_text("X"), "keymap undo insert");
    expect_key(edit, key('z', kCtrl), TextEditKeyAction::handled, true,
               "Ctrl+Z undoes");
    check(edit.text() == "base", "Ctrl+Z result");
    expect_key(edit, key('z', kCtrl | kShift),
               TextEditKeyAction::handled, true,
               "Ctrl+Shift+Z redoes");
    check(edit.text() == "baseX", "Ctrl+Shift+Z result");
    expect_key(edit, key('z', kCtrl), TextEditKeyAction::handled, true,
               "Ctrl+Z undoes again");
    expect_key(edit, key('y', kCtrl), TextEditKeyAction::handled, true,
               "Ctrl+Y redoes");
    check(edit.text() == "baseX", "Ctrl+Y result");

    expect_ok(edit.set_text("abc"), "keymap select-all setup");
    expect_ok(edit.set_selection(1, 1), "keymap select-all cursor");
    expect_key(edit, key('a', kCtrl), TextEditKeyAction::handled, true,
               "Ctrl+A selects all");
    check(edit.anchor() == 0 && edit.cursor() == 3 &&
              edit.selection() == "abc",
          "Ctrl+A result");

    expect_ok(edit.set_text("x"), "keymap text setup");
    expect_ok(edit.set_selection(1, 1), "keymap text cursor");
    expect_key(edit, key('a', 0, "a"), TextEditKeyAction::handled, true,
               "printable key inserts text");
    check(edit.text() == "xa", "printable key result");
    expect_key(edit, key(0, 0, "\u00e9"), TextEditKeyAction::handled,
               true, "text-only key inserts UTF-8 text");
    check(edit.text() == "xa\u00e9", "UTF-8 key text result");

    expect_ok(edit.set_text("hello"), "keymap clipboard setup");
    expect_ok(edit.set_selection(0, 2), "keymap clipboard selection");
    expect_key(edit, key('c', kCtrl), TextEditKeyAction::copy, false,
               "Ctrl+C requests copy");
    check(edit.text() == "hello" && edit.selection() == "he",
          "copy leaves state untouched");
    expect_key(edit, key('x', kCtrl), TextEditKeyAction::cut, false,
               "Ctrl+X requests cut");
    check(edit.text() == "hello" && edit.selection() == "he",
          "cut leaves selection for the caller");
    expect_key(edit, key('v', kCtrl), TextEditKeyAction::paste, false,
               "Ctrl+V requests paste");
    expect_ok(edit.set_selection(2, 2), "keymap Enter cursor");
    expect_key(edit, key(kReturn, 0), TextEditKeyAction::handled, true,
               "multiline Enter inserts a newline");
    check(edit.text() == "he\nllo",
          "multiline Enter result");
    expect_key(edit, key(kEscape), TextEditKeyAction::cancel, false,
               "Escape requests cancel");
    expect_key(edit, key(kLeft, 0, "a"), TextEditKeyAction::handled,
               true, "movement keys do not insert their text");
    check(edit.text() == "he\nllo", "movement text is ignored");
    {
        libliui::core::KeyEvent release = key(kLeft);
        release.pressed = false;
        expect_key(edit, release, TextEditKeyAction::ignored, false,
                   "key release is ignored");
        expect_key(edit, key(0xffc1u), TextEditKeyAction::ignored, false,
                   "unknown key is ignored");
    }
    expect_ok(edit.set_preedit("pre", 2), "keymap preedit setup");
    expect_ok(edit.set_selection(0, 0), "keymap preedit selection");
    expect_ok(edit.set_preedit("pre", 2), "keymap preedit restore");
    expect_key(edit, key(kRight), TextEditKeyAction::handled, true,
               "movement clears a preedit");
    check(edit.preedit().empty() && edit.cursor() == 1,
          "movement preedit result");

    auto key_single = TextEdit::create(false);
    check(key_single.has_value(), "keymap single-line create");
    if (key_single) {
        expect_ok(key_single->set_text("x"), "keymap single-line setup");
        expect_key(*key_single, key(kReturn),
                   TextEditKeyAction::submit, false,
                   "single-line Enter requests submit");
        check(key_single->text() == "x", "submit leaves text unchanged");
        expect_key(*key_single, key(kUp), TextEditKeyAction::ignored,
                   false, "single-line Up is ignored");
        expect_key(*key_single, key(kTab), TextEditKeyAction::ignored,
                   false, "Tab stays with focus routing");
    }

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

    {
        using libliui::ui::TextLayout;
        using libliui::ui::TextRole;
        using libliui::ui::Theme;
        using libliui::ui::ThemeKind;
        auto theme = Theme::create(ThemeKind::light);
        check(theme.has_value(), "create layout theme");
        if (theme) {
            auto layout = TextLayout::create(*theme);
            check(layout.has_value(), "create text layout");
            if (layout) {
                expect_ok(edit.set_text("hello world"),
                          "layout text setup");
                expect_ok(edit.set_selection(0, 0),
                          "layout caret start");
                const auto wrapped =
                    layout->measure(edit, TextRole::body, 60.0f);
                check(wrapped && wrapped->line_count > 1 &&
                          wrapped->width > 0.0f &&
                          wrapped->height > 0.0f,
                      "layout wraps multiline text");
                std::string long_token(4000, 'a');
                expect_ok(edit.set_text(long_token),
                          "layout unbroken token setup");
                const auto long_wrapped =
                    layout->measure(edit, TextRole::body, 120.0f);
                check(long_wrapped && long_wrapped->line_count > 1 &&
                          long_wrapped->width <= 120.0f + 1e-3f,
                      "layout wraps an unbroken long token");
                const auto caret =
                    layout->caret_rect(edit, TextRole::body, 60.0f);
                check(caret && caret->width == 1.0f &&
                          caret->height > 0.0f &&
                          caret->x >= 0.0f,
                      "layout exposes caret geometry");

                expect_ok(edit.set_text("first\nsecond"),
                          "hard line layout setup");
                expect_ok(edit.set_selection(6, 6),
                          "second line caret setup");
                const auto second_line_caret =
                    layout->caret_rect(edit, TextRole::body, 400.0f);
                check(second_line_caret && second_line_caret->y > 0.0f,
                      "hard newline caret moves to next line");
                expect_ok(edit.set_selection(0, 5),
                          "selection geometry setup");
                const auto selection =
                    layout->selection_rects(edit, TextRole::body, 400.0f);
                check(selection && !selection->empty() &&
                          (*selection)[0].height > 0.0f,
                      "layout exposes selection geometry");

                expect_ok(edit.set_text("abc"), "position layout setup");
                expect_ok(edit.set_selection(0, 0),
                          "position caret setup");
                const auto position =
                    layout->position_at(edit, TextRole::body, 400.0f,
                                        1.0f, 1.0f);
                check(position && position->hit &&
                          position->byte_offset == 0,
                      "layout maps a point to a text offset");

                expect_ok(edit.set_text("ab"), "preedit layout setup");
                expect_ok(edit.set_selection(1, 1),
                          "preedit cursor setup");
                const auto without_preedit =
                    layout->measure(edit, TextRole::body, 400.0f);
                const auto caret_without_preedit =
                    layout->caret_rect(edit, TextRole::body, 400.0f);
                expect_ok(edit.set_preedit("XXXX", 1),
                          "preedit set");
                const auto with_preedit =
                    layout->measure(edit, TextRole::body, 400.0f);
                const auto caret_with_preedit =
                    layout->caret_rect(edit, TextRole::body, 400.0f);
                check(without_preedit && with_preedit &&
                          with_preedit->width > without_preedit->width,
                      "preedit participates in layout");
                check(caret_without_preedit && caret_with_preedit &&
                          caret_with_preedit->x >
                              caret_without_preedit->x,
                      "preedit caret follows the composed text");
                if (caret_with_preedit) {
                    const auto preedit_position = layout->position_at(
                        edit, TextRole::body, 400.0f,
                        caret_with_preedit->x,
                        caret_with_preedit->y +
                            caret_with_preedit->height * 0.5f);
                    check(preedit_position && preedit_position->hit &&
                              preedit_position->byte_offset == 1,
                          "preedit hit maps to the insertion cursor");
                }
                expect_ok(edit.clear_preedit(), "preedit clear");
                expect_ok(edit.set_text("\xD7\x90 123 \xD7\x91"),
                          "bidi layout setup");
                expect_ok(edit.set_selection(3, 3),
                          "bidi caret setup");
                const auto bidi_next = layout->caret_rect(
                    edit, TextRole::body, 400.0f,
                    libliui::ui::TextAffinity::next);
                const auto bidi_previous = layout->caret_rect(
                    edit, TextRole::body, 400.0f,
                    libliui::ui::TextAffinity::previous);
                check(bidi_next && bidi_previous &&
                          bidi_previous->x > bidi_next->x,
                      "layout keeps bidi caret affinity");
                if (bidi_previous) {
                    const auto bidi_position = layout->position_at(
                        edit, TextRole::body, 400.0f, bidi_previous->x,
                        bidi_previous->y +
                            bidi_previous->height * 0.5f);
                    check(bidi_position && bidi_position->hit &&
                              bidi_position->byte_offset == 3 &&
                              bidi_position->affinity ==
                                  libliui::ui::TextAffinity::previous,
                          "layout position reports bidi affinity");
                }
                const auto invalid =
                    layout->measure(edit, TextRole::body, 0.0f);
                check(!invalid.has_value(),
                      "layout rejects a non-positive width");
            }
        }
    }

    {
        auto markdown = TextEdit::create(true);
        check(markdown.has_value(), "create markdown edit");
        if (markdown) {
            expect_ok(markdown->set_text("hello"),
                      "markdown emphasis setup");
            expect_ok(markdown->set_selection(0, 5),
                      "markdown emphasis selection");
            auto bold = libliui::ui::markdown_edit::toggle_emphasis(
                *markdown,
                libliui::ui::markdown_edit::Emphasis::bold);
            check(bold && markdown->text() == "**hello**" &&
                      markdown->selection() == "hello",
                  "bold wraps the selection and keeps inner selection");
            auto unbold = libliui::ui::markdown_edit::toggle_emphasis(
                *markdown,
                libliui::ui::markdown_edit::Emphasis::bold);
            check(!unbold || markdown->text() == "hello",
                  "bold toggles back off");
            expect_ok(markdown->set_text(""),
                      "markdown empty cursor setup");
            auto italic = libliui::ui::markdown_edit::toggle_emphasis(
                *markdown,
                libliui::ui::markdown_edit::Emphasis::italic);
            check(italic && markdown->text() == "**" &&
                      markdown->cursor() == 1,
                  "italic inserts an empty pair at the cursor");

            expect_ok(markdown->set_text("- item"),
                      "markdown list setup");
            expect_ok(markdown->set_selection(6, 6),
                      "markdown list cursor");
            auto list = libliui::ui::markdown_edit::handle_enter(
                *markdown);
            check(list && *list &&
                      markdown->text() == "- item\n- ",
                  "Enter continues a bullet list");
            expect_ok(markdown->set_text("1. one"),
                      "markdown ordered setup");
            expect_ok(markdown->set_selection(6, 6),
                      "markdown ordered cursor");
            auto ordered = libliui::ui::markdown_edit::handle_enter(
                *markdown);
            check(ordered && *ordered &&
                      markdown->text() == "1. one\n2. ",
                  "Enter increments an ordered list");
            expect_ok(markdown->set_text("> quote"),
                      "markdown quote setup");
            expect_ok(markdown->set_selection(7, 7),
                      "markdown quote cursor");
            auto quote = libliui::ui::markdown_edit::handle_enter(
                *markdown);
            check(quote && *quote &&
                      markdown->text() == "> quote\n> ",
                  "Enter continues a block quote");
            expect_ok(markdown->set_text("- "),
                      "markdown empty item setup");
            expect_ok(markdown->set_selection(2, 2),
                      "markdown empty item cursor");
            auto empty = libliui::ui::markdown_edit::handle_enter(
                *markdown);
            check(empty && *empty && markdown->text() == "\n",
                  "Enter exits an empty list item");
        }
    }

    return failures == 0 ? 0 : 1;
}
