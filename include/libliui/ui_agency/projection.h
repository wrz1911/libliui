#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/agency/agency.h"
#include "libliui/ui/accessibility.h"
#include "libliui/ui_agency/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_ui_agency libliui_ui_agency;

typedef enum libliui_ui_agency_desc_flag {
    /* Advertise "focus" on focusable (non-window) nodes. The host action
     * handler must then apply it (usually Ui::focus_id). */
    LIBLIUI_UI_AGENCY_DESC_FOCUS_ACTIONS = 1u << 0,
    /* Text roles still advertise set_text, but omit set_text_selection and
     * scroll when the host cannot apply them. */
    LIBLIUI_UI_AGENCY_DESC_NO_TEXT_SELECTION_SCROLL = 1u << 1
} libliui_ui_agency_desc_flag;

/*
 * Optional per-node filter for the focus action. It is only consulted when
 * LIBLIUI_UI_AGENCY_DESC_FOCUS_ACTIONS is set and the node is focusable.
 */
typedef bool (LIBLIUI_CALL *libliui_ui_agency_focus_filter_fn)(
    void *userdata, uint64_t ui_id, uint32_t role);

typedef struct libliui_ui_agency_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_agency_desc) */
    /*
     * Prefix for World node ids. NULL or empty selects "ui". Choose a unique
     * prefix when several UI projections or application nodes share one World.
     */
    const char *id_prefix;
    /* Appended; older callers may end the struct before this field. */
    uint32_t flags; /* bitmask of libliui_ui_agency_desc_flag */
    /* Appended; NULL means every focusable non-window node gets focus. */
    libliui_ui_agency_focus_filter_fn focus_filter;
    void *focus_filter_userdata;
} libliui_ui_agency_desc;

/*
 * Mirrors a UI accessibility snapshot into an Agency World. Nodes with a
 * non-zero UI id get "<prefix>:p:<id>"; anonymous UI nodes (id 0, commonly
 * labels) get a deterministic key derived from parent, role and name, with
 * an occurrence suffix. Parents with id 0 become World roots.
 *
 * sync() updates every mirror node and removes keys that disappeared since
 * the previous sync, so an empty snapshot clears the mirror. The projection does
 * not own the World and does not install World action handlers; it preserves
 * other World nodes. A node's actions are not inferred in v0.
 *
 * All calls use the caller's thread, like the rest of Agency Core. The World
 * must remain alive while the projection is used.
 */
LIBLIUI_UI_AGENCY_API libliui_result
libliui_ui_agency_create(libliui_agency_world *world,
                         const libliui_ui_agency_desc *desc,
                         libliui_ui_agency **out_projection);

LIBLIUI_UI_AGENCY_API void
libliui_ui_agency_destroy(libliui_ui_agency *projection);

/*
 * Synchronises one UI accessibility snapshot. node_count == 0 clears all
 * nodes previously mirrored by this projection. The node array and its borrowed
 * strings only need to remain valid for the duration of this call.
 */
LIBLIUI_UI_AGENCY_API libliui_result
libliui_ui_agency_sync(libliui_ui_agency *projection,
                       const libliui_ui_a11y_node *nodes,
                       uint32_t node_count);

typedef libliui_result (LIBLIUI_CALL *libliui_ui_agency_action_fn)(
    void *userdata, uint64_t ui_id, const char *action);

/*
 * Routes a World action back to the mirrored UI node. The mirror exposes the
 * same one-shot interactions as the UI accessibility projection plus value/text
 * actions: slider -> set_value, text_field/text_area/password_text ->
 * set_text_selection and scroll; nodes without a UI id or with other roles
 * expose no action.
 *
 * A host World action handler should call this first and return its result;
 * LIBLIUI_RESULT_UNSUPPORTED means the node/action is not a mirrored UI
 * action, so the host may continue its own dispatch. The callback runs on the
 * caller's thread and receives the original UI node id.
 */
LIBLIUI_UI_AGENCY_API libliui_result
libliui_ui_agency_dispatch_action(libliui_ui_agency *projection,
                                  const char *node_id,
                                  const char *action,
                                  libliui_ui_agency_action_fn callback,
                                  void *userdata);

typedef libliui_result (LIBLIUI_CALL *libliui_ui_agency_action_args_fn)(
    void *userdata, uint64_t ui_id, const char *action,
    const char *args_json);

/*
 * Argument-preserving variant of dispatch_action for slider/text actions.
 * The projection validates only that the node/action pair is mirrored; args_json
 * is passed through unchanged (null is treated as "{}"). Conventional args:
 *   set_value: {"value": number} in the node's numeric min..max;
 *   set_text_selection: {"caret": uint, "anchor": uint} UTF-8 byte offsets;
 *   set_text: {"text": string} replace the complete editable text and put the
 *             caret at the end (host applies it through Ui::request_text);
 *   scroll: {"start": uint, "end": uint, "type": 0..6, "to_point": bool,
 *            "x": number, "y": number} (type uses TextScrollType values).
 * The host callback owns parsing and applies the request to its UI.
 */
LIBLIUI_UI_AGENCY_API libliui_result
libliui_ui_agency_dispatch_action_args(
    libliui_ui_agency *projection, const char *node_id, const char *action,
    const char *args_json, libliui_ui_agency_action_args_fn callback,
    void *userdata);

#ifdef __cplusplus
}
#endif
