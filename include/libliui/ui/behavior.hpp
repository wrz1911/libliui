#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/behavior.h"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

enum class BehaviorKind : std::uint32_t {
    button = LIBLIUI_UI_BEHAVIOR_BUTTON,
    toggle = LIBLIUI_UI_BEHAVIOR_TOGGLE,
    slider = LIBLIUI_UI_BEHAVIOR_SLIDER,
    select = LIBLIUI_UI_BEHAVIOR_SELECT,
    tabs = LIBLIUI_UI_BEHAVIOR_TABS,
    segmented = LIBLIUI_UI_BEHAVIOR_SEGMENTED,
};

struct BehaviorDesc {
    BehaviorKind kind = BehaviorKind::button;
    core::Rect bounds{};
    bool disabled = false;
    bool checked = false;
    bool open = false;
    std::uint32_t item_count = 0;
    std::int32_t selected = -1;
    float value = 0.0f;
    float step = 0.0f;
    std::span<const core::Rect> item_rects;
    std::uint32_t geometry_flags = 0;
};

struct BehaviorState {
    bool hovered = false;
    bool pressed = false;
    bool dragging = false;
    bool focused = false;
    std::int32_t active_index = -1;
};

struct BehaviorResult {
    bool handled = false;
    bool clicked = false;
    bool value_changed = false;
    bool open_changed = false;
    bool selection_changed = false;
    bool checked = false;
    bool open = false;
    std::int32_t selected = -1;
    float value = 0.0f;
    bool drag_started = false;
    bool drag_ended = false;
};

inline std::expected<void, Error> reset_behavior(BehaviorState &state) {
    libliui_ui_behavior_state public_state{};
    public_state.struct_size = sizeof(public_state);
    const libliui_result result = libliui_ui_behavior_reset(&public_state);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    state = {};
    return {};
}

inline std::expected<BehaviorResult, Error> reduce_behavior(
    const BehaviorDesc &desc, const libliui_ui_event &event,
    BehaviorState &state, std::int32_t item_index = -1) {
    libliui_ui_behavior_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.kind = static_cast<std::uint32_t>(desc.kind);
    public_desc.bounds = libliui_rect{desc.bounds.x, desc.bounds.y,
                                      desc.bounds.width, desc.bounds.height};
    public_desc.disabled = desc.disabled;
    public_desc.checked = desc.checked;
    public_desc.open = desc.open;
    public_desc.item_count = desc.item_count;
    public_desc.selected = desc.selected;
    public_desc.value = desc.value;
    public_desc.step = desc.step;
    if (!desc.item_rects.empty() &&
        desc.item_rects.size() != desc.item_count) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    std::vector<libliui_rect> item_rects;
    item_rects.reserve(desc.item_rects.size());
    for (const core::Rect &rect : desc.item_rects) {
        item_rects.push_back(libliui_rect{rect.x, rect.y, rect.width,
                                          rect.height});
    }
    public_desc.item_rects = item_rects.empty() ? nullptr : item_rects.data();
    public_desc.geometry_flags = desc.geometry_flags;
    libliui_ui_behavior_state public_state{};
    public_state.struct_size = sizeof(public_state);
    public_state.hovered = state.hovered;
    public_state.pressed = state.pressed;
    public_state.dragging = state.dragging;
    public_state.focused = state.focused;
    public_state.active_index = state.active_index;
    libliui_ui_behavior_input public_input{};
    public_input.struct_size = sizeof(public_input);
    public_input.event = &event;
    public_input.item_index = item_index;
    libliui_ui_behavior_result public_result{};
    public_result.struct_size = sizeof(public_result);
    const libliui_result result = libliui_ui_behavior_reduce(
        &public_desc, &public_input, &public_state, &public_result);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    state.hovered = public_state.hovered;
    state.pressed = public_state.pressed;
    state.dragging = public_state.dragging;
    state.focused = public_state.focused;
    state.active_index = public_state.active_index;
    return BehaviorResult{
        public_result.handled,
        public_result.clicked,
        public_result.value_changed,
        public_result.open_changed,
        public_result.selection_changed,
        public_result.checked,
        public_result.open,
        public_result.selected,
        public_result.value,
        public_result.drag_started,
        public_result.drag_ended,
    };
}

} // namespace libliui::ui
