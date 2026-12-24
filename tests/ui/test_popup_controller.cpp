#include "libliui/ui/popup.hpp"

#include <cstdio>

#include <xkbcommon/xkbcommon-keysyms.h>

int main() {
    libliui::ui::PopupController controller;
    int closes = 0;
    int restores = 0;
    controller.on_close = [&](libliui::ui::PopupCloseReason) { ++closes; };
    controller.on_restore_focus = [&] { ++restores; };
    controller.open(libliui::core::Rect{10.0f, 10.0f, 100.0f, 30.0f});

    libliui::core::PointerEvent pointer;
    pointer.type = libliui::core::PointerEventType::press;
    pointer.button = libliui::core::PointerButton::left;
    pointer.x = 50.0f;
    pointer.y = 20.0f;
    if (controller.handle_parent_pointer(pointer) || !controller.is_open()) {
        std::fprintf(stderr, "anchor press must remain host toggle input\n");
        return 1;
    }
    pointer.x = 150.0f;
    pointer.y = 60.0f;
    if (!controller.handle_parent_pointer(pointer) || controller.is_open() ||
        controller.close_reason() != libliui::ui::PopupCloseReason::outside_press ||
        closes != 1 || restores != 1) {
        std::fprintf(stderr, "outside press did not close and restore focus\n");
        return 1;
    }

    controller.open(libliui::core::Rect{0.0f, 0.0f, 100.0f, 30.0f});
    libliui::core::KeyEvent key;
    key.pressed = true;
    key.keysym = XKB_KEY_Down;
    if (controller.handle_popup_key(key) || !controller.is_open()) {
        std::fprintf(stderr, "navigation key must remain available to InteractionContext\n");
        return 1;
    }
    key.keysym = XKB_KEY_Escape;
    if (!controller.handle_popup_key(key) ||
        controller.close_reason() != libliui::ui::PopupCloseReason::escape ||
        closes != 2 || restores != 2) {
        std::fprintf(stderr, "Escape did not close and restore focus\n");
        return 1;
    }

    controller.open(libliui::core::Rect{0.0f, 0.0f, 100.0f, 30.0f});
    if (!controller.handle_popup_done() || controller.handle_popup_done() ||
        controller.close_reason() != libliui::ui::PopupCloseReason::popup_done ||
        closes != 3 || restores != 3) {
        std::fprintf(stderr, "popup_done must close exactly once\n");
        return 1;
    }
    std::printf("popup controller tests passed\n");
    return 0;
}
