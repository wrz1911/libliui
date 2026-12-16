#include "libliui/ui/pagination.h"

#include <cmath>
#include <cstdint>
#include <string>

#include "libliui/ui/button.h"
#include "libliui/ui/label.h"

namespace {

constexpr float button_width = 64.0f;
constexpr float page_width = 80.0f;
constexpr float gap = 8.0f;
constexpr float row_height = 32.0f;
constexpr float total_width =
    button_width * 2.0f + page_width + gap * 2.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_desc(const libliui_ui_pagination_desc *desc) noexcept {
    return desc != nullptr && desc->struct_size >= sizeof(*desc) &&
           desc->page_count != 0 && desc->current < desc->page_count &&
           desc->hovered_button >= -1 && desc->hovered_button <= 1 &&
           desc->focused_button >= -1 && desc->focused_button <= 1;
}

void draw_button(const libliui_ui_canvas *canvas, libliui_rect rect,
                 const char *label, std::uint32_t label_length,
                 bool disabled, bool hovered, bool focused,
                 libliui_result *result) {
    libliui_ui_button_desc button{};
    button.struct_size = sizeof(button);
    button.label = label;
    button.label_length = label_length;
    button.kind = LIBLIUI_UI_BUTTON_GHOST;
    if (disabled) {
        button.state = LIBLIUI_UI_BUTTON_STATE_DISABLED;
    } else {
        if (hovered) {
            button.state |= LIBLIUI_UI_BUTTON_STATE_HOVERED;
        }
        if (focused) {
            button.state |= LIBLIUI_UI_BUTTON_STATE_FOCUSED;
        }
    }
    *result = libliui_ui_button_draw(canvas, &button, rect);
}

} // namespace

extern "C" libliui_result
libliui_ui_pagination_measure(const libliui_ui_canvas *canvas,
                              const libliui_ui_pagination_desc *desc,
                              float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_width = total_width;
    *out_height = row_height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_pagination_draw(const libliui_ui_canvas *canvas,
                           const libliui_ui_pagination_desc *desc,
                           libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_result result = LIBLIUI_RESULT_OK;
    const bool previous_disabled = desc->current == 0;
    const bool next_disabled = desc->current + 1 >= desc->page_count;
    draw_button(canvas,
                libliui_rect{rect.x, rect.y, button_width, row_height},
                "‹", 3, previous_disabled, desc->hovered_button == 0,
                desc->focused_button == 0, &result);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    draw_button(
        canvas,
        libliui_rect{rect.x + button_width + gap + page_width + gap,
                     rect.y, button_width, row_height},
        "›", 3, next_disabled, desc->hovered_button == 1,
        desc->focused_button == 1, &result);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const std::string page_text =
        std::to_string(desc->current + 1) + " / " +
        std::to_string(desc->page_count);
    libliui_ui_label_desc label{};
    label.struct_size = sizeof(label);
    label.text = page_text.data();
    label.text_length = static_cast<std::uint32_t>(page_text.size());
    label.role = LIBLIUI_UI_TEXT_LABEL;
    label.color = LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
    label.align = LIBLIUI_UI_LABEL_ALIGN_CENTER;
    float text_width = 0.0f;
    float text_height = 0.0f;
    result = libliui_ui_label_measure(canvas, &label, &text_width,
                                      &text_height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    return libliui_ui_label_draw(
        canvas, &label,
        libliui_rect{rect.x + button_width + gap,
                     rect.y + (row_height - text_height) * 0.5f,
                     page_width, text_height});
}
