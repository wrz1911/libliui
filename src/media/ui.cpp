#include "libliui/media/ui.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

#include "libliui/ui/canvas.h"
#include "libliui/ui/label.h"
#include "libliui/ui/progress.h"

namespace {

constexpr float card_width = 320.0f;
constexpr float pad = 20.0f;
constexpr float line_gap = 4.0f;
constexpr float progress_gap = 12.0f;
constexpr float progress_height = 6.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return (text != nullptr && length != 0) || (text == nullptr && length == 0);
}

bool valid_desc(const libliui_media_ui_now_playing_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->title != nullptr && desc->title_length != 0 &&
           valid_text(desc->artist, desc->artist_length) &&
           std::isfinite(desc->progress);
}

libliui_result label_size(const libliui_ui_canvas *canvas,
                          const char *text, std::uint32_t length,
                          std::uint32_t role, std::uint32_t color,
                          float *out_width, float *out_height) {
    libliui_ui_label_desc label{};
    label.struct_size = sizeof(label);
    label.text = text;
    label.text_length = length;
    label.role = role;
    label.color = color;
    label.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
    return libliui_ui_label_measure(canvas, &label, out_width, out_height);
}

} // namespace

extern "C" const char *
libliui_media_ui_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "unsupported media UI";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "invalid media UI state";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "media UI/platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal media UI error";
    }
    return "unknown media UI error";
}

extern "C" libliui_result
libliui_media_ui_now_playing_measure(
    const libliui_ui_canvas *canvas,
    const libliui_media_ui_now_playing_desc *desc,
    float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float title_width = 0.0f;
    float title_height = 0.0f;
    libliui_result result = label_size(
        canvas, desc->title, desc->title_length, LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT, &title_width, &title_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float artist_height = 0.0f;
    if (desc->artist_length != 0) {
        float artist_width = 0.0f;
        result = label_size(
            canvas, desc->artist, desc->artist_length,
            LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
            &artist_width, &artist_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    *out_width = card_width;
    *out_height = pad * 2.0f + title_height +
                  (artist_height > 0.0f ? line_gap + artist_height : 0.0f) +
                  progress_gap + progress_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_media_ui_now_playing_draw(
    const libliui_ui_canvas *canvas,
    const libliui_media_ui_now_playing_desc *desc,
    libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float title_width = 0.0f;
    float title_height = 0.0f;
    libliui_result result = label_size(
        canvas, desc->title, desc->title_length, LIBLIUI_UI_TEXT_LABEL,
        LIBLIUI_UI_THEME_COLOR_TEXT, &title_width, &title_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float artist_height = 0.0f;
    if (desc->artist_length != 0) {
        float artist_width = 0.0f;
        result = label_size(
            canvas, desc->artist, desc->artist_length,
            LIBLIUI_UI_TEXT_CAPTION, LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
            &artist_width, &artist_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    float theme_radius = 0.0f;
    result = libliui_ui_theme_metric(
        canvas->theme, LIBLIUI_UI_THEME_METRIC_RADIUS, &theme_radius);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float radius =
        std::min(rect.width * 0.5f, std::max(0.0f, theme_radius) + 4.0f);
    result = libliui_ui_canvas_draw_shadow(
        canvas,
        libliui_rect{rect.x, rect.y + 6.0f, rect.width, rect.height},
        radius, 24.0f, LIBLIUI_UI_THEME_COLOR_SHADOW);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_fill(
        canvas, rect, radius, LIBLIUI_UI_THEME_COLOR_ELEVATED);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    result = libliui_ui_canvas_stroke(
        canvas, rect, radius, 1.0f, LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const float content_x = rect.x + pad;
    const float content_width = std::max(0.0f, rect.width - 2.0f * pad);
    float y = rect.y + pad;
    libliui_ui_label_desc label{};
    label.struct_size = sizeof(label);
    label.text = desc->title;
    label.text_length = desc->title_length;
    label.role = LIBLIUI_UI_TEXT_LABEL;
    label.color = LIBLIUI_UI_THEME_COLOR_TEXT;
    label.align = LIBLIUI_UI_LABEL_ALIGN_LEFT;
    result = libliui_ui_label_draw(
        canvas, &label, libliui_rect{content_x, y, content_width, title_height});
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    y += title_height;
    if (desc->artist_length != 0) {
        label.text = desc->artist;
        label.text_length = desc->artist_length;
        label.role = LIBLIUI_UI_TEXT_CAPTION;
        label.color = LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        result = libliui_ui_label_draw(
            canvas, &label,
            libliui_rect{content_x, y + line_gap, content_width,
                         artist_height});
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    libliui_ui_progress_desc progress{};
    progress.struct_size = sizeof(progress);
    progress.value = desc->progress;
    progress.width = content_width;
    progress.height = progress_height;
    const float progress_y =
        rect.y + rect.height - pad - progress_height;
    return libliui_ui_progress_draw(
        canvas, &progress,
        libliui_rect{content_x, progress_y, content_width, progress_height});
}
