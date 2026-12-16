#include <stdio.h>

#include "libliui/ui/layout.h"

static int failures = 0;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "FAIL: %s\n", message);
    }
}

static int near(float a, float b) {
    return a > b - 0.01f && a < b + 0.01f;
}

int main(void) {
    check(near(libliui_ui_layout_minimum_hit_target(), 28.0f),
          "minimum hit target");

    libliui_ui_layout_item items[4];
    for (int i = 0; i < 4; ++i) {
        libliui_ui_layout_item_init(&items[i]);
        check(items[i].max_width > 1.0e30f &&
                  items[i].max_height > 1.0e30f,
              "item init leaves max unbounded");
        items[i].width = 100.0f;
        items[i].height = 40.0f;
    }
    libliui_ui_layout_flow_options flow_options;
    libliui_ui_layout_flow_options_init(&flow_options);
    flow_options.gap = 8.0f;
    flow_options.cross_gap = 10.0f;
    libliui_rect flow_rects[4] = {0};
    libliui_ui_layout_result result = {0};
    result.struct_size = (uint32_t)sizeof(result);
    check(libliui_ui_layout_flow(
              (libliui_rect){10.0f, 20.0f, 300.0f, 200.0f}, items, 4,
              &flow_options, flow_rects, 4, &result) == LIBLIUI_RESULT_OK,
          "flow layout succeeds");
    check(result.count == 4 && near(flow_rects[0].x, 10.0f) &&
              near(flow_rects[0].y, 20.0f) &&
              near(flow_rects[1].x, 118.0f) &&
              near(flow_rects[2].x, 10.0f) &&
              near(flow_rects[2].y, 70.0f) &&
              !libliui_ui_layout_overlaps(flow_rects[0], flow_rects[1],
                                          0.0001f),
          "flow positions and non-overlap");
    libliui_ui_layout_item hit_item;
    libliui_ui_layout_item_init(&hit_item);
    hit_item.width = 10.0f;
    hit_item.height = 10.0f;
    hit_item.hit_target = libliui_ui_layout_minimum_hit_target();
    result = (libliui_ui_layout_result){.struct_size =
                                            (uint32_t)sizeof(result)};
    check(libliui_ui_layout_flow(
              (libliui_rect){0.0f, 0.0f, 200.0f, 100.0f}, &hit_item, 1,
              NULL, flow_rects, 1, &result) == LIBLIUI_RESULT_OK &&
              near(flow_rects[0].width, 28.0f) &&
              near(flow_rects[0].height, 28.0f),
          "flow applies the minimum hit target");

    libliui_ui_layout_grid_options grid_options;
    libliui_ui_layout_grid_options_init(&grid_options);
    grid_options.columns = 2;
    grid_options.gap = 10.0f;
    grid_options.row_gap = 10.0f;
    libliui_rect grid_rects[3] = {0};
    result = (libliui_ui_layout_result){.struct_size =
                                            (uint32_t)sizeof(result)};
    check(libliui_ui_layout_grid(
              (libliui_rect){0.0f, 0.0f, 300.0f, 200.0f}, items, 3,
              &grid_options, grid_rects, 3, &result) == LIBLIUI_RESULT_OK,
          "grid layout succeeds");
    check(result.count == 3 &&
              !libliui_ui_layout_overlaps(grid_rects[0], grid_rects[1],
                                          0.0001f) &&
              grid_rects[2].y > grid_rects[0].y,
          "grid wraps rows without overlap");

    libliui_ui_width_class width = LIBLIUI_UI_WIDTH_COMPACT;
    check(libliui_ui_layout_width_class(500.0f, NULL, &width) ==
                  LIBLIUI_RESULT_OK &&
              width == LIBLIUI_UI_WIDTH_COMPACT,
          "compact width class");
    check(libliui_ui_layout_width_class(700.0f, NULL, &width) ==
                  LIBLIUI_RESULT_OK &&
              width == LIBLIUI_UI_WIDTH_MEDIUM,
          "medium width class");
    check(libliui_ui_layout_width_class(1000.0f, NULL, &width) ==
                  LIBLIUI_RESULT_OK &&
              width == LIBLIUI_UI_WIDTH_EXPANDED,
          "expanded width class");

    libliui_rect floating = {0};
    check(libliui_ui_layout_place_floating(
              (libliui_rect){100.0f, 100.0f, 100.0f, 40.0f},
              (libliui_ui_size){80.0f, 60.0f},
              (libliui_rect){0.0f, 0.0f, 400.0f, 300.0f}, 8.0f, true,
              &floating) == LIBLIUI_RESULT_OK &&
              near(floating.x, 110.0f) && near(floating.y, 148.0f),
          "place floating below anchor");

    libliui_rect snapped = {0};
    check(libliui_ui_layout_snap_to_pixel(
              (libliui_rect){1.2f, 1.2f, 10.1f, 10.1f}, 2.0f,
              &snapped) == LIBLIUI_RESULT_OK &&
              near(snapped.x, 1.0f) && near(snapped.y, 1.0f) &&
              near(snapped.width, 10.5f) && near(snapped.height, 10.5f),
          "snap to physical pixel");
    check(libliui_ui_layout_overlaps(
              (libliui_rect){0.0f, 0.0f, 10.0f, 10.0f},
              (libliui_rect){5.0f, 5.0f, 10.0f, 10.0f}, 0.01f),
          "overlap detection");

    libliui_ui_layout_item bad_item = items[0];
    bad_item.struct_size = 0;
    check(libliui_ui_layout_flow(
              (libliui_rect){0.0f, 0.0f, 300.0f, 200.0f}, &bad_item, 1,
              &flow_options, flow_rects, 1, &result) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "invalid item size");
    check(libliui_ui_layout_flow(
              (libliui_rect){0.0f, 0.0f, 300.0f, 200.0f}, items, 4,
              &flow_options, flow_rects, 3, &result) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "insufficient output capacity");
    check(libliui_ui_layout_snap_to_pixel(
              (libliui_rect){0.0f, 0.0f, 10.0f, 10.0f}, 0.0f,
              &snapped) == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "snap rejects zero scale");

    return failures == 0 ? 0 : 1;
}
