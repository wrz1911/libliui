#pragma once

#include <stdint.h>

#include "libliui/agency/agency.h"
#include "libliui/core/canvas.h"
#include "libliui/canvas_agency/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Optional projection of Canvas state into Agency World. The bridge owns no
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
 * The World must outlive the bridge; destroy() removes these nodes.
 */
typedef struct libliui_canvas_agency libliui_canvas_agency;

typedef struct libliui_canvas_agency_desc {
    uint32_t struct_size;
    const char *id_prefix; /* NULL selects "canvas" */
} libliui_canvas_agency_desc;

LIBLIUI_CANVAS_AGENCY_API libliui_result
libliui_canvas_agency_create(libliui_agency_world *world,
                             const libliui_canvas_agency_desc *desc,
                             libliui_canvas_agency **out_bridge);

LIBLIUI_CANVAS_AGENCY_API void
libliui_canvas_agency_destroy(libliui_canvas_agency *bridge);

LIBLIUI_CANVAS_AGENCY_API libliui_result
libliui_canvas_agency_sync(libliui_canvas_agency *bridge,
                           libliui_core_canvas *canvas);

#ifdef __cplusplus
}
#endif
