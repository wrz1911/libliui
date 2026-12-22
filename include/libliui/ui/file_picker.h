#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/input.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/event.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Self-drawn in-window file picker. It owns filesystem state, selection,
 * directory-tree expansion and text fields, but needs the application to draw
 * it inside a frame and forward pointer/key/text-input events. It does not
 * open a window, use XDG portals, or access flatpak document grants.
 */
typedef struct libliui_ui_file_picker libliui_ui_file_picker;

typedef enum libliui_ui_file_picker_mode {
    LIBLIUI_UI_FILE_PICKER_OPEN_FILES = 0,
    LIBLIUI_UI_FILE_PICKER_SAVE_FILE,
    LIBLIUI_UI_FILE_PICKER_SELECT_FOLDER
} libliui_ui_file_picker_mode;

typedef enum libliui_ui_file_picker_status {
    LIBLIUI_UI_FILE_PICKER_STATUS_NONE = 0,
    LIBLIUI_UI_FILE_PICKER_STATUS_ACCEPTED,
    LIBLIUI_UI_FILE_PICKER_STATUS_CANCELLED
} libliui_ui_file_picker_status;

/*
 * Strings are borrowed for the create call and copied. directory defaults to
 * $HOME (or the current directory) when empty. file_name is the initial save
 * name. filters is an optional list of glob patterns for files; directories
 * always remain visible. accept_label/cancel_label fall back to mode labels.
 */
typedef struct libliui_ui_file_picker_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_file_picker_desc) */
    uint32_t mode;        /* libliui_ui_file_picker_mode */
    const char *title;
    uint32_t title_length;
    const char *directory;
    uint32_t directory_length;
    const char *file_name;
    uint32_t file_name_length;
    const char *const *filters;
    const uint32_t *filter_lengths;
    uint32_t filter_count;
    const char *accept_label;
    uint32_t accept_label_length;
    const char *cancel_label;
    uint32_t cancel_label_length;
    bool multiple;    /* OPEN_FILES only */
    bool show_hidden; /* include dot files/directories */
} libliui_ui_file_picker_desc;

typedef struct libliui_ui_file_picker_result {
    uint32_t struct_size; /* sizeof(libliui_ui_file_picker_result) */
    uint32_t status;      /* libliui_ui_file_picker_status */
    uint32_t path_count;
} libliui_ui_file_picker_result;

LIBLIUI_UI_FILE_PICKER_API libliui_result
libliui_ui_file_picker_create(const libliui_ui_file_picker_desc *desc,
                              libliui_ui_file_picker **out_picker);
LIBLIUI_UI_FILE_PICKER_API void
libliui_ui_file_picker_destroy(libliui_ui_file_picker *picker);

/*
 * Draws the picker inside bounds (window-content coordinates). The pointer
 * handler uses this last drawn bounds to map window coordinates. The picker
 * uses public theme colors/roles and clips its own content.
 */
LIBLIUI_UI_FILE_PICKER_API libliui_result
libliui_ui_file_picker_draw(const libliui_ui_canvas *canvas,
                            libliui_ui_file_picker *picker,
                            libliui_rect bounds);

/*
 * Applies completed background directory/tree scans. Call this from the UI
 * loop (draw also calls it). out_changed reports whether entries or tree rows
 * changed; out_scanning stays true while work is pending, so the host can
 * keep polling/redrawing. No filesystem I/O runs on the caller thread.
 */
LIBLIUI_UI_FILE_PICKER_API libliui_result
libliui_ui_file_picker_poll(libliui_ui_file_picker *picker,
                            bool *out_changed,
                            bool *out_scanning);

/*
 * Event row: pointer, key and text-input events. out_handled reports whether
 * the picker consumed the event; events outside its last drawn bounds are
 * ignored. Keys use XKB keysyms in libliui_core_key_event. The caller owns
 * pointer capture and focus routing.
 */
LIBLIUI_UI_FILE_PICKER_API libliui_result
libliui_ui_file_picker_pointer(libliui_ui_file_picker *picker,
                               const libliui_core_pointer_event *event,
                               bool *out_handled);
LIBLIUI_UI_FILE_PICKER_API libliui_result
libliui_ui_file_picker_key(libliui_ui_file_picker *picker,
                           const libliui_core_key_event *event,
                           bool *out_handled);
LIBLIUI_UI_FILE_PICKER_API libliui_result
libliui_ui_file_picker_text_input(
    libliui_ui_file_picker *picker,
    const libliui_core_text_input_event *event, bool *out_handled);

/*
 * Adapter for common public-UI event dispatch. It forwards pointer, key and
 * text-input events to the picker and still leaves focus, target order and
 * pointer capture to the application.
 */
LIBLIUI_UI_FILE_PICKER_API libliui_result
libliui_ui_file_picker_event_target(
    libliui_ui_file_picker *picker,
    libliui_ui_event_target *out_target);

LIBLIUI_UI_FILE_PICKER_API libliui_result
libliui_ui_file_picker_set_directory(libliui_ui_file_picker *picker,
                                     const char *utf8, uint32_t length);

/*
 * Reads the current directory (borrowed) or the final result. Accepted paths
 * are borrowed until the next set_directory/accept/cancel or destroy.
 */
LIBLIUI_UI_FILE_PICKER_API libliui_result
libliui_ui_file_picker_get_directory(const libliui_ui_file_picker *picker,
                                     const char **out_utf8,
                                     uint32_t *out_length);
LIBLIUI_UI_FILE_PICKER_API libliui_result
libliui_ui_file_picker_get_result(
    const libliui_ui_file_picker *picker,
    libliui_ui_file_picker_result *out_result);
LIBLIUI_UI_FILE_PICKER_API libliui_result
libliui_ui_file_picker_get_path(const libliui_ui_file_picker *picker,
                                uint32_t index, const char **out_utf8,
                                uint32_t *out_length);

#ifdef __cplusplus
}
#endif
