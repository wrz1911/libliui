#include "libliui/ui/event.h"

#include <cstddef>
#include <cstdint>

namespace {

bool valid_event(const libliui_ui_event *event) {
    if (event == nullptr ||
        event->struct_size < sizeof(libliui_ui_event)) {
        return false;
    }
    switch (event->type) {
        case LIBLIUI_UI_EVENT_POINTER:
            return event->pointer != nullptr &&
                   event->pointer->struct_size >=
                       sizeof(libliui_core_pointer_event);
        case LIBLIUI_UI_EVENT_KEY:
            return event->key != nullptr &&
                   event->key->struct_size >=
                       sizeof(libliui_core_key_event);
        case LIBLIUI_UI_EVENT_TEXT_INPUT:
            return event->text_input != nullptr &&
                   event->text_input->struct_size >=
                       sizeof(libliui_core_text_input_event);
        default:
            return false;
    }
}

bool valid_target(const libliui_ui_event_target &target) {
    return target.struct_size >= sizeof(libliui_ui_event_target) &&
           target.handler != nullptr;
}

} // namespace

extern "C" libliui_result
libliui_ui_event_dispatch(const libliui_ui_event_target *targets,
                          std::uint32_t target_count,
                          const libliui_ui_event *event,
                          bool *out_handled) {
    if (out_handled == nullptr || !valid_event(event) ||
        (target_count != 0 && targets == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_handled = false;
    for (std::uint32_t index = 0; index < target_count; ++index) {
        if (!valid_target(targets[index])) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    for (std::uint32_t index = 0; index < target_count; ++index) {
        bool handled = false;
        const libliui_ui_event_target &target = targets[index];
        const libliui_result result =
            target.handler(target.userdata, event, &handled);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        if (handled) {
            *out_handled = true;
            return LIBLIUI_RESULT_OK;
        }
    }
    return LIBLIUI_RESULT_OK;
}
