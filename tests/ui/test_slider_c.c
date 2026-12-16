#include <math.h>
#include <stdio.h>

#include "libliui/ui/slider.h"

static int failures = 0;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "FAIL: %s\n", message);
    }
}

int main(void) {
    libliui_ui_slider_desc desc = {0};
    desc.struct_size = (uint32_t)sizeof(desc);
    desc.value = 0.65f;
    float width = 0.0f;
    float height = 0.0f;
    check(libliui_ui_slider_measure(&desc, &width, &height) ==
                  LIBLIUI_RESULT_OK &&
              width == 160.0f && height == 28.0f,
          "slider default measure");
    desc.width = 220.0f;
    desc.height = 40.0f;
    check(libliui_ui_slider_measure(&desc, &width, &height) ==
                  LIBLIUI_RESULT_OK &&
              width == 220.0f && height == 40.0f,
          "slider custom measure");
    desc.width = -1.0f;
    check(libliui_ui_slider_measure(&desc, &width, &height) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "slider rejects negative width");
    desc.width = 0.0f;
    desc.height = -1.0f;
    check(libliui_ui_slider_measure(&desc, &width, &height) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "slider rejects negative height");
    desc.height = 0.0f;
    desc.value = NAN;
    check(libliui_ui_slider_measure(&desc, &width, &height) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "slider rejects NaN value");
    desc.value = 0.0f;
    desc.state = 99u;
    check(libliui_ui_slider_measure(&desc, &width, &height) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "slider rejects unknown state bits");
    desc.state = LIBLIUI_UI_SLIDER_STATE_HOVERED |
                 LIBLIUI_UI_SLIDER_STATE_FOCUSED;
    check(libliui_ui_slider_measure(&desc, &width, &height) ==
              LIBLIUI_RESULT_OK,
          "slider accepts combined state flags");
    check(libliui_ui_slider_measure(NULL, &width, &height) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "slider rejects null desc");
    check(libliui_ui_slider_measure(&desc, NULL, &height) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "slider rejects null width");
    check(libliui_ui_slider_measure(&desc, &width, NULL) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "slider rejects null height");
    desc.struct_size = 0;
    check(libliui_ui_slider_measure(&desc, &width, &height) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "slider rejects invalid struct size");

    desc.struct_size = (uint32_t)sizeof(desc);
    libliui_ui_canvas canvas = {0};
    const libliui_rect rect = {0.0f, 0.0f, 160.0f, 28.0f};
    check(libliui_ui_slider_draw(&canvas, &desc, rect) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "slider draw rejects uninitialized view");
    return failures == 0 ? 0 : 1;
}
