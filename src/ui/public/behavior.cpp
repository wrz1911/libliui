#include "libliui/ui/behavior.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <xkbcommon/xkbcommon-keysyms.h>

namespace {

bool valid_kind(std::uint32_t kind) {
    return kind >= LIBLIUI_UI_BEHAVIOR_BUTTON &&
           kind <= LIBLIUI_UI_BEHAVIOR_SEGMENTED;
}

bool valid_rect(libliui_rect rect) {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width > 0.0f && rect.height > 0.0f;
}

bool contains(libliui_rect rect, float x, float y) {
    return x >= rect.x && y >= rect.y && x < rect.x + rect.width &&
           y < rect.y + rect.height;
}

bool valid_desc(const libliui_ui_behavior_desc *desc) {
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        !valid_kind(desc->kind) || !valid_rect(desc->bounds) ||
        !std::isfinite(desc->value) || !std::isfinite(desc->step) ||
        desc->step < 0.0f) {
        return false;
    }
    const bool indexed = desc->kind == LIBLIUI_UI_BEHAVIOR_SELECT ||
                         desc->kind == LIBLIUI_UI_BEHAVIOR_TABS ||
                         desc->kind == LIBLIUI_UI_BEHAVIOR_SEGMENTED;
    if (indexed && desc->selected >= 0 &&
        static_cast<std::uint32_t>(desc->selected) >= desc->item_count) {
        return false;
    }
    if ((desc->kind == LIBLIUI_UI_BEHAVIOR_TABS ||
         desc->kind == LIBLIUI_UI_BEHAVIOR_SEGMENTED) &&
        desc->item_count == 0) {
        return false;
    }
    return true;
}

void clear_active(libliui_ui_behavior_state &state) {
    state.pressed = false;
    state.dragging = false;
    state.active_index = -1;
}

void initialize_result(const libliui_ui_behavior_desc &desc,
                       libliui_ui_behavior_result &result) {
    result.handled = false;
    result.clicked = false;
    result.value_changed = false;
    result.open_changed = false;
    result.selection_changed = false;
    result.checked = desc.checked;
    result.open = desc.open;
    result.selected = desc.selected;
    result.value = std::clamp(desc.value, 0.0f, 1.0f);
    result.drag_started = false;
    result.drag_ended = false;
}

std::int32_t geometry_index(const libliui_ui_behavior_desc &desc, float x,
                            float y) {
    if (!contains(desc.bounds, x, y) || desc.item_count == 0) {
        return -1;
    }
    if (desc.item_rects != nullptr) {
        for (std::uint32_t index = 0; index < desc.item_count; ++index) {
            if (contains(desc.item_rects[index], x, y)) {
                return static_cast<std::int32_t>(index);
            }
        }
        return -1;
    }
    if (desc.item_count == 1) return 0;
    if ((desc.geometry_flags &
         LIBLIUI_UI_BEHAVIOR_GEOMETRY_EQUAL_WIDTH) == 0) {
        return -1;
    }
    const float normalized = (x - desc.bounds.x) / desc.bounds.width;
    const auto index = static_cast<std::uint32_t>(
        normalized * static_cast<float>(desc.item_count));
    return static_cast<std::int32_t>(
        std::min(index, desc.item_count - 1));
}

std::int32_t event_index(const libliui_ui_behavior_desc &desc,
                         const libliui_ui_behavior_input &input,
                         const libliui_core_pointer_event &pointer) {
    if (input.item_index >= 0) {
        return input.item_index;
    }
    if (desc.kind == LIBLIUI_UI_BEHAVIOR_TABS ||
        desc.kind == LIBLIUI_UI_BEHAVIOR_SEGMENTED) {
        return geometry_index(desc, pointer.x, pointer.y);
    }
    return -1;
}

float slider_value(const libliui_ui_behavior_desc &desc, float x) {
    float value = std::clamp((x - desc.bounds.x) / desc.bounds.width,
                             0.0f, 1.0f);
    if (desc.step > 0.0f) {
        value = std::round(value / desc.step) * desc.step;
        value = std::clamp(value, 0.0f, 1.0f);
    }
    return value;
}

void set_slider_value(const libliui_ui_behavior_desc &desc,
                      libliui_ui_behavior_result &result, float value) {
    result.value = std::clamp(value, 0.0f, 1.0f);
    result.value_changed = result.value != std::clamp(desc.value, 0.0f, 1.0f);
    result.handled = true;
}

void activate(const libliui_ui_behavior_desc &desc,
              libliui_ui_behavior_result &result) {
    result.clicked = true;
    result.handled = true;
    if (desc.kind == LIBLIUI_UI_BEHAVIOR_TOGGLE) {
        result.checked = !desc.checked;
    }
}

void set_selected(const libliui_ui_behavior_desc &desc,
                  libliui_ui_behavior_result &result,
                  std::int32_t selected) {
    if (selected < 0 ||
        static_cast<std::uint32_t>(selected) >= desc.item_count) {
        return;
    }
    result.selected = selected;
    result.selection_changed = selected != desc.selected;
    result.clicked = true;
    result.handled = true;
}

