#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <new>
#include <utility>

#include "libliui/ui/document_flow.h"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

struct DocumentFlowHit {
    bool hit = false;
    std::uint32_t block = 0;
    std::uint32_t byte_offset = 0;
};

struct DocumentFlowPosition {
    bool hit = false;
    std::uint32_t entry = 0;
    std::uint32_t block = 0;
    std::uint32_t byte_offset = 0;
};

struct DocumentFlowMetrics {
    std::uint32_t entry_count = 0;
    std::uint32_t stale_count = 0;
    float width = 0.0f;
    float viewport_height = 0.0f;
    float scroll = 0.0f;
    float total_height = 0.0f;
    float max_scroll = 0.0f;
};

struct DocumentFlowEntryMetrics {
    float height = 0.0f;
    float offset = 0.0f;
    bool fresh = false;
};

struct DocumentFlowSelection {
    bool active = false;
    bool dragging = false;
    std::uint32_t anchor_entry = 0;
    std::uint32_t anchor_block = 0;
    std::uint32_t anchor_byte = 0;
    std::uint32_t cursor_entry = 0;
    std::uint32_t cursor_block = 0;
    std::uint32_t cursor_byte = 0;
};

using DocumentFlowMeasureFn = std::function<
    std::expected<float, Error>(std::uint32_t entry, float width)>;
using DocumentFlowPositionFn = std::function<std::expected<
    DocumentFlowHit, Error>(std::uint32_t entry, float width, float x,
                            float y)>;

/*
 * Multi-entry document flow controller with cached layout, viewport scroll,
 * pointer hit-testing and cross-entry selection state. Entry content remains
 * owned by the caller; the callbacks receive flow entry slots. Construct once
 * and reuse. Calls are not thread-safe.
 */
class DocumentFlow {
public:
    DocumentFlow(const DocumentFlow &) = delete;
    DocumentFlow &operator=(const DocumentFlow &) = delete;

