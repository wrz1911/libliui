#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/export.h"
#include "libliui/ui/theme.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Caller-serialized Xun session. It owns the headless Engine and Theme and
 * exposes the existing xun JSON tools without duplicating their semantics. */
typedef struct libliui_ui_xun libliui_ui_xun;

LIBLIUI_UI_API libliui_result
libliui_ui_xun_create(uint32_t theme_kind, /* libliui_ui_theme_kind */
                      libliui_ui_xun **out_session);

LIBLIUI_UI_API void libliui_ui_xun_destroy(libliui_ui_xun *session);

/* Runs xun.catalog/solve/patch/inspect/measure/hit and the other existing
 * xun::json::run_tool requests. Protocol failures are returned as an ok:false
 * JSON response with LIBLIUI_RESULT_OK; invalid C arguments/allocation errors
 * use libliui_result. The output is NUL-terminated and also reports its byte
 * length excluding NUL. Request size is limited to 16 MiB. */
LIBLIUI_UI_API libliui_result
libliui_ui_xun_run_json(libliui_ui_xun *session,
                        const char *request_json, uint32_t request_length,
                        char **out_json, uint32_t *out_length);

LIBLIUI_UI_API void libliui_ui_xun_json_free(char *json);

#ifdef __cplusplus
}
#endif
