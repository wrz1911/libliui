#pragma once

#include <cstdint>
#include <expected>
#include <utility>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/text_edit.hpp"
#include "libliui/ui/text_layout.h"
#include "libliui/ui/theme.hpp"

namespace libliui::ui {

enum class TextAffinity : std::uint32_t {
    next = LIBLIUI_CORE_TEXT_AFFINITY_NEXT,
    previous = LIBLIUI_CORE_TEXT_AFFINITY_PREVIOUS,
};

struct TextLayoutMetrics {
    float width = 0.0f;
    float height = 0.0f;
    std::uint32_t line_count = 0;
};

struct TextPosition {
    bool hit = false;
    std::uint32_t byte_offset = 0;
    TextAffinity affinity = TextAffinity::next;
};

/*
 * Offscreen multiline layout for a public TextEdit. Construct once and reuse;
 * calls read the edit's current text/selection/preedit and never mutate it or
 * draw. Geometry is relative to the layout's top-left.
 */
class TextLayout {
public:
    TextLayout(const TextLayout &) = delete;
    TextLayout &operator=(const TextLayout &) = delete;

    TextLayout(TextLayout &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

    TextLayout &operator=(TextLayout &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_ui_text_layout_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    ~TextLayout() {
        if (handle_ != nullptr) {
            libliui_ui_text_layout_destroy(handle_);
        }
    }

    static std::expected<TextLayout, Error> create(const Theme &theme) {
        libliui_ui_text_layout *handle = nullptr;
        const libliui_result result = libliui_ui_text_layout_create(
            theme.native_handle(), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return TextLayout(handle);
    }

    [[nodiscard]] std::expected<TextLayoutMetrics, Error>
    measure(const TextEdit &edit, TextRole role, float max_width) const {
        libliui_ui_text_layout_metrics metrics{};
        metrics.struct_size = sizeof(metrics);
        const libliui_result result = libliui_ui_text_layout_measure(
            handle_, edit.native_handle(), static_cast<std::uint32_t>(role),
            max_width, &metrics);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return TextLayoutMetrics{metrics.width, metrics.height,
                                 metrics.line_count};
    }

    [[nodiscard]] std::expected<core::Rect, Error>
    caret_rect(const TextEdit &edit, TextRole role, float max_width,
               TextAffinity affinity = TextAffinity::next) const {
        libliui_rect rect{};
        const libliui_result result = libliui_ui_text_layout_caret(
            handle_, edit.native_handle(), static_cast<std::uint32_t>(role),
            max_width, static_cast<std::uint32_t>(affinity), &rect);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return core::Rect{rect.x, rect.y, rect.width, rect.height};
    }

    [[nodiscard]] std::expected<std::vector<core::Rect>, Error>
    selection_rects(const TextEdit &edit, TextRole role,
                    float max_width) const {
        std::vector<core::Rect> rects;
        const libliui_result result = libliui_ui_text_layout_selection(
            handle_, edit.native_handle(), static_cast<std::uint32_t>(role),
            max_width, &TextLayout::collect_rect, &rects);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return rects;
    }

    [[nodiscard]] std::expected<TextPosition, Error>
    position_at(const TextEdit &edit, TextRole role, float max_width, float x,
                float y) const {
        bool hit = false;
        std::uint32_t byte_offset = 0;
        std::uint32_t affinity = LIBLIUI_CORE_TEXT_AFFINITY_NEXT;
        const libliui_result result = libliui_ui_text_layout_position_at(
            handle_, edit.native_handle(), static_cast<std::uint32_t>(role),
            max_width, x, y, &hit, &byte_offset, &affinity);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return TextPosition{
            hit, byte_offset,
            affinity == LIBLIUI_CORE_TEXT_AFFINITY_PREVIOUS
                ? TextAffinity::previous
                : TextAffinity::next};
    }

private:
    explicit TextLayout(libliui_ui_text_layout *handle) noexcept
    : handle_(handle) {}

    static void LIBLIUI_CALL collect_rect(void *userdata, libliui_rect rect) {
        static_cast<std::vector<core::Rect> *>(userdata)->push_back(
            core::Rect{rect.x, rect.y, rect.width, rect.height});
    }

    libliui_ui_text_layout *handle_ = nullptr;
};

} // namespace libliui::ui
