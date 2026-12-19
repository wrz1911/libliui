#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/tray/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_tray libliui_tray;

typedef enum libliui_tray_menu_flag {
    LIBLIUI_TRAY_MENU_ENABLED = 1u << 0,
    LIBLIUI_TRAY_MENU_SEPARATOR = 1u << 1,
    LIBLIUI_TRAY_MENU_CHECKED = 1u << 2
} libliui_tray_menu_flag;

typedef struct libliui_tray_menu_item {
    uint32_t struct_size; /* sizeof(libliui_tray_menu_item) */
    uint32_t id;          /* host-defined callback id; must be unique */
    const char *label;    /* UTF-8; ignored for a separator */
    uint32_t flags;       /* libliui_tray_menu_flag */
} libliui_tray_menu_item;

/*
 * ARGB32 image in network byte order (A,R,G,B), rows top to bottom, no
 * padding. The pixels are copied by libliui_tray_set_icon_pixmaps.
 */
typedef struct libliui_tray_pixmap {
    uint32_t struct_size; /* sizeof(libliui_tray_pixmap) */
    uint32_t width;
    uint32_t height;
    const uint8_t *data;
} libliui_tray_pixmap;

typedef void (LIBLIUI_CALL *libliui_tray_activate_fn)(void *userdata);
typedef void (LIBLIUI_CALL *libliui_tray_menu_fn)(
    void *userdata, uint32_t item_id);

typedef struct libliui_tray_options {
    uint32_t struct_size; /* sizeof(libliui_tray_options) */
    const char *id;       /* application id; defaults to "libliui" */
    const char *title;    /* menu/tooltip title; defaults to id */
    const char *icon_name; /* XDG icon theme name */
    libliui_tray_activate_fn activate;
    void *activate_userdata;
    libliui_tray_menu_fn menu;
    void *menu_userdata;
    const libliui_tray_menu_item *items;
    uint32_t item_count;
} libliui_tray_options;

/*
 * Create a StatusNotifierItem (SNI) tray item on the user session bus.
 * Exports the item and registers it with the desktop's
 * StatusNotifierWatcher before returning. The callbacks are invoked from the
 * tray worker thread; hosts should forward them to their own UI thread.
 *
 * Requires a running StatusNotifierWatcher. On desktops without one the call
 * fails with LIBLIUI_RESULT_UNSUPPORTED, and the host should fall back to
 * normal window closing instead of hiding the window.
 */
LIBLIUI_TRAY_API libliui_result
libliui_tray_create(const libliui_tray_options *options,
                    libliui_tray **out_tray);

/*
 * Replace the tray menu at runtime. The items are copied; the update is
 * applied by the tray worker and a com.canonical.dbusmenu LayoutUpdated
 * signal is emitted. The callback ids are host-defined and unchanged by the
 * swap. This function may be called from any thread, but must not be called
 * from a tray callback.
 */
LIBLIUI_TRAY_API libliui_result
libliui_tray_set_menu(libliui_tray *tray,
                      const libliui_tray_menu_item *items,
                      uint32_t item_count);

/*
 * Replace the SNI IconPixmap images at runtime and emit NewIcon. Each image
 * is ARGB32 in network byte order with no row padding. Passing count 0 clears
 * the pixmaps. The update is applied by the tray worker thread.
 */
LIBLIUI_TRAY_API libliui_result
libliui_tray_set_icon_pixmaps(libliui_tray *tray,
                              const libliui_tray_pixmap *pixmaps,
                              uint32_t pixmap_count);

/*
 * Set the SNI ToolTip title and description. A null or empty title falls back
 * to the tray title. The update is applied by the tray worker and emits
 * NewToolTip.
 */
LIBLIUI_TRAY_API libliui_result
libliui_tray_set_tooltip(libliui_tray *tray, const char *title,
                         const char *description);

/*
 * Unregister and destroy the tray item. Must not be called from a tray
 * callback. Waits for the worker thread to finish.
 */
LIBLIUI_TRAY_API void
libliui_tray_destroy(libliui_tray *tray);

#ifdef __cplusplus
}
#endif
