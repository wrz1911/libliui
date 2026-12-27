#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_ui_a11y_role {
    LIBLIUI_UI_A11Y_ROLE_GENERIC = 0,
    LIBLIUI_UI_A11Y_ROLE_WINDOW,
    LIBLIUI_UI_A11Y_ROLE_LABEL,
    LIBLIUI_UI_A11Y_ROLE_BUTTON,
    LIBLIUI_UI_A11Y_ROLE_LINK,
    LIBLIUI_UI_A11Y_ROLE_TOGGLE_BUTTON,
    LIBLIUI_UI_A11Y_ROLE_CHECK_BOX,
    LIBLIUI_UI_A11Y_ROLE_SWITCH,
    LIBLIUI_UI_A11Y_ROLE_SLIDER,
    LIBLIUI_UI_A11Y_ROLE_TEXT_FIELD,
    LIBLIUI_UI_A11Y_ROLE_TEXT_AREA,
    LIBLIUI_UI_A11Y_ROLE_PASSWORD_TEXT,
    LIBLIUI_UI_A11Y_ROLE_PAGE_TAB_LIST,
    LIBLIUI_UI_A11Y_ROLE_PAGE_TAB,
    LIBLIUI_UI_A11Y_ROLE_RADIO_BUTTON,
    LIBLIUI_UI_A11Y_ROLE_GROUPING,
    LIBLIUI_UI_A11Y_ROLE_SCROLL_PANE,
    LIBLIUI_UI_A11Y_ROLE_MENU,
    LIBLIUI_UI_A11Y_ROLE_MENU_ITEM,
    LIBLIUI_UI_A11Y_ROLE_DIALOG,
    LIBLIUI_UI_A11Y_ROLE_TERMINAL
} libliui_ui_a11y_role;

/*
 * Screen-reader announcement politeness. Values match AT-SPI live-region
 * politeness (ATSPI_LIVE_POLITE / ATSPI_LIVE_ASSERTIVE).
 */
typedef enum libliui_ui_a11y_announce_priority {
    LIBLIUI_UI_A11Y_ANNOUNCE_POLITE = 1,
    LIBLIUI_UI_A11Y_ANNOUNCE_ASSERTIVE = 2
} libliui_ui_a11y_announce_priority;

typedef enum libliui_ui_a11y_node_flags {
    LIBLIUI_UI_A11Y_FLAG_NONE = 0,
    LIBLIUI_UI_A11Y_FLAG_FOCUSED = 1u << 0,
    LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE = 1u << 1,
    LIBLIUI_UI_A11Y_FLAG_DISABLED = 1u << 2,
    LIBLIUI_UI_A11Y_FLAG_FOCUSABLE = 1u << 3,
    LIBLIUI_UI_A11Y_FLAG_CHECKED = 1u << 4,
    LIBLIUI_UI_A11Y_FLAG_SELECTED = 1u << 5,
    LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC = 1u << 6,
    LIBLIUI_UI_A11Y_FLAG_HAS_TEXT = 1u << 7,
    LIBLIUI_UI_A11Y_FLAG_TEXT_EDITABLE = 1u << 8,
    LIBLIUI_UI_A11Y_FLAG_ACTIVE = 1u << 9,
    /* Host-owned UI (for example a consent/configuration surface) that is
     * visible to AT-SPI but not exposed to external Agent Sessions. */
    LIBLIUI_UI_A11Y_FLAG_HOST_ONLY = 1u << 10
} libliui_ui_a11y_node_flags;

/*
 * Public accessibility snapshot node. Strings/rects are borrowed for the
 * duration of libliui_ui_a11y_update(). Non-window nodes should reference a
 * parent node id from the same snapshot; id 0 is reserved for the root.
 */
