#include "libliui/ui/document_flow.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <vector>

struct libliui_ui_document_flow {
    libliui_ui_document_flow_measure_fn measure = nullptr;
    libliui_ui_document_flow_position_fn position = nullptr;
    void *userdata = nullptr;
    std::uint32_t entry_count = 0;
    float width = 0.0f;
    float viewport_height = 0.0f;
    float scroll = 0.0f;
    float total_height = 0.0f;
    std::vector<float> heights;
    std::vector<float> offsets;
    std::vector<std::uint8_t> fresh;
    std::uint32_t stale = 0;
    bool scroll_anchor_active = false;
    std::uint32_t scroll_anchor_entry = 0;
    float scroll_anchor_offset = 0.0f;
    bool selection_active = false;
    bool selection_dragging = false;
    std::uint32_t anchor_entry = 0;
    std::uint32_t anchor_block = 0;
    std::uint32_t anchor_byte = 0;
    std::uint32_t cursor_entry = 0;
    std::uint32_t cursor_block = 0;
    std::uint32_t cursor_byte = 0;
};

namespace {

bool valid_flow(const libliui_ui_document_flow *flow) noexcept {
    return flow != nullptr;
}

bool valid_height(float height) noexcept {
    return std::isfinite(height) && height >= 0.0f;
}

template <typename Fn>
libliui_result guarded(Fn &&fn) {
    try {
        return fn();
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

void clear_selection(libliui_ui_document_flow &flow) noexcept {
    flow.selection_active = false;
    flow.selection_dragging = false;
    flow.anchor_entry = 0;
    flow.anchor_block = 0;
    flow.anchor_byte = 0;
    flow.cursor_entry = 0;
    flow.cursor_block = 0;
    flow.cursor_byte = 0;
}

void clear_scroll_anchor(libliui_ui_document_flow &flow) noexcept {
    flow.scroll_anchor_active = false;
    flow.scroll_anchor_entry = 0;
    flow.scroll_anchor_offset = 0.0f;
}

std::uint32_t stale_count(
    const libliui_ui_document_flow &flow) noexcept {
    std::uint32_t stale = 0;
    for (const std::uint8_t fresh : flow.fresh) {
        if (fresh == 0) {
            ++stale;
        }
    }
    return stale;
}

void mark_all_stale(libliui_ui_document_flow &flow) noexcept {
    std::fill(flow.fresh.begin(), flow.fresh.end(), 0);
    flow.stale = flow.entry_count;
}

float max_scroll(const libliui_ui_document_flow &flow) noexcept {
    return std::max(0.0f, flow.total_height - flow.viewport_height);
}

void clamp_scroll(libliui_ui_document_flow &flow) noexcept {
    flow.scroll = std::clamp(flow.scroll, 0.0f, max_scroll(flow));
}

bool capture_scroll_anchor(libliui_ui_document_flow &flow) noexcept {
    if (flow.entry_count == 0 || flow.total_height <= 0.0f) {
        return false;
    }
    const float content_y =
        std::clamp(flow.scroll, 0.0f, max_scroll(flow));
    std::uint32_t low = 0;
    std::uint32_t high = flow.entry_count;
    while (low < high) {
        const std::uint32_t middle = low + (high - low) / 2;
        if (flow.offsets[middle] + flow.heights[middle] <= content_y) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    if (low >= flow.entry_count) {
        return false;
    }
    flow.scroll_anchor_active = true;
    flow.scroll_anchor_entry = low;
    flow.scroll_anchor_offset = content_y - flow.offsets[low];
    return true;
}

bool selection_intersects(const libliui_ui_document_flow &flow,
                          std::uint32_t first, std::uint32_t count) noexcept {
    if (!flow.selection_active || count == 0) {
        return false;
    }
    const std::uint32_t low =
        std::min(flow.anchor_entry, flow.cursor_entry);
    const std::uint32_t high =
        std::max(flow.anchor_entry, flow.cursor_entry);
    return low < first + count && first <= high;
}

libliui_result measure_slot(libliui_ui_document_flow &flow,
                            std::uint32_t slot) {
    if (slot >= flow.entry_count || flow.fresh[slot] != 0) {
        return LIBLIUI_RESULT_OK;
    }
    if (flow.measure == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    float height = 0.0f;
    const libliui_result result = flow.measure(
        flow.userdata, slot, flow.width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (!valid_height(height)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const float delta = height - flow.heights[slot];
    if (!std::isfinite(flow.total_height + delta)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    flow.heights[slot] = height;
    flow.fresh[slot] = 1;
    --flow.stale;
    if (delta != 0.0f) {
        flow.total_height += delta;
        for (std::uint32_t next = slot + 1; next < flow.entry_count;
             ++next) {
            flow.offsets[next] += delta;
        }
        if (flow.scroll_anchor_active &&
            slot < flow.scroll_anchor_entry) {
            flow.scroll += delta;
        }
    }
    return LIBLIUI_RESULT_OK;
}

libliui_result measure_prefix(libliui_ui_document_flow &flow,
                              float target) {
    if (flow.stale == 0) {
        clamp_scroll(flow);
        return LIBLIUI_RESULT_OK;
    }
    if (flow.measure == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    for (std::uint32_t slot = 0; slot < flow.entry_count; ++slot) {
        if (flow.fresh[slot] == 0) {
            const libliui_result result = measure_slot(flow, slot);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
        if (flow.offsets[slot] + flow.heights[slot] >= target) {
            break;
        }
    }
    clamp_scroll(flow);
    return LIBLIUI_RESULT_OK;
}

libliui_result measure_visible(libliui_ui_document_flow &flow,
                               float target) {
    if (!flow.scroll_anchor_active) {
        return measure_prefix(flow, target);
    }
    if (flow.stale == 0) {
        clamp_scroll(flow);
        return LIBLIUI_RESULT_OK;
    }
    if (flow.measure == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (flow.scroll_anchor_entry >= flow.entry_count) {
        clear_scroll_anchor(flow);
        return measure_prefix(flow, target);
    }
    for (std::uint32_t slot = flow.scroll_anchor_entry;
         slot < flow.entry_count; ++slot) {
        if (flow.fresh[slot] == 0) {
            const libliui_result result = measure_slot(flow, slot);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
        if (flow.offsets[slot] + flow.heights[slot] >= target) {
            break;
        }
    }
    clamp_scroll(flow);
    return LIBLIUI_RESULT_OK;
}

bool position_hit(const libliui_ui_document_flow &flow) noexcept {
    return flow.entry_count != 0 && flow.position != nullptr;
}

} // namespace

extern "C" libliui_result
libliui_ui_document_flow_create(libliui_ui_document_flow **out_flow) {
    if (out_flow == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_flow = nullptr;
    return guarded([&] {
        *out_flow = new libliui_ui_document_flow();
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" void
libliui_ui_document_flow_destroy(libliui_ui_document_flow *flow) {
    delete flow;
}

extern "C" libliui_result
libliui_ui_document_flow_set_callbacks(
    libliui_ui_document_flow *flow,
    libliui_ui_document_flow_measure_fn measure,
    libliui_ui_document_flow_position_fn position, void *userdata) {
    if (!valid_flow(flow) || measure == nullptr || position == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (flow->measure == measure && flow->position == position &&
        flow->userdata == userdata) {
        return LIBLIUI_RESULT_OK;
    }
    flow->measure = measure;
    flow->position = position;
    flow->userdata = userdata;
    clear_scroll_anchor(*flow);
    if (flow->entry_count != 0) {
        mark_all_stale(*flow);
        clear_selection(*flow);
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_update(libliui_ui_document_flow *flow,
                                std::uint32_t entry_count, float width) {
    if (!valid_flow(flow) || !std::isfinite(width) || width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (entry_count != 0 &&
        (flow->measure == nullptr || flow->position == nullptr)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    return guarded([&] {
        clear_scroll_anchor(*flow);
        const std::uint32_t old_count = flow->entry_count;
        const float old_width = flow->width;
        const bool width_changed = old_count != 0 && old_width != width;
        std::vector<float> new_heights;
        if (entry_count > old_count) {
            new_heights.reserve(entry_count - old_count);
            for (std::uint32_t entry = old_count; entry < entry_count;
                 ++entry) {
                float height = 0.0f;
                const libliui_result result = flow->measure(
                    flow->userdata, entry, width, &height);
                if (result != LIBLIUI_RESULT_OK) {
                    return result;
                }
                if (!valid_height(height)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                new_heights.push_back(height);
            }
        }
        if (entry_count < old_count) {
            flow->heights.resize(entry_count);
            flow->offsets.resize(entry_count);
            flow->fresh.resize(entry_count);
            if (flow->selection_active &&
                (flow->anchor_entry >= entry_count ||
                 flow->cursor_entry >= entry_count)) {
                clear_selection(*flow);
            }
            if (width_changed) {
                mark_all_stale(*flow);
            } else {
                flow->stale = stale_count(*flow);
            }
            flow->total_height =
                entry_count == 0
                    ? 0.0f
                    : flow->offsets.back() + flow->heights.back();
        } else {
            if (width_changed) {
                mark_all_stale(*flow);
            }
            for (const float height : new_heights) {
                flow->heights.push_back(height);
                flow->offsets.push_back(flow->total_height);
                flow->fresh.push_back(1);
                flow->total_height += height;
            }
            if (!std::isfinite(flow->total_height)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        flow->entry_count = entry_count;
        flow->width = width;
        clamp_scroll(*flow);
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_document_flow_update_anchored(
    libliui_ui_document_flow *flow, std::uint32_t entry_count,
    float width) {
    if (!valid_flow(flow) || !std::isfinite(width) || width <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (entry_count != 0 &&
        (flow->measure == nullptr || flow->position == nullptr)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    return guarded([&] {
        std::uint32_t anchor_entry = 0;
        float anchor_offset = 0.0f;
        const bool captured = capture_scroll_anchor(*flow);
        if (captured) {
            anchor_entry = flow->scroll_anchor_entry;
            anchor_offset = flow->scroll_anchor_offset;
        }
        clear_scroll_anchor(*flow);
        const libliui_result result =
            libliui_ui_document_flow_update(flow, entry_count, width);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        if (captured && anchor_entry < flow->entry_count) {
            flow->scroll_anchor_active = true;
            flow->scroll_anchor_entry = anchor_entry;
            flow->scroll_anchor_offset = anchor_offset;
            flow->scroll = std::clamp(
                flow->offsets[anchor_entry] + anchor_offset, 0.0f,
                max_scroll(*flow));
        }
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_document_flow_clear_scroll_anchor(
    libliui_ui_document_flow *flow) {
    if (!valid_flow(flow)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    clear_scroll_anchor(*flow);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_clear(libliui_ui_document_flow *flow) {
    if (!valid_flow(flow)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    flow->entry_count = 0;
    flow->heights.clear();
    flow->offsets.clear();
    flow->fresh.clear();
    flow->stale = 0;
    flow->total_height = 0.0f;
    flow->scroll = 0.0f;
    clear_scroll_anchor(*flow);
    clear_selection(*flow);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_invalidate(libliui_ui_document_flow *flow,
                                    std::uint32_t first,
                                    std::uint32_t count) {
    if (!valid_flow(flow) || first > flow->entry_count ||
        count > flow->entry_count - first) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (count == 0) {
        return LIBLIUI_RESULT_OK;
    }
    for (std::uint32_t entry = first; entry < first + count; ++entry) {
        flow->fresh[entry] = 0;
    }
    flow->stale = stale_count(*flow);
    if (selection_intersects(*flow, first, count)) {
        clear_selection(*flow);
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_set_viewport_height(
    libliui_ui_document_flow *flow, float height) {
    if (!valid_flow(flow) || !std::isfinite(height) || height < 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    flow->viewport_height = height;
    clamp_scroll(*flow);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_set_scroll(libliui_ui_document_flow *flow,
                                    float scroll) {
    if (!valid_flow(flow) || !std::isfinite(scroll)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    clear_scroll_anchor(*flow);
    flow->scroll = std::clamp(scroll, 0.0f, max_scroll(*flow));
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_scroll_by(libliui_ui_document_flow *flow,
                                   float delta) {
    if (!valid_flow(flow) || !std::isfinite(delta) ||
        !std::isfinite(flow->scroll + delta)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    clear_scroll_anchor(*flow);
    flow->scroll =
        std::clamp(flow->scroll + delta, 0.0f, max_scroll(*flow));
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_scroll_to_bottom(
    libliui_ui_document_flow *flow) {
    if (!valid_flow(flow)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    clear_scroll_anchor(*flow);
    flow->scroll = max_scroll(*flow);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_ensure_visible(
    libliui_ui_document_flow *flow) {
    if (!valid_flow(flow)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        const float target =
            std::max(0.0f, flow->scroll) +
            std::max(1.0f, flow->viewport_height);
        return measure_visible(*flow, target);
    });
}

extern "C" libliui_result
libliui_ui_document_flow_measure_all(libliui_ui_document_flow *flow) {
    if (!valid_flow(flow)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        if (flow->stale == 0) {
            clamp_scroll(*flow);
            return LIBLIUI_RESULT_OK;
        }
        if (flow->measure == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        for (std::uint32_t slot = 0; slot < flow->entry_count; ++slot) {
            if (flow->fresh[slot] == 0) {
                const libliui_result result = measure_slot(*flow, slot);
                if (result != LIBLIUI_RESULT_OK) {
                    return result;
                }
            }
        }
        clamp_scroll(*flow);
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_document_flow_advance_background(
    libliui_ui_document_flow *flow, std::uint32_t budget_ms,
    bool *out_pending) {
    if (!valid_flow(flow) || out_pending == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_pending = flow->stale != 0;
    return guarded([&] {
        if (flow->stale == 0) {
            clamp_scroll(*flow);
            return LIBLIUI_RESULT_OK;
        }
        if (flow->measure == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        const auto start = std::chrono::steady_clock::now();
        for (std::uint32_t slot = 0; slot < flow->entry_count; ++slot) {
            if (flow->fresh[slot] != 0) {
                continue;
            }
            const libliui_result result = measure_slot(*flow, slot);
            if (result != LIBLIUI_RESULT_OK) {
                *out_pending = flow->stale != 0;
                return result;
            }
            if (std::chrono::steady_clock::now() - start >=
                std::chrono::milliseconds(budget_ms)) {
                break;
            }
        }
        clamp_scroll(*flow);
        *out_pending = flow->stale != 0;
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_document_flow_get_metrics(
    const libliui_ui_document_flow *flow,
    libliui_ui_document_flow_metrics *out_metrics) {
    if (!valid_flow(flow) || out_metrics == nullptr ||
        out_metrics->struct_size < sizeof(*out_metrics)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_metrics->entry_count = flow->entry_count;
    out_metrics->stale_count = flow->stale;
    out_metrics->width = flow->width;
    out_metrics->viewport_height = flow->viewport_height;
    out_metrics->scroll = flow->scroll;
    out_metrics->total_height = flow->total_height;
    out_metrics->max_scroll = max_scroll(*flow);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_get_entry_metrics(
    const libliui_ui_document_flow *flow, std::uint32_t entry,
    libliui_ui_document_flow_entry_metrics *out_metrics) {
    if (!valid_flow(flow) || out_metrics == nullptr ||
        out_metrics->struct_size < sizeof(*out_metrics) ||
        entry >= flow->entry_count) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_metrics->height = flow->heights[entry];
    out_metrics->offset = flow->offsets[entry];
    out_metrics->fresh = flow->fresh[entry] != 0;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_position_at(
    libliui_ui_document_flow *flow, float x, float y,
    libliui_ui_document_flow_position *out_position) {
    if (!valid_flow(flow) || out_position == nullptr ||
        out_position->struct_size < sizeof(*out_position) ||
        !std::isfinite(x) || !std::isfinite(y)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_position->hit = false;
    out_position->entry = 0;
    out_position->block = 0;
    out_position->byte_offset = 0;
    if (!position_hit(*flow)) {
        return LIBLIUI_RESULT_OK;
    }
    return guarded([&] {
        const libliui_result ensured = measure_visible(
            *flow, std::max(0.0f, flow->scroll) +
                       std::max(1.0f, flow->viewport_height));
        if (ensured != LIBLIUI_RESULT_OK) {
            return ensured;
        }
        if (x < 0.0f || x >= flow->width || y < 0.0f ||
            y >= flow->viewport_height) {
            return LIBLIUI_RESULT_OK;
        }
        const float content_y = flow->scroll + y;
        const auto it = std::upper_bound(
            flow->offsets.begin(), flow->offsets.end(), content_y);
        if (it == flow->offsets.begin()) {
            return LIBLIUI_RESULT_OK;
        }
        const std::uint32_t entry = static_cast<std::uint32_t>(
            it - flow->offsets.begin() - 1);
        const float local_y = content_y - flow->offsets[entry];
        if (local_y < 0.0f || local_y >= flow->heights[entry]) {
            return LIBLIUI_RESULT_OK;
        }
        bool hit = false;
        std::uint32_t block = 0;
        std::uint32_t byte_offset = 0;
        const libliui_result result = flow->position(
            flow->userdata, entry, flow->width, x, local_y, &hit, &block,
            &byte_offset);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        if (hit) {
            out_position->hit = true;
            out_position->entry = entry;
            out_position->block = block;
            out_position->byte_offset = byte_offset;
        }
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_document_flow_selection_begin(
    libliui_ui_document_flow *flow, float x, float y, bool *out_hit) {
    if (!valid_flow(flow) || out_hit == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hit = false;
    clear_selection(*flow);
    libliui_ui_document_flow_position position{};
    position.struct_size = sizeof(position);
    const libliui_result result =
        libliui_ui_document_flow_position_at(flow, x, y, &position);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (!position.hit) {
        return LIBLIUI_RESULT_OK;
    }
    flow->selection_active = true;
    flow->selection_dragging = true;
    flow->anchor_entry = position.entry;
    flow->anchor_block = position.block;
    flow->anchor_byte = position.byte_offset;
    flow->cursor_entry = position.entry;
    flow->cursor_block = position.block;
    flow->cursor_byte = position.byte_offset;
    *out_hit = true;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_selection_extend(
    libliui_ui_document_flow *flow, float x, float y, bool *out_hit) {
    if (!valid_flow(flow) || out_hit == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_hit = false;
    if (!flow->selection_active || !flow->selection_dragging) {
        return LIBLIUI_RESULT_OK;
    }
    libliui_ui_document_flow_position position{};
    position.struct_size = sizeof(position);
    const libliui_result result =
        libliui_ui_document_flow_position_at(flow, x, y, &position);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (!position.hit) {
        return LIBLIUI_RESULT_OK;
    }
    flow->cursor_entry = position.entry;
    flow->cursor_block = position.block;
    flow->cursor_byte = position.byte_offset;
    *out_hit = true;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_selection_end(
    libliui_ui_document_flow *flow) {
    if (!valid_flow(flow)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    flow->selection_dragging = false;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_selection_clear(
    libliui_ui_document_flow *flow) {
    if (!valid_flow(flow)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    clear_selection(*flow);
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_document_flow_get_selection(
    const libliui_ui_document_flow *flow,
    libliui_ui_document_flow_selection *out_selection) {
    if (!valid_flow(flow) || out_selection == nullptr ||
        out_selection->struct_size < sizeof(*out_selection)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_selection->active = flow->selection_active;
    out_selection->dragging = flow->selection_dragging;
    out_selection->anchor_entry = flow->anchor_entry;
    out_selection->anchor_block = flow->anchor_block;
    out_selection->anchor_byte = flow->anchor_byte;
    out_selection->cursor_entry = flow->cursor_entry;
    out_selection->cursor_block = flow->cursor_block;
    out_selection->cursor_byte = flow->cursor_byte;
    return LIBLIUI_RESULT_OK;
}
