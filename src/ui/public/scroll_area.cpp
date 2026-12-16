#include "libliui/ui/scroll_area.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "libliui/ui/scrollbar.h"

namespace {

constexpr float default_width = 240.0f;
constexpr float default_height = 160.0f;
constexpr float scrollbar_thickness = 12.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_scroll_area_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           std::isfinite(desc->content_width) &&
           std::isfinite(desc->content_height) &&
           desc->content_width >= 0.0f && desc->content_height >= 0.0f &&
           std::isfinite(desc->offset_x) && std::isfinite(desc->offset_y) &&
           desc->offset_x >= 0.0f && desc->offset_y >= 0.0f &&
           std::isfinite(desc->width) && std::isfinite(desc->height) &&
           desc->width >= 0.0f && desc->height >= 0.0f;
}

float clamp_offset(float offset, float content, float viewport) noexcept {
    return std::clamp(offset, 0.0f, std::max(0.0f, content - viewport));
}

void draw_scrollbar(const libliui_ui_canvas *canvas, libliui_rect rect,
                    uint32_t orientation, float value, float extent,
                    libliui_result *result) {
    libliui_ui_scrollbar_desc scrollbar{};
    scrollbar.struct_size = sizeof(scrollbar);
    scrollbar.orientation = orientation;
    scrollbar.state = LIBLIUI_UI_SCROLLBAR_STATE_NONE;
    scrollbar.length =
        orientation == LIBLIUI_UI_SCROLLBAR_VERTICAL ? rect.height
                                                     : rect.width;
    scrollbar.thickness = scrollbar_thickness;
    scrollbar.value = value;
    scrollbar.extent = extent;
    *result = libliui_ui_scrollbar_draw(canvas, &scrollbar, rect);
}

} // namespace

extern "C" libliui_result
libliui_ui_scroll_area_measure(const libliui_ui_canvas *canvas,
                               const libliui_ui_scroll_area_desc *desc,
                               float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_width = desc->width > 0.0f ? desc->width : default_width;
    *out_height = desc->height > 0.0f ? desc->height : default_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_scroll_area_draw(const libliui_ui_canvas *canvas,
                            const libliui_ui_scroll_area_desc *desc,
                            libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc->content == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    bool vertical = desc->content_height > rect.height;
    bool horizontal = desc->content_width > rect.width;
    if (vertical && desc->content_width > rect.width - scrollbar_thickness) {
        horizontal = true;
    }
    if (horizontal &&
        desc->content_height > rect.height - scrollbar_thickness) {
        vertical = true;
    }
    const float viewport_width =
        std::max(0.0f, rect.width - (vertical ? scrollbar_thickness : 0.0f));
    const float viewport_height =
        std::max(0.0f, rect.height - (horizontal ? scrollbar_thickness : 0.0f));
    const float offset_x =
        clamp_offset(desc->offset_x, desc->content_width, viewport_width);
    const float offset_y =
        clamp_offset(desc->offset_y, desc->content_height, viewport_height);
    const libliui_rect viewport{rect.x, rect.y, viewport_width,
                                viewport_height};
    libliui_result result =
        libliui_core_canvas_push_clip(canvas->core, viewport);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const libliui_rect content_rect{
        rect.x - offset_x, rect.y - offset_y, desc->content_width,
        desc->content_height};
    desc->content(desc->userdata, const_cast<libliui_ui_canvas *>(canvas),
                  content_rect);
    result = libliui_core_canvas_pop_clip(canvas->core);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (vertical) {
        const float range =
            std::max(0.0f, desc->content_height - viewport_height);
        const float value =
            range > 0.0f ? offset_y / range : 0.0f;
        const float extent =
            desc->content_height > 0.0f
                ? viewport_height / desc->content_height
                : 1.0f;
        draw_scrollbar(
            canvas,
            libliui_rect{rect.x + rect.width - scrollbar_thickness, rect.y,
                         scrollbar_thickness, viewport_height},
            LIBLIUI_UI_SCROLLBAR_VERTICAL, value, extent, &result);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (horizontal) {
        const float range =
            std::max(0.0f, desc->content_width - viewport_width);
        const float value =
            range > 0.0f ? offset_x / range : 0.0f;
        const float extent =
            desc->content_width > 0.0f
                ? viewport_width / desc->content_width
                : 1.0f;
        draw_scrollbar(
            canvas,
            libliui_rect{rect.x, rect.y + rect.height - scrollbar_thickness,
                         viewport_width, scrollbar_thickness},
            LIBLIUI_UI_SCROLLBAR_HORIZONTAL, value, extent, &result);
    }
    return result;
}