typedef struct libliui_ui_a11y_node {
    uint32_t struct_size; /* sizeof(libliui_ui_a11y_node) */
    uint64_t id;
    uint64_t parent;
    uint32_t role; /* libliui_ui_a11y_role */
    const char *name;
    uint32_t name_length;
    const char *value;
    uint32_t value_length;
    libliui_rect rect;
    uint32_t flags; /* libliui_ui_a11y_node_flags */
    double numeric_value;
    double numeric_min;
    double numeric_max;
    double numeric_increment;
    const char *description;
    uint32_t description_length;
    const char *help_text;
    uint32_t help_text_length;
    uint32_t text_caret;
    uint32_t text_anchor;
    uint32_t text_rect_count;
    const libliui_rect *text_rects;
    /*
     * Optional explicit action names. When action_count is zero the bridge
     * keeps the legacy role-derived single action. Names are borrowed only
     * for the duration of libliui_ui_a11y_update().
     */
    uint32_t action_count;
    const char *const *actions;
} libliui_ui_a11y_node;

typedef enum libliui_ui_a11y_control_geometry {
    LIBLIUI_UI_A11Y_CONTROL_GEOMETRY_NONE = 0,
    LIBLIUI_UI_A11Y_CONTROL_GEOMETRY_EQUAL_WIDTH = 1u << 0
} libliui_ui_a11y_control_geometry;

typedef struct libliui_ui_a11y_control_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_a11y_control_desc) */
    uint32_t kind; /* libliui_ui_behavior_kind from ui/behavior.h */
    uint64_t id;   /* non-zero stable control id */
    uint64_t parent;
    const char *name;
    uint32_t name_length;
    const char *description;
    uint32_t description_length;
    const char *help_text;
    uint32_t help_text_length;
    libliui_rect bounds;
    bool focused;
    bool focus_visible;
    bool disabled;
    bool checked;
    bool open;
    bool host_only;
    int32_t selected;
    float value; /* slider, normalized 0..1 */
    float step;  /* slider increment; 0 selects 0.01 */
    uint32_t item_count;
    const uint64_t *item_ids;
    const char *const *item_names;
    const uint32_t *item_name_lengths;
    /* Optional exact geometry, same coordinate space as bounds (not relative). */
    const libliui_rect *item_rects;
    uint64_t popup_id;              /* select open MENU id */
    libliui_rect popup_bounds;
    uint32_t geometry_flags; /* libliui_ui_a11y_control_geometry bits */
} libliui_ui_a11y_control_desc;

/* Builds nodes for button/toggle/slider/select/tabs/segmented. select uses
 * BUTTON plus MENU/MENU_ITEM when open; tabs use PAGE_TAB_LIST/PAGE_TAB;
 * segmented uses GROUPING/RADIO_BUTTON. Strings and item geometry are borrowed.
 * Call with out_nodes=NULL/capacity=0 to query out_count. A non-zero short
 * buffer returns INVALID_ARGUMENT and still writes the required out_count. */
LIBLIUI_UI_API libliui_result
libliui_ui_a11y_make_control_nodes(
    const libliui_ui_a11y_control_desc *desc,
    libliui_ui_a11y_node *out_nodes, uint32_t out_capacity,
    uint32_t *out_count);

typedef struct libliui_ui_a11y_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_a11y_desc) */
    const char *application_name;
    uint32_t application_name_length;
    /*
     * Appended field: polite announcement coalescing window in milliseconds.
     * 0 selects the default 100 ms; values above 60000 are rejected. Older
     * descriptors that end before this field use the default.
     */
    uint32_t announce_window_ms;
} libliui_ui_a11y_desc;

typedef struct libliui_ui_a11y libliui_ui_a11y;

LIBLIUI_UI_API libliui_result
libliui_ui_a11y_create(const libliui_ui_a11y_desc *desc,
                       libliui_ui_a11y **out_bridge);

LIBLIUI_UI_API void libliui_ui_a11y_destroy(libliui_ui_a11y *bridge);

LIBLIUI_UI_API libliui_result libliui_ui_a11y_start(libliui_ui_a11y *bridge);

