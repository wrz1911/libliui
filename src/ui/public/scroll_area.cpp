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

struct AreaGeometry {
    uint32_t flags = LIBLIUI_UI_SCROLL_AREA_AXIS_NONE;
    libliui_rect viewport{};
    libliui_rect vertical_bar{};
    libliui_rect horizontal_bar{};
    float offset_x = 0.0f;
    float offset_y = 0.0f;
    float max_offset_x = 0.0f;
    float max_offset_y = 0.0f;
    float vertical_value = 0.0f;
    float vertical_extent = 1.0f;
    float horizontal_value = 0.0f;
    float horizontal_extent = 1.0f;
};

AreaGeometry area_geometry(const libliui_ui_scroll_area_desc &desc,
                           libliui_rect rect) noexcept {
    bool vertical = desc.content_height > rect.height;
    bool horizontal = desc.content_width > rect.width;
    if (vertical &&
        desc.content_width > rect.width - scrollbar_thickness) {
        horizontal = true;
    }
    if (horizontal &&
        desc.content_height > rect.height - scrollbar_thickness) {
        vertical = true;
    }
    const float viewport_width =
        std::max(0.0f, rect.width - (vertical ? scrollbar_thickness : 0.0f));
    const float viewport_height =
        std::max(0.0f, rect.height - (horizontal ? scrollbar_thickness : 0.0f));
    AreaGeometry geometry;
    geometry.flags =
        (vertical ? LIBLIUI_UI_SCROLL_AREA_AXIS_VERTICAL : 0u) |
        (horizontal ? LIBLIUI_UI_SCROLL_AREA_AXIS_HORIZONTAL : 0u);
    geometry.viewport =
        libliui_rect{rect.x, rect.y, viewport_width, viewport_height};
    geometry.offset_x =
        clamp_offset(desc.offset_x, desc.content_width, viewport_width);
    geometry.offset_y =
        clamp_offset(desc.offset_y, desc.content_height, viewport_height);
    geometry.max_offset_x =
        std::max(0.0f, desc.content_width - viewport_width);
    geometry.max_offset_y =
        std::max(0.0f, desc.content_height - viewport_height);
    if (vertical) {
        geometry.vertical_bar =
            libliui_rect{rect.x + rect.width - scrollbar_thickness, rect.y,
                         scrollbar_thickness, viewport_height};
        geometry.vertical_value =
            geometry.max_offset_y > 0.0f
                ? geometry.offset_y / geometry.max_offset_y
                : 0.0f;
        geometry.vertical_extent =
            desc.content_height > 0.0f
                ? viewport_height / desc.content_height
                : 1.0f;
    }
    if (horizontal) {
        geometry.horizontal_bar =
            libliui_rect{rect.x, rect.y + rect.height - scrollbar_thickness,
                         viewport_width, scrollbar_thickness};
        geometry.horizontal_value =
            geometry.max_offset_x > 0.0f
                ? geometry.offset_x / geometry.max_offset_x
                : 0.0f;
        geometry.horizontal_extent =
            desc.content_width > 0.0f
                ? viewport_width / desc.content_width
                : 1.0f;
    }
    return geometry;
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
libliui_ui_scroll_area_layout(const libliui_ui_scroll_area_desc *desc,
                              libliui_rect rect,
                              libliui_ui_scroll_area_geometry *out_geometry) {
    if (!valid_desc(desc) || !valid_rect(rect) ||
        out_geometry == nullptr ||
        out_geometry->struct_size < sizeof(*out_geometry)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const AreaGeometry geometry = area_geometry(*desc, rect);
    out_geometry->flags = geometry.flags;
    out_geometry->viewport = geometry.viewport;
    out_geometry->vertical_bar = geometry.vertical_bar;
    out_geometry->horizontal_bar = geometry.horizontal_bar;
    out_geometry->offset_x = geometry.offset_x;
    out_geometry->offset_y = geometry.offset_y;
    out_geometry->max_offset_x = geometry.max_offset_x;
    out_geometry->max_offset_y = geometry.max_offset_y;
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
    const AreaGeometry geometry = area_geometry(*desc, rect);
    libliui_result result =
        libliui_core_canvas_push_clip(canvas->core, geometry.viewport);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const libliui_rect content_rect{
        rect.x - geometry.offset_x, rect.y - geometry.offset_y,
        desc->content_width,
        desc->content_height};
    desc->content(desc->userdata, const_cast<libliui_ui_canvas *>(canvas),
                  content_rect);
    result = libliui_core_canvas_pop_clip(canvas->core);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (geometry.flags & LIBLIUI_UI_SCROLL_AREA_AXIS_VERTICAL) {
        draw_scrollbar(
            canvas, geometry.vertical_bar,
            LIBLIUI_UI_SCROLLBAR_VERTICAL, geometry.vertical_value,
            geometry.vertical_extent, &result);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (geometry.flags & LIBLIUI_UI_SCROLL_AREA_AXIS_HORIZONTAL) {
        draw_scrollbar(
            canvas, geometry.horizontal_bar,
            LIBLIUI_UI_SCROLLBAR_HORIZONTAL, geometry.horizontal_value,
            geometry.horizontal_extent, &result);
    }
    return result;
}