void set_open(const libliui_ui_behavior_desc &desc,
              libliui_ui_behavior_result &result, bool open) {
    result.open = open;
    result.open_changed = open != desc.open;
    result.handled = true;
}

void select_option(const libliui_ui_behavior_desc &desc,
                   libliui_ui_behavior_result &result,
                   std::int32_t selected) {
    set_selected(desc, result, selected);
    result.open = false;
    result.open_changed = desc.open;
    result.handled = true;
}

void reduce_key(const libliui_ui_behavior_desc &desc,
                libliui_ui_behavior_state &state,
                const libliui_core_key_event &key,
                libliui_ui_behavior_result &result) {
    if (!key.pressed || !state.focused) {
        return;
    }
    const bool activate_key = key.keysym == XKB_KEY_Return ||
                              key.keysym == XKB_KEY_KP_Enter ||
                              key.keysym == XKB_KEY_space;
    if (key.repeat && (activate_key || key.keysym == XKB_KEY_Escape)) {
        return;
    }
    if (desc.kind == LIBLIUI_UI_BEHAVIOR_BUTTON ||
        desc.kind == LIBLIUI_UI_BEHAVIOR_TOGGLE) {
        if (activate_key) {
            activate(desc, result);
        }
        return;
    }
    if (desc.kind == LIBLIUI_UI_BEHAVIOR_SELECT) {
        if (key.keysym == XKB_KEY_Escape && desc.open) {
            set_open(desc, result, false);
            return;
        }
        if (activate_key) {
            result.clicked = true;
            set_open(desc, result, !desc.open);
            return;
        }
        if (desc.open && desc.item_count != 0 &&
            (key.keysym == XKB_KEY_Down || key.keysym == XKB_KEY_Up ||
             key.keysym == XKB_KEY_Home || key.keysym == XKB_KEY_End)) {
            std::int32_t selected = desc.selected;
            if (key.keysym == XKB_KEY_Home) {
                selected = 0;
            } else if (key.keysym == XKB_KEY_End) {
                selected = static_cast<std::int32_t>(desc.item_count - 1);
            } else {
                const std::int32_t delta =
                    key.keysym == XKB_KEY_Down ? 1 : -1;
                selected = std::clamp<std::int32_t>(
                    (selected < 0 ? 0 : selected) + delta, 0,
                    static_cast<std::int32_t>(desc.item_count - 1));
            }
            set_selected(desc, result, selected);
            result.clicked = false;
        }
        return;
    }
    if (desc.kind == LIBLIUI_UI_BEHAVIOR_TABS ||
        desc.kind == LIBLIUI_UI_BEHAVIOR_SEGMENTED) {
        std::int32_t selected = desc.selected;
        if (key.keysym == XKB_KEY_Home) {
            selected = 0;
        } else if (key.keysym == XKB_KEY_End) {
            selected = static_cast<std::int32_t>(desc.item_count - 1);
        } else if (key.keysym == XKB_KEY_Right ||
                   key.keysym == XKB_KEY_Down ||
                   key.keysym == XKB_KEY_Left || key.keysym == XKB_KEY_Up) {
            const std::int32_t delta =
                (key.keysym == XKB_KEY_Right || key.keysym == XKB_KEY_Down)
                    ? 1
                    : -1;
            selected = std::clamp<std::int32_t>(
                (selected < 0 ? 0 : selected) + delta, 0,
                static_cast<std::int32_t>(desc.item_count - 1));
        } else {
            return;
        }
        set_selected(desc, result, selected);
        return;
    }
    if (desc.kind == LIBLIUI_UI_BEHAVIOR_SLIDER) {
        const float step = desc.step > 0.0f ? desc.step : 0.01f;
        float value = result.value;
        if (key.keysym == XKB_KEY_Home) {
            value = 0.0f;
        } else if (key.keysym == XKB_KEY_End) {
            value = 1.0f;
        } else if (key.keysym == XKB_KEY_Right ||
                   key.keysym == XKB_KEY_Up ||
                   key.keysym == XKB_KEY_Left ||
                   key.keysym == XKB_KEY_Down) {
            const float direction =
                (key.keysym == XKB_KEY_Right || key.keysym == XKB_KEY_Up)
                    ? 1.0f
                    : -1.0f;
            value += direction * step;
        } else if (key.keysym == XKB_KEY_Page_Up ||
                   key.keysym == XKB_KEY_Page_Down) {
            value += (key.keysym == XKB_KEY_Page_Up ? 0.1f : -0.1f);
        } else {
            return;
        }
        set_slider_value(desc, result, value);
    }
}

