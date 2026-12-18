#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/export.h"
#include "libliui/core/input.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Common public-UI event envelope. It forwards core pointer/key/text-input
 * events without copying their payload. The selected event pointer must stay
 * valid for the duration of the dispatch call.
 */
typedef enum libliui_ui_event_type {
    LIBLIUI_UI_EVENT_POINTER = 1,
    LIBLIUI_UI_EVENT_KEY,
    LIBLIUI_UI_EVENT_TEXT_INPUT
} libliui_ui_event_type;

typedef struct libliui_ui_event {
    uint32_t struct_size; /* sizeof(libliui_ui_event) */
    uint32_t type;        /* libliui_ui_event_type */
    const libliui_core_pointer_event *pointer;
    const libliui_core_key_event *key;
    const libliui_core_text_input_event *text_input;
} libliui_ui_event;

/*
 * Event target callback. It returns OK and sets *out_handled to true when the
 * target consumed the event, or false to let the dispatcher try the next
 * target. A non-OK result stops dispatch and is returned to the caller.
 */
typedef libliui_result (LIBLIUI_CALL *libliui_ui_event_handler_fn)(
    void *userdata, const libliui_ui_event *event, bool *out_handled);

typedef struct libliui_ui_event_target {
    uint32_t struct_size; /* sizeof(libliui_ui_event_target) */
    libliui_ui_event_handler_fn handler;
    void *userdata;
} libliui_ui_event_target;

/*
 * Dispatches one event to targets in caller-specified order. The first target
 * that returns OK with *out_handled true stops dispatch. target_count may be
 * zero. This function owns no focus, pointer capture or target list state: the
 * caller chooses the targets and their order for every event.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_event_dispatch(const libliui_ui_event_target *targets,
                          uint32_t target_count,
                          const libliui_ui_event *event,
                          bool *out_handled);

#ifdef __cplusplus
}
#endif
