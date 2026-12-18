#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/export.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_ui_document_flow libliui_ui_document_flow;

/*
 * Callbacks receive a flow entry slot (0-based) and borrowed state from the
 * caller's userdata. measure must return a finite, non-negative height for the
 * entry at width. position receives the current width, x relative to the
 * entry's content left and y relative to the entry's top, returning the hit
 * block/byte position.
 */
typedef libliui_result (LIBLIUI_CALL *libliui_ui_document_flow_measure_fn)(
    void *userdata, uint32_t entry, float width, float *out_height);
typedef libliui_result (LIBLIUI_CALL *libliui_ui_document_flow_position_fn)(
    void *userdata, uint32_t entry, float width, float x, float y,
    bool *out_hit, uint32_t *out_block, uint32_t *out_byte_offset);

typedef struct libliui_ui_document_flow_position {
    uint32_t struct_size; /* sizeof(libliui_ui_document_flow_position) */
    bool hit;
    uint32_t entry;
    uint32_t block;
    uint32_t byte_offset;
} libliui_ui_document_flow_position;

typedef struct libliui_ui_document_flow_metrics {
    uint32_t struct_size; /* sizeof(libliui_ui_document_flow_metrics) */
    uint32_t entry_count;
    uint32_t stale_count;
    float width;
    float viewport_height;
    float scroll;
    float total_height;
    float max_scroll;
} libliui_ui_document_flow_metrics;

typedef struct libliui_ui_document_flow_entry_metrics {
    uint32_t struct_size;
    float height;
    float offset;
    bool fresh;
} libliui_ui_document_flow_entry_metrics;

/*
 * Cross-entry selection state. Positions are flow entry slots with block/byte
 * offsets supplied by the position callback. The caller owns the selected text
 * and any document storage; the flow only owns this state.
 */
typedef struct libliui_ui_document_flow_selection {
    uint32_t struct_size; /* sizeof(libliui_ui_document_flow_selection) */
    bool active;
    bool dragging;
    uint32_t anchor_entry;
    uint32_t anchor_block;
    uint32_t anchor_byte;
    uint32_t cursor_entry;
    uint32_t cursor_block;
    uint32_t cursor_byte;
} libliui_ui_document_flow_selection;

/*
 * Multi-entry vertical document flow controller. It owns cached heights and
 * offsets, the viewport scroll offset, pointer hit-testing state and selection
 * state across entries. It does not own document text, draw, or handle focus,
 * keyboard input, clipboard or full input routing; the caller supplies
 * measurement/hit callbacks and owns entry content.
 *
 * Calls are not thread-safe. Callbacks and userdata must stay valid while the
 * flow uses them. Entry content changes require invalidate; changing the entry
 * list/session requires clear. The caller must keep document storage alive
 * while callbacks are invoked.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_create(libliui_ui_document_flow **out_flow);
LIBLIUI_UI_API void
libliui_ui_document_flow_destroy(libliui_ui_document_flow *flow);

/*
 * Installs/replaces the measurement and position callbacks. Replacing a
 * different callback set keeps existing heights as estimates, marks all
 * entries stale and clears selection. Calling with the same callbacks and
 * userdata is a no-op.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_set_callbacks(
    libliui_ui_document_flow *flow,
    libliui_ui_document_flow_measure_fn measure,
    libliui_ui_document_flow_position_fn position, void *userdata);

/*
 * Updates the entry count and content width. New entries are measured
 * synchronously. A width change keeps old heights as estimates and marks all
 * existing entries stale. Removing entries truncates the tail and clears a
 * selection that points at removed entries. A caller that needs to reset the
 * session should clear explicitly. Requires callbacks when entry_count > 0.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_update(libliui_ui_document_flow *flow,
                                uint32_t entry_count, float width);

/*
 * Captures the entry at the viewport's top edge before updating, then applies
 * the same update semantics while retaining that scroll anchor. While the
 * anchor is active, ensure_visible and position_at measure from the anchor
 * instead of from entry 0; later measurement of stale entries above the
 * anchor adjusts scroll so the anchored entry keeps its viewport offset.
 *
 * Anchor capture is index-based in the pre-update entry list. Callers should
 * not use this operation when entries are inserted or removed before the
 * anchor; use update or clear the anchor explicitly instead. Plain update,
 * callback replacement, clear, set_scroll, scroll_by and scroll_to_bottom
 * clear an active anchor.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_update_anchored(
    libliui_ui_document_flow *flow, uint32_t entry_count, float width);
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_clear_scroll_anchor(
    libliui_ui_document_flow *flow);

/*
 * Drops all entries, cached layout and selection; resets scroll to 0. Width,
 * viewport height and callbacks are retained.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_clear(libliui_ui_document_flow *flow);

/*
 * Marks [first, first + count) stale while keeping their heights as estimates.
 * Clears selection when its range intersects the invalidated range.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_invalidate(libliui_ui_document_flow *flow,
                                    uint32_t first, uint32_t count);

LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_set_viewport_height(
    libliui_ui_document_flow *flow, float height);
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_set_scroll(libliui_ui_document_flow *flow,
                                    float scroll);
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_scroll_by(libliui_ui_document_flow *flow,
                                   float delta);
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_scroll_to_bottom(libliui_ui_document_flow *flow);

/*
 * Measures the stale visible region. With a scroll anchor, measurement starts
 * at the anchor entry rather than entry 0; the visible region stays exact
 * while stale entries outside it are left for advance_background.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_ensure_visible(libliui_ui_document_flow *flow);
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_measure_all(libliui_ui_document_flow *flow);

/*
 * Measures stale entries with a soft millisecond budget. At least one stale
 * entry is measured when present. out_pending reports whether stale entries
 * remain.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_advance_background(
    libliui_ui_document_flow *flow, uint32_t budget_ms, bool *out_pending);

LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_get_metrics(
    const libliui_ui_document_flow *flow,
    libliui_ui_document_flow_metrics *out_metrics);
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_get_entry_metrics(
    const libliui_ui_document_flow *flow, uint32_t entry,
    libliui_ui_document_flow_entry_metrics *out_metrics);

/*
 * Hit-tests a point relative to the content's left edge and the viewport's top
 * edge. The flow applies its scroll offset and rejects points outside the
 * content width or viewport height. out_position stays hit=false on a miss.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_position_at(
    libliui_ui_document_flow *flow, float x, float y,
    libliui_ui_document_flow_position *out_position);

/*
 * Pointer selection state. selection_begin clears any previous selection, then
 * anchors both ends and starts dragging when the point hits. selection_extend
 * only updates the cursor while dragging and the point hits. selection_end
 * stops dragging without clearing the selected range.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_selection_begin(libliui_ui_document_flow *flow,
                                         float x, float y, bool *out_hit);
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_selection_extend(libliui_ui_document_flow *flow,
                                          float x, float y, bool *out_hit);
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_selection_end(libliui_ui_document_flow *flow);
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_selection_clear(libliui_ui_document_flow *flow);
LIBLIUI_UI_API libliui_result
libliui_ui_document_flow_get_selection(
    const libliui_ui_document_flow *flow,
    libliui_ui_document_flow_selection *out_selection);

#ifdef __cplusplus
}
#endif