LIBLIUI_UI_API void libliui_ui_a11y_stop(libliui_ui_a11y *bridge);

LIBLIUI_UI_API libliui_result
libliui_ui_a11y_update(libliui_ui_a11y *bridge,
                       const libliui_ui_a11y_node *nodes,
                       uint32_t node_count);

/*
 * Queues a screen-reader announcement for the AT-SPI object of node_id;
 * node_id 0 targets the application root. node_id must be an id from the
 * latest update() (anything else is INVALID_ARGUMENT). message is non-empty
 * UTF-8 of at most 4096 bytes.
 *
 * POLITE announcements for the same object coalesce in a fixed window
 * (announce_window_ms, default 100 ms): the last message replaces earlier
 * ones and is emitted when the window ends, so high-frequency output does
 * not flood AT. ASSERTIVE announcements are emitted on the next
 * accessibility turn without coalescing (use for mode/alert changes). The
 * bridge must be started; otherwise INVALID_STATE is returned. All calls are
 * synchronous and return OK once the message is queued.
 *
 * Announcements are presentation only and do not change the World. Apps that
 * drive a World should use libliui_agency_atspi_announce (or the agency host
 * forwarder) so the source object is resolved from the World node id.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_a11y_announce(libliui_ui_a11y *bridge, uint64_t node_id,
                         const char *message, uint32_t message_length,
                         uint32_t priority);

typedef void (LIBLIUI_CALL *libliui_ui_a11y_activation_fn)(
    void *userdata, uint64_t node_id);

/*
 * Drains queued AT-SPI DoAction node ids and invokes the callback on the
 * caller's thread. The callback must not call back into the bridge; the id
 * is the id supplied in libliui_ui_a11y_node.
 */
LIBLIUI_UI_API void
libliui_ui_a11y_take_activation_requests(libliui_ui_a11y *bridge,
                                         libliui_ui_a11y_activation_fn callback,
                                         void *userdata);

typedef void (LIBLIUI_CALL *libliui_ui_a11y_action_fn)(
    void *userdata, uint64_t node_id, uint32_t action_index,
    const char *action_name);

/*
 * Drains queued explicit AT-SPI Action requests (nodes that supplied
 * action_count/actions above). action_name is borrowed for the callback and
 * names the requested World/UI action; action_index is the zero-based AT-SPI
 * action index. Do not call back into the bridge from the callback.
 */
LIBLIUI_UI_API void
libliui_ui_a11y_take_action_requests(libliui_ui_a11y *bridge,
                                     libliui_ui_a11y_action_fn callback,
                                     void *userdata);

typedef void (LIBLIUI_CALL *libliui_ui_a11y_value_fn)(
    void *userdata, uint64_t node_id, double normalized_value);

/*
 * Drains queued AT-SPI Value requests. normalized_value is 0..1;
 * the application maps it to the node's numeric_min..numeric_max.
 */
LIBLIUI_UI_API void
libliui_ui_a11y_take_value_requests(libliui_ui_a11y *bridge,
                                    libliui_ui_a11y_value_fn callback,
                                    void *userdata);

typedef void (LIBLIUI_CALL *libliui_ui_a11y_text_selection_fn)(
    void *userdata, uint64_t node_id, uint32_t caret, uint32_t anchor);

LIBLIUI_UI_API void
libliui_ui_a11y_take_text_selection_requests(
    libliui_ui_a11y *bridge, libliui_ui_a11y_text_selection_fn callback,
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_ui_a11y_text_scroll_fn)(
    void *userdata, uint64_t node_id, uint32_t start, uint32_t end,
    uint32_t type, uint32_t to_point, int32_t x, int32_t y);

LIBLIUI_UI_API void
libliui_ui_a11y_take_text_scroll_requests(libliui_ui_a11y *bridge,
                                          libliui_ui_a11y_text_scroll_fn callback,
                                          void *userdata);

#ifdef __cplusplus
}
#endif
