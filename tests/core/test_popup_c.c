#include "libliui/core/window.h"

#include <stdint.h>
#include <stdio.h>

int main(void) {
    libliui_core_window_popup_desc popup;
    libliui_core_window_popup_desc_init(&popup);
    const uint32_t all = LIBLIUI_CORE_WINDOW_POPUP_ADJUST_SLIDE_X |
                         LIBLIUI_CORE_WINDOW_POPUP_ADJUST_SLIDE_Y |
                         LIBLIUI_CORE_WINDOW_POPUP_ADJUST_FLIP_X |
                         LIBLIUI_CORE_WINDOW_POPUP_ADJUST_FLIP_Y |
                         LIBLIUI_CORE_WINDOW_POPUP_ADJUST_RESIZE_X |
                         LIBLIUI_CORE_WINDOW_POPUP_ADJUST_RESIZE_Y;
    if (popup.struct_size != sizeof(popup) || popup.adjustment != all ||
        popup.anchor_width != 1 || popup.anchor_height != 1) {
        fprintf(stderr, "popup desc defaults are invalid\n");
        return 1;
    }
    libliui_core_window_desc desc = {0};
    desc.struct_size = sizeof(desc);
    desc.width = 120;
    desc.height = 80;
    libliui_core_window *out = (libliui_core_window *)(uintptr_t)1;
    if (libliui_core_window_create_popup(NULL, &popup, &desc, NULL, &out) !=
            LIBLIUI_RESULT_INVALID_ARGUMENT ||
        out != NULL) {
        fprintf(stderr, "popup creation argument validation failed\n");
        return 1;
    }
    int32_t x = 0, y = 0;
    if (libliui_core_window_popup_position(NULL, &x, &y) !=
        LIBLIUI_RESULT_INVALID_ARGUMENT) {
        fprintf(stderr, "popup position argument validation failed\n");
        return 1;
    }
    libliui_core_window_popup_desc_init(NULL);
    printf("popup C ABI validation tests passed\n");
    return 0;
}
