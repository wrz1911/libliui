#include <stdio.h>

#include "libliui/ui/toggle.h"

static int failures = 0;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "FAIL: %s\n", message);
    }
}

int main(void) {
    libliui_ui_toggle_desc desc = {0};
    desc.struct_size = (uint32_t)sizeof(desc);
    float width = 0.0f;
    float height = 0.0f;
    check(libliui_ui_toggle_measure(&desc, &width, &height) ==
                  LIBLIUI_RESULT_OK &&
              width == 49.0f && height == 28.0f,
          "toggle default measure");
    desc.height = 40.0f;
    check(libliui_ui_toggle_measure(&desc, &width, &height) ==
                  LIBLIUI_RESULT_OK &&
              width == 70.0f && height == 40.0f,
          "toggle custom height measure");
    desc.height = -1.0f;
    check(libliui_ui_toggle_measure(&desc, &width, &height) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "toggle rejects negative height");
    desc.height = 0.0f;
    desc.state = 99u;
    check(libliui_ui_toggle_measure(&desc, &width, &height) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "toggle rejects unknown state bits");
    desc.state = LIBLIUI_UI_TOGGLE_STATE_HOVERED |
                 LIBLIUI_UI_TOGGLE_STATE_FOCUSED;
    check(libliui_ui_toggle_measure(&desc, &width, &height) ==
              LIBLIUI_RESULT_OK,
          "toggle accepts combined state flags");
    check(libliui_ui_toggle_measure(NULL, &width, &height) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "toggle rejects null desc");
    check(libliui_ui_toggle_measure(&desc, NULL, &height) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "toggle rejects null width");
    check(libliui_ui_toggle_measure(&desc, &width, NULL) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "toggle rejects null height");
    desc.struct_size = 0;
    check(libliui_ui_toggle_measure(&desc, &width, &height) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "toggle rejects invalid struct size");

    desc.struct_size = (uint32_t)sizeof(desc);
    libliui_ui_canvas canvas = {0};
    const libliui_rect rect = {0.0f, 0.0f, 49.0f, 28.0f};
    check(libliui_ui_toggle_draw(&canvas, &desc, rect) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "toggle draw rejects an uninitialized view");
    return failures == 0 ? 0 : 1;
}