void reduce_pointer(const libliui_ui_behavior_desc &desc,
                    const libliui_ui_behavior_input &input,
                    libliui_ui_behavior_state &state,
                    const libliui_core_pointer_event &pointer,
                    libliui_ui_behavior_result &result) {
    const bool inside = contains(desc.bounds, pointer.x, pointer.y);
    const std::int32_t index = event_index(desc, input, pointer);
    const bool valid_option =
        desc.kind == LIBLIUI_UI_BEHAVIOR_SELECT && desc.open && index >= 0;
    if (pointer.type == LIBLIUI_CORE_POINTER_MOVE ||
        pointer.type == LIBLIUI_CORE_POINTER_ENTER) {
        state.hovered = inside;
        if (state.dragging && desc.kind == LIBLIUI_UI_BEHAVIOR_SLIDER) {
            set_slider_value(desc, result, slider_value(desc, pointer.x));
        } else {
            result.handled = inside || state.pressed;
        }
        return;
    }
    if (pointer.type == LIBLIUI_CORE_POINTER_LEAVE) {
        state.hovered = false;
        result.handled = state.pressed || state.dragging;
        return;
    }
    if (pointer.type == LIBLIUI_CORE_POINTER_PRESS) {
        if (pointer.button != LIBLIUI_CORE_POINTER_BUTTON_LEFT) {
            return;
        }
        if (!inside && !valid_option) {
            if (desc.kind == LIBLIUI_UI_BEHAVIOR_SELECT && desc.open) {
                set_open(desc, result, false);
            }
            return;
        }
        if ((desc.kind == LIBLIUI_UI_BEHAVIOR_TABS ||
             desc.kind == LIBLIUI_UI_BEHAVIOR_SEGMENTED) &&
            index < 0) {
            return;
        }
        state.hovered = inside;
        state.focused = true;
        state.pressed = true;
        state.active_index = index;
        result.handled = true;
        if (desc.kind == LIBLIUI_UI_BEHAVIOR_SLIDER) {
            state.dragging = true;
            result.drag_started = true;
            set_slider_value(desc, result, slider_value(desc, pointer.x));
        }
        return;
    }
    if (pointer.type != LIBLIUI_CORE_POINTER_RELEASE ||
        (!state.pressed && !state.dragging) ||
        (pointer.button != LIBLIUI_CORE_POINTER_BUTTON_LEFT &&
         !pointer.cancelled)) {
        return;
    }
    result.handled = true;
    const bool was_dragging = state.dragging;
    const std::int32_t active_index = state.active_index;
    if (pointer.cancelled) {
        clear_active(state);
        result.drag_ended = was_dragging;
        return;
    }
    if (desc.kind == LIBLIUI_UI_BEHAVIOR_SLIDER) {
        set_slider_value(desc, result, slider_value(desc, pointer.x));
        result.drag_ended = was_dragging;
    } else if (desc.kind == LIBLIUI_UI_BEHAVIOR_SELECT) {
        if (valid_option && active_index == index) {
            select_option(desc, result, index);
        } else if (inside && active_index < 0) {
            result.clicked = true;
            set_open(desc, result, !desc.open);
        }
    } else if (desc.kind == LIBLIUI_UI_BEHAVIOR_TABS ||
               desc.kind == LIBLIUI_UI_BEHAVIOR_SEGMENTED) {
        if (index >= 0 && index == active_index) {
            set_selected(desc, result, index);
        }
    } else if (inside) {
        activate(desc, result);
    }
    clear_active(state);
}

} // namespace

extern "C" libliui_result
libliui_ui_behavior_reset(libliui_ui_behavior_state *state) {
    if (state == nullptr || state->struct_size < sizeof(*state)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    state->hovered = false;
    state->pressed = false;
    state->dragging = false;
    state->focused = false;
    state->active_index = -1;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_behavior_reduce(const libliui_ui_behavior_desc *desc,
                           const libliui_ui_behavior_input *input,
                           libliui_ui_behavior_state *state,
                           libliui_ui_behavior_result *result) {
    if (!valid_desc(desc) || input == nullptr ||
        input->struct_size < sizeof(*input) || input->event == nullptr ||
        input->item_index < -1 || state == nullptr ||
        state->struct_size < sizeof(*state) || state->active_index < -1 ||
        result == nullptr || result->struct_size < sizeof(*result) ||
        (input->item_index >= 0 &&
         static_cast<std::uint32_t>(input->item_index) >= desc->item_count)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui_ui_event &event = *input->event;
    if (event.struct_size < sizeof(event)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (event.type == LIBLIUI_UI_EVENT_POINTER) {
        if (event.pointer == nullptr ||
            event.pointer->struct_size < sizeof(*event.pointer) ||
            !std::isfinite(event.pointer->x) ||
            !std::isfinite(event.pointer->y)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    } else if (event.type == LIBLIUI_UI_EVENT_KEY) {
        if (event.key == nullptr ||
            event.key->struct_size < sizeof(*event.key)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    } else if (event.type != LIBLIUI_UI_EVENT_TEXT_INPUT) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    initialize_result(*desc, *result);
    if (desc->disabled) {
        state->hovered = false;
        clear_active(*state);
        return LIBLIUI_RESULT_OK;
    }
    if (event.type == LIBLIUI_UI_EVENT_POINTER) {
        reduce_pointer(*desc, *input, *state, *event.pointer, *result);
    } else if (event.type == LIBLIUI_UI_EVENT_KEY) {
        reduce_key(*desc, *state, *event.key, *result);
    }
    return LIBLIUI_RESULT_OK;
}
