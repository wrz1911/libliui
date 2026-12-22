#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/export.h"
#include "libliui/core/input.h"
#include "libliui/ui/export.h"
#include "libliui/ui/event.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Multi-line text editing state: text storage, caret/selection, undo/redo,
 * input-method preedit and single-line/multi-line text insertion. It owns no
 * window, theme, canvas or layout and is not thread-safe. Use one editor from
 * one thread at a time.
 */
typedef struct libliui_ui_text_edit libliui_ui_text_edit;
typedef enum libliui_ui_text_edit_flag {
    LIBLIUI_UI_TEXT_EDIT_NONE = 0,
    /* Preserve '\n' in inserted text; otherwise newlines/tabs become spaces. */
    LIBLIUI_UI_TEXT_EDIT_MULTILINE = 1
} libliui_ui_text_edit_flag;

typedef struct libliui_ui_text_edit_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_text_edit_desc) */
    uint32_t flags;       /* libliui_ui_text_edit_flag bits */
    uint32_t max_undo;    /* 0 uses the default 200 snapshots */
    uint32_t reserved;    /* must be 0 */
} libliui_ui_text_edit_desc;

LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_create(const libliui_ui_text_edit_desc *desc,
                            libliui_ui_text_edit **out_edit);
LIBLIUI_UI_API void
libliui_ui_text_edit_destroy(libliui_ui_text_edit *edit);

/* Borrowed UTF-8 pointers stay valid until the next mutating call or destroy. */
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_get_text(const libliui_ui_text_edit *edit,
                              const char **out_utf8, uint32_t *out_length);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_get_preedit(const libliui_ui_text_edit *edit,
                                 const char **out_utf8,
                                 uint32_t *out_length,
                                 int32_t *out_cursor);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_get_preedit_range(const libliui_ui_text_edit *edit,
                                       int32_t *out_cursor_end);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_get_preedit_hints(
    const libliui_ui_text_edit *edit,
    const libliui_core_text_input_preedit_hint **out_hints,
    uint32_t *out_count);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_get_selection(const libliui_ui_text_edit *edit,
                                   uint32_t *out_anchor,
                                   uint32_t *out_cursor);

/*
 * Replaces the text, places the caret at the end, clears preedit and resets
 * undo/redo. Text is UTF-8; invalid bytes are decoded as U+FFFD for motion.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_set_text(libliui_ui_text_edit *edit,
                              const char *utf8, uint32_t length);
/* Offsets are byte offsets and snap to UTF-8 grapheme boundaries. */
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_set_selection(libliui_ui_text_edit *edit,
                                   uint32_t anchor, uint32_t cursor);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_select_all(libliui_ui_text_edit *edit);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_select_word(libliui_ui_text_edit *edit,
                                 uint32_t byte_offset);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_select_paragraph(libliui_ui_text_edit *edit,
                                      uint32_t byte_offset);

/*
 * Editing operations record one undo snapshot when text changes. insert_text
 * normalizes CR/LF and applies multiline rules; insert_key_text is for the
 * text fallback of a key event and tracks the fallback for a following input
 * method commit; discard_key_fallback removes that duplicate fallback.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_insert_text(libliui_ui_text_edit *edit,
                                 const char *utf8, uint32_t length);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_insert_key_text(libliui_ui_text_edit *edit,
                                     const char *utf8, uint32_t length);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_discard_key_fallback(
    libliui_ui_text_edit *edit, const char *utf8, uint32_t length);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_erase_selection(libliui_ui_text_edit *edit,
                                     bool *out_changed);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_delete_backward(libliui_ui_text_edit *edit,
                                     bool word);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_delete_forward(libliui_ui_text_edit *edit,
                                    bool word);

LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_undo(libliui_ui_text_edit *edit,
                          bool *out_changed);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_redo(libliui_ui_text_edit *edit,
                          bool *out_changed);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_can_undo(const libliui_ui_text_edit *edit,
                              bool *out_can_undo);
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_can_redo(const libliui_ui_text_edit *edit,
                              bool *out_can_redo);

/*
 * Preedit is display state, not part of the document or undo history.
 * cursor < 0 hides the preedit cursor; otherwise it is a byte offset.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_set_preedit(libliui_ui_text_edit *edit,
                                 const char *utf8, uint32_t length,
                                 int32_t cursor);
/* Clears preedit and drops any pending key-text fallback tracking. */
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_clear_preedit(libliui_ui_text_edit *edit);
/*
 * Applies one done batch in protocol order: the old preedit is zero-width in
 * the document, delete_before/delete_after are byte counts around the
 * selection (covering it), commit is inserted, then preedit is displayed.
 * Key-text fallback at the caret is removed so the caller does not retain
 * duplicate composed text. out_text_changed reports document edits.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_apply_text_input(
    libliui_ui_text_edit *edit,
    const libliui_core_text_input_event *event,
    bool *out_text_changed);

/*
 * Adapter for common UI event dispatch. It handles TEXT_INPUT and pressed KEY
 * events carrying printable text, using insert_key_text for the latter. Other
 * keys and pointer events are reported unhandled; focus and special-key
 * mapping remain with the caller. The edit must outlive the target.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_event_target(libliui_ui_text_edit *edit,
                                  libliui_ui_event_target *out_target);

/*
 * Result of applying one caller-owned key event. The helper never takes
 * focus, routes events, or schedules redraws.
 */
typedef enum libliui_ui_text_edit_key_action {
    LIBLIUI_UI_TEXT_EDIT_KEY_IGNORED = 0, /* keep routing this key */
    LIBLIUI_UI_TEXT_EDIT_KEY_HANDLED,     /* consumed; see out_changed */
    LIBLIUI_UI_TEXT_EDIT_KEY_COPY,        /* copy the current selection */
    LIBLIUI_UI_TEXT_EDIT_KEY_CUT,         /* copy the selection, then erase it */
    LIBLIUI_UI_TEXT_EDIT_KEY_PASTE,       /* insert clipboard text with insert_text */
    LIBLIUI_UI_TEXT_EDIT_KEY_SUBMIT,      /* Enter on a single-line edit */
    LIBLIUI_UI_TEXT_EDIT_KEY_CANCEL       /* Escape */
} libliui_ui_text_edit_key_action;

/*
 * Maps one pressed key to an editing action. It handles Left/Right/Up/Down,
 * Home/End (logical lines; Ctrl moves by word or to the document edge),
 * Backspace/Delete (Ctrl deletes a word), Ctrl+A, Ctrl+Z/Y and Ctrl+Shift+Z,
 * Enter (newline when multiline, otherwise SUBMIT), Escape (CANCEL), printable
 * text through insert_key_text (so IME fallback tracking still works), and
 * Ctrl+C/X/V as COPY/CUT/PASTE requests. COPY and CUT leave the selection in
 * place; the caller performs the clipboard work. Up/Down are ignored when the
 * edit is not multiline. out_changed reports any edit-state change (text,
 * selection, caret or preedit). Callers dispatch only keys they own and keep
 * focus, global shortcuts and redraw policy.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_text_edit_key(libliui_ui_text_edit *edit,
                         const libliui_core_key_event *event,
                         uint32_t *out_action, bool *out_changed);

#ifdef __cplusplus
}
#endif
