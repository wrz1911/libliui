#include "libliui/ui/xun.h"

#include <stdio.h>
#include <string.h>

static int run_request(libliui_ui_xun *session, const char *request,
                       const char *needle) {
    char *json = NULL;
    uint32_t length = 0;
    const libliui_result result = libliui_ui_xun_run_json(
        session, request, (uint32_t)strlen(request), &json, &length);
    const int ok = result == LIBLIUI_RESULT_OK && json != NULL && length > 0 &&
                   json[length] == '\0' && strstr(json, needle) != NULL;
    if (!ok) {
        fprintf(stderr, "xun C request failed: %s\n",
                json != NULL ? json : libliui_core_result_message(result));
    }
    libliui_ui_xun_json_free(json);
    return ok;
}

int main(void) {
    libliui_ui_xun *session = NULL;
    if (libliui_ui_xun_create(LIBLIUI_UI_THEME_DARK, &session) !=
            LIBLIUI_RESULT_OK ||
        session == NULL) {
        fprintf(stderr, "xun C session creation failed\n");
        return 1;
    }
    const char *catalog = "{\"tool\":\"xun.catalog\"}";
    const char *solve =
        "{\"tool\":\"xun.solve\",\"scene\":{\"root\":{\"id\":\"root\","
        "\"kind\":\"custom\",\"leaf\":\"test\",\"layout\":{\"width\":{"
        "\"mode\":\"fixed\",\"value\":100},\"height\":{\"mode\":\"fixed\","
        "\"value\":50}}}},\"viewport\":{\"width\":200,\"height\":100}}";
    int ok = run_request(session, catalog, "\"ok\":true") &&
             run_request(session, catalog, "xun-0.1") &&
             run_request(session, solve, "\"id\":\"root\"");
    char *json = NULL;
    uint32_t length = 0;
    ok = ok && libliui_ui_xun_run_json(session, "{", 1, &json, &length) ==
                   LIBLIUI_RESULT_OK &&
         json != NULL && strstr(json, "\"ok\":false") != NULL;
    libliui_ui_xun_json_free(json);
    libliui_ui_xun_destroy(session);
    if (!ok) {
        fprintf(stderr, "xun C ABI test failed\n");
        return 1;
    }
    printf("xun C ABI tests passed\n");
    return 0;
}
