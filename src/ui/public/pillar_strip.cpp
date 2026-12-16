#include "libliui/ui/pillar_strip.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "libliui/ui/label.h"

namespace {

constexpr float header_height = 18.0f;
constexpr float header_gap = 4.0f;
constexpr float min_width = 160.0f;
constexpr float column_width = 48.0f;
constexpr float height = 84.0f;

bool valid_canvas(const libliui_ui_canvas *canvas) noexcept {
    return canvas != nullptr && canvas->struct_size >= sizeof(*canvas) &&
           canvas->core != nullptr && canvas->theme != nullptr;
}

bool valid_rect(libliui_rect rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool valid_text(const char *text, std::size_t capacity) noexcept {
    return std::memchr(text, '\0', capacity) != nullptr;
}

bool valid_desc(const libliui_ui_pillar_strip_desc *desc) noexcept {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->pillars == nullptr || desc->pillar_count == 0 ||
        desc->pillar_count > 5) {
        return false;
    }
    for (std::uint32_t i = 0; i < desc->pillar_count; ++i) {
        const libliui_ui_pillar &pillar = desc->pillars[i];
        if (pillar.struct_size < sizeof(pillar) ||
            !valid_text(pillar.label, sizeof(pillar.label)) ||
            !valid_text(pillar.characters, sizeof(pillar.characters))) {
            return false;
        }
    }
    return true;
}

std::size_t first_utf8_length(std::string_view text) noexcept {
    if (text.empty()) {
        return 0;
    }
    const unsigned char lead = static_cast<unsigned char>(text.front());
    std::size_t length = 1;
    if ((lead & 0xE0) == 0xC0) {
        length = 2;
    } else if ((lead & 0xF0) == 0xE0) {
        length = 3;
    } else if ((lead & 0xF8) == 0xF0) {
        length = 4;
    }
    return std::min(length, text.size());
}

std::string stacked_characters(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const std::size_t first = first_utf8_length(text);
    if (first >= text.size()) {
        return std::string(text);
    }
    std::string result;
    result.reserve(text.size() + 1);
    result.append(text.substr(0, first));
    result.push_back('\n');
    result.append(text.substr(first));
    return result;
}

libliui_result measure_label(const libliui_ui_canvas *canvas,
                             const std::string &text, std::uint32_t role,
                             std::uint32_t color, float *out_height) {
    if (text.empty()) {
        *out_height = 0.0f;
        return LIBLIUI_RESULT_OK;
    }
    libliui_ui_label_desc label{};
    label.struct_size = sizeof(label);
    label.text = text.data();
    label.text_length = static_cast<std::uint32_t>(text.size());
    label.role = role;
    label.color = color;
    label.align = LIBLIUI_UI_LABEL_ALIGN_CENTER;
    float width = 0.0f;
    return libliui_ui_label_measure(canvas, &label, &width, out_height);
}

} // namespace

extern "C" libliui_result
libliui_ui_pillar_strip_measure(const libliui_ui_canvas *canvas,
                                const libliui_ui_pillar_strip_desc *desc,
                                float *out_width, float *out_height) {
    if (!valid_canvas(canvas) || !valid_desc(desc) ||
        out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_width = std::max(
        min_width,
        static_cast<float>(desc->pillar_count) * column_width);
    *out_height = height;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_pillar_strip_draw(const libliui_ui_canvas *canvas,
                             const libliui_ui_pillar_strip_desc *desc,
                             libliui_rect rect) {
    if (!valid_canvas(canvas) || !valid_desc(desc) || !valid_rect(rect)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float column = rect.width / static_cast<float>(desc->pillar_count);
    float max_body_height = 0.0f;
    for (std::uint32_t i = 0; i < desc->pillar_count; ++i) {
        const std::string body =
            stacked_characters(desc->pillars[i].characters);
        float body_height = 0.0f;
        const libliui_result result = measure_label(
            canvas, body, LIBLIUI_UI_TEXT_TITLE,
            LIBLIUI_UI_THEME_COLOR_TEXT, &body_height);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        max_body_height = std::max(max_body_height, body_height);
    }
    const float content_height =
        header_height + header_gap + max_body_height;
    const float start_y =
        rect.y + std::max(0.0f, (rect.height - content_height) * 0.5f);
    for (std::uint32_t i = 0; i < desc->pillar_count; ++i) {
        const libliui_ui_pillar &pillar = desc->pillars[i];
        const float x = rect.x + column * static_cast<float>(i);
        libliui_ui_label_desc label{};
        label.struct_size = sizeof(label);
        label.text = pillar.label;
        label.text_length =
            static_cast<std::uint32_t>(std::strlen(pillar.label));
        label.role = LIBLIUI_UI_TEXT_CAPTION;
        label.color = LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        label.align = LIBLIUI_UI_LABEL_ALIGN_CENTER;
        libliui_result result = libliui_ui_label_draw(
            canvas, &label,
            libliui_rect{x, start_y, column, header_height});
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        const std::string body =
            stacked_characters(pillar.characters);
        if (body.empty()) {
            continue;
        }
        label.text = body.data();
        label.text_length =
            static_cast<std::uint32_t>(body.size());
        label.role = LIBLIUI_UI_TEXT_TITLE;
        label.color = LIBLIUI_UI_THEME_COLOR_TEXT;
        result = libliui_ui_label_draw(
            canvas, &label,
            libliui_rect{x, start_y + header_height + header_gap,
                         column, max_body_height});
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    return LIBLIUI_RESULT_OK;
}
