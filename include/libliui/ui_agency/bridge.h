#pragma once

#include <stdint.h>

#include "libliui/agency/agency.h"
#include "libliui/ui/accessibility.h"
#include "libliui/ui_agency/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_ui_agency libliui_ui_agency;

typedef struct libliui_ui_agency_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_agency_desc) */
    /*
     * Prefix for World node ids. NULL or empty selects "ui". Choose a unique
     * prefix when several UI bridges or application nodes share one World.
     */
    const char *id_prefix;
} libliui_ui_agency_desc;

/*
 * Mirrors a UI accessibility snapshot into an Agency World. Nodes with a
 * non-zero UI id get "<prefix>:p:<id>"; anonymous UI nodes (id 0, commonly
 * labels) get a deterministic key derived from parent, role and name, with
 * an occurrence suffix. Parents with id 0 become World roots.
 *
 * sync() updates every mirror node and removes keys that disappeared since
 * the previous sync, so an empty snapshot clears the mirror. The bridge does
 * not own the World and does not install World action handlers; it preserves
 * other World nodes. A node's actions are not inferred in v0.
 *
 * All calls use the caller's thread, like the rest of Agency Core. The World
 * must remain alive while the bridge is used.
 */
LIBLIUI_UI_AGENCY_API libliui_result
libliui_ui_agency_create(libliui_agency_world *world,
                         const libliui_ui_agency_desc *desc,
                         libliui_ui_agency **out_bridge);

LIBLIUI_UI_AGENCY_API void
libliui_ui_agency_destroy(libliui_ui_agency *bridge);

/*
 * Synchronises one UI accessibility snapshot. node_count == 0 clears all
 * nodes previously mirrored by this bridge. The node array and its borrowed
 * strings only need to remain valid for the duration of this call.
 */
LIBLIUI_UI_AGENCY_API libliui_result
libliui_ui_agency_sync(libliui_ui_agency *bridge,
                       const libliui_ui_a11y_node *nodes,
                       uint32_t node_count);

typedef libliui_result (LIBLIUI_CALL *libliui_ui_agency_action_fn)(
    void *userdata, uint64_t ui_id, const char *action);

/*
 * Routes a World action back to the mirrored UI node. The mirror exposes the
 * same one-shot interaction as the existing UI accessibility bridge:
 * button/link/radio/page-tab/menu-item -> "click", and
 * toggle-button/check-box/switch -> "toggle"; nodes without a UI id or with
 * other roles expose no action.
 *
 * A host World action handler should call this first and return its result;
 * LIBLIUI_RESULT_UNSUPPORTED means the node/action is not a mirrored UI
 * action, so the host may continue its own dispatch. The callback runs on the
 * caller's thread and receives the original UI node id.
 */
LIBLIUI_UI_AGENCY_API libliui_result
libliui_ui_agency_dispatch_action(libliui_ui_agency *bridge,
                                  const char *node_id,
                                  const char *action,
                                  libliui_ui_agency_action_fn callback,
                                  void *userdata);

#ifdef __cplusplus
}
#endif