    DocumentFlow(DocumentFlow &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)),
      callbacks_(std::move(other.callbacks_)) {}

    DocumentFlow &operator=(DocumentFlow &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_ui_document_flow_destroy(handle_);
            }
            callbacks_.reset();
            handle_ = std::exchange(other.handle_, nullptr);
            callbacks_ = std::move(other.callbacks_);
        }
        return *this;
    }

    ~DocumentFlow() {
        if (handle_ != nullptr) {
            libliui_ui_document_flow_destroy(handle_);
        }
    }

    static std::expected<DocumentFlow, Error> create() {
        libliui_ui_document_flow *handle = nullptr;
        const libliui_result result =
            libliui_ui_document_flow_create(&handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return DocumentFlow(handle);
    }

    std::expected<void, Error> set_callbacks(
        DocumentFlowMeasureFn measure, DocumentFlowPositionFn position) {
        if (!measure || !position) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        try {
            auto callbacks = std::make_unique<Callbacks>(
                Callbacks{std::move(measure), std::move(position)});
            const libliui_result result =
                libliui_ui_document_flow_set_callbacks(
                    handle_, &DocumentFlow::measure_callback,
                    &DocumentFlow::position_callback, callbacks.get());
            if (result != LIBLIUI_RESULT_OK) {
                return std::unexpected(make_error(result));
            }
            callbacks_ = std::move(callbacks);
            return {};
        } catch (const std::bad_alloc &) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
    }

    std::expected<void, Error> update(std::uint32_t entry_count,
                                      float width) {
        return to_expected(libliui_ui_document_flow_update(
            handle_, entry_count, width));
    }

    std::expected<void, Error> update_anchored(std::uint32_t entry_count,
                                               float width) {
        return to_expected(
            libliui_ui_document_flow_update_anchored(
                handle_, entry_count, width));
    }

    std::expected<void, Error> clear_scroll_anchor() {
        return to_expected(
            libliui_ui_document_flow_clear_scroll_anchor(handle_));
    }

    std::expected<void, Error> clear() {
        return to_expected(libliui_ui_document_flow_clear(handle_));
    }

    std::expected<void, Error> invalidate(std::uint32_t first,
                                          std::uint32_t count) {
        return to_expected(libliui_ui_document_flow_invalidate(
            handle_, first, count));
    }

    std::expected<void, Error> set_viewport_height(float height) {
        return to_expected(libliui_ui_document_flow_set_viewport_height(
            handle_, height));
    }

    std::expected<void, Error> set_scroll(float scroll) {
        return to_expected(
            libliui_ui_document_flow_set_scroll(handle_, scroll));
    }

    std::expected<void, Error> scroll_by(float delta) {
        return to_expected(
            libliui_ui_document_flow_scroll_by(handle_, delta));
    }

    std::expected<void, Error> scroll_to_bottom() {
        return to_expected(
            libliui_ui_document_flow_scroll_to_bottom(handle_));
    }

    std::expected<void, Error> ensure_visible() {
        return to_expected(
            libliui_ui_document_flow_ensure_visible(handle_));
    }

    std::expected<void, Error> measure_all() {
        return to_expected(
            libliui_ui_document_flow_measure_all(handle_));
    }

    std::expected<bool, Error> advance_background(
        std::uint32_t budget_ms) {
        bool pending = false;
        const libliui_result result =
            libliui_ui_document_flow_advance_background(
                handle_, budget_ms, &pending);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return pending;
    }

    std::expected<DocumentFlowMetrics, Error> metrics() const {
        libliui_ui_document_flow_metrics metrics{};
        metrics.struct_size = sizeof(metrics);
        const libliui_result result =
            libliui_ui_document_flow_get_metrics(handle_, &metrics);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return DocumentFlowMetrics{
            metrics.entry_count, metrics.stale_count, metrics.width,
            metrics.viewport_height, metrics.scroll,
            metrics.total_height, metrics.max_scroll};
    }

    std::expected<DocumentFlowEntryMetrics, Error> entry_metrics(
        std::uint32_t entry) const {
        libliui_ui_document_flow_entry_metrics metrics{};
        metrics.struct_size = sizeof(metrics);
        const libliui_result result =
            libliui_ui_document_flow_get_entry_metrics(
                handle_, entry, &metrics);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return DocumentFlowEntryMetrics{metrics.height, metrics.offset,
                                        metrics.fresh};
    }

    std::expected<DocumentFlowPosition, Error> position_at(
        float x, float y) {
        libliui_ui_document_flow_position position{};
        position.struct_size = sizeof(position);
        const libliui_result result =
            libliui_ui_document_flow_position_at(handle_, x, y,
                                                 &position);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return DocumentFlowPosition{position.hit, position.entry,
                                    position.block,
                                    position.byte_offset};
    }

    std::expected<bool, Error> selection_begin(float x, float y) {
        bool hit = false;
        const libliui_result result =
            libliui_ui_document_flow_selection_begin(
                handle_, x, y, &hit);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return hit;
    }

    std::expected<bool, Error> selection_extend(float x, float y) {
        bool hit = false;
        const libliui_result result =
            libliui_ui_document_flow_selection_extend(
                handle_, x, y, &hit);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return hit;
    }

    std::expected<void, Error> selection_end() {
        return to_expected(
            libliui_ui_document_flow_selection_end(handle_));
    }

    std::expected<void, Error> selection_clear() {
        return to_expected(
            libliui_ui_document_flow_selection_clear(handle_));
    }

    std::expected<DocumentFlowSelection, Error> selection() const {
        libliui_ui_document_flow_selection selection{};
        selection.struct_size = sizeof(selection);
        const libliui_result result =
            libliui_ui_document_flow_get_selection(handle_, &selection);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return DocumentFlowSelection{
            selection.active, selection.dragging,
            selection.anchor_entry, selection.anchor_block,
            selection.anchor_byte, selection.cursor_entry,
            selection.cursor_block, selection.cursor_byte};
    }

private:
    struct Callbacks {
        DocumentFlowMeasureFn measure;
        DocumentFlowPositionFn position;
    };

    static libliui_result LIBLIUI_CALL measure_callback(
        void *userdata, std::uint32_t entry, float width,
        float *out_height) {
        auto *callbacks = static_cast<Callbacks *>(userdata);
        if (callbacks == nullptr || !callbacks->measure ||
            out_height == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        try {
            const auto measured = callbacks->measure(entry, width);
            if (!measured) {
                return measured.error().code;
            }
            *out_height = *measured;
            return LIBLIUI_RESULT_OK;
        } catch (const std::bad_alloc &) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        } catch (...) {
            return LIBLIUI_RESULT_INTERNAL;
        }
    }

    static libliui_result LIBLIUI_CALL position_callback(
        void *userdata, std::uint32_t entry, float width, float x, float y,
        bool *out_hit, std::uint32_t *out_block,
        std::uint32_t *out_byte_offset) {
        auto *callbacks = static_cast<Callbacks *>(userdata);
        if (callbacks == nullptr || !callbacks->position ||
            out_hit == nullptr || out_block == nullptr ||
            out_byte_offset == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        try {
            const auto position = callbacks->position(entry, width, x, y);
            if (!position) {
                return position.error().code;
            }
            *out_hit = position->hit;
            *out_block = position->block;
            *out_byte_offset = position->byte_offset;
            return LIBLIUI_RESULT_OK;
        } catch (const std::bad_alloc &) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        } catch (...) {
            return LIBLIUI_RESULT_INTERNAL;
        }
    }

    explicit DocumentFlow(libliui_ui_document_flow *handle) noexcept
    : handle_(handle) {}

    libliui_ui_document_flow *handle_ = nullptr;
    std::unique_ptr<Callbacks> callbacks_;
};

} // namespace libliui::ui
