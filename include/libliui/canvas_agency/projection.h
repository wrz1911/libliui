#pragma once

#include <stdint.h>

#include "libliui/agency/agency.h"
#include "libliui/core/canvas.h"
#include "libliui/core/image.h"
#include "libliui/core/layer.h"
#include "libliui/core/path.h"
#include "libliui/core/text.h"
#include "libliui/canvas_agency/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Optional projection of Canvas state into Agency World. The projection owns no
 * Canvas; callers invoke sync() on their UI thread while the Canvas is active.
 * Node ids are stable under the configured prefix:
 *   <prefix>:canvas            group, bounds = logical Canvas size
 *   <prefix>:canvas:state      group, state parent
 *   <prefix>:canvas:width      numeric
 *   <prefix>:canvas:height     numeric
 *   <prefix>:canvas:scale      numeric
 *   <prefix>:canvas:alpha      numeric
 *   <prefix>:canvas:transform  value = [xx,xy,yx,yy,tx,ty]
 *   <prefix>:canvas:layer_depth numeric
 *   <prefix>:canvas:clip_depth  numeric
 * The World must outlive the projection; destroy() removes these nodes.
 */
typedef struct libliui_canvas_agency libliui_canvas_agency;

typedef struct libliui_canvas_agency_desc {
    uint32_t struct_size;
    const char *id_prefix; /* NULL selects "canvas" */
} libliui_canvas_agency_desc;

/*
 * A semantic object declared by the application for the current Canvas. Bounds
 * are in Canvas-local logical coordinates and are transformed by the current
 * Canvas matrix when published. `id` becomes <prefix>:object:<id>; strings and
 * the actions array are copied by set_objects. Flags use
 * libliui_agency_node_flag values. Actions are matched exactly and routed by
 * dispatch_action / dispatch_action_args to the host callback.
 */
typedef struct libliui_canvas_agency_object {
    uint32_t struct_size;
    const char *id;
    const char *role;
    const char *name;
    const char *value;
    const char *description;
    const char *help_text;
    libliui_rect bounds;
    uint32_t flags;
    const char *const *actions;
    uint32_t action_count;
    uint64_t caret;
    uint64_t anchor;
    double numeric_value;
    double numeric_min;
    double numeric_max;
    double numeric_increment;
    /*
     * Optional built-in Text object. When set, sync measures its layout on the
     * active Canvas and uses bounds.x/y as the draw origin; role defaults to
     * "text", value defaults to its UTF-8 text and HAS_TEXT is added. The Text
     * object must remain alive through the sync calls that publish it.
     */
    const libliui_core_text *text;
    /*
     * Optional built-in Layer. Mutually exclusive with text. When set, sync
     * reads libliui_core_layer_get_state(), uses the layer bounds (transformed
     * by the Canvas matrix), defaults role to "layer", name to "Layer", and
     * value to a JSON state summary when not explicitly provided. The Layer
     * must remain alive through the sync calls that publish it.
     */
    const libliui_core_layer *layer;
    /*
     * Optional built-in Path/Image carriers. At most one of text, layer, path
     * and image may be set. Path uses the exact path bounds and defaults role
     * to "path"/name to "Path". Image keeps explicit object bounds; if both
     * width and height are zero it uses the intrinsic image size, defaults
     * role to "image"/name to "Image", and publishes intrinsic dimensions as a
     * JSON value when no value is supplied. Resources must outlive sync calls.
     */
    const libliui_core_path *path;
    const libliui_core_image *image;
} libliui_canvas_agency_object;

typedef libliui_result (LIBLIUI_CALL *libliui_canvas_agency_action_fn)(
    void *userdata, const char *node_id, const char *action);
typedef libliui_result (LIBLIUI_CALL *libliui_canvas_agency_action_args_fn)(
    void *userdata, const char *node_id, const char *action,
    const char *args_json);

LIBLIUI_CANVAS_AGENCY_API libliui_result
libliui_canvas_agency_create(libliui_agency_world *world,
                             const libliui_canvas_agency_desc *desc,
                             libliui_canvas_agency **out_projection);

LIBLIUI_CANVAS_AGENCY_API void
libliui_canvas_agency_destroy(libliui_canvas_agency *projection);

LIBLIUI_CANVAS_AGENCY_API libliui_result
libliui_canvas_agency_sync(libliui_canvas_agency *projection,
                           libliui_core_canvas *canvas);

/* Replaces the semantic object set; count == 0 clears it. */
LIBLIUI_CANVAS_AGENCY_API libliui_result
libliui_canvas_agency_set_objects(
    libliui_canvas_agency *projection,
    const libliui_canvas_agency_object *objects, uint32_t count);

/*
 * Owner-declared scope for existing draw* calls. The object must already be
 * declared through set_objects. While the scope is open, Canvas low-level
 * draw primitives are counted for that object without reading private
 * renderer state; enclosing the scope around draw calls is the caller's
 * explicit association. Sync publishes a child node
 * <prefix>:object:<id>:draw (role "draw", value {"draws":N}, declared object
 * bounds transformed by the Canvas matrix). The count is reset after each
 * sync.
 * One scope is allowed per projection/canvas at a time; begin/end must pair.
 * end returns INVALID_STATE for a mismatched canvas or a non-open scope.
 */
LIBLIUI_CANVAS_AGENCY_API libliui_result
libliui_canvas_agency_begin_legacy_draw(
    libliui_canvas_agency *projection, libliui_core_canvas *canvas,
    const char *object_id);
LIBLIUI_CANVAS_AGENCY_API libliui_result
libliui_canvas_agency_end_legacy_draw(
    libliui_canvas_agency *projection, libliui_core_canvas *canvas);

/*
 * Validates a mirrored object action and routes it to a host callback. The
 * node_id is the full World id (<prefix>:object:<id>). Unknown objects/actions
 * return LIBLIUI_RESULT_UNSUPPORTED; NULL projection/ids return
 * LIBLIUI_RESULT_INVALID_ARGUMENT. These functions do not install a World
 * action handler; the host owns that handler and dispatches to these helpers.
 */
LIBLIUI_CANVAS_AGENCY_API libliui_result
libliui_canvas_agency_dispatch_action(
    libliui_canvas_agency *projection, const char *node_id, const char *action,
    libliui_canvas_agency_action_fn callback, void *userdata);

LIBLIUI_CANVAS_AGENCY_API libliui_result
libliui_canvas_agency_dispatch_action_args(
    libliui_canvas_agency *projection, const char *node_id, const char *action,
    const char *args_json, libliui_canvas_agency_action_args_fn callback,
    void *userdata);

#ifdef __cplusplus
}
#endif
